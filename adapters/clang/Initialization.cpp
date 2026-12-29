// STN-17: which variables and T& parameters are written before they are
// read, on every path (the initialization analysis of LocalCheck).
#include "Initialization.hpp"

#include "CObservingArray.hpp"

#include "Dataflow.hpp"
#include "Lookup.hpp"
#include "Memset.hpp"
#include "TryPaths.hpp"
#include "TypeRules.hpp"
#include "StdOutput.hpp"
#include "LibraryOrigin.hpp"

#include <clang/AST/ParentMap.h>
#include <clang/Analysis/Analyses/PostOrderCFGView.h>
#include <clang/Analysis/Analyses/UninitializedValues.h>

using namespace clang;

namespace pork {

namespace localcheck {

namespace {

class UnassignedUses : public UninitVariablesHandler {
 public:
  std::set<const VarDecl*> vars;
  void handleUseOfUninitVariable(const VarDecl* vd, const UninitUse&) override { vars.insert(vd); }
  void handleSelfInit(const VarDecl* vd) override { vars.insert(vd); }
};

}  // namespace

// Lokala variabler i fd som kan läsas innan de tilldelats, på någon väg
// (clangs analys bakom -Wuninitialized/-Wsometimes-uninitialized). nullopt om
// CFG:n inte kunde byggas: då krävs en initierare för varje lokal.
std::optional<std::set<const VarDecl*>> maybeUnassignedLocals(const FunctionDecl& fd) {
  if (!fd.hasBody()) return std::nullopt;
  AnalysisDeclContextManager mgr(fd.getASTContext());
  mgr.getCFGBuildOptions().setAllAlwaysAdd();
  AnalysisDeclContext* ac = mgr.getContext(&fd);
  CFG* cfg = ac != nullptr ? ac->getCFG() : nullptr;
  if (cfg == nullptr) return std::nullopt;
  prepareCfg(*cfg);
  UnassignedUses handler;
  UninitVariablesAnalysisStats stats{};
  runUninitializedVariablesAnalysis(fd, *cfg, *ac, handler, stats);
  return std::move(handler.vars);
}

// STN-17: `&x` för en lokal utan initierare där x inte säkert är tilldelad på
// varje väg dit. clangs analys räknar `&x` (och `&x` till en `T*`-parameter)
// som en möjlig initiering och slutar sedan följa x; det gör en pekare
// till ett oinitierat värde (MSan) möjlig. Framåt i CFG:n: tilldelade = snittet
// över föregångarna, `x = ...` tilldelar. nullopt om CFG:n inte kunde byggas.
// Also every `x` where x is assigned on every path: there it may be bound
// to a reference. An out argument (outArgs) assigns x at its call.
std::optional<EarlyUses> earlyUses(const FunctionDecl& fd, const std::set<const Expr*>& outArgs) {
  if (!fd.hasBody()) return std::nullopt;
  AnalysisDeclContextManager mgr(fd.getASTContext());
  mgr.getCFGBuildOptions().setAllAlwaysAdd();
  AnalysisDeclContext* ac = mgr.getContext(&fd);
  CFG* cfg = ac != nullptr ? ac->getCFG() : nullptr;
  if (cfg == nullptr) return std::nullopt;
  prepareCfg(*cfg);
  auto local = [&](const Expr* e) -> const VarDecl* {
    const auto* dr = dyn_cast<DeclRefExpr>(e->IgnoreParens());
    const auto* vd = dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
    if (vd == nullptr || !vd->hasLocalStorage() || isa<ParmVarDecl>(vd) || vd->getInit() != nullptr) return nullptr;
    return vd;
  };
  using Set = std::set<const VarDecl*>;
  EarlyUses found;
  // STN-17: `&x` i memset över hela x läses inte (memset skriver x).
  std::set<const UnaryOperator*> memsetAddresses;
  std::function<void(const Stmt*)> memsets = [&](const Stmt* st) {
    if (st == nullptr) return;
    if (const auto* c = dyn_cast<CallExpr>(st); c != nullptr && wholeWrite(*c))
      for (unsigned i = 0; i < 2; ++i)  // memcpy: `&y` läses, STN-17 kräver att y har ett värde
        if (const auto* u = dyn_cast<UnaryOperator>(c->getArg(i)->IgnoreParenImpCasts())) memsetAddresses.insert(u);
    for (const Stmt* k : st->children()) memsets(k);
  };
  memsets(fd.getBody());
  auto transfer = [&](const CFGBlock& b, Set s, bool record) {
    for (const CFGElement& el : b) {
      auto cs = el.getAs<CFGStmt>();
      if (!cs) continue;
      const Stmt* st = cs->getStmt();
      if (const auto* bo = dyn_cast<BinaryOperator>(st); bo != nullptr && bo->getOpcode() == BO_Assign)
        if (const VarDecl* vd = local(bo->getLHS())) s.insert(vd);
      if (const auto* c = dyn_cast<CallExpr>(st))  // STN-17: memset över hela x tilldelar x
        if (auto m = wholeWrite(*c)) s.insert(m->first);
      if (const auto* c = dyn_cast<CallExpr>(st))  // STN-17: an out argument `f(x)` or `f(&x)` assigns x
        for (const Expr* a : c->arguments())
          if (const Expr* arg = a->IgnoreParens(); outArgs.contains(arg)) {
            const auto* u = dyn_cast<UnaryOperator>(arg);
            if (const VarDecl* vd = local(u != nullptr && u->getOpcode() == UO_AddrOf ? u->getSubExpr() : arg))
              s.insert(vd);
          }
      if (const auto* u = dyn_cast<UnaryOperator>(st); record && u != nullptr && u->getOpcode() == UO_AddrOf &&
                                                       !memsetAddresses.contains(u))
        if (const VarDecl* vd = local(u->getSubExpr()); vd != nullptr && !s.contains(vd)) found.addresses.insert(u);
      if (const auto* d = dyn_cast<DeclRefExpr>(st); record && d != nullptr)
        if (const VarDecl* vd = local(d); vd != nullptr && s.contains(vd)) found.assignedRefs.insert(d);
    }
    return s;
  };
  const auto* order = ac->getAnalysis<PostOrderCFGView>();
  if (order == nullptr) return std::nullopt;
  // Assigned: the intersection over the paths in (dataflow::mustEntries).
  auto entry = dataflow::mustEntries<Set>(
      *cfg, [&](const CFGBlock& b, const Set& s) { return transfer(b, s, false); },
      [](const CFGBlock&, const CFGBlock&, Set&) {});
  // Record in the order of the blocks, as before.
  for (const CFGBlock* b : *order)
    if (auto it = entry.find(b); it != entry.end()) transfer(*b, it->second, true);
  return found;
}

namespace {

// The variable a stream expression names: std::cin, a local stream or a
// std::istream& parameter.
const VarDecl* streamVariable(const Expr* e) {
  if (e == nullptr) return nullptr;
  const auto* dr = dyn_cast<DeclRefExpr>(e->IgnoreParenImpCasts());
  return dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
}

const Expr* logicalCondition(const Expr* c) {
  if (c == nullptr) return nullptr;
  c = c->IgnoreParenImpCasts();
  if (const auto* w = dyn_cast<ExprWithCleanups>(c)) c = w->getSubExpr()->IgnoreParenImpCasts();
  return c;
}

// STN-171: a test of an input stream's state, `in` (the conversion to
// bool), `in.good()` or `in.fail()`, with std's `!` already taken off by
// the caller. goodWhenTrue: true means no read on it has failed since the
// last clear() (failbit is set by a failed read and stays set).
struct StateQuery {
  const VarDecl* stream = nullptr;
  bool goodWhenTrue = true;
};

std::optional<StateQuery> stateQuery(const Expr* c) {
  c = c->IgnoreParenImpCasts();
  const Expr* object = nullptr;
  bool good = true;
  if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(c); oc != nullptr && oc->getOperator() == OO_Exclaim) {
    const auto* fd = oc->getDirectCallee();
    if (fd == nullptr || !inSystem(*fd) || oc->getNumArgs() != 1) return std::nullopt;
    object = oc->getArg(0);  // the caller counted the `!`
  } else if (const auto* mc = dyn_cast<CXXMemberCallExpr>(c)) {
    const CXXMethodDecl* md = mc->getMethodDecl();
    if (md == nullptr || !inSystem(*md) || mc->getNumArgs() != 0) return std::nullopt;
    std::string owner = md->getParent()->getQualifiedNameAsString();
    if (owner != "std::basic_ios" && owner != "std::ios_base") return std::nullopt;
    if (isa<CXXConversionDecl>(md)) good = true;
    else if (md->getNameAsString() == "good") good = true;
    else if (md->getNameAsString() == "fail") good = false;
    else return std::nullopt;
    object = mc->getImplicitObjectArgument();
  } else {
    return std::nullopt;
  }
  const VarDecl* stream = streamVariable(object);
  if (stream == nullptr) return std::nullopt;
  return StateQuery{stream, good};
}

}  // namespace

// STN-171: `int n; if (!(in >> n)) return 0; return n;`. clang's analysis
// counts `in >> n` as an initialization (n is a T& argument), but a read
// that fails may leave n as it was ([istream.formatted.arithmetic],
// [istream::sentry]: a stream already failed extracts nothing). Forward in
// the CFG: assigned = the intersection over the incoming edges; `x = ...`
// assigns x, and a formatted input that is a branch condition (through `!`
// and the conversion to bool, an operand of && and || its own block)
// assigns its targets only on the edge where the stream converts to true.
// An input elsewhere assigns nothing. Any other use of such a local where
// it is not assigned (a read, `++`, `+=`, a reference to it) excludes it.
std::optional<std::set<const VarDecl*>> inputAssignedLocals(const FunctionDecl& fd) {
  if (!fd.hasBody()) return std::nullopt;
  // The locals of interest: input targets, scalars without initializer.
  std::set<const VarDecl*> targets;
  std::set<const DeclRefExpr*> targetRefs, assignedRefs;
  auto local = [&](const Expr* e) -> const VarDecl* {
    const auto* dr = dyn_cast<DeclRefExpr>(e->IgnoreParens());
    const auto* vd = dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
    if (vd == nullptr || !vd->hasLocalStorage() || isa<ParmVarDecl>(vd) || vd->getInit() != nullptr) return nullptr;
    QualType t = vd->getType();
    if (t->isReferenceType() || !(t->isIntegralOrEnumerationType() || t->isRealFloatingType())) return nullptr;
    return vd;
  };
  std::function<void(const Stmt*)> scan = [&](const Stmt* st) {
    if (st == nullptr) return;
    if (const auto* e = dyn_cast<Expr>(st))
      if (auto in = inputExpr(e); in && !in->getline)
        for (const Expr* t : in->targets)
          if (const VarDecl* vd = local(t)) {
            targets.insert(vd);
            targetRefs.insert(cast<DeclRefExpr>(t->IgnoreParens()));
          }
    if (const auto* bo = dyn_cast<BinaryOperator>(st); bo != nullptr && bo->getOpcode() == BO_Assign)
      if (local(bo->getLHS()) != nullptr) assignedRefs.insert(cast<DeclRefExpr>(bo->getLHS()->IgnoreParens()));
    for (const Stmt* k : st->children()) scan(k);
  };
  scan(fd.getBody());
  if (targets.empty()) return targets;
  using Set = std::set<const VarDecl*>;
  ParentMap parents(fd.getBody());
  // The scalar targets of the input statements right before `ifs` in its
  // block of statements, all reading from `stream`; none if anything else
  // stands between them and the if.
  auto readsBefore = [&](const IfStmt* ifs, const VarDecl* stream) {
    Set out;
    const auto* block = dyn_cast_or_null<CompoundStmt>(parents.getParent(ifs));
    if (block == nullptr) return out;
    std::vector<const Stmt*> body(block->body_begin(), block->body_end());
    auto at = std::ranges::find(body, ifs);
    while (at != body.begin()) {
      const auto* e = dyn_cast<Expr>(*--at);
      if (e == nullptr) break;
      if (const auto* w = dyn_cast<ExprWithCleanups>(e)) e = w->getSubExpr();
      auto in = inputExpr(e);
      if (!in || streamVariable(in->streamExpr) != stream) break;
      if (!in->getline)
        for (const Expr* t : in->targets)
          if (const VarDecl* vd = local(t)) out.insert(vd);
    }
    return out;
  };
  AnalysisDeclContextManager mgr(fd.getASTContext());
  mgr.getCFGBuildOptions().setAllAlwaysAdd();
  AnalysisDeclContext* ac = mgr.getContext(&fd);
  CFG* cfg = ac != nullptr ? ac->getCFG() : nullptr;
  if (cfg == nullptr) return std::nullopt;
  prepareCfg(*cfg);
  // The targets a block's branch assigns, and the successor where they are
  // assigned (the stream converted to true).
  auto branchInput = [&](const CFGBlock& b) -> std::pair<Set, const CFGBlock*> {
    if (b.succ_size() != 2) return {};
    const Expr* c = b.getLastCondition();
    if (c == nullptr) return {};
    bool negated = false;
    for (;;) {
      c = c->IgnoreParenImpCasts();
      if (const auto* w = dyn_cast<ExprWithCleanups>(c)) c = w->getSubExpr();
      else if (const auto* u = dyn_cast<UnaryOperator>(c); u != nullptr && u->getOpcode() == UO_LNot) {
        negated = !negated;
        c = u->getSubExpr();
      } else break;
    }
    // inputExpr takes std's `!` and the conversion to bool itself.
    if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(c); oc != nullptr && oc->getOperator() == OO_Exclaim)
      negated = !negated;
    Set out;
    if (auto in = inputExpr(c); in && !in->getline) {
      for (const Expr* t : in->targets)
        if (const VarDecl* vd = local(t)) out.insert(vd);
    } else if (auto q = stateQuery(c)) {
      // `in >> a; if (!in) return 0;`: the state of the stream, tested in
      // the whole condition of the if right after the reads, says whether
      // they all succeeded (failbit stays set until clear()).
      const auto* ifs = dyn_cast_or_null<IfStmt>(b.getTerminatorStmt());
      if (ifs == nullptr || ifs->getConditionVariable() != nullptr || ifs->getInit() != nullptr ||
          logicalCondition(ifs->getCond()) != logicalCondition(b.getLastCondition()))
        return {};
      out = readsBefore(ifs, q->stream);
      if (!q->goodWhenTrue) negated = !negated;
    }
    if (out.empty()) return {};
    auto it = b.succ_begin();
    if (negated) ++it;
    return {out, it->getReachableBlock()};
  };
  std::set<const VarDecl*> bad;
  auto transfer = [&](const CFGBlock& b, Set s, bool record) {
    for (const CFGElement& el : b) {
      auto cs = el.getAs<CFGStmt>();
      if (!cs) continue;
      const Stmt* st = cs->getStmt();
      if (const auto* ds = dyn_cast<DeclStmt>(st))
        for (const Decl* d : ds->decls())
          if (const auto* vd = dyn_cast<VarDecl>(d)) s.erase(vd);  // a new object each time
      if (const auto* bo = dyn_cast<BinaryOperator>(st); bo != nullptr && bo->getOpcode() == BO_Assign)
        if (const VarDecl* vd = local(bo->getLHS())) s.insert(vd);
      if (const auto* dr = dyn_cast<DeclRefExpr>(st); record && dr != nullptr && !targetRefs.contains(dr) &&
                                                      !assignedRefs.contains(dr))
        if (const auto* vd = dyn_cast<VarDecl>(dr->getDecl()); vd != nullptr && targets.contains(vd) && !s.contains(vd))
          bad.insert(vd);
    }
    return s;
  };
  const auto* order = ac->getAnalysis<PostOrderCFGView>();
  if (order == nullptr) return std::nullopt;
  // Assigned: the intersection over the paths in; the edge on which the
  // reads succeeded assigns what they read.
  auto entry = dataflow::mustEntries<Set>(
      *cfg, [&](const CFGBlock& b, const Set& s) { return transfer(b, s, false); },
      [&](const CFGBlock& from, const CFGBlock& to, Set& s) {
        if (auto [assigned, at] = branchInput(from); at == &to) s.insert(assigned.begin(), assigned.end());
      });
  for (const CFGBlock* b : *order)
    if (auto it = entry.find(b); it != entry.end()) transfer(*b, it->second, true);
  for (const VarDecl* v : bad) targets.erase(v);
  return targets;
}

