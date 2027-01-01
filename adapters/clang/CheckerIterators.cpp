// Checker's rules for positions, iterators, arrays, hidden aliasing, lambdas, visit.
#include "ConditionWait.hpp"
#include "CObservingArray.hpp"
#include "MutableLambda.hpp"
#include "ArrayPositions.hpp"
#include "LibraryOrigin.hpp"
#include "StdFunction.hpp"
#include "Stacktrace.hpp"
#include "Checker.hpp"
#include "FunctionPointer.hpp"
#include "Lookup.hpp"
#include "Move.hpp"

using namespace clang;

namespace pork::localcheck {

// [stacktrace.basic] Validate the entire lifetime of one immutable trace.
// Only scalar observations leave it. The implicit iterators in range-for
// remain live because there is no other way to use the owner.
bool Checker::localStacktrace(const VarDecl& v) {
  const auto* rd = dyn_cast_or_null<ClassTemplateSpecializationDecl>(v.getType()->getAsCXXRecordDecl());
  if (!rd || !systemStdClass(rd, "std::basic_stacktrace") || v.getType().isVolatileQualified() ||
      !v.hasLocalStorage() || !v.hasInit())
    return false;
  const auto* entry = library::stacktraceEntry(rd);
  if (!entry) return false;
  const Expr* init = v.getInit()->IgnoreImplicit();
  const auto* capture = dyn_cast<CallExpr>(init);
  if (capture) {
    if (!library::stacktraceCapture(*capture)) return false;
  } else {
    const auto* ctor = dyn_cast<CXXConstructExpr>(init);
    if (!ctor || ctor->getNumArgs() != 0 || !ctor->getConstructor()->isDefaultConstructor() ||
        !library::systemDeclaration(*ctor->getConstructor()))
      return false;
  }
  auto direct = [](const Expr* e, const VarDecl* var) {
    const auto* d = dyn_cast<DeclRefExpr>(e->IgnoreParenImpCasts());
    return d && d->getDecl() == var;
  };
  auto receiver = [](const CXXMemberCallExpr* call, const CXXRecordDecl* type) -> const Expr* {
    const auto* m = dyn_cast<MemberExpr>(call->getCallee()->IgnoreParens());
    const auto* md = m ? dyn_cast<CXXMethodDecl>(m->getMemberDecl()) : nullptr;
    if (!md || m->isArrow() || md->getParent() != type || !md->isConst() || !library::systemDeclaration(*md))
      return nullptr;
    return m->getBase();
  };
  std::set<const Stmt*> reads;
  bool checked = false;
  auto observer = [&](const CXXMemberCallExpr* call, const VarDecl* item) {
    if (call->getNumArgs() != 0) return false;
    const auto* md = call->getMethodDecl();
    if (const Expr* base = receiver(call, rd))
      return direct(base, &v) && md->getIdentifier() && (md->getName() == "size" || md->getName() == "empty");
    const Expr* base = receiver(call, entry);
    if (!base) return false;
    bool valid = isa<CXXConversionDecl>(md) && call->getType()->isBooleanType();
    if (!valid && !(md->getIdentifier() && md->getName() == "source_line")) return false;
    if (item && direct(base, item)) return true;
    const auto* at = dyn_cast<CXXMemberCallExpr>(base->IgnoreParens());
    if (!at || at->getNumArgs() != 1 || !isa<IntegerLiteral>(at->getArg(0)->IgnoreParenImpCasts())) return false;
    const Expr* owner = receiver(at, rd);
    if (!owner || !direct(owner, &v) || !at->getMethodDecl()->getIdentifier() || at->getMethodDecl()->getName() != "at")
      return false;
    checked = true;
    return true;
  };
  std::function<bool(const Stmt*, const VarDecl*)> check = [&](const Stmt* s, const VarDecl* item) {
    if (!s) return true;
    if (const auto* d = dyn_cast<DeclRefExpr>(s)) return d->getDecl() != &v && d->getDecl() != item;
    if (const auto* l = dyn_cast<LambdaExpr>(s))
      for (const LambdaCapture& c : l->captures())
        if (c.capturesVariable() && (c.getCapturedVar() == &v || c.getCapturedVar() == item)) return false;
    if (const auto* call = dyn_cast<CXXMemberCallExpr>(s); call && observer(call, item)) {
      reads.insert(call);
      return true;
    }
    if (const auto* rf = dyn_cast<CXXForRangeStmt>(s); rf && direct(rf->getRangeInit(), &v)) {
      const auto* var = rf->getLoopVariable();
      if (item || !var || var->hasAttr<CleanupAttr>() || isa<DecompositionDecl>(var) ||
          !var->getType()->isLValueReferenceType())
        return false;
      QualType t = var->getType().getNonReferenceType();
      if (!t.isConstQualified() || t.isVolatileQualified() || t->getAsCXXRecordDecl() != entry) return false;
      reads.insert(rf);
      return check(rf->getInit(), nullptr) && check(rf->getBody(), var);
    }
    for (const Stmt* child : s->children())
      if (!check(child, item)) return false;
    return true;
  };
  const auto* fd = dyn_cast_or_null<FunctionDecl>(v.getParentFunctionOrMethod());
  if (!fd || !fd->getBody() || !check(fd->getBody(), nullptr)) return false;
  stackReads_.insert(reads.begin(), reads.end());
  if (capture)
    callees_.emplace("input:std::stacktrace::current",
                     Callee{"std::stacktrace::current", "input std::stacktrace::current", true, ""});
  if (checked)
    callees_.emplace("throws:std::out_of_range", Callee{"std::out_of_range", "throws std::out_of_range", true, ""});
  return true;
}

// STN-35: prove a counted traversal before admitting any of its member
// calls. The underlying iterator is still tracked by the loan checker.
bool Checker::countedTraversal(const DeclStmt& ds, const VarDecl& it) {
  if (!ds.isSingleDecl() || !it.hasLocalStorage() || it.getType()->isReferenceType() || !it.hasInit()) return false;
  ASTContext& ctx = it.getASTContext();
  auto parents = ctx.getParents(ds);
  const auto* block = parents.size() == 1 ? parents[0].get<CompoundStmt>() : nullptr;
  if (!block) return false;
  auto pos = std::find(block->body_begin(), block->body_end(), &ds);
  if (pos == block->body_begin() || pos == block->body_end()) return false;

  // The preceding declaration creates the owner. Its size has not changed
  // and no other statement has had a chance to take a reference to it.
  const auto* decl = dyn_cast<DeclStmt>(pos[-1]);
  const auto* owner = decl && decl->isSingleDecl() ? dyn_cast<VarDecl>(decl->getSingleDecl()) : nullptr;
  if (!owner || !owner->hasLocalStorage() || owner->getType()->isReferenceType() || !owner->hasInit()) return false;
  const auto* rd = owner->getType()->getAsCXXRecordDecl();
  if (!systemStdClass(rd, "std::list") && !systemStdClass(rd, "std::vector")) return false;
  const auto* init = dyn_cast<CXXConstructExpr>(owner->getInit()->IgnoreImplicit());
  if (!init) return false;
  uint64_t size = 0;
  if (!init->getConstructor()->isDefaultConstructor()) {
    if (!init->getNumArgs()) return false;
    const auto* list = dyn_cast<CXXStdInitializerListExpr>(init->getArg(0)->IgnoreImplicit());
    const auto* array = list ? dyn_cast<InitListExpr>(list->getSubExpr()->IgnoreImplicit()) : nullptr;
    if (!array) return false;
    size = array->getNumInits();
  }

  auto names = [](const Expr* e, const VarDecl* var) {
    const auto* d = dyn_cast<DeclRefExpr>(e->IgnoreParenImpCasts());
    return d && d->getDecl() == var;
  };
  auto amount = [&](const Expr* e) -> std::optional<uint64_t> {
    if (!e->getType()->isSignedIntegerType()) return std::nullopt;
    auto v = e->IgnoreParenImpCasts()->getIntegerConstantExpr(ctx);
    if (!v || v->isNegative() || v->getActiveBits() >= ctx.getIntWidth(e->getType())) return std::nullopt;
    return v->getLimitedValue();
  };
  const Expr* x = it.getInit()->IgnoreImplicit();
  if (const auto* cast = dyn_cast<CXXFunctionalCastExpr>(x)) x = cast->getSubExpr()->IgnoreImplicit();
  const auto* ctor = dyn_cast<CXXConstructExpr>(x);
  if (!ctor || ctor->getNumArgs() != 2 || !ctor->getArg(1)->getType()->isSignedIntegerType()) return false;
  const Expr* start = ctor->getArg(0)->IgnoreImplicit();
  if (const auto* plus = dyn_cast<CXXOperatorCallExpr>(start)) {
    if (plus->getOperator() != OO_Plus || plus->getNumArgs() != 2 || !plus->getDirectCallee() ||
        !library::systemDeclaration(*plus->getDirectCallee())) return false;
    auto offset = amount(plus->getArg(1));
    if (!offset || *offset > size) return false;
    size -= *offset;
    start = plus->getArg(0)->IgnoreImplicit();
  }
  const auto* begin = dyn_cast<CXXMemberCallExpr>(start);
  if (!begin || !begin->getMethodDecl() || begin->getNumArgs() || !names(begin->getImplicitObjectArgument(), owner) ||
      !library::systemDeclaration(*begin->getMethodDecl())) return false;
  const auto method = begin->getMethodDecl()->getNameAsString();
  if (method != "begin" && method != "cbegin") return false;
  auto count = amount(ctor->getArg(1));
  if (!count || *count > size) return false;
  uint64_t left = *count;
  countedCalls_.insert(ctor);

  auto sentinel = [&](const CXXOperatorCallExpr* op) {
    if (!op || op->getOperator() != OO_EqualEqual || op->getNumArgs() != 2 || !op->getDirectCallee() ||
        !library::systemDeclaration(*op->getDirectCallee()) || !names(op->getArg(0), &it)) return false;
    // Do not skip side effects hidden in an expression of sentinel type.
    const Expr* arg = op->getArg(1)->IgnoreParenImpCasts();
    if (const auto* c = dyn_cast<CXXConstructExpr>(arg); c && c->getConstructor()->isCopyConstructor())
      arg = c->getArg(0)->IgnoreParenImpCasts();
    const auto* d = dyn_cast<DeclRefExpr>(arg);
    return d && d->getDecl()->getQualifiedNameAsString() == "std::default_sentinel" &&
           library::systemDeclaration(*d->getDecl());
  };
  auto advance = [&](const Stmt* s) {
    const auto* op = dyn_cast_or_null<CXXOperatorCallExpr>(s);
    if (!op || op->getOperator() != OO_PlusPlus || op->getNumArgs() != 1 || !names(op->getArg(0), &it)) return false;
    if (!isa_and_nonnull<CXXMethodDecl>(op->getDirectCallee()) ||
        !library::systemDeclaration(*op->getDirectCallee())) return false;
    countedCalls_.insert(op);
    return true;
  };

  // Only prefix increments as whole statements consume a position. No
  // aliases, copies or calls on the owner can change the proven range.
  std::function<bool(const Stmt*)> reads = [&](const Stmt* s) {
    if (!s) return true;
    if (const auto* d = dyn_cast<DeclRefExpr>(s)) return d->getDecl() != &it && d->getDecl() != owner;
    if (isa<GotoStmt, IndirectGotoStmt, LabelStmt, LambdaExpr>(s)) return false;
    if (const auto* op = dyn_cast<CXXOperatorCallExpr>(s)) {
      if (sentinel(op)) return true;
      if (op->getOperator() == OO_Star && op->getNumArgs() == 1 && left && op->getDirectCallee() &&
          library::systemDeclaration(*op->getDirectCallee())) {
        const Expr* arg = op->getArg(0)->IgnoreParenImpCasts();
        if (names(arg, &it)) {
          countedCalls_.insert(op);
          return true;
        }
        // base() may be read in place. Do not let a raw position escape.
        if (const auto* m = dyn_cast<CXXMemberCallExpr>(arg); m && m->getMethodDecl() &&
            m->getMethodDecl()->getNameAsString() == "base" && names(m->getImplicitObjectArgument(), &it)) {
          countedCalls_.insert(m);
          return true;
        }
      }
    }
    if (const auto* m = dyn_cast<CXXMemberCallExpr>(s); m && m->getMethodDecl() &&
        m->getMethodDecl()->getNameAsString() == "count" && names(m->getImplicitObjectArgument(), &it)) {
      countedCalls_.insert(m);
      return true;
    }
    for (const Stmt* child : s->children())
      if (!reads(child)) return false;
    return true;
  };
  for (++pos; pos != block->body_end(); ++pos) {
    if (advance(*pos)) {
      if (!left) return false;
      --left;
      continue;
    }
    // A rewritten != calls the standard equality operator. Recheck the
    // sentinel before each iteration and consume exactly one element.
    const auto* w = dyn_cast<WhileStmt>(*pos);
    const auto* f = dyn_cast<ForStmt>(*pos);
    const Expr* test = w ? w->getCond() : f ? f->getCond() : nullptr;
    const auto* cond = test ? dyn_cast<CXXRewrittenBinaryOperator>(test->IgnoreParenImpCasts()) : nullptr;
    const auto* neg = cond && cond->getOperator() == BO_NE ? dyn_cast<UnaryOperator>(cond->getSemanticForm()) : nullptr;
    if (neg && neg->getOpcode() == UO_LNot && sentinel(dyn_cast<CXXOperatorCallExpr>(neg->getSubExpr()))) {
      left = 1;
      if (f) {
        if (f->getInit() || !advance(f->getInc()) || !reads(f->getBody())) return false;
      } else {
        const auto* body = dyn_cast<CompoundStmt>(w->getBody());
        if (!body || body->body_empty() || !advance(body->body_back())) return false;
        for (auto line = body->body_begin(); line != body->body_end() - 1; ++line)
          if (!reads(*line)) return false;
      }
      left = 0;
    } else if (!reads(*pos)) {
      return false;
    }
  }
  return true;
}

// STN-74: `v.insert(v.end(), x)`. Ett v.begin()/v.end() (ev. + n) som går
// direkt till en const_iterator-parameter som är en position eller ett
// intervall läser bara v: den icke-const överlagringen väljs för att v inte
// är const, men skrivrätten försvinner i konverteringen. Att iteratorn
// pekar in i objektet kontrollerar lånemodellen.
void Checker::positionReads(const CallParts& c, bool effectHere) {
  // `std::ranges::subrange{v.begin(), v.end()}`, `std::span(v.begin(), n)`:
  // en std-konstruktor av ett lånevärde (vy, iteratorpar) ändrar inget;
  // iteratorerna läser v, och lånemodellen följer lånen.
  if (const auto* ce = dyn_cast_or_null<CXXConstructExpr>(c.call);
      ce != nullptr && inSystemHeader(*c.callee) && !types_.isValueType(ce->getType()) &&
      types_.isLoanValue(ce->getType())) {
    for (const Expr* a : c.args)
      if (const Expr* call = iteratorSource(a)) readCalls_.insert(call);
    return;
  }
  // STN-39: `std::string(buf.data(), r.ptr)`: en std-konstruktor
  // som bygger elementen ur ett intervall (std.txt: interval(i,j)) läser
  // bara intervallet, också när buf inte är const.
  if (const auto* ce = dyn_cast_or_null<CXXConstructExpr>(c.call); ce != nullptr && inSystemHeader(*c.callee)) {
    for (unsigned i = 0; i < c.args.size(); ++i)
      if (types_.libraryIntervalArg(*c.callee, i))
        if (const Expr* call = iteratorSource(c.args[i])) readCalls_.insert(call);
  }
  // STN-78: std::sort(v.begin(), v.end()) som sats: anropet, inte begin(),
  // ändrar v genom iteratorerna (lånemodellen, STN-77). En niebloid
  // (std::ranges::sort) är samma sak som en fri funktion.
  bool freeFunction = c.object == nullptr && c.callee->getOverloadedOperator() == OO_None &&
                      !isa<CXXMethodDecl>(c.callee);
  if (effectHere && inSystemHeader(*c.callee) && (freeFunction || !niebloid(*c.callee).empty())) {
    for (const Expr* a : c.args)
      if (const Expr* call = iteratorSource(a)) readCalls_.insert(call);
    return;
  }
  // `it != v.end()`: en jämförelse av iteratorer läser bara (lånemodellen
  // kräver att de pekar in i samma objekt).
  // `r - v.begin()`: the difference of two iterators (an integer, not an
  // iterator) reads them as a comparison does.
  if (inSystemHeader(*c.callee) &&
      (isComparison(c.callee->getOverloadedOperator()) || iteratorDifference(*c.callee))) {
    std::vector<const Expr*> all(c.args.begin(), c.args.end());
    if (c.object != nullptr) all.push_back(c.object);
    for (const Expr* a : all)
      if (const Expr* call = iteratorSource(a)) readCalls_.insert(call);
    return;
  }
  if (c.object == nullptr || !inSystemHeader(*c.callee)) return;
  auto [position, range] = types_.positionArgs(*c.callee);
  if (!position && !range) return;
  for (unsigned i = 0; i < c.args.size() && i < c.callee->getNumParams(); ++i) {
    if (!(position && i == 0) && !range) continue;
    if (!isConstIterator(c.callee->getParamDecl(i)->getType())) continue;
    if (const Expr* call = iteratorSource(c.args[i])) readCalls_.insert(call);
  }
}

// STN-85: erase-remove-idiomet, `c.erase(ALG(c.begin(), c.end(), ...), c.end())`
// med ALG = std::remove, std::remove_if eller std::unique, samma kända väg c
// överallt och erase som får ha sidoeffekt. Algoritmen ändrar bara element i
// [c.begin(), c.end()), aldrig storleken, så c.end() är samma iterator vilken
// ordning argumenten än beräknas i. Den inre algoritmen får då samma rätt till
// sidoeffekt som erase; lånemodellen granskar båda anropen som vanligt.
const CallExpr* Checker::eraseRemove(const CallParts& c, Reason& mismatch) const {
  if (c.object == nullptr || c.arrow || (c.args.size() != 1 && c.args.size() != 2) || !inSystemHeader(*c.callee) ||
      c.callee->getNameAsString() != "erase")
    return nullptr;
  const auto* algorithm = dyn_cast<CallExpr>(throughConversions(c.args[0]));
  if (algorithm == nullptr || isa<CXXMemberCallExpr, CXXOperatorCallExpr>(algorithm) || algorithm->getNumArgs() < 2)
    return nullptr;
  const FunctionDecl* fd = algorithm->getDirectCallee();
  if (fd == nullptr || isa<CXXMethodDecl>(fd) || !inSystemHeader(*fd)) return nullptr;
  std::string name = fd->getQualifiedNameAsString();
  if (name != "std::remove" && name != "std::remove_if" && name != "std::unique") return nullptr;
  // Explain a mismatch only if the ordinary argument check rejects it.
  const std::string prefix = "side effect inside expression: erase-remove (STN-85): ";
  if (c.args.size() == 1) {
    mismatch = prefix + "erase with the result of " + name +
               " alone erases one element and is invalid at end(). Pass c.end() as the second argument";
    return nullptr;
  }
  std::optional<Path> container = pathOf(c.object);
  if (!container || container->open) return nullptr;
  if (!containerCall(c.args[1], {"end", "cend"}, *container))
    mismatch = prefix + "the second argument of erase must be end() of the same container";
  else if (!containerCall(algorithm->getArg(0), {"begin", "cbegin"}, *container) ||
           !containerCall(algorithm->getArg(1), {"end", "cend"}, *container))
    mismatch = prefix + name + " must use the whole range [c.begin(), c.end()) of the container being erased from";
  else
    return algorithm;
  return nullptr;
}

// Genom implicita omslag och std-iteratorkonverteringar (iterator -> const_iterator).
const Expr* Checker::throughConversions(const Expr* e) {
  for (;;) {
    e = e->IgnoreParenImpCasts();
    if (const auto* w = dyn_cast<ExprWithCleanups>(e)) e = w->getSubExpr();
    else if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(e)) e = m->getSubExpr();
    else if (const auto* b = dyn_cast<CXXBindTemporaryExpr>(e)) e = b->getSubExpr();
    else if (const auto* ce = dyn_cast<CXXConstructExpr>(e);
             ce != nullptr && ce->getNumArgs() == 1 && inSystemHeader(*ce->getConstructor()))
      e = ce->getArg(0);
    else
      return e;
  }
}

