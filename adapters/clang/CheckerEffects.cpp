// Checker's rules for effects and their order, declarations, bindings.
#include "ArrayData.hpp"
#include "ConditionalOutput.hpp"
#include "TemporaryFileOutput.hpp"
#include "LibraryOrigin.hpp"
#include "Checker.hpp"
#include "FunctionPointer.hpp"
#include "LocalMatches.hpp"
#include "LocalTime.hpp"
#include "StaticExtrema.hpp"
#include "Lookup.hpp"

#include <clang/AST/DynamicRecursiveASTVisitor.h>

#include <limits>

using namespace clang;

namespace pork::localcheck {

Reason Checker::exprStmt(const Expr* e) {
  if (e == nullptr) return std::nullopt;
  // A call as a statement is the expression being checked (currentCall).
  CurrentExpr current(currentExpr_, e);
  e = e->IgnoreParens();
  if (const auto* w = dyn_cast<ExprWithCleanups>(e)) e = w->getSubExpr()->IgnoreParens();
  if (auto chain = outputChain(e)) return outputStatement(*chain);
  std::vector<const Expr*> args;
  if (const auto* file = temporaryFileOutput(e, &args)) {
    OutputChain chain{"std::ofstream", {}, file};
    for (auto it = args.rbegin(); it != args.rend(); ++it) chain.steps.push_back({*it, nullptr});
    return outputStatement(chain);
  }
  // STN-170: check the condition once and each possible output separately.
  if (const auto* c = dyn_cast<ConditionalOperator>(e); c && conditionalOutput(*c)) {
    if (auto r = condition(c->getCond())) return r;
    if (auto r = exprStmt(c->getTrueExpr())) return r;
    return exprStmt(c->getFalseExpr());
  }
  if (auto r = formatStateCall(e)) return *r;
  if (auto in = inputExpr(e)) return inputStatement(*in);  // STN-171
  if (const auto* c = dyn_cast<CallExpr>(e); c != nullptr && memsetFunction(*c) != nullptr) return memsetStmt(*c);
  if (const auto* c = dyn_cast<CallExpr>(e); c != nullptr && memcpyFunction(*c) != nullptr) return memcpyStmt(*c);
  // STN-273: a vector store as a statement.
  if (const auto* c = dyn_cast<CallExpr>(e); c != nullptr && c->getStmtClass() == Stmt::CallExprClass &&
                                             intrinsicCall(*c, types_.context()))
    if (auto mem = memoryIntrinsic(c->getDirectCallee()->getName()); mem && mem->store)
      return vectorAccess(*c, *mem, true);
  if (const auto* b = dyn_cast<BinaryOperator>(e)) {
    if (b->getOpcode() == BO_Comma)  // sekvenserad: varje led är en "sats"
      return all(exprStmt(b->getLHS()), exprStmt(b->getRHS()));
    // STN-39: p += n och p -= n är pekararitmetik, som p + n.
    if (b->isCompoundAssignmentOp() && !positions_.steps.contains(b) && b->getLHS()->getType()->isPointerType() &&
        !iteratorStep(b->getLHS(), b->getRHS()) &&
        !(b->getOpcode() == BO_AddAssign && viewFieldStep(b->getLHS(), b->getRHS(), true)))
      return "pointer arithmetic or ordering: " + b->getOpcodeStr().str();
    // STN-203: `p = f;` to a local function pointer: f is one of its
    // targets, a callee since the declaration (functionPointerLocal).
    if (b->getOpcode() == BO_Assign)
      if (const auto* d = dyn_cast<DeclRefExpr>(b->getLHS()->IgnoreParens()))
        if (const auto* v = dyn_cast<VarDecl>(d->getDecl()); v != nullptr && functionPointers_.contains(v))
          return std::nullopt;
    if (b->isAssignmentOp()) return assignment(b->getLHS(), b->getRHS());
  }
  if (const auto* u = dyn_cast<UnaryOperator>(e); u != nullptr && u->isIncrementDecrementOp()) {
    if (u->getSubExpr()->getType()->isPointerType() &&  // STN-39: ++p är pekararitmetik
        !isStdIteratorPointer(u->getSubExpr()->getType()) && !positions_.steps.contains(u))
      return std::string("pointer arithmetic or ordering: ") + (u->isIncrementOp() ? "++" : "--") +
             (localPointerFromArray(u->getSubExpr()) ? kArrayFormsHint : "");
    if (auto r = written(u->getSubExpr())) return r;
    noteWrites(u->getSubExpr());
    return std::nullopt;
  }
  if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(e); oc != nullptr && pathCallAssign(oc))
    return pathCallAssignment(oc->getArg(0), oc->getArg(1));
  if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(e); oc != nullptr && isMemberwiseAssign(oc)) {
    // STN-68: en implicit tilldelning kan ersätta ägda värden (behållare).
    if (!oc->getDirectCallee()->isTrivial())
      if (auto r = recordUserCode(*oc->getDirectCallee())) return r;
    return assignment(oc->getArg(0), oc->getArg(1));
  }
  if (auto [el, x] = bitWrite(e); el != nullptr) return assignment(el, x);  // v[i] = b på vector<bool>
  if (const auto* c = dyn_cast<ExplicitCastExpr>(e); c != nullptr && c->getCastKind() == CK_ToVoid)
    return exprStmt(c->getSubExpr());  // (void)f(x): som f(x)
  // Ett anrop vars kastade resultat bara bär lån (en iterator, ett
  // pair<iterator, bool>): resultatet dör i satsen. Anropet granskas som
  // vanligt; dess låneeffekter kontrolleras av lånemodellen.
  if (const auto* call = dyn_cast<CallExpr>(e->IgnoreImplicit());
      call != nullptr && !types_.isValueType(call->getType()) && types_.isLoanValue(call->getType())) {
    auto parts = callParts(call);
    if (!parts) return parts.error();
    // STN-21: the accessors among its arguments, as in effectAllowed.
    std::vector<const Expr*> access = oneEffectCall(e).access;
    for (const Expr* a : access) effectGranted_.insert(a);
    Reason r = callWith(*parts, true);
    for (const Expr* a : access) effectGranted_.erase(a);
    return r;
  }
  return effectAllowed(e);
}

// STN-76, STN-10: `x.get() = "a"`, `first(v) += s` with a std class type:
// the assignment is a call of std's operator= (or op=) on the result of a
// call that is a path (a member function returning `T&` into *this, a
// function returning `T&` into its only writable reference parameter).
bool Checker::pathCallAssign(const CXXOperatorCallExpr* oc) const {
  if (!oc->isAssignmentOp() || oc->getNumArgs() != 2 || oc->getDirectCallee() == nullptr ||
      pork::library::projectDeclaration(*oc->getDirectCallee()))
    return false;
  const auto* call = dyn_cast<CallExpr>(stripNoOp(oc->getArg(0)));
  const FunctionDecl* f = call != nullptr ? call->getDirectCallee() : nullptr;
  return f != nullptr && (returnsMemberRefChecked(*f) || !returnsParamsRefChecked(*f).empty());
}

// STN-10: a call of a function whose result is one of several writable
// reference arguments (`pick(a, b, c)`), each of them a path: those paths.
// The same for a local reference bound to such a call (`r`, and a field of
// it, `r.x`: each whole target).
std::vector<Path> Checker::pathsOfCall(const Expr* e) const {
  const Expr* base = stripNoOp(e);
  while (const auto* m = dyn_cast<MemberExpr>(base)) {
    if (m->isArrow() || !isa<FieldDecl>(m->getMemberDecl())) break;
    base = stripNoOp(m->getBase());
  }
  if (const auto* dr = dyn_cast<DeclRefExpr>(base))
    if (const auto* vd = dyn_cast<VarDecl>(dr->getDecl()))
      if (auto it = refTargets_.find(vd); it != refTargets_.end()) {
        std::vector<Path> out = it->second;
        for (Path& p : out) p.text = vd->getNameAsString();
        return out;
      }
  const auto* call = dyn_cast<CallExpr>(stripNoOp(e));
  if (call == nullptr || call->getDirectCallee() == nullptr || isa<CXXMemberCallExpr>(call)) return {};
  std::vector<unsigned> all = returnsParamsRefChecked(*call->getDirectCallee());
  if (all.size() < 2) return {};
  std::vector<Path> out;
  for (unsigned i : all) {
    std::optional<Path> p = i < call->getNumArgs() ? pathOf(call->getArg(i)) : std::nullopt;
    if (!p) return {};
    out.push_back(*p);
  }
  return out;
}

// A local reference that refers to (a part of) root, through any of its targets.
bool Checker::refersInto(const VarDecl* vd, const Decl* root) const {
  if (auto it = refTargets_.find(vd); it != refTargets_.end()) {
    for (const Path& p : it->second)
      if (p.root == root) return true;
    return false;
  }
  auto it = refs_.find(vd);
  return it != refs_.end() && it->second.root == root;
}

// The target of a write through lhs: its path, or each of the paths of
// pathsOfCall; otherwise unknown.
void Checker::noteWrites(const Expr* lhs) const {
  if (std::optional<Path> target = pathOf(lhs)) {
    noteWrite(*target);
    return;
  }
  std::vector<Path> all = pathsOfCall(lhs);
  for (const Path& p : all) noteWrite(p);
  if (all.empty()) noteUnknownWrite();
}

// As the built-in assignment (`written`, then the right side as a
// statement of its own). The right side is bound to a reference that
// operator= reads after the call on the left has run, which may change or
// end what it refers to (an element of a vector that grows): a glvalue
// there shall be a string literal or a local variable of const type, not a
// reference (the call cannot change it, and it outlives the statement); a
// new value (a temporary, a number) is always fine.
Reason Checker::pathCallAssignment(const Expr* lhs, const Expr* rhs) {
  if (auto r = written(lhs)) return r;
  noteWrites(lhs);
  const Expr* value = rhs->IgnoreParenImpCasts();
  if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(value)) value = m->getSubExpr()->IgnoreParenImpCasts();
  if (value->isGLValue() && !isa<StringLiteral>(value)) {
    const auto* d = dyn_cast<DeclRefExpr>(value);
    const auto* v = d != nullptr ? dyn_cast<VarDecl>(d->getDecl()) : nullptr;
    if (v == nullptr || !v->hasLocalStorage() || v->getType()->isReferenceType() ||
        !v->getType().isConstQualified())
      return "side effect inside expression: the right side of an assignment through " + callName(stripNoOp(lhs)) +
             " may refer to what the call changes (copy it to a local const variable first)";
  }
  markRead(rhs);
  return effectAllowed(rhs);
}

// `lhs = rhs` (även op=): rhs får vara ett anrop med sidoeffekt, men dess
// T&-argument får inte överlappa tilldelningsmålet.
Reason Checker::assignment(const Expr* lhs, const Expr* rhs) {
  // a local polymorphic value is assigned only from its own class.
  if (const CXXRecordDecl* cls = lhs->getType()->getAsCXXRecordDecl();
      cls != nullptr && cls->hasDefinition() && cls->isPolymorphic() && ownPolymorphic(lhs))
    if (auto r = polymorphicSource(*cls, rhs)) return r;
  // STN-123: tilldelning är en kopia; målet är aldrig const.
  if (types_.writableView(lhs->getType()) && !readView(lhs))
    if (std::optional<QualType> t = constView(rhs))
      return "copy of a const " + types_.typeName(*t) +
             " gives write access (its const is shallow; only reads are allowed)";
  if (auto r = written(lhs)) return r;
  noteWrites(lhs);
  markRead(rhs);  // a = v[i] för structar: rhs binds till const T&, ingen lvalue->rvalue
  Reason r = effectAllowed(rhs);
  return r;
}

// Vänsterledet i en tilldelning (eller operand till ++): genom en accessor
// är det en skrivning till behållaren, som då måste vara en väg.
Reason Checker::written(const Expr* lhs) {
  // STN-76: s[1] = 9 med en egen int& operator[]: anropet får ändra s (som
  // ändå skrivs), och målet är hela s.
  if (const auto* call = dyn_cast<CallExpr>(stripNoOp(lhs)); call != nullptr && call->getDirectCallee() != nullptr &&
                                                              returnsMemberRefChecked(*call->getDirectCallee())) {
    if (auto r = effectAllowed(lhs)) return r;
    if (!pathOf(lhs)) return "assignment through a method needs a variable or field as object";
    return std::nullopt;
  }
  // STN-10: first(v) = 9 with `int& first(std::vector<int>& v)`: the call
  // may change v (which is written anyway), and the target is all of v.
  if (const auto* call = dyn_cast<CallExpr>(stripNoOp(lhs)); call != nullptr && call->getDirectCallee() != nullptr &&
                                                              returnsParamRefChecked(*call->getDirectCallee())) {
    if (auto r = effectAllowed(lhs)) return r;
    if (!pathOf(lhs)) return "assignment through a function needs a variable or field as argument";
    return std::nullopt;
  }
  // STN-10: pick(a, b, c) = 9 with `int& pick(int& a, int& b, bool c)`: the
  // result is one of the arguments, so each of them is written.
  if (const auto* call = dyn_cast<CallExpr>(stripNoOp(lhs)); call != nullptr && call->getDirectCallee() != nullptr &&
                                                              !isa<CXXMemberCallExpr>(call) &&
                                                              returnsParamsRefChecked(*call->getDirectCallee()).size() > 1) {
    if (auto r = effectAllowed(lhs)) return r;
    if (pathsOfCall(lhs).empty()) return "assignment through a function needs a variable or field as argument";
    return std::nullopt;
  }
  // STN-133: m[k] = v, ++m[w], m[k].f = v: insättningen och skrivningen
  // ändrar båda m, som ska vara en väg. Nyckeln granskas som argument.
  if (const CallExpr* ins = insertingRoot(lhs)) effectGranted_.insert(ins);
  if (accessorRoot(lhs) != nullptr) {
    markWrite(lhs);
    if (auto r = expr(lhs)) return r;
    if (!pathOf(lhs)) return "assignment through an accessor needs a variable or field as object";
    return std::nullopt;
  }
  return expr(lhs);
}

// Anropet m[k] längst in i m[k], m[k].f, m[k][i] (fält och accessorer,
// inte ->), annars nullptr.
const CallExpr* Checker::insertingRoot(const Expr* e) const {
  e = stripNoOp(e);
  while (true) {
    if (const auto* m = dyn_cast<MemberExpr>(e)) {
      if (m->isArrow() || !isa<FieldDecl>(m->getMemberDecl())) return nullptr;
      e = stripNoOp(m->getBase());
      continue;
    }
    if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(e);
        oc != nullptr && oc->getOperator() == OO_Arrow)
      return nullptr;
    if (const Expr* object = accessorObject(e)) {
      e = stripNoOp(object);
      continue;
    }
    break;
  }
  const auto* call = dyn_cast<CallExpr>(e);
  if (call == nullptr || call->getDirectCallee() == nullptr || !types_.libraryInsertingAccessor(*call->getDirectCallee()))
    return nullptr;
  return call;
}

// Som effectAllowed, men i `c ? a : b` gäller det varje gren för sig: bara en
// av dem körs, efter villkoret (STN-76: `return c ? x : v[0];`).
Reason Checker::effectAllowedInBranches(const Expr* e) {
  const Expr* inner = stripNoOp(e);
  if (const auto* w = dyn_cast<ExprWithCleanups>(inner)) inner = stripNoOp(w->getSubExpr());
  if (const auto* c = dyn_cast<ConditionalOperator>(inner)) {
    if (auto r = expr(c->getCond())) return r;
    if (auto r = effectAllowedInBranches(c->getTrueExpr())) return r;
    return effectAllowedInBranches(c->getFalseExpr());
  }
  return effectAllowed(e);
}

// the outermost simple assignment of e (=) to a number, bool or
// enumerator, through parentheses, the read of its value and conversions
// between numbers; otherwise nullptr.
const BinaryOperator* Checker::valueAssignment(const Expr* e) {
  if (e == nullptr) return nullptr;
  for (;;) {
    if (const auto* p = dyn_cast<ParenExpr>(e)) e = p->getSubExpr();
    else if (const auto* w = dyn_cast<ExprWithCleanups>(e)) e = w->getSubExpr();
    else if (const auto* ic = dyn_cast<ImplicitCastExpr>(e);
             ic != nullptr && (ic->getCastKind() == CK_LValueToRValue || ic->getCastKind() == CK_NoOp ||
                               (ic->getType()->isArithmeticType() && ic->getSubExpr()->isPRValue() &&
                                ic->getSubExpr()->getType()->isArithmeticType())))
      e = ic->getSubExpr();
    else break;
  }
  const auto* b = dyn_cast<BinaryOperator>(e);
  if (b == nullptr || b->getOpcode() != BO_Assign) return nullptr;  // simple = only
  QualType t = b->getLHS()->getType();
  if (!t->isArithmeticType() && !t->isEnumeralType()) return nullptr;
  return b;
}

// the outermost &&, ||, ?: or comma of e, through parentheses and
// conversions between scalar values, when the operator gives a scalar
// prvalue; otherwise nullptr.
const Expr* Checker::sequencedTop(const Expr* e) {
  if (e == nullptr) return nullptr;
  for (;;) {
    if (const auto* p = dyn_cast<ParenExpr>(e)) e = p->getSubExpr();
    else if (const auto* w = dyn_cast<ExprWithCleanups>(e)) e = w->getSubExpr();
    else if (const auto* ic = dyn_cast<ImplicitCastExpr>(e);
             ic != nullptr && ic->getSubExpr()->isPRValue() && ic->getType()->isArithmeticType() &&
             ic->getSubExpr()->getType()->isArithmeticType())
      e = ic->getSubExpr();
    else break;
  }
  if (!e->isPRValue() || !e->getType()->isArithmeticType()) return nullptr;
  if (const auto* b = dyn_cast<BinaryOperator>(e); b != nullptr && (b->isLogicalOp() || b->getOpcode() == BO_Comma))
    return b;
  if (isa<ConditionalOperator>(e)) return e;
  return nullptr;
}