namespace {

// STN-260: the definition of a struct of C (a RecordDecl that is no C++
// class, not a union), or nullptr. In C++ (STN-17), an aggregate that is
// the same struct: no bases, nothing virtual, no default member
// initializers or reference fields, its default construction and its
// copies trivial (no user-provided constructor or assignment), not a
// lambda or a std type. Its fields are then written and read as in C.
const RecordDecl* cStructDefinition(QualType t) {
  const RecordDecl* rd = t.getCanonicalType()->getAsRecordDecl();
  if (rd == nullptr || rd->isUnion() || (rd = rd->getDefinition()) == nullptr) return nullptr;
  const auto* cxx = dyn_cast<CXXRecordDecl>(rd);
  if (cxx == nullptr) return rd;
  return cLikeAggregate(*cxx) ? rd : nullptr;
}

// STN-17: the element type of a std::array whose elements are scalars, a
// std::array of such, or an array of such: the whole is one part, written
// only by a call that fills all of it. nullptr for any other type.
const Type* stdArrayOfScalars(QualType t) {
  t = t.getCanonicalType().getUnqualifiedType();
  const auto* sd = dyn_cast_or_null<ClassTemplateSpecializationDecl>(t->getAsCXXRecordDecl());
  if (sd == nullptr || sd->getName() != "array" || !library::stdContext(*sd->getDeclContext()) ||
      sd->getTemplateArgs().size() != 2 || sd->getTemplateArgs()[0].getKind() != TemplateArgument::Type)
    return nullptr;
  QualType e = sd->getTemplateArgs()[0].getAsType().getCanonicalType();
  if (e.isConstQualified() || e.isVolatileQualified()) return nullptr;
  std::function<bool(QualType)> scalars = [&](QualType x) {
    x = x.getCanonicalType();
    if (x.isConstQualified() || x.isVolatileQualified()) return false;
    if (x->isIntegralOrEnumerationType() || x->isRealFloatingType()) return true;
    if (const auto* at = dyn_cast<ConstantArrayType>(x.getTypePtr())) return scalars(at->getElementType());
    return stdArrayOfScalars(x) != nullptr;
  };
  return scalars(e) ? e.getTypePtr() : nullptr;
}

// STN-17: skrivs varje del av en variabel innan den läses?
// Delarna: "" för en skalär, fälten för en struct med bara skalära fält och
// arrayer av skalärer (inga baser, ingen union). Andra typer följs inte
// (nullopt).
std::optional<std::set<std::string>> initParts(QualType t) {
  t = t.getCanonicalType().getUnqualifiedType();
  if (t->isIntegralOrEnumerationType() || t->isRealFloatingType()) return std::set<std::string>{""};
  // En array av skalärer är en del; bara en loop som fyller den (eller
  // ett T&-argument) skriver den.
  if (const auto* at = dyn_cast<ConstantArrayType>(t.getTypePtr())) {
    QualType e = at->getElementType();
    if (!e.isConstQualified() && (e->isIntegralOrEnumerationType() || e->isRealFloatingType()))
      return std::set<std::string>{""};
    return std::nullopt;
  }
  // STN-260: a struct of C, field by field; a field that is a struct or
  // an array is one part, written whole (`s.inner = t;`).
  if (const RecordDecl* c = cStructDefinition(t)) {
    std::set<std::string> out;
    for (const FieldDecl* f : c->fields()) out.insert(f->getNameAsString());
    if (out.empty()) return std::nullopt;
    return out;
  }
  if (stdArrayOfScalars(t) != nullptr) return std::set<std::string>{""};
  const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
  if (rd == nullptr || !rd->hasDefinition()) return std::nullopt;
  rd = rd->getDefinition();
  if (rd->isUnion() || rd->getNumBases() != 0 || rd->isPolymorphic() || !rd->isTriviallyCopyable() || rd->field_empty())
    return std::nullopt;
  std::set<std::string> out;
  for (const FieldDecl* f : rd->fields()) {
    QualType ft = f->getType();
    // An array of scalars is one part, written by a loop that fills it;
    // not in a std type, whose fields are no user's (std::array).
    if (const auto* at = dyn_cast<ConstantArrayType>(ft.getCanonicalType().getTypePtr())) {
      if (library::inStdNamespace(*rd)) return std::nullopt;
      ft = at->getElementType();
    }
    if (!(ft->isIntegralOrEnumerationType() || ft->isRealFloatingType()) || ft.isConstQualified()) return std::nullopt;
    out.insert(f->getNameAsString());
  }
  return out;
}

// Ett anrop av egen kod där argumentet arg binds direkt till en parameter
// `T&` (T utan const, samma typ som variabeln): parameterns index, annars nullopt.
std::optional<unsigned> outArgument(const CallExpr& c, const Expr* arg, QualType varType) {
  if (isa<CXXOperatorCallExpr>(c)) return std::nullopt;
  const FunctionDecl* fd = c.getDirectCallee();
  if (fd == nullptr || pork::library::systemDeclaration(*fd)) return std::nullopt;
  if (const auto* md = dyn_cast<CXXMethodDecl>(fd); md != nullptr && md->isVirtual()) return std::nullopt;
  for (unsigned i = 0; i < c.getNumArgs() && i < fd->getNumParams(); ++i) {
    if (c.getArg(i) != arg) continue;
    QualType pt = fd->getParamDecl(i)->getType();
    const auto* ref = pt->getAs<LValueReferenceType>();
    if (ref == nullptr || ref->getPointeeType().isConstQualified()) return std::nullopt;
    ASTContext& ctx = fd->getASTContext();
    if (!ctx.hasSameUnqualifiedType(ref->getPointeeType(), varType.getNonReferenceType())) return std::nullopt;
    return i;
  }
  return std::nullopt;
}

// STN-17, the out-pointer form: a call of own code where the argument is
// `&x` (arg) for a parameter `T*` (T not const, the variable's type): the
// parameter's index, otherwise nullopt.
std::optional<unsigned> outPointerArgument(const CallExpr& c, const Expr* arg, QualType varType) {
  if (isa<CXXOperatorCallExpr>(c)) return std::nullopt;
  const FunctionDecl* fd = c.getDirectCallee();
  if (fd == nullptr || pork::library::systemDeclaration(*fd)) return std::nullopt;
  if (const auto* md = dyn_cast<CXXMethodDecl>(fd); md != nullptr && md->isVirtual()) return std::nullopt;
  for (unsigned i = 0; i < c.getNumArgs() && i < fd->getNumParams(); ++i) {
    if (c.getArg(i)->IgnoreParens() != arg) continue;
    const auto* ptr = fd->getParamDecl(i)->getType()->getAs<PointerType>();
    if (ptr == nullptr || ptr->getPointeeType().isConstQualified()) return std::nullopt;
    if (!fd->getASTContext().hasSameUnqualifiedType(ptr->getPointeeType(), varType)) return std::nullopt;
    return i;
  }
  return std::nullopt;
}

// The local x of `&x` (through parentheses), or nullptr.
const DeclRefExpr* addressOf(const Expr* e) {
  const auto* u = dyn_cast<UnaryOperator>(e->IgnoreParens());
  if (u == nullptr || u->getOpcode() != UO_AddrOf) return nullptr;
  return dyn_cast<DeclRefExpr>(u->getSubExpr()->IgnoreParens());
}

struct InitTarget {
  std::set<std::string> parts;
  bool local = false;  // lokal utan initierare (anroparen); annars en parameter
  // STN-17, the out-pointer form: a `T*` parameter, written and read only
  // as `*p` and `p->f`.
  bool pointer = false;
};

struct OutArg {
  const DeclRefExpr* ref;
  const CallExpr* call;
  unsigned index;
  bool written;  // variabeln var redan helt skriven: inget krav på den anropade
};

// STN-17: an out-argument call that writes only these parts of the local
// (to find the parts the caller needs from it), instead of all of it.
struct PartialCall {
  const CallExpr* call = nullptr;
  const VarDecl* var = nullptr;
  std::set<std::string> parts;
};

struct InitResult {
  std::map<const VarDecl*, std::string> violation;  // första användningen före skrivning
  std::set<const VarDecl*> unwrittenAtExit;          // någon del oskriven vid utgången
  // the parts written on every normal path to the exit
  std::map<const VarDecl*, std::set<std::string>> writtenAtExit;
  // A parameter whose array part is written element by element: no error
  // (a write reads nothing), but the part is not written; the reason, for
  // a caller that needs that part.
  std::map<const VarDecl*, std::string> elementNote;
  std::vector<OutArg> outArgs;                       // lokal som T&-argument där den inte är skriven
  std::set<const UnaryOperator*> outAddresses;       // `&x` given to an out pointer
  std::set<const VarDecl*> byLoop;                   // skrivs av en loop som alltid går
  // Undantaget (STN-17): skalärer som får sitt värde genom en lokal pekare (`int* p =
  // &x; *p = 1;`, adressen `&x`) eller genom en const lokal lambda som fångar
  // dem med `&` och skriver dem på varje väg (fångsten). Gäller bara om x
  // saknar violation.
  std::map<const VarDecl*, std::set<const UnaryOperator*>> viaPointer;
  std::map<const VarDecl*, std::set<const LambdaExpr*>> viaLambda;
  bool cfg = true;
};

}  // namespace