// `c.begin()` (ett av namnen) direkt på vägen c, utan aritmetik.
bool Checker::containerCall(const Expr* e, std::initializer_list<const char*> names, const Path& c) const {
  const auto* mc = dyn_cast<CXXMemberCallExpr>(throughConversions(e));
  if (mc == nullptr || mc->getNumArgs() != 0 || !inSystemHeader(*mc->getMethodDecl())) return false;
  std::string name = mc->getMethodDecl()->getNameAsString();
  if (std::none_of(names.begin(), names.end(), [&](const char* n) { return name == n; })) return false;
  const auto* member = dyn_cast<MemberExpr>(mc->getCallee()->IgnoreParens());
  if (member == nullptr || member->isArrow()) return false;
  std::optional<Path> p = pathOf(mc->getImplicitObjectArgument());
  return p && !p->open && p->root == c.root && p->fields == c.fields;
}

bool Checker::isComparison(OverloadedOperatorKind k) {
  // `a <= b` on iterators with operator<=> (C++20) is a call of <=>.
  return k == OO_EqualEqual || k == OO_ExclaimEqual || k == OO_Less || k == OO_Greater || k == OO_LessEqual ||
         k == OO_GreaterEqual || k == OO_Spaceship;
}

// A binary operator- whose result is an integer: the distance between two
// iterators ([iterator.requirements]: b - a). `r - 1` gives an iterator
// and is not this.
bool Checker::iteratorDifference(const FunctionDecl& f) {
  if (f.getOverloadedOperator() != OO_Minus || !f.getReturnType()->isIntegerType()) return false;
  unsigned operands = f.getNumParams() + (isa<CXXMethodDecl>(f) && !cast<CXXMethodDecl>(f).isStatic() ? 1 : 0);
  return operands == 2;
}

// En iterator vars operator* ger en const-referens (const_iterator).
bool Checker::isConstIterator(QualType t) {
  const CXXRecordDecl* rd = t.getNonReferenceType()->getAsCXXRecordDecl();
  if (rd == nullptr || !rd->hasDefinition() || !TypeRules::isGslPointerRecord(*rd)) return false;
  bool any = false;
  for (const CXXMethodDecl* m : rd->getDefinition()->methods()) {
    if (m->getOverloadedOperator() != OO_Star || m->getNumParams() != 0) continue;
    const auto* ref = m->getReturnType()->getAs<LValueReferenceType>();
    if (ref == nullptr || !ref->getPointeeType().isConstQualified()) return false;
    any = true;
  }
  return any;
}

// Anropet v.begin()/v.end() bakom en konvertering till const_iterator och
// ev. `+ n`/`- n`: en std-metod som std.txt säger bara läser och som ger en iterator.
// A free std function that only reads and gives a position in what its
// first argument points into (std.txt `reads resultIn(0)`: std::next,
// std::prev), with an iterator or a pointer as that argument.
bool Checker::steppedPosition(const CallExpr& c) const {
  const FunctionDecl* fd = c.getDirectCallee();
  if (fd == nullptr || isa<CXXMethodDecl>(fd) || !inSystemHeader(*fd) || !types_.libraryReads(*fd)) return false;
  LoanRule rule = types_.libraryRuleOf(*fd);
  if (rule.effect != LoanEffect::reads || rule.resultIn != std::optional<unsigned>(0u)) return false;
  QualType t = c.getArg(0)->getType();
  const CXXRecordDecl* r = t->getAsCXXRecordDecl();
  return t->isPointerType() || (r != nullptr && TypeRules::isGslPointerRecord(*r));
}

const Expr* Checker::iteratorSource(const Expr* e) const {
  for (;;) {
    e = e->IgnoreParenImpCasts();
    if (const auto* w = dyn_cast<ExprWithCleanups>(e)) e = w->getSubExpr();
    else if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(e)) e = m->getSubExpr();
    else if (const auto* b = dyn_cast<CXXBindTemporaryExpr>(e)) e = b->getSubExpr();
    else if (const auto* ce = dyn_cast<CXXConstructExpr>(e); ce != nullptr && ce->getNumArgs() == 1 &&
                                                             inSystemHeader(*ce->getConstructor()))
      e = ce->getArg(0);
    else if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(e);
             oc != nullptr && (oc->getOperator() == OO_Plus || oc->getOperator() == OO_Minus) &&
             oc->getNumArgs() == 2 && oc->getDirectCallee() != nullptr && inSystemHeader(*oc->getDirectCallee()))
      e = oc->getArg(0);
    else if (const auto* b = dyn_cast<BinaryOperator>(e)) {
      // Pointer iterators use built-in arithmetic instead of operator+/-.
      if (b->isAdditiveOp() && b->getType()->isPointerType() && iteratorStep(b->getLHS(), b->getRHS()))
        e = b->getLHS();
      else if (b->getOpcode() == BO_Add && iteratorStep(b->getRHS(), b->getLHS()))
        e = b->getRHS();
      else if (endPointer(*b) || arrayDataStep(*b) ||
               (positions_.steps.contains(b) && b->getOpcode() == BO_Add &&
                array_positions::dataObject(b->getLHS(), "data")))
        e = b->getLHS();
      else
        break;
    } else if (const auto* fc = dyn_cast<CallExpr>(e);
               fc != nullptr && !isa<CXXMemberCallExpr, CXXOperatorCallExpr>(fc) && fc->getNumArgs() >= 1 &&
               steppedPosition(*fc)) {
      // std::next(it, n), std::prev(it): a position in what it points into
      // (std.txt `reads resultIn(0)`), as `it + n`.
      e = fc->getArg(0);
    } else
      break;
  }
  // Ett fritt std-anrop med behållaren först (std::begin(v), [iterator.range]):
  // samma sak som metoden, om std.txt säger att det bara läser.
  if (const auto* fc = dyn_cast<CallExpr>(e); fc != nullptr && !isa<CXXMemberCallExpr, CXXOperatorCallExpr>(fc)) {
    const FunctionDecl* fd = fc->getDirectCallee();
    if (fd == nullptr || !inSystemHeader(*fd) || isa<CXXMethodDecl>(fd) || fc->getNumArgs() != 1) return nullptr;
    QualType frt = fd->getReturnType();
    const CXXRecordDecl* fres = frt->getAsCXXRecordDecl();
    bool fiter = frt->isPointerType() || (fres != nullptr && TypeRules::isGslPointerRecord(*fres));
    // STN-134: std::back_inserter(c) läser c; skrivningarna genom
    // iteratorn ändrar c, och det följer lånemodellen (holdsWhole).
    fiter = fiter || (fres != nullptr && types_.libraryHoldsWhole(*fd));
    return fiter && types_.libraryReads(*fd) ? fc : nullptr;
  }
  // std::ranges::begin(v) and the other customization point objects of
  // [range.access] (end, cbegin, cend, rbegin, rend, crbegin, crend): the
  // call operator of a function object, the range its one argument after
  // the object. As std::begin(v), when std.txt says it only reads.
  if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(e);
      oc != nullptr && oc->getOperator() == OO_Call && oc->getNumArgs() == 2) {
    const FunctionDecl* fd = oc->getDirectCallee();
    static const std::set<std::string> access = {"begin", "end", "cbegin", "cend",
                                                 "rbegin", "rend", "crbegin", "crend"};
    const std::string name = fd != nullptr ? niebloid(*fd) : std::string();
    if (fd == nullptr || !inSystemHeader(*fd) || !access.contains(name)) return nullptr;
    // Only a built-in array, or a std class whose own member of that name
    // (begin for cbegin, rbegin for crbegin) std.txt says only gives
    // access: the program's own begin() is code of its own, and a view's
    // begin() may run the program's predicate (filter_view).
    QualType range = oc->getArg(1)->getType().getNonReferenceType();
    if (!range->isArrayType()) {
      const CXXRecordDecl* rd = range->getAsCXXRecordDecl();
      if (rd == nullptr || (rd = rd->getDefinition()) == nullptr || !library::inStdNamespace(*rd)) return nullptr;
      const std::string member = name.starts_with("c") ? name.substr(1) : name;
      bool any = false;
      for (const NamedDecl* d : lookupName(*rd, member)) {
        const auto* m = dyn_cast<CXXMethodDecl>(d);
        if (m == nullptr || m->isStatic() || m->getNumParams() != 0) continue;
        if (!types_.libraryReads(*m)) return nullptr;
        any = true;
      }
      if (!any) return nullptr;
    }
    const CXXRecordDecl* res = fd->getReturnType()->getAsCXXRecordDecl();
    bool iter = fd->getReturnType()->isPointerType() || (res != nullptr && TypeRules::isGslPointerRecord(*res));
    return iter && types_.libraryReads(*fd) ? oc : nullptr;
  }
  const auto* mc = dyn_cast<CXXMemberCallExpr>(e);
  // getMethodDecl() is null for a call through a member pointer, `(s.*pm)(x)`.
  if (mc == nullptr || mc->getMethodDecl() == nullptr) return nullptr;
  const CXXMethodDecl* md = mc->getMethodDecl();
  QualType rt = md->getReturnType();
  const CXXRecordDecl* result = rt->getAsCXXRecordDecl();
  // std::array::iterator är en pekare.
  bool iterator = rt->isPointerType() || (result != nullptr && TypeRules::isGslPointerRecord(*result));
  if (md->isConst() || !types_.libraryReads(*md) || !iterator) return nullptr;
  return mc;
}