// Granska e där den yttersta noden (genom genomskinliga omslag som
// implicita casts och temporärer) får vara ett anrop med sidoeffekt.
// assignValue: an assignment whose value is used may be the outermost
// node (not in a condition: `if ((a = b))` stays rejected).
Reason Checker::effectAllowed(const Expr* e, bool assignValue) {
  // STN-220: a throw-expression as a branch of ?: throws as a statement.
  if (const auto* te = e == nullptr ? nullptr : dyn_cast<CXXThrowExpr>(e->IgnoreParens())) return throwStmt(*te);
  // STN-21: &&, ||, ?: and the comma operator sequence their
  // operands ([expr.log.and], [expr.log.or], [expr.cond], [expr.comma]):
  // each operand is evaluated, side effects included, before the next one
  // starts. At the outermost node of a scalar value each operand is
  // therefore a place of its own for one call with a side effect.
  // STN-20: `a = b = 0;`, `return n = 3;`: an assignment of a number
  // whose value is used where a call with a side effect may stand. The
  // right operand is sequenced before the left and before the store
  // ([expr.ass]/1), and the value is the left operand after the store: as
  // the statement `a = b;` followed by a read of a.
  if (const auto* a = assignValue ? valueAssignment(e) : nullptr) {
    if (auto r = assignment(a->getLHS(), a->getRHS())) return r;
    markRead(a->getLHS());
    return std::nullopt;
  }
  if (const Expr* seq = sequencedTop(e)) {
    if (const auto* c = dyn_cast<ConditionalOperator>(seq)) {
      if (auto r = effectAllowed(c->getCond(), false)) return r;
      if (auto r = effectAllowed(c->getTrueExpr(), assignValue)) return r;
      return effectAllowed(c->getFalseExpr(), assignValue);
    }
    const auto* b = cast<BinaryOperator>(seq);
    bool logical = b->isLogicalOp();
    if (auto r = effectAllowed(b->getLHS(), assignValue && !logical)) return r;
    return effectAllowed(b->getRHS(), assignValue && !logical);
  }
  // STN-21: ett enda anrop med sidoeffekt någon annanstans i det
  // fullständiga uttrycket får den rätt som yttersta noden har. Övriga anrop
  // granskas som förut (utan rätten), så ett andra anrop med sidoeffekt
  // underkänns där. Annars: skälet, som meddelandet får med sig.
  std::string savedWhy = std::move(oneCallWhy_);
  oneCallWhy_.clear();
  const Expr* granted = nullptr;
  std::vector<const Expr*> access;
  if (e != nullptr) {
    OneCall one = oneEffectCall(e);
    if (one.call != nullptr) effectGranted_.insert(granted = one.call);
    else oneCallWhy_ = std::move(one.why);
    access = std::move(one.access);
    for (const Expr* a : access) effectGranted_.insert(a);
  }
  effectOk_ = true;
  Reason r = expr(e);
  effectOk_ = false;
  if (granted != nullptr) effectGranted_.erase(granted);
  for (const Expr* a : access) effectGranted_.erase(a);
  oneCallWhy_ = std::move(savedWhy);
  return r;
}

// STN-21: kan anropet ändra något eller nå en port? Syntaktiskt och
// försiktigt: en icke-const eller virtuell metod, en parameter T&, T&& eller
// pekare till icke-const, variadiskt, eller ingen känd funktion.
bool Checker::mayHaveEffect(const FunctionDecl* fd) const {
  if (fd == nullptr || fd->isVariadic()) return true;
  if (const auto* md = dyn_cast<CXXMethodDecl>(fd); md != nullptr && objectMember(md) &&
                                                     (!md->isConst() || md->isVirtual()))
    return true;
  // STN-199: a call of a std::function is const but runs whatever was
  // converted to it, as a virtual call does.
  if (const auto* md = dyn_cast<CXXMethodDecl>(fd); md != nullptr && stdFunctionCall(*md)) return true;
  for (const ParmVarDecl* p : fd->parameters()) {
    QualType t = p->getType();
    if (t->isRValueReferenceType()) return true;
    if (t->isLValueReferenceType() && !t.getNonReferenceType().isConstQualified()) return true;
    if (t->isPointerType() && !t->getPointeeType().isConstQualified()) return true;
  }
  // STN-109: a parameter of the program's function taken by value that gives
  // write access to what it borrows (std::span<int>, an iterator, a class
  // with an `int&` or `int*` field), when the body may write through it.
  return !pork::library::systemDeclaration(*fd) && writesThroughByValue(*fd);
}

namespace {
// Whether the lvalue or value e is only read where it is used: its value
// read, an element or field read through it, a comparison, a size or a
// test, or its own copy stepped or reassigned (`++it`, `it = b`). Anything
// else (an assignment through it, a non-const call, a copy handed on) may
// write what it gives access to.
bool onlyRead(ASTContext& ctx, const Expr* e, int depth) {
  if (depth > 12) return false;
  auto parents = ctx.getParents(*e);
  if (parents.size() != 1) return false;
  // `for (int x : s)`: the range of a range-for whose variable is a copy or
  // a const reference.
  if (const auto* range = parents[0].get<VarDecl>()) {
    auto dp = ctx.getParents(*range);
    const auto* ds = dp.size() == 1 ? dp[0].get<DeclStmt>() : nullptr;
    auto fp = ds != nullptr ? ctx.getParents(*ds) : DynTypedNodeList(DynTypedNode());
    const auto* loop = ds != nullptr && fp.size() == 1 ? fp[0].get<CXXForRangeStmt>() : nullptr;
    if (loop == nullptr || loop->getRangeStmt() != ds) return false;
    QualType v = loop->getLoopVariable()->getType();
    return !v->isReferenceType() || v.getNonReferenceType().isConstQualified();
  }
  const Stmt* p = parents[0].get<Stmt>();
  if (p == nullptr) return false;
  if (const auto* ic = dyn_cast<ImplicitCastExpr>(p)) {
    switch (ic->getCastKind()) {
      case CK_LValueToRValue:
        return !ic->getType()->isRecordType() && !ic->getType()->isPointerType() ? true
                                                                                   : onlyRead(ctx, ic, depth + 1);
      case CK_PointerToBoolean: case CK_IntegralCast: case CK_IntegralToBoolean: case CK_FloatingCast:
      case CK_IntegralToFloating: case CK_FloatingToIntegral:
        return true;
      case CK_NoOp: case CK_ArrayToPointerDecay: case CK_UncheckedDerivedToBase: case CK_DerivedToBase:
        return onlyRead(ctx, ic, depth + 1);
      default:
        return false;
    }
  }
  if (isa<ParenExpr>(p)) return onlyRead(ctx, cast<Expr>(p), depth + 1);
  if (const auto* m = dyn_cast<MemberExpr>(p)) {
    if (!isa<FieldDecl>(m->getMemberDecl())) {
      // A member call on it: a const one whose result is only read.
      const auto* md = dyn_cast<CXXMethodDecl>(m->getMemberDecl());
      auto cp = ctx.getParents(*m);
      const auto* call = cp.size() == 1 ? cp[0].get<CXXMemberCallExpr>() : nullptr;
      if (md == nullptr || call == nullptr || !md->isConst()) return false;
      QualType r = call->getType();
      if (!call->isGLValue() && !r->isPointerType() && !r->isRecordType()) return true;
      return onlyRead(ctx, call, depth + 1);
    }
    return onlyRead(ctx, m, depth + 1);
  }
  // a[k]: the element through a, or k as an index.
  if (const auto* a = dyn_cast<ArraySubscriptExpr>(p))
    return a->getBase()->IgnoreParenImpCasts() == e->IgnoreParenImpCasts() ? onlyRead(ctx, a, depth + 1) : true;
  if (const auto* u = dyn_cast<UnaryOperator>(p)) {
    if (u->getOpcode() == UO_Deref) return onlyRead(ctx, u, depth + 1);
    return u->getOpcode() == UO_LNot;
  }
  if (const auto* b = dyn_cast<BinaryOperator>(p)) {
    if (b->isComparisonOp() || b->isLogicalOp()) return true;
    if (b->isAdditiveOp()) return !b->getType()->isPointerType() || onlyRead(ctx, b, depth + 1);
    return b->isAssignmentOp() ? b->getLHS()->IgnoreParens() == e && !e->getType()->isRecordType() &&
                                     isa<DeclRefExpr>(e->IgnoreParenImpCasts())
                               : b->isMultiplicativeOp() || b->isBitwiseOp() || b->isShiftOp();
  }
  if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(p)) {
    const auto* md = dyn_cast_or_null<CXXMethodDecl>(oc->getDirectCallee());
    bool object = oc->getNumArgs() > 0 && oc->getArg(0)->IgnoreParenImpCasts() == e->IgnoreParenImpCasts();
    switch (oc->getOperator()) {
      case OO_EqualEqual: case OO_ExclaimEqual: case OO_Less: case OO_Greater: case OO_LessEqual:
      case OO_GreaterEqual: case OO_Spaceship:
        return true;
      case OO_PlusPlus: case OO_MinusMinus: case OO_PlusEqual: case OO_MinusEqual: case OO_Equal:
        // Its own copy, when it is a variable: what it points to is not written.
        return object && isa<DeclRefExpr>(e->IgnoreParenImpCasts());
      case OO_Subscript: case OO_Star: case OO_Arrow:
        if (!object || md == nullptr || !md->isConst()) return false;
        if (!oc->isGLValue() && !oc->getType()->isPointerType()) return true;
        return onlyRead(ctx, oc, depth + 1);
      case OO_Plus: case OO_Minus:
        return onlyRead(ctx, oc, depth + 1);
      default:
        return false;
    }
  }
  return false;
}
}  // namespace

// A std view or iterator made from its arguments (std::span<int>(v), the
// conversion of v to std::span<int>): it changes nothing, it only borrows,
// and the call it is given to answers for what is written through it.
bool Checker::stdViewConstruction(const CXXConstructExpr& c) {
  const CXXRecordDecl* rd = c.getConstructor()->getParent();
  return rd != nullptr && pork::library::systemDeclaration(*rd) && TypeRules::isGslPointerRecord(*rd);
}

bool Checker::writesThroughByValue(const FunctionDecl& fd) const {
  if (auto it = writesThroughByValue_.find(&fd); it != writesThroughByValue_.end()) return it->second;
  writesThroughByValue_[&fd] = true;  // recursion: assume it writes
  std::vector<const ParmVarDecl*> views;
  for (const ParmVarDecl* p : fd.parameters()) {
    QualType t = p->getType();
    if (t->isReferenceType() || t->isPointerType() || !types_.borrowsWritable(t)) continue;
    views.push_back(p);
  }
  bool out = false;
  if (!views.empty()) {
    const FunctionDecl* def = nullptr;
    const Stmt* body = fd.getBody(def);
    if (body == nullptr) {
      out = true;
    } else {
      ASTContext& ctx = def->getASTContext();
      std::function<void(const Stmt*)> walk = [&](const Stmt* s) {
        if (s == nullptr || out) return;
        if (const auto* d = dyn_cast<DeclRefExpr>(s))
          for (const ParmVarDecl* p : views)
            if (def->getParamDecl(p->getFunctionScopeIndex()) == d->getDecl() && !onlyRead(ctx, d, 0)) out = true;
        for (const Stmt* k : s->children()) walk(k);
      };
      walk(body);
    }
  }
  writesThroughByValue_[&fd] = out;
  return out;
}

// STN-21: a call that mayHaveEffect counts only for its pointer parameters,
// each one std code reads through (libraryReadsThrough: std.txt says reads
// or access, or a constructor's range; no program code reached that may
// write the pointee). std::find(a.data(), a.data() + n, x) changes nothing,
// so it is no call with a side effect next to another one.
bool Checker::readsThroughPointersOnly(const FunctionDecl* fd) const {
  if (fd == nullptr || fd->isVariadic()) return false;
  if (const auto* md = dyn_cast<CXXMethodDecl>(fd); md != nullptr && objectMember(md) &&
                                                     (!md->isConst() || md->isVirtual() || stdFunctionCall(*md)))
    return false;
  bool pointer = false;
  for (unsigned i = 0; i < fd->getNumParams(); ++i) {
    QualType t = fd->getParamDecl(i)->getType();
    if (t->isRValueReferenceType()) return false;
    if (t->isLValueReferenceType() && !t.getNonReferenceType().isConstQualified()) return false;
    if (t->isPointerType() && !t->getPointeeType().isConstQualified()) {
      if (!libraryReadsThrough(*fd, i)) return false;
      pointer = true;
    }
  }
  return pointer;
}

// STN-20: a std accessor (begin, end, front, operator[], find, ...;
// a non-virtual member or a free std function that summaries/std.txt says
// only reads or gives access, `reads`/`access`) changes nothing, also on a
// non-const object, and the order between two of them does not matter.
// Writes through what it returns are separate operations (an assignment,
// ++, a call that takes the element as T&), checked as such; the loan
// model follows the borrow.
// The call operator of std::ranges::begin, end, cbegin or cend
// ([range.access]).
static bool rangeAccessObject(const FunctionDecl& fd) {
  const auto* md = dyn_cast<CXXMethodDecl>(&fd);
  if (md == nullptr || md->getOverloadedOperator() != OO_Call) return false;
  std::string cls = md->getParent()->getQualifiedNameAsString();
  for (const char* cpo : {"_Begin", "_End", "_CBegin", "_CEnd"})
    if (cls == std::string("std::ranges::__access::") + cpo || cls == std::string("std::ranges::__cust_access::") + cpo)
      return true;
  return false;
}

bool Checker::accessorCall(const FunctionDecl* fd) const {
  if (fd == nullptr || fd->isVariadic()) return false;
  if (pork::library::projectDeclaration(*fd)) return false;
  if (const auto* md = dyn_cast<CXXMethodDecl>(fd)) {
    if (!objectMember(md) || md->isVirtual()) return false;
    // [range.access]: std::ranges::begin(r), end, cbegin, cend
    // (customization point objects) give an iterator into r, as
    // std::begin(r) (std.txt `free begin ...: access`).
    if (rangeAccessObject(*md)) return true;
  } else {
    // A free function: its arguments are only the object (std::begin(c)).
    for (const ParmVarDecl* p : fd->parameters())
      if (p->getType()->isRValueReferenceType() || p->getType()->isPointerType()) return false;
  }
  return types_.libraryReads(*fd);
}

static bool stdOptional(const CXXRecordDecl* rd) {
  const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(rd);
  return spec && pork::library::systemDeclaration(*spec) &&
         spec->getSpecializedTemplate()->getQualifiedNameAsString() == "std::optional";
}

// an accessor call whose result is only read: the element is read
// (lvalue-to-rvalue), or the iterator is compared, subtracted or handed to
// a std function that only reads its range (std.txt `reads`/`access`:
// find, count, max_element, distance). Writes through the result (an
// algorithm that writes, `*it = x`, a T& argument) keep the call a side
// effect.
bool Checker::readAccess(const CallExpr& c) {
  if (!accessorCall(c.getDirectCallee())) return false;
  // std::ranges::end(b) of the program's own class calls b.end(), code of
  // its own that may write: only an array or a std class (iteratorSource).
  if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(&c);
      oc != nullptr && oc->getOperator() == OO_Call && rangeAccessObject(*oc->getDirectCallee()) &&
      iteratorSource(oc) != oc)
    return false;
  ASTContext& ctx = c.getDirectCallee()->getASTContext();
  const auto* method = dyn_cast<CXXMethodDecl>(c.getDirectCallee());
  bool optional = method && stdOptional(method->getParent());
  // STN-35: front, back and operator[] of an iota_view of integers give
  // the element as a number (a prvalue), which nothing can write through.
  if (method != nullptr && TypeRules::iotaInterfaceRead(*method) && c.isPRValue() &&
      c.getType()->isIntegerType())
    return true;
  // A position (a pointer, or an iterator or view marked [[gsl::Pointer]])
  // made from the accessor's result points into the same object: it is
  // followed to its own use, which must read too (`std::fill_n(
  // std::next(v.begin()), 1, 7)` writes through it).
  auto position = [](QualType t) {
    const CXXRecordDecl* r = t->getAsCXXRecordDecl();
    return t->isPointerType() || (r != nullptr && TypeRules::isGslPointerRecord(*r));
  };
  const Stmt* child = &c;
  bool followed = false;  // a position made from the result is followed
  for (;;) {
    auto parents = ctx.getParents(*child);
    if (parents.size() != 1) return false;
    const Stmt* p = parents[0].get<Stmt>();
    if (p == nullptr) {
      // A position that initializes a local (`auto x = std::rend(a) -
      // std::size(a);`) is stored, not written through, in this
      // expression: a write through the local is a statement of its own.
      const auto* v = parents[0].get<VarDecl>();
      return followed && v != nullptr && v->isLocalVarDecl() && !v->isStaticLocal() && v->getInit() == child;
    }
    if (const auto* ic = dyn_cast<ImplicitCastExpr>(p)) {
      if (ic->getCastKind() == CK_LValueToRValue) return true;
      if (ic->getCastKind() != CK_NoOp) return false;
    } else if (const auto* ce = dyn_cast<CXXConstructExpr>(p)) {
      // A trivial copy from *opt or opt.value() reads the stored value.
      if (optional && ce->getConstructor()->isTrivial() && plainCopy(ce->getConstructor()))
        return true;
      // A std constructor that gets the result as a pointer to const
      // (`std::string_view{b.data(), n}`, a std::string from it): it can
      // only read through it.
      if (pork::library::systemDeclaration(*ce->getConstructor()) &&
          pork::library::inStdNamespace(*ce->getConstructor()->getParent())) {
        const CXXConstructorDecl* ctor = ce->getConstructor();
        for (unsigned i = 0; i < ce->getNumArgs() && i < ctor->getNumParams(); ++i)
          if (ce->getArg(i) == child) {
            QualType t = ctor->getParamDecl(i)->getType();
            if (t->isPointerType() && t->getPointeeType().isConstQualified() &&
                !t->getPointeeType()->isPointerType())
              return true;
          }
      }
      // A copy of the iterator into a by-value parameter.
      if (!ce->getConstructor()->isCopyOrMoveConstructor()) return false;
    } else if (const auto* member = dyn_cast<MemberExpr>(p); optional && member) {
      // Follow opt->field only to a read, never to a write through it.
      if (!isa<FieldDecl>(member->getMemberDecl())) return false;
      auto uses = ctx.getParents(*member);
      const auto* read = uses.size() == 1 ? uses[0].get<ImplicitCastExpr>() : nullptr;
      return read && read->getCastKind() == CK_LValueToRValue;
    } else if (const auto* bo = dyn_cast<BinaryOperator>(p)) {
      if (bo->isComparisonOp()) return true;
      if (bo->getOpcode() != BO_Sub && bo->getOpcode() != BO_Add) return false;
      // p - q is a number; p - n and p + n are positions, followed.
      if (!position(bo->getType())) return bo->getOpcode() == BO_Sub;
      followed = true;
    } else if (const auto* u = dyn_cast<UnaryOperator>(p)) {
      // *p: the element, followed to its use.
      if (u->getOpcode() != UO_Deref) return false;
      followed = true;
    } else if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(p);
               oc != nullptr && !(oc->getOperator() == OO_Call && oc->getDirectCallee() != nullptr &&
                                  !niebloid(*oc->getDirectCallee()).empty())) {
      const FunctionDecl* f = oc->getDirectCallee();
      if (f == nullptr || pork::library::projectDeclaration(*f)) return false;
      switch (oc->getOperator()) {
        case OO_EqualEqual: case OO_ExclaimEqual: case OO_Less: case OO_Greater:
        case OO_LessEqual: case OO_GreaterEqual: case OO_Spaceship:
          return oc->getNumArgs() == 2;
        case OO_Minus: case OO_Plus:
          // it - jt is a number; it - n and it + n are positions, followed.
          if (oc->getNumArgs() != 2) return false;
          if (!position(oc->getType())) return oc->getOperator() == OO_Minus;
          followed = true;
          break;
        case OO_Star:
          // *it: the element, followed to its use.
          if (oc->getNumArgs() != 1) return false;
          followed = true;
          break;
        default:
          return false;
      }
    } else if (const auto* call = dyn_cast<CallExpr>(p)) {
      const FunctionDecl* f = call->getDirectCallee();
      // A std function that only reads, and no argument that can run code
      // writing what it is given (STN-153, STN-156): `count_if(b, e, f)`
      // with f taking `int&` writes through the iterators.
      // A niebloid (std::ranges::distance) is a free function too.
      if (f == nullptr || (isa<CXXMethodDecl>(f) && niebloid(*f).empty()) || call->getCallee() == child ||
          !pork::library::systemDeclaration(*f) || !readingStdCall(*call, *f))
        return false;
      // Its result a number or a bool: read. A position (std::next,
      // std::find) is followed.
      if (!position(call->getType())) return true;
      followed = true;
    } else if (const auto* il = dyn_cast<InitListExpr>(p)) {
      // `T x{position}`: a braced copy of the same type is the value itself.
      if (!followed || il->getNumInits() != 1 ||
          !ctx.hasSameUnqualifiedType(il->getType(), cast<Expr>(child)->getType()))
        return false;
    } else if (!isa<ParenExpr, MaterializeTemporaryExpr, CXXBindTemporaryExpr, ExprWithCleanups>(p)) {
      return false;
    }
    child = p;
  }
}