// Framåt i CFG:n: skrivna delar = snittet över föregångarna. En skrivning är
// `v = e` (hela, skalär), `v.f = e` (fältet) och, för en lokal, ett T&-argument
// till egen kod (outArgument; om det håller avgör den anropades paramInit).
// Allt annat som nämner v (en läsning, `v += 1`, `++v`, ett annat argument, en
// lambdafångst) kräver att det det når är skrivet. En lokals deklaration nollar.
// Nämner s variabeln v (också i en lambda)?
bool mentions(const Stmt* s, const VarDecl* v) {
  if (s == nullptr) return false;
  if (const auto* d = dyn_cast<DeclRefExpr>(s); d != nullptr && d->getDecl() == v) return true;
  if (const auto* le = dyn_cast<LambdaExpr>(s)) {
    for (const LambdaCapture& c : le->captures())
      if (c.capturesVariable() && c.getCapturedVar() == v) return true;
    return mentions(le->getBody(), v);
  }
  return std::ranges::any_of(s->children(), [&](const Stmt* k) { return mentions(k, v); });
}

namespace {

// Kan s lämna loopvarvet eller loopen (break, continue, return, goto, throw)?
bool mayJump(const Stmt* s) {
  if (s == nullptr || isa<LambdaExpr>(s)) return false;
  if (isa<BreakStmt, ContinueStmt, ReturnStmt, GotoStmt, IndirectGotoStmt, CXXThrowExpr, CoreturnStmt>(s)) return true;
  return std::ranges::any_of(s->children(), [](const Stmt* k) { return mayJump(k); });
}

// i förekommer i s bara som en läsning (lvalue-till-rvalue).
bool onlyRead(const Stmt* s, const VarDecl* i) {
  if (s == nullptr) return true;
  if (const auto* c = dyn_cast<ImplicitCastExpr>(s); c != nullptr && c->getCastKind() == CK_LValueToRValue)
    if (const auto* d = dyn_cast<DeclRefExpr>(c->getSubExpr()->IgnoreParens()); d != nullptr && d->getDecl() == i)
      return true;
  if (const auto* d = dyn_cast<DeclRefExpr>(s); d != nullptr && d->getDecl() == i) return false;
  if (const auto* le = dyn_cast<LambdaExpr>(s)) {
    for (const LambdaCapture& c : le->captures())
      if (c.capturesVariable() && c.getCapturedVar() == i && c.getCaptureKind() == LCK_ByRef) return false;
    return onlyRead(le->getBody(), i);
  }
  return std::ranges::all_of(s->children(), [&](const Stmt* k) { return onlyRead(k, i); });
}

// `for (int i = c0; i < c1; ++i)` (eller `<=`, `i++`) med heltals-
// konstanter c0 < c1 (c0 <= c1 för `<=`) och i bara läst i kroppen går minst
// ett varv. Står en tilldelning `x = e` (x en skalär) eller `a[i] = e` (a en
// array med N element, c0 == 0, gränsen N) överst i kroppen, utan hopp och
// utan att x eller a nämns före den eller i e (a inte alls i loopen utom
// där, och inget hopp alls i kroppen), är variabeln skriven efter loopen. Den räknas då som skriven redan
// vid loopens initiering: inget läser den i loopen före tilldelningen.
std::set<std::pair<const VarDecl*, std::string>> loopWrites(const ForStmt& f,
                                                            const std::map<const VarDecl*, InitTarget>& targets,
                                                            ASTContext& ctx) {
  std::set<std::pair<const VarDecl*, std::string>> out;
  const auto* ds = dyn_cast_or_null<DeclStmt>(f.getInit());
  const auto* i = ds != nullptr && ds->isSingleDecl() ? dyn_cast<VarDecl>(ds->getSingleDecl()) : nullptr;
  if (i == nullptr || !i->getType()->isIntegerType() || i->getInit() == nullptr || f.getConditionVariable() != nullptr)
    return out;
  std::optional<llvm::APSInt> c0 = i->getInit()->getIntegerConstantExpr(ctx);
  const auto* cond = dyn_cast_or_null<BinaryOperator>(f.getCond() != nullptr ? f.getCond()->IgnoreParenImpCasts() : nullptr);
  if (!c0 || cond == nullptr || (cond->getOpcode() != BO_LT && cond->getOpcode() != BO_LE)) return out;
  const auto* lhs = dyn_cast<DeclRefExpr>(cond->getLHS()->IgnoreParenImpCasts());
  std::optional<llvm::APSInt> c1 = cond->getRHS()->getIntegerConstantExpr(ctx);
  if (lhs == nullptr || lhs->getDecl() != i || !c1) return out;
  int64_t lo = c0->getExtValue(), hi = c1->getExtValue();
  bool lessThan = cond->getOpcode() == BO_LT;
  if (lessThan ? !(lo < hi) : !(lo <= hi)) return out;
  const auto* inc = dyn_cast_or_null<UnaryOperator>(f.getInc() != nullptr ? f.getInc()->IgnoreParens() : nullptr);
  const auto* incVar = inc != nullptr && inc->isIncrementOp() ? dyn_cast<DeclRefExpr>(inc->getSubExpr()->IgnoreParens()) : nullptr;
  if (incVar == nullptr || incVar->getDecl() != i || !onlyRead(f.getBody(), i)) return out;
  std::vector<const Stmt*> body;
  if (const auto* cs = dyn_cast_or_null<CompoundStmt>(f.getBody())) body.assign(cs->body_begin(), cs->body_end());
  else if (f.getBody() != nullptr) body.push_back(f.getBody());
  for (std::size_t k = 0; k < body.size(); ++k) {
    const auto* e = dyn_cast<Expr>(body[k]);
    const auto* bo = e != nullptr ? dyn_cast<BinaryOperator>(e->IgnoreParens()) : nullptr;
    if (bo != nullptr && bo->getOpcode() == BO_Assign) {
      const Expr* l = bo->getLHS()->IgnoreParens();
      const VarDecl* v = nullptr;
      std::string part;  // "" the whole variable, else the array field it fills
      bool ok = false;
      if (const auto* d = dyn_cast<DeclRefExpr>(l)) {
        v = dyn_cast<VarDecl>(d->getDecl());
        ok = v != nullptr && targets.contains(v) && !targets.at(v).pointer && !v->getType()->getAsArrayTypeUnsafe() &&
             targets.at(v).parts == std::set<std::string>{""};
      } else if (const auto* as = dyn_cast<ArraySubscriptExpr>(l)) {
        const Expr* arrayBase = as->getBase()->IgnoreParenImpCasts();
        const auto* base = dyn_cast<DeclRefExpr>(arrayBase);
        const auto* idx = dyn_cast<DeclRefExpr>(as->getIdx()->IgnoreParenImpCasts());
        v = base != nullptr ? dyn_cast<VarDecl>(base->getDecl()) : nullptr;
        const ConstantArrayType* at = nullptr;
        if (v != nullptr && targets.contains(v) && !targets.at(v).pointer)
          at = ctx.getAsConstantArrayType(v->getType().getNonReferenceType());
        else
          v = nullptr;
        // STN-17: an array field of a struct, `x.f[i]`, or through an out
        // pointer, `p->f[i]` or `(*p).f[i]`: the loop writes that field.
        if (const auto* m = dyn_cast<MemberExpr>(arrayBase); m != nullptr && isa<FieldDecl>(m->getMemberDecl())) {
          const Expr* owner = m->getBase()->IgnoreParenImpCasts();
          bool throughPointer = m->isArrow();
          if (const auto* u = dyn_cast<UnaryOperator>(owner); !throughPointer && u != nullptr && u->getOpcode() == UO_Deref) {
            owner = u->getSubExpr()->IgnoreParenImpCasts();
            throughPointer = true;
          }
          const auto* od = dyn_cast<DeclRefExpr>(owner);
          const auto* ov = od != nullptr ? dyn_cast<VarDecl>(od->getDecl()) : nullptr;
          const std::string field = m->getMemberDecl()->getNameAsString();
          const auto* fat = ctx.getAsConstantArrayType(m->getType());
          if (ov != nullptr && targets.contains(ov) && targets.at(ov).pointer == throughPointer &&
              targets.at(ov).parts.contains(field) && fat != nullptr) {
            v = ov;
            part = field;
            at = fat;
          }
        }
        if (at != nullptr && v != nullptr && idx != nullptr && idx->getDecl() == i) {
          int64_t n = static_cast<int64_t>(at->getSize().getZExtValue());
          ok = lo == 0 && (lessThan ? hi == n : hi == n - 1);
          // a nämns bara här i loopen.
          int count = 0;
          std::function<void(const Stmt*)> c = [&](const Stmt* x) {
            if (x == nullptr) return;
            if (const auto* d = dyn_cast<DeclRefExpr>(x); d != nullptr && d->getDecl() == v) ++count;
            if (const auto* le = dyn_cast<LambdaExpr>(x)) {
              for (const LambdaCapture& cap : le->captures())
                if (cap.capturesVariable() && cap.getCapturedVar() == v) count += 2;
              c(le->getBody());
              return;
            }
            for (const Stmt* y : x->children()) c(y);
          };
          c(&f);
          // Varje varv ska nå tilldelningen och loopen gå till slutet: inget
          // hopp någonstans i kroppen (ett break efter tilldelningen lämnar resten).
          ok = ok && count == 1 && !mayJump(f.getBody());
        }
      }
      if (ok && !mentions(bo->getRHS(), v) && !mentions(f.getCond(), v) && !mentions(f.getInc(), v) &&
          std::ranges::none_of(body.begin(), body.begin() + static_cast<std::ptrdiff_t>(k),
                               [&](const Stmt* p) { return mentions(p, v); }))
        out.insert({v, part});
    }
    if (mayJump(body[k])) break;  // efter ett möjligt hopp: inte säkert varje varv
  }
  return out;
}

// Ett anrop som std.txt säger fyller sitt intervall (`fills`) över
// hela arrayen a: `std::fill(std::begin(a), std::end(a), v)` eller
// `std::ranges::fill(a, v)`. Ger a och namnen på a i intervallet.
std::optional<std::pair<const VarDecl*, std::vector<const DeclRefExpr*>>> fillsWhole(
    const CallExpr& c, const std::map<const VarDecl*, InitTarget>& targets, const LoanSummaries* lib) {
  const FunctionDecl* fd = c.getDirectCallee();
  if (lib == nullptr || fd == nullptr || pork::library::projectDeclaration(*fd))
    return std::nullopt;
  auto array = [&](const Expr* e) -> const DeclRefExpr* {
    const auto* d = dyn_cast<DeclRefExpr>(e->IgnoreParenImpCasts());
    const auto* v = d != nullptr ? dyn_cast<VarDecl>(d->getDecl()) : nullptr;
    if (v == nullptr || !targets.contains(v)) return nullptr;
    QualType t = v->getType().getNonReferenceType();
    return t->isConstantArrayType() || stdArrayOfScalars(t) != nullptr ? d : nullptr;
  };
  // [array.members]: `a.fill(u)` is fill_n(begin(), N, u), every element of
  // the std::array a.
  if (const auto* mc = dyn_cast<CXXMemberCallExpr>(&c)) {
    const CXXMethodDecl* md = mc->getMethodDecl();
    if (md != nullptr && md->getIdentifier() != nullptr && md->getName() == "fill" && mc->getNumArgs() == 1 &&
        stdArrayOfScalars(md->getThisType()->getPointeeType()) != nullptr)
      if (const DeclRefExpr* d = array(mc->getImplicitObjectArgument()))
        return std::pair{cast<VarDecl>(d->getDecl()), std::vector<const DeclRefExpr*>{d}};
    return std::nullopt;
  }
  LoanRule rule = libraryRule(*lib, fd);
  if (rule.origin.empty() || !rule.fills) return std::nullopt;
  unsigned off = 0;  // niebloid: operator() på objektet std::ranges::fill
  if (const auto* md = dyn_cast<CXXMethodDecl>(fd); md != nullptr && objectMember(md) && isa<CXXOperatorCallExpr>(c)) off = 1;
  // std::begin(a) and std::end(a), or a.begin() and a.end() of a std::array.
  auto ends = [&](const Expr* e, const char* name) -> const DeclRefExpr* {
    const auto* call = dyn_cast<CallExpr>(e->IgnoreParenImpCasts());
    const FunctionDecl* f = call != nullptr ? call->getDirectCallee() : nullptr;
    if (f == nullptr) return nullptr;
    if (const auto* mc = dyn_cast<CXXMemberCallExpr>(call)) {
      const DeclRefExpr* d = array(mc->getImplicitObjectArgument());
      return d != nullptr && mc->getNumArgs() == 0 && stdArrayOfScalars(d->getType()) != nullptr &&
                     f->getIdentifier() != nullptr &&
                     f->getName() == llvm::StringRef(name).drop_front(llvm::StringRef("std::").size())
                 ? d
                 : nullptr;
    }
    if (call->getNumArgs() != 1 || f->getQualifiedNameAsString() != name) return nullptr;
    return array(call->getArg(0));
  };
  if (c.getNumArgs() < off + 1) return std::nullopt;
  // Intervallformen (range,...): första argumentet är arrayen själv, not a
  // C array decayed to a pointer (`std::fill_n(a, 2, v)`: a position).
  const auto* decay = dyn_cast<ImplicitCastExpr>(c.getArg(off)->IgnoreParens());
  bool decayed = decay != nullptr && decay->getCastKind() == CK_ArrayToPointerDecay;
  if (const DeclRefExpr* d = decayed ? nullptr : array(c.getArg(off)))
    return std::pair{cast<VarDecl>(d->getDecl()), std::vector<const DeclRefExpr*>{d}};
  // The counted form, reachCount(0,1) (fill_n, generate_n): first is the
  // start of a (std::begin(a), a.begin(), or a C array a itself) and the
  // count is exactly the length N of a: a constant, `a.size()` or
  // `std::size(a)`. A shorter count leaves elements unwritten, a longer one
  // is no fill of a.
  if (c.getNumArgs() >= off + 2 &&
      std::ranges::find(rule.reachCount, std::pair<unsigned, unsigned>{0, 1}) != rule.reachCount.end()) {
    const DeclRefExpr* b = ends(c.getArg(off), "std::begin");
    if (b == nullptr) {
      const auto* d = dyn_cast<DeclRefExpr>(c.getArg(off)->IgnoreParenImpCasts());
      if (d != nullptr && d->getType()->isConstantArrayType()) b = array(d);
    }
    if (b == nullptr) return std::nullopt;
    const auto* v = cast<VarDecl>(b->getDecl());
    QualType t = v->getType().getNonReferenceType().getCanonicalType();
    std::optional<llvm::APInt> n;
    if (const auto* at = dyn_cast<ConstantArrayType>(t.getTypePtr())) n = at->getSize();
    else if (const auto* sd = dyn_cast_or_null<ClassTemplateSpecializationDecl>(t->getAsCXXRecordDecl());
             sd != nullptr && sd->getTemplateArgs().size() == 2 &&
             sd->getTemplateArgs()[1].getKind() == TemplateArgument::Integral)
      n = sd->getTemplateArgs()[1].getAsIntegral();
    if (!n) return std::nullopt;
    // The count the algorithm gets is the argument converted to its count
    // parameter (`std::fill_n<int*, bool>(a, 3, v)` gets true, 1): that
    // type shall be an integer type that holds N (bool holds 0 and 1).
    const ASTContext& ctx = v->getASTContext();
    const Expr* converted = c.getArg(off + 1);
    QualType ct = converted->getType().getCanonicalType();
    if (!ct->isIntegerType() || ct->isEnumeralType()) return std::nullopt;
    unsigned width = ctx.getIntWidth(ct);
    if (ct->isSignedIntegerType()) --width;
    if (n->getActiveBits() > width) return std::nullopt;
    const Expr* count = converted->IgnoreParenImpCasts();
    std::vector<const DeclRefExpr*> refs{b};
    bool exact = false;
    // `a.size()` or `std::size(a)` first: they may also be constants, and
    // then the a in them is no read.
    if (const auto* sc = dyn_cast<CallExpr>(count); sc != nullptr && sc->getDirectCallee() != nullptr) {
      const DeclRefExpr* of = nullptr;
      if (const auto* mc = dyn_cast<CXXMemberCallExpr>(sc); mc != nullptr && mc->getNumArgs() == 0 &&
                                                            sc->getDirectCallee()->getIdentifier() != nullptr &&
                                                            sc->getDirectCallee()->getName() == "size")
        of = array(mc->getImplicitObjectArgument());
      else if (sc->getNumArgs() == 1 && sc->getDirectCallee()->getQualifiedNameAsString() == "std::size")
        of = array(sc->getArg(0));
      exact = of != nullptr && of->getDecl() == v;
      if (exact) refs.push_back(of);
    }
    if (!exact && !isa<CallExpr>(count))
      if (auto k = converted->getIntegerConstantExpr(ctx))  // all bits, any width
        exact = !k->isNegative() && llvm::APSInt::isSameValue(*k, llvm::APSInt(*n, true));
    if (!exact) return std::nullopt;
    return std::pair{v, refs};
  }
  // Iteratorformen: interval(0,1) är [std::begin(a), std::end(a)).
  if (c.getNumArgs() < off + 2 || std::ranges::find(rule.intervals, std::pair<unsigned, unsigned>{0, 1}) == rule.intervals.end())
    return std::nullopt;
  const DeclRefExpr* b = ends(c.getArg(off), "std::begin");
  const DeclRefExpr* e = ends(c.getArg(off + 1), "std::end");
  if (b == nullptr || e == nullptr || b->getDecl() != e->getDecl()) return std::nullopt;
  return std::pair{cast<VarDecl>(b->getDecl()), std::vector<const DeclRefExpr*>{b, e}};
}

InitResult initialization(const FunctionDecl& fd, const std::map<const VarDecl*, InitTarget>& targets,
                          const LoanSummaries* lib, const PartialCall* partial = nullptr) {
  InitResult res;
  if (targets.empty()) return res;
  AnalysisDeclContextManager mgr(fd.getASTContext());
  mgr.getCFGBuildOptions().setAllAlwaysAdd();
  AnalysisDeclContext* ac = mgr.getContext(&fd);
  CFG* cfg = ac != nullptr ? ac->getCFG() : nullptr;
  const auto* order = ac != nullptr ? ac->getAnalysis<PostOrderCFGView>() : nullptr;
  if (cfg == nullptr || order == nullptr) {
    res.cfg = false;
    return res;
  }
  prepareCfg(*cfg);
  ParentMap& pm = ac->getParentMap();
  std::map<const DeclStmt*, std::set<std::pair<const VarDecl*, std::string>>> loopInit;
  std::map<const CallExpr*, const VarDecl*> fillCalls;
  std::set<const DeclRefExpr*> fillRefs;
  std::function<void(const Stmt*)> loops = [&](const Stmt* st) {
    if (st == nullptr || isa<LambdaExpr>(st)) return;
    if (const auto* c = dyn_cast<CallExpr>(st)) {
      if (auto w = fillsWhole(*c, targets, lib); w) {
        fillCalls[c] = w->first;
        fillRefs.insert(w->second.begin(), w->second.end());
      } else if (auto m = wholeWrite(*c); m && targets.contains(m->first)) {  // STN-17: memset, memcpy
        fillCalls[c] = m->first;
        fillRefs.insert(m->second);
      }
    }
    if (const auto* f = dyn_cast<ForStmt>(st))
      if (auto w = loopWrites(*f, targets, fd.getASTContext()); !w.empty()) {
        loopInit[cast<DeclStmt>(f->getInit())] = w;
        for (const auto& [v, part] : w)
          if (part.empty()) res.byLoop.insert(v);
      }
    for (const Stmt* k : st->children()) loops(k);
  };
  loops(fd.getBody());
  auto up = [&](const Stmt* s) {
    const Stmt* p = pm.getParent(s);
    while (p != nullptr && (isa<ParenExpr>(p) || (isa<ImplicitCastExpr>(p) && cast<ImplicitCastExpr>(p)->getCastKind() == CK_NoOp))) {
      s = p;
      p = pm.getParent(p);
    }
    return std::pair{s, p};
  };
  // STN-17, ett medvetet undantag: två snäva former där en lokal skalär x utan
  // initierare får sitt värde. Pekaren eller lambdan skriver x på varje väg
  // innan x läses, och det kontrollerar analysen av oinitierade värden.
  //  - `T* p = &x;` med p en lokal pekare som bara används som `*p = e` och
  //    som läsningen `*p` (inte pekas om, kopieras, skickas eller fångas).
  //  - `const auto f = [&x] { ... };` som bara anropas direkt (`f()`), och
  //    vars kropp skriver x på varje väg innan den läser den.
  // Allt annat som nämner p eller f gör att formen inte gäller.
  std::map<const VarDecl*, const VarDecl*> pointerTo;            // p -> x
  std::map<const VarDecl*, const LambdaExpr*> lambdaOf;          // f -> lambdan
  std::map<const LambdaExpr*, std::set<const VarDecl*>> lambdaInits;  // lambdan -> x den skriver
  std::set<const Expr*> aliasRefs;                                // x i `&x` och i fångsten
  std::map<const UnaryOperator*, const VarDecl*> addrOf;
  auto scalarTarget = [&](const Expr* e) -> const VarDecl* {
    const auto* d = dyn_cast<DeclRefExpr>(e->IgnoreParenImpCasts());
    const auto* v = d != nullptr ? dyn_cast<VarDecl>(d->getDecl()) : nullptr;
    return v != nullptr && targets.contains(v) && targets.at(v).local && targets.at(v).parts == std::set<std::string>{""} &&
                   !v->getType()->isArrayType()
               ? v
               : nullptr;
  };
  // Varje förekomst av v i kroppen klarar `ok`; ingen i en lambda.
  auto usesOnly = [&](const VarDecl* v, const std::function<bool(const DeclRefExpr*)>& ok) {
    bool good = true;
    std::function<void(const Stmt*, bool)> walk = [&](const Stmt* st, bool inLambda) {
      if (st == nullptr || !good) return;
      if (const auto* le = dyn_cast<LambdaExpr>(st)) {
        for (const LambdaCapture& c : le->captures())
          if (c.capturesVariable() && c.getCapturedVar() == v) good = false;
        walk(le->getBody(), true);
        return;
      }
      if (const auto* d = dyn_cast<DeclRefExpr>(st); d != nullptr && d->getDecl() == v && (inLambda || !ok(d))) good = false;
      for (const Stmt* k : st->children()) walk(k, inLambda);
    };
    walk(fd.getBody(), false);
    return good;
  };
  std::function<void(const Stmt*)> aliases = [&](const Stmt* st) {
    if (st == nullptr || isa<LambdaExpr>(st)) return;
    if (const auto* ds = dyn_cast<DeclStmt>(st); ds != nullptr && ds->isSingleDecl())
      if (const auto* v = dyn_cast<VarDecl>(ds->getSingleDecl()); v != nullptr && v->hasLocalStorage() && v->getInit() != nullptr) {
        const Expr* init = v->getInit()->IgnoreParenImpCasts();
        const auto* addr = dyn_cast<UnaryOperator>(init);
        if (v->getType()->isPointerType() && addr != nullptr && addr->getOpcode() == UO_AddrOf)
          if (const VarDecl* x = scalarTarget(addr->getSubExpr());
              x != nullptr && usesOnly(v, [&](const DeclRefExpr* d) {
                // p bara som operanden till `*`, och `*p` skrivs med = eller läses.
                auto [pc, pp] = up(d);
                const auto* cast = dyn_cast_or_null<ImplicitCastExpr>(pp);
                const Stmt* deref = cast != nullptr && cast->getCastKind() == CK_LValueToRValue ? up(cast).second : nullptr;
                const auto* u = dyn_cast_or_null<UnaryOperator>(deref);
                if (u == nullptr || u->getOpcode() != UO_Deref) return false;
                auto [uc, upar] = up(u);
                if (const auto* bo = dyn_cast_or_null<BinaryOperator>(upar);
                    bo != nullptr && bo->getOpcode() == BO_Assign && bo->getLHS()->IgnoreParens() == uc)
                  return true;
                const auto* rd = dyn_cast_or_null<ImplicitCastExpr>(upar);
                return rd != nullptr && rd->getCastKind() == CK_LValueToRValue;
              })) {
            pointerTo[v] = x;
            aliasRefs.insert(addr->getSubExpr()->IgnoreParens());
            addrOf[addr] = x;
          }
        const auto* le = dyn_cast<LambdaExpr>(v->getInit()->IgnoreImplicit());
        if (le != nullptr && v->getType().isConstQualified() && !le->isMutable() &&
            usesOnly(v, [&](const DeclRefExpr* d) {
              // f bara som objektet i ett direkt anrop `f(...)`.
              auto [fc, fp] = up(d);
              const auto* oc = dyn_cast_or_null<CXXOperatorCallExpr>(fp);
              return oc != nullptr && oc->getOperator() == OO_Call && oc->getNumArgs() >= 1 &&
                     oc->getArg(0)->IgnoreParenImpCasts() == d;
            })) {
          std::map<const VarDecl*, InitTarget> inner;
          for (const LambdaCapture& c : le->captures())
            if (c.capturesVariable() && c.getCaptureKind() == LCK_ByRef)
              if (const auto* x = dyn_cast<VarDecl>(c.getCapturedVar()); x != nullptr && targets.contains(x) &&
                                                                       targets.at(x).local &&
                                                                       targets.at(x).parts == std::set<std::string>{""} &&
                                                                       !x->getType()->isArrayType())
                inner[x] = {{""}, false};
          if (!inner.empty()) {
            InitResult body = initialization(*le->getCallOperator(), inner, lib);
            for (const auto& [x, t] : inner)
              if (body.cfg && !body.violation.contains(x) && !body.unwrittenAtExit.contains(x)) {
                lambdaOf[v] = le;
                lambdaInits[le].insert(x);
              }
          }
        }
      }
    for (const Stmt* k : st->children()) aliases(k);
  };
  if (std::ranges::any_of(targets, [](const auto& t) { return t.second.local; })) aliases(fd.getBody());
  // Fångstens initierare (`x` i `[&x]`) i en sådan lambda läser inget.
  for (const auto& [le, xs] : lambdaInits)
    for (const Expr* ci : le->capture_inits())
      if (const auto* d = ci != nullptr ? dyn_cast<DeclRefExpr>(ci->IgnoreParenImpCasts()) : nullptr;
          d != nullptr && xs.contains(dyn_cast<VarDecl>(d->getDecl())))
        aliasRefs.insert(d);
  auto target = [&](const Expr* e) -> const VarDecl* {
    const auto* d = dyn_cast<DeclRefExpr>(e->IgnoreParens());
    const auto* v = d != nullptr ? dyn_cast<VarDecl>(d->getDecl()) : nullptr;
    return v != nullptr && targets.contains(v) && !targets.at(v).pointer ? v : nullptr;
  };
  // STN-17, the out-pointer form: the pointer target p of `*p` (e is the
  // dereference), or nullptr.
  auto pointee = [&](const Expr* e) -> const VarDecl* {
    const auto* u = dyn_cast<UnaryOperator>(e->IgnoreParens());
    if (u == nullptr || u->getOpcode() != UO_Deref) return nullptr;
    const auto* d = dyn_cast<DeclRefExpr>(u->getSubExpr()->IgnoreParenImpCasts());
    const auto* v = d != nullptr ? dyn_cast<VarDecl>(d->getDecl()) : nullptr;
    return v != nullptr && targets.contains(v) && targets.at(v).pointer ? v : nullptr;
  };
  // The pointer target and field of `p->f` or `(*p).f`.
  auto pointeeField = [&](const Expr* e) -> std::optional<std::pair<const VarDecl*, std::string>> {
    const auto* m = dyn_cast<MemberExpr>(e->IgnoreParens());
    if (m == nullptr) return std::nullopt;
    const VarDecl* v = nullptr;
    if (m->isArrow()) {
      const auto* d = dyn_cast<DeclRefExpr>(m->getBase()->IgnoreParenImpCasts());
      v = d != nullptr ? dyn_cast<VarDecl>(d->getDecl()) : nullptr;
      if (v != nullptr && !(targets.contains(v) && targets.at(v).pointer)) v = nullptr;
    } else {
      v = pointee(m->getBase());
    }
    if (v == nullptr) return std::nullopt;
    return std::pair<const VarDecl*, std::string>{v, m->getMemberDecl()->getNameAsString()};
  };
  // STN-17: only the destination of an implicit trivial assignment is
  // write-only. Visit every use on the right before committing the write.
  auto trivialAssign = [&](const Stmt* st) -> const CXXOperatorCallExpr* {
    const auto* op = dyn_cast_or_null<CXXOperatorCallExpr>(st);
    if (!op || op->getOperator() != OO_Equal || op->getNumArgs() != 2) return nullptr;
    const auto* method = dyn_cast_or_null<CXXMethodDecl>(op->getDirectCallee());
    if (!method || !method->isImplicit() || !method->isTrivial() ||
        !(method->isCopyAssignmentOperator() || method->isMoveAssignmentOperator())) return nullptr;
    return op;
  };
  // The local or the `T&` out parameter (`out = e`, STN-17) that an
  // implicit trivial assignment writes whole.
  auto assignedStruct = [&](const Stmt* st) -> const VarDecl* {
    const CXXOperatorCallExpr* op = trivialAssign(st);
    const VarDecl* v = op != nullptr ? target(op->getArg(0)) : nullptr;
    return v && !targets.at(v).parts.contains("") ? v : nullptr;
  };
  using Part = std::pair<const VarDecl*, std::string>;
  using Set = std::set<Part>;
  auto all = [&](Set& s, const VarDecl* v) {
    for (const std::string& p : targets.at(v).parts) s.insert({v, p});
  };
  auto has = [&](const Set& s, const VarDecl* v) {
    return std::ranges::all_of(targets.at(v).parts, [&](const std::string& p) { return s.contains({v, p}); });
  };
  // An out-argument call writes all of v, or the parts of partial.
  auto outWrite = [&](Set& s, const CallExpr* call, const VarDecl* v) {
    if (partial == nullptr || partial->call != call || partial->var != v) return all(s, v);
    for (const std::string& p : partial->parts) s.insert({v, p});
  };
  auto transfer = [&](const CFGBlock& b, Set s, bool record) {
    for (const CFGElement& el : b) {
      auto cs = el.getAs<CFGStmt>();
      if (!cs) continue;
      const Stmt* st = cs->getStmt();
      if (const auto* ds = dyn_cast<DeclStmt>(st))
        for (const Decl* d : ds->decls())
          if (const auto* v = dyn_cast<VarDecl>(d); v != nullptr && targets.contains(v))
            std::erase_if(s, [&](const Part& p) { return p.first == v; });
      if (const auto* ds = dyn_cast<DeclStmt>(st))
        if (auto it = loopInit.find(ds); it != loopInit.end())
          for (const auto& [v, part] : it->second) {
            if (part.empty()) all(s, v);
            else s.insert({v, part});
          }
      if (const auto* le = dyn_cast<LambdaExpr>(st))
        for (const LambdaCapture& c : le->captures())
          if (c.capturesVariable())
            if (const auto* v = dyn_cast<VarDecl>(c.getCapturedVar()); v != nullptr && targets.contains(v) && record &&
                                                                     !res.violation.contains(v)) {
              if (auto it = lambdaInits.find(le); it != lambdaInits.end() && it->second.contains(v)) {
                res.viaLambda[v].insert(le);  // pekare/lambda: anropet skriver v
                continue;
              }
              res.violation[v] = "is captured by a lambda";
            }
      // Undantaget (STN-17): `f()` för en sådan lambda skriver det den initierar.
      if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(st); oc != nullptr && oc->getOperator() == OO_Call && oc->getNumArgs() >= 1)
        if (const auto* d = dyn_cast<DeclRefExpr>(oc->getArg(0)->IgnoreParenImpCasts()))
          if (auto it = lambdaOf.find(dyn_cast<VarDecl>(d->getDecl())); it != lambdaOf.end())
            for (const VarDecl* x : lambdaInits.at(it->second)) all(s, x);
      // Undantaget (STN-17): `*p = e` skriver x; `*p` läst kräver att x är skriven.
      if (const auto* bo = dyn_cast<BinaryOperator>(st); bo != nullptr && bo->getOpcode() == BO_Assign)
        if (const auto* u = dyn_cast<UnaryOperator>(bo->getLHS()->IgnoreParens()); u != nullptr && u->getOpcode() == UO_Deref)
          if (const auto* d = dyn_cast<DeclRefExpr>(u->getSubExpr()->IgnoreParenImpCasts()))
            if (auto it = pointerTo.find(dyn_cast<VarDecl>(d->getDecl())); it != pointerTo.end()) all(s, it->second);
      if (const auto* c = dyn_cast<ImplicitCastExpr>(st); c != nullptr && c->getCastKind() == CK_LValueToRValue)
        if (const auto* u = dyn_cast<UnaryOperator>(c->getSubExpr()->IgnoreParens()); u != nullptr && u->getOpcode() == UO_Deref)
          if (const auto* d = dyn_cast<DeclRefExpr>(u->getSubExpr()->IgnoreParenImpCasts()))
            if (auto it = pointerTo.find(dyn_cast<VarDecl>(d->getDecl()));
                it != pointerTo.end() && record && !has(s, it->second) && !res.violation.contains(it->second))
              res.violation[it->second] = "reads '" + it->second->getNameAsString() + "' through '" +
                                          d->getDecl()->getNameAsString() + "' before writing it";
      if (const auto* u = dyn_cast<UnaryOperator>(st); u != nullptr && record && addrOf.contains(u))
        res.viaPointer[addrOf.at(u)].insert(u);
      if (const auto* bo = dyn_cast<BinaryOperator>(st); bo != nullptr && bo->getOpcode() == BO_Assign) {
        const Expr* lhs = bo->getLHS()->IgnoreParens();
        if (const VarDecl* v = target(lhs); v != nullptr && targets.at(v).parts.contains("")) all(s, v);
        // STN-260: `q = p` for a struct of C writes every field of q.
        if (const VarDecl* v = target(lhs); v != nullptr && cStructDefinition(v->getType()) != nullptr) all(s, v);
        if (const auto* m = dyn_cast<MemberExpr>(lhs); m != nullptr && !m->isArrow())
          if (const VarDecl* v = target(m->getBase()))
            s.insert({v, m->getMemberDecl()->getNameAsString()});
      }
      if (const VarDecl* dst = assignedStruct(st)) all(s, dst);
      // STN-260 in C++: `q.in = p` with a trivial operator= writes the field.
      if (const CXXOperatorCallExpr* op = trivialAssign(st))
        if (const auto* m = dyn_cast<MemberExpr>(op->getArg(0)->IgnoreParens()); m != nullptr && !m->isArrow())
          if (const VarDecl* v = target(m->getBase()); v != nullptr && cStructDefinition(v->getType()) != nullptr)
            s.insert({v, m->getMemberDecl()->getNameAsString()});
      // STN-17, the out-pointer form: `*p = e` writes all of it, `p->f = e`
      // and `(*p).f = e` the field (after the right operand).
      if (const auto* bo = dyn_cast<BinaryOperator>(st); bo != nullptr && bo->getOpcode() == BO_Assign) {
        if (const VarDecl* p = pointee(bo->getLHS())) all(s, p);
        if (auto f = pointeeField(bo->getLHS())) s.insert(*f);
      }
      if (const CXXOperatorCallExpr* op = trivialAssign(st)) {
        if (const VarDecl* p = pointee(op->getArg(0))) all(s, p);
        if (auto f = pointeeField(op->getArg(0))) s.insert(*f);  // `p->in = v` in C++
      }
      if (const auto* call = dyn_cast<CallExpr>(st); call != nullptr && fillCalls.contains(call))
        all(s, fillCalls.at(call));
      if (const auto* call = dyn_cast<CallExpr>(st))
        for (const Expr* a : call->arguments())
          if (const DeclRefExpr* x = addressOf(a))
            if (const VarDecl* v = target(x); v != nullptr && targets.at(v).local)
              if (auto i = outPointerArgument(*call, a->IgnoreParens(), v->getType())) {
                if (record) {
                  res.outArgs.push_back({x, call, *i, has(s, v)});
                  res.outAddresses.insert(cast<UnaryOperator>(a->IgnoreParens()));
                }
                outWrite(s, call, v);
              }
      if (const auto* call = dyn_cast<CallExpr>(st))
        for (const Expr* a : call->arguments())
          if (const VarDecl* v = target(a); v != nullptr && targets.at(v).local)
            if (outArgument(*call, a, v->getType())) {
              if (record)
                res.outArgs.push_back(
                    {cast<DeclRefExpr>(a->IgnoreParens()), call, *outArgument(*call, a, v->getType()), has(s, v)});
              outWrite(s, call, v);
            }
      const auto* d = dyn_cast<DeclRefExpr>(st);
      // STN-17, the out-pointer form: p only as `*p` or `p->f` (or `(*p).f`),
      // written with `=` or read; a read needs what it reads written.
      if (const auto* pv = d != nullptr ? dyn_cast<VarDecl>(d->getDecl()) : nullptr;
          pv != nullptr && targets.contains(pv) && targets.at(pv).pointer) {
        if (!record || res.violation.contains(pv)) continue;
        const std::string name = pv->getNameAsString();
        auto misuse = [&] {
          res.violation[pv] = "uses '" + name + "' other than as '*" + name + "' or '" + name +
                              "->f' (an out pointer is not stored, passed on, compared or offset)";
        };
        auto [dc, dp] = up(d);
        const auto* lr = dyn_cast_or_null<ImplicitCastExpr>(dp);
        if (lr == nullptr || lr->getCastKind() != CK_LValueToRValue) {
          misuse();
          continue;
        }
        const Stmt* above = up(lr).second;
        const Expr* place = nullptr;
        std::set<std::string> needed = targets.at(pv).parts;
        std::string what = "'*" + name + "'";
        if (const auto* u = dyn_cast_or_null<UnaryOperator>(above); u != nullptr && u->getOpcode() == UO_Deref) {
          place = u;
          if (const auto* m = dyn_cast_or_null<MemberExpr>(up(u).second); m != nullptr && !m->isArrow()) place = m;
        } else if (const auto* m = dyn_cast_or_null<MemberExpr>(above); m != nullptr && m->isArrow()) {
          place = m;
        }
        if (place == nullptr) {
          misuse();
          continue;
        }
        if (const auto* m = dyn_cast<MemberExpr>(place)) {
          needed = {m->getMemberDecl()->getNameAsString()};
          what = "'" + name + "->" + *needed.begin() + "'";
        }
        // Up through the fields of a nested struct: `p->inner.x`.
        const Expr* top = place;
        bool nested = false;
        for (auto [c, par] = up(top); isa_and_nonnull<MemberExpr>(par) && !cast<MemberExpr>(par)->isArrow();
             std::tie(c, par) = up(top)) {
          top = cast<MemberExpr>(par);
          nested = true;
        }
        auto [tc, tp] = up(top);
        const auto* bo = dyn_cast_or_null<BinaryOperator>(tp);
        const auto* op = dyn_cast_or_null<CXXOperatorCallExpr>(tp);
        bool lhs = (bo != nullptr && bo->isAssignmentOp() && bo->getLHS()->IgnoreParens() == tc) ||
                   (op != nullptr && trivialAssign(op) != nullptr && op->getArg(0)->IgnoreParens() == tc);
        bool plainWrite = lhs && !nested && (op != nullptr || bo->getOpcode() == BO_Assign);
        if (plainWrite) continue;  // written at the assignment
        const auto* use = dyn_cast_or_null<ImplicitCastExpr>(tp);
        const auto* step = dyn_cast_or_null<UnaryOperator>(tp);
        // An array field indexed, `p->f[k]`: a use of the field, which a
        // loop that fills it writes (loopWrites); one element alone does not.
        const auto* element = use != nullptr && use->getCastKind() == CK_ArrayToPointerDecay
                                  ? dyn_cast_or_null<ArraySubscriptExpr>(up(use).second)
                                  : nullptr;
        if (element != nullptr && element->getBase()->IgnoreParens() != use) element = nullptr;
        bool read = lhs || (use != nullptr && use->getCastKind() == CK_LValueToRValue) ||
                    (step != nullptr && step->isIncrementDecrementOp()) || element != nullptr;
        if (!read) {
          misuse();
          continue;
        }
        if (element != nullptr && !std::ranges::all_of(needed, [&](const std::string& f) { return s.contains({pv, f}); })) {
          const auto* bo2 = dyn_cast_or_null<BinaryOperator>(up(element).second);
          if (bo2 != nullptr && bo2->isAssignmentOp() && bo2->getLHS()->IgnoreParens() == up(element).first)
            res.elementNote.try_emplace(pv, "writes single elements of " + what + " (only a loop that fills it counts)");
          else
            res.violation[pv] = "reads " + what + " before writing it";
          continue;
        }
        if (nested && lhs && !std::ranges::all_of(needed, [&](const std::string& f) { return s.contains({pv, f}); })) {
          res.violation[pv] = "writes a field of " + what + " before " + what +
                              " is written whole (a struct field is written whole, STN-260)";
          continue;
        }
        if (!std::ranges::all_of(needed, [&](const std::string& f) { return s.contains({pv, f}); }))
          res.violation[pv] = "reads " + what + " before writing it";
        continue;
      }
      const VarDecl* v = d != nullptr ? target(d) : nullptr;
      if (v == nullptr || fillRefs.contains(d)) continue;  // intervallet i en fill läses inte
      if (aliasRefs.contains(d)) continue;                // pekare/lambda: `&x`, fångsten `[&x]`
      auto [child, parent] = up(d);
      if (assignedStruct(parent) == v && cast<CXXOperatorCallExpr>(parent)->getArg(0)->IgnoreParens() == d)
        continue;
      // Skrivningar och utargument hanteras vid sin förälder ovan.
      if (const auto* bo = dyn_cast_or_null<BinaryOperator>(parent);
          bo != nullptr && bo->getOpcode() == BO_Assign && bo->getLHS()->IgnoreParens() == child &&
          (targets.at(v).parts.contains("") || cStructDefinition(v->getType()) != nullptr))
        continue;
      if (const auto* call = dyn_cast_or_null<CallExpr>(parent); call != nullptr && targets.at(v).local)
        if (std::ranges::any_of(call->arguments(), [&](const Expr* a) { return a == child; }) &&
            outArgument(*call, cast<Expr>(child), v->getType()))
          continue;
      if (const auto* u = dyn_cast_or_null<UnaryOperator>(parent);
          u != nullptr && u->getOpcode() == UO_AddrOf && targets.at(v).local)
        if (const auto* call = dyn_cast_or_null<CallExpr>(up(u).second);
            call != nullptr && outPointerArgument(*call, u, v->getType()))
          continue;  // `f(&x)` to an out pointer: written at the call
      std::set<std::string> needed = targets.at(v).parts;
      // an element written in an array part of a parameter (elementNote)
      bool elementOnly = false;
      auto elementWrite = [&](std::string why) {
        if (targets.at(v).local) {
          res.violation[v] = std::move(why);
        } else {
          res.elementNote.try_emplace(v, std::move(why));
          elementOnly = true;
        }
      };
      if (const auto* m = dyn_cast_or_null<MemberExpr>(parent); m != nullptr && !m->isArrow()) {
        auto [mchild, mparent] = up(m);
        std::string field = m->getMemberDecl()->getNameAsString();
        if (const auto* bo = dyn_cast_or_null<BinaryOperator>(mparent);
            bo != nullptr && bo->getOpcode() == BO_Assign && bo->getLHS()->IgnoreParens() == mchild)
          continue;  // v.f = e
        if (const CXXOperatorCallExpr* op = trivialAssign(mparent);
            op != nullptr && op->getArg(0)->IgnoreParens() == mchild && cStructDefinition(v->getType()) != nullptr)
          continue;  // v.in = e in C++ (STN-260), written at the assignment
        if (const auto* c = dyn_cast_or_null<ImplicitCastExpr>(mparent); c != nullptr && c->getCastKind() == CK_LValueToRValue)
          needed = {field};
        // `x.f[k]`, an array field indexed: a use of the field (written by a
        // loop that fills it, loopWrites); one element alone does not write it.
        if (const auto* c = dyn_cast_or_null<ImplicitCastExpr>(mparent);
            c != nullptr && c->getCastKind() == CK_ArrayToPointerDecay && targets.at(v).parts.contains(field))
          if (const auto* as = dyn_cast_or_null<ArraySubscriptExpr>(up(c).second);
              as != nullptr && as->getBase()->IgnoreParens() == c) {
            needed = {field};
            if (const auto* bo = dyn_cast_or_null<BinaryOperator>(up(as).second);
                bo != nullptr && bo->isAssignmentOp() && bo->getLHS()->IgnoreParens() == up(as).first && record &&
                !s.contains({v, field}) && !res.violation.contains(v))
              elementWrite("writes single elements of '" + v->getNameAsString() + "." + field +
                           "' (only a loop that fills it counts)");
          }
        // STN-260: a field of a nested struct of C. Reading `s.inner.x`
        // needs `s.inner` written; writing it is no write of `s.inner`,
        // which is written whole.
        if (const auto* inner = dyn_cast_or_null<MemberExpr>(mparent);
            inner != nullptr && !inner->isArrow() && cStructDefinition(v->getType()) != nullptr) {
          auto [ichild, iparent] = up(inner);
          if (const auto* bo = dyn_cast_or_null<BinaryOperator>(iparent);
              bo != nullptr && bo->isAssignmentOp() && bo->getLHS()->IgnoreParens() == ichild && record &&
              !s.contains({v, field}) && !res.violation.contains(v))
            res.violation[v] = "writes a field of '" + v->getNameAsString() + "." + field + "' before '" +
                               v->getNameAsString() + "." + field +
                               "' is written whole (a struct field is written whole, STN-260)";
          needed = {field};
        }
      }
      bool ok = std::ranges::all_of(needed, [&](const std::string& p) { return s.contains({v, p}); });
      if (elementOnly) continue;
      // STN-17 (memset): en struct som följs som en enda del ("") är skriven
      // helt; läsningen av ett fält i den är då också skriven.
      if (!ok && targets.at(v).parts.contains("") && s.contains({v, ""})) ok = true;
      // `a[k] = e` utanför en loop som fyller a skriver ett element.
      if (const auto* c = dyn_cast_or_null<ImplicitCastExpr>(parent);
          !ok && record && !res.violation.contains(v) && c != nullptr && c->getCastKind() == CK_ArrayToPointerDecay)
        if (const auto* as = dyn_cast_or_null<ArraySubscriptExpr>(up(c).second))
          if (const auto* bo = dyn_cast_or_null<BinaryOperator>(up(as).second);
              bo != nullptr && bo->getOpcode() == BO_Assign && bo->getLHS()->IgnoreParens() == up(as).first)
            elementWrite("writes single elements of '" + v->getNameAsString() +
                         "' (only a loop that fills it counts)");
      if (elementOnly) continue;
      // STN-17: en memset som inte skriver hela v (fel storlek).
      if (!ok && record && !res.violation.contains(v)) {
        const Stmt* x = child;
        const Stmt* above = parent;
        while (above != nullptr && (isa<ImplicitCastExpr, ParenExpr>(above) ||
                                    (isa<UnaryOperator>(above) && cast<UnaryOperator>(above)->getOpcode() == UO_AddrOf))) {
          auto next = up(cast<Expr>(above));
          x = next.first;
          above = next.second;
        }
        if (const auto* call = dyn_cast_or_null<CallExpr>(above);
            call != nullptr && byteFunction(*call) && call->getArg(0) == x)
          res.violation[v] = "writes only part of '" + v->getNameAsString() + "' with " +
                             call->getDirectCallee()->getName().str() + " (the size shall be sizeof " +
                             v->getNameAsString() + " or sizeof(T) of its type; STN-17, " +
                             call->getDirectCallee()->getName().str() + " of a whole object)";
      }
      // STN-260: `init(&s)` before every field of a struct of C is
      // written, as `init(&x)` for an int (STN-17).
      // `memcpy(&a, &s, ...)` reads s: that reason below.
      auto byteSource = [&](const UnaryOperator* u) {
        const Stmt* above = up(u).second;
        while (isa_and_nonnull<ImplicitCastExpr, ParenExpr>(above)) above = up(above).second;
        const auto* call = dyn_cast_or_null<CallExpr>(above);
        return call != nullptr && byteFunction(*call);
      };
      if (const auto* u = dyn_cast_or_null<UnaryOperator>(parent);
          !ok && record && !res.violation.contains(v) && u != nullptr && u->getOpcode() == UO_AddrOf &&
          cStructDefinition(v->getType()) != nullptr && !byteSource(u))
        res.violation[v] = "takes the address of '" + v->getNameAsString() +
                           "' before every field is written (as for an int, STN-17)";
      if (!ok && record && !res.violation.contains(v)) {
        std::string what = needed.size() == 1 && !needed.begin()->empty() ? "'" + v->getNameAsString() + "." + *needed.begin() + "'"
                                                                          : "'" + v->getNameAsString() + "'";
        res.violation[v] = "reads " + what + " before writing it";
      }
    }
    return s;
  };
  // Written: the intersection over the paths in. A block that ends in a
  // call that does not return (a failed assert's __assert_fail, abort, a
  // [[noreturn]] function, which STN-113 holds to that) reaches the exit
  // in the CFG, but it is no return: the path writes everything there.
  auto entry = dataflow::mustEntries<Set>(
      *cfg, [&](const CFGBlock& b, const Set& s) { return transfer(b, s, false); },
      [&](const CFGBlock& from, const CFGBlock& to, Set& s) {
        if (from.hasNoReturnElement() && &to == &cfg->getExit())
          for (const auto& [v, t] : targets) all(s, v);
      });
  for (const CFGBlock* b : *order)
    if (auto it = entry.find(b); it != entry.end()) transfer(*b, it->second, true);
  if (auto exit = entry.find(&cfg->getExit()); exit != entry.end())
    for (const auto& [v, t] : targets) {
      if (!has(exit->second, v)) res.unwrittenAtExit.insert(v);
      for (const std::string& p : t.parts)
        if (exit->second.contains({v, p})) res.writtenAtExit[v].insert(p);
    }
  return res;
}

}  // namespace