// STN-75: initieraren av ett arrayfält i en värdetyps initieringslista
// (std::array<int, 2>{2, 3}). Elementen och fyllnaden granskas; arrayen blir
// aldrig ett eget värde. nullopt = inte ett sådant fält (granskas som vanligt).
std::optional<Reason> Checker::arrayFieldInit(const InitListExpr* parent, const Expr* init) {
  if (!init->getType()->isConstantArrayType()) return std::nullopt;
  const RecordDecl* rd = parent->getType()->getAsRecordDecl();
  if (rd == nullptr || !types_.isValueType(parent->getType())) return std::nullopt;
  // Elementen ska själva vara värden: en betrodd typ får inte gömma lån
  // (pekare, iteratorer) i ett arrayfält.
  QualType element = init->getType();
  while (const ArrayType* at = element->getAsArrayTypeUnsafe()) element = at->getElementType();
  // STN-260: `const T *p[N]` in a struct of C, or in a C++ aggregate that
  // is one, which the type rules took as a value type: each element is an
  // observing pointer, as a field.
  if (const auto* cxx = dyn_cast<CXXRecordDecl>(rd); element->isPointerType() && (cxx == nullptr || cLikeAggregate(*cxx)))
    return arrayElements(init);
  if (!types_.isValueType(element))
    return std::string("array field of ") + types_.typeName(parent->getType()) + " with elements of type " +
           types_.typeName(element);
  return arrayElements(init);
}

Reason Checker::arrayElements(const Expr* init) {
  init = init->IgnoreImplicit();
  if (const auto* d = dyn_cast<CXXDefaultInitExpr>(init)) return arrayElements(d->getExpr());
  if (isa<StringLiteral>(init)) return std::nullopt;
  // `Q q[2];`: varje element standardkonstrueras. En trivial konstruktor
  // lämnar elementen oinitierade.
  if (const auto* ce = dyn_cast<CXXConstructExpr>(init); ce != nullptr && ce->getType()->isConstantArrayType()) {
    if (ce->getConstructor()->isTrivial() && !ce->requiresZeroInitialization())
      return std::string("the elements of an array of ") +
             types_.typeName(ce->getType()->getAsArrayTypeUnsafe()->getElementType()) + " are not initialized";
    return constructorCall(*ce);
  }
  if (isa<ImplicitValueInitExpr>(init)) {
    // {}: elementen värdeinitieras; samma sak som `T{}` för elementtypen.
    QualType element = init->getType()->getAsArrayTypeUnsafe()->getElementType();
    if (const CXXRecordDecl* erd = element->getAsCXXRecordDecl(); erd != nullptr && erd->hasDefinition())
      for (const CXXConstructorDecl* c : erd->ctors())
        if (c->isDefaultConstructor() && !c->isTrivial())
          if (auto r = recordUserCode(*c)) return r;
    return std::nullopt;
  }
  const auto* il = dyn_cast<InitListExpr>(init);
  if (il == nullptr) return std::string("initializer of array type (") + init->getStmtClassName() + ")";
  for (const Expr* element : il->inits()) {
    if (element->getType()->isConstantArrayType()) {
      if (auto r = arrayElements(element)) return r;
    } else if (auto r = expr(element)) {
      return r;
    }
  }
  if (const Expr* filler = il->getArrayFiller(); filler != nullptr && il->hasArrayFiller()) {
    if (filler->getType()->isConstantArrayType()) {  // en rad i m[N][M] = {}
      if (auto r = arrayElements(filler)) return r;
    } else if (auto r = expr(filler)) {
      return r;
    }
  }
  return std::nullopt;
}

// Ett värde utan kod vid körning. En tom klass med en icke-trivial
// destruktor är det inte: binds resultatet till en referens materialiseras
// en temporär vid körning, och den förstörs vid körning (F4 i den
// adversariella granskningen). Undantaget får bara stryka det som inte
// körs (P-b i docs/stone_model.md); destruktorn granskas som vanligt.
bool Checker::constantValue(QualType t) {
  if (t->isArithmeticType() || t->isEnumeralType()) return true;
  const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
  return rd != nullptr && rd->hasDefinition() && rd->isEmpty() && rd->hasTrivialDestructor();
}

// Ett const-objekt av en tom klass (niebloiden std::ranges::sort): utan
// fält kan det inte överlappa något som skrivs.
bool Checker::emptyConstObject(const Use& u) {
  if (u.e == nullptr || u.mode != Mode::constRef) return false;
  const CXXRecordDecl* rd = u.e->getType()->getAsCXXRecordDecl();
  return rd != nullptr && rd->hasDefinition() && rd->isEmpty();
}

std::optional<Path> Checker::pathOfUse(const Use& u) const {
  if (u.path) return u.path;
  if (u.pointer) return std::nullopt;
  // A move constructor receiving *std::move(opt) or std::move(opt).value()
  // writes the payload of opt. Keep the original root for the loan check.
  if (u.e && u.e->isXValue()) {
    const auto* call = dyn_cast<CallExpr>(stripNoOp(u.e));
    const auto* md = call ? dyn_cast_or_null<CXXMethodDecl>(call->getDirectCallee()) : nullptr;
    if (md && md->getRefQualifier() == RQ_RValue && library::inStdNamespace(*md->getParent()) &&
        md->getParent()->getNameAsString() == "optional" &&
        (md->getOverloadedOperator() == OO_Star || md->getNameAsString() == "value")) {
      const auto* member = dyn_cast<CXXMemberCallExpr>(call);
      const Expr* obj = member ? member->getImplicitObjectArgument() : call->getArg(0);
      if (const Expr* source = moveArg(obj)) {
        auto path = pathOf(source);
        if (path) path->open = true;
        return path;
      }
    }
  }
  return pathOf(u.e);
}

// Texten för ett pekarargument utan väg: pekarens namn eller uttrycket
// (`c ? &a : &s.game_`).
std::string Checker::pointerText(const Use& u) const {
  if (std::optional<Path> q = pathOf(u.e)) return q->text;
  std::string out;
  llvm::raw_string_ostream os(out);
  LangOptions lo;
  lo.CPlusPlus = true;
  u.e->IgnoreImpCasts()->printPretty(os, nullptr, PrintingPolicy(lo));
  return out;
}

QualType Checker::useType(const Use& u) {
  QualType t = u.e->getType();
  return u.pointer ? t->getPointeeType() : t;
}

// STN-53, STN-55, STN-166: ett pekarargument kan peka på samma
// objekt som en kontextreferens, precis som referensargumentet `*p`. För
// aliasreglerna blir det en referensanvändning: const om det utpekade är
// const, med vägen till x för `&x` (texten `&x`), annars okänd väg.
std::vector<Checker::Use> Checker::withPointerArguments(const std::vector<Use>& uses) const {
  std::vector<Use> out = uses;
  for (Use& u : out) {
    if (u.mode != Mode::value || u.e == nullptr || u.path || temporary(u)) continue;
    QualType t = u.e->getType();
    if (!t->isPointerType() || t->getPointeeType()->isFunctionType()) continue;
    // Ett standardargument (`reset(pointer p = pointer())`) kommer inte från
    // anroparen; en nollpekare och `this` är inget annat objekt.
    if (isa<CXXDefaultArgExpr>(stripNoOp(u.e))) continue;
    const Expr* bare = u.e->IgnoreParenImpCasts();
    if (isa<CXXThisExpr, CXXNullPtrLiteralExpr, GNUNullExpr, CXXScalarValueInitExpr>(bare)) continue;
    if (const auto* lit = dyn_cast<IntegerLiteral>(bare); lit != nullptr && lit->getValue() == 0) continue;
    u.pointer = true;
    u.mode = t->getPointeeType().isConstQualified() ? Mode::constRef : Mode::mutRef;
    if (const auto* a = dyn_cast<UnaryOperator>(bare); a != nullptr && a->getOpcode() == UO_AddrOf)
      if (std::optional<Path> p = pathOf(a->getSubExpr())) {
        p->text = "&" + p->text;
        u.path = std::move(p);
      }
  }
  return out;
}

// The use is the object a loan-value pointer points to: `p` as the object of
// `p->m()`, `*p`, or a field of either (`p->f`, `(*p).f`).
bool Checker::throughLoanPointer(const Use& u) {
  if (u.e == nullptr) return false;
  if (u.pointer) return types_.isLoanValue(u.e->getType());
  const Expr* e = stripNoOp(u.e);
  // The object of `p->m()` is the pointer itself (the call's arrow).
  if (e->getType()->isPointerType()) return types_.isLoanValue(e->getType());
  for (;;) {
    if (const auto* m = dyn_cast<MemberExpr>(e); m != nullptr && isa<FieldDecl>(m->getMemberDecl())) {
      if (m->isArrow()) return types_.isLoanValue(m->getBase()->getType());
      e = stripNoOp(m->getBase());
      continue;
    }
    if (const auto* d = dyn_cast<UnaryOperator>(e); d != nullptr && d->getOpcode() == UO_Deref)
      return types_.isLoanValue(d->getSubExpr()->getType());
    return false;
  }
}

// A std view that gives only const access to what it borrows:
// std::basic_string_view, std::span<const T>. Nothing writes through it.
static bool constStdView(const CXXRecordDecl& rd) {
  const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(&rd);
  if (spec == nullptr) return false;
  std::string name = spec->getSpecializedTemplate()->getQualifiedNameAsString();
  if (name == "std::basic_string_view") return true;
  const TemplateArgumentList& args = spec->getTemplateArgs();
  return name == "std::span" && args.size() >= 1 && args[0].getKind() == TemplateArgument::Type &&
         args[0].getAsType().isConstQualified();
}

// Sidoeffekt- och aliasingreglerna för ett anrops referensargument.
Reason Checker::checkUses(const std::vector<Use>& uses, bool effectHere, const std::string& callee,
                 const FunctionDecl* direct) {
  for (const Use& u : uses) {
    if (u.mode == Mode::value || temporary(u)) continue;
    // Ett T&-argument till egen kod; den anropades paramInit avgör (kärnan).
    if (u.e != nullptr && outArgs_.contains(u.e->IgnoreParens())) continue;
    if (std::optional<Path> p = pathOfUse(u))
      if (u.e != nullptr || !aliasUses_.contains(dyn_cast_or_null<VarDecl>(p->root)))
        if (auto r = boundUnassigned(*p, u.e)) return r;
  }
  // A pointer argument to a non-const object may be written through, as
  // a reference argument (withPointerArguments), unless std code only reads
  // through it (libraryReadsThrough: std::get_if, std::next, the range of a
  // constructor). Only raw pointer values are exempt, never a writable
  // reference (advance changes its iterator) or a call through a function
  // pointer (no direct callee).
  bool modifies = false;
  for (const Use& u : withPointerArguments(uses)) {
    if (u.mode != Mode::mutRef || temporary(u)) continue;
    if (u.pointer && u.readsThrough && direct != nullptr) continue;
    modifies = true;
    break;
  }
  if (modifies && !effectHere)
    return "side effect inside expression: call to " + callee + " modifies its arguments" + oneCallSuffix();
  // STN-109: an argument passed by value that gives write access to what it
  // borrows (std::span<int>, a class with an `int&` or `int*` field), to a
  // function of the program whose body may write through it
  // (writesThroughByValue): it writes what the argument borrows.
  if (!effectHere && direct != nullptr && !pork::library::systemDeclaration(*direct) && writesThroughByValue(*direct))
    for (const Use& u : uses) {
      if (u.mode != Mode::value || u.e == nullptr || u.pointer) continue;
      QualType t = useType(u);
      if (t->isPointerType() || t->isReferenceType() || !types_.borrowsWritable(t)) continue;
      const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
      std::string kind = rd != nullptr ? "a " + rd->getQualifiedNameAsString() : t.getAsString();
      return "side effect inside expression: call to " + callee + " may write through what " + kind +
             " argument passed by value borrows" + oneCallSuffix();
    }
  // STN-109: a call on a temporary of the program's own class
  // (`v[0] + Ctx{v}.add(1)`) changes the temporary, a fresh object, and
  // what the temporary borrows (a reference, pointer or view field): inside
  // an expression that is a side effect when the temporary borrows anything.
  // A lambda's captures follow their own rules (STN-154). A temporary std
  // view (std::span, std::ranges::subrange) borrows what it was made from:
  // a std call that writes its argument (`std::ranges::fill(
  // std::span<int>(v), 7)`) writes there. One that only reads does not.
  if (!effectHere)
    for (const Use& u : uses) {
      if (u.mode != Mode::mutRef || u.e == nullptr || !temporary(u)) continue;
      const CXXRecordDecl* rd = useType(u)->getAsCXXRecordDecl();
      if (rd == nullptr || rd->isLambda() || !types_.borrows(useType(u))) continue;
      if (pork::library::systemDeclaration(*rd) &&
          (direct == nullptr || !pork::library::systemDeclaration(*direct) || types_.libraryReads(*direct) ||
           constStdView(*rd)))
        continue;
      return "side effect inside expression: call to " + callee +
             " may write through a reference, pointer or view held by a temporary" + oneCallSuffix();
    }
  if (auto r = hiddenAlias(uses, effectHere, callee, direct)) return r;

  for (std::size_t i = 0; i < uses.size(); ++i) {
    if (uses[i].mode != Mode::mutRef || temporary(uses[i])) continue;
    // STN-190: a function bound to F&& (`std::async(sum, v)`) is no place.
    if (uses[i].e != nullptr && uses[i].e->getType()->isFunctionType()) continue;
    // a standard stream for a stream parameter is no place in the
    // program's data (its assumption is recorded at the argument).
    if (uses[i].e != nullptr &&
        (!standardStream(uses[i].e).empty() || inputStream(uses[i].e) == "std::cin"))
      continue;
    // STN-26: målet för en skrivning ska vara känt (G4). Överlapp mellan
    // argumenten (G3) avgör lånemodellen.
    std::optional<Path> p = pathOfUse(uses[i]);
    // STN-112: the object behind an observing pointer (`p->m()`,
    // `(*p).m()`), written as through an assignment `p->f = v`: the loan
    // model follows what p borrows.
    if (!p && throughLoanPointer(uses[i])) {
      noteUnknownWrite();
      continue;
    }
    // STN-10: `inc(pick(a, b, c))`: each argument pick may return.
    if (!p && uses[i].e != nullptr && !pathsOfCall(uses[i].e).empty()) {
      noteWrites(uses[i].e);
      continue;
    }
    // STN-238 (experiment): a self-locking object with static storage, or
    // the result of a function that hands one out. It is no place in the
    // function's data: nothing borrows its state, and its members lock.
    if (!p && uses[i].e != nullptr && (lockedStaticRef(uses[i].e) != nullptr || lockedAccessorCall(uses[i].e) != nullptr))
      continue;
    if (!p) {
      // `Registry::instance().add(v)`: the reference comes from a call that
      // takes no object to return a part of, so it names state outside the
      // function.
      const auto* call = uses[i].e != nullptr ? dyn_cast<CallExpr>(uses[i].e->IgnoreParenImpCasts()) : nullptr;
      const FunctionDecl* from = call != nullptr ? call->getDirectCallee() : nullptr;
      if (from != nullptr && call->isLValue() && call->getNumArgs() == 0 && !isa<CXXMemberCallExpr>(call) &&
          !isa<CXXOperatorCallExpr>(call))
        return "writes through the reference returned by '" + from->getQualifiedNameAsString() +
               "', which takes no argument: the object is state outside the function (STN-26)";
      return std::string("argument for a non-const reference must be a variable or a field");
    }
    noteWrite(*p);
  }
  return std::nullopt;
}