// STN-20: in a condition that shall have no side effect (an assert, an
// assumption, a proof condition) an accessor whose result is only read
// (readAccess: `assert(std::ranges::distance(v.begin(), v.end()) == 3)`)
// changes nothing, also on a non-const object. oneEffectCall marks these
// in a statement; a condition has no call that may change anything, so
// only the marking is needed here.
void Checker::markReadAccessors(const Expr* condition) {
  std::function<void(const Stmt*)> walk = [&](const Stmt* s) {
    // A lambda's body is checked as a function of its own.
    if (s == nullptr || isa<LambdaExpr, StmtExpr, BlockExpr>(s)) return;
    if (const auto* c = dyn_cast<CallExpr>(s); c != nullptr && mayHaveEffect(c->getDirectCallee()) && readAccess(*c))
      readCalls_.insert(c);
    for (const Stmt* k : s->children()) walk(k);
  };
  walk(condition);
}

// Ett anrop till en const-funktion som ändå når en port genom ett
// argument eller objektet (`query(holder)` med `struct Holder { const
// Port& port; }`, STN-54): en sidoeffekt som de andra. Som portEffect, men
// utan temporärer, som inte når något utanför uttrycket. Det yttersta
// anropet räknas inte: det var tillåtet förut.
bool Checker::argumentReachesPort(const CallExpr& c) {
  const Expr* object = nullptr;
  if (const auto* mc = dyn_cast<CXXMemberCallExpr>(&c)) object = mc->getImplicitObjectArgument();
  if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(&c); oc != nullptr && oc->getNumArgs() > 0 &&
                                                           objectBeforeParameters(oc, oc->getDirectCallee()))
    object = oc->getArg(0);
  auto reaches = [&](const Expr* a) {
    return a != nullptr && !isTemporary(a) && moveArg(a) == nullptr && !ownPolymorphic(a) &&
           types_.reachesPort(a->getType(), a == object);
  };
  if (object != nullptr && reaches(object)) return true;
  for (const Expr* a : c.arguments())
    if (a != object && reaches(a)) return true;
  return false;
}

std::string Checker::callName(const Expr* c) {
  if (const auto* ce = dyn_cast<CallExpr>(c))
    if (const FunctionDecl* fd = ce->getDirectCallee()) return "'" + displayName(*fd) + "'";
  if (const auto* ce = dyn_cast<CXXConstructExpr>(c)) return "'" + displayName(*ce->getConstructor()) + "'";
  return "a call";
}

// An accessor whose only non-const operand is its object: every
// parameter is a value or a const reference (not `value_or(U&&)`). An
// insert iterator maker (std.txt holdsWhole: back_inserter(c),
// inserter(c, i)) takes c as T& but only holds it.
bool Checker::onlyObjectChanges(const FunctionDecl& fd) {
  for (const ParmVarDecl* p : fd.parameters()) {
    QualType t = p->getType();
    if (t->isRValueReferenceType()) return false;
    if (t->isLValueReferenceType() && !t.getNonReferenceType().isConstQualified()) return false;
    if (t->isPointerType() && !t->getPointeeType().isConstQualified()) return false;
  }
  return true;
}

// Is the result of c handed straight to top, as an argument or as its
// object, through conversions, temporaries, copies and the conversion of
// an iterator to its const form? Then only top can write through it.
// A std free function or niebloid that only reads (readingStdCall) and
// gives a position: a pointer, or an iterator or view marked [[gsl::Pointer]].
bool Checker::stdPositionCall(const CallExpr& call) const {
  const FunctionDecl* f = call.getDirectCallee();
  if (f == nullptr || (isa<CXXMethodDecl>(f) && niebloid(*f).empty()) || !pork::library::systemDeclaration(*f) ||
      !readingStdCall(call, *f))
    return false;
  QualType t = call.getType();
  const CXXRecordDecl* r = t->getAsCXXRecordDecl();
  return t->isPointerType() || (r != nullptr && TypeRules::isGslPointerRecord(*r));
}

bool Checker::argumentOf(const CallExpr& c, const Expr* top) const {
  if (top == nullptr) return false;
  ParentMapContext& pm = c.getDirectCallee()->getASTContext().getParentMapContext();
  const Stmt* at = &c;
  for (;;) {
    DynTypedNodeList ps = pm.getParents(*at);
    if (ps.size() != 1) return false;
    const Stmt* up = ps[0].get<Stmt>();
    if (up == nullptr) return false;
    if (up == top) {
      // An argument or the object of top, not its callee.
      if (const auto* tc = dyn_cast<CallExpr>(top)) return tc->getCallee() != at;
      // `Hold h{v[0], w[0]};`: an element of an aggregate initialization
      // (below) that is the whole initializer, with only numbers beside it.
      if (isa<InitListExpr, CXXParenListInitExpr>(top)) return onlyNumbersBeside(top, at, c);
      return isa<CXXConstructExpr>(top);
    }
    if (const auto* ce = dyn_cast<CXXConstructExpr>(up)) {
      if (!(ce->getConstructor()->isCopyOrMoveConstructor() || iteratorConversion(*ce))) return false;
    } else if (const auto* ic = dyn_cast<ImplicitCastExpr>(up)) {
      if (ic->getCastKind() != CK_NoOp && ic->getCastKind() != CK_LValueToRValue &&
          ic->getCastKind() != CK_ConstructorConversion &&
          ic->getCastKind() != CK_UncheckedDerivedToBase && ic->getCastKind() != CK_DerivedToBase)
        return false;
    } else if (const auto* u = dyn_cast<UnaryOperator>(up); u != nullptr && u->getOpcode() == UO_AddrOf) {
      // `f(&v[0])`: the address of the element is access to it, as the
      // element bound to a T& parameter (`f(v[0])`).
    } else if (isa<InitListExpr, CXXParenListInitExpr>(up)) {
      // `f(Hold{v[0]})`, `f(Hold(v[0]))`: aggregate initialization
      // ([dcl.init.aggr]) binds a reference member to the element or
      // copies it into a member; it runs no code of its own (a member's
      // constructor would be a CXXConstructExpr in between, checked above).
      // The loan model follows the reference member. Only beside numbers
      // (onlyNumbersBeside): the callee does not check the fields of one
      // parameter against each other, so a reference to the container next
      // to its element (`H2{w, w[0]}`, `H2{vv[0], e}` with `int& e =
      // vv[0][0]`, also through another name) would let it invalidate the
      // element.
      if (!onlyNumbersBeside(up, at, c)) return false;
    } else if (const auto* call = dyn_cast<CallExpr>(up); call != nullptr && call->getCallee() != at && stdPositionCall(*call)) {
      // `v.erase(std::find(v.begin(), v.end(), 0), v.end())`: a std call
      // that only reads and gives a position in what the accessor's result
      // points into (std::find, std::next, std::ranges::next); top gets
      // that position, as it would get the accessor's result itself.
    } else if (const auto* m = dyn_cast<MemberExpr>(up)) {
      // The object of a member call: allowed only when the member call is top.
      DynTypedNodeList mp = pm.getParents(*m);
      if (mp.size() != 1 || mp[0].get<Stmt>() != top) return false;
    } else if (!isa<ParenExpr, MaterializeTemporaryExpr, CXXBindTemporaryExpr, CXXFunctionalCastExpr,
                    ExprWithCleanups>(up)) {
      return false;
    }
    at = up;
  }
}

// The other initializers of the aggregate initialization `list` than
// `self` hold no access to a container the accessor's result may be in:
// numbers or enumerators copied into a member (prvalues), or implicit ones
// (a default member initializer, a value-initialized member). When the
// accessor itself gives a number (an int& to an element), a number bound
// to a reference member beside it (another element) is fine too: no
// container is in the aggregate, and numbers do not invalidate each
// other. When it gives a container (`vv[0]`), an `int&` beside it may be
// its element.
bool Checker::onlyNumbersBeside(const Stmt* list, const Stmt* self, const CallExpr& accessor) {
  QualType given = accessor.getType().getNonReferenceType().getCanonicalType();
  bool numberGiven = given->isArithmeticType() || given->isEnumeralType();
  llvm::ArrayRef<Expr*> inits;
  if (const auto* il = dyn_cast<InitListExpr>(list)) inits = il->inits();
  else if (const auto* pl = dyn_cast<CXXParenListInitExpr>(list)) inits = pl->getInitExprs();
  else return false;
  for (const Expr* e : inits) {
    if (e == nullptr || e == self) continue;
    if (isa<ImplicitValueInitExpr, CXXDefaultInitExpr>(e->IgnoreParenImpCasts())) continue;
    QualType t = e->getType().getNonReferenceType().getCanonicalType();
    if (!t->isArithmeticType() && !t->isEnumeralType()) return false;
    if (e->isGLValue() && !numberGiven) return false;
  }
  return true;
}

// A std iterator converted to its const form (iterator to const_iterator
// for `v.insert(v.end(), ...)`): a constructor in a system header of the
// same class template as its one argument. It copies the position and
// changes nothing.
bool Checker::iteratorConversion(const CXXConstructExpr& c) {
  const CXXConstructorDecl* ctor = c.getConstructor();
  if (ctor == nullptr || c.getNumArgs() != 1 ||
      pork::library::projectDeclaration(*ctor))
    return false;
  const auto* to = dyn_cast<ClassTemplateSpecializationDecl>(ctor->getParent());
  const auto* from = dyn_cast_or_null<ClassTemplateSpecializationDecl>(
      c.getArg(0)->getType()->getAsCXXRecordDecl());
  return to != nullptr && from != nullptr && to != from &&
         to->getSpecializedTemplate()->getCanonicalDecl() == from->getSpecializedTemplate()->getCanonicalDecl();
}

// a copy constructor that only reads its source (const T&): one
// from a system header (std::vector, std::string, std::optional, ...),
// or one the compiler defines (implicit or `= default`) whose bases and
// members are copied by such constructors as well. Stone has no globals,
// so such a copy changes nothing outside the new object: it is a read of
// its source, which the rest of the rule checks like any other operand.
// A user-written copy constructor still counts as a call.
bool Checker::plainCopy(const CXXConstructorDecl* ctor, int depth) {
  if (ctor == nullptr || depth > 16 || !ctor->isCopyConstructor()) return false;
  if (ctor->getNumParams() < 1 ||
      !ctor->getParamDecl(0)->getType().getNonReferenceType().isConstQualified())
    return false;
  if (pork::library::systemDeclaration(*ctor)) return true;
  if (!ctor->isDefaulted()) return false;
  const CXXRecordDecl* rd = ctor->getParent();
  auto copies = [&](QualType t) {
    t = t.getCanonicalType();
    while (const ArrayType* at = t->getAsArrayTypeUnsafe()) t = at->getElementType().getCanonicalType();
    if (t->isReferenceType()) return true;  // copies the binding
    const CXXRecordDecl* m = t->getAsCXXRecordDecl();
    if (m == nullptr) return true;  // scalar
    if (!m->hasDefinition()) return false;
    bool any = false;
    for (const CXXConstructorDecl* c : m->getDefinition()->ctors()) {
      if (!c->isCopyConstructor()) continue;
      if (!plainCopy(c, depth + 1)) return false;
      any = true;
    }
    // An implicit copy constructor not declared yet: trivial ones only.
    return any || m->hasTrivialCopyConstructor();
  };
  for (const CXXBaseSpecifier& b : rd->bases())
    if (!copies(b.getType())) return false;
  for (const FieldDecl* f : rd->fields())
    if (!copies(f->getType())) return false;
  return true;
}

// Does e (outside lambdas) assign, or apply ++ or --, anywhere?
bool Checker::writesInside(const Stmt* s) {
  if (s == nullptr || isa<LambdaExpr>(s)) return false;
  if (const auto* u = dyn_cast<UnaryOperator>(s); u != nullptr && u->isIncrementDecrementOp()) return true;
  if (const auto* b = dyn_cast<BinaryOperator>(s); b != nullptr && b->isAssignmentOp()) return true;
  if (const auto* o = dyn_cast<CXXOperatorCallExpr>(s); o != nullptr && (o->isAssignmentOp() ||
      o->getOperator() == OO_PlusPlus || o->getOperator() == OO_MinusMinus))
    return true;
  for (const Stmt* k : s->children())
    if (writesInside(k)) return true;
  return false;
}

// STN-21, STN-208: get() or wait() called right away on the std::future a
// std::async call returns (`std::async(f, std::ref(v)).wait()`): the
// std::async call, if call is such a call. It runs to its end before get()
// or wait() starts ([expr.call]/8), which change only the temporary future.
const CallExpr* asyncWaitedOn(const Expr* call) {
  const auto* mc = dyn_cast_or_null<CXXMemberCallExpr>(call);
  const CXXMethodDecl* m = mc != nullptr ? mc->getMethodDecl() : nullptr;
  if (m == nullptr || mc->getNumArgs() != 0 || !TypeRules::isFutureRecord(m->getParent())) return nullptr;
  std::string n = m->getNameAsString();
  if (n != "get" && n != "wait") return nullptr;
  const Expr* o = mc->getImplicitObjectArgument();
  for (;;) {
    o = o->IgnoreParenImpCasts();
    if (const auto* t = dyn_cast<MaterializeTemporaryExpr>(o)) o = t->getSubExpr();
    else if (const auto* b = dyn_cast<CXXBindTemporaryExpr>(o)) o = b->getSubExpr();
    else break;
  }
  const auto* c = dyn_cast<CallExpr>(o);
  const FunctionDecl* f = c != nullptr ? c->getDirectCallee() : nullptr;
  return f != nullptr && library::inStdNamespace(*f) && f->getQualifiedNameAsString() == "std::async" ? c : nullptr;
}
static bool waitOnAsync(const Expr* x) { return asyncWaitedOn(x) != nullptr; }

// STN-21: the value of c (an accessor, `a.data()`) goes, through casts and
// pointer arithmetic, into an argument of a call that only reads through
// its pointers (readsThroughPointersOnly: `std::find(a.data(), a.data() +
// n, x)`) or into == or !=. Nothing writes through what the accessor gives.
bool Checker::feedsReadOnlyCall(const CallExpr& c) const {
  ParentMapContext& pm = c.getDirectCallee()->getASTContext().getParentMapContext();
  const Stmt* at = &c;
  for (;;) {
    DynTypedNodeList ps = pm.getParents(*at);
    if (ps.size() != 1) return false;
    const Stmt* up = ps[0].get<Stmt>();
    if (up == nullptr) return false;
    if (const auto* call = dyn_cast<CallExpr>(up))
      return call->getCallee() != at && !isa<CXXOperatorCallExpr>(call) &&
             readsThroughPointersOnly(call->getDirectCallee());
    if (const auto* ce = dyn_cast<CXXConstructExpr>(up)) return readsThroughPointersOnly(ce->getConstructor());
    if (const auto* ic = dyn_cast<ImplicitCastExpr>(up)) {
      if (ic->getCastKind() != CK_NoOp && ic->getCastKind() != CK_LValueToRValue) return false;
    } else if (const auto* b = dyn_cast<BinaryOperator>(up)) {
      // A built-in comparison only reads the pointer's value.
      if (b->getOpcode() == BO_EQ || b->getOpcode() == BO_NE) return true;
      if ((b->getOpcode() != BO_Add && b->getOpcode() != BO_Sub) || !b->getType()->isPointerType()) return false;
    } else if (!isa<ParenExpr>(up)) {
      return false;
    }
    at = up;
  }
}

