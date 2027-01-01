#include "LockedStatic.hpp"
#include "OwnerAssignment.hpp"
#include "FlowBuild.hpp"
#include "LibraryOrigin.hpp"
#include "StaticExtrema.hpp"
#include "VectorSwap.hpp"
#include "FlowTypeQueries.hpp"
#include "LocalTime.hpp"
#include "ScalarOwner.hpp"
#include "Assert.hpp"
#include "Memset.hpp"
#include "StdOutput.hpp"
#include "TemporaryFileOutput.hpp"
#include "ConditionalOutput.hpp"
#include "StringLiteralArg.hpp"
#include "TemplateArgs.hpp"

#include "Dispatch.hpp"
#include "EnumSwitch.hpp"
#include "FlowAggregates.hpp"
#include "Stacktrace.hpp"
#include "FieldId.hpp"
#include "FunctionPointer.hpp"
#include "StdFunctionLocals.hpp"
#include "StdThrows.hpp"
#include "LocalCheck.hpp"
#include "HandledExit.hpp"
#include "LoanCheck.hpp"
#include "Lookup.hpp"
#include "Intrinsics.hpp"
#include "VectorPlace.hpp"

#include <clang/AST/ExprCXX.h>
#include <clang/AST/ParentMap.h>
#include <clang/Basic/SourceManager.h>
#include <clang/Analysis/AnalysisDeclContext.h>
#include <clang/Analysis/CFG.h>

#include <functional>
#include <map>
#include <set>
#include <optional>

using namespace clang;

namespace pork {

namespace {

// Ett värde som kan skriva någon annanstans: en pekare, en iterator, en vy
// med skrivbara element, en klass med referens- eller pekarfält. En skrivning
// genom det syns inte som en plats, så flödet räknas inte ut.
// `seen`: the classes already looked at in this call. Only value fields and
// bases are followed, so a class met again has given "no" (a "yes" ends the
// search), and a type made of many copies of one class costs one look per
// class.
bool refLike(QualType t, std::set<const CXXRecordDecl*>& seen) {
  t = t.getNonReferenceType().getCanonicalType();
  if (t->isPointerType()) return !t->getPointeeType().isConstQualified();
  const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
  if (rd == nullptr || !rd->hasDefinition()) return false;
  rd = rd->getDefinition();
  std::string name = rd->getQualifiedNameAsString();
  if (name == "std::span" || name == "std::reference_wrapper" || name == "std::basic_string_view") {
    const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(rd);
    return spec == nullptr || spec->getTemplateArgs().size() == 0 ||
           spec->getTemplateArgs()[0].getKind() != TemplateArgument::Type ||
           !spec->getTemplateArgs()[0].getAsType().isConstQualified();
  }
  // Iteratorer: const_iterator pekar på const (operator* ger const T&).
  if (!lookupName(*rd, "iterator_category").empty()) {
    for (const NamedDecl* d : rd->lookup(rd->getASTContext().DeclarationNames.getCXXOperatorName(OO_Star)))
      if (const auto* m = dyn_cast<CXXMethodDecl>(d->getUnderlyingDecl()))
        return !m->getReturnType().getNonReferenceType().isConstQualified();
    return true;
  }
  // En egen klass är det också om ett fält eller en bas är det (en struct med
  // ett std::span<T>-fält). I std är fälten intern representation (vector
  // har pekare): där räknas bara typerna ovan.
  bool system = pork::library::systemDeclaration(*rd);
  // std::valarray owns the array its pointer field holds ([valarray.cons]):
  // a write through it is a write of the valarray itself; a
  // std::initializer_list's array is const ([support.initlist]): nothing is
  // written through it.
  if (system && (name == "std::valarray" || name == "std::initializer_list")) return false;
  if (!seen.insert(rd).second) return false;
  for (const FieldDecl* f : rd->fields()) {
    QualType ft = f->getType();
    if (ft->isReferenceType() || ft->isPointerType()) return true;
    if (!system && refLike(QualType(ft->getBaseElementTypeUnsafe(), 0), seen)) return true;
  }
  if (!system)
    for (const CXXBaseSpecifier& b : rd->bases())
      if (refLike(b.getType(), seen)) return true;
  return false;
}

bool refLike(QualType t) {
  std::set<const CXXRecordDecl*> seen;
  return refLike(t, seen);
}

// Is t, or does it hold (in a field, a base or an element of a class of the
// program), a std view or iterator class: std::basic_string_view, std::span,
// std::reference_wrapper or a class with iterator_category? Reading one reads
// its target inside a std call (v[0], v == w). A raw pointer does not count:
// a read through it is `*p` or `p->f`, which the flow sees.
// Is t itself (not a class that holds one) a std view or iterator class?
bool isView(QualType t) {
  t = t.getNonReferenceType().getCanonicalType();
  const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
  if (rd == nullptr || !rd->hasDefinition()) return false;
  rd = rd->getDefinition();
  std::string name = rd->getQualifiedNameAsString();
  if (name == "std::basic_string_view" || name == "std::span" || name == "std::reference_wrapper") return true;
  return !lookupName(*rd, "iterator_category").empty();
}

// Through fields (a reference field's class too) and bases at any depth;
// a class already being looked at adds nothing.
bool holdsView(QualType t, std::set<const CXXRecordDecl*>& open) {
  t = t.getNonReferenceType().getCanonicalType();
  while (const ArrayType* at = t->getAsArrayTypeUnsafe()) t = at->getElementType().getCanonicalType();
  const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
  if (rd == nullptr || !rd->hasDefinition()) return false;
  rd = rd->getDefinition();
  std::string name = rd->getQualifiedNameAsString();
  if (name == "std::basic_string_view" || name == "std::span" || name == "std::reference_wrapper") return true;
  if (!lookupName(*rd, "iterator_category").empty()) return true;
  if (pork::library::systemDeclaration(*rd) || !open.insert(rd).second) return false;
  for (const FieldDecl* f : rd->fields())
    if (holdsView(f->getType(), open)) return true;
  for (const CXXBaseSpecifier& b : rd->bases())
    if (holdsView(b.getType(), open)) return true;
  return false;
}

bool holdsView(QualType t) {
  std::set<const CXXRecordDecl*> open;
  return holdsView(t, open);
}

// STN-158: håller ett objekt av typen ett referensfält (också i ett fält,
// en bas eller ett element)? Flödet följer inte vad fältet når: en läsning
// genom det är en läsning av något annat än objektet.
bool holdsReference(QualType t, std::set<const CXXRecordDecl*>& seen) {
  t = t.getNonReferenceType().getCanonicalType();
  while (const ArrayType* at = t->getAsArrayTypeUnsafe()) t = at->getElementType().getCanonicalType();
  const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
  if (rd == nullptr || !rd->hasDefinition()) return false;
  rd = rd->getDefinition();
  if (!seen.insert(rd).second || rd->isLambda()) return false;  // lambdor: egen hantering
  if (const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(rd);
      spec != nullptr && pork::library::systemDeclaration(*rd)) {
    // A reference argument too: std::pair<const int&, const int&> from
    // std::minmax(a, b) (STN-39) holds references to a and b.
    for (QualType a : typeArguments(*spec))  // a pack too: std::tuple<R, int>
      if (a->isReferenceType() || holdsReference(a, seen)) return true;
    return false;
  }
  for (const FieldDecl* f : rd->fields())
    if (f->getType()->isReferenceType() || holdsReference(f->getType(), seen)) return true;
  for (const CXXBaseSpecifier& b : rd->bases())
    if (holdsReference(b.getType(), seen)) return true;
  return false;
}

bool holdsReference(QualType t) {
  std::set<const CXXRecordDecl*> seen;
  return holdsReference(t, seen);
}

// Kan metoden ändra något genom *this? En const-metod kan skriva genom ett
// referens- eller pekarfält (`game_.x = 1`): *this är då en utdata som för en
// icke-const metod, och anroparen ser skrivningen på objektets väg.
bool writesThis(const CXXMethodDecl& md) {
  return !md.isConst() || refLike(md.getASTContext().getCanonicalTagType(md.getParent()));
}

// An overloaded comparison operator declared in a system header.
bool stdComparison(const FunctionDecl& f) {
  switch (f.getOverloadedOperator()) {
    case OO_EqualEqual:
    case OO_ExclaimEqual:
    case OO_Less:
    case OO_LessEqual:
    case OO_Greater:
    case OO_GreaterEqual:
    case OO_Spaceship:
      return pork::library::systemDeclaration(f);
    default:
      return false;
  }
}

// En fångad variabel som parameter i lambdakroppens graf.
struct CaptureParam {
  const VarDecl* var;
  std::string name;
  bool byRef;
};

class Builder {
 public:
  Builder(const FunctionDecl& fd, const LoanSummaries* lib) : fd_(fd), lib_(lib) {}
  // Kroppen i en lokal lambda (anropsoperatorn) med fångsterna som
  // parametrar före lambdans egna (inget this: closure-objektet syns inte).
  Builder(const FunctionDecl& fd, const LoanSummaries* lib, std::vector<CaptureParam> caps)
      : fd_(fd), lib_(lib), lambdaBody_(true), caps_(std::move(caps)) {
    for (const CaptureParam& c : caps_) capNames_[c.var] = c.name;
  }

  OwningFields owners_;
  bool scalarOwner(QualType t) {
    return scalarOwnerField(t.getNonReferenceType()->getAsCXXRecordDecl(), owners_) != nullptr;
  }

  FlowGraph run() {
    if (!fd_.hasBody()) return fail("no body");
    if (const auto* d = dyn_cast<CXXDestructorDecl>(&fd_); d != nullptr && !emptyDestructor(*d)) return fail("destructor");
    params();
    requirements();
    if (!g_.unsupported.empty()) return g_;
    AnalysisDeclContextManager mgr(fd_.getASTContext());
    CFG::BuildOptions& opts = mgr.getCFGBuildOptions();
    opts.setAllAlwaysAdd();
    opts.AddInitializers = true;
    opts.AddImplicitDtors = true;
    opts.AddTemporaryDtors = true;
    AnalysisDeclContext* ac = mgr.getContext(&fd_);
    CFG* cfg = ac != nullptr ? ac->getCFG() : nullptr;
    if (cfg == nullptr) return fail("cannot build the control-flow graph");
    restoreCoveredSwitchDefaults(*cfg);
    pm_ = std::make_unique<ParentMap>(fd_.getBody());
    if (const auto* ctor = dyn_cast<CXXConstructorDecl>(&fd_))
      for (const CXXCtorInitializer* init : ctor->inits())
        if (init->getInit() != nullptr) pm_->addStmt(init->getInit());

    collectHandledExits(fd_.getBody());
    std::map<unsigned, unsigned> index;  // CFG-blockets id -> index i grafen
    for (const CFGBlock* b : *cfg) index.emplace(b->getBlockID(), static_cast<unsigned>(index.size()));
    g_.blocks.resize(index.size());
    g_.entry = index.at(cfg->getEntry().getBlockID());
    g_.exit = index.at(cfg->getExit().getBlockID());
    // Blocken i ordning efter id, baklänges (clang numrerar från utgången):
    // en lokal referens binds före användningen i källordning.
    std::vector<const CFGBlock*> order(cfg->begin(), cfg->end());
    std::ranges::sort(order, [](const CFGBlock* a, const CFGBlock* b) { return a->getBlockID() > b->getBlockID(); });
    // BRZ-2: a leading assert is a precondition, like PORK_PRE: the branch
    // to its failure (which ends the program) is no decision, so its
    // condition is no dependency, with and without NDEBUG. The edges into
    // the blocks of the failure are left out.
    const std::set<const Stmt*> failures = leadingAssertFailures();
    std::set<const CFGBlock*> failing;
    for (const CFGBlock* b : *cfg)
      for (const CFGElement& e : *b)
        if (auto cs = e.getAs<CFGStmt>(); cs && failures.contains(cs->getStmt())) failing.insert(b);
    for (const CFGBlock* b : order) {
      block_ = &g_.blocks[index.at(b->getBlockID())];
      throws_ = false;
      const Stmt* cond = b->getTerminatorCondition();
      if (const auto* ce = dyn_cast_or_null<Expr>(cond)) cond = ce->IgnoreParens();
      for (const CFGElement& e : *b) {
        element(e, cond);
        if (!g_.unsupported.empty()) return g_;
      }
      if (const auto* c = dyn_cast_or_null<Expr>(cond)) {
        block_->cond = eval(c);
        // Bara satsernas villkor: i `a && b` och `c ? x : y` är grenen en del av
        // ett värde, och det värdet har eller saknar verkan som helhet.
        if (isa_and_nonnull<IfStmt, WhileStmt, ForStmt, DoStmt, SwitchStmt, CXXForRangeStmt>(b->getTerminatorStmt()))
          block_->condNote = noteAt("the condition", c);
        if (const auto* sw = dyn_cast_or_null<SwitchStmt>(b->getTerminatorStmt())) {
          bool anyCase = false;
          for (const SwitchCase* sc = sw->getSwitchCaseList(); sc != nullptr; sc = sc->getNextSwitchCase())
            anyCase = anyCase || isa<CaseStmt>(sc);
          block_->condChoosesNothing = !anyCase;
        }
      }
      // SLV-249: the try dispatch of a handled declared exit chooses between
      // the block and the handlers by whether the call throws.
      if (const auto* t = dyn_cast_or_null<CXXTryStmt>(b->getTerminatorStmt()))
        if (auto it = handled_.find(t); it != handled_.end())
          raisedAt_.emplace_back(index.at(b->getBlockID()), it->second);
      // Ett kast (STN-83) är ingen normal retur: blocket leder ingenstans.
      if (!throws_)
        for (const CFGBlock::AdjacentBlock& s : b->succs())
          if (const CFGBlock* sb = s.getReachableBlock(); sb != nullptr && !failing.contains(sb))
            block_->succs.push_back(index.at(sb->getBlockID()));
      if (!g_.unsupported.empty()) return g_;
    }
    // SLV-249: without exception edges the CFG never reaches the try
    // dispatch. A block of its own right before the call decides, by what
    // decides that the call throws, between the call and the dispatch; the
    // handlers then see the state before the call, as at the throw. The
    // statements before the call in its block (those before the try) stay
    // in front of the decision.
    for (const auto& [dispatch, call] : raisedAt_) {
      auto id = callIds_.find(call);
      auto at = callAt_.find(call);
      if (id == callIds_.end() || at == callAt_.end()) return fail("try, catch or goto");
      const auto [block, pos] = at->second;
      const auto decide = static_cast<unsigned>(g_.blocks.size());
      unsigned callee = block;
      if (pos == 0) {
        for (FlowBlock& b : g_.blocks) std::ranges::replace(b.succs, block, decide);
        if (g_.entry == block) g_.entry = decide;
      } else {
        // Split: the call and what follows it move to a block of their own.
        FlowBlock& before = g_.blocks[block];
        FlowBlock rest;
        rest.stmts.assign(before.stmts.begin() + static_cast<std::ptrdiff_t>(pos), before.stmts.end());
        before.stmts.resize(pos);
        rest.cond = std::move(before.cond);
        rest.succs = std::move(before.succs);
        rest.condNote = std::move(before.condNote);
        rest.condChoosesNothing = before.condChoosesNothing;
        for (std::size_t k : before.unwindAfter)
          if (k > pos) rest.unwindAfter.insert(k - pos);
        std::erase_if(before.unwindAfter, [&](std::size_t k) { return k > pos; });
        before.cond.clear();
        before.condNote = {};
        before.condChoosesNothing = false;
        before.succs = {decide};
        callee = decide + 1;
        g_.blocks.push_back({});
        g_.blocks.push_back(std::move(rest));
      }
      if (pos == 0) g_.blocks.push_back({});
      FlowBlock& d = g_.blocks[decide];
      d.cond = {FlowValue::read(std::string(kRaisedPrefix) + std::to_string(id->second))};
      d.succs = {callee, dispatch};
    }
    return g_;
  }

 private:
  // SLV-249: the try blocks that handle a declared exit (HandledExit.hpp),
  // with the call whose exit they handle, and their handlers.
  void collectHandledExits(const Stmt* s) {
    if (s == nullptr) return;
    if (const auto* t = dyn_cast<CXXTryStmt>(s))
      if (const CallExpr* c = handledExitCall(*t)) {
        handled_.emplace(t, c);
        for (unsigned i = 0; i < t->getNumHandlers(); ++i) handlers_.insert(t->getHandler(i));
      }
    for (const Stmt* c : s->children()) collectHandledExits(c);
  }
  std::map<const CXXTryStmt*, const CallExpr*> handled_;
  std::set<const Stmt*> handlers_;
  std::vector<std::pair<unsigned, const CallExpr*>> raisedAt_;
  std::map<const CallExpr*, unsigned> callIds_;
  // a handled call: its block, and the number of statements before it there
  std::map<const CallExpr*, std::pair<unsigned, std::size_t>> callAt_;

  // The failure branch (the call that ends the program) of each assert
  // among the leading statements (the contract prologue of BRZ-1, SLV-32).
  std::set<const Stmt*> leadingAssertFailures() const {
    std::set<const Stmt*> out;
    const auto* body = dyn_cast_or_null<CompoundStmt>(fd_.getBody());
    if (body == nullptr) return out;
    const ASTContext& ctx = fd_.getASTContext();
    const SourceManager& sm = ctx.getSourceManager();
    for (const Stmt* s : body->body()) {
      if (assertMacro(s, sm, ctx.getLangOpts())) {
        const Stmt* x = s;
        if (const auto* e = dyn_cast<Expr>(x)) x = e->IgnoreParens();
        if (const auto* co = dyn_cast<ConditionalOperator>(x))
          if (const auto* call = dyn_cast<CallExpr>(co->getFalseExpr()->IgnoreParenImpCasts())) out.insert(call);
        continue;
      }
      if (exceptionalExit(s) || proofCondition(s) || disabledAssert(s, sm, ctx.getLangOpts()) ||
          preCondition(s) != nullptr || postCondition(s) || unchangedValue(s) != nullptr || flowRequirement(s) != nullptr)
        continue;
      break;
    }
    return out;
  }

  // BRZ-1: PORK_DEPENDS bland de inledande satserna (LocalCheck avvisar dem
  // på andra ställen). Platserna i flödets namn (place()).
  void requirements() {
    const auto* body = dyn_cast_or_null<CompoundStmt>(fd_.getBody());
    if (body == nullptr) return;
    auto shown = [](std::string p) {
      std::string out;
      bool skip = false;
      for (char c : p) {
        if (c == '@') skip = true;
        else if (c == '.' || c == '[') skip = false;
        if (!skip) out += c;
      }
      return out;
    };
    for (const CallExpr* c : leadingRequirements(fd_)) {
      bool result = false;
      flowRequirement(c, &result);
      FlowRequirement r;
      unsigned first = 0;
      if (result) {
        r.output = "return";
        if (fd_.getReturnType()->isVoidType()) r.error = "PORK_DEPENDS_RESULT: the function returns nothing";
      } else {
        first = 1;
        bool weak = false;
        auto p = c->getNumArgs() > 0 ? place(c->getArg(0), weak) : std::nullopt;
        if (!p) {
          r.error = "PORK_DEPENDS: argument 1 is not a parameter, a field path or a field of *this";
        } else {
          r.output = *p;
          outputParts(*p, c->getArg(0)->getType(), r.parts);
          std::string root = p->substr(0, std::min(p->find('.'), p->find('[')));
          auto it = std::ranges::find(g_.params, root);
          if (it == g_.params.end() || !g_.outputs[static_cast<std::size_t>(it - g_.params.begin())])
            r.error = "PORK_DEPENDS: '" + shown(*p) + "' is not an output";
        }
      }
      for (unsigned i = first; i < c->getNumArgs() && r.error.empty(); ++i) {
        bool weak = false;
        auto p = place(c->getArg(i), weak);
        std::string root = p ? p->substr(0, std::min(p->find('.'), p->find('['))) : "";
        if (!p || std::ranges::find(g_.params, root) == g_.params.end())
          r.error = "PORK_DEPENDS: argument " + std::to_string(i + 1) +
                    " is not a parameter, a field path or a field of *this";
        else
          r.allowed.push_back(*p);
      }
      g_.requirements.push_back(std::move(r));
    }
  }

  // Fälten i en utdata som är en struct, rekursivt för fält som själva
  // är structar (platserna som place() ger dem). Bara när structens värde är
  // just dess fält: inte en union, inga referensfält (en skrivning genom ett
  // sådant skriver något annat), inga namnlösa medlemmar, inga virtuella baser.
  // Basklassernas fält räknas med. Annars inga delar (helheten krävs).
  void outputParts(const std::string& place, QualType t, std::map<std::string, std::vector<std::string>>& parts) {
    t = t.getNonReferenceType().getCanonicalType();
    const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
    if (rd == nullptr || !rd->hasDefinition()) return;
    rd = rd->getDefinition();
    std::vector<const FieldDecl*> fields;
    if (!recordFields(*rd, fields) || fields.empty()) return;
    std::vector<std::string>& mine = parts[place];
    for (const FieldDecl* f : fields) {
      std::string child = place + "." + fieldId(*f);
      mine.push_back(child);
      outputParts(child, f->getType(), parts);
    }
  }

  static bool recordFields(const CXXRecordDecl& rd, std::vector<const FieldDecl*>& out) {
    if (rd.isUnion()) return false;
    for (const CXXBaseSpecifier& b : rd.bases()) {
      if (b.isVirtual()) return false;
      const CXXRecordDecl* base = b.getType()->getAsCXXRecordDecl();
      if (base == nullptr || !base->hasDefinition() || !recordFields(*base->getDefinition(), out)) return false;
    }
    for (const FieldDecl* f : rd.fields()) {
      if (f->isUnnamedBitField()) continue;  // inget värde
      if (f->isAnonymousStructOrUnion() || f->getName().empty() || f->getType()->isReferenceType()) return false;
      out.push_back(f);
    }
    return true;
  }

  // A parameter may have no field entries yet in the flow state. Make
  // those reads explicit when a trivial copy would otherwise read only
  // the root. Restrict this to direct, same-type, scalar-field copies.
  bool fieldwiseCopy(const VarDecl& dst, const Expr* init) {
    const auto* copy = dyn_cast<CXXConstructExpr>(init->IgnoreParenImpCasts());
    if (!copy || copy->getNumArgs() != 1 || !copy->getConstructor()->isCopyConstructor() ||
        !copy->getConstructor()->isTrivial() || !partwise(dst.getType())) return false;
    return copyParameter(dst, copy->getArg(0), initNote(dst));
  }

  bool parameterFields(const std::string& target, QualType type, const Expr* rhs, std::vector<FlowStmt>& out) {
    return aggregates::parameterFields(fd_, [this](const Expr* e) { return place(e); }, target, type, rhs, out);
  }

  bool copyParameter(const VarDecl& dst, const Expr* rhs, const FlowNote& note) {
    const std::string target = localName(&dst);
    std::vector<FlowStmt> parts;
    if (!parameterFields(target, dst.getType(), rhs, parts)) return false;
    block_->stmts.push_back({FlowStmt::Kind::assign, target, {}, {}, note, false});
    for (FlowStmt& st : parts) block_->stmts.push_back(std::move(st));
    return true;
  }

  // En klammerinitiering av ett aggregat (`S s{a, b}`, `s = S{a, b}`)
  // skriver varje fält för sig: först hela platsen utan beroenden (alla fält
  // skrivs strax), sedan fält i <- element i, nästlade aggregat rekursivt och
  // basernas fält under samma plats. Satserna efter den första är delar av
  // den (FlowStmt::part, BRZ-7). false: inte en sådan lista, som förut
  // (unionen av elementen i eval).
  //
  // Elementen beräknas först (anrop i dem blir satser före skrivningarna).
  // Läser något element målet (`s = S{s.y, s.x}`) skulle fältsatserna läsa
  // redan skrivna fält: då som förut.
  bool fieldwiseList(const std::string& target, const Expr* init, const FlowNote& note, bool local = false) {
    auto plan = aggregates::planList(fd_.getASTContext(), target, init, local);
    if (!plan) return false;
    std::vector<FlowStmt> parts;
    for (const auto& [name, e, field] : *plan) {
      if (field && e) {
        const auto* c = dyn_cast<CXXConstructExpr>(e->IgnoreParenImpCasts());
        if (c && c->getNumArgs() == 1 && c->getConstructor()->isCopyConstructor() &&
            c->getConstructor()->isTrivial() && parameterFields(name, field->getType(), c->getArg(0), parts))
          continue;
      }
      parts.push_back({FlowStmt::Kind::assign, name, e ? eval(e) : FlowValues{}, {}, {},
                       field && e && partwise(field->getType()), true});
    }
    auto overlaps = [&](const std::string& q) {
      auto in = [](const std::string& a, const std::string& b) {
        return a == b || (a.size() > b.size() && a.starts_with(b) && (a[b.size()] == '.' || a[b.size()] == '['));
      };
      return in(q, target) || in(target, q);
    };
    for (const FlowStmt& st : parts)
      for (const FlowValue& v : st.values)
        if (v.kind == FlowValue::Kind::place && overlaps(v.place)) {
          // Som förut: hela listan som ett värde (anropen i elementen finns redan som satser).
          FlowValues all;
          for (const FlowStmt& q : parts) append(all, q.values);
          block_->stmts.push_back({FlowStmt::Kind::assign, target, std::move(all), {}, note, false});
          return true;
        }
    block_->stmts.push_back({FlowStmt::Kind::assign, target, {}, {}, note, false});
    for (FlowStmt& st : parts) block_->stmts.push_back(std::move(st));
    return true;
  }