// Kontextreferenser (`Context& game_`) är dolda referensargument: ett
// referensargument som kan nå samma typ som en annan arguments dolda
// referens kan vara samma objekt (utom när båda bara läser). Och en icke-const
// dold referens kan skrivas genom, även av en const-metod: en sidoeffekt.
Reason Checker::hiddenAlias(const std::vector<Use>& given, bool effectHere, const std::string& callee,
                   const FunctionDecl* direct) {
  const std::vector<Use> uses = withPointerArguments(given);
  auto text = [&](const Use& u) {
    if (std::optional<Path> p = pathOfUse(u)) return p->text;
    if (u.pointer && u.e != nullptr) return pointerText(u);
    return std::string("argument");
  };
  for (std::size_t i = 0; i < uses.size(); ++i) {
    if (uses[i].mode == Mode::value || uses[i].e == nullptr || temporary(uses[i])) continue;
    for (const TypeRules::HiddenRef& h : types_.hiddenRefs(useType(uses[i]))) {
      std::string ref = "reference field '" + recordName(*cast<CXXRecordDecl>(h.field->getParent())) + "::" +
                        h.field->getNameAsString() + "' of '" + text(uses[i]) + "'";
      if (!h.isConst && !effectHere) {
        std::string why = "side effect inside expression: call to " + callee + " may modify through " + ref;
        // STN-109: ett direkt anrop är ingen sidoeffekt om den anropade
        // (transitivt) inte skriver genom dolda referenser; Classify avgör.
        if (direct == nullptr || effects_ == nullptr) return why;
        effects_->readOnlyCalls.emplace(usrOf(*direct), why);
      }
      for (std::size_t j = 0; j < uses.size(); ++j) {
        if (j == i || uses[j].mode == Mode::value || uses[j].e == nullptr || temporary(uses[j])) continue;
        QualType other = uses[j].e->getType();
        if (other->isPointerType()) other = other->getPointeeType();
        bool hit = types_.reaches(other, h.type);
        bool otherConst = uses[j].mode == Mode::constRef;
        for (const TypeRules::HiddenRef& g : types_.hiddenRefs(other))
          if (types_.reaches(g.type, h.type) || types_.reaches(h.type, g.type)) {
            hit = true;
            otherConst = otherConst && g.isConst;
          }
        if (hit && !(h.isConst && otherConst)) {
          // s.m(s.own): själva vägarna överlappar, det är det verkliga aliaset.
          std::optional<Path> pi = pathOfUse(uses[i]);
          std::optional<Path> pj = pathOfUse(uses[j]);
          auto direct = [](const std::optional<Path>& p) {
            return p && std::ranges::none_of(p->fields, [](const FieldDecl* f) { return f->getType()->isReferenceType(); });
          };
          if (direct(pi) && direct(pj) && pi->overlaps(*pj) &&
              (uses[i].mode == Mode::mutRef || uses[j].mode == Mode::mutRef))
            return "operands '" + pi->text + "' and '" + pj->text + "' of the call to " + callee +
                   " may be the same object and one is changed";
          return "argument '" + text(uses[j]) + "' may refer to the same object as " + ref;
        }
      }
    }
  }
  // Ett argument genom en kontextreferens (`m.game_.x`) ligger i ett okänt
  // T-objekt: det kan vara (en del av) varje annat argument som når T.
  // Två vägar genom samma referensfält jämförs som vanliga vägar.
  for (std::size_t i = 0; i < uses.size(); ++i) {
    if (uses[i].mode == Mode::value || uses[i].e == nullptr || temporary(uses[i])) continue;
    std::optional<Path> p = pathOfUse(uses[i]);
    if (!p) continue;
    for (std::size_t k = 0; k < p->fields.size(); ++k) {
      const FieldDecl* f = p->fields[k];
      if (!f->getType()->isReferenceType()) continue;
      QualType target = f->getType()->getPointeeType();
      bool refConst = target.isConstQualified();
      for (std::size_t j = 0; j < uses.size(); ++j) {
        if (j == i || uses[j].mode == Mode::value || uses[j].e == nullptr || temporary(uses[j])) continue;
        std::optional<Path> q = pathOfUse(uses[j]);
        if (q && q->root == p->root && q->fields.size() > k &&
            std::equal(p->fields.begin(), p->fields.begin() + k + 1, q->fields.begin()))
          continue;  // samma referens: vägarna avgör
        QualType other = uses[j].e->getType();
        if (other->isPointerType()) other = other->getPointeeType();
        // Ligger argumentet j i T-objektet? En väg från *this, en lokal
        // variabel eller en värdeparameter genom värdefält ligger bara i
        // objekt av typerna längs vägen; från en referensparameter även i
        // det parametern ligger i.
        bool inside = types_.reaches(target, other);
        if (q && !q->open) {
          bool known = true;
          inside = false;
          for (const FieldDecl* g : q->fields) {
            if (g->getType()->isReferenceType()) known = false;
            else if (types_.reaches(target, g->getType()) && TypeRules::typeKey(g->getType()) == TypeRules::typeKey(target))
              inside = true;
          }
          if (const auto* root = dyn_cast_or_null<ParmVarDecl>(q->root); root && root->getType()->isReferenceType())
            inside = inside || types_.reaches(target, root->getType());
          if (!known) inside = types_.reaches(target, other);
        }
        bool hit = types_.reaches(other, target) || inside;
        bool otherConst = uses[j].mode == Mode::constRef;
        for (const TypeRules::HiddenRef& g : types_.hiddenRefs(other))
          if (types_.reaches(g.type, target) || types_.reaches(target, g.type)) {
            hit = true;
            otherConst = otherConst && g.isConst;
          }
        bool mineConst = uses[i].mode == Mode::constRef || refConst;
        if (hit && !(mineConst && otherConst))
          return "arguments '" + p->text + "' (through reference field '" +
                 recordName(*cast<CXXRecordDecl>(f->getParent())) + "::" + f->getNameAsString() +
                 "') and '" + (q ? q->text : std::string("argument")) + "' may refer to the same object";
      }
    }
  }
  return std::nullopt;
}

// PORK_POST(R r, c): r har funktionens returtyp (ingen parameter för void),
// c är ett rent uttryck över r, parametrarna och *this.
Reason Checker::postReason(const FunctionDecl& fd, const Postcondition& post) {
  // The C++ form: the lambda's parameter and captures.
  const LambdaExpr& le = *post.lambda;
  const CXXMethodDecl* op = le.getCallOperator();
  if (op->getDescribedFunctionTemplate() != nullptr) return std::string("PORK_POST result must have a type, not auto");
  QualType ret = fd.getReturnType();
  std::string want = ret->isVoidType() ? "void" : types_.typeName(ret);
  if (ret->isVoidType() ? op->getNumParams() != 0
                        : op->getNumParams() != 1 ||
                              (ret->isLValueReferenceType() &&
                               (!op->getParamDecl(0)->getType()->isLValueReferenceType() ||
                                (ret.getNonReferenceType().isConstQualified() &&
                                 !op->getParamDecl(0)->getType().getNonReferenceType().isConstQualified()))) ||
                              !fd.getASTContext().hasSameUnqualifiedType(
                                  op->getParamDecl(0)->getType().getNonReferenceType(), ret.getNonReferenceType()))
    return "PORK_POST result must have the return type " + want;
  for (const LambdaCapture& c : le.captures())
    if (!c.capturesThis() && !(c.capturesVariable() && isa<ParmVarDecl>(c.getCapturedVar())))
      return std::string("PORK_POST can only refer to the result, the parameters and *this");
  const Expr* cond = post.condition;
  if (cond == nullptr) return std::string("unsupported PORK_POST");
  // SLV-51: PORK_OLD i eftervillkoret; inte i en konstruktor (inget objekt
  // vid ingången) eller en destruktor.
  postFunction_ = &fd;
  postResult_ = post.result;
  markReadAccessors(cond);
  Reason r = expr(cond);
  postFunction_ = nullptr;
  postResult_ = nullptr;
  return r;
}

// PORK_OLD(e): ett heltal, bool eller enum, ett rent uttryck över
// parametrarna och *this, bara i PORK_POST och inte nästlat.
Reason Checker::oldReason(const Expr* value) {
  if (postFunction_ == nullptr) return std::string("PORK_OLD outside PORK_POST");
  if (isa<CXXConstructorDecl>(postFunction_) || isa<CXXDestructorDecl>(postFunction_))
    return std::string("PORK_OLD in a constructor or destructor");
  if (inOld_) return std::string("PORK_OLD inside PORK_OLD");
  if (!value->getType()->isIntegralOrEnumerationType())
    return std::string("PORK_OLD needs an integer, bool or enum value");
  if (postResult_ != nullptr && mentions(value, postResult_))
    return std::string("PORK_OLD of the result");
  inOld_ = true;
  markRead(value);  // STN-144: binds till const T& i pork::old, en läsning (v[0] är en accessor)
  Reason r = expr(value);
  inOld_ = false;
  return r;
}

bool Checker::mentions(const Stmt* s, const ValueDecl* d) {
  if (s == nullptr) return false;
  if (const auto* dr = dyn_cast<DeclRefExpr>(s); dr != nullptr && dr->getDecl() == d) return true;
  for (const Stmt* c : s->children())
    if (mentions(c, d)) return true;
  return false;
}

// --- Iteratorlån ----------------------------------------------------------
// STN-39: `it + n`, `it += n` på en std-behållares iterator som är en
// pekare (std::array): som för en iteratorklass. Annars pekararitmetik.
// [support.initlist.range]: std::begin(il) and std::end(il) (and cbegin,
// cend) give a `const E*` without the iterator typedef: an iterator of il
// all the same.
static bool initializerListIterator(const Expr* e) {
  const auto* call = dyn_cast<CallExpr>(e->IgnoreParenImpCasts());
  const FunctionDecl* f = call != nullptr ? call->getDirectCallee() : nullptr;
  if (f == nullptr || isa<CXXMethodDecl>(f) || f->getIdentifier() == nullptr || !library::inStdNamespace(*f) ||
      call->getNumArgs() != 1 || !call->getType()->isPointerType())
    return false;
  llvm::StringRef name = f->getName();
  if (name != "begin" && name != "end" && name != "cbegin" && name != "cend") return false;
  const CXXRecordDecl* rd = call->getArg(0)->getType().getNonReferenceType()->getAsCXXRecordDecl();
  return rd != nullptr && rd->getQualifiedNameAsString() == "std::initializer_list";
}

bool Checker::iteratorStep(const Expr* pointer, const Expr* offset) const {
  // std::ranges::cend(a) of a std::array has the type const_sentinel<...>,
  // an alias of the pointer, no iterator typedef: a place in the array as
  // a.cend() is ([range.access.cend]).
  return (isStdIteratorPointer(pointer->getType()) || initializerListIterator(pointer) ||
          (library::rangesAccess(pointer->IgnoreParenImpCasts()) &&
           array_positions::stdArrayPlace(pointer->IgnoreParenImpCasts(), const_cast<ASTContext&>(types_.context())))) &&
         offset->getType()->isIntegerType();
}

bool Checker::inSystemHeader(const FunctionDecl& fd) {
  return pork::library::systemDeclaration(fd);
}