// Every write in s (++, --, an assignment) is to a local scalar or value
// parameter that nothing borrows and that none of the calls names
// (unreachedBy): the calls cannot see it, whatever the order.
bool Checker::writesOnlyUnreached(const Stmt* s, const std::set<const VarDecl*>& named) const {
  if (s == nullptr || isa<LambdaExpr>(s)) return true;
  auto unreached = [&](const Expr* target) {
    const auto* d = dyn_cast<DeclRefExpr>(target->IgnoreParenImpCasts());
    const auto* v = d != nullptr ? dyn_cast<VarDecl>(d->getDecl()) : nullptr;
    return v != nullptr && unreachedBy(*v, named);
  };
  if (const auto* u = dyn_cast<UnaryOperator>(s); u != nullptr && u->isIncrementDecrementOp() && !unreached(u->getSubExpr()))
    return false;
  if (const auto* b = dyn_cast<BinaryOperator>(s); b != nullptr && b->isAssignmentOp() && !unreached(b->getLHS()))
    return false;
  if (const auto* o = dyn_cast<CXXOperatorCallExpr>(s); o != nullptr && (o->isAssignmentOp() ||
      o->getOperator() == OO_PlusPlus || o->getOperator() == OO_MinusMinus))
    return false;
  for (const Stmt* k : s->children())
    if (!writesOnlyUnreached(k, named)) return false;
  return true;
}

// Det fullständiga uttrycket e: exakt ett anrop som kan ha sidoeffekt, inte
// e självt (genom genomskinliga omslag), och resten läser bara sådant som
// anropet inte kan nå: literaler, konstanter, uppräkningsvärden, och lokala
// skalärer och värdeparametrar som anropet inte nämner och som ingen
// referens eller fångst i funktionen lånar (STN-62).
Checker::OneCall Checker::oneEffectCall(const Expr* e) {
  // Yttersta noden (genom genomskinliga omslag): redan tillåten.
  const Expr* top = e;
  bool address = false;  // top is the operand of the outermost `&`
  for (;;) {
    top = stripNoOp(top);
    if (const auto* w = dyn_cast<ExprWithCleanups>(top)) top = w->getSubExpr();
    else if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(top)) top = m->getSubExpr();
    else if (const auto* b = dyn_cast<CXXBindTemporaryExpr>(top)) top = b->getSubExpr();
    else if (const CallExpr* async = asyncWaitedOn(top)) top = async;
    // `Person* x = &v[0];`: the address of what a call returns, as
    // `Person& x = v[0];` binds it; the loan model follows the pointer.
    else if (const auto* u = dyn_cast<UnaryOperator>(top);
             u != nullptr && u->getOpcode() == UO_AddrOf && isa<CallExpr>(u->getSubExpr()->IgnoreParens()))
      top = u->getSubExpr(), address = true;
    else break;
  }
  // Wrapping a fresh T in optional<T> performs no user conversion or
  // write to an existing object when T is trivially copyable.
  if (const auto* ctor = dyn_cast<CXXConstructExpr>(top->IgnoreParenImpCasts());
      ctor && ctor->getNumArgs() == 1 && stdOptional(ctor->getConstructor()->getParent())) {
    const auto* spec = cast<ClassTemplateSpecializationDecl>(ctor->getConstructor()->getParent());
    ASTContext& ctx = spec->getASTContext();
    QualType value = spec->getTemplateArgs()[0].getAsType();
    const Expr* arg = ctor->getArg(0)->IgnoreImplicit()->IgnoreParens();
    if (isa<CallExpr>(arg) && arg->isPRValue() && ctx.hasSameUnqualifiedType(value, arg->getType()) &&
        value.isTriviallyCopyableType(ctx))
      return {arg, ""};
  }
  std::vector<const Expr*> calls;
  std::vector<const Expr*> access;
  bool opaque = false;
  std::function<void(const Stmt*)> find = [&](const Stmt* s) {
    if (s == nullptr) return;
    // A lambda without captures reaches nothing in the expression: its body
    // runs in the call it is given to, which answers for it (a parameter
    // T& that writes the elements: libraryReadsThrough, STN-189).
    if (const auto* l = dyn_cast<LambdaExpr>(s); l != nullptr && l->capture_size() == 0)
      return;
    if (isa<LambdaExpr, StmtExpr, BlockExpr, CXXNewExpr, CXXDeleteExpr, CXXThrowExpr>(s)) {
      opaque = true;
      return;
    }
    if (const auto* c = dyn_cast<CallExpr>(s);
        c != nullptr && mayHaveEffect(c->getDirectCallee()) && readAccess(*c))
      readCalls_.insert(c);  // objectMode gives const
    else if (c != nullptr && waitOnAsync(c))
      ;  // reads the std::async call's result (STN-208)
    else if (c != nullptr && c != top && mayHaveEffect(c->getDirectCallee()) &&
             accessorCall(c->getDirectCallee()) &&
             (onlyObjectChanges(*c->getDirectCallee()) || types_.libraryHoldsWhole(*c->getDirectCallee()) ||
              // std::ranges::begin(r) of a std class or an array: its one
              // argument is the object (R&& only forwards it).
              (rangeAccessObject(*c->getDirectCallee()) && iteratorSource(c) == c)) &&
             !argumentReachesPort(*c) && (argumentOf(*c, top) || feedsReadOnlyCall(*c)))
      access.push_back(c);
    else if (c != nullptr && ((mayHaveEffect(c->getDirectCallee()) && !readsThroughPointersOnly(c->getDirectCallee())) ||
                              (c != top && argumentReachesPort(*c))))
      calls.push_back(c);
    // STN-171: the only permitted device temporary is the receiver
    // of an immediate draw. Count its input once, at operator().
    if (const auto* init = dyn_cast<CXXTemporaryObjectExpr>(s);
        init && init->getNumArgs() == 0 && randomDevice(init->getType()))
      return;
    if (const auto* c = dyn_cast<CXXConstructExpr>(s); c != nullptr && mayHaveEffect(c->getConstructor()) &&
                                                       !readsThroughPointersOnly(c->getConstructor()) &&
                                                       !iteratorConversion(*c) && !plainCopy(c->getConstructor()) &&
                                                       !stdViewConstruction(*c))
      calls.push_back(c);
    for (const Stmt* k : s->children()) find(k);
  };
  find(e);
  // STN-21: an accessor (begin, end, operator[], top, ...; accessorCall)
  // changes nothing by itself, also on a non-const object; it hands out
  // access, and what writes through it is the call it is an argument of.
  // When the only call with a side effect is the outermost node, every
  // accessor is evaluated before that call starts, and nothing else in the
  // expression writes (no assignment, ++ or --): the order between the
  // accessors does not matter (`a.insert(a.end(), b.begin(), b.end())`).
  // They keep their mutable borrow, so the loan model still sees the
  // writes of the outermost call (a range of a inserted into a).
  // Otherwise they count as calls with a side effect, as before.
  if (!opaque && !access.empty()) {
    bool others = false;
    for (const Expr* c : calls) others = others || c != top;
    // A write is allowed only to what none of the calls can reach.
    std::set<const VarDecl*> named;
    std::function<void(const Stmt*)> names = [&](const Stmt* s) {
      if (s == nullptr) return;
      if (const auto* d = dyn_cast<DeclRefExpr>(s))
        if (const auto* v = dyn_cast<VarDecl>(d->getDecl())) named.insert(v);
      for (const Stmt* k : s->children()) names(k);
    };
    for (const Expr* c : access) names(c);
    for (const Expr* c : calls) names(c);
    if (!others && writesOnlyUnreached(e, named)) {
      OneCall out;
      out.access = std::move(access);
      return out;
    }
    calls.insert(calls.end(), access.begin(), access.end());
  }
  if (opaque || calls.empty()) return {};
  if (calls.size() > 1)
    return {nullptr, "two calls with side effects in one expression: " + callName(calls[0]) + " and " +
                         callName(calls[1])};
  const Expr* call = calls.front();
  // Under the `&` the call is not the outermost node: grant it here.
  if (top == call) return address ? OneCall{call, ""} : OneCall{};
  std::set<const VarDecl*> named;  // variablerna anropet nämner
  std::function<void(const Stmt*)> names = [&](const Stmt* s) {
    if (s == nullptr) return;
    if (const auto* d = dyn_cast<DeclRefExpr>(s))
      if (const auto* v = dyn_cast<VarDecl>(d->getDecl())) named.insert(v);
    for (const Stmt* k : s->children()) names(k);
  };
  names(call);
  // Skälet: (1) anropet når operanden, (2) en andra
  // sidoeffekt, (3) en operand som regeln inte tillåter. "may change" bara i (1).
  const std::string callee = callName(call);
  auto text = [](const Expr* x) {
    // Ett fält med implicit this heter som i källan (`score_`).
    if (const auto* m = dyn_cast<MemberExpr>(x->IgnoreParenImpCasts()))
      if (const auto* t = dyn_cast<CXXThisExpr>(m->getBase()->IgnoreParenImpCasts()); t != nullptr && t->isImplicit())
        return m->getMemberDecl()->getNameAsString();
    std::string out;
    llvm::raw_string_ostream os(out);
    LangOptions lo;
    lo.CPlusPlus = true;
    x->IgnoreImpCasts()->printPretty(os, nullptr, PrintingPolicy(lo));
    return out;
  };
  auto reaches = [&](const std::string& what) {
    return "the expression also reads '" + what + "', which " + callee + " may change";
  };
  auto notAllowed = [&](const std::string& what) {
    return "next to a call with a side effect only locals and value parameters may be used; " + what;
  };
  // Roten i en kedja av fält: variabeln, this eller annat (nullptr).
  auto memberRoot = [](const Expr* x) -> const Expr* {
    for (;;) {
      x = x->IgnoreParenImpCasts();
      if (const auto* m = dyn_cast<MemberExpr>(x)) x = m->getBase();
      else return x;
    }
  };
  // Anropet är en metod på samma objekt (`s.g() + s.f`, `g() + f`).
  auto callOnThis = [&]() {
    const auto* mc = dyn_cast<CXXMemberCallExpr>(call);
    return mc != nullptr && isa<CXXThisExpr>(memberRoot(mc->getImplicitObjectArgument()));
  };
  // a field of the call's result, or a call without a side
  // effect on it (`h.get().v`, `h.get().v.size()`, `r.error().errors`),
  // reads only what the call returned, after it has returned: no other
  // operand. The arguments of such a call are operands as before.
  auto ofResult = [&](const Expr* x) {
    for (;;) {
      x = x->IgnoreParenImpCasts();
      if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(x)) x = m->getSubExpr();
      else if (const auto* b = dyn_cast<CXXBindTemporaryExpr>(x)) x = b->getSubExpr();
      else if (const auto* m = dyn_cast<MemberExpr>(x); m != nullptr && isa<FieldDecl>(m->getMemberDecl()))
        x = m->getBase();
      else if (const auto* mc = dyn_cast<CXXMemberCallExpr>(x);
               mc != nullptr && mc != call && (!mayHaveEffect(mc->getDirectCallee()) || waitOnAsync(mc)))
        x = mc->getImplicitObjectArgument();
      else return x == call;
    }
  };
  std::string why;
  std::function<void(const Stmt*)> rest = [&](const Stmt* s) {
    if (s == nullptr || s == call || !why.empty()) return;
    // s.data()[k] only reads the result of this call. The constant k
    // cannot introduce a second effect or access another object.
    if (const auto* a = dyn_cast<ArraySubscriptExpr>(s);
        a != nullptr && a->getBase()->IgnoreParenImpCasts() == call && stringCharRead(*a))
      return;
    if (const auto* x = dyn_cast<Expr>(s); x != nullptr && (isa<MemberExpr, CXXMemberCallExpr>(x)) && ofResult(x)) {
      if (const auto* mc = dyn_cast<CXXMemberCallExpr>(x))
        for (const Expr* arg : mc->arguments()) rest(arg);
      return;
    }
    if (const auto* u = dyn_cast<UnaryOperator>(s); u != nullptr && u->isIncrementDecrementOp()) {
      why = "the expression has a second side effect ('" + std::string(UnaryOperator::getOpcodeStr(u->getOpcode())) +
            "' on '" + text(u->getSubExpr()) + "')";
      return;
    }
    if (const auto* b = dyn_cast<BinaryOperator>(s); b != nullptr && b->isAssignmentOp()) {
      why = b->getOpcode() == BO_Assign
                ? "the expression has a second side effect (assignment to '" + text(b->getLHS()) + "')"
                : "the expression has a second side effect ('" + b->getOpcodeStr().str() + "' on '" +
                      text(b->getLHS()) + "')";
      return;
    }
    if (const auto* u = dyn_cast<UnaryOperator>(s); u != nullptr && u->getOpcode() == UO_Deref) {
      why = notAllowed("'" + text(u) + "' reads through a pointer");
      return;
    }
    if (const auto* u = dyn_cast<UnaryOperator>(s); u != nullptr && u->getOpcode() == UO_AddrOf) {
      why = notAllowed("'" + text(u) + "' takes an address");
      return;
    }
    if (isa<CXXThisExpr>(s)) {
      why = callOnThis() ? reaches("this") : notAllowed("'this' is the object");
      return;
    }
    if (const auto* m = dyn_cast<MemberExpr>(s)) {
      const Expr* root = memberRoot(m);
      const std::string t = text(m);
      if (const auto* d = dyn_cast<DeclRefExpr>(root)) {
        const auto* v = dyn_cast<VarDecl>(d->getDecl());
        if (v != nullptr && named.contains(v)) why = reaches(t);
        else if (v != nullptr && v->getType()->isReferenceType())
          why = notAllowed("'" + t + "' is a field of a reference" + (isa<ParmVarDecl>(v) ? " parameter" : ""));
        else why = notAllowed("'" + t + "' is a field");
      } else if (isa<CXXThisExpr>(root)) {
        why = callOnThis() ? reaches(t) : notAllowed("'" + t + "' is a field of *this");
      } else if (isa<MaterializeTemporaryExpr, CXXTemporaryObjectExpr, CXXFunctionalCastExpr, InitListExpr,
                     CXXBindTemporaryExpr, CXXConstructExpr, CompoundLiteralExpr>(root)) {
        why = notAllowed("'" + text(root) + "' is a temporary object");
      } else {
        why = notAllowed("'" + t + "' is a field of an object that is not a local or value parameter");
      }
      return;
    }
    if (isa<CXXConstructExpr, CXXBindTemporaryExpr, ArraySubscriptExpr, CXXMemberCallExpr>(s)) {
      why = notAllowed("'" + text(cast<Expr>(s)) + "' is an object");
      return;
    }
    if (const auto* d = dyn_cast<DeclRefExpr>(s)) {
      if (const auto* v = dyn_cast<VarDecl>(d->getDecl()); v != nullptr && !unreachedBy(*v, named)) {
        const std::string n = v->getNameAsString();
        if (named.contains(v) || v->getType()->isReferenceType() || !v->hasLocalStorage())
          why = reaches(n);
        else if (!(v->getType()->isIntegralOrEnumerationType() || v->getType()->isRealFloatingType()))
          why = notAllowed("'" + n + "' is not a number");
        else
          why = reaches(n);  // lånad (referens eller fångst i funktionen)
      }
      return;
    }
    for (const Stmt* k : s->children()) rest(k);
  };
  rest(e);
  if (!why.empty()) return {nullptr, why};
  return {call, ""};
}

// STN-20, andra stycket: `++`, `--`, `=` eller `op=` inne i ett
// fullständigt uttryck (`buf[n++] = x`, `const int old = i++`, `a = b = n`,
// `while (k++ < n)`). Det ändrade är en lokal variabel eller värdeparameter
// av aritmetisk typ eller uppräkningstyp som inget i funktionen lånar
// (unreachedBy) och vars namn inte står någon annanstans i uttrycket, och
// uttrycket har inget anrop med sidoeffekt. Då når inget annat i
// uttrycket objektet, och varje ordning ger samma resultat. Annars: skälet.
Reason Checker::innerSideEffect(const Expr* op, const Expr* target, const Expr* value, const std::string& opText) {
  const std::string base = "side effect inside expression: " + opText;
  if (pureCondition_ && inAssumption_) return base + " (in an assumption, which is not evaluated, STN-221)";
  if (pureCondition_) return base + " (in the condition of an assert, which NDEBUG removes)";
  auto notAllowed = [&](const std::string& what) {
    return base + " (only a local variable or value parameter of arithmetic type may change inside an "
                  "expression; " + what + ")";
  };
  const Expr* bare = target->IgnoreParens();
  const auto* dr = dyn_cast<DeclRefExpr>(bare);
  const auto* v = dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
  QualType t = target->getType();
  if (v == nullptr) {
    std::string what = "the target is not a variable";
    if (isa<MemberExpr>(bare)) what = "the target is a field";
    else if (isa<ArraySubscriptExpr, CXXOperatorCallExpr>(bare)) what = "the target is an element";
    else if (const auto* u = dyn_cast<UnaryOperator>(bare); u != nullptr && u->getOpcode() == UO_Deref)
      what = "the target is reached through a pointer";
    return notAllowed(what);
  }
  const std::string n = "'" + v->getNameAsString() + "'";
  if (v->getType()->isReferenceType()) return notAllowed(n + " is a reference");
  if (t->isPointerType()) return notAllowed(n + " is a pointer");
  if (isa<DecompositionDecl>(v)) return notAllowed(n + " is a structured binding");
  if (!v->hasLocalStorage()) return notAllowed(n + " is not a local variable");
  if (!(t->isIntegralOrEnumerationType() || t->isRealFloatingType()) || t->isBooleanType())
    return notAllowed(n + " is not a number");
  if (dr->refersToEnclosingVariableOrCapture() && !generatorCopy(*v))
    return notAllowed(n + " is captured by a lambda");
  if (!unreachedBy(*v, {})) return notAllowed(n + " is borrowed (a reference, a pointer or a capture by reference)");
  ParentMapContext& pm = v->getASTContext().getParentMapContext();
  // `++i` och `i = n` är lvalues: ett resultat som inte bara läses (`int& r
  // = ++i`, `&(i = n)`, ett T&-argument) lånar i utan att unreachedBy ser det.
  if (op->isGLValue()) {
    const Expr* at = op;
    const Expr* up = nullptr;
    for (;;) {
      DynTypedNodeList ps = pm.getParents(*at);
      up = ps.empty() ? nullptr : ps[0].get<Expr>();
      if (up == nullptr || !isa<ParenExpr>(up)) break;
      at = up;
    }
    const auto* c = dyn_cast_or_null<ImplicitCastExpr>(up);
    if (c == nullptr || c->getCastKind() != CK_LValueToRValue)
      return base + " (its result, " + n + " itself, is used as an object, not only read)";
  }
  // Det fullständiga uttrycket: den översta Expr ovanför op. Inte i ett
  // kontrakt (PORK_PRE, PORK_POST ...): det är en utsaga, inte kod.
  // STN-20, STN-21: on the way up, the other operands of a comma, &&, ||
  // or ?: are sequenced before or after the operand that holds op (or not
  // evaluated): an occurrence of v there is no unsequenced one
  // ([expr.comma], [expr.log.and], [expr.log.or], [expr.cond]).
  const Expr* full = op;
  std::set<const Stmt*> sequenced;
  for (;;) {
    DynTypedNodeList ps = pm.getParents(*full);
    const Expr* up = ps.empty() ? nullptr : ps[0].get<Expr>();
    if (up == nullptr || isa<LambdaExpr, StmtExpr>(up)) break;
    if (const auto* c = dyn_cast<CallExpr>(up);
        c != nullptr && c->getDirectCallee() != nullptr && isContractHelper(*c->getDirectCallee()))
      return base + " (in a contract)";
    if (const auto* b = dyn_cast<BinaryOperator>(up); b != nullptr && (b->isLogicalOp() || b->getOpcode() == BO_Comma))
      sequenced.insert(b->getLHS() == full ? b->getRHS() : b->getLHS());
    if (const auto* c = dyn_cast<ConditionalOperator>(up))
      for (const Expr* k : {c->getCond(), c->getTrueExpr(), c->getFalseExpr()})
        if (k != full) sequenced.insert(k);
    full = up;
  }
  unsigned occurs = 0;
  bool inSequenced = false;
  std::string call;
  std::function<void(const Stmt*)> scan = [&](const Stmt* s) {
    if (s == nullptr) return;
    if (const auto* d = dyn_cast<DeclRefExpr>(s); d != nullptr && d->getDecl() == v && !inSequenced)
      ++occurs;
    if (call.empty())
      if (const auto* c = dyn_cast<CallExpr>(s);
          c != nullptr && mayHaveEffect(c->getDirectCallee()) && accessorObject(c) == nullptr)
        call = callName(c);
    if (call.empty())
      if (const auto* c = dyn_cast<CXXConstructExpr>(s); c != nullptr && mayHaveEffect(c->getConstructor()))
        call = callName(c);
    bool outer = inSequenced;
    if (sequenced.contains(s)) inSequenced = true;
    for (const Stmt* k : s->children()) scan(k);
    inSequenced = outer;
  };
  scan(full);
  if (occurs > 1) return base + " ('" + v->getNameAsString() + "' also occurs elsewhere in the expression)";
  // A call with a side effect cannot reach v: v is a local number that
  // nothing borrows (unreachedBy), its name stands only here, and the
  // result of the operator is only read, so the call gets a copy at most
  // (`std::cout << n++`). The order between the call and the store is then
  // not visible, except to a handler that catches what the call throws and
  // reads v: inside a try block the rule stays as before.
  if (!call.empty() && insideTry(*op, pm))
    return base + " (the expression also has a call with a side effect: " + call + ", inside a try block)";
  if (value != nullptr) {
    markRead(value);
    if (auto r = expr(value)) return r;
  }
  noteWrites(target);
  return std::nullopt;
}