LocalInit localInitialization(const FunctionDecl& fd, const LoanSummaries* lib) {
  LocalInit li;
  if (!fd.hasBody()) return li;
  std::map<const VarDecl*, InitTarget> targets;
  // STN-17 (memset över hela objektet): en lokal som en memset skriver helt
  // följs som en enda del också när dess fält inte är skalärer (en struct i
  // en struct, en array): bara en skrivning av hela objektet räknas.
  std::set<const VarDecl*> memsetTargets;
  std::function<void(const Stmt*)> memsets = [&](const Stmt* st) {
    if (st == nullptr || isa<LambdaExpr>(st)) return;
    if (const auto* c = dyn_cast<CallExpr>(st))
      if (auto m = wholeWrite(*c)) memsetTargets.insert(m->first);
    if (const auto* c = dyn_cast<CallExpr>(st))  // memcpy: källan ska ha ett värde
      if (auto m = memcpyWhole(*c); m && m->y != nullptr) memsetTargets.insert(m->y);
    for (const Stmt* k : st->children()) memsets(k);
  };
  memsets(fd.getBody());
  std::function<void(const Stmt*)> walk = [&](const Stmt* st) {
    if (st == nullptr || isa<LambdaExpr>(st)) return;
    if (const auto* ds = dyn_cast<DeclStmt>(st))
      for (const Decl* d : ds->decls())
        if (const auto* v = dyn_cast<VarDecl>(d);
            v != nullptr && v->hasLocalStorage() && !isa<ParmVarDecl, DecompositionDecl>(v) && v->getDeclContext() == &fd &&
            !v->getType()->isReferenceType()) {
          QualType t = v->getType();
          bool scalar = t->isIntegralOrEnumerationType() || t->isRealFloatingType();
          const auto* ce = v->getInit() != nullptr ? dyn_cast<CXXConstructExpr>(v->getInit()->IgnoreImplicit()) : nullptr;
          bool trivialStruct = ce != nullptr && ce->getConstructor()->isDefaultConstructor() &&
                               ce->getConstructor()->isTrivial() && !ce->requiresZeroInitialization();
          bool array = v->getType()->isConstantArrayType() && v->getInit() == nullptr;
          bool cStruct = cStructDefinition(t) != nullptr && v->getInit() == nullptr;  // STN-260
          if ((scalar && v->getInit() == nullptr) || (!scalar && trivialStruct) || array || cStruct) {
            if (auto parts = initParts(t)) targets[v] = {*parts, true};
            else if (memsetTargets.contains(v) && t.isTriviallyCopyableType(fd.getASTContext()))
              targets[v] = {{""}, true};
          }
        }
    for (const Stmt* k : st->children()) walk(k);
  };
  walk(fd.getBody());
  if (targets.empty()) return li;
  InitResult r = initialization(fd, targets, lib);
  li.cfg = r.cfg;
  for (const auto& [v, t] : targets) {
    bool scalar = v->getType()->isIntegralOrEnumerationType() || v->getType()->isRealFloatingType();
    if (!scalar && !r.violation.contains(v)) li.structs.insert(v);
    if (!scalar && r.violation.contains(v)) li.why[v] = r.violation.at(v);
    if (scalar && r.byLoop.contains(v) && !r.violation.contains(v)) li.loopScalars.insert(v);
    if (!scalar || r.violation.contains(v)) continue;
    if (auto it = r.viaPointer.find(v); it != r.viaPointer.end()) {
      li.aliasScalars.insert(v);
      li.aliasAddresses.insert(it->second.begin(), it->second.end());
    }
    if (auto it = r.viaLambda.find(v); it != r.viaLambda.end()) {
      li.aliasScalars.insert(v);
      for (const LambdaExpr* le : it->second) li.aliasCaptures.insert({le, v});
    }
  }
  // STN-17, the out-pointer form: `&x` there is no address taken before x
  // is assigned; the callee's paramInit decides (the condition below).
  li.aliasAddresses.insert(r.outAddresses.begin(), r.outAddresses.end());
  li.outArgs.insert(r.outAddresses.begin(), r.outAddresses.end());
  // STN-17, per part: a struct or array local with one out-argument call
  // needs from it only the parts its later uses need. The analysis is
  // monotone in what the call writes, so the smallest such set is found by
  // leaving out one part at a time while v stays free of violations; a
  // callee that writes at least those parts on every return will do.
  std::map<const VarDecl*, int> calls;
  for (const OutArg& a : r.outArgs) ++calls[cast<VarDecl>(a.ref->getDecl())];
  for (const OutArg& a : r.outArgs) {
    li.outArgs.insert(a.ref);
    if (a.written) continue;
    const FunctionDecl* callee = a.call->getDirectCallee();
    FunctionFacts::OutCall oc{usrOf(*callee), a.index,
                              "local variable '" + a.ref->getDecl()->getNameAsString() +
                                  "' without initializer is passed to '" + displayName(*callee) + "', which",
                              std::nullopt};
    const auto* v = cast<VarDecl>(a.ref->getDecl());
    bool scalar = v->getType()->isIntegralOrEnumerationType() || v->getType()->isRealFloatingType();
    if (!scalar && calls.at(v) == 1 && r.cfg && !r.violation.contains(v)) {
      std::set<std::string> need = targets.at(v).parts;
      for (const std::string& p : targets.at(v).parts) {
        PartialCall fewer{a.call, v, need};
        fewer.parts.erase(p);
        InitResult t = initialization(fd, targets, lib, &fewer);
        if (t.cfg && !t.violation.contains(v)) need = std::move(fewer.parts);
      }
      oc.parts = std::move(need);
    }
    li.conditions.push_back(std::move(oc));
  }
  return li;
}

}  // namespace localcheck