  FlowGraph fail(std::string why) {
    if (g_.unsupported.empty()) g_.unsupported = std::move(why);
    return g_;
  }

  void params() {
    if (lambdaBody_) {
      for (const CaptureParam& c : caps_) {
        g_.params.push_back(c.name);
        g_.outputs.push_back(c.byRef && !c.var->getType().getNonReferenceType().isConstQualified());
        g_.outside.push_back(c.byRef);
      }
    } else if (const auto* md = dyn_cast<CXXMethodDecl>(&fd_); md != nullptr && objectMember(md)) {
      g_.params.push_back("this");
      g_.outputs.push_back(isa<CXXConstructorDecl>(md) || writesThis(*md));
      g_.outside.push_back(!isa<CXXConstructorDecl>(md));
    }
    for (unsigned i = 0; i < fd_.getNumParams(); ++i) {
      const ParmVarDecl* p = fd_.getParamDecl(i);
      std::string name = p->getName().empty() ? "#param" + std::to_string(i) : p->getNameAsString();
      QualType t = p->getType();
      // BRZ-9, STN-223: a function pointer parameter with known targets
      // only names a function: an input like any value.
      bool functionPointer = t->isFunctionPointerType() && localFunctionPointer(*p) && pork::pointerTargets(*p);
      // STN-234: what the result depends on is in the target pork does not see.
      if (t->isFunctionPointerType() && pork::openFunctionPointer(*p))
        fail("parameter '" + name + "' is a function pointer whose targets are not known (BRZ-9, STN-234)");
      else if (refLike(t) && !stringViewParameter(t) && !functionPointer &&
               !(isa<CXXConstructorDecl>(fd_) && scalarMoveConstructor(cast<CXXConstructorDecl>(fd_), owners_)))
        fail(pork::stdFunctionClass(t.getNonReferenceType()->getAsCXXRecordDecl()) != nullptr
                 ? "parameter '" + name + "' is a std::function whose targets are not known here (BRZ-10)"
                 : "parameter '" + name + "' can write elsewhere (pointer, iterator or view)");
      g_.params.push_back(name);
      g_.outputs.push_back(t->isReferenceType() && !t->getPointeeType().isConstQualified());
      g_.outside.push_back(t->isReferenceType());
    }
    g_.returnsValue = !fd_.getReturnType()->isVoidType() && !isa<CXXConstructorDecl>(fd_);
    if (const auto* fpt = fd_.getType()->getAs<FunctionProtoType>();
        fpt != nullptr && fpt->getExceptionSpecType() != EST_Unevaluated && fpt->getExceptionSpecType() != EST_Uninstantiated)
      g_.noThrow = fpt->isNothrow();
  }

  // Lokaler får unika namn: två lokaler som heter x i olika block är olika platser.
  std::string localName(const VarDecl* vd) {
    if (lambdaBody_) {
      if (auto it = capNames_.find(vd); it != capNames_.end()) return it->second;
      // En variabel utanför kroppen som inte är fångad (inte odr-använd,
      // en konstant): inte en lokal här. Hellre inget flöde än ett fel.
      if (vd->getParentFunctionOrMethod() != &fd_) fail("lambda body uses a variable it does not capture");
    }
    if (const auto* p = dyn_cast<ParmVarDecl>(vd)) {
      for (unsigned i = 0; i < fd_.getNumParams(); ++i)
        if (fd_.getParamDecl(i) == p) return g_.params[i + (g_.params.size() - fd_.getNumParams())];
    }
    auto [it, fresh] = locals_.try_emplace(vd, "");
    if (fresh) it->second = vd->getNameAsString() + "~" + std::to_string(locals_.size());
    return it->second;
  }

  // Platsen ett uttryck betecknar. weak: ett element (v[i]), och skrivningen
  // lämnar de andra elementen.
  // STN-84: en structured binding betecknar clangs bindningsuttryck: ett fält
  // i den dolda variabeln (`[a, b].x`) eller hållarreferensen (std::get).
  static const Expr* bindingExpr(const DeclRefExpr* d) {
    const auto* b = dyn_cast<BindingDecl>(d->getDecl());
    return b != nullptr ? b->getBinding() : nullptr;
  }

  // STN-84: hållaren för en tuple-lik bindning (`auto [a, b] = pair;`) är en
  // referens initierad med std::get<I>(dold). Den pekar på ett element av den
  // dolda variabeln; vilket säger flödet inte (svagt, dold[*]), som Stone.
  std::optional<std::string> holdingElement(const VarDecl* vd) {
    if (!vd->isImplicit() || vd->getInit() == nullptr) return std::nullopt;
    const DeclRefExpr* d = getOnDecomposition(vd->getInit());
    if (d == nullptr) return std::nullopt;
    if (auto p = place(d)) return *p + "[*]";
    return std::nullopt;
  }

  // `std::get<I>(dold)`: bara kompilatorn skriver det (användaren kan inte
  // namnge den dolda variabeln). Ger dold.
  static const DeclRefExpr* getOnDecomposition(const Expr* e) {
    const auto* call = dyn_cast<CallExpr>(e->IgnoreImplicit());
    const FunctionDecl* callee = call != nullptr ? call->getDirectCallee() : nullptr;
    if (callee == nullptr || !library::inStdNamespace(*callee) || callee->getIdentifier() == nullptr ||
        callee->getName() != "get" || call->getNumArgs() != 1)
      return nullptr;
    const auto* d = dyn_cast<DeclRefExpr>(call->getArg(0)->IgnoreParenImpCasts());
    return d != nullptr && isa<DecompositionDecl>(d->getDecl()) ? d : nullptr;
  }

  // Ett konstant index i en lokal variabel (inte en parameter eller
  // *this) är en egen plats, `u[1]`; flödet läser den tillsammans med allt
  // som kan vara samma element (u[*]). Annars u[*] för alla element.
  std::optional<std::string> localConstantIndex(const std::string& base, const Expr* index) {
    if (base.find('[') != std::string::npos || base.find('.') != std::string::npos) return std::nullopt;
    if (base == "this" || std::find(g_.params.begin(), g_.params.end(), base) != g_.params.end()) return std::nullopt;
    Expr::EvalResult r;
    if (index->isValueDependent() || !index->EvaluateAsInt(r, fd_.getASTContext())) return std::nullopt;
    const llvm::APSInt& v = r.Val.getInt();
    if (v.isNegative() || v.getActiveBits() > 31) return std::nullopt;
    return std::to_string(v.getZExtValue());
  }

  // STN-268: the union whose member a path of members and elements goes
  // through (`v.p.x`, `v.k[i]`), or null.
  const Expr* unionObject(const Expr* e) const {
    while (true) {
      e = e->IgnoreParenImpCasts();
      if (const auto* m = dyn_cast<MemberExpr>(e)) {
        if (m->isArrow()) return nullptr;
        const auto* f = dyn_cast<FieldDecl>(m->getMemberDecl());
        if (f != nullptr && f->getParent()->isUnion()) return m->getBase();
        e = m->getBase();
      } else if (const auto* a = dyn_cast<ArraySubscriptExpr>(e)) {
        e = a->getBase();
      } else if (const auto* op = dyn_cast<CXXOperatorCallExpr>(e); elementAccess(op)) {
        e = op->getArg(0);
      } else {
        return nullptr;
      }
    }
  }

  std::optional<std::string> place(const Expr* e, bool& weak) {
    e = e->IgnoreParenImpCasts();
    if (const auto* d = dyn_cast<DeclRefExpr>(e); d != nullptr && bindingExpr(d) != nullptr)
      return place(bindingExpr(d), weak);
    // STN-268: the members of a union share its bytes, so the union is one
    // place: every part of a member names it, and a store to a part keeps
    // the rest (C: the bytes past the member, the bytes read as another).
    if (const Expr* u = unionObject(e)) {
      auto base = place(u, weak);
      if (base) weak = true;
      return base;
    }
    if (const auto* d = dyn_cast<DeclRefExpr>(e)) {
      const auto* vd = dyn_cast<VarDecl>(d->getDecl());
      if (vd == nullptr || !vd->hasLocalStorage()) return std::nullopt;
      if (auto s = spanAliases_.find(vd); s != spanAliases_.end()) return s->second;  // BRZ-14
      // Range-for över en C-array: kompilatorns __begin/__end är råa pekare.
      // `++__begin` skriver bara variabeln själv; elementen nås genom
      // loopvariabeln (rangeElement, c[*]), och användaren kan inte namnge
      // dem. (Iteratorer över behållare: jämförelsen __begin != __end är ett
      // anrop med iteratorargument, som flödet inte godtar än.)
      if (rangeIterator(vd)) return localName(vd);
      // STN-203: a local function pointer whose targets are known holds
      // which of them it names, a value the flow follows like any other.
      if (localFunctionPointer(*vd)) return pork::pointerTargets(*vd) ? std::optional(localName(vd)) : std::nullopt;
      if (refLike(vd->getType()) && !scalarOwner(vd->getType()) && !(isa<ParmVarDecl>(vd) && stringViewParameter(vd->getType())))
        return std::nullopt;  // pekar någon annanstans: inget mål
      if (vd->getType()->isReferenceType() && !isa<ParmVarDecl>(vd)) {
        if (auto a = aliases_.find(vd); a != aliases_.end()) {
          weak = weak || weakAliases_.contains(vd);  // STN-268
          return a->second;
        }
        return std::nullopt;
      }
      return localName(vd);
    }
    // BRZ-2: *a and a[0] designate the same place for direct decay of
    // a nonempty local array. A pointer variable may have other targets.
    if (const auto* u = dyn_cast<UnaryOperator>(e); u && u->getOpcode() == UO_Deref) {
      const auto* decay = dyn_cast<ImplicitCastExpr>(u->getSubExpr()->IgnoreParens());
      if (decay && decay->getCastKind() == CK_ArrayToPointerDecay) {
        const auto* ref = dyn_cast<DeclRefExpr>(decay->getSubExpr()->IgnoreParens());
        const auto* a = ref ? dyn_cast<VarDecl>(ref->getDecl()) : nullptr;
        if (a && a->hasLocalStorage() && a->getParentFunctionOrMethod() == &fd_ && !isa<ParmVarDecl>(a))
          if (const auto* array = fd_.getASTContext().getAsConstantArrayType(a->getType());
              array && !array->getSize().isZero())
            return localName(a) + "[0]";
      }
    }
    if (isa<CXXThisExpr>(e)) return std::nullopt;  // pekaren själv
    if (const auto* u = dyn_cast<UnaryOperator>(e); u != nullptr && u->getOpcode() == UO_Deref &&
                                                     isa<CXXThisExpr>(u->getSubExpr()->IgnoreParenImpCasts()))
      return std::string("this");
    if (const auto* m = dyn_cast<MemberExpr>(e)) {
      const auto* field = dyn_cast<FieldDecl>(m->getMemberDecl());
      if (field == nullptr) return std::nullopt;
      std::optional<std::string> base;
      if (m->isArrow()) {
        if (isa<CXXThisExpr>(m->getBase()->IgnoreParenImpCasts())) base = "this";
      } else {
        base = place(m->getBase(), weak);
        // An implementation may give tm a zone pointer. Only STN-14's
        // checked integer members are places, never the pointer or owner.
        if (!base) {
          const auto* d = dyn_cast<DeclRefExpr>(m->getBase()->IgnoreParens());
          const auto* v = d ? dyn_cast<VarDecl>(d->getDecl()) : nullptr;
          if (v && !timeFields_.contains(m)) localcheck::checkedTimeFields(*v, timeFields_);
          if (v && timeFields_.contains(m)) base = localName(v);
        }
      }
      if (!base) return std::nullopt;
      return *base + "." + fieldId(*field);
    }
    if (const auto* a = dyn_cast<ArraySubscriptExpr>(e)) {
      auto base = place(a->getBase(), weak);
      if (!base) return std::nullopt;
      if (auto k = localConstantIndex(*base, a->getIdx())) return *base + "[" + *k + "]";
      weak = true;
      return *base + "[*]";
    }
    // BRZ-14: subspan, first and last of a span that is a known place view
    // part of the same container.
    if (const auto* mc = dyn_cast<CXXMemberCallExpr>(e); mc != nullptr && mc->getMethodDecl() != nullptr &&
                                                         isStdSpan(mc->getMethodDecl()->getParent()) &&
                                                         mc->getMethodDecl()->getIdentifier() != nullptr) {
      llvm::StringRef n = mc->getMethodDecl()->getName();
      if (n == "subspan" || n == "first" || n == "last") {
        const auto* dr = dyn_cast<DeclRefExpr>(mc->getImplicitObjectArgument()->IgnoreParenImpCasts());
        const auto* sv = dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
        if (sv != nullptr && spanAliases_.contains(sv)) {
          weak = true;
          return spanAliases_.at(sv);
        }
      }
    }
    if (const auto* op = dyn_cast<CXXOperatorCallExpr>(e); elementAccess(op)) {
      auto base = place(op->getArg(0), weak);
      if (!base) return std::nullopt;
      if (auto k = localConstantIndex(*base, op->getArg(1))) return *base + "[" + *k + "]";
      weak = true;
      return *base + "[*]";
    }
    // std::get<I>(t) som lvalue (STN-37): fältet first/second i ett std::pair,
    // annars ett element av t (svagt, t[*]).
    if (const auto* call = dyn_cast<CallExpr>(e); call != nullptr && call->getNumArgs() == 1 &&
                                                   !isa<CXXMemberCallExpr, CXXOperatorCallExpr>(call)) {
      const FunctionDecl* callee = call->getDirectCallee();
      if (callee == nullptr || !library::inStdNamespace(*callee) || callee->getIdentifier() == nullptr ||
          callee->getName() != "get" || !callee->getReturnType()->isLValueReferenceType())
        return std::nullopt;
      auto base = place(call->getArg(0), weak);
      if (!base) return std::nullopt;
      if (const FieldDecl* f = pairField(*call)) return *base + "." + fieldId(*f);
      weak = true;
      return *base + "[*]";
    }
    return std::nullopt;
  }

  // std::get<0>/<1> på ett std::pair: fältet first eller second.
  static const FieldDecl* pairField(const CallExpr& call) {
    const FunctionDecl* callee = call.getDirectCallee();
    const TemplateArgumentList* args = callee->getTemplateSpecializationArgs();
    const auto* rd = call.getArg(0)->getType().getNonReferenceType()->getAsCXXRecordDecl();
    if (args == nullptr || args->size() == 0 || args->get(0).getKind() != TemplateArgument::Integral || rd == nullptr ||
        rd->getName() != "pair" || !library::inStdNamespace(*rd))
      return nullptr;
    llvm::APSInt index = args->get(0).getAsIntegral();
    const char* name = index == 0 ? "first" : index == 1 ? "second" : nullptr;
    if (name == nullptr) return nullptr;
    for (const FieldDecl* f : rd->fields())
      if (f->getName() == name) return f;
    return nullptr;
  }

  std::optional<std::string> place(const Expr* e) {
    bool weak = false;
    return place(e, weak);
  }

  // Ett fält som platssteg: namnet för utskrift och klassen för identiteten
  // (Base::value och Derived::value är olika fält). core/Flow.cpp skriver
  // bara namnet, utom när två olika fält då skulle se likadana ut.
  static std::string fieldId(const FieldDecl& f) { return flowFieldId(f); }

  // Indexen som väljer platsen (v[i], v[i].f, en lokal referens bunden till
  // v[i]): de avgör vilket element som läses eller skrivs, så de är beroenden
  // vid både läsning och skrivning. Samma vandring som place().
  FlowValues indexOf(const Expr* e) {
    e = e->IgnoreParenImpCasts();
    if (const auto* d = dyn_cast<DeclRefExpr>(e); d != nullptr && bindingExpr(d) != nullptr)
      return indexOf(bindingExpr(d));
    if (const auto* d = dyn_cast<DeclRefExpr>(e)) {
      if (const auto* vd = dyn_cast<VarDecl>(d->getDecl()))
        if (auto a = aliasIndex_.find(vd); a != aliasIndex_.end()) return a->second;
      return {};
    }
    if (const auto* a = dyn_cast<ArraySubscriptExpr>(e)) {
      FlowValues v = indexOf(a->getBase());
      append(v, eval(a->getIdx()));
      return v;
    }
    if (const auto* op = dyn_cast<CXXOperatorCallExpr>(e); elementAccess(op)) {
      FlowValues v = indexOf(op->getArg(0));
      append(v, eval(op->getArg(1)));
      return v;
    }
    if (const auto* m = dyn_cast<MemberExpr>(e); m != nullptr && !m->isArrow()) return indexOf(m->getBase());
    return {};
  }

  // `b[i]` som plats (element i b): bara en std-operator[] som std.txt säger
  // bara läser eller ger åtkomst (vector, array, span, string). En egen
  // operator[] (STN-76) och map::operator[] (sätter in) är vanliga anrop
  // (F3, F6, granskning 2026-12-04).
  bool elementAccess(const CXXOperatorCallExpr* op) const {
    if (op == nullptr || op->getOperator() != OO_Subscript || op->getNumArgs() != 2) return false;
    const auto* md = dyn_cast_or_null<CXXMethodDecl>(op->getDirectCallee());
    if (md == nullptr || !library::inStdNamespace(*md->getParent()) || lib_ == nullptr) return false;
    LoanEffect effect = libraryRule(*lib_, md).effect;
    return effect == LoanEffect::access || effect == LoanEffect::reads;
  }

  static void append(FlowValues& to, const FlowValues& from) { to.insert(to.end(), from.begin(), from.end()); }

  // Posten vars standardinitierare evalueras under en initieringslista (B1).
  const RecordDecl* listRecord_ = nullptr;

  // `o->` on a std::optional: the call of operator->, like `*o` a call that
  // reads o (and gives access to the value in o). The pointer it gives points
  // into o, nowhere else.
  static bool optionalArrow(const Expr* e) {
    const auto* oc = dyn_cast<CXXOperatorCallExpr>(e->IgnoreParenImpCasts());
    if (oc == nullptr || oc->getOperator() != OO_Arrow || oc->getNumArgs() != 1) return false;
    const auto* rd = oc->getArg(0)->getType().getNonReferenceType()->getAsCXXRecordDecl();
    return rd != nullptr && library::inStdNamespace(*rd) && rd->getName() == "optional";
  }

  // `*p`, `p->f` or `p[i]` where p is a pointer (not this, not a named array
  // decayed to a pointer, not the compiler's own range-for pointers, not
  // `o->` on a std::optional).
  bool readsThroughPointer(const Expr* e) const {
    const Expr* base = nullptr;
    if (const auto* u = dyn_cast<UnaryOperator>(e); u != nullptr && u->getOpcode() == UO_Deref) base = u->getSubExpr();
    else if (const auto* m = dyn_cast<MemberExpr>(e); m != nullptr && m->isArrow()) base = m->getBase();
    else if (const auto* a = dyn_cast<ArraySubscriptExpr>(e)) base = a->getBase();
    if (base == nullptr) return false;
    if (const auto* c = dyn_cast<ImplicitCastExpr>(base->IgnoreParens());
        c != nullptr && c->getCastKind() == CK_ArrayToPointerDecay)
      return false;
    base = base->IgnoreParenImpCasts();
    if (isa<CXXThisExpr>(base) || optionalArrow(base)) return false;
    if (const auto* dr = dyn_cast<DeclRefExpr>(base))
      if (const auto* vd = dyn_cast<VarDecl>(dr->getDecl()); vd != nullptr && rangeIterator(vd)) return false;
    return base->getType()->isPointerType();
  }

  // Platserna en const T*-variabel kan peka på, eller nullopt (okänt).
  // En parameter som aldrig tilldelas pekar på det anroparen gav: platsen är
  // parametern själv (som en referensparameter, BRZ-2). En lokal: unionen av
  // allt den initieras och tilldelas med (`&plats`, nullptr, `c ? x : y`, en
  // sådan parameter), när varje annan användning bara läser dess värde.
  std::optional<std::vector<std::string>> pointerTargets(const VarDecl* vd) {
    if (auto it = targets_.find(vd); it != targets_.end()) return it->second;
    targets_[vd] = std::nullopt;  // under beräkning: en cykel är okänd
    auto t = computeTargets(vd);
    targets_[vd] = t;
    return t;
  }

  std::optional<std::vector<std::string>> computeTargets(const VarDecl* vd) {
    QualType t = vd->getType();
    if (!t->isPointerType() || !t->getPointeeType().isConstQualified() || !vd->hasLocalStorage()) return std::nullopt;
    std::vector<const Expr*> assigned;
    bool known = true;
    std::function<void(const Stmt*)> uses = [&](const Stmt* st) {
      if (st == nullptr || !known) return;
      // PORK_DEPENDS/PORK_PRE (kontrakt, inget dataflöde) och sizeof läser inget.
      if (const auto* c = dyn_cast<CallExpr>(st))
        if (const FunctionDecl* callee = c->getDirectCallee(); callee != nullptr && isContractHelper(*callee)) return;
      if (isa<UnaryExprOrTypeTraitExpr, RequiresExpr, CXXNoexceptExpr>(st)) return;
      if (const auto* dr = dyn_cast<DeclRefExpr>(st); dr != nullptr && dr->getDecl() == vd) {
        const Stmt* child = dr;
        const Stmt* up = pm_->getParent(dr);
        // `c ? p : q` med två lvalues är ett lvalue: läsningen står utanför.
        while (isa_and_nonnull<ParenExpr>(up) ||
               (isa_and_nonnull<ConditionalOperator>(up) && cast<ConditionalOperator>(up)->getCond() != child)) {
          child = up;
          up = pm_->getParent(up);
        }
        if (const auto* c = dyn_cast_or_null<ImplicitCastExpr>(up); c != nullptr && c->getCastKind() == CK_LValueToRValue)
          return;
        if (const auto* c = dyn_cast_or_null<CastExpr>(up); c != nullptr && c->getCastKind() == CK_ToVoid) return;
        if (const auto* b = dyn_cast_or_null<BinaryOperator>(up);
            b != nullptr && b->getOpcode() == BO_Assign && b->getLHS() == child) {
          assigned.push_back(b->getRHS());
          return;
        }
        known = false;
        return;
      }
      for (const Stmt* c : st->children()) uses(c);
    };
    uses(fd_.getBody());
    if (!known) return std::nullopt;
    if (isa<ParmVarDecl>(vd)) {
      if (!assigned.empty()) return std::nullopt;
      return std::vector<std::string>{localName(vd)};
    }
    if (const Expr* init = vd->getInit()) assigned.push_back(init);
    std::vector<std::string> out;
    for (const Expr* a : assigned)
      if (!addTargets(a, out)) return std::nullopt;
    return out;
  }

  // BRZ-11: the places a local std::basic_string_view (not a parameter, not
  // a reference) views, or nullopt (not known). Known when every use of it
  // only reads it (a const member, a copy to an argument or to another local
  // view, a const& argument), shortens it (remove_prefix, remove_suffix) or
  // assigns it, and every value it gets views a string literal (no place: it
  // never changes), a local or parameter std::string, a std::string_view
  // parameter or another such local view. A read of the view then reads
  // the view and those places as they are when it is read: `s[0] = 'X'`
  // while v views s changes what v[0] gives.
  std::optional<std::vector<std::string>> viewTargets(const VarDecl* vd) {
    if (auto it = viewTargets_.find(vd); it != viewTargets_.end()) return it->second;
    viewTargets_[vd] = std::nullopt;  // under way: a cycle is not known
    auto t = computeViewTargets(vd);
    viewTargets_[vd] = t;
    return t;
  }

  static bool stringViewType(QualType t) {
    const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
    return rd != nullptr && library::inStdNamespace(*rd) && rd->getName() == "basic_string_view";
  }

  static bool stringType(QualType t) {
    const CXXRecordDecl* rd = t.getNonReferenceType()->getAsCXXRecordDecl();
    return rd != nullptr && library::inStdNamespace(*rd) && rd->getName() == "basic_string";
  }

  // A local string view of the kind viewTargets follows.
  const VarDecl* trackedView(const Expr* e) {
    const auto* dr = dyn_cast<DeclRefExpr>(e->IgnoreParenImpCasts());
    const auto* vd = dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
    if (vd == nullptr || !viewCandidate(*vd)) return nullptr;
    return viewTargets(vd) ? vd : nullptr;
  }

  bool viewCandidate(const VarDecl& vd) const {
    return vd.hasLocalStorage() && !vd.isImplicit() && !isa<ParmVarDecl>(vd) && !vd.getType()->isReferenceType() &&
           (stringViewType(vd.getType()) || flowtypes::stdIterator(vd.getType()->getAsCXXRecordDecl())) &&
           vd.getParentFunctionOrMethod() == &fd_;
  }

  // BRZ-13: a standard container that holds its elements itself (not a
  // view such as std::span, whose elements are elsewhere).
  static bool owningContainer(QualType t) {
    const CXXRecordDecl* rd = t.getNonReferenceType()->getAsCXXRecordDecl();
    if (rd == nullptr || !library::inStdNamespace(*rd) || rd->getIdentifier() == nullptr) return false;
    static const std::set<std::string> names = {"vector", "basic_string", "array", "deque", "list",
                                                "forward_list", "map", "set", "multimap", "multiset",
                                                "unordered_map", "unordered_set", "unordered_multimap",
                                                "unordered_multiset"};
    return names.contains(rd->getName().str());
  }