// Is e inside the try block of a try statement (not its handlers) in the
// function? A lambda or a block in between ends the search.
bool Checker::insideTry(const Expr& e, ParentMapContext& pm) {
  DynTypedNode at = DynTypedNode::create(e);
  for (;;) {
    DynTypedNodeList ps = pm.getParents(at);
    if (ps.empty()) return false;
    const Stmt* p = ps[0].get<Stmt>();
    if (p == nullptr || isa<LambdaExpr, BlockExpr>(p)) return false;
    if (const auto* t = dyn_cast<CXXTryStmt>(p)) {
      const Stmt* child = at.get<Stmt>();
      if (child == t->getTryBlock()) return true;
    }
    at = ps[0];
  }
}

// STN-40 admits a mutable closure only as a sequential generator.
// The borrow check for a private copy sees only the call operator.
bool Checker::generatorCopy(const VarDecl& v) const {
  if (lambdaOperator_ == nullptr || lambdaOperator_->isConst() || lambdaOperator_->isStatic() ||
      lambdaOperator_->isExplicitObjectMemberFunction())
    return false;
  for (const LambdaCapture& cap : lambdaOperator_->getParent()->captures())
    if (cap.capturesVariable() && cap.getCaptureKind() == LCK_ByCopy && cap.getCapturedVar() == &v) return true;
  return false;
}

// Kan inget anrop i uttrycket nå v? En konstant, eller en lokal
// skalär (eller värdeparameter) som anropet inte nämner och som inget i
// funktionen lånar: varje förekomst läses, skrivs med =, op= eller ++/--,
// och ingen lambda fångar den med referens.
bool Checker::unreachedBy(const VarDecl& v, const std::set<const VarDecl*>& named) const {
  const VarDecl* init = nullptr;
  if (v.isConstexpr() ||
      (v.getType().isConstQualified() && !v.getType()->isReferenceType() && v.getAnyInitializer(init) != nullptr &&
       init->hasConstantInitialization() && v.getType()->isScalarType()))
    return !named.contains(&v);
  if (!v.hasLocalStorage() || isa<DecompositionDecl>(v) || v.getType()->isReferenceType()) return false;
  QualType t = v.getType();
  if (!(t->isIntegralOrEnumerationType() || t->isRealFloatingType())) return false;
  if (named.contains(&v)) return false;
  const FunctionDecl* owner = generatorCopy(v) ? lambdaOperator_ : moveFunction_;
  if (owner == nullptr || !owner->hasBody()) return false;
  bool borrowed = false;
  ParentMapContext& pm = v.getASTContext().getParentMapContext();
  std::function<void(const Stmt*)> scan = [&](const Stmt* s) {
    if (s == nullptr || borrowed) return;
    // A contract (PORK_PRE, PORK_POST, PORK_DEPENDS ...) is not run: the
    // reference its helper takes (`depends_result(const T&...)`, a
    // capture by reference in PORK_POST) lends v to nothing (BRZ-4).
    if (const auto* c = dyn_cast<CallExpr>(s))
      if (const FunctionDecl* f = c->getDirectCallee(); f != nullptr && isContractHelper(*f)) return;
    if (const auto* l = dyn_cast<LambdaExpr>(s))
      for (const LambdaCapture& c : l->captures())
        if (c.capturesVariable() && c.getCaptureKind() == LCK_ByRef && c.getCapturedVar() == &v) borrowed = true;
    if (const auto* d = dyn_cast<DeclRefExpr>(s); d != nullptr && d->getDecl() == &v) {
      const Stmt* child = d;
      DynTypedNodeList ps = pm.getParents(*d);
      const Stmt* up = ps.empty() ? nullptr : ps[0].get<Stmt>();
      while (up != nullptr && isa<ParenExpr>(up)) {
        child = up;
        DynTypedNodeList q = pm.getParents(*up);
        up = q.empty() ? nullptr : q[0].get<Stmt>();
      }
      // `return k;` (C++23): k blir först ett xvalue (NoOp), sedan läst.
      // En NoOp utan läsning efter (`const int& r = k`, ett const&-argument)
      // binder en referens: lånad.
      if (const auto* c = dyn_cast_or_null<ImplicitCastExpr>(up); c != nullptr && c->getCastKind() == CK_NoOp &&
                                                                  c->isXValue()) {
        DynTypedNodeList q = pm.getParents(*up);
        up = q.empty() ? nullptr : q[0].get<Stmt>();
      }
      bool ok = false;
      if (const auto* c = dyn_cast_or_null<ImplicitCastExpr>(up); c != nullptr && c->getCastKind() == CK_LValueToRValue)
        ok = true;
      else if (const auto* b = dyn_cast_or_null<BinaryOperator>(up); b != nullptr && b->isAssignmentOp() && b->getLHS() == child)
        ok = true;
      else if (const auto* u = dyn_cast_or_null<UnaryOperator>(up); u != nullptr && u->isIncrementDecrementOp())
        ok = true;
      if (!ok) borrowed = true;
    }
    for (const Stmt* k : s->children()) scan(k);
  };
  scan(owner->getBody());
  return !borrowed;
}

// Default-initiering med den triviala standardkonstruktorn lämnar fälten
// oinitierade (`Vec2 v;`). Värdeinitiering (`Vec2 v{}`, `Vec2()`) nollar.
bool Checker::isUninitializedConstruct(const Expr* e) {
  const auto* ce = dyn_cast<CXXConstructExpr>(e);
  if (ce == nullptr || !ce->getConstructor()->isDefaultConstructor() ||
      !ce->getConstructor()->isTrivial() || ce->requiresZeroInitialization())
    return false;
  // [array.zero]: the library may use a placeholder field, but there
  // are no elements to initialise. A project specialisation can have data.
  const auto* rd = ce->getConstructor()->getParent();
  if (systemStdClass(rd, "std::array") && array_positions::stdArrayLength(rd) == 0) return false;
  return hasFields(ce->getType());
}

// STN-17: the analysis covers only the function's own locals. A plain
// pointer has already passed the loan type check. Its first assignment
// supplies the loans, with the usual joins and null checks thereafter.
Reason Checker::checkUnassigned(const VarDecl& vd) {
  if (analysed_ == nullptr || vd.getInit() != nullptr || vd.getDeclContext() != analysed_)
    return notInitialized(vd);
  QualType t = vd.getType();
  bool pointer = t->isPointerType() && !t->getPointeeType()->isArrayType() &&
                 !t->getPointeeType()->isPointerType() && !t->isFunctionPointerType();
  if (!pointer && !t->isIntegralOrEnumerationType() && !t->isRealFloatingType()) return notInitialized(vd);
  if (maybeUnassigned_.contains(&vd))
    return "local variable '" + localName(vd) + "' may be read before it is assigned";
  unassigned_.insert(&vd);
  return std::nullopt;
}

// En variabel utan initierare som binds till en referens: clangs analys
// räknar ett T&-argument som initiering och slutar följa variabeln, so the
// binding (use, the bound expression) is allowed only where the variable is
// assigned on every path (STN-17, assignedRefs_).
Reason Checker::boundUnassigned(const Path& p, const Expr* use) const {
  const auto* vd = dyn_cast_or_null<VarDecl>(p.root);
  if (vd == nullptr || !unassigned_.contains(vd)) return std::nullopt;
  if (const auto* d = use != nullptr ? dyn_cast<DeclRefExpr>(use->IgnoreParenImpCasts()) : nullptr;
      d != nullptr && d->getDecl() == vd && assignedRefs_.contains(d))
    return std::nullopt;
  return "local variable '" + vd->getNameAsString() + "' without initializer is bound to a reference";
}

bool Checker::isInitialized(const VarDecl& vd) {
  const Expr* init = vd.getInit();
  return init != nullptr && !isUninitializedConstruct(init->IgnoreImplicit());
}

// Namnet i meddelanden; den dolda variabeln i `auto [a, b] = e;` heter `[a, b]`.
std::string Checker::localName(const VarDecl& vd) {
  const auto* dd = dyn_cast<DecompositionDecl>(&vd);
  if (dd == nullptr) return vd.getNameAsString();
  std::string out = "[";
  for (const BindingDecl* b : dd->bindings()) out += (out.size() > 1 ? ", " : "") + b->getNameAsString();
  return out + "]";
}


// STN-39: `const auto r = std::minmax(a, b);` and std::ranges::minmax(a, b)
// with two arguments: std::pair<const T&, const T&> or
// std::ranges::min_max_result<const T&>, T a value type, holding references
// to a and b ([alg.min.max]). Such a local is a loan value: the loan model
// gives it the loans of both arguments (a temporary argument dangles, as
// for std::min). Only this local, initialised directly by the call; the
// type is no loan value elsewhere (a field, a parameter, a return type).
bool Checker::minmaxReferencePair(const VarDecl& vd) {
  if (vd.isStaticLocal() || vd.getType().isVolatileQualified() || vd.getInit() == nullptr) return false;
  const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(vd.getType()->getAsCXXRecordDecl());
  if (spec == nullptr || !pork::library::systemDeclaration(*spec)) return false;
  const std::string tmpl = spec->getSpecializedTemplate()->getQualifiedNameAsString();
  const TemplateArgumentList& args = spec->getTemplateArgs();
  const bool pair = tmpl == "std::pair" && args.size() == 2;
  if (!pair && !(tmpl == "std::ranges::min_max_result" && args.size() == 1)) return false;
  for (const TemplateArgument& a : args.asArray()) {
    if (a.getKind() != TemplateArgument::Type) return false;
    QualType t = a.getAsType();
    if (!t->isLValueReferenceType() || !t->getPointeeType().isConstQualified() ||
        !types_.isValueType(t->getPointeeType()) ||
        !vd.getASTContext().hasSameType(t, args[0].getAsType()))
      return false;
  }
  const Expr* init = vd.getInit()->IgnoreImplicit();
  if (const auto* ce = dyn_cast<CXXConstructExpr>(init); ce != nullptr && ce->getNumArgs() == 1 &&
                                                        ce->getConstructor()->isCopyOrMoveConstructor())
    init = ce->getArg(0)->IgnoreImplicit();
  const auto* call = dyn_cast<CallExpr>(init);
  const FunctionDecl* fd = call != nullptr ? call->getDirectCallee() : nullptr;
  if (fd == nullptr || !inSystemHeader(*fd)) return false;
  // Two arguments a and b; std::ranges::minmax adds its defaulted comp and
  // projection, and a given comparator is a third argument.
  const unsigned first = isa<CXXOperatorCallExpr>(call) ? 1 : 0;
  unsigned given = 0;
  for (unsigned i = first; i < call->getNumArgs(); ++i)
    if (!isa<CXXDefaultArgExpr>(call->getArg(i))) ++given;
  if (given != 2) return false;
  if (!(pair && fd->getQualifiedNameAsString() == "std::minmax") && !(!pair && niebloid(*fd) == "minmax")) return false;
  minmaxLocals_.insert(&vd);
  minmaxCalls_.insert(call);
  return true;
}

// The expressions of such a type that are allowed: the call that
// initialises the local, and the local itself (`r.first`, `r.min`).
bool Checker::minmaxPairExpr(const Expr* e) const {
  e = e->IgnoreImplicit();
  if (const auto* ce = dyn_cast<CXXConstructExpr>(e); ce != nullptr && ce->getNumArgs() == 1 &&
                                                     ce->getConstructor()->isCopyOrMoveConstructor())
    e = ce->getArg(0)->IgnoreImplicit();
  if (minmaxCalls_.contains(e)) return true;
  const auto* dr = dyn_cast<DeclRefExpr>(e->IgnoreParens());
  return dr != nullptr && minmaxLocals_.contains(dyn_cast<VarDecl>(dr->getDecl()));
}

// [ctime.syn] Some libraries add a zone pointer. Keep the aggregate
// private and expose only direct reads and assignments of standard ints.
bool checkedTimeFields(const VarDecl& v, std::set<const MemberExpr*>& checked) {
  const auto* rd = v.getType()->getAsCXXRecordDecl();
  if (!rd || !rd->getIdentifier() || rd->getName() != "tm" || !v.hasLocalStorage() ||
      v.getType().isVolatileQualified() || !v.hasInit())
    return false;
  rd = rd->getDefinition();
  if (!rd || !library::systemDeclaration(*rd) || !rd->isTrivial() || !rd->isAggregate() || rd->isUnion() ||
      (rd->getQualifiedNameAsString() != "tm" && rd->getQualifiedNameAsString() != "std::tm"))
    return false;
  const auto* init = dyn_cast<InitListExpr>(v.getInit());
  if (!init) return false;
  if (init->getSyntacticForm()) init = init->getSyntacticForm();
  if (init->getNumInits() != 0) return false;
  const auto* fd = dyn_cast_or_null<FunctionDecl>(v.getParentFunctionOrMethod());
  if (!fd || !fd->getBody()) return false;
  auto& ctx = v.getASTContext();
  std::set<const MemberExpr*> fields;
  std::function<bool(const Stmt*)> check = [&](const Stmt* s) {
    if (!s) return true;
    if (const auto* l = dyn_cast<LambdaExpr>(s))
      for (const LambdaCapture& c : l->captures())
        if (c.capturesVariable() && c.getCapturedVar() == &v) return false;
    if (const auto* d = dyn_cast<DeclRefExpr>(s)) return d->getDecl() != &v;
    if (const auto* m = dyn_cast<MemberExpr>(s); m && !m->isArrow()) {
      const auto* d = dyn_cast<DeclRefExpr>(m->getBase()->IgnoreParens());
      if (d && d->getDecl() == &v) {
        const auto* f = dyn_cast<FieldDecl>(m->getMemberDecl());
        if (!f || f->getParent() != rd || f->getType().getCanonicalType() != ctx.IntTy) return false;
        auto name = f->getName();
        if (name != "tm_sec" && name != "tm_min" && name != "tm_hour" && name != "tm_mday" &&
            name != "tm_mon" && name != "tm_year" && name != "tm_wday" && name != "tm_yday" && name != "tm_isdst")
          return false;
        auto parents = ctx.getParents(*m);
        if (parents.size() != 1) return false;
        const auto* read = parents[0].get<ImplicitCastExpr>();
        const auto* write = parents[0].get<BinaryOperator>();
        if (!(read && read->getCastKind() == CK_LValueToRValue) &&
            !(write && write->getOpcode() == BO_Assign && write->getLHS() == m))
          return false;
        fields.insert(m);
        return true;
      }
    }
    for (const Stmt* child : s->children())
      if (!check(child)) return false;
    return true;
  };
  if (!check(fd->getBody())) return false;
  checked.insert(fields.begin(), fields.end());
  return true;
}