// --- Lambdor ---------------------------------------------------------------
// Fångster: lokala variabler av värdetyp, med referens eller som kopia.
// Inte this, init-fångster, lokala referenser/lån eller andra lambdor.
Reason Checker::captures(const LambdaExpr& le, CaptureUse use) {
  // STN-40: an explicit object parameter (`[](this auto self, int n)`) makes
  // the call operator a non-const member function without being mutable:
  // say which it is.
  // STN-218: allowed when nothing is captured by reference: the closure is
  // then a value (its captures are copies of values), and self is a
  // parameter like any other, by value or a reference to the closure.
  const bool explicitObject = le.getCallOperator()->isExplicitObjectMemberFunction();
  if (explicitObject) {
    for (const LambdaCapture& c : le.captures())
      if (!c.capturesVariable() || c.getCaptureKind() != LCK_ByCopy)
        return std::string("lambda with an explicit object parameter that captures by reference (STN-218)");
    // Through a non-const reference to the closure the body may change the
    // copies it captured: state between calls, as in a mutable lambda.
    QualType self = le.getCallOperator()->getParamDecl(0)->getType();
    if (le.capture_size() != 0 && self->isReferenceType() && !self.getNonReferenceType().isConstQualified())
      return std::string("lambda with captures and an explicit object parameter that is a non-const reference "
                         "(state between calls, STN-218)");
  }
  if (mutableLambda(le) && !explicitObject) {
    // STN-40: a sequential generator may keep state in its own copies.
    // Even a copy of a view would let it write outside the closure.
    if (use != CaptureUse::generator || le.capture_size() == 0) return std::string("mutable lambda (state between calls)");
    for (const LambdaCapture& c : le.captures())
      if (!c.capturesVariable() || c.getCaptureKind() != LCK_ByCopy ||
          types_.borrows(c.getCapturedVar()->getType().getNonReferenceType()))
        return std::string("mutable lambda (state between calls)");
  }
  for (const LambdaCapture& c : le.captures()) {
    if (c.capturesThis() && c.getCaptureKind() == LCK_StarThis) {
      const auto* md = dyn_cast<CXXMethodDecl>(le.getLambdaClass()->getDeclContext());
      QualType self = md != nullptr ? md->getFunctionObjectParameterType() : QualType();
      if (self.isNull()) return std::string("lambda captures '*this'");
      if (auto w = types_.whyNotValue(self)) return "lambda captures '*this' of type " + types_.typeName(self) + *w;
      continue;
    }
    // STN-266: the predicate of a wait reads fields of *this under the
    // lock the wait holds again; LockRegions checks the rest of its form.
    if (c.capturesThis() && c.getCaptureKind() == LCK_This &&
        conditions::waitOf(le, const_cast<ASTContext&>(types_.context())) != nullptr)
      continue;
    if (c.capturesThis()) return std::string("lambda captures 'this'");
    if (!c.capturesVariable()) return std::string("unsupported lambda capture");
    const auto* vd = dyn_cast<VarDecl>(c.getCapturedVar());
    if (vd == nullptr) return std::string("unsupported lambda capture");
    // STN-219: `[x = expr]` declares a copy the closure owns, initialized
    // where the lambda is made (capture_inits below): a capture by copy of
    // a value. `[&r = v]` names a place with a new name: not followed.
    if (vd->isInitCapture()) {
      if (c.getCaptureKind() != LCK_ByCopy || vd->getType()->isReferenceType())
        return "lambda init capture by reference '" + vd->getNameAsString() + "' (STN-219)";
      if (auto w = types_.whyNotValue(vd->getType()))
        return "lambda init capture '" + vd->getNameAsString() + "' of type " + types_.typeName(vd->getType()) + *w;
      if (types_.borrows(vd->getType()))
        return "lambda init capture '" + vd->getNameAsString() + "' of type " + types_.typeName(vd->getType()) +
               ", which borrows (STN-219)";
      continue;
    }
    std::string name = vd->getNameAsString();
    if (unassigned_.contains(vd) && !aliasCaptures_.contains({&le, vd}))
      return "local variable '" + name + "' without initializer is captured by a lambda";
    // STN-146: en kopia av en lokal referens läser målet när lambdan skapas
    // (lånemodellen ser läsningen i capture_inits); lambdan håller ett värde.
    if (lambdas_.contains(vd) || (refTargets_.contains(vd) && c.getCaptureKind() != LCK_ByCopy))
      return "lambda captures local reference '" + name + "'";
    // STN-40: a local reference captured by reference: the closure borrows
    // what it refers to, which the loan model follows (a change of v while
    // the lambda that captures `int& r = v[0]` is used later is rejected
    // there). The body is checked on its own and does not know where r
    // points, so nothing else it captures by reference may hold that place
    // (`[&] { v.push_back(1); return r; }`).
    if (auto it = refs_.find(vd); it != refs_.end() && c.getCaptureKind() != LCK_ByCopy)
      for (const LambdaCapture& o : le.captures()) {
        if (!o.capturesVariable() || o.getCaptureKind() == LCK_ByCopy) continue;
        const auto* ov = dyn_cast<VarDecl>(o.getCapturedVar());
        if (ov == nullptr || ov == vd) continue;
        const Decl* root = ov;
        if (auto oi = refs_.find(ov); oi != refs_.end()) root = oi->second.root;
        if (root == it->second.root)
          return "lambda captures local reference '" + name + "' and '" + ov->getNameAsString() +
                 "' by reference, which may hold what '" + name + "' refers to (STN-40)";
      }
    // STN-153: lambdakroppen granskas för sig och vet inte att vyn bara får läsas.
    if (readViews_.contains(vd) && c.getCaptureKind() != LCK_ByCopy)
      return "lambda captures '" + name + "', a view read through a const object, by reference";
    // STN-147: the temporary cannot outlive this call. Only borrow
    // parameters already admitted at the enclosing function boundary.
    QualType t = vd->getType().getNonReferenceType();
    if (use == CaptureUse::immediate && c.getCaptureKind() == LCK_ByRef) {
      const auto* param = dyn_cast<ParmVarDecl>(vd);
      QualType declared = vd->getType();
      if (param && (types_.isPortReference(declared) ||
                    (declared->isLValueReferenceType() && t->isConstantArrayType()) ||
                    (!declared->isReferenceType() && types_.initializerListElement(t))) &&
          !types_.paramReason(*param))
        continue;
    }
    if (auto w = types_.whyNotValue(t))
      return "lambda captures '" + name + "' of type " + types_.typeName(vd->getType()) + *w;
  }
  // STN-72: fångster som kopia kopieras in i closure-objektet.
  // STN-219: an init capture's initializer is an expression evaluated
  // where the lambda is made (a std::move empties its source there).
  auto init = le.capture_init_begin();
  for (const LambdaCapture& c : le.captures()) {
    const Expr* i = init != le.capture_init_end() ? *init : nullptr;
    ++init;
    if (i == nullptr) continue;
    if (initCapture(c)) {
      if (auto r = expr(i)) return r;
    } else if (auto r = copiedBy(i)) {
      return r;
    }
  }
  return std::nullopt;
}

bool Checker::initCapture(const LambdaCapture& c) {
  if (!c.capturesVariable()) return false;
  const auto* vd = dyn_cast<VarDecl>(c.getCapturedVar());
  return vd != nullptr && vd->isInitCapture();
}

// En kopia som inte syns som ett uttryck i koden (loopvariabel, fångst):
// konstruktorns användarkod registreras (STN-72, STN-67).
Reason Checker::copiedBy(const Expr* init) {
  const auto* ce = init ? dyn_cast<CXXConstructExpr>(init->IgnoreImplicit()) : nullptr;
  if (ce == nullptr || ce->getConstructor()->isTrivial()) return std::nullopt;
  // Standardargumenten utvärderas här, i den dolda konstruktionen
  // (`for (Reading item : samples)`, `[sample]` med `Sample(const Sample&,
  // unsigned bias = offset)`, STN-30).
  for (const Expr* a : ce->arguments())
    if (const auto* d = dyn_cast<CXXDefaultArgExpr>(a))
      if (auto r = expr(d->getExpr())) return r;
  return recordUserCode(*ce->getConstructor());
}

// STN-225: le's body is accepted and writes nothing it captures (STN-154's
// written set): a call of it only reads through its captures.
// The reason a returned lambda of the right shape is not read-only.
std::string Checker::writtenCapture(const LambdaExpr& le) {
  const LambdaBody& body = lambdaBody(*le.getCallOperator());
  if (body.reason) return "in the lambda: " + *body.reason;
  std::string name = body.written.empty() ? std::string("?") : (*body.written.begin())->getNameAsString();
  return "returns a lambda that writes '" + name +
         "', captured by reference: a returned lambda may only read what it captures (STN-225)";
}

bool Checker::readOnlyLambda(const LambdaExpr& le) {
  const CXXMethodDecl* op = le.getCallOperator();
  if (op == nullptr) return false;
  const LambdaBody& body = lambdaBody(*op);
  return !body.reason && body.written.empty();
}

// STN-225: le is the operand of a return statement of the function it is
// written in (not of a lambda in it), and its closure may be returned.
bool Checker::returnedLambda(const LambdaExpr& le, bool readOnly) {
  const FunctionDecl* fd = moveFunction_;
  if (fd == nullptr || !types_.returnedClosure(*le.getLambdaClass(), fd) || (readOnly && !readOnlyLambda(le)))
    return false;
  if (le.getLambdaClass()->getDeclContext() != fd) return false;
  ASTContext& ctx = const_cast<ASTContext&>(types_.context());
  const Stmt* s = &le;
  for (;;) {
    DynTypedNodeList ps = ctx.getParents(*s);
    if (ps.size() != 1) return false;
    if (const auto* r = ps[0].get<ReturnStmt>()) return r != nullptr;
    const auto* up = ps[0].get<Expr>();
    if (up == nullptr) return false;
    if (const auto* ce = dyn_cast<CXXConstructExpr>(up);
        ce != nullptr && !(ce->getNumArgs() == 1 && ce->getConstructor()->isCopyOrMoveConstructor()))
      return false;
    if (!isa<ImplicitCastExpr, MaterializeTemporaryExpr, CXXBindTemporaryExpr, CXXConstructExpr, ExprWithCleanups,
             ParenExpr>(up))
      return false;
    s = up;
  }
}

// STN-226: conv converts le, written in the function, to the
// std::function the function returns, in a return statement; le reads what
// it captures by reference (returnedClosure).
bool Checker::returnedFunction(const Expr* conv, const LambdaExpr& le, bool readOnly) {
  const FunctionDecl* fd = moveFunction_;
  if (conv == nullptr || fd == nullptr || !TypeRules::stdFunction(fd->getReturnType())) return false;
  if (le.getLambdaClass()->getDeclContext() != fd || !types_.returnedClosure(*le.getLambdaClass(), fd) ||
      (readOnly && !readOnlyLambda(le)))
    return false;
  ASTContext& ctx = const_cast<ASTContext&>(types_.context());
  const Stmt* s = conv;
  for (;;) {
    DynTypedNodeList ps = ctx.getParents(*s);
    if (ps.size() != 1) return false;
    if (ps[0].get<ReturnStmt>() != nullptr) return true;
    const auto* up = ps[0].get<Expr>();
    if (up == nullptr) return false;
    if (const auto* ce = dyn_cast<CXXConstructExpr>(up);
        ce != nullptr && !(ce->getNumArgs() == 1 && ce->getConstructor()->isCopyOrMoveConstructor()))
      return false;
    if (!isa<ImplicitCastExpr, MaterializeTemporaryExpr, CXXBindTemporaryExpr, CXXConstructExpr, ExprWithCleanups,
             ParenExpr>(up))
      return false;
    s = up;
  }
}

// STN-225: e (a call, or its temporary) gives the closure that the local
// being initialized holds (Checker::localVariables).
bool Checker::closureFromCall(const Expr* e) const {
  if (initializing_ == nullptr || !returnedClosures_.contains(initializing_)) return false;
  const CXXRecordDecl* rd = e->getType().getNonReferenceType()->getAsCXXRecordDecl();
  return rd != nullptr && rd->isLambda() &&
         types_.context().hasSameType(e->getType().getNonReferenceType().getUnqualifiedType(),
                                      initializing_->getType().getUnqualifiedType());
}

Reason Checker::lambdaVariable(const VarDecl& vd) {
  const Expr* init = vd.getInit() ? vd.getInit()->IgnoreImplicit() : nullptr;
  const auto* le = dyn_cast_or_null<LambdaExpr>(init);
  if (le == nullptr) {
    if (const auto* ce = dyn_cast_or_null<CXXConstructExpr>(init); ce != nullptr && ce->getNumArgs() == 1)
      if (const VarDecl* f = lambdaVar(ce->getArg(0)))
        return "lambda '" + f->getNameAsString() + "' can only be called";
    return "local variable '" + vd.getNameAsString() + "' of lambda type must be initialized with a lambda";
  }
  if (auto r = captures(*le)) return r;
  lambdas_[&vd] = le;
  return std::nullopt;
}

// Objektet i `[...] { ... }(args)`: lambdauttrycket som temporär.
const LambdaExpr* Checker::immediateLambda(const Expr* e) {
  e = e->IgnoreImplicit();
  if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(e)) e = m->getSubExpr()->IgnoreImplicit();
  return dyn_cast<LambdaExpr>(e->IgnoreParens());
}

const VarDecl* Checker::lambdaVar(const Expr* e) const {
  const auto* dr = dyn_cast<DeclRefExpr>(e->IgnoreParenImpCasts());
  const auto* vd = dr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
  return vd != nullptr && lambdas_.contains(vd) ? vd : nullptr;
}

// Kroppen granskas en gång per instans av operator(), som en egen funktion.
const Checker::LambdaBody& Checker::lambdaBody(const CXXMethodDecl& op) {
  const LambdaBody& b = checkLambdaBody(op);
  callees_.insert(b.callees.begin(), b.callees.end());
  return b;
}