  // BRZ-13: an owning container that is a known place: the iterators into
  // it reach its elements, which are part of the place.
  bool addContainerTarget(const Expr* c, std::vector<std::string>& out) {
    if (!owningContainer(c->getType())) return false;
    auto p = place(c->IgnoreParenImpCasts());
    if (!p) return false;
    out.push_back(*p);
    return true;
  }

  // BRZ-13: the places a standard iterator value points into: c.begin(),
  // c.end(), c.find(k), c.lower_bound(k) and the like of an owning
  // container c that is a known place, a copy of such an iterator, and the
  // result of an algorithm of the standard library (std::find(first, last,
  // x), std::ranges::find(c, x)), which points into one of its iterator or
  // range arguments.
  bool addIteratorTargets(const Expr* e, std::vector<std::string>& out) {
    e = e->IgnoreImplicit()->IgnoreParens();
    if (const auto* co = dyn_cast<ConditionalOperator>(e))
      return addIteratorTargets(co->getTrueExpr(), out) && addIteratorTargets(co->getFalseExpr(), out);
    if (const auto* ce = dyn_cast<CXXConstructExpr>(e)) {  // a copy, or iterator -> const_iterator
      if (ce->getNumArgs() != 1 || !flowtypes::stdIterator(ce->getArg(0)->getType()->getAsCXXRecordDecl())) return false;
      return addIteratorTargets(ce->getArg(0), out);
    }
    if (const auto* dr = dyn_cast<DeclRefExpr>(e)) {
      const auto* w = dyn_cast<VarDecl>(dr->getDecl());
      auto t = w != nullptr && viewCandidate(*w) ? viewTargets(w) : std::nullopt;
      if (!t) return false;
      out.insert(out.end(), t->begin(), t->end());
      return true;
    }
    if (const auto* mc = dyn_cast<CXXMemberCallExpr>(e)) {
      const CXXMethodDecl* md = mc->getMethodDecl();
      if (md == nullptr || md->getIdentifier() == nullptr) return false;
      static const std::set<std::string> members = {"begin", "end", "cbegin", "cend", "rbegin", "rend", "crbegin",
                                                    "crend", "find", "lower_bound", "upper_bound"};
      if (!members.contains(md->getName().str())) return false;
      return addContainerTarget(mc->getImplicitObjectArgument(), out);
    }
    if (const auto* c = dyn_cast<CallExpr>(e)) {
      const FunctionDecl* f = c->getDirectCallee();
      if (f == nullptr || pork::library::projectDeclaration(*f)) return false;
      const DeclContext* dc = f->getDeclContext();
      while (dc != nullptr && !pork::library::stdContext(*dc) && !dc->isTranslationUnit()) dc = dc->getParent();
      if (dc == nullptr || !pork::library::stdContext(*dc)) return false;
      bool any = false;
      for (unsigned i = isa<CXXOperatorCallExpr>(c) ? 1 : 0; i < c->getNumArgs(); ++i) {
        const Expr* a = c->getArg(i);
        if (isa<CXXDefaultArgExpr>(a)) continue;  // std::identity as the projection
        if (flowtypes::stdIterator(a->getType()->getAsCXXRecordDecl())) {
          if (!addIteratorTargets(a, out)) return false;
          any = true;
        } else if (owningContainer(a->getType())) {
          if (!addContainerTarget(a, out)) return false;
          any = true;
        } else if (a->getType()->isPointerType() || a->getType()->getAsCXXRecordDecl() != nullptr) {
          // A pointer, a view or a range of another kind: its targets are not
          // known. A function object (a lambda) points into nothing.
          if (!a->getType()->getAsCXXRecordDecl() || !a->getType()->getAsCXXRecordDecl()->isLambda()) return false;
        }
      }
      return any;
    }
    return false;
  }

  std::optional<std::vector<std::string>> computeViewTargets(const VarDecl* vd) {
    if (!viewCandidate(*vd)) return std::nullopt;
    std::vector<const Expr*> assigned;
    bool known = true;
    auto up = [&](const Stmt* s) {
      const Stmt* p = pm_->getParent(s);
      while (isa_and_nonnull<ParenExpr>(p) ||
             (isa_and_nonnull<ImplicitCastExpr>(p) && cast<ImplicitCastExpr>(p)->getCastKind() == CK_NoOp)) {
        s = p;
        p = pm_->getParent(p);
      }
      return std::pair{s, p};
    };
    // Is the call's parameter for argument `arg` a const reference?
    auto constRefArgument = [](const CallExpr& c, const Stmt* arg) {
      const FunctionDecl* callee = c.getDirectCallee();
      if (callee == nullptr) return false;
      unsigned shift = isa<CXXOperatorCallExpr>(c) && isa<CXXMethodDecl>(callee) ? 1 : 0;
      for (unsigned i = shift; i < c.getNumArgs(); ++i)
        if (c.getArg(i) == arg && i - shift < callee->getNumParams()) {
          QualType t = callee->getParamDecl(i - shift)->getType();
          return t->isLValueReferenceType() && t->getPointeeType().isConstQualified();
        }
      return false;
    };
    std::function<void(const Stmt*)> uses = [&](const Stmt* st) {
      if (st == nullptr || !known) return;
      if (const auto* c = dyn_cast<CallExpr>(st))
        if (const FunctionDecl* callee = c->getDirectCallee(); callee != nullptr && isContractHelper(*callee)) return;
      if (isa<UnaryExprOrTypeTraitExpr, RequiresExpr, CXXNoexceptExpr>(st)) return;
      if (const auto* dr = dyn_cast<DeclRefExpr>(st); dr != nullptr && dr->getDecl() == vd) {
        auto [child, parent] = up(dr);
        // v.size(), v.remove_prefix(1): the object of a member call.
        if (const auto* me = dyn_cast_or_null<MemberExpr>(parent); me != nullptr && !me->isArrow()) {
          const auto* mc = dyn_cast_or_null<CXXMemberCallExpr>(pm_->getParent(me));
          const CXXMethodDecl* md = mc != nullptr ? mc->getMethodDecl() : nullptr;
          if (md != nullptr && mc->getCallee()->IgnoreParens() == me &&
              (md->isConst() || (md->getIdentifier() != nullptr &&
                                 (md->getName() == "remove_prefix" || md->getName() == "remove_suffix"))))
            return;
          known = false;
          return;
        }
        if (const auto* oc = dyn_cast_or_null<CXXOperatorCallExpr>(parent)) {
          const auto* md = dyn_cast_or_null<CXXMethodDecl>(oc->getDirectCallee());
          if (md != nullptr && oc->getNumArgs() > 0 && oc->getArg(0) == child) {
            if (md->isConst()) return;  // v[1]
            if (oc->getOperator() == OO_Equal && oc->getNumArgs() == 2) {
              assigned.push_back(oc->getArg(1));
              return;
            }
            known = false;
            return;
          }
          if (constRefArgument(*oc, child)) return;
          known = false;
          return;
        }
        // A copy: to an argument by value (`v == "BCA"`, f(v)) or to another
        // local view, which is followed in turn.
        if (const auto* ce = dyn_cast_or_null<CXXConstructExpr>(parent);
            ce != nullptr && ce->getNumArgs() == 1 && ce->getConstructor()->isCopyOrMoveConstructor()) {
          const Stmt* at = ce;
          const Stmt* next = pm_->getParent(ce);
          while (isa_and_nonnull<MaterializeTemporaryExpr, ImplicitCastExpr, CXXBindTemporaryExpr, ParenExpr>(next)) {
            at = next;
            next = pm_->getParent(next);
          }
          if (isa_and_nonnull<CallExpr, CXXConstructExpr>(next)) return;
          if (const auto* ds = dyn_cast_or_null<DeclStmt>(next))
            for (const Decl* d : ds->decls())
              if (const auto* w = dyn_cast<VarDecl>(d); w != nullptr && w->getInit() == at && viewCandidate(*w)) return;
          known = false;
          return;
        }
        if (const auto* c = dyn_cast_or_null<CallExpr>(parent); c != nullptr && constRefArgument(*c, child)) return;
        known = false;
        return;
      }
      for (const Stmt* c : st->children()) uses(c);
    };
    uses(fd_.getBody());
    if (!known) return std::nullopt;
    if (const Expr* init = vd->getInit()) assigned.push_back(init);
    std::vector<std::string> out;
    for (const Expr* a : assigned)
      if (!addViewTargets(a, out)) return std::nullopt;
    return out;
  }

  // The places a string view value views (see viewTargets).
  bool addViewTargets(const Expr* e, std::vector<std::string>& out) {
    e = e->IgnoreImplicit()->IgnoreParens();
    if (flowtypes::stdIterator(e->getType()->getAsCXXRecordDecl())) return addIteratorTargets(e, out);  // BRZ-13
    if (const auto* fc = dyn_cast<CXXFunctionalCastExpr>(e)) return addViewTargets(fc->getSubExpr(), out);
    if (const auto* co = dyn_cast<ConditionalOperator>(e))
      return addViewTargets(co->getTrueExpr(), out) && addViewTargets(co->getFalseExpr(), out);
    if (const auto* ce = dyn_cast<CXXConstructExpr>(e)) {
      if (!stringViewType(ce->getType()) || ce->getNumArgs() == 0) return false;
      if (ce->getNumArgs() == 1 && ce->getConstructor()->isCopyOrMoveConstructor())
        return addViewTargets(ce->getArg(0), out);
      // std::string_view("ABCA"), ("ABCA", 2): a string literal.
      return isa<StringLiteral>(ce->getArg(0)->IgnoreParenImpCasts());
    }
    if (const auto* dr = dyn_cast<DeclRefExpr>(e)) {
      const auto* w = dyn_cast<VarDecl>(dr->getDecl());
      if (w == nullptr) return false;
      if (isa<ParmVarDecl>(w) && stringViewParameter(w->getType())) {
        out.push_back(localName(w));
        return true;
      }
      auto t = viewCandidate(*w) ? viewTargets(w) : std::nullopt;
      if (!t) return false;
      out.insert(out.end(), t->begin(), t->end());
      return true;
    }
    if (const auto* mc = dyn_cast<CXXMemberCallExpr>(e)) {
      // `v.substr(1)` of a followed view views what v views.
      if (const CXXMethodDecl* md = mc->getMethodDecl(); md != nullptr && md->getIdentifier() != nullptr &&
                                                          md->getName() == "substr" && library::inStdNamespace(*md->getParent()) &&
          md->getParent()->getName() == "basic_string_view")
        if (const VarDecl* w = trackedView(mc->getImplicitObjectArgument())) {
          auto t = viewTargets(w);
          out.insert(out.end(), t->begin(), t->end());
          return true;
        }
      // `std::string_view v = s`: std::string's conversion to a view of its
      // characters, s a local or a parameter.
      const auto* conv = dyn_cast_or_null<CXXConversionDecl>(mc->getMethodDecl());
      const Expr* object = mc->getImplicitObjectArgument();
      if (conv == nullptr || !stringViewType(conv->getConversionType()) || !stringType(object->getType()))
        return false;
      const auto* od = dyn_cast<DeclRefExpr>(object->IgnoreParenImpCasts());
      const auto* ov = od != nullptr ? dyn_cast<VarDecl>(od->getDecl()) : nullptr;
      if (ov == nullptr || !ov->hasLocalStorage()) return false;
      auto p = place(od);
      if (!p) return false;
      out.push_back(*p);
      return true;
    }
    return false;
  }

  // Ett lvalue som läses: en pekarparameter, eller `c ? p : q` av sådana.
  bool addParamTargets(const Expr* e, std::vector<std::string>& out) {
    e = e->IgnoreParens();
    if (const auto* co = dyn_cast<ConditionalOperator>(e))
      return addParamTargets(co->getTrueExpr(), out) && addParamTargets(co->getFalseExpr(), out);
    const auto* dr = dyn_cast<DeclRefExpr>(e);
    const auto* param = dr != nullptr ? dyn_cast<ParmVarDecl>(dr->getDecl()) : nullptr;
    if (param == nullptr) return false;
    auto t = pointerTargets(param);
    if (!t) return false;
    out.insert(out.end(), t->begin(), t->end());
    return true;
  }

  bool addTargets(const Expr* e, std::vector<std::string>& out) {
    e = e->IgnoreParens();
    if (const auto* c = dyn_cast<ImplicitCastExpr>(e)) {
      if (c->getCastKind() == CK_NullToPointer) return true;
      if (c->getCastKind() == CK_NoOp) return addTargets(c->getSubExpr(), out);
      if (c->getCastKind() == CK_LValueToRValue) return addParamTargets(c->getSubExpr(), out);
      return false;
    }
    if (isa<CXXNullPtrLiteralExpr>(e)) return true;
    if (const auto* co = dyn_cast<ConditionalOperator>(e))
      return addTargets(co->getTrueExpr(), out) && addTargets(co->getFalseExpr(), out);
    if (const auto* c = dyn_cast<CallExpr>(e)) return addResultTargets(*c, out);
    if (const auto* u = dyn_cast<UnaryOperator>(e); u != nullptr && u->getOpcode() == UO_AddrOf) {
      const Expr* sub = u->getSubExpr()->IgnoreParens();
      // En lokal referens binds en gång, men aliaset beror på när: inte här.
      if (const auto* dr = dyn_cast<DeclRefExpr>(sub))
        if (const auto* v = dyn_cast<VarDecl>(dr->getDecl());
            v != nullptr && v->getType()->isReferenceType() && !isa<ParmVarDecl>(v))
          return false;
      auto p = place(sub);
      if (!p) return false;
      out.push_back(*p);
      return true;
    }
    return false;
  }

  // STN-11: a `const T*` returned by a function of the program points into
  // *this, into what a reference parameter refers to or into the target of
  // a pointer parameter (the loan model rules out locals, value parameters
  // and temporaries), or is null. The targets are those of every such
  // argument: more than the result may point to, so reads through it are
  // never missed.
  bool addResultTargets(const CallExpr& c, std::vector<std::string>& out) {
    const FunctionDecl* f = c.getDirectCallee();
    if (f == nullptr || !f->getReturnType()->isPointerType() ||
        !f->getReturnType()->getPointeeType().isConstQualified())
      return false;
    const FunctionDecl* def = f->getDefinition();
    if (def == nullptr || !def->hasBody() || hasAnnotation(*def, Annotation::trusted) ||
        pork::library::systemDeclaration(*def))
      return false;
    auto object = [&](const Expr* o) {
      if (o->getType()->isPointerType()) return addTargets(o, out);
      auto p = place(o);
      if (!p) return false;
      out.push_back(*p);
      return true;
    };
    unsigned first = 0;
    if (const auto* mc = dyn_cast<CXXMemberCallExpr>(&c)) {
      if (!object(mc->getImplicitObjectArgument())) return false;
    } else if (const auto* md = dyn_cast<CXXMethodDecl>(f); md != nullptr && objectMember(md)) {
      if (c.getNumArgs() == 0 || !object(c.getArg(0))) return false;
      first = 1;
    }
    for (unsigned i = first; i < c.getNumArgs(); ++i) {
      unsigned pi = i - first;
      if (pi >= f->getNumParams()) return false;
      QualType pt = f->getParamDecl(pi)->getType();
      if (pt->isReferenceType()) {
        auto p = place(c.getArg(i));
        if (!p) return false;
        out.push_back(*p);
      } else if (pt->isPointerType()) {
        if (!addTargets(c.getArg(i), out)) return false;
      }
    }
    return true;
  }

  // En lokal const T*-variabel med kända mål (inte en parameter).
  const VarDecl* trackedPointer(const Expr* e) {
    const auto* dr = dyn_cast<DeclRefExpr>(e->IgnoreParenImpCasts());
    const auto* vd = dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
    if (vd == nullptr || isa<ParmVarDecl>(vd) || !vd->getType()->isPointerType()) return nullptr;
    return pointerTargets(vd) ? vd : nullptr;
  }

  // `&plats` som (en gren av) initieraren eller det tilldelade värdet
  // för en sådan pekare. Pekarens värde är då bara vilket objekt: det som
  // väljer platsen (index, villkor), inte platsens värde; läsningen genom
  // pekaren tar målens värden när den sker.
  bool storedInTrackedPointer(const Expr* e) {
    const Stmt* child = e;
    const Stmt* up = pm_->getParent(e);
    for (;;) {
      if (isa_and_nonnull<ParenExpr>(up)) {
      } else if (const auto* c = dyn_cast_or_null<ImplicitCastExpr>(up); c != nullptr && c->getCastKind() == CK_NoOp) {
      } else if (const auto* co = dyn_cast_or_null<ConditionalOperator>(up); co != nullptr && co->getCond() != child) {
      } else {
        break;
      }
      child = up;
      up = pm_->getParent(up);
    }
    if (const auto* ds = dyn_cast_or_null<DeclStmt>(up))
      for (const Decl* d : ds->decls())
        if (const auto* vd = dyn_cast<VarDecl>(d); vd != nullptr && vd->getInit() == child)
          return !isa<ParmVarDecl>(vd) && vd->getType()->isPointerType() && pointerTargets(vd).has_value();
    if (const auto* b = dyn_cast_or_null<BinaryOperator>(up); b != nullptr && b->getOpcode() == BO_Assign && b->getRHS() == child)
      return trackedPointer(b->getLHS()) != nullptr;
    return false;
  }

  // Pekarens värde används bara som adress: läsningen genom den
  // (`*q`, `q->f`), en jämförelse eller ett sanningsvärde. Annars (ett
  // argument, en kopia, en retur) når det som tar emot värdet målen senare:
  // det beror på målens värden nu.
  bool addressOnly(const Expr* e) {
    const Stmt* up = pm_->getParent(e);
    while (isa_and_nonnull<ParenExpr, ImplicitCastExpr>(up)) {
      if (const auto* c = dyn_cast<ImplicitCastExpr>(up); c != nullptr && c->getCastKind() == CK_PointerToBoolean) return true;
      up = pm_->getParent(up);
    }
    if (const auto* u = dyn_cast_or_null<UnaryOperator>(up))
      return u->getOpcode() == UO_Deref || u->getOpcode() == UO_LNot;
    if (const auto* m = dyn_cast_or_null<MemberExpr>(up)) return m->isArrow();
    if (const auto* b = dyn_cast_or_null<BinaryOperator>(up)) return b->isComparisonOp() || b->isLogicalOp();
    return false;
  }

  // STN-71, BRZ-2: a scalar initializer_list parameter represents its
  // immutable backing array. Only a direct parameter names that input.
  static bool scalarListParameter(const Expr* e) {
    const auto* d = dyn_cast<DeclRefExpr>(e->IgnoreParenImpCasts());
    const auto* p = d ? dyn_cast<ParmVarDecl>(d->getDecl()) : nullptr;
    if (!p) return false;
    QualType t = p->getType();
    QualType list = t.getNonReferenceType();
    if (list.isVolatileQualified() ||
        (t->isReferenceType() && (!t->isLValueReferenceType() || !list.isConstQualified())))
      return false;
    const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(list->getAsCXXRecordDecl());
    if (!spec || !library::systemDeclaration(*spec) ||
        spec->getSpecializedTemplate()->getQualifiedNameAsString() != "std::initializer_list" ||
        spec->getTemplateArgs().size() != 1 || spec->getTemplateArgs()[0].getKind() != TemplateArgument::Type)
      return false;
    QualType item = spec->getTemplateArgs()[0].getAsType();
    return item->isArithmeticType() && !item.isVolatileQualified();
  }

  // `*p` eller `p->f` med kända mål: pekarens värde (vilket objekt, null) och
  // målens värden när läsningen sker.
  std::optional<FlowValues> pointerRead(const Expr* e) {
    const Expr* base = nullptr;
    const Expr* index = nullptr;
    if (const auto* u = dyn_cast<UnaryOperator>(e); u != nullptr && u->getOpcode() == UO_Deref) base = u->getSubExpr();
    else if (const auto* m = dyn_cast<MemberExpr>(e); m != nullptr && m->isArrow()) base = m->getBase();
    else if (const auto* a = dyn_cast<ArraySubscriptExpr>(e)) {
      base = a->getBase();
      index = a->getIdx();
    }
    if (base == nullptr) return std::nullopt;
    // The value of *xs.begin() reads the same input as begin() itself.
    // No new pointer target is inferred for a stored or computed iterator.
    if (isa<UnaryOperator>(e)) {
      const auto* mc = dyn_cast<CXXMemberCallExpr>(base->IgnoreParens());
      const auto* md = mc ? mc->getMethodDecl() : nullptr;
      if (hasName(md, "begin") && library::systemDeclaration(*md) && mc->getNumArgs() == 0 &&
          scalarListParameter(mc->getImplicitObjectArgument())) {
        // A conditional with two lvalues can be converted as a whole.
        const Stmt* use = pm_->getParent(e);
        while (isa_and_nonnull<ParenExpr, ConditionalOperator>(use)) use = pm_->getParent(use);
        if (const auto* c = dyn_cast_or_null<ImplicitCastExpr>(use); c && c->getCastKind() == CK_LValueToRValue)
          return eval(base);
      }
    }
    // Bara en läsning av värdet (`*p`, `p->f`, `p->f.g`): en referens bunden
    // till `*p` skulle annars ta värdet nu, inte när den läses.
    const Stmt* up = pm_->getParent(e);
    while (up != nullptr && (isa<ParenExpr>(up) || (isa<MemberExpr>(up) && !cast<MemberExpr>(up)->isArrow())))
      up = pm_->getParent(up);
    if (const auto* c = dyn_cast_or_null<ImplicitCastExpr>(up); c == nullptr || c->getCastKind() != CK_LValueToRValue)
      return std::nullopt;
    // STN-18: `s.data()[k]`, `s.c_str()[k]`, `v.data()[k]` of a std::string
    // or std::string_view read the characters of s or v: the call reads them.
    if (index != nullptr && stringCharacters(base)) {
      FlowValues v = eval(index);
      append(v, eval(base));
      return v;
    }
    const auto* dr = dyn_cast<DeclRefExpr>(base->IgnoreParenImpCasts());
    const auto* vd = dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
    if (vd == nullptr) return std::nullopt;
    auto targets = pointerTargets(vd);
    if (!targets) return std::nullopt;
    FlowValues v = index != nullptr ? eval(index) : FlowValues{};
    append(v, eval(base));
    for (const std::string& t : *targets) v.push_back(FlowValue::read(t));
    return v;
  }

  // `s.data()` or `s.c_str()` of a std::basic_string, `v.data()` of a
  // std::basic_string_view, called right there.
  static bool stringCharacters(const Expr* e) {
    const auto* mc = dyn_cast<CXXMemberCallExpr>(e->IgnoreParenImpCasts());
    const CXXMethodDecl* md = mc != nullptr ? mc->getMethodDecl() : nullptr;
    if (md == nullptr || md->getIdentifier() == nullptr || mc->getNumArgs() != 0) return false;
    const CXXRecordDecl* rd = md->getParent();
    if (!library::inStdNamespace(*rd) || rd->getIdentifier() == nullptr) return false;
    if (rd->getName() == "basic_string") return md->getName() == "data" || md->getName() == "c_str";
    return rd->getName() == "basic_string_view" && md->getName() == "data";
  }