using namespace localcheck;

std::map<unsigned, std::string> parameterInitialization(const FunctionDecl& fd, const LoanSummaries* lib,
                                                        std::map<unsigned, std::set<std::string>>* writes) {
  std::map<unsigned, std::string> out;
  if (!fd.hasBody() || fd.isTemplated()) return out;
  std::map<const VarDecl*, InitTarget> targets;
  std::map<const VarDecl*, unsigned> index;
  for (unsigned i = 0; i < fd.getNumParams(); ++i) {
    const ParmVarDecl* p = fd.getParamDecl(i);
    // STN-17: a `T&` parameter, and (the out-pointer form) a `T*` one.
    const auto* ref = p->getType()->getAs<LValueReferenceType>();
    const auto* ptr = p->getType()->getAs<PointerType>();
    QualType pointee = ref != nullptr ? ref->getPointeeType() : ptr != nullptr ? ptr->getPointeeType() : QualType();
    if (pointee.isNull() || pointee.isConstQualified()) continue;
    if (auto parts = initParts(pointee)) {
      targets[p] = {*parts, false, ptr != nullptr};
      index[p] = i;
    }
  }
  if (targets.empty()) return out;
  InitResult r = initialization(fd, targets, lib);
  for (const auto& [v, i] : index) {
    std::string name = "'" + v->getNameAsString() + "'";
    if (!r.cfg) out[i] = "cannot be followed (no CFG)";
    else if (auto it = r.violation.find(v); it != r.violation.end()) out[i] = it->second;
    else if (r.unwrittenAtExit.contains(v)) {
      auto note = r.elementNote.find(v);
      out[i] = note != r.elementNote.end() ? note->second : "may return without writing all of " + name;
      // the parts it does write on every return, for a caller that needs
      // only those (LocalInit::conditions)
      if (writes != nullptr) {
        auto it = r.writtenAtExit.find(v);
        (*writes)[i] = it != r.writtenAtExit.end() ? it->second : std::set<std::string>{};
      }
    } else {
      out[i] = "";
    }
  }
  return out;
}

}  // namespace pork