const Checker::LambdaBody& Checker::checkLambdaBody(const CXXMethodDecl& op) {
  if (auto it = lambdaBodies_->find(&op); it != lambdaBodies_->end()) return it->second;
  // a lambda that reaches its own operator() again (a generic lambda
  // applied to itself, `self(self, k)`) is recursion through a parameter:
  // rejected, not followed.
  if (activeLambdas_->count(&op) != 0) {
    // STN-218: through its explicit object parameter a lambda calls itself
    // as a function calls itself: the body being checked decides.
    static const LambdaBody self{};
    if (op.isExplicitObjectMemberFunction()) return self;
    static const LambdaBody recursive{Reason{"lambda calls itself through a parameter"}, {}, {}};
    return recursive;
  }
  struct Active {
    std::set<const CXXMethodDecl*>& set;
    const CXXMethodDecl* op;
    ~Active() { set.erase(op); }
  } active{*activeLambdas_, &op};
  activeLambdas_->insert(&op);
  LambdaBody out;
  QualType ret = op.getReturnType();
  // STN-40: `[](const auto& x) -> const auto& { return x; }`: en
  // const-referens till en värdetyp, som en funktions (refReturnSource).
  bool refReturn = ret->isLValueReferenceType() && ret->getPointeeType().isConstQualified() &&
                   !types_.whyNotValue(ret->getPointeeType().getUnqualifiedType());
  if (!ret->isVoidType() && !refReturn)
    if (auto w = types_.whyNotValue(ret)) out.reason = "lambda returns " + types_.typeName(ret) + *w;
  for (const ParmVarDecl* p : op.parameters())
    if (!out.reason) out.reason = types_.paramReason(*p);
  if (!out.reason) {
    Checker inner(types_, out.callees, out.written);
    inner.recordEffects(effects_);
    inner.activeLambdas_ = activeLambdas_;
    inner.lambdaBodies_ = lambdaBodies_;  // lambdas returning lambdas, checked once
    if (refReturn) inner.allowRefReturn();
    inner.setLambdaOperator(op);
    // STN-191: the positions in the body's own arrays, as for a function.
    inner.allowArrayPositions(arrayPositions(
        op.getBody(), op.getASTContext(),
        [this](const FunctionDecl& f, unsigned i, unsigned j) { return types_.libraryInterval(f, i, j); }));
    out.reason = inner.body(op.getBody());
  }
  return lambdaBodies_->emplace(&op, std::move(out)).first->second;
}

// STN-79: en lambda direkt som argument till en std-funktion. Den kopieras
// dit och anropas där: inga referensfångster, och varje instans av
// operator() granskas som lambdakropp.
// std::for_each(b, e, f) returnerar f: ett resultat av closure-typ från en
// std-funktion som fick lambdan som argument (som granskas i callWith).
// Värdet kastas eller avvisas där det binds (lambdaVariable).
bool Checker::returnsLambdaArgument(const Expr* e) {
  const auto* call = dyn_cast<CallExpr>(e->IgnoreImplicit());
  const CXXRecordDecl* rd = e->getType()->getAsCXXRecordDecl();
  // std::ranges::for_each returns {last, f} (in_fun_result): the
  // lambda argument and a position in the range. Its value is discarded
  // or rejected where it is bound (the result is no value type).
  if (const auto* sp = dyn_cast_or_null<ClassTemplateSpecializationDecl>(rd);
      sp != nullptr && sp->getSpecializedTemplate()->getQualifiedNameAsString() == "std::ranges::in_fun_result" &&
      sp->getTemplateArgs().size() == 2 && sp->getTemplateArgs()[1].getKind() == TemplateArgument::Type) {
    rd = sp->getTemplateArgs()[1].getAsType()->getAsCXXRecordDecl();
    // STN-201: the same for a std::function argument, which the std
    // function calls before it returns (callArgument has checked that).
    if (rd != nullptr && stdFunctionClass(rd) != nullptr && call != nullptr && call->getDirectCallee() != nullptr &&
        inSystemHeader(*call->getDirectCallee()))
      for (const Expr* a : call->arguments())
        if (a->getType().getNonReferenceType()->getAsCXXRecordDecl() == rd) return true;
  }
  if (call == nullptr || rd == nullptr || !rd->isLambda() || call->getDirectCallee() == nullptr ||
      !inSystemHeader(*call->getDirectCallee()))
    return false;
  for (const Expr* a : call->arguments())
    if (a->getType()->getAsCXXRecordDecl() == rd) return true;  // lambdan själv eller en kopia av en lokal
  return false;
}

// STN-79, STN-203: std::for_each returns its function argument. With the
// name of a function or a local function pointer as that argument, the
// result is the same pointer; it is allowed only where it is discarded.
bool Checker::returnsFunctionArgument(const Expr* e) const {
  const auto* call = dyn_cast<CallExpr>(e->IgnoreImplicit());
  if (call == nullptr || !e->getType()->isFunctionPointerType() || call->getDirectCallee() == nullptr ||
      !inSystemHeader(*call->getDirectCallee()) || !discardedCall(call))
    return false;
  for (const Expr* a : call->arguments())
    if ((functionName(a) != nullptr || pointerValueOf(a) != nullptr) &&
        a->getType().getCanonicalType() == e->getType().getCanonicalType())
      return true;
  return false;
}

const LambdaExpr* Checker::lambdaArgument(const Expr* e) {
  for (;;) {
    e = e->IgnoreParenImpCasts();
    if (const auto* w = dyn_cast<ExprWithCleanups>(e)) e = w->getSubExpr();
    else if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(e)) e = m->getSubExpr();
    else if (const auto* b = dyn_cast<CXXBindTemporaryExpr>(e)) e = b->getSubExpr();
    else if (const auto* ce = dyn_cast<CXXConstructExpr>(e); ce != nullptr && ce->getNumArgs() == 1 &&
                                                             ce->getType()->getAsCXXRecordDecl() != nullptr &&
                                                             ce->getType()->getAsCXXRecordDecl()->isLambda())
      e = ce->getArg(0);
    else
      break;
  }
  return dyn_cast<LambdaExpr>(e);
}

// STN-79: only a std function that summaries/std.txt marks (`calls`) calls
// the lambda before it returns, in the calling thread and one call at a
// time. Never an overload with an execution policy (std::execution::par runs
// the lambda in several threads at once), except std::execution::seq
// (sequencedPolicy), and never without summaries.
bool Checker::executionPolicy(QualType t) {
  const CXXRecordDecl* rd = t.getNonReferenceType()->getAsCXXRecordDecl();
  if (rd == nullptr) return false;
  std::string q = rd->getQualifiedNameAsString();
  return q.find("execution::") != std::string::npos && rd->getName().ends_with("_policy");
}

// STN-79, [algorithms.parallel.exec]: under std::execution::seq every
// element access function is invoked in the calling thread, and the
// invocations are not interleaved, as without a policy. Not unseq: its
// invocations may be interleaved in the calling thread. libstdc++ declares
// the type in __pstl::execution::v1, and std::execution names it with a
// using-declaration.
bool Checker::sequencedPolicy(QualType t) {
  const CXXRecordDecl* rd = t.getNonReferenceType()->getAsCXXRecordDecl();
  return rd != nullptr && executionPolicy(t) && rd->getName() == "sequenced_policy";
}

// STN-204: std::for_each, std::for_each_n, std::transform or std::count_if
// whose first
// parameter is an execution policy: it calls its function from several
// threads at once ([algorithms.parallel.exec]), each call on its own
// element. lambdaArguments and callArgument check the rest of the rule.
// Also the ordering algorithms (parallelOrdering) under a policy other than
// seq, whose comparison reads two elements.
bool Checker::parallelAlgorithm(const FunctionDecl& callee) {
  if (callee.getNumParams() == 0 || !executionPolicy(callee.getParamDecl(0)->getType())) return false;
  std::string n = trustName(callee);
  // seq: an ordering algorithm runs as without a policy (STN-79).
  return n == "std::for_each" || n == "std::for_each_n" || n == "std::transform" || n == "std::count_if" ||
         (parallelOrdering(n) && !sequencedPolicy(callee.getParamDecl(0)->getType()));
}

// STN-204: the algorithms with an execution policy whose function is a
// comparison of elements (summaries/std.txt has their policy forms).
bool Checker::parallelOrdering(const std::string& name) {
  return name == "std::merge" || name == "std::inplace_merge" || name == "std::is_heap" ||
         name == "std::is_heap_until";
}

// STN-204: every range of a parallel algorithm holds elements that are
// objects of their own, of a value type that borrows nothing (or a
// std::unique_ptr, which owns its object alone): two calls on two elements
// then reach no object in common. Not std::vector<bool>, whose elements
// share bytes ([container.requirements.dataraces]).
Reason Checker::parallelElements(const CallParts& c, unsigned end) const {
  std::string name = trustName(*c.callee);
  for (unsigned i = 1; i < c.args.size() && i < end; ++i) {
    QualType t = c.args[i]->getType().getNonReferenceType().getCanonicalType();
    if (callable(c.args[i]) || t->isIntegralOrEnumerationType()) continue;
    QualType element;
    if (t->isPointerType()) {
      element = t->getPointeeType();
    } else if (const CXXRecordDecl* rd = t->getAsCXXRecordDecl(); rd != nullptr && rd->hasDefinition()) {
      for (const CXXMethodDecl* m : rd->getDefinition()->methods())
        if (m->getOverloadedOperator() == OO_Star && m->getNumParams() == 0) {
          QualType r = m->getReturnType();
          if (!r->isLValueReferenceType())
            return "calls " + name + " with an execution policy over elements that are not objects of their own (" +
                   types_.typeName(t.getUnqualifiedType()) + "): calls in other threads may write the same bytes (STN-204)";
          element = r.getNonReferenceType();
          break;
        }
    }
    if (element.isNull())
      return "calls " + name + " with an execution policy over a range whose elements pork does not see (STN-204)";
    QualType e = element.getUnqualifiedType();
    const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(e.getCanonicalType()->getAsCXXRecordDecl());
    bool unique = spec != nullptr && spec->getSpecializedTemplate()->getQualifiedNameAsString() == "std::unique_ptr";
    if (types_.borrows(e) || (!unique && !types_.isValueType(e)))
      return "calls " + name + " with an execution policy over elements of type " + types_.typeName(e) +
             ", which may reach an object that another element reaches too (STN-204)";
  }
  return std::nullopt;
}

// STN-204: what the function of a parallel algorithm calls runs in several
// threads at once: std there is checked here, the program's own functions
// transitively where the verdicts are known (Classify, as for a task of
// std::async).
Reason Checker::parallelTask(const CallParts& c, const std::string& shown, const std::map<std::string, Callee>& calls) {
  std::string name = trustName(*c.callee);
  for (const auto& [key, called] : calls) {
    if (key.starts_with(kAsyncPrefix) || key.starts_with(kParallelPrefix) || key.starts_with(kOrderPrefix)) continue;
    bool leaf = !key.starts_with("c:") || called.qualifiedName.starts_with("std::") ||
                called.qualifiedName.starts_with("__gnu_cxx::") || called.qualifiedName.find(' ') != std::string::npos;
    if (leaf) {
      if (auto r = asyncLeafProblem(key, called))
        return "calls " + name + " with " + shown + ", which runs in several threads at once and " + *r + " (STN-204)";
      continue;
    }
    Callee task{shown, "parallel algorithm element function", true, name};
    callees_.emplace(std::string(kParallelPrefix) + key, task);
  }
  return std::nullopt;
}

Reason Checker::callsNow(const FunctionDecl& callee) const {
  std::string name = trustName(callee);
  if (parallelAlgorithm(callee)) return std::nullopt;  // STN-204
  // STN-266: the predicate of a wait runs in the waiting thread, before the
  // wait returns; LockRegions checks the call's form.
  if (const auto* m = dyn_cast<CXXMethodDecl>(&callee);
      m != nullptr && conditions::conditionVariableRecord(m->getParent()) && m->getNameAsString() == "wait")
    return std::nullopt;
  // STN-199: a conversion to std::function; its calls dispatch to this
  // function, so the callable is checked here (lambdaArguments,
  // callArgument).
  if (stdFunctionConversion(callee) != nullptr && types_.trustsFunction(name)) return std::nullopt;
  // STN-169 före STN-79: utan trust-post är skälet att trådar inte stöds.
  // STN-190: the lambda of a std::async call; recordCallee checks the form.
  if (name == "std::async" && currentCall(callee) != nullptr) return std::nullopt;
  // STN-206: the callable of a local std::jthread; jthreadLocal checks the form.
  if (jthreadInit_ != nullptr && isa<CXXConstructorDecl>(callee) &&
      jthreadInit_->getConstructor()->getCanonicalDecl() == callee.getCanonicalDecl())
    return std::nullopt;
  if (threadName(name) && !types_.trustsFunction(name)) return std::string(threadsNotSupported);
  bool policy = callee.getNumParams() > 0 && executionPolicy(callee.getParamDecl(0)->getType()) &&
                !sequencedPolicy(callee.getParamDecl(0)->getType());
  if (!policy && types_.callsNow(name)) return std::nullopt;
  return "lambda argument of '" + name + "', which may call it after it returns or in another thread (STN-79)";
}

// the argument a binds a parameter of callee whose type is the
// closure type itself (F, const F&, F&& deduced from the lambda).
bool Checker::closureParameter(const FunctionDecl& callee, const Expr* a) const {
  const CXXRecordDecl* rd = a->getType().getNonReferenceType()->getAsCXXRecordDecl();
  for (const ParmVarDecl* p : callee.parameters())
    if (p->getType().getNonReferenceType()->getAsCXXRecordDecl() == rd) return rd != nullptr;
  return false;
}

// the functions that compare for a comparator argument from the
// program: a function (name or &name), every call operator of a lambda, or
// the operator() of a class of the program. Standard function objects
// (std::less<>, std::greater<int>) give none.
std::vector<std::pair<const FunctionDecl*, std::string>> Checker::programComparators(const Expr* arg) {
  std::vector<std::pair<const FunctionDecl*, std::string>> out;
  const Expr* e = arg->IgnoreParenImpCasts();
  if (const auto* u = dyn_cast<UnaryOperator>(e); u != nullptr && u->getOpcode() == UO_AddrOf)
    e = u->getSubExpr()->IgnoreParenImpCasts();
  if (const auto* dr = dyn_cast<DeclRefExpr>(e))
    if (const auto* fd = dyn_cast<FunctionDecl>(dr->getDecl())) {
      if (!inSystemHeader(*fd)) out.emplace_back(fd, "'" + fd->getNameAsString() + "'");
      return out;
    }
  return comparatorsOfType(arg->getType());
}