  FlowValues eval(const Expr* e) {
    if (e == nullptr) return {};
    e = e->IgnoreParens();
    // STN-238 (experiment): the state of a self-locking object with static
    // storage is no input of the function, and another thread may change
    // it between two reads: what is read from it depends on nothing the
    // flow can name.
    if (lockedStaticRef(e) != nullptr || lockedAccessorCall(e) != nullptr) {
      fail("use of shared state with static storage, which is no input of the function");
      return {};
    }
    // STN-17, STN-39: memset över hela x är `x = c`, memcpy och memmove är
    // `x = y` (också en omtolkning: x får sitt värde ur y och inget annat).
    // Resultatet används aldrig (Stone).
    if (const auto* c = dyn_cast<CallExpr>(e))
      if (auto w = wholeWrite(*c)) {
        FlowValues v;
        if (memsetWhole(*c)) v = eval(c->getArg(1));
        else if (auto m = memcpyWhole(*c); m && m->yRef != nullptr) v = eval(m->yRef);
        else if (m && m->from) {  // STN-253: the span's bytes and where they are taken
          v = eval(m->from->spanRef);
          if (m->from->offset != nullptr) append(v, eval(m->from->offset));
        } else if (m && m->fromVla) {  // STN-254: the array's bytes and where they are taken
          v = eval(m->fromVla->array);
          if (m->fromVla->offset != nullptr) append(v, eval(m->fromVla->offset));
        }
        if (innerWrites_.insert(c).second) assign(w->second, std::move(v), false, mayBeSkipped(c));
        return {};
      }
    if (holdsReference(e->getType()) && !e->getType()->isReferenceType()) {
      fail("object with a reference field");
      return {};
    }
    // En läsning genom en pekare (`*p`, `p->f`) läser det pekaren pekar på
    // nu, inte värdet som pekaren byggdes av: flödet följer inte det.
    if (readsThroughPointer(e)) {
      if (const auto* u = dyn_cast<UnaryOperator>(e); u && u->getOpcode() == UO_Deref) {
        const auto* m = dyn_cast<MemberExpr>(u->getSubExpr()->IgnoreParenImpCasts());
        const auto* f = m ? dyn_cast<FieldDecl>(m->getMemberDecl()) : nullptr;
        if (f && f == scalarOwnerField(dyn_cast<CXXRecordDecl>(f->getParent()), owners_))
          if (auto p = place(m)) return {FlowValue::read(*p + "[*]")};
      }
      if (auto v = pointerRead(e)) return *v;
      fail("read through a pointer");
      return {};
    }
    if (isa<LambdaExpr>(e)) {
      fail("lambda");
      return {};
    }
    // En lambda som värde (kopierad, flyttad, lagrad): vad den skriver genom
    // sina referensfångster syns inte i den platsen.
    if (const CXXRecordDecl* rd = e->getType().getNonReferenceType()->getAsCXXRecordDecl(); rd != nullptr && rd->isLambda()) {
      fail("lambda used as a value");
      return {};
    }
    if (isa<CXXThrowExpr>(e)) {
      fail("throw");
      return {};
    }
    if (const auto* d = dyn_cast<CXXDefaultArgExpr>(e)) return eval(d->getExpr());
    // STN-104: i en standardinitierare under en initieringslista är implicit
    // this objektet som listan initierar, inte metodens. Ett fält i det läses
    // ur ett tidigare element i listan, och aggregatet läses som unionen av
    // elementen: värdet finns redan med (B1).
    if (const auto* m = dyn_cast<MemberExpr>(e); m != nullptr && listRecord_ != nullptr)
      if (const auto* t = dyn_cast<CXXThisExpr>(m->getBase()->IgnoreParenImpCasts()); t != nullptr && t->isImplicit())
        if (const auto* f = dyn_cast<FieldDecl>(m->getMemberDecl()); f != nullptr && f->getParent() == listRecord_)
          return {};
    if (const auto* m = dyn_cast<MemberExpr>(e); m && !m->isArrow()) {
      const auto* c = dyn_cast<ConditionalOperator>(m->getBase()->IgnoreParenImpCasts());
      const auto* f = dyn_cast<FieldDecl>(m->getMemberDecl());
      if (c && f && f->getType()->isArithmeticType() && c->getType()->getAsCXXRecordDecl() == f->getParent()) {
        if (auto values = aggregates::choiceRead(fd_, [this](const Expr* arg) { return place(arg); }, *c, *f))
          return std::move(*values);
      }
    }
    // Ett fält i en klammerinitierad temporär (`S{a, b}.y`) är sitt
    // element. De andra elementen beräknas ändå (anrop i dem är satser).
    if (const auto* m = dyn_cast<MemberExpr>(e); m != nullptr && !m->isArrow())
      if (const InitListExpr* list = aggregates::splittableList(m->getBase()))
        if (const auto* f = dyn_cast<FieldDecl>(m->getMemberDecl());
            f != nullptr && f->getParent() == list->getType()->getAsRecordDecl()) {
          const auto* rd = cast<CXXRecordDecl>(f->getParent());
          unsigned i = rd->getNumBases(), mine = 0;
          for (const FieldDecl* g : rd->fields()) {
            if (g->isUnnamedBitField()) continue;
            if (g == f) mine = i;
            ++i;
          }
          FlowValues v;
          for (unsigned k = 0; k < list->getNumInits(); ++k) {
            FlowValues x = eval(list->getInit(k));
            if (k == mine) v = std::move(x);
          }
          return v;
        }
    if (const auto* list = dyn_cast<InitListExpr>(e)) {
      FlowValues v;
      for (const Expr* init : list->inits()) {
        const auto* d = dyn_cast<CXXDefaultInitExpr>(init);
        if (d == nullptr) {
          append(v, eval(init));
          continue;
        }
        const RecordDecl* saved = listRecord_;
        listRecord_ = d->getField()->getParent();
        append(v, eval(d->getExpr()));
        listRecord_ = saved;
      }
      if (const Expr* filler = list->getArrayFiller()) append(v, eval(filler));
      return v;
    }
    if (const auto* d = dyn_cast<CXXDefaultInitExpr>(e)) return eval(d->getExpr());
    if (const auto* op = dyn_cast<CXXOperatorCallExpr>(e); elementAccess(op)) {
      if (auto p = place(op)) {
        FlowValues v = indexOf(op);
        v.push_back(FlowValue::read(*p));
        return v;
      }
      FlowValues v = eval(op->getArg(1));
      append(v, eval(op->getArg(0)));
      return v;
    }
    if (const auto* a = dyn_cast<ArraySubscriptExpr>(e)) {
      if (auto p = place(a)) {
        FlowValues v = indexOf(a);
        v.push_back(FlowValue::read(*p));
        return v;
      }
      FlowValues v = eval(a->getIdx());
      append(v, eval(a->getBase()));
      return v;
    }
    if (const auto* d = dyn_cast<DeclRefExpr>(e))
      if (const VarDecl* vd = trackedPointer(d)) {
        FlowValues v{FlowValue::read(localName(vd))};
        if (!addressOnly(d))
          for (const std::string& t : *pointerTargets(vd)) v.push_back(FlowValue::read(t));
        return v;
      }
    // BRZ-11: a local string view with known targets reads itself and them.
    if (const auto* d = dyn_cast<DeclRefExpr>(e); d != nullptr && bindingExpr(d) == nullptr)
      if (const VarDecl* vd = trackedView(d)) {
        FlowValues v{FlowValue::read(localName(vd))};
        for (const std::string& t : *viewTargets(vd)) v.push_back(FlowValue::read(t));
        return v;
      }
    // A local view or iterator into const elements (auto r = v.cbegin(),
    // std::cref(v[0]), std::span<const int> s = v) is a place of its own too,
    // but a read through it reads its target as it is then: `v[0] = b`
    // after the binding changes what `*r` gives. Its value from the binding
    // is not enough, as below.
    if (const auto* d = dyn_cast<DeclRefExpr>(e); d != nullptr && bindingExpr(d) == nullptr)
      if (const auto* vd = dyn_cast<VarDecl>(d->getDecl());
          vd != nullptr && localView(*vd) && isView(vd->getType()) && !spanAliases_.contains(vd)) {
        fail("read of a local view or iterator, whose target is not a known place");
        return {};
      }
    if (isa<DeclRefExpr, MemberExpr>(e) || (isa<UnaryOperator>(e) && cast<UnaryOperator>(e)->getOpcode() == UO_Deref)) {
      if (auto p = place(e)) {
        FlowValues v = indexOf(e);
        v.push_back(FlowValue::read(*p));
        return v;
      }
    }
    if (const auto* d = dyn_cast<DeclRefExpr>(e)) {
      if (const Expr* bound = bindingExpr(d)) return eval(bound);
      if (const auto* vd = dyn_cast<VarDecl>(d->getDecl()); vd != nullptr && vd->hasLocalStorage()) {
        // A local view or iterator the program declared (std::string_view v =
        // o, auto it = v.begin()) reaches its target as it is when it is read:
        // `o[0] = 'X'` while v lives (Stone allows it) changes what v[0] reads.
        // Its value from when it was bound is not enough. (The compiler's own
        // range-for variables: Stone does not let the range change in the loop.)
        if (localView(*vd)) {
          fail("read of a local view or iterator, whose target is not a known place");
          return {};
        }
        return {FlowValue::read(localName(vd))};  // en referens som inte är en känd plats: dess värde
      }
      // Funktioner, enum-konstanter, konstanta globaler: inget att bero på.
      // Allt annat är okänt (tillåtelselista), inte "inget".
      if (isa<FunctionDecl, EnumConstantDecl, VarDecl>(d->getDecl())) return {};
      fail(std::string("unknown name ") + d->getDecl()->getDeclKindName());
      return {};
    }
    if (isa<CXXThisExpr>(e)) return {FlowValue::read("this")};
    if (const auto* c = dyn_cast<CallExpr>(e)) return call(c);
    if (const auto* c = dyn_cast<CXXConstructExpr>(e)) {
      if (c->getConstructor()->isMoveConstructor() && scalarOwner(c->getType())) {
        fail("owner move outside direct local initialization");
        return {};
      }
      // [util.smartptr.shared.const]: a std::shared_ptr built from a
      // std::weak_ptr throws std::bad_weak_ptr when the observed object has
      // no owner left, which the control block says and other owners
      // change: as for lock(), the flow does not follow it (BRZ-3).
      if (sharedFromWeak(*c)) {
        fail("construction of 'std::shared_ptr' from a 'std::weak_ptr' reads the count of owners, which other "
             "owners change");
        return {};
      }
      if (const CXXRecordDecl* rd = c->getConstructor()->getParent();
          rd->getQualifiedNameAsString() == "std::jthread" && c->getNumArgs() > 0 &&
          !c->getConstructor()->isCopyOrMoveConstructor())
        if (std::optional<FlowValues> r =
                taskCall(*c, llvm::ArrayRef<const Expr*>(c->getArgs(), c->getNumArgs()), false, "std::jthread"))
          return *r;
      FlowValues v;
      std::vector<FlowValues> each;
      for (unsigned i = 0; i < c->getNumArgs(); ++i) {
        const ParmVarDecl* p = i < c->getConstructor()->getNumParams() ? c->getConstructor()->getParamDecl(i) : nullptr;
        if (p != nullptr && p->getType()->isReferenceType() && !p->getType()->getPointeeType().isConstQualified() &&
            !p->getType()->isRValueReferenceType() && !forwardedToValue(*c->getConstructor(), i)) {
          fail("constructor writes its argument");
          return {};
        }
        each.push_back(eval(c->getArg(i)));
        append(v, each.back());
      }
      noteUnwind(*c->getConstructor());
      // BRZ-2: a constructor of std that may throw for its arguments
      // (std::string(s, pos), std::bitset<N>(s)) or through code of the
      // program is a call that may throw, as a member call is.
      if (const CXXConstructorDecl* sc = c->getConstructor();
          library::checkConstructorThrows(*sc) &&
          stdThrows(*sc, llvm::ArrayRef<const Expr*>(c->getArgs(), c->getNumArgs()))) {
        FlowCall fc;
        fc.id = nextCall_++;
        fc.usr = usrOf(*sc);
        fc.name = sc->getQualifiedNameAsString();
        fc.library = true;
        fc.throws = true;
        fc.args.push_back({});
        fc.refs.push_back("");
        for (const FlowValues& a : each) {
          fc.args.push_back(a);
          fc.refs.push_back("");
        }
        block_->stmts.push_back({FlowStmt::Kind::call, {}, {}, std::move(fc), FlowNote{}});
      }
      // F4 (granskning 2026-12-04): en egen konstruktor är också ett anrop,
      // så att det den gör utanför objektet (port, extern kod, kast) syns.
      // Objektets värde: alla argument (sund överskattning).
      const CXXConstructorDecl* ctor = c->getConstructor();
      if (ctor->isUserProvided() && !library::inStdNamespace(*ctor->getParent())) {
        FlowCall fc;
        fc.id = nextCall_++;
        fc.usr = usrOf(*ctor);
        fc.name = ctor->getQualifiedNameAsString();
        fc.args.push_back({});
        fc.refs.push_back("");
        for (FlowValues& a : each) {
          fc.args.push_back(std::move(a));
          fc.refs.push_back("");
        }
        unsigned id = fc.id;
        block_->stmts.push_back({FlowStmt::Kind::call, {}, {}, std::move(fc), FlowNote{}});
        v.push_back(FlowValue::result(id));
      }
      return v;
    }
    if (const auto* u = dyn_cast<UnaryOperator>(e); u != nullptr && u->getOpcode() == UO_AddrOf && storedInTrackedPointer(u))
      if (place(u->getSubExpr())) return indexOf(u->getSubExpr());  // adressen, inte värdet
    // STN-20, andra stycket: `++`, `--`, `=`, `op=` inne i ett uttryck, på en
    // lokal skalär som inget annat i uttrycket nämner eller når (Stone). Som
    // satsen, och uttryckets värde är platsen efteråt: för `i++` har den samma
    // beroenden som före (bara ett nytt värde ur det gamla), för `=` och
    // `op=` de nya.
    // En initierare utvärderas två gånger (som egen rot i CFG:n och i
    // deklarationen): skrivningen görs bara den första.
    // BRZ-3: a write that && or || or ?: may skip happens or not depending
    // on the conditions that choose it, so the place depends on them too.
    if (const auto* b = dyn_cast<BinaryOperator>(e); b != nullptr && b->isAssignmentOp()) {
      FlowValues v = eval(b->getRHS());
      if (innerWrites_.insert(b).second) {
        bool maybe = mayBeSkipped(b);
        if (maybe && !skipConditions(b, v)) return {};
        assign(b->getLHS(), std::move(v), b->isCompoundAssignmentOp(), maybe);
      }
      return eval(b->getLHS());
    }
    if (const auto* u = dyn_cast<UnaryOperator>(e); u != nullptr && u->isIncrementDecrementOp()) {
      if (innerWrites_.insert(u).second) {
        bool maybe = mayBeSkipped(u);
        FlowValues v;
        if (maybe && !skipConditions(u, v)) return {};
        assign(u->getSubExpr(), std::move(v), true, maybe);
      }
      return eval(u->getSubExpr());
    }
    FlowValues v;
    for (const Stmt* child : e->children())
      if (const auto* ce = dyn_cast_or_null<Expr>(child)) append(v, eval(ce));
    return v;
  }

  std::set<const Expr*> innerWrites_;  // STN-20: inre sidoeffekter som redan skrivits
  std::map<const Expr*, std::string> movedOwners_;  // BRZ-3: an owner's value moved into a parameter by value

  // Står e efter && eller ||, eller i en gren av ?:, i sitt uttryck? Då körs
  // en sidoeffekt i e kanske inte: skrivningen är svag ("maybe written").
  bool mayBeSkipped(const Expr* e) const {
    const Stmt* at = e;
    for (const Stmt* up = pm_->getParent(at); up != nullptr && isa<Expr>(up); at = up, up = pm_->getParent(up)) {
      if (const auto* b = dyn_cast<BinaryOperator>(up); b != nullptr && b->isLogicalOp() && b->getRHS() == at) return true;
      if (const auto* c = dyn_cast<AbstractConditionalOperator>(up); c != nullptr && c->getCond() != at) return true;
    }
    return false;
  }

  // BRZ-3: the values of the conditions that && or || or ?: test before e
  // (the left operand of && and ||, the condition of ?:), appended to v.
  // A condition is evaluated again here, so it may not add statements (a
  // call): then the flow is not computed.
  bool skipConditions(const Expr* e, FlowValues& v) {
    const Stmt* at = e;
    for (const Stmt* up = pm_->getParent(at); up != nullptr && isa<Expr>(up); at = up, up = pm_->getParent(up)) {
      const Expr* cond = nullptr;
      if (const auto* b = dyn_cast<BinaryOperator>(up); b != nullptr && b->isLogicalOp() && b->getRHS() == at)
        cond = b->getLHS();
      if (const auto* c = dyn_cast<AbstractConditionalOperator>(up); c != nullptr && c->getCond() != at)
        cond = c->getCond();
      if (cond == nullptr) continue;
      std::size_t before = block_->stmts.size();
      FlowValues cv = eval(cond);
      if (!g_.unsupported.empty()) return false;
      if (block_->stmts.size() != before) {
        fail("a write inside &&, || or ?: whose condition calls a function");
        return false;
      }
      append(v, std::move(cv));
    }
    return true;
  }

  // En lambda direkt som argument (std::visit(f, v), std::ranges::sort(v, f)).
  static const LambdaExpr* lambdaArgument(const Expr* e) {
    for (;;) {
      e = e->IgnoreParens()->IgnoreImplicit();
      if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(e)) e = m->getSubExpr();
      else if (const auto* b = dyn_cast<CXXBindTemporaryExpr>(e)) e = b->getSubExpr();
      else break;
    }
    return dyn_cast<LambdaExpr>(e);
  }

  // Lambdan når omvärlden bara genom sina fångster (Stone: inga globaler):
  // fångster per värde läses, fångster per referens till en icke-const plats
  // kan också skrivas. Anropet blir okänd kod (allt den kan skriva beror på
  // allt den läser), också om den anropade har ett eget flöde.
  struct Closure {
    FlowValues reads;
    std::vector<std::string> writes;
    // Kroppens graf finns (g_.closures under usr): anropet tar
    // fångsterna som argument i parametrarnas ordning (capArgs, capRefs:
    // platsen för en fångst per referens, annars "").
    std::string usr;
    std::vector<FlowValues> capArgs;
    std::vector<std::string> capRefs;
    std::vector<std::string> capPlaces;  // platserna för alla fångster per referens, också const
  };

  // Lambdans fångster som läsningar och skrivningar. hidden: fångster per
  // värde sparas i en dold lokal (en lokal lambda anropas senare, med
  // värdena från när den skapades).
  std::optional<Closure> captures(const LambdaExpr& le, const std::string& hidden = "") {
    Closure c;
    FlowValues& reads = c.reads;
    std::vector<std::string>& writes = c.writes;
    FlowValues copies;
    auto init = le.capture_init_begin();
    for (const LambdaCapture& cap : le.captures()) {
      const Expr* e = init != le.capture_init_end() ? *init++ : nullptr;
      if (cap.capturesVariable())
        if (const auto* vd = dyn_cast<VarDecl>(cap.getCapturedVar())) {
          if (refLike(vd->getType())) {
            fail("lambda captures a pointer, iterator or view");
            return std::nullopt;
          }
          // Vad en annan lambda skriver syns inte i dess plats.
          const CXXRecordDecl* rd = vd->getType().getNonReferenceType()->getAsCXXRecordDecl();
          if (rd != nullptr && rd->isLambda()) {
            fail("lambda captures another lambda");
            return std::nullopt;
          }
        }
      if (cap.capturesThis()) {
        reads.push_back(FlowValue::read("this"));
        // [this]: metoden kan ändra *this genom lambdan om den inte är const.
        if (cap.getCaptureKind() == LCK_This && !g_.params.empty() && g_.params.front() == "this" && g_.outputs.front())
          writes.push_back("this");
        continue;
      }
      if (e == nullptr) {
        fail("lambda capture without an initializer");
        return std::nullopt;
      }
      if (cap.getCaptureKind() == LCK_ByRef) {
        auto p = place(e);
        if (!p) {
          fail("lambda captures by reference something that is not a known place");
          return std::nullopt;
        }
        append(reads, indexOf(e));
        reads.push_back(FlowValue::read(*p));
        if (!e->getType().isConstQualified()) writes.push_back(*p);
      } else {
        append(copies, eval(e));
      }
    }
    if (!g_.unsupported.empty()) return std::nullopt;
    if (!hidden.empty() && !copies.empty()) {
      block_->stmts.push_back({FlowStmt::Kind::assign, hidden, std::move(copies), {}, {}});
      reads.push_back(FlowValue::read(hidden));
      // mutable: varje anrop kan ändra kopiorna, nästa anrop ser det.
      if (le.isMutable()) writes.push_back(hidden);
    } else {
      append(reads, copies);
    }
    return c;
  }

  // BRZ-15: a std::jthread construction or a std::async call that
  // initialises a declared local.
  bool taskInDeclaration(const Expr* ex) const {
    // `auto t = std::jthread(f, args...)`: the CFG's element is the
    // temporary's binding around the construction (copy initialization,
    // elided since C++17), as for `auto f = std::async(...)`.
    for (;;) {
      if (const auto* b = dyn_cast<CXXBindTemporaryExpr>(ex)) ex = b->getSubExpr();
      else if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(ex)) ex = m->getSubExpr();
      else break;
    }
    bool task = false;
    if (const auto* c = dyn_cast<CXXConstructExpr>(ex))
      task = c->getConstructor()->getParent()->getQualifiedNameAsString() == "std::jthread";
    else if (const auto* c = dyn_cast<CallExpr>(ex))
      if (const FunctionDecl* f = c->getDirectCallee())
        task = library::inStdNamespace(*f) && f->getIdentifier() != nullptr && f->getName() == "async";
    if (!task) return false;
    const Stmt* up = pm_->getParent(ex);
    while (up != nullptr && isa<FullExpr, ImplicitCastExpr, MaterializeTemporaryExpr, CXXBindTemporaryExpr, ParenExpr>(up))
      up = pm_->getParent(up);
    return isa_and_nonnull<DeclStmt>(up);
  }