// STN-71, [alg.min.max]. The list owns a static array. The automatic
// result has no run-time use, including through another constant.
bool staticExtrema(const VarDecl& result) {
  if (!result.isConstexpr() || !result.hasLocalStorage() || !result.hasInit() ||
      result.getType()->isReferenceType() || result.getType().isVolatileQualified() ||
      result.getType().isDestructedType() != QualType::DK_none || result.hasAttr<CleanupAttr>()) return false;
  const auto* call = dyn_cast<CXXOperatorCallExpr>(result.getInit()->IgnoreParenImpCasts());
  if (!call || call->getOperator() != OO_Call || call->getNumArgs() != 4 ||
      !isa<CXXDefaultArgExpr>(call->getArg(2)) || !isa<CXXDefaultArgExpr>(call->getArg(3))) return false;
  const auto* op = call->getDirectCallee();
  const auto* object = dyn_cast<DeclRefExpr>(call->getArg(0)->IgnoreParenImpCasts());
  if (!op || !library::systemDeclaration(*op) || !object || !library::systemDeclaration(*object->getDecl()))
    return false;
  const auto name = trustName(*op);
  const bool pointers = name == "std::ranges::minmax_element";
  if (!pointers && name != "std::ranges::minmax") return false;
  const Expr* arg = call->getArg(1)->IgnoreParenImpCasts();
  if (const auto* copy = dyn_cast<CXXConstructExpr>(arg)) {
    if (pointers || !copy->getConstructor()->isCopyConstructor() || !copy->getConstructor()->isTrivial() ||
        copy->getNumArgs() != 1) return false;
    arg = copy->getArg(0)->IgnoreParenImpCasts();
  }
  const auto* ref = dyn_cast<DeclRefExpr>(arg);
  const auto* list = ref ? dyn_cast<VarDecl>(ref->getDecl()) : nullptr;
  const auto* array = list ? staticListArray(*list) : nullptr;
  const auto* fd = dyn_cast_or_null<FunctionDecl>(result.getParentFunctionOrMethod());
  if (!array || !array->getNumInits() || !fd || !fd->getBody() || list->getParentFunctionOrMethod() != fd)
    return false;
  auto& ctx = result.getASTContext();
  // Built-in floating-point comparison need not order a list containing NaN.
  for (const Expr* item : array->inits()) {
    if (!item->getType()->isRealFloatingType()) continue;
    Expr::EvalResult r;
    if (!item->EvaluateAsRValue(r, ctx, /*InConstantContext=*/true) || !r.Val.isFloat() || r.Val.getFloat().isNaN())
      return false;
  }
  if (!ctx.hasSameUnqualifiedType(call->getType(), result.getType()) || !result.hasConstantInitialization())
    return false;
  const auto* value = result.evaluateValue();
  if (!value || !value->isStruct() || value->getStructNumFields() != 2) return false;
  const auto* backing = cast<CXXStdInitializerListExpr>(list->getInit()->IgnoreImplicit());
  for (unsigned i = 0; i < 2; ++i) {
    const auto& field = value->getStructField(i);
    if (!pointers) {
      if (!field.isInt() && !field.isFloat()) return false;
    } else if (!field.isLValue() || field.getLValueBase().dyn_cast<const Expr*>() != backing->getSubExpr()->IgnoreParens() ||
               !field.hasLValuePath() || field.isLValueOnePastTheEnd() || field.getLValuePath().size() != 1 ||
               field.getLValuePath()[0].getAsArrayIndex() >= array->getNumInits()) {
      return false;
    }
  }

  // StaticAssertDecl is a declaration. Walking statement children alone
  // would miss a test of pointer identity in the assertion itself.
  struct Reads : DynamicRecursiveASTVisitor {
    const VarDecl* var = nullptr;
    bool indirect = false, assertion = false, read = false;
    bool VisitLambdaExpr(LambdaExpr* le) override {
      for (const auto& cap : le->captures())
        if (cap.capturesVariable() && cap.getCapturedVar() == var) return false;
      return true;
    }
    bool TraverseStaticAssertDecl(StaticAssertDecl* d) override {
      bool old = assertion;
      assertion = true;
      bool ok = DynamicRecursiveASTVisitor::TraverseStaticAssertDecl(d);
      assertion = old;
      return ok;
    }
    const Expr* parent(const Expr* e) {
      auto ps = var->getASTContext().getParents(*e);
      return ps.size() == 1 ? ps[0].get<Expr>() : nullptr;
    }
    bool VisitDeclRefExpr(DeclRefExpr* e) override {
      if (e->getDecl() != var) return true;
      if (!assertion) return false;
      const auto* m = dyn_cast_or_null<MemberExpr>(parent(e));
      if (!m || m->isArrow() || !isa<FieldDecl>(m->getMemberDecl())) return false;
      const auto* load = dyn_cast_or_null<ImplicitCastExpr>(parent(m));
      if (!load || load->getCastKind() != CK_LValueToRValue) return false;
      if (indirect) {
        const auto* deref = dyn_cast_or_null<UnaryOperator>(parent(load));
        if (!deref || deref->getOpcode() != UO_Deref) return false;
        load = dyn_cast_or_null<ImplicitCastExpr>(parent(deref));
        if (!load || load->getCastKind() != CK_LValueToRValue) return false;
      }
      read = true;
      return load->getType()->isArithmeticType();
    }
  } uses;
  uses.var = &result;
  uses.indirect = pointers;
  return uses.TraverseStmt(fd->getBody()) && uses.read;
}

namespace {

// STN-71: an empty braced list calls the default constructor. An
// ordinary list extends the lifetime of its backing array to the local.
bool bracedList(const Expr* init) {
  if (isa_and_nonnull<CXXStdInitializerListExpr>(init)) return true;
  const auto* c = dyn_cast_or_null<CXXConstructExpr>(init);
  return c && c->isListInitialization() && c->getConstructor()->isDefaultConstructor();
}

// Only direct reads, a copy (including a by-value argument), and the
// implicit range-for binding. In particular never expose a writable alias.
bool listOnlyRead(const VarDecl& v) {
  const auto* fd = dyn_cast_or_null<FunctionDecl>(v.getParentFunctionOrMethod());
  if (!fd || !fd->getBody()) return false;
  ASTContext& ctx = v.getASTContext();
  std::function<bool(const Stmt*)> check = [&](const Stmt* s) {
    if (!s) return true;
    if (const auto* ds = dyn_cast<DeclStmt>(s); v.isStaticLocal() && ds && ds->isSingleDecl())
      if (const auto* result = dyn_cast<VarDecl>(ds->getSingleDecl()); result && staticExtrema(*result)) return true;
    if (const auto* l = dyn_cast<LambdaExpr>(s))
      for (const LambdaCapture& c : l->captures())
        if (c.capturesVariable() && c.getCapturedVar() == &v) return false;
    if (const auto* d = dyn_cast<DeclRefExpr>(s); d && d->getDecl() == &v) {
      for (;;) {
        auto parents = ctx.getParents(*s);
        if (parents.size() != 1) return false;
        if (const auto* b = parents[0].get<VarDecl>()) {
          if (!b->isImplicit() || !b->getType()->isReferenceType() || !b->getName().starts_with("__range"))
            return false;
          if (!v.isStaticLocal()) return true;
          // Only a copy of the element can leave a static list.
          auto ds = ctx.getParents(*b);
          const auto* decl = ds.size() == 1 ? ds[0].get<DeclStmt>() : nullptr;
          if (!decl) return false;
          auto loop = ctx.getParents(*decl);
          const auto* rf = loop.size() == 1 ? loop[0].get<CXXForRangeStmt>() : nullptr;
          return rf && rf->getRangeStmt() == decl && rf->getLoopVariable()->getType()->isArithmeticType();
        }
        const auto* e = parents[0].get<Expr>();
        if (!e) return false;
        if (isa<ParenExpr>(e) || (isa<ImplicitCastExpr>(e) && cast<ImplicitCastExpr>(e)->getCastKind() == CK_NoOp)) {
          s = e;
          continue;
        }
        if (const auto* c = dyn_cast<CXXConstructExpr>(e))
          return !v.isStaticLocal() && c->getConstructor()->isCopyConstructor() &&
                 ctx.hasSameUnqualifiedType(c->getType(), v.getType());
        const auto* m = dyn_cast<MemberExpr>(e);
        const auto* md = m ? dyn_cast<CXXMethodDecl>(m->getMemberDecl()) : nullptr;
        return md && md->isConst() && md->getIdentifier() &&
               (md->getName() == "size" ||
                (!v.isStaticLocal() && (md->getName() == "begin" || md->getName() == "end")));
      }
    }
    for (const Stmt* child : s->children())
      if (!check(child)) return false;
    return true;
  };
  return check(fd->getBody());
}

bool localList(const VarDecl& v, const Expr* init) {
  if (!init || v.isStaticLocal() || v.getType()->isReferenceType() || v.getType().isVolatileQualified()) return false;
  if (!v.getType().isConstQualified() && !listOnlyRead(v)) return false;
  if (bracedList(init)) return true;
  const auto* c = dyn_cast<CXXConstructExpr>(init);
  if (!c || !c->getConstructor()->isCopyConstructor()) return false;
  const auto* d = dyn_cast<DeclRefExpr>(c->getArg(0)->IgnoreParenImpCasts());
  const auto* source = d ? dyn_cast<VarDecl>(d->getDecl()) : nullptr;
  if (isa_and_nonnull<ParmVarDecl>(source) && source->getParentFunctionOrMethod() == v.getParentFunctionOrMethod() &&
      TypeRules::readOnlyListReference(source->getType()))
    return true;
  return source && source->hasLocalStorage() && !isa<ParmVarDecl>(source) && !source->getType()->isReferenceType() &&
         source->hasInit() && bracedList(source->getInit()->IgnoreImplicit());
}

}  // namespace

// [re.regex] Only default ECMAScript syntax, with literal ASCII atoms
// and flat capture groups. Do not run a host regex engine on user text.
static bool simplePattern(const Expr* e) {
  const auto* lit = dyn_cast<StringLiteral>(e->IgnoreParenImpCasts());
  if (!lit || !lit->isOrdinary()) return false;
  bool group = false;
  for (char c : lit->getString()) {
    if (c == '(' && !group) group = true;
    else if (c == ')' && group) group = false;
    else if (!(('a' <= c && c <= 'z') || ('A' <= c && c <= 'Z') || ('0' <= c && c <= '9')))
      return false;
  }
  return !group;
}

namespace {
// STN-171. Prove a closed sequence of local matches in statement order.
// A null source means not ready. After a search, even a failed one, keep
// the source for every possible matched subrange. No operation here needs
// success. The only text result allowed to leave the block is an owning copy.
struct MatchBlock {
  std::set<const VarDecl*> texts, patterns;
  std::map<const VarDecl*, const VarDecl*> results, parts;
  std::map<const Expr*, const VarDecl*> loans;
  std::set<const Expr*> checked;

  static bool named(const VarDecl& v, llvm::StringRef name) {
    const auto* td = v.getType()->getAs<TypedefType>();
    return td && td->getDecl()->getName() == name && library::inStdNamespace(*td->getDecl()) &&
           library::systemDeclaration(*td->getDecl());
  }

  static const VarDecl* local(const Expr* e) {
    const auto* dr = dyn_cast<DeclRefExpr>(e->IgnoreParenImpCasts());
    return dr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
  }

  static bool index(const Expr* e) {
    return isa<CXXDefaultArgExpr>(e) || isa<IntegerLiteral>(e->IgnoreParenImpCasts());
  }

  const VarDecl* part(const Expr* e) {
    if (auto it = parts.find(local(e)); it != parts.end()) return it->second;
    const auto* call = dyn_cast<CallExpr>(e->IgnoreParenImpCasts());
    const auto* fd = call ? call->getDirectCallee() : nullptr;
    if (!fd || !library::systemDeclaration(*fd)) return nullptr;
    const Expr* base = nullptr;
    if (const auto* op = dyn_cast<CXXOperatorCallExpr>(call)) {
      if (op->getOperator() != OO_Subscript || op->getNumArgs() != 2 || !index(op->getArg(1))) return nullptr;
      base = op->getArg(0);
    } else {
      const auto* mc = dyn_cast<CXXMemberCallExpr>(call);
      if (!mc || call->getNumArgs() || !fd->getIdentifier() ||
          (fd->getName() != "prefix" && fd->getName() != "suffix"))
        return nullptr;
      base = mc->getImplicitObjectArgument();
    }
    const auto it = results.find(local(base));
    if (it == results.end() || !it->second) return nullptr;
    loans[call] = it->second;
    return it->second;
  }

  bool declaration(const VarDecl& v) {
    if (!v.hasLocalStorage() || v.getType().isVolatileQualified() || v.getType()->isReferenceType() || !v.hasInit())
      return false;
    const auto* ctor = dyn_cast<CXXConstructExpr>(v.getInit()->IgnoreImplicit());
    if (!ctor || !library::systemDeclaration(*ctor->getConstructor())) return false;
    if (named(v, "string")) {
      if (!results.empty() || !v.getType().isConstQualified() || ctor->getNumArgs() != 2 ||
          !isa<StringLiteral>(ctor->getArg(0)->IgnoreParenImpCasts()) || !isa<CXXDefaultArgExpr>(ctor->getArg(1)))
        return false;
      texts.insert(&v);
      return true;
    }
    if (named(v, "regex")) {
      if (ctor->getNumArgs() != 2 || !isa<CXXDefaultArgExpr>(ctor->getArg(1)) ||
          !simplePattern(ctor->getArg(0)))
        return false;
      patterns.insert(&v);  // localRegex separately checks traits and records assumptions.
      return true;
    }
    if (named(v, "smatch") && ctor->getNumArgs() == 0) {
      results[&v] = nullptr;
    } else {
      if (!ctor->getConstructor()->isCopyConstructor() || ctor->getNumArgs() != 1) return false;
      const Expr* from = ctor->getArg(0);
      if (auto it = results.find(local(from)); it != results.end()) {
        results[&v] = it->second;
      } else if (const VarDecl* source = part(from)) {
        parts[&v] = source;
      } else {
        return false;
      }
    }
    checked.insert(v.getInit());
    return true;
  }

  bool search(const CallExpr& call) {
    const auto* fd = call.getDirectCallee();
    if (!fd || !library::systemDeclaration(*fd) || !library::inStdNamespace(*fd) || !fd->getIdentifier() ||
        (fd->getName() != "regex_search" && fd->getName() != "regex_match") ||
        !isa<DeclRefExpr>(call.getCallee()->IgnoreParenImpCasts()) ||
        call.getNumArgs() != 4 || !isa<CXXDefaultArgExpr>(call.getArg(3)))
      return false;
    const VarDecl* source = local(call.getArg(0));
    auto it = results.find(local(call.getArg(1)));
    if (!texts.contains(source) || it == results.end() || !patterns.contains(local(call.getArg(2)))) return false;
    it->second = source;  // copies of the old result keep their own source
    loans[&call] = source;
    checked.insert(&call);
    return true;
  }

  bool observer(const Expr* e) {
    const auto* call = e ? dyn_cast<CXXMemberCallExpr>(e->IgnoreImplicit()) : nullptr;
    const auto* md = call ? call->getMethodDecl() : nullptr;
    if (!md || !md->isConst() || !md->getIdentifier() || !library::systemDeclaration(*md)) return false;
    const Expr* base = call->getImplicitObjectArgument();
    const auto name = md->getName();
    if (auto it = results.find(local(base)); it != results.end()) {
      if (name != "ready" && !it->second) return false;
      if (name == "str") {
        if (call->getNumArgs() != 1 || !index(call->getArg(0))) return false;
      } else if (call->getNumArgs() || (name != "ready" && name != "size" && name != "empty")) {
        return false;
      }
    } else if (name != "str" || call->getNumArgs() || !part(base)) {
      return false;
    }
    checked.insert(call);
    return true;
  }

  bool check(const FunctionDecl& fd) {
    const auto* body = dyn_cast_or_null<CompoundStmt>(fd.getBody());
    if (!body || fd.getReturnType()->isReferenceType()) return false;
    for (const Stmt* s : body->body()) {
      if (const auto* ds = dyn_cast<DeclStmt>(s)) {
        const auto* v = ds->isSingleDecl() ? dyn_cast<VarDecl>(ds->getSingleDecl()) : nullptr;
        if (!v || !declaration(*v)) return false;
      } else if (const auto* call = dyn_cast<CallExpr>(s)) {
        if (!search(*call)) return false;
      } else if (const auto* ret = dyn_cast<ReturnStmt>(s)) {
        if (!observer(ret->getRetValue())) return false;
      } else {
        return false;
      }
    }
    return !results.empty();
  }
};
}  // namespace

// Reconstruct the loan at the observation, before any later search can
// change the result. The function checker separately validates the pattern.
const VarDecl* matchSource(const FunctionDecl& fd, const Expr* e) {
  const auto* call = dyn_cast<CallExpr>(e);
  const auto* callee = call ? call->getDirectCallee() : nullptr;
  if (!callee) return nullptr;
  if (e->isGLValue()) {
    const auto* rd = e->getType()->getAsCXXRecordDecl();
    if (!rd || !rd->getIdentifier() || rd->getName() != "sub_match") return nullptr;
  } else if (!callee->getIdentifier() || (callee->getName() != "regex_search" && callee->getName() != "regex_match")) {
    return nullptr;
  }
  MatchBlock block;
  if (!block.check(fd)) return nullptr;
  auto it = block.loans.find(e);
  return it == block.loans.end() ? nullptr : it->second;
}

// Record the exact calls so no other receiver gains permission. Reject
// aliases, captures and mutations even when the object itself is const.
bool Checker::localRegex(const VarDecl& v) {
  const auto* rd = dyn_cast_or_null<ClassTemplateSpecializationDecl>(v.getType()->getAsCXXRecordDecl());
  if (!rd || !systemStdClass(rd, "std::basic_regex") || v.getType().isVolatileQualified()) return false;
  const auto args = rd->getTemplateArgs().asArray();
  if (args.size() != 2 || args[0].getKind() != TemplateArgument::Type || args[1].getKind() != TemplateArgument::Type ||
      args[0].getAsType().getCanonicalType() != v.getASTContext().CharTy)
    return false;
  const auto* traits = dyn_cast_or_null<ClassTemplateSpecializationDecl>(args[1].getAsType()->getAsCXXRecordDecl());
  if (!traits || !systemStdClass(traits, "std::regex_traits") || traits->getTemplateArgs().size() != 1 ||
      traits->getTemplateArgs()[0].getKind() != TemplateArgument::Type ||
      traits->getTemplateArgs()[0].getAsType().getCanonicalType() != v.getASTContext().CharTy)
    return false;
  const auto* init = v.hasInit() ? dyn_cast<CXXConstructExpr>(v.getInit()->IgnoreImplicit()) : nullptr;
  if (!init || !library::systemDeclaration(*init->getConstructor()) || init->getConstructor()->getParent() != rd ||
      !rd->getDestructor() || !library::systemDeclaration(*rd->getDestructor()))
    return false;
  if (init->getNumArgs() != 0 &&
      (init->getNumArgs() != 2 || !isa<CXXDefaultArgExpr>(init->getArg(1)) ||
       !constCharPointer(init->getConstructor()->getParamDecl(0)->getType()) || !simplePattern(init->getArg(0))))
    return false;
  const auto* fd = dyn_cast_or_null<FunctionDecl>(v.getParentFunctionOrMethod());
  if (!fd || !fd->getBody()) return false;
  std::function<bool(const Stmt*)> check = [&](const Stmt* s) {
    if (!s) return true;
    if (const auto* call = dyn_cast<CallExpr>(s); call && regexObservers_.contains(call)) return true;
    if (const auto* l = dyn_cast<LambdaExpr>(s))
      for (const LambdaCapture& c : l->captures())
        if (c.capturesVariable() && c.getCapturedVar() == &v) return false;
    if (const auto* d = dyn_cast<DeclRefExpr>(s)) return d->getDecl() != &v;
    if (const auto* call = dyn_cast<CXXMemberCallExpr>(s); call && call->getNumArgs() == 0) {
      const auto* m = dyn_cast<MemberExpr>(call->getCallee()->IgnoreParens());
      const auto* md = m ? dyn_cast<CXXMethodDecl>(m->getMemberDecl()) : nullptr;
      if (md && !m->isArrow() && md->getParent() == rd && md->isConst() && md->getIdentifier() &&
          md->getName() == "mark_count" && library::systemDeclaration(*md)) {
        const auto* d = dyn_cast<DeclRefExpr>(m->getBase()->IgnoreParenImpCasts());
        if (d && d->getDecl() == &v) {
          regexObservers_.insert(call);
          return true;
        }
      }
    }
    for (const Stmt* child : s->children())
      if (!check(child)) return false;
    return true;
  };
  if (!check(fd->getBody())) return false;
  callees_.emplace("input:std::locale", Callee{"std::locale", "input std::locale", true, ""});
  if (init->getNumArgs() != 0)
    callees_.emplace("throws:std::regex_error", Callee{"std::regex_error", "throws std::regex_error", true, ""});
  return true;
}