// the ordering operators of the class an ordering call compares, when
// no argument is a comparator of the program: every argument (after a
// niebloid's object) is a default argument, a value or iterator, or one of
// std::less, std::greater (operator>), std::ranges::less and greater,
// std::identity. Nothing when another callable takes part.
std::optional<std::vector<const FunctionDecl*>> Checker::elementOrdering(const CallExpr& call,
                                                                const FunctionDecl& callee) const {
  unsigned first = objectBeforeParameters(call, callee) ? 1 : 0;
  bool greater = false;
  std::vector<const CXXRecordDecl*> elements;
  bool seen = false;
  // A projection through a pointer to a data member (std::ranges::sort(r,
  // {}, &P::k)): the values compared are the member's, not the elements'.
  const MemberPointerType* projection = nullptr;
  for (unsigned i = first; i < call.getNumArgs(); ++i) {
    const Expr* arg = call.getArg(i);
    if (isa<CXXDefaultArgExpr>(arg->IgnoreImplicit())) continue;
    if (const auto* mp = arg->getType().getNonReferenceType()->getAs<MemberPointerType>();
        mp != nullptr && !mp->isMemberFunctionPointer()) {
      projection = mp;
      continue;
    }
    if (callable(arg)) {
      const CXXRecordDecl* rd = arg->getType().getNonReferenceType()->getAsCXXRecordDecl();
      if (rd == nullptr || pork::library::projectDeclaration(*rd)) return std::nullopt;
      std::string n = rd->getQualifiedNameAsString();
      if (n == "std::greater" || n == "std::ranges::greater") greater = true;
      else if (n != "std::less" && n != "std::ranges::less" && n != "std::identity") return std::nullopt;
      continue;
    }
    if (!seen) orderedClasses(arg->getType(), elements), seen = true;
  }
  if (projection != nullptr) {
    elements.clear();
    orderedClasses(projection->getPointeeType(), elements);
  }
  std::vector<const FunctionDecl*> ops;
  for (const CXXRecordDecl* e : elements)
    for (const FunctionDecl* op : userOrdering(e, greater))
      if (std::find(ops.begin(), ops.end(), op) == ops.end()) ops.push_back(op);
  if (ops.empty()) return std::nullopt;
  return ops;
}

// the comparator argument, if one of its comparing functions takes an
// element as a non-const reference: a function, a lambda or a class of the
// program (as programComparators finds them), or a function pointer.
std::optional<std::string> Checker::writingComparator(const Expr* arg) {
  for (const auto& [op, shown] : programComparators(arg))
    if (auto bad = writingParameter(*op)) return shown + " (" + *bad + ")";
  QualType t = arg->getType().getNonReferenceType();
  if (t->isFunctionPointerType() || t->isFunctionReferenceType() || t->isFunctionType()) {
    QualType ft = t->isFunctionType() ? t : t->getPointeeType();
    if (const auto* fp = ft->getAs<FunctionProtoType>())
      for (unsigned i = 0; i < fp->getNumParams(); ++i)
        if (QualType p = fp->getParamType(i); p->isLValueReferenceType() && !p.getNonReferenceType().isConstQualified())
          return "a function pointer (parameter " + std::to_string(i + 1) + " is a non-const reference)";
  }
  return std::nullopt;
}

std::vector<std::pair<const FunctionDecl*, std::string>> Checker::comparatorsOfType(QualType t) {
  std::vector<std::pair<const FunctionDecl*, std::string>> out;
  const CXXRecordDecl* rd = t.getNonReferenceType()->getAsCXXRecordDecl();
  if (rd == nullptr || !rd->hasDefinition() ||
      pork::library::systemDeclaration(*rd))
    return out;
  if (rd->isLambda()) {
    std::string at = "'lambda at line " +
                     std::to_string(rd->getASTContext().getSourceManager().getPresumedLineNumber(rd->getLocation())) +
                     "'";
    if (const FunctionTemplateDecl* t = rd->getDependentLambdaCallOperator()) {
      for (const FunctionDecl* sp : t->specializations()) out.emplace_back(sp, at);
    } else if (const CXXMethodDecl* op = rd->getLambdaCallOperator()) {
      out.emplace_back(op, at);
    }
    return out;
  }
  // inherited, `using` and template call operators too.
  std::vector<const FunctionDecl*> ops;
  callOperators(rd, ops);
  for (const FunctionDecl* m : ops)
    out.emplace_back(m, "'" + cast<CXXRecordDecl>(m->getDeclContext())->getQualifiedNameAsString() + "::operator()'");
  return out;
}

Reason Checker::closureValueArgument(const CallParts& c, const Expr* a) {
  const CXXRecordDecl* cls = a->getType().getNonReferenceType()->getAsCXXRecordDecl();
  if (cls == nullptr || !cls->isLambda() || !inSystemHeader(*c.callee)) return std::nullopt;
  if (!types_.valueClosure(*cls)) return std::string("lambda argument that captures by reference, not a lambda expression");
  if (auto r = callsNow(*c.callee)) return r;
  std::vector<const CXXMethodDecl*> ops;
  if (const FunctionTemplateDecl* t = cls->getDependentLambdaCallOperator()) {
    for (const FunctionDecl* s : t->specializations())
      if (const auto* m = dyn_cast<CXXMethodDecl>(s)) ops.push_back(m);
  } else if (const CXXMethodDecl* m = cls->getLambdaCallOperator()) {
    ops.push_back(m);
  }
  if (ops.empty()) return std::string("lambda argument without an instantiated call operator");
  for (const CXXMethodDecl* op : ops) {
    const LambdaBody& body = lambdaBody(*op);
    if (body.reason) return "in lambda argument: " + *body.reason;
  }
  return std::nullopt;
}

// STN-202: the result of callee is or holds a value of type t (std::for_each
// returns its function, std::ranges::for_each an in_fun_result with it).
bool Checker::returnsCallable(const FunctionDecl& callee, QualType t) const {
  QualType r = callee.getReturnType().getNonReferenceType().getCanonicalType().getUnqualifiedType();
  QualType want = t.getCanonicalType().getUnqualifiedType();
  if (r == want) return true;
  if (const auto* sp = dyn_cast_or_null<ClassTemplateSpecializationDecl>(r->getAsCXXRecordDecl()))
    for (const TemplateArgument& a : sp->getTemplateArgs().asArray())
      if (a.getKind() == TemplateArgument::Type && a.getAsType().getCanonicalType().getUnqualifiedType() == want)
        return true;
  return false;
}

// STN-240, [inplace.vector.modifiers]: try_push_back and try_emplace_back
// of a std::inplace_vector return an optional reference to the new element,
// or none when the vector is full. The result is allowed where it is
// discarded or only tested (has_value(), or its conversion to bool), so it
// never outlives the call and no reference into the vector escapes.
bool Checker::testedTryInsert(const Expr* e) const {
  const auto* call = dyn_cast<CXXMemberCallExpr>(e->IgnoreImplicit());
  const CXXMethodDecl* md = call != nullptr ? call->getMethodDecl() : nullptr;
  if (md == nullptr || md->getIdentifier() == nullptr || !inSystemHeader(*md) ||
      md->getParent()->getQualifiedNameAsString() != "std::inplace_vector" ||
      (md->getName() != "try_push_back" && md->getName() != "try_emplace_back"))
    return false;
  if (discardedCall(call)) return true;
  auto& ctx = const_cast<ASTContext&>(types_.context());
  DynTypedNode node = DynTypedNode::create(*static_cast<const Stmt*>(call));
  for (;;) {
    DynTypedNodeList ps = ctx.getParents(node);
    if (ps.size() != 1) return false;
    const auto* p = ps[0].get<Expr>();
    if (p == nullptr) return false;
    if (const auto* test = dyn_cast<CXXMemberCallExpr>(p)) {
      const CXXMethodDecl* tm = test->getMethodDecl();
      return tm != nullptr && inSystemHeader(*tm) &&
             (isa<CXXConversionDecl>(tm) ? tm->getReturnType()->isBooleanType()
                                          : tm->getIdentifier() != nullptr && tm->getName() == "has_value");
    }
    if (const auto* m = dyn_cast<MemberExpr>(p)) {
      node = ps[0];
      (void)m;
      continue;
    }
    if (!isa<ExprWithCleanups, CXXBindTemporaryExpr, MaterializeTemporaryExpr, ImplicitCastExpr, ParenExpr>(p))
      return false;
    node = ps[0];
  }
}

// A call whose value is discarded: an expression statement, or cast to void.
bool Checker::discardedCall(const Expr* call) const {
  if (call == nullptr) return false;
  auto& ctx = const_cast<ASTContext&>(types_.context());
  DynTypedNode node = DynTypedNode::create(*static_cast<const Stmt*>(call));
  for (;;) {
    DynTypedNodeList ps = ctx.getParents(node);
    if (ps.size() != 1) return false;
    if (ps[0].get<CompoundStmt>() != nullptr) return true;
    const auto* e = ps[0].get<Expr>();
    if (e == nullptr) return false;
    if (const auto* ce = dyn_cast<CastExpr>(e); ce != nullptr && ce->getType()->isVoidType()) return true;
    if (!isa<ExprWithCleanups, CXXBindTemporaryExpr, MaterializeTemporaryExpr, ImplicitCastExpr, ParenExpr>(e))
      return false;
    node = ps[0];
  }
}

// [string.capacity]: s.resize_and_overwrite(n, op) has the precondition
// that op does not throw and does not modify p or count. Stone sees that
// when op is a lambda written in the call whose body has no throw, calls
// only functions that do not throw (noexcept), and writes neither of its
// parameters. That op's result r is at most n is Silver's question.
Reason Checker::overwriteOperation(const CallParts& c) {
  const auto* md = dyn_cast_or_null<CXXMethodDecl>(c.callee);
  if (md == nullptr || md->getIdentifier() == nullptr || md->getName() != "resize_and_overwrite" ||
      !library::inStdNamespace(*md->getParent()) || md->getParent()->getName() != "basic_string" || c.args.size() != 2)
    return std::nullopt;
  const std::string rule = " ([string.capacity]: op shall not throw or modify its parameters)";
  const auto* le = dyn_cast<LambdaExpr>(c.args[1]->IgnoreImplicit());
  if (le == nullptr) return "the operation of resize_and_overwrite is not a lambda written in the call" + rule;
  const CXXMethodDecl* op = le->getCallOperator();
  std::optional<std::string> why;
  std::function<void(const Stmt*)> walk = [&](const Stmt* st) {
    if (st == nullptr || why) return;
    if (isa<CXXThrowExpr>(st)) why = "throws";
    if (isa<CXXNewExpr>(st)) why = "allocates with new";
    auto nothrow = [](const FunctionDecl* f) {
      const auto* t = f != nullptr ? f->getType()->getAs<FunctionProtoType>() : nullptr;
      return t != nullptr && t->isNothrow();
    };
    if (const auto* call = dyn_cast<CallExpr>(st); call != nullptr && !nothrow(call->getDirectCallee()))
      why = "calls a function that may throw";
    if (const auto* ce = dyn_cast<CXXConstructExpr>(st); ce != nullptr && !ce->getConstructor()->isTrivial() &&
                                                         !nothrow(ce->getConstructor()))
      why = "constructs an object whose constructor may throw";
    const Expr* target = nullptr;
    if (const auto* b = dyn_cast<BinaryOperator>(st); b != nullptr && b->isAssignmentOp()) target = b->getLHS();
    if (const auto* u = dyn_cast<UnaryOperator>(st); u != nullptr && u->isIncrementDecrementOp()) target = u->getSubExpr();
    if (const auto* d = target != nullptr ? dyn_cast<DeclRefExpr>(target->IgnoreParenImpCasts()) : nullptr)
      if (const auto* p = dyn_cast<ParmVarDecl>(d->getDecl()); p != nullptr && p->getDeclContext() == op)
        why = "modifies its parameter '" + p->getNameAsString() + "'";
    if (isa<LambdaExpr>(st)) return;
    for (const Stmt* k : st->children()) walk(k);
  };
  walk(op->getBody());
  if (why) return "the operation of resize_and_overwrite " + *why + rule;
  return std::nullopt;
}