  // BRZ-15: the expression under the wrappers a call argument gets
  // (temporaries, copies of a std::reference_wrapper).
  static const Expr* unwrapped(const Expr* e) {
    for (;;) {
      e = e->IgnoreParens()->IgnoreImplicit();
      if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(e)) e = m->getSubExpr();
      else if (const auto* b = dyn_cast<CXXBindTemporaryExpr>(e)) e = b->getSubExpr();
      else if (const auto* c = dyn_cast<CXXConstructExpr>(e); c != nullptr && c->getNumArgs() == 1 &&
                                                              c->getConstructor()->isCopyOrMoveConstructor())
        e = c->getArg(0);
      else break;
    }
    return e;
  }

  // BRZ-15: `std::ref(x)` or `std::cref(x)`: x, and whether it is cref.
  static const Expr* referenceWrapped(const Expr* e, bool& onlyRead) {
    const auto* c = dyn_cast<CallExpr>(unwrapped(e));
    const FunctionDecl* f = c != nullptr ? c->getDirectCallee() : nullptr;
    if (f == nullptr || !library::inStdNamespace(*f) || f->getIdentifier() == nullptr || c->getNumArgs() != 1 ||
        (f->getName() != "ref" && f->getName() != "cref"))
      return nullptr;
    onlyRead = f->getName() == "cref";
    return c->getArg(0);
  }

  // BRZ-15: a function of the program named as a task (`half`, `&half`).
  static const FunctionDecl* namedFunction(const Expr* e) {
    e = unwrapped(e);
    if (const auto* u = dyn_cast<UnaryOperator>(e); u != nullptr && u->getOpcode() == UO_AddrOf)
      e = u->getSubExpr()->IgnoreParenImpCasts();
    const auto* d = dyn_cast<DeclRefExpr>(e);
    const auto* f = d != nullptr ? dyn_cast<FunctionDecl>(d->getDecl()) : nullptr;
    if (f == nullptr || isa<CXXMethodDecl>(f) || f->isVariadic() || library::inStdNamespace(*f)) return nullptr;
    return f;
  }

  // BRZ-15: std::async(f, a...), std::async(policy, f, a...) and a
  // std::jthread constructed from (f, a...) run the task f with copies of
  // a..., where std::ref(x) and std::cref(x) pass x itself. The flow takes
  // the task as a call of f where it starts: Stone (STN-206) keeps the
  // caller from x until the join or get. f is a function of the program,
  // whose flow is used, or a lambda without parameters, whose captures are
  // its inputs and outputs. A std::async task may be deferred and never run,
  // so what it writes through std::ref is only maybe written there (unknown
  // code with the same arguments). nullopt: not such a call, nothing done.
  std::optional<FlowValues> taskCall(const Expr& whole, llvm::ArrayRef<const Expr*> args, bool async,
                                     const std::string& name) {
    std::size_t k = 0;
    if (async && !args.empty())
      if (const auto* et = args[0]->getType().getCanonicalType()->getAs<EnumType>();
          et != nullptr && library::inStdNamespace(*et->getDecl()) && et->getDecl()->getName() == "launch")
        k = 1;
    if (k >= args.size()) return std::nullopt;
    llvm::ArrayRef<const Expr*> rest = args.drop_front(k + 1);
    FlowCall fc;
    if (const LambdaExpr* le = lambdaArgument(args[k])) {
      const CXXMethodDecl* op = le->getCallOperator();
      if (!rest.empty() || op == nullptr || op->getNumParams() != 0) return std::nullopt;
      fc.id = nextCall_++;
      fc.name = name;
      if (!lambda(*le, fc)) return FlowValues{};
    } else {
      const FunctionDecl* f = namedFunction(args[k]);
      if (f == nullptr || f->getNumParams() != rest.size()) return std::nullopt;
      fc.id = nextCall_++;
      fc.usr = usrOf(*f);
      fc.name = f->getQualifiedNameAsString();
      bool written = false;
      for (unsigned i = 0; i < rest.size(); ++i) {
        QualType t = f->getParamDecl(i)->getType();
        bool onlyRead = false;
        if (const Expr* x = referenceWrapped(rest[i], onlyRead)) {
          fc.args.push_back(eval(x));
          if (onlyRead || !t->isLValueReferenceType() || t->getPointeeType().isConstQualified()) {
            fc.refs.push_back("");
            continue;
          }
          auto p = place(x);
          if (!p) {
            fail("task of '" + name + "' writes through std::ref of something that is not a known place");
            return FlowValues{};
          }
          fc.refs.push_back(*p);
          written = true;
          continue;
        }
        if (t->isLValueReferenceType() && !t->getPointeeType().isConstQualified()) return std::nullopt;
        fc.args.push_back(eval(rest[i]));  // a copy
        fc.refs.push_back("");
      }
      if (async && written) fc.usr.clear();
    }
    if (!g_.unsupported.empty()) return FlowValues{};
    block_->unwindAfter.insert(block_->stmts.size());
    unsigned id = fc.id;
    FlowNote note = isExpressionStatement(&whole) ? noteAt("the call of '" + name + "'", &whole)
                    : async                       ? FlowNote{}
                                                  : noteAt("the task of '" + name + "'", &whole);
    block_->stmts.push_back({FlowStmt::Kind::call, {}, {}, std::move(fc), std::move(note)});
    if (async) return FlowValues{FlowValue::result(id)};
    return FlowValues{};
  }

  // Anropet blir okänd kod med lambdans fångster som in- och utdata.
  static void addClosure(const Closure& c, FlowCall& fc) {
    fc.usr.clear();
    fc.args.push_back(c.reads);
    fc.refs.push_back("");
    for (const std::string& w : c.writes) {
      fc.args.push_back({FlowValue::read(w)});
      fc.refs.push_back(w);
    }
  }

  bool lambda(const LambdaExpr& le, FlowCall& fc) {
    auto c = captures(le);
    if (!c) return false;
    addClosure(*c, fc);
    return true;
  }

  // En lokal lambda (auto f = [...] {...}): dess fångster, eller nullptr.
  const Closure* closureOf(const Expr* e) const {
    for (;;) {  // en kopia som argument: f(less), less per värde
      e = e->IgnoreParenImpCasts();
      if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(e)) e = m->getSubExpr();
      else if (const auto* c = dyn_cast<CXXConstructExpr>(e); c != nullptr && c->getNumArgs() == 1 &&
                                                              c->getConstructor()->isCopyOrMoveConstructor())
        e = c->getArg(0);
      else break;
    }
    const auto* d = dyn_cast<DeclRefExpr>(e);
    if (d == nullptr) return nullptr;
    auto it = closures_.find(dyn_cast<VarDecl>(d->getDecl()));
    return it == closures_.end() ? nullptr : &it->second;
  }

  // Kroppens graf för en lokal lambda, med fångsterna som parametrar.
  // Bara det enkla fallet: inte mutable, inget this, inga init-fångster,
  // fångade variabler som inte är referenser, och olika platser för
  // fångsterna per referens. Annars, eller om kroppen inte går att följa:
  // som förut (anropet är okänd kod med fångsterna som in- och utdata).
  void closureBody(const LambdaExpr& le, const std::string& hidden, Closure& c) {
    if (le.isMutable()) return;
    const CXXMethodDecl* op = le.getCallOperator();
    if (op == nullptr || !op->hasBody() || op->isTemplated()) return;
    std::vector<CaptureParam> caps;
    std::vector<FlowValues> args;
    std::vector<std::string> refs, places;
    std::vector<std::pair<std::string, FlowValues>> copies;
    auto init = le.capture_init_begin();
    for (const LambdaCapture& cap : le.captures()) {
      const Expr* e = init != le.capture_init_end() ? *init++ : nullptr;
      if (!cap.capturesVariable() || e == nullptr) return;
      const auto* vd = dyn_cast<VarDecl>(cap.getCapturedVar());
      // En lokal referens är ett alias (aliases_), som kroppen inte ser; en
      // referensparameter är sin egen plats.
      if (vd == nullptr || vd->isInitCapture() || (vd->getType()->isReferenceType() && !isa<ParmVarDecl>(vd)) ||
          refLike(vd->getType()))
        return;
      bool byRef = cap.getCaptureKind() == LCK_ByRef;
      std::string name = vd->getNameAsString() + "~cap";
      caps.push_back({vd, name, byRef});
      if (byRef) {
        auto p = place(e);
        if (!p) return;
        for (const std::string& q : places)
          if (within(*p, q) || within(q, *p)) return;  // samma plats två gånger
        places.push_back(*p);
        args.push_back({FlowValue::read(*p)});
        refs.push_back(vd->getType().getNonReferenceType().isConstQualified() ? "" : *p);
      } else {
        // Värdet från när lambdan skapades: en egen del av den dolda lokalen
        // per kopia (sparas nedan, bara om kroppen går att följa).
        copies.emplace_back(hidden + "." + name, eval(e));
        args.push_back({FlowValue::read(hidden + "." + name)});
        refs.push_back("");
      }
    }
    FlowGraph body = Builder(*op, lib_, std::move(caps)).run();
    if (!body.unsupported.empty()) return;
    for (auto& [place, v] : copies) block_->stmts.push_back({FlowStmt::Kind::assign, place, std::move(v), {}, {}});
    c.usr = usrOf(*op);
    c.capArgs = std::move(args);
    c.capRefs = std::move(refs);
    c.capPlaces = std::move(places);
    FlowClosure closure{c.usr, {}};
    closure.body.push_back(std::move(body));
    g_.closures.push_back(std::move(closure));
  }

  static bool within(const std::string& a, const std::string& b) {
    return a == b || (a.size() > b.size() && a.starts_with(b) && (a[b.size()] == '.' || a[b.size()] == '['));
  }

  // Ett argument som är eller rymmer en plats lambdan fångar per
  // referens: kroppens sammanfattning antar att parametrarna är skilda.
  bool argumentAliasesCapture(const std::vector<const Expr*>& args, const Closure& c) {
    for (const Expr* a : args) {
      if (lambdaArgument(a) != nullptr || closureOf(a) != nullptr) return true;
      bool weak = false;
      auto p = place(a, weak);
      if (!p) continue;
      for (const std::string& q : c.capPlaces)
        if (within(*p, q) || within(q, *p)) return true;
    }
    return false;
  }

  // BRZ-8: ett std-anrop som ger objektet ett värde oberoende av det gamla
  // (`resets` i std.txt: clear, assign) eller en std-kopiering/flytt till ett
  // objekt av samma typ (`out = a`, `out = std::vector<int>{}`) är en hel
  // tilldelning: objektet beror bara på argumenten. Inte när ett argument är
  // en plats som anropet själv kan ändra (`out = std::move(x)`): då som förut.
  // Kan ett värde av typen köra egen kod vid kopiering, flytt, tilldelning
  // eller destruktion? En std-typ via sina mallargument, en egen klass via
  // sina specialmedlemmar, baser och fält. (vector::operator= återanvänder
  // befintliga element med elementets operator=: en egen som bara kopierar
  // vissa fält lämnar kvar beroenden på det gamla värdet.)
  // At any depth: "runs own code" is found along some path of fields,
  // bases, elements and template arguments, and a class met again (seen)
  // adds no new path, also through a cycle (`struct Node {
  // std::vector<Node> kids; }`).
  bool userCopyCode(QualType t) const {
    std::set<const CXXRecordDecl*> seen;
    return userCopyCode(t, seen);
  }
  bool userCopyCode(QualType t, std::set<const CXXRecordDecl*>& seen) const {
    t = t.getNonReferenceType().getCanonicalType();
    if (t->isScalarType()) return false;
    if (const auto* at = dyn_cast<ConstantArrayType>(t.getTypePtr())) return userCopyCode(at->getElementType(), seen);
    const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
    if (rd == nullptr || !rd->hasDefinition()) return true;
    rd = rd->getDefinition();
    if (!seen.insert(rd).second) return false;
    if (library::inStdNamespace(*rd)) {
      if (const auto* sp = dyn_cast<ClassTemplateSpecializationDecl>(rd))
        for (QualType a : typeArguments(*sp))  // a pack too: std::tuple<P, int>
          if (userCopyCode(a, seen)) return true;
      return false;
    }
    for (const CXXMethodDecl* m : rd->methods())
      if (m->isUserProvided() && (m->isCopyAssignmentOperator() || m->isMoveAssignmentOperator() ||
                                  isa<CXXDestructorDecl>(m) ||
                                  (isa<CXXConstructorDecl>(m) && cast<CXXConstructorDecl>(m)->isCopyOrMoveConstructor())))
        return true;
    for (const CXXBaseSpecifier& b : rd->bases())
      if (userCopyCode(b.getType(), seen)) return true;
    for (const FieldDecl* f : rd->fields())
      if (userCopyCode(f->getType(), seen)) return true;
    return false;
  }

  std::optional<FlowValues> resettingCall(const CallExpr* c, const FunctionDecl& callee) {
    const auto* md = dyn_cast<CXXMethodDecl>(&callee);
    if (lib_ == nullptr || md == nullptr || !objectMember(md) || md->isConst()) return std::nullopt;
    const LoanRule rule = libraryRule(*lib_, &callee);
    bool assignment = (md->isCopyAssignmentOperator() || md->isMoveAssignmentOperator()) &&
                      library::inStdNamespace(*md->getParent());
    if (!(rule.resets && !rule.origin.empty()) && !assignment) return std::nullopt;
    if (userCopyCode(fd_.getASTContext().getCanonicalTagType(md->getParent()))) return std::nullopt;
    const Expr* object = nullptr;
    std::vector<const Expr*> args(c->arg_begin(), c->arg_end());
    if (const auto* mc = dyn_cast<CXXMemberCallExpr>(c)) {
      object = mc->getImplicitObjectArgument();
      if (const auto* me = dyn_cast<MemberExpr>(mc->getCallee()->IgnoreParens()); me != nullptr && me->isArrow())
        return std::nullopt;
    } else if (isa<CXXOperatorCallExpr>(c) && !args.empty()) {
      object = args.front();
      args.erase(args.begin());
    }
    if (object == nullptr || !place(object)) return std::nullopt;
    // Alla kontroller före första eval: eval lägger ut anrop i blocket, och
    // avböjer vi efter det evaluerar call() argumenten en gång till (F9,
    // granskning 2026-12-04).
    for (unsigned i = 0; i < args.size(); ++i) {
      const ParmVarDecl* param = i < md->getNumParams() ? md->getParamDecl(i) : nullptr;
      if (param == nullptr) return std::nullopt;
      QualType t = param->getType();
      bool writable = t->isReferenceType() && !t->getPointeeType().isConstQualified();
      if (writable && args[i]->IgnoreParenImpCasts()->isGLValue()) return std::nullopt;
      if (refLike(t) || lambdaArgument(args[i]) != nullptr || closureOf(args[i]) != nullptr) return std::nullopt;
    }
    FlowValues v;
    for (const Expr* arg : args) {
      FlowValues a = eval(arg);
      v.insert(v.end(), a.begin(), a.end());
    }
    noteUnwind(callee);
    assign(object, std::move(v), false);
    if (md->getReturnType()->isVoidType()) return FlowValues{};
    return eval(object);
  }

  // BRZ-10: a local std::function whose values are all seen in the
  // function (StdFunctionLocals.hpp). Its value is what chose the target and
  // the copies its lambda took; a call goes to a dispatcher of the
  // function's own, as for a function pointer (BRZ-9), that also takes the
  // places the lambdas capture by reference, read and, when not const,
  // written by the call.
  const pork::StdFunctionGroup* stdFunctionGroup(const VarDecl* v) {
    if (!stdFunctionsScanned_) {
      stdFunctionsScanned_ = true;
      stdFunctions_ = pork::stdFunctionLocals(fd_);
    }
    auto it = stdFunctions_.find(v);
    return it == stdFunctions_.end() ? nullptr : it->second.get();
  }

  bool stdFunctionFollowed(const VarDecl& v, const pork::StdFunctionGroup& g) {
    if (!g.reason.empty()) {
      fail(g.reason);
      return false;
    }
    if (g.inAlgorithm) {
      fail("std::function '" + v.getNameAsString() + "' given to a std algorithm (not followed yet)");
      return false;
    }
    return true;
  }

  // A lambda target's captures as the body's parameters (closureBody's
  // conditions); nullopt (with fail) otherwise.
  std::optional<std::vector<CaptureParam>> stdFunctionCaptures(const LambdaExpr& le) {
    std::vector<CaptureParam> caps;
    for (const LambdaCapture& cap : le.captures()) {
      const auto* vd = cap.capturesVariable() ? dyn_cast<VarDecl>(cap.getCapturedVar()) : nullptr;
      if (vd == nullptr || vd->isInitCapture() || (vd->getType()->isReferenceType() && !isa<ParmVarDecl>(vd)) ||
          refLike(vd->getType())) {
        fail("std::function holding a lambda whose captures are not followed");
        return std::nullopt;
      }
      caps.push_back({vd, vd->getNameAsString() + "~cap", cap.getCaptureKind() == LCK_ByRef});
    }
    return caps;
  }

  // What a source gives the local: the copies a lambda takes, the value of
  // the local copied; a function name or empty, nothing.
  std::optional<FlowValues> stdFunctionValue(const pork::StdFunctionSource& s) {
    if (s.copy != nullptr) return FlowValues{FlowValue::read(localName(s.copy))};
    FlowValues v;
    if (s.lambda != nullptr) {
      if (!stdFunctionCaptures(*s.lambda)) return std::nullopt;
      auto init = s.lambda->capture_init_begin();
      for (const LambdaCapture& cap : s.lambda->captures()) {
        const Expr* e = *init++;
        if (cap.getCaptureKind() == LCK_ByCopy) append(v, eval(e));
      }
    }
    return v;
  }

  const VarDecl* stdFunctionLocalOf(const Expr* e) {
    const auto* dr = e != nullptr ? dyn_cast<DeclRefExpr>(e->IgnoreParenImpCasts()) : nullptr;
    const auto* v = dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
    return v != nullptr && pork::stdFunctionLocalVar(*v) ? v : nullptr;
  }

  std::optional<FlowValues> stdFunctionUse(const CallExpr& c) {
    if (const auto* mc = dyn_cast<CXXMemberCallExpr>(&c))
      if (const auto* cd = dyn_cast_or_null<CXXConversionDecl>(mc->getMethodDecl());
          cd != nullptr && pork::stdFunctionClass(cd->getParent()) != nullptr)
        if (const VarDecl* v = stdFunctionLocalOf(mc->getImplicitObjectArgument())) {
          const pork::StdFunctionGroup* g = stdFunctionGroup(v);
          if (g == nullptr || !stdFunctionFollowed(*v, *g)) return FlowValues{};
          return FlowValues{FlowValue::read(localName(v))};
        }
    const auto* oc = dyn_cast<CXXOperatorCallExpr>(&c);
    const auto* md = oc != nullptr ? dyn_cast_or_null<CXXMethodDecl>(oc->getDirectCallee()) : nullptr;
    if (md == nullptr || oc->getNumArgs() < 1 || pork::stdFunctionClass(md->getParent()) == nullptr) return std::nullopt;
    const VarDecl* v = stdFunctionLocalOf(oc->getArg(0));
    if (v == nullptr) return std::nullopt;
    const pork::StdFunctionGroup* g = stdFunctionGroup(v);
    if (g == nullptr || !stdFunctionFollowed(*v, *g)) return FlowValues{};
    if (oc->getOperator() == OO_Equal && oc->getNumArgs() == 2) {
      auto src = pork::stdFunctionSource(*v, oc->getArg(1), pork::stdFunctionConversion(*md) != nullptr);
      if (!src) {
        fail(src.error());
        return FlowValues{};
      }
      auto val = stdFunctionValue(*src);
      if (!val) return FlowValues{};
      block_->stmts.push_back({FlowStmt::Kind::assign, localName(v), std::move(*val), {}, noteAt("the assignment to '" + v->getNameAsString() + "'", &c)});
      return FlowValues{};
    }
    if (oc->getOperator() != OO_Call) return std::nullopt;
    const CXXMethodDecl* sig = pork::stdFunctionSignature(*v);
    if (sig == nullptr || refLike(sig->getReturnType()) || sig->getReturnType()->isReferenceType()) {
      fail("call of a std::function whose signature is not only value types");
      return FlowValues{};
    }
    for (const ParmVarDecl* p : sig->parameters())
      if (p->getType()->isReferenceType() || refLike(p->getType())) {
        fail("call of a std::function whose signature is not only value types");
        return FlowValues{};
      }
    // The places the lambda targets capture by reference, each once.
    std::vector<std::string> places;
    std::vector<bool> writable;
    std::map<std::pair<std::size_t, unsigned>, std::size_t> capIndex;  // (target, capture) -> place
    for (std::size_t t = 0; t < g->targets.size(); ++t) {
      const LambdaExpr* le = g->targets[t].lambda;
      if (le == nullptr) continue;
      if (!stdFunctionCaptures(*le)) return FlowValues{};
      auto init = le->capture_init_begin();
      unsigned k = 0;
      for (const LambdaCapture& cap : le->captures()) {
        const Expr* e = *init++;
        if (cap.getCaptureKind() == LCK_ByRef) {
          auto p = place(e);
          if (!p) {
            fail("std::function holding a lambda that captures by reference something that is not a known place");
            return FlowValues{};
          }
          auto it = std::ranges::find(places, *p);
          for (const std::string& q : places)
            if (q != *p && (within(*p, q) || within(q, *p))) {
              fail("std::function holding lambdas that capture overlapping places by reference");
              return FlowValues{};
            }
          if (it == places.end()) {
            places.push_back(*p);
            writable.push_back(!e->getType().isConstQualified());
            it = places.end() - 1;
          } else if (!e->getType().isConstQualified()) {
            writable[it - places.begin()] = true;
          }
          capIndex[{t, k}] = static_cast<std::size_t>(it - places.begin());
        }
        ++k;
      }
    }
    const unsigned n = sig->getNumParams();
    auto [it, fresh] = stdDispatchers_.try_emplace(g, "");
    if (fresh) {
      it->second = usrOf(fd_) + "#function:" + localName(v);
      FlowGraph d;
      d.params.push_back("pointer");
      for (unsigned i = 0; i < n; ++i) d.params.push_back("arg" + std::to_string(i));
      d.outputs.assign(d.params.size(), false);
      d.outside.assign(d.params.size(), false);
      for (std::size_t k = 0; k < places.size(); ++k) {
        d.params.push_back("cap" + std::to_string(k));
        d.outputs.push_back(writable[k]);
        d.outside.push_back(true);
      }
      d.returnsValue = !sig->getReturnType()->isVoidType();
      const unsigned nt = static_cast<unsigned>(g->targets.size());
      d.blocks.resize(nt + 2);
      d.entry = 0;
      d.exit = nt + 1;
      d.blocks[0].cond = {FlowValue::read("pointer")};
      if (nt == 0) d.blocks[0].succs.push_back(d.exit);
      for (unsigned t = 0; t < nt; ++t) {
        const pork::StdFunctionTarget& target = g->targets[t];
        FlowCall tc;
        tc.id = t;
        if (target.fn != nullptr) {
          const FunctionDecl* def = target.fn->getDefinition() != nullptr ? target.fn->getDefinition() : target.fn;
          tc.usr = usrOf(*def);
          tc.name = def->getQualifiedNameAsString();
        } else {
          const CXXMethodDecl* op = target.lambda->getCallOperator();
          tc.usr = usrOf(*op);
          tc.name = "lambda";
          tc.library = false;
          if (stdLambdaBodies_.insert(tc.usr).second) {
            auto caps = stdFunctionCaptures(*target.lambda);
            if (!caps) return FlowValues{};
            FlowGraph body = Builder(*op, lib_, std::move(*caps)).run();
            if (!body.unsupported.empty()) {
              fail("std::function holding a lambda whose flow is not computed: " + body.unsupported);
              return FlowValues{};
            }
            FlowClosure closure{tc.usr, {}};
            closure.body.push_back(std::move(body));
            g_.closures.push_back(std::move(closure));
          }
          unsigned k = 0;
          for (const LambdaCapture& cap : target.lambda->captures()) {
            if (cap.getCaptureKind() == LCK_ByRef) {
              std::size_t q = capIndex.at({t, k});
              std::string cp = "cap" + std::to_string(q);
              tc.args.push_back({FlowValue::read(cp)});
              tc.refs.push_back(cap.getCapturedVar()->getType().isConstQualified() ? "" : cp);
            } else {
              tc.args.push_back({FlowValue::read("pointer")});
              tc.refs.push_back("");
            }
            ++k;
          }
        }
        for (unsigned i = 0; i < n; ++i) {
          tc.args.push_back({FlowValue::read("arg" + std::to_string(i))});
          tc.refs.push_back("");
        }
        FlowBlock& b = d.blocks[t + 1];
        b.stmts.push_back({FlowStmt::Kind::call, {}, {}, std::move(tc), {}});
        FlowValues result;
        if (d.returnsValue) result = {FlowValue::result(t), FlowValue::read("pointer")};
        b.stmts.push_back({FlowStmt::Kind::ret, {}, std::move(result), {}, {}});
        b.succs = {d.exit};
        d.blocks[0].succs.push_back(t + 1);
      }
      FlowClosure closure{it->second, {}};
      closure.body.push_back(std::move(d));
      g_.closures.push_back(std::move(closure));
    } else if (stdDispatcherPlaces_[g] != places) {
      fail("std::function calls that capture different places");
      return FlowValues{};
    }
    stdDispatcherPlaces_[g] = places;
    FlowCall fc;
    fc.id = nextCall_++;
    fc.usr = it->second;
    fc.name = v->getNameAsString();
    fc.library = false;
    fc.args.push_back({FlowValue::read(localName(v))});
    fc.refs.push_back("");
    for (unsigned i = 1; i < oc->getNumArgs(); ++i) {
      fc.args.push_back(eval(oc->getArg(i)));
      fc.refs.push_back("");
    }
    for (std::size_t k = 0; k < places.size(); ++k) {
      fc.args.push_back({FlowValue::read(places[k])});
      fc.refs.push_back(writable[k] ? places[k] : "");
    }
    block_->unwindAfter.insert(block_->stmts.size());
    unsigned id = fc.id;
    FlowNote note = isExpressionStatement(&c) ? noteAt("the call of '" + fc.name + "'", &c) : FlowNote{};
    block_->stmts.push_back({FlowStmt::Kind::call, {}, {}, std::move(fc), std::move(note)});
    return FlowValues{FlowValue::result(id)};
  }

  // STN-203: a call through a local function pointer with known targets.
  // The call goes to a dispatcher of the function's own (in g_.closures, as
  // a lambda's body): its first parameter is the pointer, and it calls the
  // target the pointer names with the other parameters. What it returns
  // depends on what that target's result depends on and on the pointer,
  // which chose the target. The signature has only value types, so the
  // call writes nothing of the caller's.
  FlowValues pointerCall(const CallExpr& c, const VarDecl& p) {
    auto targets = pork::pointerTargets(p);
    if (!targets) {
      fail("call through a function pointer whose targets are not known: " + targets.error());
      return {};
    }
    const auto* ft = p.getType()->getPointeeType()->getAs<FunctionProtoType>();
    bool values = ft != nullptr && !ft->isVariadic() && !ft->getReturnType()->isReferenceType() &&
                  !refLike(ft->getReturnType()) && ft->getNumParams() == c.getNumArgs();
    for (unsigned i = 0; values && i < ft->getNumParams(); ++i)
      values = !ft->getParamType(i)->isReferenceType() && !refLike(ft->getParamType(i));
    if (!values) {
      fail("call through a function pointer whose signature is not only value types");
      return {};
    }
    std::string pointer = localName(&p);
    auto [it, fresh] = dispatchers_.try_emplace(&p, "");
    if (fresh) {
      it->second = usrOf(fd_) + "#pointer:" + pointer;
      FlowGraph d;
      d.params.push_back("pointer");
      for (unsigned i = 0; i < ft->getNumParams(); ++i) d.params.push_back("arg" + std::to_string(i));
      d.outputs.assign(d.params.size(), false);
      d.outside.assign(d.params.size(), false);
      d.returnsValue = !ft->getReturnType()->isVoidType();
      const unsigned n = static_cast<unsigned>(targets->size());
      d.blocks.resize(n + 2);
      d.entry = 0;
      d.exit = n + 1;
      d.blocks[0].cond = {FlowValue::read("pointer")};
      for (unsigned t = 0; t < n; ++t) {
        const FunctionDecl& target = *(*targets)[t];
        FlowCall tc;
        tc.id = t;
        tc.usr = usrOf(target);
        tc.name = target.getQualifiedNameAsString();
        for (unsigned i = 0; i < ft->getNumParams(); ++i) {
          tc.args.push_back({FlowValue::read("arg" + std::to_string(i))});
          tc.refs.push_back("");
        }
        FlowBlock& b = d.blocks[t + 1];
        b.stmts.push_back({FlowStmt::Kind::call, {}, {}, std::move(tc), {}});
        FlowValues result;
        if (d.returnsValue) result = {FlowValue::result(t), FlowValue::read("pointer")};
        b.stmts.push_back({FlowStmt::Kind::ret, {}, std::move(result), {}, {}});
        b.succs = {d.exit};
        d.blocks[0].succs.push_back(t + 1);
      }
      FlowClosure closure{it->second, {}};
      closure.body.push_back(std::move(d));
      g_.closures.push_back(std::move(closure));
    }
    FlowCall fc;
    fc.id = nextCall_++;
    fc.usr = it->second;
    fc.name = p.getNameAsString();
    fc.args.push_back({FlowValue::read(pointer)});
    fc.refs.push_back("");
    for (const Expr* a : c.arguments()) {
      fc.args.push_back(eval(a));
      fc.refs.push_back("");
    }
    if (!ft->isNothrow()) block_->unwindAfter.insert(block_->stmts.size());
    unsigned id = fc.id;
    FlowNote note = isExpressionStatement(&c) ? noteAt("the call of '" + fc.name + "'", &c) : FlowNote{};
    block_->stmts.push_back({FlowStmt::Kind::call, {}, {}, std::move(fc), std::move(note)});
    return {FlowValue::result(id)};
  }

  // STN-171 combines construction and the draw into one input effect.
  // The write to the unaliased temporary ends with the expression.
  static bool temporaryDraw(const CXXMethodDecl& md, const Expr* object) {
    if (md.getOverloadedOperator() != OO_Call || !library::systemDeclaration(md) ||
        md.getParent()->getQualifiedNameAsString() != "std::random_device") return false;
    const auto* tmp = dyn_cast<MaterializeTemporaryExpr>(object->IgnoreParens());
    if (!tmp || tmp->getExtendingDecl()) return false;
    const Expr* init = tmp->getSubExpr()->IgnoreParens();
    if (const auto* bound = dyn_cast<CXXBindTemporaryExpr>(init)) init = bound->getSubExpr()->IgnoreParens();
    const auto* ctor = dyn_cast<CXXTemporaryObjectExpr>(init);
    return ctor && !ctor->getNumArgs() && ctor->getConstructor()->isDefaultConstructor() &&
           library::systemDeclaration(*ctor->getConstructor()) && ctor->getConstructor()->getParent() == md.getParent();
  }

  // STN-273: a vector load reads the bytes of b from position k as `b[k]`
  // does: its value depends on the elements of b, on k and on the other
  // arguments (a merging load's vector), not on the pointer alone. A store
  // writes them.
  std::optional<FlowValues> vectorAccess(const CallExpr& c) {
    const ASTContext& ctx = fd_.getASTContext();
    if (!intrinsicCall(c, ctx)) return std::nullopt;
    auto mem = memoryIntrinsic(c.getDirectCallee()->getName());
    if (!mem || mem->pointer >= c.getNumArgs()) return std::nullopt;
    auto at = vectorPlace(c.getArg(mem->pointer), ctx);
    if (!at) return std::nullopt;
    // A store into a span, as memcpy into one (STN-255): the flow does not
    // follow it.
    if (mem->store && at->span) {
      fail("vector store into a span");
      return FlowValues{};
    }
    auto base = place(at->buffer);
    if (!base) {
      fail(std::string("vector ") + (mem->store ? "store into" : "load from") + " a buffer that is not a known place");
      return FlowValues{};
    }
    FlowValues v = at->offset != nullptr ? eval(at->offset) : FlowValues{};
    if (!mem->store) v.push_back(FlowValue::read(*base + "[*]"));
    for (unsigned i = 0; i < c.getNumArgs(); ++i)
      if (i != mem->pointer) append(v, eval(c.getArg(i)));
    if (!mem->store) return v;
    // A store into an array, std::array or std::vector: the elements as a
    // whole then also depend on the vector and on k, as after `b[k] = v`
    // (a weak write: the other elements keep theirs).
    if (innerWrites_.insert(&c).second) {
      append(v, indexOf(at->buffer));
      block_->stmts.push_back({FlowStmt::Kind::weak, *base + "[*]", std::move(v), {},
                               noteAt("the vector store into '" + display(*base) + "'", &c), false});
    }
    return FlowValues{};
  }

  FlowValues call(const CallExpr* c) {
    if (auto v = stdFunctionUse(*c)) return *v;  // BRZ-10
    const FunctionDecl* callee = c->getDirectCallee();
    if (callee == nullptr) {
      if (const VarDecl* p = pointerCalleeOf(*c)) return pointerCall(*c, *p);
      fail("call through a pointer or a lambda");
      return {};
    }
    if (library::vectorSwapWithLoan(*c)) {
      fail("vector swap with a saved element");
      return {};
    }
    // Tilldelning av en klass med standardoperator=: en vanlig tilldelning,
    // bara om ingen medlem har egen kopierings- eller flyttkod (F2, granskning
    // 2026-12-04: en egen operator= i ett fält kan lämna delar orörda).
    // Värdet är objektet efter tilldelningen (F8).
    if (const auto* op = dyn_cast<CXXOperatorCallExpr>(c);
        op != nullptr && op->getOperator() == OO_Equal && (callee->isDefaulted() || callee->isTrivial()) &&
        !userCopyCode(op->getArg(0)->getType())) {
      bool weak = false;
      auto p = place(op->getArg(0), weak);
      if (p && !weak) {
        const auto note = noteAt("the assignment to '" + display(*p) + "'", op->getArg(0));
        const auto* lhs = dyn_cast<DeclRefExpr>(op->getArg(0)->IgnoreParens());
        const auto* dst = lhs ? dyn_cast<VarDecl>(lhs->getDecl()) : nullptr;
        if ((dst && dst->hasLocalStorage() && !isa<ParmVarDecl>(dst) && !dst->getType()->isReferenceType() &&
             callee->isImplicit() && callee->isTrivial() && partwise(dst->getType()) &&
             copyParameter(*dst, op->getArg(1), note)) ||
            fieldwiseList(*p, op->getArg(1), note))
          return eval(op->getArg(0));
      }
      assign(op->getArg(0), eval(op->getArg(1)), false);
      return eval(op->getArg(0));
    }
    if (std::optional<FlowValues> r = resettingCall(c, *callee)) return *r;
    if (std::optional<FlowValues> r = vectorAccess(*c)) return *r;
    if (library::inStdNamespace(*callee) && callee->getIdentifier() != nullptr && callee->getName() == "async")
      if (std::optional<FlowValues> r = taskCall(*c, llvm::ArrayRef<const Expr*>(c->getArgs(), c->getNumArgs()), true, "std::async"))
        return *r;
    FlowCall fc;
    fc.id = nextCall_++;
    fc.usr = usrOf(*callee);
    fc.name = callee->getQualifiedNameAsString();
    fc.library = library::flowLibraryCall(*callee);
    // [fs.op.funcs]: a free function in std::filesystem reads or changes the
    // file system, which is not a place of the function. What it returns and
    // writes depends on it, and the flow has no place to say so: a flow that
    // depends only on the arguments would be wrong (BRZ-2).
    if (fileSystemOperation(*callee)) {
      fail("call of '" + fc.name + "' depends on the file system, which is not a place of the function");
      return {};
    }
    // [util.smartptr.shared.obs], [util.smartptr.weak.obs]: use_count,
    // expired and lock read the control block, which every owner and
    // observer of the object shares. A reset or a copy of another owner
    // changes it, and the flow does not follow that (BRZ-3).
    if (std::optional<std::string> q = flowtypes::ownershipQuery(*callee)) {
      fail("call of '" + *q + "' reads the count of owners, which other owners change");
      return {};
    }
    std::vector<const Expr*> args(c->arg_begin(), c->arg_end());
    const auto* md = dyn_cast<CXXMethodDecl>(callee);
    if (md != nullptr && objectMember(md)) {
      const Expr* object = nullptr;
      bool arrow = false;
      if (const auto* mc = dyn_cast<CXXMemberCallExpr>(c)) {
        object = mc->getImplicitObjectArgument();
        if (const auto* me = dyn_cast<MemberExpr>(mc->getCallee()->IgnoreParens())) arrow = me->isArrow();
      } else if (isa<CXXOperatorCallExpr>(c) && !args.empty()) {
        object = args.front();
        args.erase(args.begin());
      }
      if (object == nullptr) {
        fail("method call without an object");
        return {};
      }
      if (md->getParent()->isLambda()) {  // f(...) för en lokal lambda
        // [a] { ... }(): fångsterna direkt, som för en lambda som argument.
        if (const LambdaExpr* le = lambdaArgument(object)) {
          if (!lambda(*le, fc)) return {};
          goto arguments;
        }
        const Closure* cl = closureOf(object);
        if (cl == nullptr) {
          fail("call of a lambda that is not a local lambda");
          return {};
        }
        // Kroppens sammanfattning, om den finns och inget argument är
        // en plats lambdan fångar per referens.
        if (!cl->usr.empty() && !argumentAliasesCapture(args, *cl)) {
          fc.usr = cl->usr;
          fc.library = false;
          for (std::size_t i = 0; i < cl->capArgs.size(); ++i) {
            fc.args.push_back(cl->capArgs[i]);
            fc.refs.push_back(cl->capRefs[i]);
          }
          goto arguments;
        }
        addClosure(*cl, fc);
        goto arguments;
      }
      {
      std::optional<std::string> p;
      if (arrow) {
        if (isa<CXXThisExpr>(object->IgnoreParenImpCasts())) p = "this";
      } else {
        p = streamPlace(object);
      }
      // Ett dispatchande anrop kan nå vilken override som helst: okänd kod
      // (konservativt), inte den statiskt valda metodens flöde.
      if (isDispatch(*c, *md, object)) {
        fc.usr.clear();
        fc.port = true;
      }
      bool writes = writesThis(*md);
      if (!arrow && args.empty() && temporaryDraw(*md, object)) {
        writes = false;
        // The draw consumes external input and may throw. Keep the
        // call, including control flow and the state at exceptional exit.
        fc.library = false;
        fc.throws = true;
      }
      // BRZ-11: a const member of a followed string view only reads (its
      // characters are const); remove_prefix, remove_suffix and operator=
      // change the view itself.
      if (const VarDecl* view = arrow ? nullptr : trackedView(object)) {
        writes = !md->isConst();
        if (writes) p = localName(view);
      }
      // BRZ-12: a const member of a standard iterator (`*s.begin()`,
      // `s.rbegin()->x`) changes nothing itself; a write through the
      // reference it gives is an expression of its own, which needs a place.
      if (writes && md->isConst() && flowtypes::stdIterator(md->getParent())) writes = false;
      // STN-170: the classic locale's implementation pointer does not
      // make name() or equality a write. Still evaluate both operands.
      if (writes && !arrow && md->isConst() && library::systemDeclaration(*md) &&
          md->getParent()->getQualifiedNameAsString() == "std::locale" &&
          ((md->getIdentifier() && md->getName() == "name" && args.empty()) ||
           (md->getOverloadedOperator() == OO_EqualEqual && args.size() == 1)))
        writes = false;
      // STN-171: `if (std::getline(std::istringstream(t), s))`: the stream
      // the read returns is a temporary that ends with the full
      // expression; its state is no place of the function.
      if (writes && !p && !arrow) {
        const Expr* root = object;
        while (const Expr* st = returnedStream(root)) root = st;
        if (temporaryInStreamSource(root) != nullptr) writes = false;
      }
      if (writes && !p) {
        fail("call of '" + fc.name + "' changes an object that is not a known place");
        return {};
      }
      fc.partwise.insert(static_cast<unsigned>(fc.args.size()));
      FlowValues self = eval(object);
      // q->get(): metoden läser objektet q pekar på nu, inte bara pekaren
      // (hål före 2026-12-05: `x.v = b; return q->get();` räknades bara som q).
      if (arrow && !isa<CXXThisExpr>(object->IgnoreParenImpCasts()) && !optionalArrow(object)) {
        const auto* dr = dyn_cast<DeclRefExpr>(object->IgnoreParenImpCasts());
        const auto* vd = dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
        auto targets = vd != nullptr ? pointerTargets(vd) : std::nullopt;
        if (!targets) {
          fail("read through a pointer");
          return {};
        }
        for (const std::string& t : *targets) self.push_back(FlowValue::read(t));
      }
      fc.args.push_back(std::move(self));
      fc.refs.push_back(writes ? *p : "");
      // v[i].set(x): indexet avgör vilket element metoden ändrar.
      if (writes)
        if (FlowValues ix = indexOf(object); !ix.empty()) {
          fc.refIndex.resize(fc.refs.size());
          fc.refIndex.back() = std::move(ix);
        }
      }
    }
  arguments:
    std::vector<std::string> streamArgs;  // STN-170 del 1
    std::vector<std::string> emptiedOwners;  // BRZ-3: owners moved into parameters by value
    for (unsigned i = 0; i < args.size(); ++i) {
      // STN-170: `std::println(stderr, ...)`: strömmen är ingen plats, inte
      // heller std::cout eller en std::ostream&-parameter, som för `<<`.
      if (i == 0 && (standardFile(args[i]) || !standardStream(args[i]).empty()))
        continue;
      // Formatsträngen är en konstant som bara lånar en literal.
      if (formatStringFromLiteral(withoutConversions(args[i]))) continue;
      if (const LambdaExpr* le = lambdaArgument(args[i])) {
        if (!lambda(*le, fc)) return {};
        continue;
      }
      // STN-170 del 1: en lokal ström till en std::ostream&-parameter. Den
      // anropades utdata dit syns inte i dess flöde (strömmen är ingen plats
      // där): strömmen kan efteråt bero på alla argument (se nedan).
      if (!localStream(args[i]).empty() || (i == 0 && !streamParameter(args[i]).empty())) {
        auto p = place(args[i]);
        if (!p) {
          fail("call of '" + fc.name + "' with a stream that is not a known place");
          return {};
        }
        streamArgs.push_back(*p);
        fc.args.push_back(eval(args[i]));
        fc.refs.push_back("");
        continue;
      }
      if (const Closure* cl = closureOf(args[i])) {
        addClosure(*cl, fc);
        continue;
      }
      const ParmVarDecl* param = i < callee->getNumParams() ? callee->getParamDecl(i) : nullptr;
      QualType t = param != nullptr ? param->getType() : QualType();
      // BRZ-3: an owner moved into a parameter by value (`take(std::move(a))`)
      // passes a's value; a is empty after the call, a write recorded there
      // (emptiedOwners), so a later read of a depends on whether the call
      // ran. An initializer is evaluated twice (as a root of its own in the
      // CFG and in the declaration): the first evaluation keeps a's value in
      // a place of its own (movedOwners_) and empties a, a later one reads
      // that place.
      if (!t.isNull() && !t->isReferenceType() && scalarOwner(t))
        if (const auto* mc = dyn_cast<CXXConstructExpr>(args[i]->IgnoreImplicit());
            mc != nullptr && mc->getNumArgs() == 1 && scalarMoveConstructor(*mc->getConstructor(), owners_))
          if (auto source = movedLocal(mc->getArg(0))) {
            // Under && or || or in a branch of ?: the move may not run: a is
            // empty or not depending on a condition, which the write here
            // would not carry.
            if (mayBeSkipped(args[i])) {
              fail("owner moved into a parameter by value inside &&, || or ?:");
              return {};
            }
            auto [it, first] = movedOwners_.try_emplace(mc, "~moved" + std::to_string(movedOwners_.size() + 1));
            if (first) {
              block_->stmts.push_back({FlowStmt::Kind::assign, it->second, {FlowValue::read(*source)}, {}, {}});
              emptiedOwners.push_back(*source);
            }
            fc.args.push_back({FlowValue::read(it->second)});
            fc.refs.push_back("");
            continue;
          }
      bool writable = !t.isNull() && t->isReferenceType() && !t->getPointeeType().isConstQualified();
      // A std::string_view parameter of the callee only reads (as for the
      // function's own parameters): the argument is read, nothing is written.
      // A function pointer argument names a function: nothing is written
      // through it (BRZ-9).
      // A comparison operator of std (==, !=, <, <=, >, >=, <=>) with two
      // iterators or views compares them; it writes through neither
      // ([iterator.requirements], [reverse.iter.cmp]): the arguments are read.
      if (!t.isNull() && !writable && refLike(t) && stdComparison(*callee)) {
        fc.args.push_back(eval(args[i]));
        fc.refs.push_back("");
        continue;
      }
      // BRZ-12: a comparison or difference of standard iterators
      // (`s.end() != s.begin()`) only reads them.
      bool iteratorOperand = !t.isNull() && !writable && flowtypes::iteratorOperator(*callee) &&
                             flowtypes::stdIterator(t.getNonReferenceType()->getAsCXXRecordDecl());
      if (!t.isNull() && !writable && refLike(t) && !stringViewParameter(t) && !t->isFunctionPointerType() &&
          !iteratorOperand) {
        // x.begin() or x.end() of a local or a by-value parameter, to a std
        // function (std::transform(s.begin(), s.end(), s.begin(), f)): it can
        // write x's elements and nothing else, with values from all arguments.
        if (auto p = fc.library ? elementsOfLocal(args[i]) : std::nullopt) {
          fc.args.push_back(eval(args[i]));
          fc.refs.push_back(*p);
          continue;
        }
        // STN-191: a position in an array of the function (`s.copy(a, 2)`,
        // `std::fill(a, a + 4, c)`): it can write the array's elements and
        // nothing else.
        if (auto p = fc.library ? elementsOfArray(args[i]) : std::nullopt) {
          fc.args.push_back(eval(args[i]));
          fc.refs.push_back(*p);
          continue;
        }
        fail(pork::stdFunctionClass(t.getNonReferenceType()->getAsCXXRecordDecl()) != nullptr
                 ? "call of '" + fc.name + "' with a std::function argument, whose target is not followed there (BRZ-10)"
                 : "call of '" + fc.name + "' can write through an iterator, pointer or view argument");
        return {};
      }
      if (writable) {
        auto p = place(args[i]);
        if (!p && t->isRValueReferenceType()) p = movedLocal(args[i]);
        if (!p) p = streamPlace(args[i]);
        if (!p) {
          // En temporär bunden till T&& ändras utan att någon ser det.
          if (t->isRValueReferenceType() && !args[i]->IgnoreParenImpCasts()->isGLValue()) {
            fc.args.push_back(eval(args[i]));
            fc.refs.push_back("");
            continue;
          }
          fail("call of '" + fc.name + "' changes an argument that is not a known place");
          return {};
        }
        fc.args.push_back(eval(args[i]));
        fc.refs.push_back(*p);
        // out[i]: indexet avgör vilket element som skrivs (svag skrivning, Flow.cpp).
        if (FlowValues ix = indexOf(args[i]); !ix.empty()) {
          fc.refIndex.resize(fc.refs.size());
          fc.refIndex.back() = std::move(ix);
        }
      } else {
        if (!t.isNull() && (t->isReferenceType() || partwise(t)) && isPlaceOfType(args[i], t))
          fc.partwise.insert(static_cast<unsigned>(fc.args.size()));
        fc.args.push_back(eval(args[i]));
        fc.refs.push_back("");
      }
    }
    if (fc.library) {
      llvm::SmallVector<const Expr*, 4> all;
      if (const auto* m = dyn_cast<CXXMemberCallExpr>(c)) all.push_back(m->getImplicitObjectArgument());
      for (const Expr* a : c->arguments()) all.push_back(a);
      fc.throws = stdThrows(*callee, all);
    }
    if (fc.throws || !fc.library || mayNeedStorage(*callee)) noteUnwind(*callee);
    unsigned id = fc.id;
    callIds_[c] = id;
    if (std::ranges::any_of(handled_, [&](const auto& h) { return h.second == c; }))
      callAt_[c] = {static_cast<unsigned>(block_ - g_.blocks.data()), block_->stmts.size()};
    FlowValues all;
    for (const FlowValues& a : fc.args) all.insert(all.end(), a.begin(), a.end());
    all.push_back(FlowValue::result(id));
    FlowNote note = isExpressionStatement(c) ? noteAt("the call of '" + fc.name + "'", c) : FlowNote{};
    block_->stmts.push_back({FlowStmt::Kind::call, {}, {}, std::move(fc), std::move(note)});
    // BRZ-3: each owner moved into a parameter by value is empty after the
    // call, as after a direct local move (declare()).
    for (const std::string& owner : emptiedOwners)
      block_->stmts.push_back({FlowStmt::Kind::assign, owner, {}, {}, {}, false, true});
    for (const std::string& st : streamArgs) {
      FlowStmt set{FlowStmt::Kind::assign, st, all, {}, {}};
      set.part = true;
      block_->stmts.push_back(std::move(set));
    }
    return {FlowValue::result(id)};
  }

  // [string.io], [istream.formatted]: std::getline(in, s) and `in >> x`
  // return their stream `in` (the call's argument, or the object of a member
  // operator>>). The stream argument, or nullptr.
  static const Expr* returnedStream(const Expr* e) {
    const auto* c = dyn_cast<CallExpr>(e->IgnoreParenImpCasts());
    const FunctionDecl* callee = c != nullptr ? c->getDirectCallee() : nullptr;
    if (callee == nullptr || c->getNumArgs() == 0) return nullptr;
    QualType rt = callee->getReturnType();
    const CXXRecordDecl* rd = rt->isLValueReferenceType() ? rt.getNonReferenceType()->getAsCXXRecordDecl() : nullptr;
    if (rd == nullptr || !library::inStdNamespace(*rd) || rd->getName() != "basic_istream") return nullptr;
    bool getline = callee->getIdentifier() != nullptr && callee->getName() == "getline" &&
                   !isa<CXXMethodDecl>(callee) && library::inStdNamespace(*callee);
    bool extract = callee->getOverloadedOperator() == OO_GreaterGreater &&
                   (library::inStdNamespace(*callee) ||
                    (isa<CXXMethodDecl>(callee) && library::inStdNamespace(*cast<CXXMethodDecl>(callee)->getParent())));
    if (!getline && !extract) return nullptr;
    if (const auto* mc = dyn_cast<CXXMemberCallExpr>(c)) return mc->getImplicitObjectArgument();
    return c->getArg(0);
  }

  // The place of a stream, also through calls that return it
  // (`std::getline(in, s)`, `in >> a >> b`). The calls themselves are
  // evaluated where the expression is.
  std::optional<std::string> streamPlace(const Expr* e) {
    if (auto p = place(e)) return p;
    if (const Expr* s = returnedStream(e)) return streamPlace(s);
    return std::nullopt;
  }

  // std::shared_ptr's constructor from a std::weak_ptr (also libstdc++'s
  // __shared_ptr from __weak_ptr).
  static bool sharedFromWeak(const CXXConstructExpr& c) {
    auto stdClassNamed = [](const CXXRecordDecl* r, llvm::StringRef name) {
      if (r == nullptr || !library::inStdNamespace(*r) || r->getIdentifier() == nullptr) return false;
      llvm::StringRef n = r->getName();
      n.consume_front("__");
      return n == name;
    };
    const CXXConstructorDecl* ctor = c.getConstructor();
    if (!stdClassNamed(ctor->getParent(), "shared_ptr")) return false;
    return std::ranges::any_of(ctor->parameters(), [&](const ParmVarDecl* p) {
      return stdClassNamed(p->getType().getNonReferenceType()->getAsCXXRecordDecl(), "weak_ptr");
    });
  }

  // BRZ-2 excludes resource failures. Retain its classification for
  // simple free functions (min, abs, ...), but allow for allocation by
  // owner factories, string operations, algorithms with scratch storage
  // and potentially throwing member calls on containers.
  static bool mayNeedStorage(const FunctionDecl& f) {
    if (isa<CXXMethodDecl>(f) || f.isOverloadedOperator()) return true;
    if (!f.getIdentifier()) return false;
    llvm::StringRef n = f.getName();
    return n == "make_unique" || n == "make_shared" || n == "to_string" || n == "to_wstring" || n == "getline" ||
           n == "stable_sort" || n == "stable_partition" || n == "inplace_merge" || n == "format";
  }

  // BRZ-8: a handler can observe a store even on a resource failure
  // (make_unique), or when a program function has no known throwing path
  // but does not promise noexcept. Keep these exits out of BRZ-2.
  void noteUnwind(const FunctionDecl& f) {
    const auto* type = f.getType()->getAs<FunctionProtoType>();
    if (type && type->getExceptionSpecType() != EST_Unevaluated &&
        type->getExceptionSpecType() != EST_Uninstantiated && type->isNothrow())
      return;
    block_->unwindAfter.insert(block_->stmts.size());
  }

  // The call's name as the standard gives it (`std::weak_ptr::expired`),
  // also when the library declares it in a base (libstdc++'s __weak_ptr).
  // BRZ-2: a std function that may throw an exception its arguments, its
  // object or code of the program decide (StdThrows.hpp). A caller may catch
  // it and see the outputs as they are at the call.
  bool stdThrows(const FunctionDecl& f, llvm::ArrayRef<const Expr*> args) {
    if (!programThrows_) programThrows_.emplace(fd_.getASTContext());
    return pork::stdCallMayThrow(f, args, *programThrows_);
  }

  // A view or iterator the program declares as a local (not the compiler's
  // range-for variables: Stone does not let the range change in the loop).
  static bool isStdSpan(const CXXRecordDecl* rd) {
    return rd != nullptr && library::inStdNamespace(*rd) && rd->getIdentifier() != nullptr && rd->getName() == "span";
  }

  // BRZ-14: a local std::span built from a whole local container (a C
  // array, a std::array, a std::vector, or another such span), and never
  // made to view anything else: no assignment to it, no address of it, no
  // non-const reference to it, no use in a lambda. It reads and writes
  // that container's elements, so it is that place ([span.cons]: it holds
  // the container's data() and size()).
  std::optional<std::string> spanOfLocal(const VarDecl& vd) {
    if (!isStdSpan(vd.getType()->getAsCXXRecordDecl()) || vd.getType()->isReferenceType() || isa<ParmVarDecl>(vd))
      return std::nullopt;
    const Expr* init = vd.getInit();
    const auto* ce = init != nullptr ? dyn_cast<CXXConstructExpr>(init->IgnoreImplicit()) : nullptr;
    if (ce == nullptr || ce->getNumArgs() != 1) return std::nullopt;
    const Expr* src = ce->getArg(0)->IgnoreParenImpCasts();
    const auto* dr = dyn_cast<DeclRefExpr>(src);
    const auto* sv = dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
    if (sv == nullptr || !sv->hasLocalStorage()) return std::nullopt;
    QualType st = sv->getType().getNonReferenceType();
    std::string sn = st->getAsCXXRecordDecl() != nullptr ? st->getAsCXXRecordDecl()->getQualifiedNameAsString() : "";
    if (!st->isConstantArrayType() && sn != "std::array" && sn != "std::vector" && !spanAliases_.contains(sv))
      return std::nullopt;
    if (sv->getType()->isReferenceType() || isa<ParmVarDecl>(sv)) {
      if (!spanAliases_.contains(sv)) return std::nullopt;
    }
    auto p = spanAliases_.contains(sv) ? std::optional(spanAliases_.at(sv)) : place(src);
    if (!p) return std::nullopt;
    bool once = true;
    std::function<void(const Stmt*, bool)> scan = [&](const Stmt* s, bool inLambda) {
      if (s == nullptr || !once) return;
      if (const auto* use = dyn_cast<DeclRefExpr>(s); use != nullptr && use->getDecl() == &vd) {
        if (inLambda) {
          once = false;
          return;
        }
        const Stmt* at = use;
        const Stmt* up = pm_->getParent(at);
        while (up != nullptr && (isa<ParenExpr>(up) ||
                                 (isa<ImplicitCastExpr>(up) && cast<ImplicitCastExpr>(up)->getCastKind() != CK_LValueToRValue &&
                                  cast<ImplicitCastExpr>(up)->getType().isConstQualified()))) {
          at = up;
          up = pm_->getParent(up);
        }
        if (up == nullptr) return;
        if (const auto* u = dyn_cast<UnaryOperator>(up); u != nullptr && u->getOpcode() == UO_AddrOf) once = false;
        if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(up);
            oc != nullptr && oc->getOperator() == OO_Equal && oc->getArg(0) == at)
          once = false;
        if (const auto* call = dyn_cast<CallExpr>(up)) {
          const FunctionDecl* f = call->getDirectCallee();
          unsigned shift = isa<CXXOperatorCallExpr>(call) && f != nullptr && isa<CXXMethodDecl>(f) ? 1 : 0;
          for (unsigned i = shift; i < call->getNumArgs(); ++i)
            if (call->getArg(i) == at) {
              QualType pt = f != nullptr && i - shift < f->getNumParams() ? f->getParamDecl(i - shift)->getType()
                                                                          : QualType();
              if (pt.isNull() || (pt->isReferenceType() && !pt.getNonReferenceType().isConstQualified())) once = false;
            }
        }
        if (const auto* d = dyn_cast<DeclStmt>(up))
          for (const Decl* x : d->decls())
            if (const auto* r = dyn_cast<VarDecl>(x);
                r != nullptr && r->getType()->isReferenceType() && !r->getType().getNonReferenceType().isConstQualified())
              once = false;
        return;
      }
      bool lambda = isa<LambdaExpr>(s);
      for (const Stmt* c : s->children()) scan(c, inLambda || lambda);
    };
    scan(fd_.getBody(), false);
    if (!once) return std::nullopt;
    return p;
  }

  static bool localView(const VarDecl& vd) {
    return vd.hasLocalStorage() && !vd.isImplicit() && !isa<ParmVarDecl>(vd) && holdsView(vd.getType());
  }

  // `std::pair<int, int> v{a, a}`: pair's converting constructor takes
  // `U1&&`, a forwarding reference, which an lvalue makes `int&`. A value
  // type of std (pair, tuple, optional, variant, expected) makes its own
  // copy of such an argument ([pairs.pair], [tuple.cnstr], [optional.ctor],
  // [variant.ctor], [expected.object.cons]): it reads it as `const U&`
  // would. Not a type that holds a reference to it (std::reference_wrapper,
  // a view), and not a constructor of the program.
  static bool forwardedToValue(const CXXConstructorDecl& ctor, unsigned i) {
    const CXXRecordDecl* rd = ctor.getParent();
    if (!library::inStdNamespace(*rd) || rd->getIdentifier() == nullptr) return false;
    llvm::StringRef n = rd->getName();
    if (n != "pair" && n != "tuple" && n != "optional" && n != "variant" && n != "expected") return false;
    const FunctionTemplateDecl* tmpl = ctor.getPrimaryTemplate();
    const auto* pattern = tmpl != nullptr ? dyn_cast<CXXConstructorDecl>(tmpl->getTemplatedDecl()) : nullptr;
    if (pattern == nullptr) return false;
    // A pack (`UTypes&&... u`) expands to several parameters of the
    // instantiation: the pattern's last parameter stands for the rest.
    unsigned k = std::min(i, pattern->getNumParams() == 0 ? 0U : pattern->getNumParams() - 1);
    if (k >= pattern->getNumParams()) return false;
    const ParmVarDecl* pp = pattern->getParamDecl(k);
    if (k < i && !pp->isParameterPack()) return false;
    QualType t = pp->getType();
    if (const auto* pe = t->getAs<PackExpansionType>()) t = pe->getPattern();
    const auto* rr = t->getAs<RValueReferenceType>();
    if (rr == nullptr || rr->getPointeeType().hasQualifiers()) return false;
    const auto* parm = rr->getPointeeType()->getAs<TemplateTypeParmType>();
    return parm != nullptr && parm->getDepth() == tmpl->getTemplateParameters()->getDepth();
  }

  static bool fileSystemOperation(const FunctionDecl& f) {
    if (isa<CXXMethodDecl>(f)) return false;
    const auto* ns = dyn_cast<NamespaceDecl>(f.getDeclContext()->getEnclosingNamespaceContext());
    while (ns != nullptr && ns->isInline()) ns = dyn_cast<NamespaceDecl>(ns->getParent());
    return ns != nullptr && ns->getName() == "filesystem" && library::inStdNamespace(*ns);
  }

  // A std::string_view parameter only reads its characters
  // ([string.view.template]): input, like a const std::string&. Only as a
  // parameter: a local or a field that views a local string sees a later
  // write of an element (`o[0] = 'X'`, which Stone allows while it lives),
  // and the flow does not follow that.
  static bool stringViewParameter(QualType t) {
    const CXXRecordDecl* rd = t.getNonReferenceType()->getAsCXXRecordDecl();
    return rd != nullptr && library::inStdNamespace(*rd) && rd->getName() == "basic_string_view" &&
           (!t->isReferenceType() || t.getNonReferenceType().isConstQualified());
  }

  // `a`, `a + k` or `std::begin(a)` as a pointer, where a is an array with
  // a known place (a local, a field of one, a field of *this): the place
  // a[*]. Otherwise nullopt.
  std::optional<std::string> elementsOfArray(const Expr* e) {
    e = e->IgnoreParens();
    while (const auto* b = dyn_cast<BinaryOperator>(e)) {
      if (!b->isAdditiveOp()) return std::nullopt;
      e = (b->getLHS()->getType()->isPointerType() ? b->getLHS() : b->getRHS())->IgnoreParens();
    }
    const auto* c = dyn_cast<ImplicitCastExpr>(e);
    if (c == nullptr || c->getCastKind() != CK_ArrayToPointerDecay ||
        !isa<ConstantArrayType>(c->getSubExpr()->getType()->getAsArrayTypeUnsafe()))
      return std::nullopt;
    auto p = place(c->getSubExpr());
    if (!p) return std::nullopt;
    return *p + "[*]";
  }

  // `x.begin()` or `x.end()` (also cbegin, cend) where x is a local or a
  // by-value parameter and its elements are the place x[*] (a std::vector,
  // std::array, std::deque or std::string): the place x[*]. Otherwise nullopt.
  std::optional<std::string> elementsOfLocal(const Expr* e) {
    e = e->IgnoreParenImpCasts();
    if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(e)) e = m->getSubExpr()->IgnoreParenImpCasts();
    if (const auto* c = dyn_cast<CXXConstructExpr>(e); c != nullptr && c->getNumArgs() == 1 &&
                                                       c->getConstructor()->isCopyOrMoveConstructor())
      e = c->getArg(0)->IgnoreParenImpCasts();
    const auto* mc = dyn_cast<CXXMemberCallExpr>(e);
    const CXXMethodDecl* md = mc != nullptr ? mc->getMethodDecl() : nullptr;
    if (md == nullptr || md->getIdentifier() == nullptr || mc->getNumArgs() != 0) return std::nullopt;
    StringRef n = md->getName();
    if (n != "begin" && n != "end" && n != "cbegin" && n != "cend") return std::nullopt;
    const CXXRecordDecl* rd = md->getParent();
    if (!library::inStdNamespace(*rd) ||
        (rd->getName() != "vector" && rd->getName() != "array" && rd->getName() != "deque" &&
         rd->getName() != "basic_string" && rd->getName() != "list" && rd->getName() != "forward_list"))
      return std::nullopt;
    const Expr* object = mc->getImplicitObjectArgument()->IgnoreParenImpCasts();
    const auto* d = dyn_cast<DeclRefExpr>(object);
    const auto* vd = d != nullptr ? dyn_cast<VarDecl>(d->getDecl()) : nullptr;
    if (vd == nullptr || !vd->hasLocalStorage() || vd->getType()->isReferenceType() || bindingExpr(d) != nullptr)
      return std::nullopt;
    auto p = place(object);
    if (!p) return std::nullopt;
    return *p + "[*]";
  }

  // `std::move(x)` where x is a local or a by-value parameter (not a
  // reference): the place x. A T&& parameter may take x's value and leave x in
  // an unknown state; the call writes x like a T& argument.
  std::optional<std::string> movedLocal(const Expr* e) {
    const auto* c = dyn_cast<CallExpr>(e->IgnoreParenImpCasts());
    const FunctionDecl* callee = c != nullptr ? c->getDirectCallee() : nullptr;
    if (callee == nullptr || !library::inStdNamespace(*callee) || callee->getIdentifier() == nullptr ||
        callee->getName() != "move" || c->getNumArgs() != 1)
      return std::nullopt;
    const auto* d = dyn_cast<DeclRefExpr>(c->getArg(0)->IgnoreParenImpCasts());
    const auto* vd = d != nullptr ? dyn_cast<VarDecl>(d->getDecl()) : nullptr;
    if (vd == nullptr || !vd->hasLocalStorage() || vd->getType()->isReferenceType() || bindingExpr(d) != nullptr)
      return std::nullopt;
    return place(c->getArg(0));
  }

  // STN-210: a type whose destruction joins threads (std::jthread, also as
  // an element or argument of a std template): emptying or replacing it
  // waits for them, which is an effect the flow has no place for.
  // Template arguments at any depth: a type is a finite tree.
  static bool joinsThreads(QualType t) {
    t = t.getCanonicalType().getNonReferenceType();
    const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
    if (rd == nullptr) return false;
    if (rd->getQualifiedNameAsString() == "std::jthread") return true;
    if (const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(rd); spec != nullptr && library::inStdNamespace(*rd))
      for (const TemplateArgument& a : spec->getTemplateArgs().asArray())
        if (a.getKind() == TemplateArgument::Type && joinsThreads(a.getAsType())) return true;
    return false;
  }

  void assign(const Expr* lhs, FlowValues values, bool readOld, bool maybe = false) {
    bool weak = false;
    auto p = place(lhs, weak);
    weak = weak || maybe;
    if (const VarDecl* view = p ? nullptr : trackedView(lhs)) p = localName(view);  // BRZ-11
    if (!p) {
      fail("assignment to something that is not a known place");
      return;
    }
    append(values, indexOf(lhs));
    if (readOld) values.push_back(FlowValue::read(*p));
    // BRZ-7: no note where the assignment joins threads (STN-210).
    FlowNote note = joinsThreads(lhs->getType()) ? FlowNote{} : noteAt("the assignment to '" + display(*p) + "'", lhs);
    block_->stmts.push_back({weak ? FlowStmt::Kind::weak : FlowStmt::Kind::assign, *p, std::move(values), {},
                             std::move(note), partwise(lhs->getType())});
  }

  // F5 (granskning 2026-12-04): ett argument läses del för del bara när det
  // är en plats av parameterns typ (lvärde eller trivial kopia av ett), inte
  // ett omslag (`Box{in}`) eller en konvertering ur en annan typ.
  bool isPlaceOfType(const Expr* arg, QualType param) {
    const Expr* a = arg->IgnoreParenImpCasts();
    if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(a)) a = m->getSubExpr()->IgnoreParenImpCasts();
    if (const auto* c = dyn_cast<CXXConstructExpr>(a);
        c != nullptr && c->getNumArgs() == 1 && c->getConstructor()->isCopyOrMoveConstructor())
      a = c->getArg(0)->IgnoreParenImpCasts();
    QualType want = param.getNonReferenceType().getCanonicalType().getUnqualifiedType();
    if (a->getType().getCanonicalType().getUnqualifiedType() != want) return false;
    if (isa<CXXThisExpr>(a)) return true;
    if (const auto* u = dyn_cast<UnaryOperator>(a); u != nullptr && u->getOpcode() == UO_Deref &&
                                                     isa<CXXThisExpr>(u->getSubExpr()->IgnoreParenImpCasts()))
      return true;
    return place(a).has_value();
  }

  // En kopia som flödet får ta del för del (inga egna kopierings-
  // eller flyttfunktioner någonstans i typen).
  bool partwise(QualType t) const {
    t = t.getNonReferenceType();
    return !t.isNull() && t.isTriviallyCopyableType(fd_.getASTContext());
  }

  // Platsen för elementen i range-for: behållaren är en känd plats och en typ
  // vars element platsmodellen kallar c[*] (C-array, std::vector/array/deque).
  static const CXXForRangeStmt* rangeFor(const Stmt* s, const VarDecl* vd) {
    if (s == nullptr) return nullptr;
    if (const auto* fr = dyn_cast<CXXForRangeStmt>(s); fr != nullptr && fr->getLoopVariable() == vd) return fr;
    for (const Stmt* c : s->children())
      if (const CXXForRangeStmt* fr = rangeFor(c, vd)) return fr;
    return nullptr;
  }

  // Är vd pekaren __begin/__end i en range-for över en C-array?
  bool rangeIterator(const VarDecl* vd) const {
    if (!vd->isImplicit() || !vd->getType()->isPointerType()) return false;
    return rangeIteratorIn(fd_.getBody(), vd);
  }
  static bool rangeIteratorIn(const Stmt* s, const VarDecl* vd) {
    if (s == nullptr) return false;
    if (const auto* fr = dyn_cast<CXXForRangeStmt>(s))
      for (const DeclStmt* ds : {fr->getBeginStmt(), fr->getEndStmt()})
        if (ds != nullptr && ds->isSingleDecl() && ds->getSingleDecl() == vd)
          return knownRange(fr) || literalListRange(*fr).has_value();
    for (const Stmt* c : s->children())
      if (rangeIteratorIn(c, vd)) return true;
    return false;
  }
  // Behållare vars element platsmodellen kallar c[*].
  static bool staticListName(const Expr* e) {
    const auto* d = dyn_cast<DeclRefExpr>(e->IgnoreParenImpCasts());
    const auto* v = d ? dyn_cast<VarDecl>(d->getDecl()) : nullptr;
    return v && staticListArray(*v);
  }

  static bool knownRange(const CXXForRangeStmt* fr) {
    if (fr->getLoopVariable()->getType()->isArithmeticType() && staticListName(fr->getRangeInit())) return true;
    if (scalarListParameter(fr->getRangeInit()) &&
        fr->getLoopVariable()->getType().getNonReferenceType()->isArithmeticType())
      return true;
    QualType t = fr->getRangeInit()->getType().getNonReferenceType();
    if (t->isConstantArrayType()) return true;
    if (const auto* rd = t->getAsCXXRecordDecl()) {
      // STN-171 keeps the local owner immutable for the traversal.
      // Bind the const entry to the trace's elements, as for a vector.
      if (const auto* entry = library::stacktraceEntry(rd)) {
        const auto* d = dyn_cast<DeclRefExpr>(fr->getRangeInit()->IgnoreParenImpCasts());
        const auto* v = d ? dyn_cast<VarDecl>(d->getDecl()) : nullptr;
        QualType item = fr->getLoopVariable()->getType();
        return v && v->hasLocalStorage() && !isa<ParmVarDecl>(v) && !v->getType()->isReferenceType() &&
               item->isLValueReferenceType() && item.getNonReferenceType().isConstQualified() &&
               !item.getNonReferenceType().isVolatileQualified() &&
               item.getNonReferenceType()->getAsCXXRecordDecl() == entry;
      }
      std::string name = rd->getQualifiedNameAsString();
      return name == "std::vector" || name == "std::array" || name == "std::deque";
    }
    return false;
  }

  bool immutableRange(const VarDecl* vd) {
    const CXXForRangeStmt* fr = rangeFor(fd_.getBody(), vd);
    if (fr == nullptr) return false;
    // STN-35: the element pointer and the literal it denotes never change.
    if (literalListRange(*fr)) return true;
    const auto* d = dyn_cast<DeclRefExpr>(fr->getRangeInit()->IgnoreParenImpCasts());
    if (d == nullptr || !isa<ParmVarDecl>(d->getDecl())) return false;
    QualType t = d->getType().getNonReferenceType();
    const auto* rd = t->getAsCXXRecordDecl();
    if (rd == nullptr || rd->getQualifiedNameAsString() != "std::span") return false;
    const auto* ts = dyn_cast<ClassTemplateSpecializationDecl>(rd);
    return ts != nullptr && ts->getTemplateArgs().size() > 0 &&
           ts->getTemplateArgs()[0].getKind() == TemplateArgument::Type &&
           ts->getTemplateArgs()[0].getAsType().isConstQualified();
  }

  std::optional<std::string> rangeElement(const VarDecl* vd) {
    const CXXForRangeStmt* fr = rangeFor(fd_.getBody(), vd);
    if (fr == nullptr) return std::nullopt;
    const Expr* r = fr->getRangeInit();
    if (!knownRange(fr)) return std::nullopt;
    if (auto p = place(r)) return *p + "[*]";
    return std::nullopt;
  }

  // Ett helt uttryck (en sats). En sats med temporärer ligger i en
  // ExprWithCleanups (en FullExpr), som inte är ett eget CFG-element: se
  // igenom den, annars försvinner satsen (v.push_back(1), o = W{...}).
  bool isRoot(const Stmt* s) const {
    const Stmt* parent = pm_->getParent(s);
    // The CFG has no element for parentheses: `(x = y);` is an element for
    // `x = y` under a ParenExpr, and still a statement of its own. The value
    // of a return or a declaration in parentheses (`return (v.clear(), 0);`)
    // is not: the return or the declaration evaluates it.
    bool parens = false;
    for (;;) {
      if (parent != nullptr && isa<ParenExpr>(parent)) {
        s = parent;
        parent = pm_->getParent(parent);
        parens = true;
        continue;
      }
      const auto* se = dyn_cast<Expr>(s);
      if (se != nullptr && parent != nullptr && isa<FullExpr>(parent) &&
          cast<FullExpr>(parent)->getSubExpr()->IgnoreParens() == se->IgnoreParens()) {
        s = parent;
        parent = pm_->getParent(parent);
        continue;
      }
      break;
    }
    // STN-170: each insertion is a statement in its own CFG block.
    // The terminator already evaluates the condition.
    if (const auto* c = dyn_cast_or_null<ConditionalOperator>(parent);
        c && (s == c->getTrueExpr() || s == c->getFalseExpr()) && isExpressionStatement(c) && conditionalOutput(*c))
      return true;
    if (parens && isa_and_nonnull<ReturnStmt, DeclStmt, CoreturnStmt>(parent)) return false;
    return parent == nullptr || !isa<Expr>(parent);
  }

  void element(const CFGElement& e, const Stmt* cond) {
    if (auto init = e.getAs<CFGInitializer>()) {
      const CXXCtorInitializer* i = init->getInitializer();
      if (!i->isMemberInitializer()) {
        if (!i->isWritten() && i->isBaseInitializer() && !i->isBaseVirtual() && emptyBaseInit(i->getInit())) return;
        fail("base or delegating initializer");
        return;
      }
      if (const auto* ctor = dyn_cast<CXXConstructorDecl>(&fd_); ctor && scalarMoveConstructor(*ctor, owners_)) {
        const auto field = "." + fieldId(*i->getMember());
        const auto source = g_.params.at(1) + field;
        block_->stmts.push_back({FlowStmt::Kind::assign, "this" + field,
                                 {FlowValue::read(source), FlowValue::read(source + "[*]")}, {}, {}});
        block_->stmts.push_back({FlowStmt::Kind::assign, source, {}, {}, {}});
        return;
      }
      // Allocation calls trusted code even if a subsequent assignment
      // replaces the initial value before the client reads it (BRZ-7).
      if (const auto* n = dyn_cast<CXXNewExpr>(i->getInit()->IgnoreParenImpCasts());
          n && n->getOperatorNew() && scalarOwnerField(dyn_cast<CXXRecordDecl>(i->getMember()->getParent()), owners_) == i->getMember()) {
        FlowCall allocation;
        allocation.id = nextCall_++;
        allocation.name = "operator new";
        allocation.usr = usrOf(*n->getOperatorNew());
        block_->stmts.push_back({FlowStmt::Kind::call, {}, {}, std::move(allocation), {}});
      }
      FlowValues v = eval(i->getInit());
      block_->stmts.push_back({FlowStmt::Kind::assign, "this." + fieldId(*i->getMember()), std::move(v), {}, {}});
      return;
    }
    if (auto d = e.getAs<CFGAutomaticObjDtor>()) {
      if (hasUserDtor(d->getVarDecl()->getType())) fail("destructor with user code");
      return;
    }
    if (auto d = e.getAs<CFGTemporaryDtor>()) {
      if (hasUserDtor(d->getBindTemporaryExpr()->getType())) fail("destructor with user code");
      return;
    }
    auto cs = e.getAs<CFGStmt>();
    if (!cs) return;
    const Stmt* s = cs->getStmt();
    if (isa<CXXThrowExpr>(s)) {  // STN-83 (inom en ExprWithCleanups: inte en rot)
      throws_ = true;
      return;
    }
    if (const auto* se = dyn_cast<Expr>(s); s == cond || (se != nullptr && se->IgnoreParens() == cond)) return;
    if (!isRoot(s)) return;
    // Initieraren av en bindnings hållare (std::get på den dolda variabeln)
    // står som egen rot i CFG:n; hållaren är redan ett alias (holdingElement),
    // och get skriver ingenting.
    if (const auto* se = dyn_cast<Expr>(s); se != nullptr && getOnDecomposition(se) != nullptr) return;
    // PORK_PRE/PORK_POST är kontrakt, inget dataflöde (som Pre/Post i SPARK).
    if (const auto* c = dyn_cast<CallExpr>(s))
      if (const FunctionDecl* callee = c->getDirectCallee();
          callee != nullptr && isContractHelper(*callee))
        return;
    if (const auto* r = dyn_cast<ReturnStmt>(s)) {
      // STN-170: en inserterare returnerar sin ström (`return out << x;`):
      // utskriften, och ett resultat som inte är något av programmets värden.
      if (const Expr* rv = r->getRetValue(); rv != nullptr && isOutputStreamRef(fd_.getReturnType())) {
        const Expr* inner = rv->IgnoreParens();
        if (const auto* fe = dyn_cast<FullExpr>(inner)) inner = fe->getSubExpr();
        if (!streamParameter(inner).empty() || outputStatement(inner)) {
          block_->stmts.push_back({FlowStmt::Kind::ret, {}, {}, {}, {}});
          return;
        }
      }
      FlowValues v = eval(r->getRetValue());
      block_->stmts.push_back({FlowStmt::Kind::ret, {}, std::move(v), {}, {}});
      return;
    }
    if (const auto* ds = dyn_cast<DeclStmt>(s)) {
      for (const Decl* d : ds->decls()) declare(d);
      return;
    }
    if (isa<CXXTryStmt, CXXCatchStmt, GotoStmt>(s)) {
      if (const auto* t = dyn_cast<CXXTryStmt>(s); t != nullptr && handled_.contains(t)) return;
      if (handlers_.contains(s)) return;  // SLV-249
      fail("try, catch or goto");
      return;
    }
    const auto* ex = dyn_cast<Expr>(s);
    if (ex == nullptr) return;
    // BRZ-10: the initializer of a local std::function: declare() follows it.
    {
      const Stmt* up = pm_->getParent(s);
      while (up != nullptr && isa<FullExpr, ImplicitCastExpr>(up)) up = pm_->getParent(up);
      if (const auto* ds = dyn_cast_or_null<DeclStmt>(up))
        for (const Decl* d : ds->decls())
          if (const auto* vd = dyn_cast<VarDecl>(d); vd != nullptr && vd->getInit() != nullptr &&
                                                     pork::peelTemporary(vd->getInit()) == pork::peelTemporary(ex) &&
                                                     (pork::stdFunctionLocalVar(*vd) || spanOfLocal(*vd)))
            return;  // and BRZ-14: a span bound to a whole local container
    }
    ex = ex->IgnoreParens();
    if (const auto* fe = dyn_cast<FullExpr>(ex)) ex = fe->getSubExpr()->IgnoreParens();
    if (isa<CXXThrowExpr>(ex)) {  // STN-83: undantagsobjektet når ingen utdata
      throws_ = true;
      return;
    }
    if (const auto* b = dyn_cast<BinaryOperator>(ex); b != nullptr && b->isAssignmentOp()) {
      FlowValues v = eval(b->getRHS());
      assign(b->getLHS(), std::move(v), b->isCompoundAssignmentOp());
      return;
    }
    if (const auto* u = dyn_cast<UnaryOperator>(ex); u != nullptr && u->isIncrementDecrementOp()) {
      assign(u->getSubExpr(), {}, true);
      return;
    }
    // Initieraren av en lokal lambda är ett eget element under sin DeclStmt:
    // declare() tar hand om fångsterna.
    // `const auto f = [...]` har en ImplicitCastExpr (NoOp, till const) mellan.
    if (const LambdaExpr* le = lambdaArgument(ex)) {
      const Stmt* up = pm_->getParent(le);
      while (up != nullptr && isa<ImplicitCastExpr, MaterializeTemporaryExpr, CXXBindTemporaryExpr, FullExpr, ParenExpr>(up))
        up = pm_->getParent(up);
      if (isa_and_nonnull<DeclStmt>(up)) return;
    }
    // The declaration handles the transfer once, including the source write.
    if (const auto* c = dyn_cast<CXXConstructExpr>(ex); c && isa_and_nonnull<DeclStmt>(pm_->getParent(c)) &&
        scalarMoveConstructor(*c->getConstructor(), owners_)) return;
    // BRZ-15: the task of a declared std::jthread or std::async result is
    // the declaration's own element: declare() starts it once.
    if (taskInDeclaration(ex)) return;
    // A standalone guarded assignment replaces the whole scalar resource.
    if (const auto* op = dyn_cast<CXXOperatorCallExpr>(ex);
        op && op->getOperator() == OO_Equal && op->getNumArgs() == 2) {
      const auto* method = dyn_cast_or_null<CXXMethodDecl>(op->getDirectCallee());
      const auto* lhs = dyn_cast<DeclRefExpr>(op->getArg(0)->IgnoreParens());
      const auto* local = lhs ? dyn_cast<VarDecl>(lhs->getDecl()) : nullptr;
      if (local && local->hasLocalStorage() && !local->getType()->isReferenceType() &&
          method && scalarAssignment(*method, owners_)) {
        if (auto src = movedLocal(op->getArg(1))) {
          const auto dst = localName(local);
          if (*src != dst) {
            block_->stmts.push_back({FlowStmt::Kind::assign, dst, {FlowValue::read(*src)}, {}, {}});
            block_->stmts.push_back({FlowStmt::Kind::assign, *src, {}, {}, {}});
          }
          return;
        }
      }
    }
    // The two arms have already been handled in their respective blocks.
    if (const auto* c = dyn_cast<ConditionalOperator>(ex); c && isExpressionStatement(c) && conditionalOutput(*c))
      return;
    if (const auto* b = dyn_cast<BinaryOperator>(ex); b && b->getOpcode() == BO_Comma && isExpressionStatement(b)) {
      commaOperand(b);
      return;
    }
    if (outputStatement(ex)) return;  // STN-170
    eval(ex);  // anrop som sats
  }

  // The built-in comma sequences two discarded expressions here. Emit
  // each output before evaluating the next operand. Overloaded commas
  // and program-defined inserters still go through the ordinary call path.
  void commaOperand(const Expr* e) {
    e = e->IgnoreParens();
    if (const auto* b = dyn_cast<BinaryOperator>(e); b && b->getOpcode() == BO_Comma) {
      commaOperand(b->getLHS());
      commaOperand(b->getRHS());
      return;
    }
    for (const Expr* step = e; const auto* op = insertionStep(step->IgnoreParenImpCasts()); step = op->getArg(0)) {
      if (!library::systemDeclaration(*op->getDirectCallee())) {
        eval(e);
        return;
      }
    }
    if (!outputStatement(e)) eval(e);
  }

  // STN-170 (Bronze): `s << a << b;` skriver till en ström utanför
  // programmets data. Det blir ett anrop av extern kod som läser de insatta
  // värdena och inte skriver någon av funktionens platser: verkan utanför
  // (BRZ-7), men inget PORK_DEPENDS-krav påverkas. En egen inserterare
  // (Stone) skriver bara strömmen och läser sitt argument, som std:s.
  bool outputStatement(const Expr* ex) {
    ex = ex->IgnoreParenImpCasts();
    // STN-170: the temporary has no caller-visible place. Opening
    // and writing still have an external effect, as for named files.
    std::vector<const Expr*> payload;
    if (temporaryFileOutput(ex, &payload)) {
      FlowCall output;
      output.id = nextCall_++;
      output.name = "output std::ofstream";
      for (auto it = payload.rbegin(); it != payload.rend(); ++it) {
        output.args.push_back(eval(*it));
        output.refs.push_back("");
      }
      block_->stmts.push_back({FlowStmt::Kind::call, {}, {}, std::move(output),
                               noteAt("the output to std::ofstream", ex)});
      return true;
    }
    if (insertionStep(ex) == nullptr) return false;
    std::string stream = insertionStream(ex);
    if (stream.empty()) return false;
    FlowCall fc;
    fc.id = nextCall_++;
    fc.name = "output " + stream;
    std::vector<const Expr*> inserted;
    for (const Expr* e = ex; const CXXOperatorCallExpr* oc = insertionStep(e->IgnoreParenImpCasts());
         e = oc->getArg(0))
      inserted.push_back(oc->getArg(1));
    std::reverse(inserted.begin(), inserted.end());
    for (const Expr* a : inserted) {
      const Expr* v = a;
      if (const auto* call = dyn_cast<CallExpr>(a->IgnoreImplicit()); call != nullptr && call->getNumArgs() == 1)
        if (const FunctionDecl* fd = call->getDirectCallee();
            fd != nullptr && pork::library::systemDeclaration(*fd))
          v = call->getArg(0);  // std::setw(n): manipulatorn läser n
      if (isa<DeclRefExpr>(v->IgnoreParenImpCasts()) && isa<FunctionDecl>(cast<DeclRefExpr>(v->IgnoreParenImpCasts())->getDecl()))
        continue;  // std::endl, std::hex: inget värde
      fc.args.push_back(eval(v));
      fc.refs.push_back("");
    }
    // STN-170 del 1: en lokal ström är en plats. Utdatan läser och ändrar den
    // (strömmens läge; för en std::ostringstream innehållet).
    const Expr* root = ex;
    while (const CXXOperatorCallExpr* oc = insertionStep(root->IgnoreParenImpCasts())) root = oc->getArg(0);
    // A std::ostream& or std::iostream& parameter is a place too: the
    // caller's stream may be one it reads back (a std::ostringstream, the
    // fill character), so the output changes it with the inserted values.
    bool known = !localStream(root).empty() || !streamParameter(root).empty();
    std::optional<std::string> local = known ? place(root) : std::nullopt;
    if (known && !local) {
      fail("output to a stream that is not a known place");
      return true;
    }
    if (local) {
      fc.args.push_back(eval(root));
      fc.refs.push_back("");
      fc.library = stream == "std::ostringstream" || stream == "std::stringstream";
    }
    unsigned id = fc.id;
    std::string shown = local ? "'" + display(*local) + "'" : stream;
    block_->stmts.push_back({FlowStmt::Kind::call, {}, {}, std::move(fc), noteAt("the output to " + shown, ex)});
    if (local) {
      FlowStmt set{FlowStmt::Kind::assign, *local, {FlowValue::result(id)}, {}, {}};
      set.part = true;
      block_->stmts.push_back(std::move(set));
    }
    return true;
  }

  // BRZ-7: platsen (där makron används) för anteckningarna.
  FlowNote noteAt(std::string what, const Stmt* s) const {
    const SourceManager& sm = fd_.getASTContext().getSourceManager();
    SourceLocation l = sm.getExpansionLoc(s->getBeginLoc());
    return {std::move(what), sm.getExpansionLineNumber(l), sm.getExpansionColumnNumber(l)};
  }

  static std::string display(const std::string& p) {
    std::string out;
    bool skip = false;
    for (char c : p) {
      if (c == '@' || c == '~') skip = true;  // fältets klass, lokalens nummer
      else if (c == '.' || c == '[') skip = false;
      if (!skip) out += c;
    }
    return out;
  }

  // Är anropet hela satsen (`f(x);`, `(void)f(x);`, ett for-steg), så att
  // resultatet kastas? Inte i return, en initierare eller ett större uttryck.
  bool isExpressionStatement(const Expr* e) const {
    const Stmt* child = e;
    const Stmt* up = pm_->getParent(e);
    while (up != nullptr && isa<ParenExpr, FullExpr, CastExpr, CXXBindTemporaryExpr, MaterializeTemporaryExpr>(up)) {
      child = up;
      up = pm_->getParent(up);
    }
    if (up == nullptr) return false;
    if (isa<CompoundStmt, CaseStmt, DefaultStmt, AttributedStmt>(up)) return true;
    if (const auto* i = dyn_cast<IfStmt>(up)) return child == i->getThen() || child == i->getElse();
    if (const auto* w = dyn_cast<WhileStmt>(up)) return child == w->getBody();
    if (const auto* d = dyn_cast<DoStmt>(up)) return child == d->getBody();
    if (const auto* f = dyn_cast<ForStmt>(up)) return child == f->getBody() || child == f->getInc();
    if (const auto* f = dyn_cast<CXXForRangeStmt>(up)) return child == f->getBody();
    return false;
  }

  void declare(const Decl* d) {
    const auto* vd = dyn_cast<VarDecl>(d);
    if (vd == nullptr) return;
    if (localcheck::staticExtrema(*vd)) return;
    if (holdsReference(vd->getType())) {
      fail("object with a reference field");
      return;
    }
    if (!vd->hasLocalStorage()) {
      // STN-75: en statisk lokal konstant (constexpr, eller const med
      // konstant initiering) är en tabell som aldrig skrivs; läsningar av den
      // beror bara på indexet (eval ger inget för icke-lokala VarDecl).
      const VarDecl* init = nullptr;
      bool constant = vd->isConstexpr() ||
                      (vd->getType().isConstant(vd->getASTContext()) && vd->getAnyInitializer(init) != nullptr &&
                       init->hasConstantInitialization());
      if (!constant) fail("static local");
      return;
    }
    const Expr* init = vd->getInit();
    if (auto p = spanOfLocal(*vd)) {  // BRZ-14
      spanAliases_[vd] = *p;
      return;
    }
    // STN-170 del 1: en lokal std::ofstream/std::ostringstream. Öppnandet är
    // ett anrop som läser sökvägen och läget; för en fil har det verkan
    // utanför (filen skapas eller töms). Strömmen är en plats med anropets
    // resultat som värde.
    // STN-171: en lokal std::ifstream läser en fil, vars innehåll inte är
    // någon av funktionens platser: inget PORK_DEPENDS kan nämna det.
    if (localInputStreamType(vd->getType()) == "std::ifstream" || localInputStreamType(vd->getType()) == "std::fstream") {
      fail("input from a file (its content is not a place of the function)");
      return;
    }
    if (std::string kind = localOutputStreamType(vd->getType()); !kind.empty()) {
      FlowCall fc;
      fc.id = nextCall_++;
      fc.name = "open " + kind;
      fc.library = kind == "std::ostringstream" || kind == "std::stringstream";
      if (const auto* ce = init != nullptr ? dyn_cast<CXXConstructExpr>(init->IgnoreImplicit()) : nullptr)
        for (const Expr* a : ce->arguments())
          if (!isa<CXXDefaultArgExpr>(a)) {
            fc.args.push_back(eval(a));
            fc.refs.push_back("");
          }
      unsigned id = fc.id;
      std::string name = localName(vd);
      block_->stmts.push_back({FlowStmt::Kind::call, {}, {}, std::move(fc), noteAt("the opening of '" + vd->getNameAsString() + "'", init)});
      FlowStmt set{FlowStmt::Kind::assign, name, {FlowValue::result(id)}, {}, {}};
      set.part = true;
      block_->stmts.push_back(std::move(set));
      return;
    }
    if (pork::stdFunctionLocalVar(*vd)) {  // BRZ-10
      const pork::StdFunctionGroup* g = stdFunctionGroup(vd);
      if (g == nullptr || !stdFunctionFollowed(*vd, *g)) return;
      auto src = pork::stdFunctionInit(*vd);
      if (!src) {
        fail(src.error());
        return;
      }
      auto v = stdFunctionValue(*src);
      if (!v) return;
      block_->stmts.push_back({FlowStmt::Kind::assign, localName(vd), std::move(*v), {}, initNote(*vd)});
      return;
    }
    if (const LambdaExpr* le = init != nullptr ? lambdaArgument(init) : nullptr) {
      std::string hidden = localName(vd) + ".captures";
      auto c = captures(*le, hidden);
      if (c) {
        closureBody(*le, hidden, *c);
        closures_[vd] = std::move(*c);
      }
      return;
    }
    if (vd->getType()->isReferenceType()) {
      // for (const T& e : c): e är ett element i c (svagt, vilket som helst).
      if (vd->isCXXForRangeDecl()) {
        if (auto p = rangeElement(vd)) {
          aliases_[vd] = *p;
          aliasIndex_.erase(vd);
          return;
        }
        // Över en std::span<const T>-parameter (STN, constSpanSpec): elementen
        // kan inte ändras under funktionen, så värdet vid bindningen räcker.
        if (!immutableRange(vd)) {
          fail("range-for over something that is not a known container");
          return;
        }
        FlowValues v = eval(init);
        block_->stmts.push_back({FlowStmt::Kind::assign, localName(vd), std::move(v), {}, {}});
        return;
      }
      if (auto p = holdingElement(vd)) {
        aliases_[vd] = *p;
        aliasIndex_.erase(vd);
        return;
      }
      bool weakInit = false;
      if (init != nullptr)
        if (auto p = place(init, weakInit)) {
          aliases_[vd] = *p;
          // STN-268: a reference to a member of a union names the union, and
          // a store through it keeps the union's other bytes.
          if (weakInit) weakAliases_.insert(vd);
          else weakAliases_.erase(vd);
          // const int& e = v[i]: indexet vid bindningen väljer elementet. En
          // dold lokal håller värdet, så att en senare ändring av i inte räknas.
          if (FlowValues ix = indexOf(init); !ix.empty()) {
            std::string hidden = localName(vd) + ".index";
            block_->stmts.push_back({FlowStmt::Kind::assign, hidden, std::move(ix), {}, {}});
            aliasIndex_[vd] = {FlowValue::read(hidden)};
          } else {
            aliasIndex_.erase(vd);
          }
          return;
        }
      // En referens som ett anrop returnerar (box.get()) pekar in i ett objekt
      // som kan ändras medan referensen lever; vilken plats vet vi inte än.
      // Bara en temporär (const T& r = f() med värderesultat) är en kopia.
      if (init != nullptr) {
        const Expr* e = init->IgnoreParenImpCasts();
        if (const auto* fe = dyn_cast<FullExpr>(e)) e = fe->getSubExpr()->IgnoreParenImpCasts();
        // STN-71: the hidden range reference reads immutable constants.
        // Its value has no input dependencies, like a static table.
        if (vd->isImplicit() && staticListName(e)) {
          block_->stmts.push_back({FlowStmt::Kind::assign, localName(vd), {}, {}, {}});
          return;
        }
        if (!isa<MaterializeTemporaryExpr>(e) && e->isGLValue()) {
          fail("reference bound to a reference returned by a call");
          return;
        }
      }
      // Inte en känd plats (const T& till ett temporärt resultat): ett värde
      // att läsa, aldrig ett mål (place() ger nullopt).
      FlowValues v = eval(init);
      block_->stmts.push_back({FlowStmt::Kind::assign, localName(vd), std::move(v), {}, initNote(*vd)});
      return;
    }
    if (init == nullptr) return;  // oinitierad (Stone avvisar läsning före tilldelning)
    // `P p;` med trivial standardkonstruktor initierar inget, som `int x;`
    // (Stone kräver att varje fält skrivs innan det läses).
    if (const auto* ce = dyn_cast<CXXConstructExpr>(init->IgnoreImplicit());
        ce != nullptr && ce->getConstructor()->isDefaultConstructor() && ce->getConstructor()->isTrivial() &&
        !ce->requiresZeroInitialization() && ce->getType()->getAsCXXRecordDecl() != nullptr &&
        !ce->getType()->getAsCXXRecordDecl()->field_empty())
      return;
    // Snapshot the source before clearing it. Only a direct initializer
    // executes unconditionally at this point in the declaration block.
    if (const auto* c = dyn_cast<CXXConstructExpr>(init->IgnoreParenImpCasts());
        c && c->getNumArgs() == 1 && scalarMoveConstructor(*c->getConstructor(), owners_)) {
      if (auto source = movedLocal(c->getArg(0))) {
        block_->stmts.push_back({FlowStmt::Kind::assign, localName(vd), {FlowValue::read(*source)}, {}, initNote(*vd)});
        block_->stmts.push_back({FlowStmt::Kind::assign, *source, {}, {}, {}, false, true});
        return;
      }
    }
    if (fieldwiseCopy(*vd, init)) return;
    const FlowNote note = initNote(*vd);
    if (fieldwiseList(localName(vd), init, note, true)) return;
    FlowValues v = eval(init);
    block_->stmts.push_back({FlowStmt::Kind::assign, localName(vd), std::move(v), {}, note, partwise(vd->getType())});
  }

  // En loopvariabel i range-for behöver inte användas (`for (auto x : v) ++n;`).
  FlowNote initNote(const VarDecl& vd) {
    if (vd.isCXXForRangeDecl() || vd.isImplicit() || isa<DecompositionDecl>(vd)) return {};
    // STN-14 requires empty braces for a local tm with a pointer extension.
    // Keep the write in the flow. Only its BRZ-7 note is optional, and
    // an entirely unused local still gets one.
    if (vd.isUsed() && localcheck::checkedTimeFields(vd, timeFields_) && refLike(vd.getType())) return {};
    // BRZ-15: a std::jthread's initialisation starts its task, whose own
    // statement carries the note; its destruction joins (STN-210).
    if (joinsThreads(vd.getType())) return {};
    return noteAt("the initialisation of '" + vd.getNameAsString() + "'", vd.getInit());
  }

  // A defaulted or empty destructor whose bases and fields have trivial
  // destructors, or destructors that are themselves such: it changes nothing,
  // so its flow is empty. (A std::vector field is not: its destructor frees
  // the elements, which the flow would have to show as a write.)
  static bool emptyDestructor(const CXXDestructorDecl& d) {
    std::set<const CXXRecordDecl*> seen;
    return emptyDestructor(d, seen);
  }
  static bool emptyDestructor(const CXXDestructorDecl& d, std::set<const CXXRecordDecl*>& seen) {
    const auto* body = dyn_cast_or_null<CompoundStmt>(d.getBody());
    if (!d.isDefaulted() && (body == nullptr || !body->body_empty())) {
      OwningFields owners;
      return scalarOwnerField(d.getParent(), owners) != nullptr;
    }
    const CXXRecordDecl* rd = d.getParent();
    if (!seen.insert(rd).second) return false;
    for (const CXXBaseSpecifier& b : rd->bases())
      if (!emptyDestruction(b.getType(), seen)) return false;
    for (const CXXBaseSpecifier& b : rd->vbases())
      if (!emptyDestruction(b.getType(), seen)) return false;
    for (const FieldDecl* f : rd->fields())
      if (!emptyDestruction(f->getType(), seen)) return false;
    return true;
  }
  static bool emptyDestruction(QualType t, std::set<const CXXRecordDecl*>& seen) {
    t = t.getCanonicalType();
    while (const ArrayType* at = t->getAsArrayTypeUnsafe()) t = at->getElementType().getCanonicalType();
    if (t->isReferenceType()) return true;
    const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
    if (rd == nullptr) return true;
    if (!rd->hasDefinition()) return false;
    rd = rd->getDefinition();
    const CXXDestructorDecl* dtor = rd->getDestructor();
    if (dtor == nullptr || dtor->isTrivial()) return true;
    if (fd_inSystem(dtor)) return false;
    return emptyDestructor(*dtor, seen);
  }

  // An implicit base initializer that constructs a base without fields (and
  // whose own bases are such) with a trivial or defaulted constructor: it
  // writes nothing of the object, so it has no flow. A base with a field, or
  // with a constructor of its own, keeps "base or delegating initializer".
  static bool emptyBaseInit(const Expr* init) {
    const auto* ce = dyn_cast_or_null<CXXConstructExpr>(init != nullptr ? init->IgnoreImplicit() : nullptr);
    if (ce == nullptr || ce->getNumArgs() != 0) return false;
    return emptyConstructor(*ce->getConstructor(), 0);
  }
  static bool emptyConstructor(const CXXConstructorDecl& c, unsigned depth) {
    const CXXRecordDecl* rd = c.getParent();
    if (depth > 8 || rd->isUnion() || !rd->field_empty() || rd->getNumVBases() != 0) return false;
    if (c.isTrivial()) return true;
    if (!c.isDefaulted()) return false;
    for (const CXXBaseSpecifier& b : rd->bases()) {
      const CXXRecordDecl* base = b.getType()->getAsCXXRecordDecl();
      if (base == nullptr || !base->hasDefinition() || !base->getDefinition()->field_empty()) return false;
    }
    if (rd->getNumBases() == 0) return true;
    // The bases' initializers exist once the defaulted constructor is defined.
    if (!c.isThisDeclarationADefinition() && c.getDefinition() == nullptr) return false;
    const auto* def = cast<CXXConstructorDecl>(c.getDefinition() != nullptr ? c.getDefinition() : &c);
    unsigned bases = 0;
    for (const CXXCtorInitializer* i : def->inits()) {
      if (!i->isBaseInitializer() || i->isBaseVirtual()) return false;
      const auto* ce = dyn_cast_or_null<CXXConstructExpr>(i->getInit() != nullptr ? i->getInit()->IgnoreImplicit() : nullptr);
      if (ce == nullptr || ce->getNumArgs() != 0 || !emptyConstructor(*ce->getConstructor(), depth + 1)) return false;
      ++bases;
    }
    return bases == rd->getNumBases();
  }

  // Kör förstörelsen av t egen kod? En implicit eller = default-destruktor
  // förstör bara baser och fält: följ dem (World med std::vector är inte
  // egen kod). En destruktor med egen kropp utanför systemheaders är det.
  static bool hasUserDtor(QualType t) {
    std::set<const CXXRecordDecl*> seen;
    return hasUserDtor(t, seen);
  }
  static bool hasUserDtor(QualType t, std::set<const CXXRecordDecl*>& seen) {
    t = t.getNonReferenceType();
    while (const ArrayType* at = t->getAsArrayTypeUnsafe()) t = at->getElementType();
    const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
    if (rd == nullptr || !rd->hasDefinition()) return false;
    rd = rd->getDefinition();
    if (!seen.insert(rd).second) return false;
    const CXXDestructorDecl* dtor = rd->getDestructor();
    if (dtor == nullptr || dtor->isTrivial()) return false;
    // En mall i standardbiblioteket (std::optional<T>, std::vector<T>,
    // std::variant<A, B>) förstör värden av sina typargument: följ dem.
    if (fd_inSystem(dtor)) {
      if (const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(rd))
        for (const TemplateArgument& a : spec->getTemplateArgs().asArray())
          if (typeArgumentHasUserDtor(a, seen)) return true;
      return false;
    }
    if (!dtor->isDefaulted()) {
      OwningFields owners;
      return !scalarOwnerField(rd, owners);
    }
    for (const CXXBaseSpecifier& b : rd->bases())
      if (hasUserDtor(b.getType(), seen)) return true;
    for (const CXXBaseSpecifier& b : rd->vbases())
      if (hasUserDtor(b.getType(), seen)) return true;
    for (const FieldDecl* f : rd->fields())
      if (hasUserDtor(f->getType(), seen)) return true;
    return false;
  }
  static bool typeArgumentHasUserDtor(const TemplateArgument& a, std::set<const CXXRecordDecl*>& seen) {
    if (a.getKind() == TemplateArgument::Type) return hasUserDtor(a.getAsType(), seen);
    if (a.getKind() == TemplateArgument::Pack)
      for (const TemplateArgument& p : a.pack_elements())
        if (typeArgumentHasUserDtor(p, seen)) return true;
    return false;
  }
  static bool fd_inSystem(const FunctionDecl* f) {
    return pork::library::systemDeclaration(*f);
  }

  const FunctionDecl& fd_;
  std::optional<pork::ProgramThrows> programThrows_;  // BRZ-2, stdThrows
  const LoanSummaries* lib_ = nullptr;
  FlowGraph g_;
  std::unique_ptr<ParentMap> pm_;
  FlowBlock* block_ = nullptr;
  std::map<const VarDecl*, std::string> locals_;
  std::map<const VarDecl*, std::string> aliases_;
  std::set<const VarDecl*> weakAliases_;
  std::set<const MemberExpr*> timeFields_;
  // BRZ-14: local std::span variables bound once to a whole local container.
  std::map<const VarDecl*, std::string> spanAliases_;
  std::map<const VarDecl*, FlowValues> aliasIndex_;
  std::map<const VarDecl*, std::optional<std::vector<std::string>>> targets_;  // pekarmål
  std::map<const VarDecl*, std::optional<std::vector<std::string>>> viewTargets_;  // BRZ-11
  bool lambdaBody_ = false;
  std::vector<CaptureParam> caps_;                    // fångsterna som parametrar
  std::map<const VarDecl*, std::string> capNames_;    // fångad variabel -> parameter
  std::map<const VarDecl*, std::string> dispatchers_;  // STN-203: the dispatcher's usr per pointer
  // BRZ-10
  std::map<const VarDecl*, std::shared_ptr<pork::StdFunctionGroup>> stdFunctions_;
  bool stdFunctionsScanned_ = false;
  std::map<const pork::StdFunctionGroup*, std::string> stdDispatchers_;
  std::map<const pork::StdFunctionGroup*, std::vector<std::string>> stdDispatcherPlaces_;
  std::set<std::string> stdLambdaBodies_;
  std::map<const VarDecl*, Closure> closures_;  // lokala lambdor  // indexet som valde aliasets element
  unsigned nextCall_ = 1;
  bool throws_ = false;  // blocket slutar i ett kast
};

}  // namespace

FlowGraph buildFlowGraph(const FunctionDecl& fd, const LoanSummaries* lib) { return Builder(fd, lib).run(); }

}  // namespace pork