Reason Checker::declStmt(const DeclStmt* ds) {
  for (const Decl* d : ds->decls()) {
    // typedef/using-alias: bara ett namn, utom när typen har en VLA-gräns.
    // Gränsen utvärderas när körningen når deklarationen (C17 6.7.8p3,
    // GNU C++), även om typen aldrig används (STN-14).
    if (const auto* td = dyn_cast<TypedefNameDecl>(d)) {
      if (td->getUnderlyingType()->isVariablyModifiedType())
        return "local type alias '" + td->getNameAsString() + "' has a variable length array bound";
      continue;
    }
    if (isa<StaticAssertDecl>(d)) continue;  // STN-64: bara kompileringstid
    // STN-81: `using std::swap;`, `using namespace std;`: bara namnuppslagning;
    // anropen granskas med den funktion clang valde.
    if (isa<UsingDecl, UsingDirectiveDecl>(d)) continue;
    // a local enumeration or namespace alias is only names; an
    // enumerator's value is a constant.
    if (isa<EnumDecl, NamespaceAliasDecl, UsingEnumDecl>(d)) continue;
    if (localDataStruct(*d)) continue;  // STN-14: en lokal struct som bara är data
    // a local class definition with member functions, bases or
    // default member initialisers: it sees no automatic variable of the
    // function ([class.local]), so it is an ordinary class whose member
    // functions are checked as any other (as callees where used).
    // A local union definition is a type too: a variable of it is checked
    // as any union (STN-268), also in C.
    if (const auto* rd = dyn_cast<RecordDecl>(d); rd != nullptr && rd->isUnion() && rd->isThisDeclarationADefinition())
      continue;
    if (const auto* rd = dyn_cast<CXXRecordDecl>(d);
        rd != nullptr && rd->isThisDeclarationADefinition() && !rd->isLambda())
      continue;
    const auto* vd = dyn_cast<VarDecl>(d);
    if (vd == nullptr)
      return std::string("unsupported local declaration: ") + d->getDeclKindName();
    if (staticExtrema(*vd)) continue;
    if (selfLocks_.contains(vd)) continue;  // STN-238
    // STN-14: a variable length array (`int a[n];`, a GNU extension in
    // C++; [dcl.array]/1 asks for a constant bound). Its size is decided
    // when execution reaches it and may be zero, negative or too large for
    // the stack; std::vector, or std::array with a bound, says the same
    // with a size the program can check.
    // In C it is the language's own (optional since C11), with the same
    // run-time size.
    if (vd->getType()->isVariablyModifiedType())
      return "local variable '" + localName(*vd) + "' of type " + types_.typeName(vd->getType()) +
             (types_.context().getLangOpts().CPlusPlus
                  ? " is a variable length array (a compiler extension, not C++): its size is decided at run time; "
                    "use std::vector, or std::array with a bound"
                  : " is a variable length array: its size is decided at run time; use an array of constant size "
                    "with a bound");
    // STN-75: en statisk lokal konstant (`static constexpr int t[3] = {...};`)
    // initieras av kompilatorn och ändras aldrig: som en konstant global.
    // Bara med trivial destruktor (inget körs vid programmets slut).
    if (!vd->hasLocalStorage()) {
      if (lockedStatic(*vd)) continue;  // STN-238 (experiment)
      if (staticListArray(*vd)) {
        if (!listOnlyRead(*vd)) return "static constexpr initializer_list requires size, by-value iteration or constant extrema for static_assert";
        if (auto w = types_.whyNotListElement(vd->getType())) return *w;
        if (auto r = expr(vd->getInit()->IgnoreImplicit())) return r;
        constantStatics_.insert(vd);
        continue;
      }
      QualType t = vd->getType();
      bool constant = !t->isReferenceType() && !staticVariable(*vd) &&
                      (types_.isValueType(t) || types_.isOwnedArray(t)) &&
                      t.isDestructedType() == QualType::DK_none;
      // STN-99: en const värdetyp med konstant initiering (en tom std::vector
      // som returneras när inget annat finns): ingen kod vid första anropet,
      // aldrig ändrad. Destruktorn körs vid programmets slut.
      bool sentinel = !constant && !t->isReferenceType() && t.isConstQualified() &&
                      types_.isValueType(t) && vd->hasConstantInitialization();
      // A const table of a value type built on first use by the library's
      // code only (libraryInitializedConstant): initialized once, never
      // changed, and its initializer cannot come back to this function.
      if (!constant && !sentinel && libraryInitializedConstant(*vd)) sentinel = true;
      if (!constant && !sentinel) return "local variable '" + localName(*vd) + "' has static storage";
      if (sentinel) {
        if (auto r = destroyed(t)) return r;
        if (auto r = expr(vd->getInit())) return r;
        constantStatics_.insert(vd);
      }
      continue;
    }
    if (vd->hasAttr<CleanupAttr>())  // STN-14: en funktion körs vid blockets slut
      return "local variable '" + localName(*vd) + "' has a cleanup function";
    if (checkedTimeFields(*vd, timeFields_)) continue;
    // STN-170 del 1, STN-171: en lokal std::ofstream, std::ostringstream,
    // std::ifstream eller std::istringstream.
    // Bara när typen inte redan är en värdetyp genom en trust-fil (`type
    // std::basic_ostringstream`): då gäller de vanliga reglerna, och
    // lånemodellen följer t.ex. `view()`.
    // [rand.device]: a local std::random_device reads the operating system,
    // like std::cin: its construction and its members are input, not a
    // value type.
    // STN-202: a local std::function that borrows: called, tested or handed
    // to a std::function parameter of the program's own function, as the
    // lambda it holds would be.
    if (auto [le, conversion] = borrowingFunctionLocal(*vd);
        le != nullptr && types_.borrowingClosure(*le->getLambdaClass())) {
      if (le->getLambdaClass()->getDependentLambdaCallOperator() != nullptr)
        return "std::function '" + localName(*vd) + "' holds a generic lambda that captures by reference";
      if (auto r = captures(*le)) return r;
      lambdas_[vd] = le;
      functionLocals_.insert(vd);
      callbackConversions_.insert(conversion);
    }
    if (regexObservers_.empty() && (MatchBlock::named(*vd, "smatch") || MatchBlock::named(*vd, "regex"))) {
      const auto* parent = dyn_cast_or_null<FunctionDecl>(vd->getParentFunctionOrMethod());
      MatchBlock block;
      if (parent && block.check(*parent)) regexObservers_.insert(block.checked.begin(), block.checked.end());
    }
    if (vd->hasInit() && regexObservers_.contains(vd->getInit()) && isa<CXXConstructExpr>(vd->getInit()->IgnoreImplicit()))
      continue;
    if (localRegex(*vd)) continue;
    if (randomDevice(vd->getType())) {
      if (auto r = randomDeviceLocal(*vd)) return r;
      continue;
    }
    // STN-206: a local std::jthread; STN-249: a std::thread joined on every path.
    if (isTaskThread(vd->getType())) {
      if (auto r = jthreadLocal(*vd)) return r;
      continue;
    }
    // STN-210: a local std::vector<std::jthread>.
    if (jthreadVector(vd->getType())) {
      if (auto r = jthreadVectorLocal(*vd)) return r;
      continue;
    }
    if (localStacktrace(*vd)) continue;
    // STN-190: a vector of futures from std::async, emptied by one range-for.
    if (!futureVectorElement(vd->getType()).isNull()) {
      if (auto r = futureVectorLocal(*vd)) return r;
      continue;
    }
    if (std::string kind = localStreamType(vd->getType()); !kind.empty() && types_.whyNotValue(vd->getType())) {
      if (auto r = streamLocal(*vd, kind)) return r;
      continue;
    }
    if (systemStdClass(vd->getType()->getAsCXXRecordDecl(), "std::locale") && !vd->getType().isVolatileQualified() &&
        vd->hasLocalStorage() && classicLocale(vd->getInit())) {
      classicLocales_.insert(vd);
      continue;
    }
    // STN-203: a local pointer given only names of functions, and called.
    if (localFunctionPointer(*vd)) {
      if (auto r = functionPointerLocal(*vd)) return r;
      continue;
    }
    if (auto r = destroyed(vd->getType())) return r;  // STN-68: vid blockets slut
    if (systemStdClass(vd->getType()->getAsCXXRecordDecl(), "std::counted_iterator") &&
        !countedTraversal(*ds, *vd))
      return "cannot establish a bounded std::counted_iterator traversal (STN-35)";
    // STN-187: `std::vector<std::string> args(argv, argv + argc);` copies the
    // command line ([basic.start.main]/2: argv[0..argc) are NTMBS); the
    // form was checked with the parameters (argvCopyOf).
    if (vd == argvCopy_) {
      callees_.emplace("input:argv", Callee{"argv", "input argv", true, ""});
      continue;
    }
    // STN-225: the closure a function returns (`auto f = add_one(y);`): an
    // object that borrows what its captures refer to, as the loan model
    // says; it can only be called.
    if (const CXXRecordDecl* rd = vd->getType()->getAsCXXRecordDecl();
        rd != nullptr && rd->isLambda() && types_.returnedClosure(*rd) && vd->getInit() != nullptr &&
        !isa<LambdaExpr>(vd->getInit()->IgnoreImplicit())) {
      const Expr* src = vd->getInit()->IgnoreImplicit();
      for (;;) {
        if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(src)) src = m->getSubExpr()->IgnoreImplicit();
        else if (const auto* ce = dyn_cast<CXXConstructExpr>(src);
                 ce != nullptr && ce->getNumArgs() == 1 && ce->getConstructor()->isCopyOrMoveConstructor() &&
                 isa<MaterializeTemporaryExpr, CXXBindTemporaryExpr>(ce->getArg(0)->IgnoreImpCasts()))
          src = ce->getArg(0)->IgnoreImplicit();
        else break;
      }
      const auto* call = dyn_cast<CallExpr>(src);
      if (call == nullptr || call->getDirectCallee() == nullptr || isa<CXXOperatorCallExpr>(call))
        return "local variable '" + localName(*vd) +
               "' of lambda type must be initialized with a lambda or with a call of a function that returns one "
               "(STN-225)";
      if (vd->getType().isVolatileQualified() || vd->isStaticLocal())
        return "local variable '" + localName(*vd) + "' has type " + types_.typeName(vd->getType()) +
               " (a returned closure only as an automatic local, STN-225)";
      returnedClosures_.insert(vd);
      initializing_ = vd;
      Reason r = effectAllowed(vd->getInit());
      initializing_ = nullptr;
      if (r) return r;
      continue;
    }
    if (const CXXRecordDecl* rd = vd->getType()->getAsCXXRecordDecl();
        rd != nullptr && rd->isLambda() &&
        !(types_.valueClosure(*rd) && vd->getInit() != nullptr &&
          !isa<LambdaExpr>(vd->getInit()->IgnoreImplicit()))) {  // an ordinary value
      if (auto r = lambdaVariable(*vd)) return r;
      continue;
    }
    // STN-71: only an unchanged binding preserves the array lifetime.
    if (TypeRules::initializerListElement(vd->getType())) {
      const Expr* init = vd->getInit() != nullptr ? vd->getInit()->IgnoreImplicit() : nullptr;
      if (!localList(*vd, init))
        return "local variable '" + localName(*vd) + "' has type " + types_.typeName(vd->getType()) +
               " (std::initializer_list requires a read-only local from braces or a direct copy of one)";
      if (auto w = types_.whyNotListElement(vd->getType()))
        return "local variable '" + localName(*vd) + "' has type " + types_.typeName(vd->getType()) + *w;
      if (auto r = expr(init)) return r;
      continue;
    }
    // Lånevärde (iterator, vy, pair med en iterator): lånemodellen följer
    // lånen; här granskas bara initieraren som vanligt.
    // STN-39: also a local initialised directly by std::minmax(a, b) or
    // std::ranges::minmax(a, b), a pair of const references to a and b.
    if (!vd->getType()->isReferenceType() && !types_.isValueType(vd->getType()) &&
        (types_.isLoanValue(vd->getType()) || minmaxReferencePair(*vd))) {
      if (!isInitialized(*vd)) {
        if (auto r = checkUnassigned(*vd)) return r;
        continue;
      }
      initializing_ = vd;
      Reason r = effectAllowed(vd->getInit());
      initializing_ = nullptr;
      if (r) return r;
      // STN-39: `auto [end, ec] = std::from_chars(...)`.
      if (const auto* dd = dyn_cast<DecompositionDecl>(vd))
        if (auto b = decomposition(*dd)) return b;
      continue;
    }
    // STN-75: en lokal ägd array ska vara initierad i deklarationen; varje
    // element granskas (också de som fylls i implicit).
    if (vd->getType()->isConstantArrayType()) {
      if (auto w = types_.whyNotOwnedArray(vd->getType()))
        return "local variable '" + localName(*vd) + "' has type " + types_.typeName(vd->getType()) + *w;
      if (vd->getInit() == nullptr) {
        if (outInitStructs_.contains(vd)) continue;  // skrivs helt före varje läsning
        return notInitialized(*vd);
      }
      initializing_ = vd;
      Reason r = arrayElements(vd->getInit());
      initializing_ = nullptr;
      if (r) return r;
      continue;
    }
    // Lokal referens: T& eller const T& till en värdetyp eller en ägd array
    // (se bindReference).
    QualType value = vd->getType();
    const auto* ref = value->getAs<LValueReferenceType>();
    if (ref != nullptr) value = ref->getPointeeType();
    // `const Base& b = d;`: a const reference to a polymorphic class, bound
    // to a variable of the function (a local or a parameter, maybe
    // converted to the base), as a parameter `const Base&` is (STN-50): the
    // variable is in scope where b is declared, so it outlives b, and a call
    // through b dispatches as through the parameter.
    bool polymorphicAlias = false;
    if (ref != nullptr && value.isConstQualified() && value->getAsCXXRecordDecl() != nullptr &&
        value->getAsCXXRecordDecl()->hasDefinition() && value->getAsCXXRecordDecl()->getDefinition()->isPolymorphic()) {
      const Expr* init = vd->getInit();
      if (const auto* w = dyn_cast_or_null<ExprWithCleanups>(init)) init = w->getSubExpr();
      while (const auto* ic = dyn_cast_or_null<ImplicitCastExpr>(init != nullptr ? init->IgnoreParens() : nullptr)) {
        if (ic->getCastKind() != CK_NoOp && ic->getCastKind() != CK_DerivedToBase &&
            ic->getCastKind() != CK_UncheckedDerivedToBase)
          break;
        init = ic->getSubExpr();
      }
      const auto* dr = dyn_cast_or_null<DeclRefExpr>(init != nullptr ? init->IgnoreParens() : nullptr);
      const auto* target = dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
      polymorphicAlias = target != nullptr && target->hasLocalStorage() && !target->isStaticLocal() &&
                         target->getDeclContext() == vd->getDeclContext() && init->isLValue();
    }
    if (auto w = ref != nullptr && value->isConstantArrayType() ? types_.whyNotOwnedArray(value)
                                                                : types_.whyNotValue(value);
        w && !polymorphicAlias && !(ref == nullptr && (types_.polymorphicValue(value) || roots_.contains(vd)))) {
      // A lock guard outside the one form that holds a lock (STN-238): say
      // so, not what the mutex is made of.
      if (const auto* rd = value->getAsCXXRecordDecl(); ref == nullptr && rd != nullptr) {
        std::string name = rd->getQualifiedNameAsString();
        for (const char* guard : {"std::lock_guard", "std::scoped_lock", "std::unique_lock", "std::shared_lock"})
          if (name == guard)
            return "local variable '" + localName(*vd) + "' of type " + name +
                   " locks a mutex that is not the mutex field of a self-locking class in one of its member "
                   "functions (STN-238)";
      }
      return "local variable '" + localName(*vd) + "' has type " +
             types_.typeName(vd->getType()) + *w;
    }
    if (!isInitialized(*vd)) {
      if (outInitStructs_.contains(vd)) continue;  // skrivs före varje läsning (localInitialization)
      if (auto r = checkUnassigned(*vd)) return r;
      continue;
    }
    // `int& v = vec[1].age_;`: accessorn i roten är en skrivning till
    // behållaren (en väg), som `vec[1].age_ = 3;` (STN-37), inte ett anrop
    // med sidoeffekt inuti initieraren.
    if (ref != nullptr && !value.isConstQualified()) {
      const Expr* init = vd->getInit();
      if (const auto* w = dyn_cast<ExprWithCleanups>(init)) init = w->getSubExpr();
      init = stripNoOp(init);
      if (accessorObject(init) == nullptr && accessorRoot(init) != nullptr && pathOf(init)) markWrite(init);
    }
    // `const auto& e = *c.begin();`, `const auto& e = c.find(k)->second;`:
    // en const-referens läser bara genom åtkomsten (std.txt: access), som
    // `int e = *c.begin();`. Anropet ändrar inte c; att referensen förblir
    // giltig avgör lånemodellen (bindReference).
    if (ref != nullptr && value.isConstQualified()) {
      const Expr* init = vd->getInit();
      if (const auto* w = dyn_cast<ExprWithCleanups>(init)) init = w->getSubExpr();
      markRead(stripNoOp(init));
    }
    initializing_ = vd;
    Reason r = effectAllowed(vd->getInit());
    initializing_ = nullptr;
    if (r) return r;
    if (ref != nullptr)
      if (auto b = bindReference(*vd)) return b;
    if (const auto* dd = dyn_cast<DecompositionDecl>(vd))
      if (auto b = decomposition(*dd)) return b;
  }
  return std::nullopt;
}