Reason Checker::lambdaArguments(const CallParts& c, std::vector<Use>& captured) {
  if (auto r = overwriteOperation(c)) return r;
  // STN-218: a lambda with an explicit object parameter gets itself as the
  // first argument of its call operator: the call, not a lambda handed on.
  const auto* selfCall = dyn_cast_or_null<CXXMethodDecl>(c.callee);
  const bool explicitSelf = selfCall != nullptr && selfCall->getParent()->isLambda() &&
                            selfCall->isExplicitObjectMemberFunction() && !c.args.empty();
  for (const Expr* a : c.args) {
    if (explicitSelf && a == c.args.front()) continue;
    const LambdaExpr* le = lambdaArgument(a);
    bool variable = false;
    // STN-200: a lambda that captures by reference, converted to a
    // temporary std::function for a parameter of the program's own
    // function: a callback. It lives for the call; Classify checks that no
    // function along its way keeps it. Its captures are arguments here.
    bool callback = false;
    if (le == nullptr && !inSystemHeader(*c.callee)) {
      auto [cl, conversion] = callbackLambda(a);
      unsigned i = static_cast<unsigned>(std::find(c.args.begin(), c.args.end(), a) - c.args.begin());
      if (cl != nullptr && types_.borrowingClosure(*cl->getLambdaClass()) && i < c.callee->getNumParams() &&
          callableParameter(*c.callee->getParamDecl(i))) {
        le = cl;
        callback = true;
        callbackConversions_.insert(conversion);
      }
    }
    // STN-202: a local std::function that borrows, to a std::function
    // parameter of the program's own function: as a callback with its lambda.
    if (const VarDecl* f = le == nullptr ? borrowingFunctionArgument(a) : nullptr;
        f != nullptr && functionLocals_.contains(f)) {
      unsigned i = static_cast<unsigned>(std::find(c.args.begin(), c.args.end(), a) - c.args.begin());
      // a std function that calls it before it returns (STN-201) borrows
      // it for the call, as a callback; one that moves it on does not.
      if (parallelAlgorithm(*c.callee))
        return "calls " + trustName(*c.callee) + " with an execution policy and std::function '" +
               f->getNameAsString() + "': only a lambda or the name of a function (STN-204)";
      bool toStd = inSystemHeader(*c.callee) && !callsNow(*c.callee) &&
                   stdFunctionClass(c.callee->getDeclContext()) == nullptr;
      // std::for_each gives it back ([alg.foreach]): kept, a copy would
      // borrow past the call, and its calls dispatch. Only when the result
      // is discarded.
      if (toStd && returnsCallable(*c.callee, f->getType()) && !discardedCall(c.call))
        return "std::function '" + f->getNameAsString() + "' that captures by reference is given back by '" +
               trustName(*c.callee) + "', and the result is kept (STN-202)";
      if (!toStd && (inSystemHeader(*c.callee) || i >= c.callee->getNumParams() ||
                     !callableParameter(*c.callee->getParamDecl(i))))
        return "std::function '" + f->getNameAsString() +
               "' that captures by reference can only be called, tested or given to a std::function parameter "
               "of the program's own function (STN-202)";
      le = lambdas_.at(f);
      callback = true;
    }
    if (le == nullptr) {
      // En lokal lambda (lambdaVariable har granskat fångsterna), kopierad hit.
      const auto* ce = dyn_cast<CXXConstructExpr>(a->IgnoreImplicit());
      if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(a->IgnoreImplicit()))
        ce = dyn_cast<CXXConstructExpr>(m->getSubExpr()->IgnoreImplicit());
      const VarDecl* f = ce != nullptr && ce->getNumArgs() == 1 ? lambdaVar(ce->getArg(0)) : nullptr;
      if (f == nullptr) {
        // another value of closure type (`C{}`, a call that returns a
        // lambda, a parameter): to a std function, which may call it, its
        // body is checked like a lambda argument's. The value itself is
        // checked as an expression.
        if (parallelAlgorithm(*c.callee) && callable(a) && functionName(a) == nullptr)
          return "calls " + trustName(*c.callee) +
                 " with an execution policy and a function object: only a lambda or the name of a function (STN-204)";
        if (auto r = closureValueArgument(c, a)) return r;
        continue;
      }
      le = lambdas_.at(f);
      variable = true;
    }
    // a value closure is an ordinary value argument; its body is
    // checked where the callee calls it.
    if (!inSystemHeader(*c.callee) && !variable && types_.valueClosure(*le->getLambdaClass())) continue;
    // a closure that borrows, to a parameter of its own type in a
    // user function: it cannot escape there (borrowingClosure), so the call
    // runs it now, as for a std algorithm.
    if (!inSystemHeader(*c.callee)) {
      if (!callback && (variable || !types_.borrowingClosure(*le->getLambdaClass()) || !closureParameter(*c.callee, a)))
        return std::string("lambda as an argument of a user function");
    } else if (auto r = callsNow(*c.callee)) {
      return r;
    }
    // STN-199: a std::function keeps its copy of the closure after the
    // call; only copies of values, and a call operator that changes none.
    if (inSystemHeader(*c.callee) && stdFunctionConversion(*c.callee) != nullptr &&
        !types_.valueClosure(*le->getLambdaClass()) &&
        !(callbackConversions_.contains(c.call) && types_.borrowingClosure(*le->getLambdaClass())) &&
        !(!variable && returnedFunction(c.call, *le))) {
      if (!variable && returnedFunction(c.call, *le, false)) return writtenCapture(*le);
      // a mutable lambda has a reason of its own: its state would change
      // through the std::function's const call operator.
      if (mutableLambda(*le))
        return std::string("mutable lambda converted to std::function: its state would change through a const "
                           "call operator (STN-199)");
      return std::string("lambda converted to std::function that captures by reference, captures this or a type "
                         "that is not a value type: the std::function keeps it (STN-199)");
    }
    if (!variable) {
      // Only a literal generator passed last to the three-argument
      // algorithm. Policy overloads and ranges objects keep their rules.
      bool generator = false;
      if (mutableLambda(*le) && a == c.args.back() && c.args.size() == 3 &&
          inSystemHeader(*c.callee) && library::inStdNamespace(*c.callee)) {
        const auto name = trustName(*c.callee);
        generator = name == "std::generate" || name == "std::generate_n";
      }
      if (auto r = captures(*le, generator ? CaptureUse::generator : CaptureUse::ordinary)) return r;
    }
    std::vector<const CXXMethodDecl*> ops;
    const CXXRecordDecl* cls = le->getLambdaClass();
    if (const FunctionTemplateDecl* t = cls->getDependentLambdaCallOperator()) {
      for (const FunctionDecl* s : t->specializations())
        if (const auto* m = dyn_cast<CXXMethodDecl>(s)) ops.push_back(m);
    } else if (const CXXMethodDecl* m = cls->getLambdaCallOperator()) {
      ops.push_back(m);
    }
    if (ops.empty()) return std::string("lambda argument without an instantiated call operator");
    std::set<const VarDecl*> written;
    for (const CXXMethodDecl* op : ops) {
      const LambdaBody& body = lambdaBody(*op);
      if (body.reason) return "in lambda argument: " + *body.reason;
      written.insert(body.written.begin(), body.written.end());
    }
    // STN-204: the calls run in several threads at once; each may write
    // only its own element and its own locals.
    if (parallelAlgorithm(*c.callee)) {
      std::string name = trustName(*c.callee);
      std::string shown = "'lambda at line " +
                          std::to_string(cls->getASTContext().getSourceManager().getPresumedLineNumber(cls->getLocation())) +
                          "'";
      // std::execution::seq runs the calls in the calling thread; STN-204
      // checks it as the other policies all the same, and says so.
      // std::execution::unseq interleaves them in the calling thread.
      std::string policy;
      if (!c.args.empty())
        if (const CXXRecordDecl* p = c.args[0]->getType().getNonReferenceType()->getAsCXXRecordDecl())
          policy = p->getName().str();
      const std::string others = policy == "sequenced_policy" ? "the calls, which STN-204 checks under seq as under par,"
                                 : policy == "unsequenced_policy" ? "the calls, interleaved in the calling thread,"
                                                                  : "the calls in other threads";
      if (mutableLambda(*le))
        return "calls " + name + " with an execution policy and a mutable lambda: " + others +
               " may share its state (STN-204)";
      for (const LambdaCapture& cap : le->captures()) {
        if (cap.capturesThis())
          return "calls " + name + " with an execution policy and a lambda that captures this (STN-204)";
        if (cap.capturesVariable() && cap.getCaptureKind() == LCK_ByRef &&
            written.contains(llvm::cast<VarDecl>(cap.getCapturedVar())))
          return "calls " + name + " with an execution policy and a lambda that writes '" +
                 cap.getCapturedVar()->getNameAsString() +
                 "', captured by reference: " + others + " write it too (STN-204)";
      }
      if (auto r = parallelElements(c)) return r;
      for (const CXXMethodDecl* op : ops)
        if (auto r = parallelTask(c, shown, lambdaBody(*op).callees)) return r;
    }
    // Referensfångster räknas som argument till anropet, som i lambdaCall:
    // const& om kroppen bara läser dem. STN-154: en skriven fångst är ett
    // T&-argument, om den är en lokal eller värdeparameter (inte en
    // referens eller static) som inget annat argument nämner.
    for (const LambdaCapture& cap : le->captures()) {
      if (cap.getCaptureKind() != LCK_ByRef) continue;
      const auto* vd = llvm::cast<VarDecl>(cap.getCapturedVar());
      bool write = written.contains(vd);
      if (write) {
        bool own = vd->hasLocalStorage() && !vd->getType()->isReferenceType() && !refs_.contains(vd);
        for (const Expr* other : c.args)
          if (other != a && mentions(other, vd)) own = false;
        if (c.object != nullptr && mentions(c.object, vd)) own = false;
        if (!own) return "lambda argument writes '" + vd->getNameAsString() + "', captured by reference";
      }
      captured.push_back({nullptr, write ? Mode::mutRef : Mode::constRef, Path{vd, {}, vd->getNameAsString()}});
    }
    lambdaArgs_.insert(a);
  }
  return std::nullopt;
}

// Ett lambdaanrop: argumenten som vanligt, fångster med referens som extra
// argument (T& om kroppen skriver till dem, annars const T&).
Reason Checker::lambdaCall(const CXXMethodDecl& op, const LambdaExpr& le, const std::vector<const Expr*>& args,
                  bool effectHere, const std::string& what) {
  const LambdaBody& body = lambdaBody(op);
  if (body.reason) return "in " + what + ": " + *body.reason;
  std::vector<Use> uses;
  const unsigned shift = op.isExplicitObjectMemberFunction() ? 1 : 0;  // STN-218: self
  for (unsigned i = 0; i < args.size(); ++i) uses.push_back({args[i], paramMode(op, i + shift)});
  for (const Use& u : uses) {
    if (u.mode == Mode::mutRef) markWrite(u.e);
    else markRead(u.e);
  }
  if (auto r = this->args(args)) return r;
  for (const LambdaCapture& c : le.captures()) {
    if (c.getCaptureKind() != LCK_ByRef) continue;
    const auto* vd = llvm::cast<VarDecl>(c.getCapturedVar());
    uses.push_back({nullptr, body.written.contains(vd) ? Mode::mutRef : Mode::constRef,
                    Path{vd, {}, vd->getNameAsString()}});
    // Undantaget (STN-17): lambdan initierar vd (localInitialization), ingen bindning före värdet.
    if (aliasCaptures_.contains({&le, vd})) aliasUses_.insert(vd);
  }
  Reason r = checkUses(uses, effectHere, what);
  aliasUses_.clear();
  return r;
}

// STN-40: std::visit(Overloaded{l1, l2, ...}, v). Which lambda overload
// resolution picks for an alternative is not worked out here: every call
// operator of every lambda (every instance of a generic one) is taken as a
// call with the variant, which covers the one that is picked. The lambdas
// capture nothing by reference and return no reference, so the call reaches
// nothing but the variant and its result is a value.
Reason Checker::visitOverloadSet(const CallExpr& c, const std::vector<const LambdaExpr*>& lambdas,
                                 bool effectHere) {
  const Expr* variant = c.getArg(1);
  const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(
      variant->getType().getNonReferenceType()->getAsCXXRecordDecl());
  if (spec == nullptr || spec->getSpecializedTemplate()->getQualifiedNameAsString() != "std::variant")
    return std::string("std::visit over a non-variant");
  for (const LambdaExpr* le : lambdas) {
    if (auto r = captures(*le)) return r;
    for (const LambdaCapture& cap : le->captures())
      if (cap.getCaptureKind() == LCK_ByRef)
        return std::string("lambda in an overload set for std::visit captures by reference");
    std::vector<const CXXMethodDecl*> ops;
    const CXXMethodDecl* op = le->getCallOperator();
    if (const FunctionTemplateDecl* ft = op->getDescribedFunctionTemplate()) {
      // An instance without a body was only declared in overload resolution:
      // one that is called (picked for an alternative) is instantiated.
      for (const FunctionDecl* s : ft->specializations())
        if (s->isDefined()) ops.push_back(llvm::cast<CXXMethodDecl>(s));
    } else {
      ops.push_back(op);
    }
    for (const CXXMethodDecl* o : ops) {
      if (o->getReturnType()->isReferenceType() || o->getReturnType()->isPointerType())
        return "lambda in an overload set for std::visit returns " + types_.typeName(o->getReturnType());
      if (o->getNumParams() != 1) return std::string("lambda in an overload set for std::visit takes more than one argument");
      if (auto r = lambdaCall(*o, *le, {variant}, effectHere, "lambda in std::visit")) return r;
    }
  }
  return std::nullopt;
}

// std::visit(f, v): ett lambdaanrop per alternativ i v.
Reason Checker::visit(const CallExpr& c, bool effectHere) {
  if (auto r = recordCallee(*c.getDirectCallee())) return r;
  if (c.getNumArgs() < 2) return std::string("std::visit without a variant");
  const Expr* visitor = c.getArg(0)->IgnoreImplicit();
  if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(visitor)) visitor = m->getSubExpr()->IgnoreImplicit();
  const LambdaExpr* le = dyn_cast<LambdaExpr>(visitor);
  std::string what = "lambda in std::visit";
  if (le != nullptr) {
    if (auto r = captures(*le)) return r;
  } else if (const VarDecl* f = lambdaVar(visitor)) {
    le = lambdas_.at(f);
    what = "lambda '" + f->getNameAsString() + "'";
  } else if (std::optional<std::vector<const LambdaExpr*>> set = overloadSetOfLambdas(visitor)) {
    if (c.getNumArgs() != 2) return std::string("std::visit of an overload set with more than one variant");
    return visitOverloadSet(c, *set, effectHere);
  } else {
    return std::string("std::visit needs a lambda or an overload set of lambdas");
  }
  // [variant.visit]: f is called with the held alternative of each variant,
  // for one of the combinations: each combination is a call.
  std::vector<const Expr*> variants;
  std::vector<std::vector<QualType>> alts;
  std::vector<std::size_t> counts;
  for (unsigned i = 1; i < c.getNumArgs(); ++i) {
    const Expr* variant = c.getArg(i);
    const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(
        variant->getType().getNonReferenceType()->getAsCXXRecordDecl());
    if (spec == nullptr || spec->getSpecializedTemplate()->getQualifiedNameAsString() != "std::variant")
      return std::string("std::visit over a non-variant");
    variants.push_back(variant);
    alts.push_back(variantAlternatives(*spec));
    counts.push_back(alts.back().size());
  }
  std::vector<std::vector<std::size_t>> combos = visitCombinations(counts, 64);
  if (combos.empty()) return std::string("std::visit over more than 64 combinations of alternatives");
  for (const std::vector<std::size_t>& combo : combos) {
    std::vector<QualType> types;
    for (std::size_t i = 0; i < combo.size(); ++i) types.push_back(alts[i][combo[i]]);
    const CXXMethodDecl* op = variants.size() == 1 ? callOperatorFor(*le, types[0]) : callOperatorForAll(*le, types);
    if (op == nullptr) {
      std::string names;
      for (QualType t : types) names += (names.empty() ? "" : ", ") + types_.typeName(t);
      return "no lambda call operator for " + names;
    }
    if (auto r = lambdaCall(*op, *le, variants, effectHere, what)) return r;
  }
  return std::nullopt;
}

}  // namespace pork::localcheck