// STN-84: `auto [a, b] = e;`. Den dolda variabeln (dd) är granskad ovan som
// en vanlig lokal, kopia eller referens. Varje bindning blir en väg in i
// den: ett fält (`dd.x`, clangs bindningsuttryck) eller, för tuple-lika
// typer, resultatet av std::get på dd (ett okänt element av dd, som i
// range-for över std::map). Inget annat anrop godtas i en hållare.
Reason Checker::decomposition(const DecompositionDecl& dd) {
  // STN-84: `auto&& [a, b]` avvisas, också när det deduceras till T& (lvärde).
  if (const TypeSourceInfo* ts = dd.getTypeSourceInfo(); ts != nullptr && ts->getType()->isReferenceType())
    if (!ts->getTypeLoc().getUnqualifiedLoc().getAs<RValueReferenceTypeLoc>().isNull() ||
        !ts->getType()->getAs<ReferenceType>()->isSpelledAsLValue())
      return "structured binding with auto&&";
  for (const BindingDecl* binding : dd.bindings()) {
    std::string name = "structured binding '" + binding->getNameAsString() + "'";
    if (auto w = types_.whyNotValue(binding->getType()); w && !types_.isLoanValue(binding->getType()))
      return name + " has type " + types_.typeName(binding->getType()) + *w;
    std::optional<Path> path;
    if (const VarDecl* holding = binding->getHoldingVar()) {
      const Expr* init = holding->getInit();
      const auto* get = dyn_cast_or_null<CallExpr>(init ? init->IgnoreImplicit() : nullptr);
      const FunctionDecl* callee = get ? get->getDirectCallee() : nullptr;
      if (callee == nullptr || !inSystemHeader(*callee) || callee->getQualifiedNameAsString() != "std::get")
        return name + " does not use std::get";
      const Expr* object = nullptr;
      if (const auto* mc = dyn_cast<CXXMemberCallExpr>(get)) object = mc->getImplicitObjectArgument();
      else if (get->getNumArgs() == 1) object = get->getArg(0);
      const auto* dr = object ? dyn_cast<DeclRefExpr>(stripNoOp(object)) : nullptr;
      if (dr == nullptr || dr->getDecl() != &dd) return name + " does not name the decomposed object";
      if (auto r = recordCallee(*callee)) return r;
      path = pathOf(dr);
      if (path) path->open = true;
    } else if (const Expr* e = binding->getBinding(); e != nullptr && isa<MemberExpr>(stripNoOp(e))) {
      path = pathOf(e);
    } else {
      return name + " is not a field or a std::get element";
    }
    if (!path) return name + " has no known target";
    path->text = binding->getNameAsString();
    bindingPaths_[binding] = *path;
  }
  return std::nullopt;
}

// Vad en lokal referens binds till:
//  - en temporär: livslängden förlängs, referensen är sin egen rot,
//  - en väg: referensen är ett annat namn för vägen,
//  - ett anrop som returnerar en referens och har exakt ett
//    referensargument/objekt, som är en väg: ett lån av den vägen.
Reason Checker::bindReference(const VarDecl& vd) {
  std::string name = vd.getNameAsString();
  const Expr* init = vd.getInit();
  if (const auto* w = dyn_cast<ExprWithCleanups>(init)) init = w->getSubExpr();
  init = stripNoOp(init);
  if (isa<MaterializeTemporaryExpr>(init)) return std::nullopt;
  // `*c.begin()` har operator* som accessor (på iteratortemporären),
  // men vägen går till c (pathOf).
  if (auto p = pathOf(init); p && (accessorObject(init) == nullptr || dereferencedIteratorSource(init) != nullptr)) {
    if (auto r = boundUnassigned(*p, init)) return r;
    refs_[&vd] = *p;
    return std::nullopt;
  }
  // STN-36: en icke-const referens ska ha ett känt mål, annars syns inte
  // skrivningarna genom den (G4, `written_`). En const-referens som inte
  // kan lösas upp är sin egen rot: genom den läses bara. Om den kan dingla
  // eller dö avgör lånemodellen (G2).
  const bool readOnly = vd.getType()->getPointeeType().isConstQualified();
  auto reject = [&](std::string why) -> Reason {
    if (readOnly) return std::nullopt;
    return why;
  };
  std::string unbound = "local reference '" + name +
                        "' must be bound to a variable, a field, a temporary or an element";
  auto parts = callParts(init);
  if (!parts) return reject(unbound);
  // STN-10: `int& r = pick(a, b, c)`, the result is one of the writable
  // reference arguments, each a path: r refers to each of them, and a write
  // through r is a write to each. The loan model holds a loan of each.
  if (std::vector<Path> all = pathsOfCall(init); !all.empty()) {
    for (Path& p : all) {
      if (auto r = boundUnassigned(p, nullptr)) return r;
      p.open = true;
    }
    refs_[&vd] = all.front();
    refTargets_[&vd] = all;
    return std::nullopt;
  }
  const Expr* source = nullptr;
  // Ett std-anrop vars resultat enligt sammanfattningarna bara lånar
  // objektet (map::at, map::operator[], vector::front, std::get ...), inte
  // nyckel- eller värdeargumenten. Sidoeffekterna kontrollerades i declStmt.
  if (inSystemHeader(*parts->callee) && types_.borrowsOnlyFirst(*parts->callee) &&
      (parts->object != nullptr || !parts->args.empty())) {
    source = parts->object != nullptr ? parts->object : parts->args.front();
  } else {
    for (const Use& u : usesOf(*parts)) {
      if (u.mode == Mode::value) continue;
      if (source != nullptr) return reject("local reference '" + name + "' may refer to more than one object");
      source = u.e;
    }
  }
  if (source == nullptr) return reject(unbound);
  if (isTemporary(source)) return reject("local reference '" + name + "' may dangle (bound through a temporary)");
  auto container = pathOf(source);
  if (!container) return reject(unbound);
  Path target = *container;
  target.open = true;
  refs_[&vd] = target;
  return std::nullopt;
}

// STN-39: `x.data() + x.size()`, båda anropen på samma
// namngivna objekt x av en sammanhängande std-typ: slutpekaren för x.
bool Checker::endPointer(const BinaryOperator& b) const {
  if (b.getOpcode() != BO_Add || !b.getType()->isPointerType()) return false;
  auto d = library::noArgumentCall(stripNoOp(b.getLHS()), "data");
  auto n = library::noArgumentCall(stripNoOp(b.getRHS()), "size");
  if (!d || !n) return false;
  const CXXRecordDecl* rd = d->method->getParent();
  if (rd != n->method->getParent() || !inSystemHeader(*d->method)) return false;
  const ClassTemplateSpecializationDecl* spec = d->spec;
  if (spec == nullptr) return false;
  std::string t = spec->getSpecializedTemplate()->getQualifiedNameAsString();
  if (t != "std::basic_string" && t != "std::basic_string_view" && t != "std::vector" && t != "std::array" &&
      t != "std::span")
    return false;
  if (rd->getQualifiedNameAsString() == "std::vector" && spec->getTemplateArgs()[0].getAsType()->isBooleanType())
    return false;
  auto x = pathOf(d->object), y = pathOf(n->object);
  return x && y && !x->open && !y->open && x->root == y->root && x->fields == y->fields;
}

// STN-39: a local pointer initialised with an end pointer (`auto end =
// s.data() + s.size();`); its uses are checked where it is made
// (boundaryUse).
bool Checker::namedEndPointer(const Expr* e) const {
  const auto* dr = dyn_cast<DeclRefExpr>(e->IgnoreParenImpCasts());
  const auto* vd = dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
  if (vd == nullptr || isa<ParmVarDecl>(vd) || !vd->hasLocalStorage() || !vd->getType()->isPointerType() ||
      vd->getInit() == nullptr)
    return false;
  const auto* b = dyn_cast<BinaryOperator>(vd->getInit()->IgnoreParenImpCasts());
  return b != nullptr && endPointer(*b);
}

// STN-191: `a.data() + k` or `a.data() - k` with an integer k, a.data() of
// a std::array: a position in a, as `a.data() + a.size()` is its end. The
// call reads a; the bounds are Silver's.
bool Checker::arrayDataStep(const BinaryOperator& b) const {
  if ((b.getOpcode() != BO_Add && b.getOpcode() != BO_Sub) || !b.getType()->isPointerType() ||
      !b.getRHS()->getType()->isIntegerType())
    return false;
  if (const auto* inner = dyn_cast<BinaryOperator>(stripNoOp(b.getLHS()))) return arrayDataStep(*inner);
  auto d = library::noArgumentCall(stripNoOp(b.getLHS()), "data");
  return d && library::dataForm(*d->method) == library::DataForm::memberOfStdArray;
}

std::string Checker::sourceOf(const Expr* e) const {
  const ASTContext& ctx = types_.context();
  return Lexer::getSourceText(CharSourceRange::getTokenRange(e->getSourceRange()), ctx.getSourceManager(),
                              ctx.getLangOpts())
      .str();
}

// Fältet ptr i std::from_chars_result/to_chars_result, direkt eller som
// structured binding.
bool Checker::charsResultPtr(const Expr* e) {
  e = e->IgnoreParens();
  const ValueDecl* field = nullptr;
  if (const auto* m = dyn_cast<MemberExpr>(e)) field = m->getMemberDecl();
  else if (const auto* dr = dyn_cast<DeclRefExpr>(e))
    if (const auto* bd = dyn_cast<BindingDecl>(dr->getDecl()))
      if (const auto* me = dyn_cast_or_null<MemberExpr>(bd->getBinding())) field = me->getMemberDecl();
  const auto* f = dyn_cast_or_null<FieldDecl>(field);
  if (f == nullptr || f->getName() != "ptr") return false;
  std::string n = f->getParent()->getQualifiedNameAsString();
  return n == "std::from_chars_result" || n == "std::to_chars_result";
}

// Slutpekaren och ptr får bara vara början eller slutet av ett intervall
// (std.txt), en operand till == eller !=, eller till - (antal tecken).
// Aldrig avrefererade, indexerade, flyttade eller sparade: de kan vara slutet.
Reason Checker::boundaryUse(const Expr* e, const std::string& what) {
  ParentMapContext& pm = const_cast<ASTContext&>(types_.context()).getParentMapContext();
  const Expr* at = e;
  for (;;) {
    DynTypedNodeList ps = pm.getParents(*at);
    const Expr* up = ps.empty() ? nullptr : ps[0].get<Expr>();
    if (up == nullptr) break;
    if (isa<ParenExpr>(up)) { at = up; continue; }
    if (const auto* c = dyn_cast<ImplicitCastExpr>(up);
        c != nullptr && (c->getCastKind() == CK_NoOp || c->getCastKind() == CK_LValueToRValue)) {
      at = up;
      continue;
    }
    if (const auto* b = dyn_cast<BinaryOperator>(up);
        b != nullptr && (b->isEqualityOp() || b->getOpcode() == BO_Sub) &&
        b->getLHS()->getType()->isPointerType() && b->getRHS()->getType()->isPointerType())
      return std::nullopt;
    // STN-191: a step from the end that Stone permits (`std::end(a) - 1`).
    if (const auto* b = dyn_cast<BinaryOperator>(up); b != nullptr && positions_.steps.contains(b))
      return std::nullopt;
    // STN-191: the same step back as a call, std::prev(std::end(a), k) or
    // std::next(std::end(a), -k), with a constant 1 <= k <= N (k 1 without
    // a count): an element of the array ([iterator.operations]); also
    // std::ranges::prev/next ([range.iter.op.prev]).
    if (auto step = library::iteratorStep(up); step && step->base == at) {
      ASTContext& ctx = const_cast<ASTContext&>(types_.context());
      std::optional<std::int64_t> k = 1;
      if (step->count != nullptr) k = array_positions::constant(step->count, ctx);
      if (k && step->next) k = *k == std::numeric_limits<std::int64_t>::min() ? std::nullopt : std::optional(-*k);
      auto p = array_positions::position(e, ctx);
      if (k && p && p->length && p->atEnd() && *k >= 1 && static_cast<std::uint64_t>(*k) <= *p->length)
        return std::nullopt;
    }
    if (const auto* c = dyn_cast<CallExpr>(up); c != nullptr && !isa<CXXOperatorCallExpr>(c)) {
      const FunctionDecl* fd = c->getDirectCallee();
      for (unsigned k = 0; fd != nullptr && k < c->getNumArgs(); ++k)
        if (c->getArg(k) == at && inSystemHeader(*fd) && types_.libraryIntervalArg(*fd, k)) return std::nullopt;
    }
    // A std::ranges algorithm object (`std::ranges::fold_left(v.data(),
    // v.data() + v.size(), 0, f)`) is the free function it stands for:
    // argument 0 of the call is the object, so k counts from 1.
    if (const auto* c = dyn_cast<CXXOperatorCallExpr>(up); c != nullptr && c->getOperator() == OO_Call) {
      const FunctionDecl* fd = c->getDirectCallee();
      if (fd != nullptr && inSystemHeader(*fd) && !niebloid(*fd).empty())
        for (unsigned k = 1; k < c->getNumArgs(); ++k)
          if (c->getArg(k) == at && types_.libraryIntervalArg(*fd, k - 1)) return std::nullopt;
    }
    if (const auto* c = dyn_cast<CXXConstructExpr>(up))
      for (unsigned k = 0; k < c->getNumArgs(); ++k)
        if (c->getArg(k) == at && inSystemHeader(*c->getConstructor()) &&
            types_.libraryIntervalArg(*c->getConstructor(), k))
          return std::nullopt;
    break;
  }
  // A local pointer initialised with it (`auto end = s.data() + s.size();`)
  // is the same end, when every use of the variable reads its value where
  // the end itself is allowed: no assignment, step, address or capture.
  if (at == e || isa<ParenExpr, ImplicitCastExpr>(at)) {
    DynTypedNodeList ps = pm.getParents(*at);
    const auto* vd = ps.empty() ? nullptr : ps[0].get<VarDecl>();
    const auto* fn = vd != nullptr ? dyn_cast_or_null<FunctionDecl>(vd->getParentFunctionOrMethod()) : nullptr;
    if (vd != nullptr && fn != nullptr && fn->hasBody() && vd->hasLocalStorage() && !isa<ParmVarDecl>(vd) &&
        vd->getType()->isPointerType() && !vd->getType()->isReferenceType() && vd->getInit() != nullptr &&
        vd->getInit()->IgnoreParenImpCasts() == e->IgnoreParenImpCasts()) {
      struct Uses : DynamicRecursiveASTVisitor {
        const VarDecl* v;
        std::vector<const DeclRefExpr*> found;
        explicit Uses(const VarDecl* v) : v(v) { ShouldVisitLambdaBody = true; }
        bool VisitDeclRefExpr(DeclRefExpr* d) override {
          if (d->getDecl() == v) found.push_back(d);
          return true;
        }
      } uses(vd);
      uses.TraverseStmt(const_cast<Stmt*>(fn->getBody()));
      Reason bad;
      for (const DeclRefExpr* d : uses.found) {
        DynTypedNodeList up = pm.getParents(*d);
        const auto* read = up.empty() ? nullptr : up[0].get<ImplicitCastExpr>();
        if (read == nullptr || read->getCastKind() != CK_LValueToRValue) {
          bad = "'" + vd->getNameAsString() + "' holds " + what +
                ": it may only be read as the start or end of a range, or with ==, != or - (STN-39)";
          break;
        }
        if (auto r = boundaryUse(read, "'" + vd->getNameAsString() + "' (" + what + ")")) {
          bad = r;
          break;
        }
      }
      if (!bad) return std::nullopt;
      return bad;
    }
  }
  return what + " may be one past the end: it is allowed only as the start or end of a range, or with ==, != or - "
                "(STN-39)";
}

// The call of callee in the expression being checked: under the
// temporaries and cleanups around it (a niebloid call is a statement of
// its own: `std::ranges::sort(v, le);`).
const CallExpr* Checker::currentCall(const FunctionDecl& callee) const {
  const Expr* e = currentExpr_;
  while (e != nullptr) {  // each step goes into a child
    e = e->IgnoreParenImpCasts();
    if (const auto* c = dyn_cast<CallExpr>(e))
      return c->getDirectCallee() != nullptr &&
                     c->getDirectCallee()->getCanonicalDecl() == callee.getCanonicalDecl()
                 ? c
                 : nullptr;
    if (const auto* w = dyn_cast<ExprWithCleanups>(e)) e = w->getSubExpr();
    else if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(e)) e = m->getSubExpr();
    else if (const auto* b = dyn_cast<CXXBindTemporaryExpr>(e)) e = b->getSubExpr();
    else return nullptr;
  }
  return nullptr;
}

std::string Checker::callSite() const {
  if (currentExpr_ == nullptr) return "";
  const SourceManager& sm = types_.context().getSourceManager();
  PresumedLoc p = sm.getPresumedLoc(sm.getExpansionLoc(currentExpr_->getBeginLoc()));
  if (p.isInvalid()) return "";
  return llvm::sys::path::filename(p.getFilename()).str() + ":" + std::to_string(p.getLine());
}

// STN-187: a read argv[k] that argvReadsOf allowed: a C string of the
// command line ([basic.start.main]/2), handed to a std function that copies
// it. Input from outside the program, as the copy of the whole line is.
bool Checker::argvRead(const Expr* e) {
  const auto* a = e != nullptr ? dyn_cast<ArraySubscriptExpr>(e->IgnoreParenImpCasts()) : nullptr;
  if (a == nullptr || !argvReads_.contains(a)) return false;
  callees_.emplace("input:argv", Callee{"argv", "input argv", true, ""});
  return true;
}

}  // namespace pork::localcheck
