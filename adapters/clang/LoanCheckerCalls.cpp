// The loan model's checker: known objects and positions, the effects of calls, what calls and lambdas store.
#include "ConditionWait.hpp"
#include "LibraryOrigin.hpp"
#include "LocalMatches.hpp"
#include "OwnerAssignment.hpp"
#include "Move.hpp"
#include "StdFunction.hpp"
#include "TemplateArgs.hpp"
#include "LoanChecker.hpp"
#include <algorithm>
#include <set>
#include <string>
#include <vector>

using namespace clang;

namespace pork::localcheck {
const clang::FieldDecl* selfLockingMutexOf(const clang::CXXRecordDecl& decl);  // STN-238, LocalCheck.cpp
}

namespace pork::loancheck {

namespace {
// The standard iterators that hold a pointer to a container and keep a
// position in it in step themselves ([insert.iterators]): a call given one
// changes the container only through it.
bool keepsContainerInStep(const ClassTemplateSpecializationDecl& spec) {
  const auto name = spec.getSpecializedTemplate()->getName();
  return name == "insert_iterator" || name == "back_insert_iterator" || name == "front_insert_iterator";
}

// A specialization of a class template of namespace std that holds the
// values its type arguments name, by value, whatever the library's
// representation: the containers, their adaptors, std::array and the value
// wrappers. Its allocator, comparator or hash is held by value too.
const ClassTemplateSpecializationDecl* stdValueHolder(const CXXRecordDecl& rd) {
  const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(&rd);
  if (spec == nullptr || !inStd(rd)) return nullptr;
  const auto* primary = spec->getSpecializedTemplate();
  const auto* context = primary->getDeclContext();
  while (context->isInlineNamespace()) context = context->getParent();
  if (!library::stdContext(*context)) return nullptr;
  static const std::set<std::string, std::less<>> holders{
      "array",      "deque",    "forward_list",  "list",          "map",       "multimap",
      "multiset",   "set",      "unordered_map", "unordered_multimap", "unordered_multiset",
      "unordered_set", "vector", "valarray",     "basic_string",  "queue",     "stack",
      "priority_queue", "optional", "pair",      "tuple",         "variant",   "expected"};
  return holders.contains(primary->getName()) ? spec : nullptr;
}

// Whether a call given a value of type t can change a class object through
// a reference or pointer it holds. Follow value fields, bases and array
// elements, however deeply nested. A std value holder (stdValueHolder) is
// followed through the types it holds; another std class through its
// fields, except the insert iterators, which keep their container in step.
bool changesClassThrough(QualType t, std::vector<const CXXRecordDecl*>& seen) {
  while (const auto* a = t->getAsArrayTypeUnsafe()) t = a->getElementType();
  if (t->isReferenceType() || t->isPointerType()) {
    QualType p = t->getPointeeType();
    return !p.isConstQualified() && p->isRecordType();
  }
  const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
  if (rd == nullptr || (rd = rd->getDefinition()) == nullptr) return false;
  if (std::find(seen.begin(), seen.end(), rd) != seen.end()) return false;
  seen.push_back(rd);
  if (const auto* spec = stdValueHolder(*rd))
    return std::ranges::any_of(typeArguments(*spec), [&](QualType arg) { return changesClassThrough(arg, seen); });
  if (const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(rd);
      spec != nullptr && inStd(*rd) && keepsContainerInStep(*spec))
    return false;
  for (const FieldDecl* f : rd->fields())
    if (changesClassThrough(f->getType(), seen)) return true;
  for (const CXXBaseSpecifier& b : rd->bases())
    if (changesClassThrough(b.getType(), seen)) return true;
  return false;
}
// Whether a copy or move of a value of type t runs no copy or move of the
// program's that is user-provided: the bytes and the library's own
// copies, which write through nothing the value holds.
bool copiedPlainly(QualType t, std::vector<const CXXRecordDecl*>& seen) {
  while (const auto* a = t->getAsArrayTypeUnsafe()) t = a->getElementType();
  const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
  if (rd == nullptr || (rd = rd->getDefinition()) == nullptr) return true;
  if (std::find(seen.begin(), seen.end(), rd) != seen.end()) return true;
  seen.push_back(rd);
  if (const auto* spec = stdValueHolder(*rd))
    return std::ranges::all_of(typeArguments(*spec), [&](QualType arg) { return copiedPlainly(arg, seen); });
  if (inStd(*rd)) return true;
  for (const CXXConstructorDecl* c : rd->ctors())
    if (c->isCopyOrMoveConstructor() && c->isUserProvided()) return false;
  for (const CXXMethodDecl* m : rd->methods())
    if ((m->isCopyAssignmentOperator() || m->isMoveAssignmentOperator()) && m->isUserProvided()) return false;
  for (const FieldDecl* f : rd->fields())
    if (!copiedPlainly(f->getType(), seen)) return false;
  for (const CXXBaseSpecifier& b : rd->bases())
    if (!copiedPlainly(b.getType(), seen)) return false;
  return true;
}
// A copy or move constructor that only copies the value: an implicit one,
// or that of a std value holder whose held types copy plainly.
bool copiesValueOnly(const CXXConstructorDecl& ctor) {
  if (!ctor.isCopyOrMoveConstructor()) return false;
  if (!ctor.isUserProvided()) return true;
  const CXXRecordDecl* rd = ctor.getParent();
  if (rd == nullptr || stdValueHolder(*rd) == nullptr) return false;
  std::vector<const CXXRecordDecl*> seen;
  return copiedPlainly(rd->getASTContext().getCanonicalTagType(rd), seen);
}
bool changesClassThrough(QualType type) {
  std::vector<const CXXRecordDecl*> seen;
  return changesClassThrough(type, seen);
}
}  // namespace

// The known path to the container that an iterator points into: without the last
// level of owned storage (the elements). nullopt if a level before it is unknown
// (an element in another container, a union): m[0] and m[1] are both m[*], and
// [*] does not say which element. Reached through a reference (via): the path up
// to the binding is known, and it applies to one object.
std::optional<std::vector<const FieldDecl*>> LoanChecker::knownContainer(const Place& p) {
  return known(p, true);
}

std::optional<std::vector<const FieldDecl*>> LoanChecker::known(const Place& p, bool elements) {
  if (p.extra >= kMaxExtra) return std::nullopt;
  std::size_t start = 0;
  int extra = p.extra;
  if (p.via != nullptr) {
    if (p.viaExtra > p.extra || p.viaDepth > p.path.size()) return std::nullopt;
    start = p.viaDepth;
    extra -= p.viaExtra;
  }
  std::vector<const FieldDecl*> path = p.path;
  if (elements) {
    if (extra > 0) --extra;
    else if (path.size() > start && path.back() == nullptr) path.pop_back();
  }
  if (extra != 0) return std::nullopt;
  for (std::size_t i = start; i < path.size(); ++i)
    if (path[i] == nullptr) return std::nullopt;
  if (p.via == nullptr)
    for (const FieldDecl* f : path)
      if (f == nullptr) return std::nullopt;
  return path;
}

bool LoanChecker::sameBinding(const Place& a, const Place& b) {
  return a.via == b.via && (a.via == nullptr || (a.viaDepth == b.viaDepth && a.viaExtra == b.viaExtra));
}

// Must a and b point into the same object? (Two iterators in a range or a
// comparison.) The same root and the same known path. overlap() answers "can";
// here "must" is required. Two roots that can alias (a context reference and a
// parameter) can also be different.
bool LoanChecker::mustBeSameObject(const Place& a, const Place& b) {
  if (a.root != b.root || !sameBinding(a, b)) return false;
  auto x = knownContainer(a), y = knownContainer(b);
  return x && y && *x == *y;
}

// Must the loan `loan` point into the object `object`? (STN-74.)
bool LoanChecker::mustPointInto(const Place& loan, const Place& object) {
  if (loan.root != object.root || !sameBinding(loan, object)) return false;
  auto x = knownContainer(loan), y = knownObject(object);
  return x && y && *x == *y;
}

// The condition in a range-for (`__begin != __end`): the compiler's own
// variables, set from the same __range and never changed by user code, point into
// the same object also when __range can be one of several.
bool LoanChecker::rangeForBounds(const Expr* a, const Expr* b) {
  auto implicitVar = [](const Expr* e, llvm::StringRef prefix) {
    const auto* dr = dyn_cast<DeclRefExpr>(e->IgnoreParenImpCasts());
    const auto* v = dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
    return v != nullptr && v->isImplicit() && v->getName().starts_with(prefix);
  };
  return (implicitVar(a, "__begin") && implicitVar(b, "__end")) ||
         (implicitVar(a, "__end") && implicitVar(b, "__begin"));
}

// x.data() + n (LocalCheck accepts only x.data() + x.size()).
bool LoanChecker::endPointer(const BinaryOperator* b) {
  if (b == nullptr || b->getOpcode() != BO_Add || !b->getType()->isPointerType()) return false;
  const auto* d = dyn_cast<CXXMemberCallExpr>(b->getLHS()->IgnoreParenImpCasts());
  return d != nullptr && d->getMethodDecl() != nullptr && d->getMethodDecl()->getNameAsString() == "data" &&
         b->getRHS()->getType()->isIntegerType();
}

bool LoanChecker::endPointerExpr(const Expr* e) {
  return endPointer(dyn_cast<BinaryOperator>(e->IgnoreParenImpCasts()));
}

// nullopt = all the same; otherwise a pair that can be different objects.
std::optional<std::pair<std::string, std::string>> LoanChecker::differentObjects(const std::vector<PlaceRef>& a,
                                                                     const std::vector<PlaceRef>& b) {
  for (const PlaceRef& x : a)
    for (const PlaceRef& y : b)
      if (!mustBeSameObject(x.place, y.place) || manyObjects(x.place.root))
        return std::pair{text(x.place), text(y.place)};
  return std::nullopt;
}

// STN-39: the loans that a parameter (or *this) holds, as one place
// ('what 't' holds', or what a by-value class parameter points to), when
// its type may borrow from more than one object: two fields, an iterator
// pair, a container of views. Two positions there need not be in one
// object (`t.a.begin() == t.b.end()` for two std::span fields).
bool LoanChecker::manyObjects(const Root& r) {
  if (r.kind != Root::referent || r.decl == nullptr) return false;
  QualType holder;
  if (const auto* p = dyn_cast<ParmVarDecl>(r.decl)) {
    QualType t = p->getType();
    if (r.held)
      holder = t->isReferenceType() || t->isPointerType() ? t->getPointeeType() : t;
    else if (!t->isReferenceType() && !t->isPointerType())
      holder = t;  // a class parameter by value: its loans are one place
    else
      return false;  // the object a reference or a pointer refers to
  } else if (const auto* md = dyn_cast<CXXMethodDecl>(r.decl); md != nullptr && r.held) {
    holder = md->getASTContext().getCanonicalTagType(md->getParent());
  } else {
    return false;
  }
  return types_.loanObjects(holder) > 1;
}

// copy() of a std::basic_string or std::basic_string_view.
bool LoanChecker::stringCopy(const FunctionDecl& fd) {
  const auto* md = dyn_cast<CXXMethodDecl>(&fd);
  const CXXRecordDecl* rd = md != nullptr ? md->getParent() : nullptr;
  return rd != nullptr && library::inStdNamespace(*rd) && rd->getIdentifier() != nullptr && md->getIdentifier() != nullptr &&
         md->getName() == "copy" && (rd->getName() == "basic_string" || rd->getName() == "basic_string_view");
}

// A free function (or static) in a system header, or a niebloid in std::ranges:
// std::sort, std::copy, std::ranges::sort.
bool LoanChecker::freeStdFunction(const FunctionDecl* fd) const {
  if (fd == nullptr || !library::systemDeclaration(*fd) || !inStd(*fd)) return false;
  if (!niebloid(*fd).empty()) return true;
  const auto* md = dyn_cast<CXXMethodDecl>(fd);
  // LC2 (review 2026-12-04): a static std `operator()` (std::ranges::equal_to,
  // less, compare_three_way) is called as a free function.
  if (md != nullptr && md->isStatic() && fd->getOverloadedOperator() == OO_Call) return true;
  return (md == nullptr || md->isStatic()) && fd->getOverloadedOperator() == OO_None;
}

// The operands a and b (argument number + firstArg) are a range according to the
// summary (interval(i,j)).
bool LoanChecker::inInterval(const LoanRule& rule, std::size_t a, std::size_t b, std::size_t firstArg) {
  if (a < firstArg || b < firstArg) return false;
  std::size_t i = std::min(a, b) - firstArg, j = std::max(a, b) - firstArg;
  for (const auto& [x, y] : rule.intervals)
    if (x == i && y == j) return true;
  return false;
}

// The operands a and b are two arguments the function only reads through
// (bothInput(i,j)): they may point into the same object anywhere.
bool LoanChecker::bothInput(const LoanRule& rule, std::size_t a, std::size_t b, std::size_t firstArg) {
  if (a < firstArg || b < firstArg) return false;
  std::size_t i = std::min(a, b) - firstArg, j = std::max(a, b) - firstArg;
  for (const auto& [x, y] : rule.bothInput)
    if (x == i && y == j) return true;
  return false;
}

// sameAs(i,j) and the arguments are the same expression: the same value, since
// nothing in them has a side effect (STN-20) and the calls in them are std calls.
bool LoanChecker::samePosition(const LoanRule& rule, std::size_t a, std::size_t b, std::size_t firstArg,
                  const std::vector<Operand>& ops) const {
  if (a < firstArg || b < firstArg) return false;
  // Parameter y is then the same iterator as x: also in pairs with what x forms a
  // range with (result and last1).
  for (const auto& [x, y] : rule.sameAs) {
    std::size_t ax = x + firstArg, ay = y + firstArg;
    if (ay >= ops.size() || !sameExpression(ops[ax].e, ops[ay].e)) continue;
    if ((a == ax && b == ay) || (a == ay && b == ax)) return true;
    if (a == ay && inInterval(rule, ax, b, firstArg)) return true;
    if (b == ay && inInterval(rule, a, ax, firstArg)) return true;
  }
  return false;
}

// a std class template from a system header that only groups
// results of an algorithm: std::pair, or a std::ranges::*_result.
bool LoanChecker::stdPositionBundle(QualType t) const {
  const auto* sp = dyn_cast_or_null<ClassTemplateSpecializationDecl>(
      t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl());
  if (sp == nullptr || pork::library::projectDeclaration(*sp)) return false;
  std::string n = sp->getSpecializedTemplate()->getQualifiedNameAsString();
  return n == "std::pair" || (n.starts_with("std::ranges::") && n.ends_with("_result"));
}

// positionIn(x,y) or beginOf(x,y) for the operands a and b. The
// range argument is an lvalue naming the object (a variable or a field
// path): the iterator then points into what the algorithm sees as the range.
bool LoanChecker::rangePosition(const LoanRule& rule, std::size_t a, std::size_t b, std::size_t firstArg,
                   const std::vector<Operand>& ops) const {
  if (a < firstArg || b < firstArg) return false;
  auto pair = [&](unsigned x, unsigned y) {
    std::size_t ax = x + firstArg, ay = y + firstArg;
    return ax < ops.size() && ay < ops.size() && ((a == ax && b == ay) || (a == ay && b == ax));
  };
  for (const auto& [x, y] : rule.positionIn)
    if (pair(x, y) && ops[x + firstArg].e->isGLValue()) return true;
  for (const auto& [x, y] : rule.beginOf)
    if (pair(x, y))
      if (const Expr* of = beginOperand(ops[y + firstArg].e); of != nullptr && sameExpression(of, ops[x + firstArg].e))
        return true;
  return false;
}

// `r.begin()`, `std::begin(r)` or `std::ranges::begin(r)`: r, else nullptr.
const Expr* LoanChecker::beginOperand(const Expr* e) {
  e = e->IgnoreParenImpCasts();
  if (const auto* t = dyn_cast<MaterializeTemporaryExpr>(e)) e = t->getSubExpr()->IgnoreParenImpCasts();
  if (const auto* b = dyn_cast<CXXBindTemporaryExpr>(e)) e = b->getSubExpr()->IgnoreParenImpCasts();
  if (const auto* c = dyn_cast<CXXConstructExpr>(e); c != nullptr && c->getNumArgs() == 1)
    e = c->getArg(0)->IgnoreParenImpCasts();
  if (const auto* mc = dyn_cast<CXXMemberCallExpr>(e)) {
    const CXXMethodDecl* md = mc->getMethodDecl();
    if (md != nullptr && md->getIdentifier() != nullptr && md->getName() == "begin" && mc->getNumArgs() == 0)
      return mc->getImplicitObjectArgument();
    return nullptr;
  }
  if (const auto* call = dyn_cast<CallExpr>(e); call != nullptr && call->getNumArgs() >= 1) {
    const FunctionDecl* f = call->getDirectCallee();
    if (f != nullptr && f->getIdentifier() != nullptr && f->getName() == "begin" && library::inStdNamespace(*f))
      return call->getArg(call->getNumArgs() - 1);
    // std::ranges::begin is a customization point object: operator() of it.
    if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(call); oc != nullptr && oc->getOperator() == OO_Call &&
                                                             oc->getNumArgs() == 2) {
      const auto* md = dyn_cast_or_null<CXXMethodDecl>(oc->getDirectCallee());
      if (md != nullptr && library::inStdNamespace(*md->getParent()) &&
          md->getParent()->getQualifiedNameAsString().find("ranges::") != std::string::npos &&
          md->getParent()->getQualifiedNameAsString().find("_Begin") != std::string::npos)
        return oc->getArg(1);
    }
  }
  return nullptr;
}

// STN-157: before(x,y)/after(x,y) and argument x is argument y plus (minus) a
// constant k > 0, in the same expression (`v.begin() + 1` and `v.begin()`): y
// lies before (after) x in the same object. Then y may overlap x and what x forms
// a range with.
bool LoanChecker::offsetPosition(const LoanRule& rule, std::size_t a, std::size_t b, std::size_t firstArg,
                    const std::vector<Operand>& ops) const {
  if (a < firstArg || b < firstArg) return false;
  auto check = [&](const std::vector<std::pair<unsigned, unsigned>>& pairs, bool plus) {
    for (const auto& [x, y] : pairs) {
      std::size_t ax = x + firstArg, ay = y + firstArg;
      if (ax >= ops.size() || ay >= ops.size() || !offsetOf(ops[ax].e, ops[ay].e, plus)) continue;
      if ((a == ax && b == ay) || (a == ay && b == ax)) return true;
      if (a == ay && inInterval(rule, ax, b, firstArg)) return true;
      if (b == ay && inInterval(rule, a, ax, firstArg)) return true;
    }
    return false;
  };
  return check(rule.before, true) || check(rule.after, false);
}

// e is base + k (plus) or base - k (!plus) with k an integer constant > 0.
bool LoanChecker::offsetOf(const Expr* e, const Expr* base, bool plus) const {
  e = iteratorValue(e);
  const Expr* lhs = nullptr;
  const Expr* rhs = nullptr;
  if (const auto* op = dyn_cast<CXXOperatorCallExpr>(e); op != nullptr && op->getNumArgs() == 2 &&
                                                        op->getOperator() == (plus ? OO_Plus : OO_Minus)) {
    const FunctionDecl* f = op->getDirectCallee();
    if (f == nullptr || !library::usesLibraryLoanRules(*f)) return false;
    lhs = op->getArg(0), rhs = op->getArg(1);
  } else if (const auto* bo = dyn_cast<BinaryOperator>(e);
             bo != nullptr && bo->getOpcode() == (plus ? BO_Add : BO_Sub) && bo->getType()->isPointerType()) {
    lhs = bo->getLHS(), rhs = bo->getRHS();
  } else if (auto step = library::iteratorStep(e)) {
    // std::next(base) or std::next(base, k) (std::prev for minus), also
    // std::ranges::next/prev: base advanced by k, 1 when it is left out
    // ([iterator.operations], [range.iter.op.next]).
    if (step->next != plus) return false;
    lhs = step->base;
    if (step->count == nullptr) return sameExpression(lhs, base);
    rhs = step->count;
  } else {
    return false;
  }
  if (!rhs->getType()->isIntegerType()) return false;
  std::optional<llvm::APSInt> k = rhs->getIntegerConstantExpr(fd_.getASTContext());
  return k && k->isStrictlyPositive() && sameExpression(lhs, base);
}

bool LoanChecker::sameExpression(const Expr* a, const Expr* b) const {
  const Expr* x = iteratorValue(a);
  const Expr* y = iteratorValue(b);
  if (!onlyStdCalls(x) || !onlyStdCalls(y)) return false;
  llvm::FoldingSetNodeID fx, fy;
  x->Profile(fx, fd_.getASTContext(), true);
  y->Profile(fy, fd_.getASTContext(), true);
  return fx == fy;
}

// Through copies and conversions of the iterator (std constructors).
const Expr* LoanChecker::iteratorValue(const Expr* e) const {
  for (;;) {
    e = e->IgnoreParenImpCasts();
    if (const auto* w = dyn_cast<ExprWithCleanups>(e)) e = w->getSubExpr();
    else if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(e)) e = m->getSubExpr();
    else if (const auto* t = dyn_cast<CXXBindTemporaryExpr>(e)) e = t->getSubExpr();
    else if (const auto* ce = dyn_cast<CXXConstructExpr>(e);
             ce != nullptr && ce->getNumArgs() == 1 && pork::library::systemDeclaration(*ce->getConstructor()))
      e = ce->getArg(0);
    else
      return e;
  }
}

bool LoanChecker::onlyStdCalls(const Stmt* s) const {
  if (s == nullptr) return true;
  if (const auto* c = dyn_cast<CallExpr>(s)) {
    const FunctionDecl* f = c->getDirectCallee();
    if (f == nullptr || !library::usesLibraryLoanRules(*f)) return false;
  } else if (isa<CXXConstructExpr>(s) || isa<LambdaExpr>(s)) {
    const auto* ce = dyn_cast<CXXConstructExpr>(s);
    if (ce == nullptr || pork::library::projectDeclaration(*ce->getConstructor())) return false;
  }
  for (const Stmt* c : s->children())
    if (!onlyStdCalls(c)) return false;
  return true;
}

// A method of a std container ([[gsl::Owner]]).
bool LoanChecker::isOwnerMethod(const CXXMethodDecl& md) const {
  return pork::library::systemDeclaration(md) && isGslOwner(md.getParent());
}

// The container's own iterator type (iterator, const_iterator, local_iterator
// ...).
bool LoanChecker::ownIterator(const CXXRecordDecl& owner, QualType param) {
  QualType p = param.getNonReferenceType().getCanonicalType().getUnqualifiedType();
  const ASTContext& ast = owner.getASTContext();
  for (const char* n : {"iterator", "const_iterator", "local_iterator", "const_local_iterator",
                        "reverse_iterator", "const_reverse_iterator"}) {
    auto found = lookupName(owner, n);
    for (const NamedDecl* d : found)
      if (const auto* td = dyn_cast<TypedefNameDecl>(d))
        if (ast.hasSameType(td->getUnderlyingType().getCanonicalType().getUnqualifiedType(), p)) return true;
  }
  return false;
}

// A place whose root is a lambda's reference capture.
static bool capturedByLambda(const Place& p) {
  const auto* f = dyn_cast_or_null<FieldDecl>(p.root.decl);
  const auto* cls = f != nullptr ? dyn_cast<CXXRecordDecl>(f->getParent()) : nullptr;
  return cls != nullptr && cls->isLambda();
}

// STN-239: the only loan in this object is a direct writable span. In
// particular, the single held root cannot also stand for a nested loan.
static bool singleSpan(const CXXRecordDecl* rd) {
  if (rd == nullptr || !rd->hasDefinition() || library::inStdNamespace(*rd)) return false;
  rd = rd->getDefinition();
  if (rd->isUnion() || rd->getNumBases() || rd->isPolymorphic() || rd->isLambda()) return false;
  bool found = false;
  for (const FieldDecl* f : rd->fields()) {
    QualType t = f->getType();
    if (t->isArithmeticType() || t->isEnumeralType()) continue;
    const auto* sp = dyn_cast_or_null<ClassTemplateSpecializationDecl>(t->getAsCXXRecordDecl());
    if (found || t.isConstQualified() || !sp || sp->getSpecializedTemplate()->getQualifiedNameAsString() != "std::span")
      return false;
    QualType element = sp->getTemplateArgs()[0].getAsType();
    if (element.isConstQualified() || !element->isArithmeticType()) return false;
    found = true;
  }
  return found;
}

// Slot 0 is *this. The same signature must impose the condition at the
// caller and provide it in the body, even without a write summary.
static std::vector<std::pair<unsigned, unsigned>> spanInputs(const FunctionDecl& f, Types& types) {
  std::vector<std::pair<unsigned, unsigned>> pairs;
  if (f.getNumParams() == 0 || f.isVariadic() || isa<CXXConstructorDecl>(f) || library::inStdNamespace(f)) return pairs;
  const auto* md = dyn_cast<CXXMethodDecl>(&f);
  auto slotType = [&](unsigned slot) -> QualType {
    if (slot == 0) {
      if (!md || !md->isImplicitObjectMemberFunction()) return {};
      return md->getThisType()->getPointeeType();
    }
    QualType t = f.getParamDecl(slot - 1)->getType();
    return t->isLValueReferenceType() ? t->getPointeeType() : QualType{};
  };
  for (unsigned h = 0; h <= f.getNumParams(); ++h) {
    QualType holder = slotType(h);
    if (holder.isNull() || holder.isConstQualified() || !singleSpan(holder->getAsCXXRecordDecl())) continue;
    // An owner passed by value can bring in the span's storage and
    // later transfer it to a reference argument by assignment or swap.
    for (const ParmVarDecl* p : f.parameters()) {
      QualType t = p->getType();
      if (t->isRecordType() && (t->isIncompleteType() || !t.isTriviallyCopyableType(f.getASTContext())))
        return {};
    }
    for (unsigned i = 0; i <= f.getNumParams(); ++i) {
      if (i == h) continue;
      QualType t = slotType(i);
      // Two distinct shared owners may reach the same storage. Separating
      // the owner objects at entry proves nothing about their targets.
      if (!t.isNull() && t->isRecordType() && !types.loanBearing(t) && !mayHoldShared(t))
        pairs.emplace_back(h, i);
    }
  }
  return pairs;
}

// Effects of a call: what is written, and do the reference operands overlap (G3)?
// STN-266: a wait on a condition variable field releases the lock while it
// blocks, and other threads may change every field of *this: each field is
// changed at the wait, so a loan into one that is used after it fails. A
// call on a condition variable field has no other effect on loans: the
// guard a wait takes is the guard again when it returns, and the predicate
// only reads (LockRegions). True for such a call.
bool LoanChecker::conditionWait(const Expr* call, const State& s) {
  const auto* mc = dyn_cast<CXXMemberCallExpr>(call);
  const CXXMethodDecl* m = mc ? conditions::conditionMember(*mc) : nullptr;
  const FieldDecl* cv = m ? conditions::receiverField(*mc) : nullptr;
  if (cv == nullptr) return false;
  if (m->getNameAsString() != "wait") return true;
  const auto* owner = dyn_cast<CXXRecordDecl>(cv->getParent());
  const FieldDecl* mutex = owner ? localcheck::selfLockingMutexOf(*owner) : nullptr;
  if (mutex == nullptr) return false;
  struct Note {
    std::string& n;
    ~Note() { n.clear(); }
  } note{waitNote_};
  waitNote_ = cv->getNameAsString();
  for (const FieldDecl* f : cv->getParent()->fields()) {
    if (f == mutex || conditions::conditionField(*f)) continue;
    Place p = selfPlace();
    p.path.push_back(f);
    change(p, call, s);
  }
  return true;
}

void LoanChecker::callEffects(const Expr* call, const FunctionDecl* fd, const std::vector<Operand>& ops, State& s) {
  // STN-172: any call may point the one pointer field of a parameter
  // (oneSlot) elsewhere: through an argument, or through a lambda that
  // captures the parameter by reference, whose summary does not say so.
  forgetHeld(s);
  if (conditionWait(call, s)) return;  // STN-266
  const LoanRule rule = libraryRuleImpl(ctx_.lib, fd);
  const Effect effect = rule.effect;
  if (effect == Effect::identity) return identityCallEffects(call, s);
  const auto* md = dyn_cast_or_null<CXXMethodDecl>(fd);
  // `it = c.erase(it)`: the iterator in arg0 dies but is overwritten directly.
  const VarDecl* consumed = rule.consumes ? consumedVariable(call, ops) : nullptr;
  struct Reset {
    const VarDecl*& v;
    ~Reset() { v = nullptr; }
  } reset{consumed_};
  consumed_ = consumed;
  if (movesOwnLoan(call, fd, ops, s)) return;
  // Own function with a summary: exactly what it changes, per operand.
  const CalleeKnowledge known = isa<CallExpr>(call) ? calleeKnowledge(fd, call) : CalleeKnowledge{};
  CallSite c(call, fd, ops, rule, md, known.summary);
  const Summary* own = c.own;
  if (own != nullptr) ownSummaryWrites(c, s);
  // The summary is all the call does, also through a polymorphic object it
  // is given: a declared effect (STN-258), or the summary of the body that
  // runs, analysed here (a qualified call `b.Base::f(v)`, [class.virtual]/16,
  // or a member that is not virtual). Such a summary is known only if the
  // body itself reached no polymorphic object (changeOutside).
  c.wholeEffect = known.source == CalleeSource::declared ||
                  (known.source == CalleeSource::analysed && known.summary != nullptr && known.summary->known);
  c.copiedValue = own == nullptr ? copiedElementType(fd, ops) : QualType{};
  operandReaches(c, s);
  // The checks below (STN-74, STN-77, G3) do not change the state and are made
  // only in the check pass. In the fixpoint fail does nothing, but
  // `return fail(...)` still aborted the transfer and skipped the call's effects:
  // more loans in could give fewer out, and the fixpoint could oscillate
  // (`object.emplace(k, std::move(value)); value = Node(std::move(object));` when
  // value borrows from itself, corpus 168).
  if (checking_ && (spanInputChecks(c, s) || ownIteratorChecks(c, s) || iteratorComparisonChecks(c, s) ||
                    rangeChecks(c, s) || writtenOperandChecks(c, s) || aliasChecks(c, s)))
    return;
  if (heldLoanChecks(c, s)) return;
  emptiedByCall(c, s);
  if (own != nullptr) {
    if (applyOwnSummary(c, s)) return;
  } else {
    applyLibraryEffects(c, s);
  }
  const bool port = c.port;
  if (md != nullptr && md->getParent()->isLambda() && !ops.empty() && ops.front().object) {
    storedByLambda(*md, ops, call, s);
    if (error_) return;
  }
  if (port && effect == Effect::standard) {
    changeOutside(call, s, calleeName(fd));
    // The implementation can also empty it (`u_.reset()` through a context
    // reference); a guard before the call does not hold after it.
    std::erase_if(s.full, [](const Place& f) { return external(f.root); });
    std::erase_if(s.nonEmpty, [](const Place& f) { return external(f.root); });
    std::erase_if(s.backFull, [](const Place& f) { return external(f.root); });
    std::erase_if(s.elementsFull, [](const Place& f) { return external(f.root); });
    std::erase_if(s.holds, [](const auto& h) { return external(h.first.root); });
    s.externalEmpty = true;
  }
  // insert(p, x): the write through the position also moves only the elements.
  bool keepsThrough = own == nullptr && fd != nullptr && library::usesLibraryLoanRules(*fd) &&
                      rule.keepsValues && !ops.empty() && ops.front().object &&
                      isUniquePtr(elementType(ops.front().e->getType()->isPointerType()
                                                  ? ops.front().e->getType()->getPointeeType()
                                                  : ops.front().e->getType().getNonReferenceType()));
  for (const PlaceRef& r : c.through) change(r.place, call, s, keepsThrough);
}

bool LoanChecker::stopAt(const Stmt* at, std::string why) {
  fail(at, std::move(why));
  return true;
}

// callEffects for a call whose rule is identity: only a move of a field of an && receiver.
void LoanChecker::identityCallEffects(const Expr* call, State& s) {
  // STN-57 consumes a field of an && receiver. A pointer saved
  // before the move can read the field without mentioning *this.
  const auto* receiver = dyn_cast<CXXMethodDecl>(&fd_);
  if (!checking_ || !receiver || receiver->getRefQualifier() != RQ_RValue || receiver->isConst()) return;
  if (const Expr* arg = moveArg(call)) {
    // The address stays valid, so ordinary invalidation alone misses
    // reads of the moved object itself. Check overlapping live loans.
    const auto live = liveAt(call, s);
    for (const PlaceRef& source : places(arg, s)) {
      const Place& p = source.place;
      if (p.root.kind != Root::self || p.path.empty()) continue;
      for (const VarDecl* v : live) {
        auto it = s.find(v);
        if (it == s.end()) continue;
        for (int id : it->second)
          // STN-90 permits testing the owner itself after a move.
          if ((isUniquePtr(arg->getType()) ? invalidates : overlap)(p, loans_[id].place) &&
              !deadSlot(v, id, call, s, live))
            return failChange(call, "moves '" + text(p) + "' while " + name(v) + " borrows '" +
                                        text(loans_[id].place) + "' and is used later", v);
      }
    }
  }
  return;
}

// A move of an object that borrows from itself
// (`n.view = n.name; Named m{std::move(n)};`): the copy gets the source's loan,
// but the move changes what the loan points into (a std::string moves its
// characters; a std::vector gives its buffer to the target, which the model
// does not know the loan now applies to). The same when a std function or a
// function without a summary gets the object through a non-const reference
// (`v.push_back(std::move(n))`, `std::swap(n, m)`,
// `std::optional<Named>{std::move(n)}`): it can move it and give the loan to
// something the caller keeps. An own function with a summary changes only what
// the summary says, and that change is checked against the loans as usual.
bool LoanChecker::movesOwnLoan(const Expr* call, const FunctionDecl* fd, const std::vector<Operand>& ops, State& s) {
  if (checking_ && !error_ && fd != nullptr) {
    const auto* mm = dyn_cast<CXXMethodDecl>(fd);
    const auto* mc = dyn_cast_or_null<CXXConstructorDecl>(mm);
    bool move = (mc != nullptr && mc->isMoveConstructor()) || (mm != nullptr && mm->isMoveAssignmentOperator());
    bool opaque = library::usesLibraryLoanRules(*fd) || ownSummary(fd, call) == nullptr;
    for (std::size_t k = 0; k < ops.size(); ++k) {
      const Operand& src = ops[k];
      if (src.object || !types_.loanBearing(src.e->getType())) continue;
      bool moved = move && k + 1 == ops.size();
      bool byRef = !src.param.isNull() && src.param->isReferenceType() &&
                   !src.param->getPointeeType().isConstQualified();
      if (!moved && !(opaque && byRef && src.e->getType()->isRecordType())) continue;
      for (const PlaceRef& from : places(src.e, s))
        for (const PlaceRef& r : heldBy(src.e, s))
          // Only a loan into the same local object: what a reference parameter
          // holds (`std::ostream& os`) is unknown, not a loan of itself.
          if (from.place.root.kind == Root::object && r.place.root == from.place.root &&
              mayInvalidate(from.place, r.place)) {
            if (moved)
              return stopAt(call, "moves '" + text(from.place) + "' while it borrows its own '" + text(r.place) +
                                    "' (the move changes what the loan points into)");
            return stopAt(call, "passes '" + text(from.place) + "', which borrows its own '" + text(r.place) +
                                  "', to '" + calleeName(fd) + "', which may move it");
          }
    }
  }
  return false;
}

// What an own function with a summary writes, per operand (callEffects).
void LoanChecker::ownSummaryWrites(CallSite& c, State& s) {
  auto& ops = c.ops;
  auto& own = c.own;
  auto& ownChanges = c.ownChanges;
  auto& ownKeeps = c.ownKeeps;
  auto& ownDirect = c.ownDirect;
  auto& ownThrough = c.ownThrough;
  for (const auto& [slot, path] : own->writes)
    if (const Operand* o = operandFor(ops, slot)) {
      bool viaHeld = false;
      std::vector<PlaceRef> m = mapSlot(ops, slot, path, s, &viaHeld);
      std::size_t k = static_cast<std::size_t>(o - ops.data());
      (viaHeld ? ownThrough : ownDirect)[k] = 1;
      ownChanges[k].insert(ownChanges[k].end(), m.begin(), m.end());
      ownKeeps[k].insert(ownKeeps[k].end(), m.size(), own->keepsOf(slot, path));
    }
  for (const auto& [slot, path] : own->heldWrites)
    if (const Operand* o = operandFor(ops, slot)) {
      // Resolve the pointer fields of a reference argument as writes
      // through the whole parameter or the parameter enclosing it.
      std::vector<PlaceRef> m = !o->object && byReference(*o) && o->e->isGLValue()
                                   ? heldBy(o->e, s, /*throughWrite=*/true)
                                   : heldByOperand(*o, s);
      for (PlaceRef& b : m) {
        b.loan = -1;
        if (!path.empty()) b.place.path.insert(b.place.path.end(), path.begin() + 1, path.end());
        widen(b.place);
      }
      std::size_t k = static_cast<std::size_t>(o - ops.data());
      ownThrough[k] = 1;
      ownChanges[k].insert(ownChanges[k].end(), m.begin(), m.end());
      ownKeeps[k].insert(ownKeeps[k].end(), m.size(), 0);
    }
}

// What each operand reaches and whether the call writes it (callEffects): refs, through,
// compared, heldLoans, readOnlyLoans and port.
void LoanChecker::operandReaches(CallSite& c, State& s) {
  auto& call = c.call;
  auto& fd = c.fd;
  auto& ops = c.ops;
  auto& rule = c.rule;
  auto& effect = c.effect;
  auto& md = c.md;
  auto& own = c.own;
  auto& ownDirect = c.ownDirect;
  auto& ownThrough = c.ownThrough;
  auto& heldLoans = c.heldLoans;
  auto& readOnlyLoans = c.readOnlyLoans;
  auto& refs = c.refs;
  auto& through = c.through;
  auto& compared = c.compared;
  auto& port = c.port;
  auto& wholeEffect = c.wholeEffect;
  auto& copiedValue = c.copiedValue;
  for (std::size_t k = 0; k < ops.size(); ++k) {
    const Operand& o = ops[k];
    bool loanBearing = operandLoanBearing(o);
    bool written = false;
    std::vector<PlaceRef> held;
    bool objectPointer = o.object && o.e->getType()->isPointerType();
    QualType type = objectPointer ? o.e->getType()->getPointeeType() : o.e->getType();
    if (loanBearing)
      held = objectPointer ? heldIn(values(o.e, s), type, o.e, s)
             : o.e->isGLValue() ? heldBy(o.e, s)
                                : values(o.e, s);
    // A polymorphic object, or one that holds a reference to one. Not a local
    // output stream (STN-170 part 1): its dynamic type is std's own, and it holds
    // nothing from the program (above). STN-216: an object of a final class is of
    // that class: its own methods run, with their summaries.
    // STN-258: a declared effect is all that the function does, also what
    // it reaches through the object (a call that runs that function, not
    // an override: CalleeSource::dispatched has no declared effect).
    if (const CXXRecordDecl* rd = type->getAsCXXRecordDecl();
        !wholeEffect && rd && rd->hasDefinition() && rd->isPolymorphic() &&
        !rd->getDefinition()->hasAttr<FinalAttr>() && localAnyStream(o.e).empty() && !ownedPolymorphic(o.e))
      port = true;
    for (const PlaceRef& r : held)
      if (const auto* f = dyn_cast_or_null<FieldDecl>(r.place.root.decl);
          f && r.place.root.kind == Root::referent && !wholeEffect)
        if (const CXXRecordDecl* rd = f->getType()->getPointeeCXXRecordDecl(); rd && rd->hasDefinition() && rd->isPolymorphic())
          port = true;
    if (own != nullptr) {
      written = ownDirect[k] != 0;
    } else if (o.object) {
      bool nonConst = md == nullptr || !md->isConst();
      written = effect == Effect::self || effect == Effect::writeAccess || effect == Effect::insert ||
                (effect == Effect::standard && nonConst);
    } else if (effect == Effect::standard || effect == Effect::insert) {
      bool refParam = !o.param.isNull() && o.param->isReferenceType();
      bool constRef = refParam && o.param->getPointeeType().isConstQualified();
      written = refParam && !constRef;
      if (o.param.isNull() && o.e->isGLValue()) written = true;  // variadic/unknown: cautious
      // [container.reqmts] emplace, [map.modifiers] try_emplace: an lvalue
      // given to a forwarding reference (`Args&&` collapsed to T&) is an
      // argument of the element's constructor. When the element is built
      // only from builtin types and std templates (stdOnly), that
      // constructor copies from it and writes nothing.
      if (written && rule.insertsArguments && md != nullptr && inStd(*md) && !ops.empty() &&
          ownerOperand(ops.front()))
        if (const auto* lr = o.param->getAs<LValueReferenceType>(); lr != nullptr && !lr->isSpelledAsLValue() &&
                                                                     stdOnly(valueType(operandType(ops.front()))))
          written = false;
    }
    // A move into the call consumes the place, whatever the summary says about
    // the rest (P-d): a non-const T&& parameter, or the object in an &&-qualified
    // method, may take the contents (`o.value_or(std::move(v))`,
    // `std::move(o).value_or(d)`). Loans into the owned storage die.
    if (own == nullptr && !written && !rule.forwards) {
      if (o.object)
        written = md != nullptr && md->getRefQualifier() == RQ_RValue && !md->isConst();
      else
        written = !o.param.isNull() && o.param->isRValueReferenceType() &&
                  !o.param->getPointeeType().isConstQualified();
    }
    if (byReference(o))
      refs.push_back({operandPlaces(o, s), written, false, k,
                      !(o.object && (effect == Effect::insert || appendsWithinCapacity(call, s))), true});
    if (loanBearing) {
      // A lambda (operator() const), proxy or an unknown call can write through
      // the exclusive loans; summaries say when it does not happen.
      bool writesThrough = own != nullptr ? ownThrough[k] != 0
                          : effect == Effect::standard || effect == Effect::insert;
      // A std container's own method copies, moves and destroys elements but does
      // not write through what they borrow, if the elements run no user code. An
      // argument is built into an element (copied, or given to its constructor):
      // without user code, nothing is written through its loans.
      if (own == nullptr && md != nullptr && inStd(*md) && !ops.empty() && ownerOperand(ops.front())) {
        QualType container = operandType(ops.front());
        QualType element = valueType(container);
        if (o.object ? elementsRunNoUserCode(element)
                     : stdOnly(element) || (elementsRunNoUserCode(element) && copiesElement(container, o.e->getType())))
          writesThrough = false;
      }
      // An implicit or defaulted operator= copies or moves field by field:
      // loan-carrying fields (views, pointers) get new values, but nothing is
      // written through what they point to, if no user code runs.
      if (md != nullptr && (md->isCopyAssignmentOperator() || md->isMoveAssignmentOperator()) &&
          !md->isUserProvided()) {
        std::set<const CXXRecordDecl*, SrcLess> seen;
        if (memberwiseRunsNoUserCode(fd_.getASTContext().getCanonicalTagType(md->getParent()), seen)) writesThrough = false;
      }
      // STN-117: an algorithm that only copies elements assigns copies of a
      // value of the element type; it does not write through it. A container
      // given as its range (`std::ranges::fill(v, p)`) gets new elements, which
      // `written` covers; what the old ones point to is not written. A view's
      // loans are the elements themselves and stay written through.
      if (!copiedValue.isNull() && !o.object &&
          (fd_.getASTContext().hasSameUnqualifiedType(o.e->getType().getNonReferenceType().getCanonicalType(),
                                                      copiedValue) ||
           (rangeType(o.e->getType()) && !viewLike(o.e->getType()) && ownsStorage(o.e->getType()))))
        writesThrough = false;
      // STN-154: a lambda that writes what it captures by reference writes
      // through its loans also in a std function that itself only reads
      // (`find_if` is `access`): the call runs the lambda.
      if (own == nullptr && !writesThrough)
        if (const CXXRecordDecl* lrd = type->getAsCXXRecordDecl(); lrd != nullptr && lrd->isLambda())
          writesThrough = lambdaWritesCaptures(*lrd);
      std::vector<PlaceRef> excl;
      for (const PlaceRef& r : held)
        if (r.exclusive) excl.push_back(r);
      readOnlyLoans[k] = excl.empty() && !held.empty();
      if (writesThrough && own == nullptr) through.insert(through.end(), excl.begin(), excl.end());
      // G3: a writable pointer (`int*`) copied from what a parameter holds
      // (`int* q = v[0];` with a `const std::vector<int*>& v`) borrows it
      // shared, as the read of v does, but writes through it are allowed:
      // the const of v is shallow. For the alias check it writes.
      bool heldWritable = false;
      if (type->isPointerType() && !type->getPointeeType().isConstQualified())
        for (const PlaceRef& r : held) heldWritable = heldWritable || r.place.root.held;
      // Iterators, views and pointers may overlap each other (a range); hidden
      // references (lambda capture, reference member) may not.
      const CXXRecordDecl* rd = type->getAsCXXRecordDecl();
      bool positions = type->isPointerType() || (rd != nullptr && isGslPointer(rd));
      refs.push_back({held, writesThrough && (!excl.empty() || heldWritable), positions, k});
      // G3 inside one argument, checked below: an argument value that holds
      // loans, given to a call that may write through them, whose class can
      // change a class object through one of its fields. Not a copy or move
      // of the value itself by an implicit constructor, which writes through
      // nothing.
      const auto* ctor = dyn_cast_or_null<CXXConstructorDecl>(fd);
      bool copiesValue = ctor != nullptr && copiesValueOnly(*ctor);
      if (writesThrough && !excl.empty() && rd != nullptr && !positions && !copiesValue && !o.object &&
          changesClassThrough(type))
        heldLoans.push_back({k, held});
      // A comparison requires the same object only for positions (iterators,
      // pointers). A view (string_view, span) is itself a range, with begin():
      // `==` compares the contents (pork_examples_2/10).
      bool range = rd != nullptr && rd->hasDefinition() &&
                   !lookupName(*rd->getDefinition(), "begin").empty();
      compared.push_back(range ? std::vector<PlaceRef>{} : held);
    }
  }
}

// A stored loan can change what an external object holds. From that
// point the entry condition no longer proves separation, also at joins.
bool LoanChecker::entrySeparated(const Root& a, const Root& b, const State& s) const {
  if (a.held == b.held || !s.heldOutside.empty() || !ownParameterOrSelf(a.held ? b : a)) return false;
  auto holder = holderSlot(a.held ? a : b);
  auto input = holderSlot(a.held ? b : a);
  if (!holder || !input) return false;
  for (auto [h, i] : spanInputs(fd_, types_))
    if (h == static_cast<unsigned>(*holder) && i == static_cast<unsigned>(*input)) return true;
  return false;
}

// The span and buffer arguments of a call that fills a span (spanInputs) are separate.
bool LoanChecker::spanInputChecks(CallSite& c, State& s) {
  auto& call = c.call;
  auto& fd = c.fd;
  auto& ops = c.ops;
  auto& firstArg = c.firstArg;
  // A local owner can have acquired an external allocation by move,
  // including a move into a value parameter followed by another move.
  // Only rely on a local root for storage that moves by copying its bytes.
  auto movableStorage = [&](const Root& r) {
    if (r.kind != Root::object && r.kind != Root::temporary && r.kind != Root::extended) return false;
    QualType t = placeRootType(r);
    return t.isNull() || t->isIncompleteType() || types_.loanBearing(t) ||
           !t.isTriviallyCopyableType(fd_.getASTContext());
  };
  if (fd != nullptr) {
    for (auto [h, i] : spanInputs(*fd, types_)) {
      const Operand* holder = operandFor(ops, h);
      const Operand* input = operandFor(ops, i);
      // operands() can omit streams and format literals. In that case
      // the remaining operands need not have their formal slot numbers.
      if (ops.size() != firstArg + fd->getNumParams() || !holder || !input)
        return stopAt(call, "cannot identify the span and buffer arguments of '" + calleeName(fd) + "'");
      auto targets = heldByOperand(*holder, s);
      auto sources = operandPlaces(*input, s);
      if (targets.empty() || sources.empty())
        return stopAt(call, "cannot establish separate storage for the span and buffer in '" + calleeName(fd) + "'");
      for (const PlaceRef& target : targets)
        for (const PlaceRef& source : sources)
          // A local shared owner can be a copy or the result of weak_ptr::lock.
          // Its storage can still be what an unknown external span points
          // into, even when the owner itself is local (STN-236).
          if (target.place.root == kOutside || source.place.root == kOutside ||
              sharedForm(target.place) || sharedForm(source.place) ||
              movableStorage(target.place.root) || movableStorage(source.place.root) ||
              (mayOverlap(target.place, source.place, false) && !entrySeparated(target.place.root, source.place.root, s)))
            return stopAt(call, "the span held by " + (h == 0 ? std::string("the receiver") : "argument " + std::to_string(h)) +
                                  " of '" + calleeName(fd) + "' may point into the buffer '" + text(source.place) + "'");
    }
  }
  return false;
}

// STN-74: an iterator argument of a container's own member points into the object.
bool LoanChecker::ownIteratorChecks(CallSite& c, State& s) {
  auto& call = c.call;
  auto& fd = c.fd;
  auto& ops = c.ops;
  auto& rule = c.rule;
  auto& md = c.md;
  auto& firstArg = c.firstArg;
  // STN-74: an argument of the container's own iterator type (insert, erase,
  // emplace_hint ...) must point into the object: everything it borrows must be
  // able to be the object ([sequence.reqmts]: p is an iterator in a). Independent
  // of summaries/std.txt: a missing row must not make the model unsound.
  // splice/splice_after deliberately take iterators into the other list: only the
  // position (first argument) applies there.
  if (md != nullptr && !ops.empty() && ops.front().object && isOwnerMethod(*md)) {
    std::vector<PlaceRef> object = operandPlaces(ops.front(), s);
    std::string fname = md->getNameAsString();
    bool splice = fname == "splice" || fname == "splice_after";
    for (std::size_t k = firstArg; k < ops.size(); ++k) {
      if (splice && k != firstArg) continue;
      unsigned param = static_cast<unsigned>(k - firstArg);
      if (param >= md->getNumParams() || !ownIterator(*md->getParent(), md->getParamDecl(param)->getType()))
        continue;
      // STN-142: a range that does not start in the first parameter is input data
      // (s.replace(i1, i2, j1, j2): [j1, j2) anywhere, [string.replace]); that it
      // is a range is checked separately.
      if (std::ranges::any_of(rule.intervals, [&](const auto& iv) {
            return iv.first >= 1 && (param == iv.first || param == iv.second);
          }))
        continue;
      // A template parameter (insert(p, InputIt i, InputIt j)) deduced to the
      // container's iterator type is a range from somewhere else.
      if (md->getPrimaryTemplate() != nullptr)
        if (const FunctionDecl* pattern = md->getTemplateInstantiationPattern();
            pattern != nullptr && param < pattern->getNumParams() &&
            pattern->getParamDecl(param)->getType().getNonReferenceType()->getAs<TemplateTypeParmType>() != nullptr)
          continue;
      const Operand& o = ops[k];
      std::vector<PlaceRef> held = o.e->isGLValue() ? heldBy(o.e, s) : values(o.e, s);
      std::string name = calleeName(fd);
      if (held.empty() || object.empty())
        return stopAt(call, "the iterator argument of '" + name + "' must point into its object");
      for (const PlaceRef& h : held) {
        bool into = false;
        for (const PlaceRef& b : object) into = into || mustPointInto(h.place, b.place);
        if (!into)
          return stopAt(call, "the iterator argument of '" + name + "' must point into '" +
                                text(object.front().place) + "', not '" + text(h.place) + "'");
      }
    }
  }
  return false;
}

// Two iterators compared or subtracted point into the same object (STN-136).
bool LoanChecker::iteratorComparisonChecks(CallSite& c, State&) {
  auto& call = c.call;
  auto& fd = c.fd;
  auto& ops = c.ops;
  auto& compared = c.compared;
  // Comparison of two iterators: they must point into the same object (otherwise
  // UB).
  // [type.info]: == and != between two std::type_info compare the types,
  // not positions: the objects need not be the same (STN-212).
  const auto* typeInfo = fd != nullptr && ops.size() == 2
                             ? ops[0].e->getType().getNonReferenceType()->getAsCXXRecordDecl()
                             : nullptr;
  const bool typeCompare = typeInfo != nullptr && typeInfo->getQualifiedNameAsString() == "std::type_info" &&
                           pork::library::systemDeclaration(*typeInfo);
  if (fd != nullptr && comparison(fd->getOverloadedOperator()) && compared.size() == 2 && ops.size() == 2 &&
      !typeCompare && !rangeForBounds(ops[0].e, ops[1].e)) {
    // Every possible origin must be the same object (it = c ? v.begin() :
    // w.begin()).
    if (!compared[0].empty() && !compared[1].empty())
      if (auto d = differentObjects(compared[0], compared[1]))
        return stopAt(call, "compares '" + d->first + "' with '" + d->second + "', which are not known to be the same object");
  }
  // STN-136: j - i for two iterators requires the same sequence
  // ([iterator.requirements.general]); it - n has only one loan-carrying operand.
  if (fd != nullptr && fd->getOverloadedOperator() == OO_Minus && compared.size() == 2 && ops.size() == 2 &&
      !compared[0].empty() && !compared[1].empty())
    if (auto d = differentObjects(compared[0], compared[1]))
      return stopAt(call, "subtracts '" + d->second + "' from '" + d->first + "', which are not known to be the same object");
  return false;
}

// The iterator arguments of a std function: their roles, ranges and positions (STN-77, STN-135,
// STN-137, positionIn).
bool LoanChecker::rangeChecks(CallSite& c, State&) {
  auto& call = c.call;
  auto& fd = c.fd;
  auto& rule = c.rule;
  auto& own = c.own;
  auto& firstArg = c.firstArg;
  auto& refs = c.refs;
  // STN-77: the argument roles are in summaries/std.txt (interval(i,j)). Without
  // a row and with two or more iterators the roles are unknown: rejected.
  if (freeStdFunction(fd)) {
    std::size_t iterators = 0;
    for (const Reach& r : refs) iterators += r.loanSet ? 1 : 0;
    if (iterators >= 2 && rule.origin.empty())
      return stopAt(call, "the iterator arguments of '" + calleeName(fd) +
                            "' have no roles in summaries/std.txt (interval(i,j))");
  }
  // A range (first, last) points into the same object; std::sort(v.begin(),
  // w.end()) is not a range. STN-135: also a std constructor with interval(i,j)
  // in its row (subrange{first, last}, span(first, last), vector(first, last)).
  // STN-137: also a std member function with such a row (x.assign(first, last),
  // x.insert(p, first, last)).
  if (freeStdFunction(fd) ||
      (fd != nullptr && pork::library::systemDeclaration(*fd) && !rule.intervals.empty()))
    for (std::size_t i = 0; i < refs.size(); ++i)
      for (std::size_t j = i + 1; j < refs.size(); ++j) {
        if (!refs[i].loanSet || !refs[j].loanSet || !inInterval(rule, refs[i].operand, refs[j].operand, firstArg))
          continue;
        if (refs[i].places.empty() || refs[j].places.empty()) continue;
        if (auto d = differentObjects(refs[i].places, refs[j].places))
          return stopAt(call, "the range (first, last) of '" + calleeName(fd) + "' is '" + d->first +
                                "' to '" + d->second + "', which are not known to be the same object");
      }
  // positionIn(i,j): parameter j is a position in the range parameter i
  // ([alg.rotate] middle, [alg.nth.element] nth, [list.ops] splice's i):
  // an iterator that is not known to point into that range is undefined
  // (`std::ranges::rotate(v, w.begin())`). The range is what the operand
  // denotes (a container) or, for a view, what it holds.
  if (own == nullptr && fd != nullptr && pork::library::systemDeclaration(*fd))
    for (const auto& [x, y] : rule.positionIn) {
      // A view operand (std::span, a subrange) has both what it denotes
      // and what it holds: its positions are in what it holds.
      bool view = false;
      for (const Reach& range : refs)
        if (range.operand == x + firstArg && range.loanSet && !range.places.empty()) view = true;
      for (const Reach& range : refs) {
        if (range.operand != x + firstArg || range.places.empty() || range.loanSet != view) continue;
        for (const Reach& pos : refs) {
          if (pos.operand != y + firstArg || !pos.loanSet || pos.places.empty()) continue;
          for (const PlaceRef& r : range.places)
            for (const PlaceRef& q : pos.places) {
              bool inside = range.loanSet ? mustBeSameObject(q.place, r.place) && !manyObjects(q.place.root)
                                          : mustPointInto(q.place, r.place);
              if (!inside)
                return stopAt(call, "the position argument of '" + calleeName(fd) + "' is '" + text(q.place) +
                                      "', which is not known to point into its range '" + text(r.place) + "'");
            }
        }
      }
    }
  return false;
}

// An operand the call changes through a reference field, another owner (STN-236) or a string
// copy's destination.
bool LoanChecker::writtenOperandChecks(CallSite& c, State& s) {
  auto& call = c.call;
  auto& fd = c.fd;
  auto& ops = c.ops;
  auto& own = c.own;
  auto& firstArg = c.firstArg;
  auto& refs = c.refs;
  // G3 through reference fields: the call writes what a reference field reaches
  // (absolute places, Spawner::game_). A reference operand into the same place is
  // changed during the call (`use(s, s.first())` where use does s.clear()).
  if (own != nullptr)
    for (const Reach& r : refs) {
      if (!r.direct) continue;
      for (const Place& aw : own->absoluteWrites)
        for (const Place& w : atCaller(aw, fd, ops, call, s))
          for (const PlaceRef& a : r.places) {
            // An object outside the function (a parameter) can itself lie in what
            // that reference field reaches (`other(s, q)` with q an element in
            // s.game_.players): not only loans in owned storage.
            if (mayInvalidate(w, a.place) || overlap(w, a.place) ||
                (external(a.place.root) && !(a.place.root == w.root) && mayAlias(w.root, a.place.root, false)))
              return stopAt(call, "operand '" + text(a.place) + "' of the call to '" +
                                    (calleeName(fd)) + "' may be changed by the call " +
                                    (w == aw || !capturedByLambda(aw) ? "through a reference field"
                                                                      : "through what the lambda captures by reference") +
                                    " ('" + text(w) + "')");
          }
    }
  // STN-236: the call writes the object behind a std::shared_ptr<T> through
  // some owner; an operand that borrows from the object of any owner of a T
  // may be changed under the call (`bump(sp, sp->v[0])`).
  if (own != nullptr)
    for (const Reach& r : refs) {
      if (!r.direct) continue;
      for (const Place& w : own->sharedWrites)
        for (const PlaceRef& a : r.places)
          if (mayInvalidate(w, a.place) || sharedOverlap(w, a.place))
            return stopAt(call, "operand '" + text(a.place) + "' of the call to '" + calleeName(fd) +
                                  "' may be changed by the call through another owner ('" + text(w) + "', STN-236)");
    }
  // [string.copy], [string.view.ops]: s.copy(d, n, pos) writes through d
  // by traits::copy, whose source and destination shall not overlap
  // ([char.traits.require]). The member is const, so the checks below see
  // only reads of s: d shall not reach what s reaches.
  if (fd != nullptr && firstArg == 1 && ops.size() > 1 && stringCopy(*fd))
    for (const Reach& a : refs)
      for (const Reach& b : refs)
        if (a.operand == 0 && b.operand == 1)
          for (const PlaceRef& x : a.places)
            for (const PlaceRef& y : b.places)
              if (mayOverlap(x.place, y.place, false))
                return stopAt(call, "the destination of the call to '" + calleeName(fd) +
                                      "' may point into the characters it copies ('" + text(y.place) + "')");
  return false;
}

// G3: two operands that can reach the same object, where one is written.
bool LoanChecker::aliasChecks(CallSite& c, State& s) {
  auto& call = c.call;
  auto& fd = c.fd;
  auto& ops = c.ops;
  auto& rule = c.rule;
  auto& effect = c.effect;
  auto& own = c.own;
  auto& firstArg = c.firstArg;
  auto& readOnlyLoans = c.readOnlyLoans;
  auto& refs = c.refs;
  // STN-266: the predicate of a wait on a condition variable field captures
  // this, and LockRegions limits it to reading fields other than the
  // condition variable; conditionWait changes those fields at the wait.
  if (const auto* mc = dyn_cast<CXXMemberCallExpr>(call); mc != nullptr && conditions::conditionMember(*mc) != nullptr &&
                                                          conditions::receiverField(*mc) != nullptr)
    return false;
  // copies: a const T& parameter whose value is read before the object is
  // changed.
  auto copiedIn = [&](std::size_t k) {
    return rule.copies && k >= firstArg && !ops[k].param.isNull() && ops[k].param->isLValueReferenceType() &&
           ops[k].param->getPointeeType().isConstQualified() && !operandLoanBearing(ops[k]);
  };
  // A view that only reads what it points to: a pointer to const,
  // std::basic_string_view, std::span<const T>, a const_iterator of a
  // contiguous container.
  auto readOnlyView = [](QualType t) {
    t = t.getNonReferenceType().getCanonicalType();
    if (t->isPointerType()) return t->getPointeeType().isConstQualified();
    const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(t->getAsCXXRecordDecl());
    if (spec == nullptr || pork::library::projectDeclaration(*spec)) return false;
    std::string n = spec->getSpecializedTemplate()->getQualifiedNameAsString();
    const TemplateArgumentList& args = spec->getTemplateArgs();
    if (n == "std::basic_string_view") return true;
    if (args.size() == 0 || args[0].getKind() != TemplateArgument::Type) return false;
    if (n == "std::span") return args[0].getAsType().isConstQualified();
    if (n == "__gnu_cxx::__normal_iterator")
      return args[0].getAsType()->isPointerType() && args[0].getAsType()->getPointeeType().isConstQualified();
    return false;
  };
  auto nodeArgument = [&](std::size_t k) {
    if (!rule.nodeArguments || k < firstArg) return false;
    if (operandLoanBearing(ops[k]) && readOnlyView(ops[k].e->getType())) return true;
    bool constRef = !ops[k].param.isNull() && ops[k].param->isLValueReferenceType() &&
                    ops[k].param->getPointeeType().isConstQualified();
    return constRef && (!operandLoanBearing(ops[k]) || readOnlyLoans[k] != 0);
  };
  auto mayPointIntoObject = [&](std::size_t k) {
    if (k < firstArg) return false;
    if (copiedIn(k) || nodeArgument(k)) return true;
    // STN-150: with `position` and interval(0,j), j is the end of the same range,
    // so also a position in the object (the same object is checked for the
    // range).
    bool intervalEnd = rule.position && std::ranges::any_of(rule.intervals, [&](const auto& iv) {
                         return iv.first == 0 && k == firstArg + iv.second;
                       });
    return (rule.position && k == firstArg) || intervalEnd || (rule.range && operandLoanBearing(ops[k]));
  };
  // G3: two operands that can reach the same object, where one is written. Two
  // loan-carrying values may overlap (an iterator pair is a range).
  for (std::size_t i = 0; i < refs.size(); ++i)
    for (std::size_t j = i + 1; j < refs.size(); ++j) {
      // two iterator parameters of one type of the program's own
      // function point into one object (the callee takes them so); the
      // arguments must, and then they are a range, not an alias.
      if (fd != nullptr && !library::usesLibraryLoanRules(*fd) && refs[i].loanSet && refs[j].loanSet && refs[i].operand >= firstArg &&
          refs[j].operand >= firstArg) {
        unsigned pi = static_cast<unsigned>(refs[i].operand - firstArg);
        unsigned pj = static_cast<unsigned>(refs[j].operand - firstArg);
        if (pi < fd->getNumParams() && pj < fd->getNumParams()) {
          const ParmVarDecl* gi = iteratorGroup(*fd, fd->getParamDecl(pi));
          if (gi != nullptr && gi == iteratorGroup(*fd, fd->getParamDecl(pj))) {
            if (refs[i].places.empty() || refs[j].places.empty())
              return stopAt(call, "the iterator arguments " + std::to_string(pi + 1) + " and " + std::to_string(pj + 1) +
                                    " of '" + calleeName(fd) + "' must point into the same object");
            if (auto d = differentObjects(refs[i].places, refs[j].places))
              return stopAt(call, "the iterator arguments " + std::to_string(pi + 1) + " and " + std::to_string(pj + 1) +
                                    " of '" + calleeName(fd) + "' are '" + d->first + "' and '" + d->second +
                                    "', which are not known to be the same object");
            continue;
          }
        }
      }
      if (!refs[i].written && !refs[j].written) continue;
      if (refs[i].operand == refs[j].operand) continue;  // the same operand
      // a position in a range argument (positionIn), or its begin
      // (beginOf), of a range form of a std::ranges algorithm.
      if (own == nullptr && rangePosition(rule, refs[i].operand, refs[j].operand, firstArg, ops)) continue;
      // STN-112: two pointers to an own function are like two references
      // (copy(&a, &a)); only std iterators and views form ranges. LC11 (review
      // 2026-12-04): likewise two views or iterators (two_spans(m, m)): the own
      // function counts the referents of two parameters as different objects
      // (mayAlias).
      bool pointerPair = fd != nullptr && !library::usesLibraryLoanRules(*fd);
      if (refs[i].loanSet && refs[j].loanSet && !pointerPair) {
        // STN-77: a std function without a summary that can write through the
        // iterators: overlapping iterators must be a range (first, last).
        // std::copy(b, e, d) with d in [b, e) is UB.
        if (own == nullptr && effect == Effect::standard && freeStdFunction(fd) && !selfIterSwapDefined(fd, call) &&
            !inInterval(rule, refs[i].operand, refs[j].operand, firstArg) &&
            !bothInput(rule, refs[i].operand, refs[j].operand, firstArg) &&
            !samePosition(rule, refs[i].operand, refs[j].operand, firstArg, ops) &&
            !offsetPosition(rule, refs[i].operand, refs[j].operand, firstArg, ops))
          for (const PlaceRef& a : refs[i].places)
            for (const PlaceRef& b : refs[j].places)
              if (mayOverlap(a.place, b.place, false) && !entrySeparated(a.place.root, b.place.root, s)) {
                std::string places = "'" + text(a.place) + "'";
                if (a.place != b.place) places += " and '" + text(b.place) + "'";
                return stopAt(call, "iterator arguments " + std::to_string(refs[i].operand + 1) + " and " +
                                      std::to_string(refs[j].operand + 1) + " of '" + calleeName(fd) +
                                      "' may point into the same object (" + places +
                                      "). The algorithm may write through one of them. "
                                      "Use iterators into separate objects");
              }
        continue;
      }
      // The summary says the argument may point into the object (a position).
      const Operand& oi = ops[refs[i].operand];
      const Operand& oj = ops[refs[j].operand];
      if ((oi.object && mayPointIntoObject(refs[j].operand)) || (oj.object && mayPointIntoObject(refs[i].operand)))
        continue;
      // The position and the value copied in may both point into the object
      // (v.insert(v.begin(), v[0])).
      if ((copiedIn(refs[i].operand) && mayPointIntoObject(refs[j].operand)) ||
          (copiedIn(refs[j].operand) && mayPointIntoObject(refs[i].operand)))
        continue;
      if (distinctElements(oi.e, oj.e)) continue;  // STN-86: values[0], values[1]
      // [utility.swap]: std::swap(v[i], v[j]) of a trivially copyable
      // type is copies of the bits, defined when i == j. Not for other
      // types: a self move assignment, and std may assume an rvalue
      // reference argument is unique ([res.on.arguments]/1.3).
      if (selfSwapDefined(fd, call, oi.e, oj.e)) continue;
      if (types_.owningFields().permitsSelf(fd)) {
        const auto* lhs = dyn_cast<DeclRefExpr>(oi.e->IgnoreParens());
        const auto* rhs = dyn_cast<DeclRefExpr>(oj.e->IgnoreParens());
        const auto* local = lhs ? dyn_cast<VarDecl>(lhs->getDecl()) : nullptr;
        if (local && rhs && local == rhs->getDecl() && local->hasLocalStorage() &&
            !local->getType()->isReferenceType()) continue;
      }
      if (selfAssignDefined(fd) || guardedSelfMove(call, types_.owningFields())) continue;
      for (const PlaceRef& a : refs[i].places)
        for (const PlaceRef& b : refs[j].places)
          if (mayOverlap(a.place, b.place, false) && !entrySeparated(a.place.root, b.place.root, s))
            return stopAt(call, "operands '" + text(a.place) + "' and '" + text(b.place) + "' of the call to '" +
                                  (calleeName(fd)) +
                                  "' may be the same object and one is changed");
    }
  return false;
}

// G3 inside one argument: one value that holds an exclusive loan of an
// object and a loan into that object's storage, given to a call
// that may write through its loans, gives the callee two names for parts
// of one object, as two arguments would: `f(H{w, w[0]})` with
// `struct H { std::vector<int>& a; int& e; }`, where f appends to w and
// then writes the element. Loans of the same place (two positions in one
// range) are not checked here.
bool LoanChecker::heldLoanChecks(CallSite& c, State&) {
  auto& call = c.call;
  auto& fd = c.fd;
  auto& heldLoans = c.heldLoans;
  if (checking_)
    for (const auto& [k, held] : heldLoans)
      for (const PlaceRef& x : held)
        for (const PlaceRef& y : held) {
          if (!x.exclusive || x.place == y.place || !mayInvalidate(x.place, y.place)) continue;
          return stopAt(call, "operand " + std::to_string(k + 1) + " of the call to '" + calleeName(fd) + "' holds '" +
                                text(x.place) + "' and '" + text(y.place) +
                                "': the call may change '" + text(x.place) + "' through one and use '" +
                                text(y.place) + "' through the other");
        }
  return false;
}

// STN-89: what a call without its own summary can change may be empty
// afterwards; new elements in a container come from the arguments.
void LoanChecker::emptiedByCall(CallSite& c, State& s) {
  auto& call = c.call;
  auto& fd = c.fd;
  auto& ops = c.ops;
  auto& rule = c.rule;
  auto& effect = c.effect;
  auto& own = c.own;
  auto& firstArg = c.firstArg;
  auto& refs = c.refs;
  if (own == nullptr && effect != Effect::identity) {
    bool stdCallee = fd != nullptr && library::usesLibraryLoanRules(*fd);
    bool anyWritten = false;
    std::vector<Place> emptied;
    for (const Reach& w : refs) {
      if (!w.written) continue;
      anyWritten = true;
      const Operand& o = ops[w.operand];
      QualType t = o.object && o.e->getType()->isPointerType() ? o.e->getType()->getPointeeType()
                                                                : o.e->getType().getNonReferenceType();
      // STN-112: a pointer the call writes can be null afterwards
      // (std::ranges::swap(p, z) with z == nullptr). swap and exchange then set
      // the exact state (swaps, exchanges).
      // std::advance(it, n) on a std iterator that is a pointer is `it +=
      // n` ([iterator.operations]): it stays in its object, and the step
      // is checked as one (steppedIterator).
      if (auto adv = library::iteratorAdvance(call);
          adv && !w.loanSet && stdCallee && isStdIteratorPointer(adv->iterator->getType()) &&
          o.e->IgnoreParenImpCasts() == adv->iterator->IgnoreParenImpCasts())
        continue;
      if (!w.loanSet && t->isPointerType()) {
        for (const PlaceRef& r : w.places) emptied.push_back(norm(r.place));
        continue;
      }
      if (w.loanSet) continue;
      // An observing pointer field in what the call writes can be null
      // afterwards.
      {
        std::vector<const FieldDecl*> path;
        std::vector<std::vector<const FieldDecl*>> obs;
        observingPaths(t, path, obs);
        for (const PlaceRef& r : w.places)
          for (const auto& op : obs) {
            Place p = norm(r.place);
            p.path.insert(p.path.end(), op.begin(), op.end());
            emptied.push_back(p);
          }
      }
      if (!containsUnique(t)) continue;
      if (o.object && (rule.keepsElements || rule.insertsArguments)) {
        // value_type (std::map: pair<const K, V>), not the first template
        // argument (K).
        QualType el = valueType(t);
        if (el.isNull()) el = elementType(t);
        if (!rule.insertsArguments || el.isNull() || !containsUnique(el)) continue;
        std::vector<const Operand*> args;
        for (const Operand& a : ops)
          if (!a.object && !operandLoanBearing(a)) args.push_back(&a);
        bool newEmpty = args.empty();
        if (isValuelessOwner(el)) {
          // STN-196, STN-197: every constructor makes the object (T() without
          // arguments); only a copy or a move of one that may be valueless
          // gives one, and an owner inside T may still be empty.
          newEmpty = containsUnique(elementType(el));
          for (const Operand* a : args)
            if (isValuelessOwner(a->e->getType())) newEmpty = newEmpty || valueMaybeEmpty(a->e, s);
        } else if (!newEmpty && isUniquePtr(el)) {
          for (const Operand* a : args) newEmpty = newEmpty || valueMaybeEmpty(a->e, s);
        } else if (!newEmpty) {
          newEmpty = args.size() != 1 ||
                     !fd_.getASTContext().hasSameUnqualifiedType(args[0]->e->getType().getNonReferenceType(), el) ||
                     valueMaybeEmpty(args[0]->e, s);
        }
        // an element that std builds with its own constructor from arguments
        // without unique_ptr: only the parts that some constructor can leave
        // empty.
        std::optional<std::vector<Path>> parts;
        if (newEmpty && !args.empty() && !isUniquePtr(el) &&
            std::ranges::none_of(args, [&](const Operand* a) { return containsUnique(a->e->getType()); }))
          parts = constructorEmptyParts(el, fd);
        // the element appended last is the one just given.
        if (!newEmpty && appendsAtBack(call, fd))
          for (const PlaceRef& r : w.places) pushedBack_.push_back(norm(r.place));
        if (newEmpty)
          for (const PlaceRef& r : w.places) {
            Place n = opened(norm(r.place));
            if (!parts) {
              emptied.push_back(n);
              continue;
            }
            for (const Path& q : *parts) {
              Place m = n;
              m.path.insert(m.path.end(), q.begin(), q.end());
              emptied.push_back(m);
            }
          }
        continue;
      }
      // Over units: a `std::unique_ptr<T>&` argument to an own function without a
      // definition here is assumed kept, as a condition on the callee's summary
      // (the core tests it).
      if (keptAssumption(call, fd, o, w.operand - firstArg, w.places)) continue;
      for (const PlaceRef& r : w.places) emptied.push_back(norm(r.place));
    }
    for (const Reach& w : refs)
      if (w.written && w.loanSet) {
        const Operand& o = ops[w.operand];
        QualType t = o.object && o.e->getType()->isPointerType() ? o.e->getType()->getPointeeType()
                                                                  : o.e->getType().getNonReferenceType();
        if (reachesUnique(t))
          for (const PlaceRef& r : w.places) emptied.push_back(norm(r.place));
      }
    for (const Place& e : emptied) setEmpty(e, s);
    if (anyWritten && !stdCallee) s.outsideEmpty = true;
  }
}

// The changes and stores of an own function with a summary.
bool LoanChecker::applyOwnSummary(CallSite& c, State& s) {
  auto& call = c.call;
  auto& fd = c.fd;
  auto& ops = c.ops;
  auto& own = c.own;
  auto& ownChanges = c.ownChanges;
  auto& ownKeeps = c.ownKeeps;
  for (std::size_t k = 0; k < ownChanges.size(); ++k)
    for (std::size_t i = 0; i < ownChanges[k].size(); ++i)
      changeKeeping(ownChanges[k][i].place, call, s, ownKeeps[k][i]);
  for (const Place& aw : own->absoluteWrites) {
    const unsigned char bits = own->absoluteKeepsOf(aw);
    for (const Place& p : atCaller(aw, fd, ops, call, s)) changeKeeping(p, call, s, bits);
  }
  for (const Place& sw : own->sharedWrites) change(sw, call, s);  // STN-236
  // STN-93: the loans the callee stores in its operands.
  for (const Summary::Store& st : own->stores) {
    if (error_) return true;
    std::vector<PlaceRef> where = mapSlot(ops, st.slot, st.path, s);
    std::vector<PlaceRef> incoming;
    if (st.src.slot < 0) incoming = atCaller(st.src.place, st.src.exclusive, fd, ops, call, s);
    else incoming = mapRet(ops, st.src, s);
    for (PlaceRef& r : incoming) r.loan = -1;
    if (incoming.empty()) continue;
    for (const PlaceRef& w : where) {
      const VarDecl* vd = w.place.path.empty() ? rootVar(w.place) : localHolder(w.place);
      if (vd != nullptr && vd->hasLocalStorage() && !vd->getType()->isReferenceType() &&
          vd->getParentFunctionOrMethod() == &fd_) {
        growLocal(vd, incoming, call, s, false);
      } else if (w.place.root.kind == Root::referent || w.place.root.kind == Root::self) {
        escape(incoming, call, "may store");
        if (!error_) storeOutside({w}, incoming, call, s);
      } else {
        return stopAt(call, "cannot follow the loans the call may store in '" + text(w.place) + "'");
      }
      if (error_) return true;
    }
  }
  return false;
}

// The changes and stores of a call without an own summary.
void LoanChecker::applyLibraryEffects(CallSite& c, State& s) {
  auto& call = c.call;
  auto& fd = c.fd;
  auto& ops = c.ops;
  auto& rule = c.rule;
  auto& effect = c.effect;
  auto& md = c.md;
  auto& refs = c.refs;
  auto& port = c.port;
  for (const Reach& w : refs) {
    if (!w.written || w.loanSet) continue;
    if (!w.invalidates) {
      // STN-95: the insertion keeps the elements but not the iterators.
      if ((rule.invalidatesIterators || appendsWithinCapacity(call, s)) && ops[w.operand].object)
        for (const PlaceRef& r : w.places) change(r.place, call, s, false, true);
      else
        // An insertion that ends no loan (std::set::insert) still writes.
        for (const PlaceRef& r : w.places)
          changeKeeping(r.place, call, s, kKeepsPointees | kKeepsAddresses | kKeepsPositions);
      continue;
    }
    const Operand& o = ops[w.operand];
    QualType t = o.object && o.e->getType()->isPointerType() ? o.e->getType()->getPointeeType()
                                                              : o.e->getType().getNonReferenceType();
    bool keeps = fd != nullptr && library::usesLibraryLoanRules(*fd) && o.object && rule.keepsValues && isUniquePtr(elementType(t));
    // The object of a call that reaches a polymorphic object: a loan
    // that ends is reported as the call's, as changeOutside does.
    if (o.object && port && effect == Effect::standard) portCall_ = calleeName(fd);
    for (const PlaceRef& r : w.places) {
      if (keeps) change(r.place, call, s, keeps);
      else changeParts(r.place, t, call, s);  // STN-129
    }
    portCall_.clear();
  }
  // Also insertion (std::deque, std::list, std::map): the new elements can hold
  // loans from the arguments. STN-170, STN-171: std's `<<`, `>>` and getline on
  // a local stream copy characters and store no loan in the stream
  // ([ostream.formatted.reqmts], [istream.formatted.reqmts], [string.io]).
  // insert_or_assign is a writeAccess that also inserts its arguments.
  if ((effect == Effect::standard || effect == Effect::insert ||
       (effect == Effect::writeAccess && rule.insertsArguments)) &&
      !localStreamCall(call)) {
    // emplace_back(args...) and the like construct the element
    // from args; an argument copied into it is not stored as a loan.
    std::vector<Operand> stored = ops;
    if (std::set<const Expr*> copied = copiedIntoElement(ops, md); !copied.empty())
      std::erase_if(stored, [&](const Operand& o) { return !o.object && copied.contains(o.e); });
    // [re.alg] A completed search replaces the subranges, and
    // retains no reference to the pattern or the flags.
    if (const auto* source = localcheck::matchSource(fd_, call); source && !call->isGLValue()) {
      const Expr* target = cast<CallExpr>(call)->getArg(1)->IgnoreParenImpCasts();
      const auto* result = cast<VarDecl>(cast<DeclRefExpr>(target)->getDecl());
      growLocal(result, {{{rootOf(source, Root::object), {}}, false}}, call, s, true);
    } else {
      storedByCall(stored, md, rule.exchanges || rule.copiesIn, call, s, pairParts(stored, rule, md));
    }
  }
}

// A call without a summary can store loans in a loan-carrying object that it may
// change (`void point_at(Cursor& out, const std::string& s) { out.text = s; }`):
// after the call the object also borrows what the other operands reach. A local
// variable gets the loans; a parameter or *this gets no loans of anything that
// does not outlive the function, and the summary becomes unknown (the callers
// then see the same effect); the model cannot follow anything else.
// STN-168: emplace(k, v) in a map (`pairArguments` in std.txt) with exactly two
// arguments after an optional position, and not piecewise_construct: the element
// is pair(k, v) ([pairs.pair]). The answer: argument -> the part of value_type it
// initializes. Empty = unknown, the whole element (as before).
std::map<const Expr*, QualType, SrcLess> LoanChecker::pairParts(const std::vector<Operand>& ops, const LoanRule& rule,
                                                                const CXXMethodDecl* md) const {
  if (!rule.pairArguments || ops.empty() || !ops.front().object) return {};
  std::vector<const Expr*> args;
  for (const Operand& o : ops)
    if (!o.object) args.push_back(o.e);
  if (rule.position && !args.empty()) args.erase(args.begin());
  // [map.modifiers], [unord.map.modifiers]: try_emplace(k, args...) builds
  // the key from k alone and the mapped value from args, for any number
  // of args; only k is known here unless there is exactly one more.
  bool tryEmplace = md != nullptr && md->getIdentifier() != nullptr && md->getName() == "try_emplace";
  if (tryEmplace ? args.empty() : args.size() != 2) return {};
  QualType first = args[0]->getType().getNonReferenceType().getCanonicalType().getUnqualifiedType();
  if (const CXXRecordDecl* rd = first->getAsCXXRecordDecl();
      rd != nullptr && inStd(*rd) && rd->getName() == "piecewise_construct_t")
    return {};
  QualType target = ops.front().e->getType();
  if (target->isPointerType()) target = target->getPointeeType();
  const auto* pair = dyn_cast_or_null<ClassTemplateSpecializationDecl>(
      valueType(target).isNull() ? nullptr : valueType(target).getCanonicalType()->getAsCXXRecordDecl());
  if (pair == nullptr || !inStd(*pair) || pair->getName() != "pair" || pair->getTemplateArgs().size() != 2 ||
      pair->getTemplateArgs()[0].getKind() != TemplateArgument::Type ||
      pair->getTemplateArgs()[1].getKind() != TemplateArgument::Type)
    return {};
  std::map<const Expr*, QualType, SrcLess> parts{{args[0], pair->getTemplateArgs()[0].getAsType()}};
  if (args.size() == 2) parts.emplace(args[1], pair->getTemplateArgs()[1].getAsType());
  return parts;
}

// emplace_back/emplace_front(args...) of vector, deque, list and
// forward_list, emplace(pos, args...) of the first three, and
// optional::emplace(args...): the arguments copied into the new element.
std::set<const Expr*> LoanChecker::copiedIntoElement(const std::vector<Operand>& ops, const CXXMethodDecl* md) {
  if (md == nullptr || !inStd(*md) || ops.empty() || !ops.front().object) return {};
  std::string cls = md->getParent()->getNameAsString();
  std::string name = md->getNameAsString();
  bool sequence = cls == "vector" || cls == "deque" || cls == "list" || cls == "forward_list";
  unsigned skip = 0;
  if (sequence && (name == "emplace_back" || name == "emplace_front")) skip = 0;
  else if (sequence && cls != "forward_list" && name == "emplace") skip = 1;
  else if (cls == "optional" && name == "emplace") skip = 0;
  else return {};
  const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(md->getParent());
  if (spec == nullptr || spec->getTemplateArgs().size() == 0 ||
      spec->getTemplateArgs()[0].getKind() != TemplateArgument::Type)
    return {};
  std::vector<const Expr*> args;
  for (const Operand& o : ops)
    if (!o.object) args.push_back(o.e);
  if (args.size() <= skip) return {};
  args.erase(args.begin(), args.begin() + skip);
  return copiedIntoBuilt(md, spec->getTemplateArgs()[0].getAsType(), args);
}

void LoanChecker::storedByCall(const std::vector<Operand>& ops, const CXXMethodDecl* md, bool exchanges, const Expr* call,
                  State& s, const std::map<const Expr*, QualType, SrcLess>& parts) {
  for (std::size_t k = 0; k < ops.size(); ++k) {
    const Operand& o = ops[k];
    if (md == nullptr || !niebloid(*md).empty()) {
      storedThroughView(ops, k, call, s);
      if (error_) return;
    }
    QualType target;
    std::vector<PlaceRef> where;
    if (o.object) {
      if (md != nullptr && md->isConst()) continue;
      target = o.e->getType()->isPointerType() ? o.e->getType()->getPointeeType() : o.e->getType();
      where = operandPlaces(o, s);
    } else if (!o.param.isNull() && o.param->isLValueReferenceType()) {
      if (o.param->getPointeeType().isConstQualified()) continue;
      target = o.param->getPointeeType();
      // STN-117: a std::ranges algorithm does with a range what its iterator
      // form does with ranges::begin(r) and ranges::end(r)
      // ([algorithms.requirements]); it does not assign to the range. A view
      // given as one (`std::ranges::fill(s, 1)` with s a std::span) keeps what
      // it refers to; its elements get the loans (storedThroughView).
      if (md != nullptr && !niebloid(*md).empty() && !exchanges && rangeType(o.param) && !target->isPointerType() &&
          viewLike(target))
        continue;
      where = places(o.e, s);
    } else if (!o.param.isNull() && o.param->isPointerType()) {
      if (o.param->getPointeeType().isConstQualified()) continue;
      target = o.param->getPointeeType();
      where = values(o.e, s);
    } else if (o.param.isNull() && o.e->isGLValue()) {  // variadic/unknown
      target = o.e->getType();
      where = places(o.e, s);
    } else if (QualType r = writableReferent(o.e->getType()); !r.isNull()) {
      // STN-117: an iterator or pointer as a value (std::fill(first, last, w),
      // output to std::copy): what it points to can get the loans.
      target = r;
      where = values(o.e, s);
    } else {
      continue;
    }
    if (!types_.loanBearing(target)) continue;
    // STN-93: a string copies characters from a span. The forwarding
    // reference does not let the string rebind the source span. The call
    // still checks overlap and invalidates loans into the string.
    if (!o.object && md != nullptr && md->getIdentifier() != nullptr &&
        (md->getName() == "append_range" || md->getName() == "assign_range") &&
        md->getParent()->getNameAsString() == "basic_string" && inStd(*md) &&
        pork::library::systemDeclaration(*md)) {
      const auto* span = dyn_cast_or_null<ClassTemplateSpecializationDecl>(target->getAsCXXRecordDecl());
      if (span != nullptr && span->getSpecializedTemplate()->getQualifiedNameAsString() == "std::span" &&
          span->getTemplateArgs()[0].getAsType()->isAnyCharacterType())
        continue;
    }
    // STN-117: an algorithm that only copies elements of the target's type (fill,
    // copy, move, swap_ranges, sort, replace_if; no callable argument but one
    // that gives no loans, callableOnly): the target gets what the source
    // holds, not a loan of the source itself. Also a std::ranges algorithm
    // object, whose iterator form does the same.
    // The elements the call may write: the referent of an iterator, or the
    // value_type of a container given by reference (a range of a std::ranges
    // algorithm: `std::ranges::fill(v, p)`).
    QualType element = o.object ? QualType{} : !writableReferent(o.e->getType()).isNull() ? target : valueType(target);
    bool rangeOperand = !o.object && writableReferent(o.e->getType()).isNull() && !o.param.isNull() &&
                        o.param->isReferenceType() && rangeType(o.param) && !element.isNull();
    bool elementCopy = false;
    if (!o.object && (!writableReferent(o.e->getType()).isNull() || rangeOperand) &&
        (md == nullptr || !niebloid(*md).empty())) {
      auto sameType = [&](QualType t) {
        return !t.isNull() && fd_.getASTContext().hasSameUnqualifiedType(t.getCanonicalType(),
                                                                         element.getCanonicalType());
      };
      elementCopy = true;
      for (std::size_t j = 0; j < ops.size(); ++j) {
        if (j == k) continue;
        QualType t = ops[j].e->getType().getNonReferenceType();
        // std::identity, the default projection ([func.identity]), gives the
        // element itself; std's comparisons ([comparisons], [range.cmp]) give
        // a bool.
        const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
        bool identity = rd != nullptr && inStd(*rd) && rd->getIdentifier() != nullptr &&
                        (rd->getName() == "identity" || rd->getName() == "less" || rd->getName() == "greater" ||
                         rd->getName() == "less_equal" || rd->getName() == "greater_equal" ||
                         rd->getName() == "equal_to" || rd->getName() == "not_equal_to");
        bool ok = (iteratorType(t) && sameType(iteratorReferent(t))) || sameType(t) ||
                  t->isIntegralOrEnumerationType() || t->isNullPtrType() || callableOnly(ops[j], element) || identity;
        elementCopy = elementCopy && ok;
      }
    }
    std::vector<PlaceRef> incoming;
    // own[i]: incoming[i] comes from an iterator of a std container that
    // points into the object the member function is called on
    // (`v.insert(v.begin(), x)`, `v.insert(v.end(), v.begin(), v.end())`):
    // a position in the object, or what its own elements already hold.
    // Neither is a new loan of the object's storage (STN-92).
    std::vector<bool> own;
    auto intoObject = [&](const Operand& other) {
      if (!o.object || md == nullptr || !inStd(*md)) return false;
      const CXXRecordDecl* rd = other.e->getType().getNonReferenceType()->getAsCXXRecordDecl();
      if (rd == nullptr || !inStd(*rd) || rd->getNameAsString().find("iterator") == std::string::npos) return false;
      std::vector<PlaceRef> at = values(other.e, s);
      if (at.empty()) return false;
      for (const PlaceRef& r : at) {
        bool inside = false;
        for (const PlaceRef& w : where)
          inside = inside || (w.place.root == r.place.root && w.place.path.size() <= r.place.path.size() &&
                              std::equal(w.place.path.begin(), w.place.path.end(), r.place.path.begin()));
        if (!inside) return false;
      }
      return true;
    };
    bool fromOwn = false;  // of the operand whose loans are being added
    for (std::size_t j = 0; j < ops.size(); ++j) {
      own.resize(incoming.size(), fromOwn);
      fromOwn = false;
      if (j == k) continue;
      const Operand& other = ops[j];
      if (callableOnly(other, element)) continue;
      fromOwn = intoObject(other);
      // STN-199, [func.wrap.func.con]: `f = callable` keeps a copy of a
      // callable that holds no loans (LocalCheck allows no other).
      if (o.object && md != nullptr && stdFunctionConversion(*md) != nullptr) continue;
      // STN-168: a part of the element whose type carries no loans cannot refer
      // to anything (`m.emplace(std::string_view(s), v)` in map<std::string, V>).
      if (o.object)
        if (auto part = parts.find(other.e); part != parts.end() && !types_.loanBearing(part->second)) continue;
      // A value of the target's own type is a value, also when that type is a
      // pointer (`std::fill(v.begin(), v.end(), &x)` with v a vector<int*>):
      // not an iterator whose elements are copied.
      bool copied = elementCopy && iteratorType(other.e->getType()) &&
                    !fd_.getASTContext().hasSameUnqualifiedType(
                        other.e->getType().getNonReferenceType().getCanonicalType(), element.getCanonicalType());
      if (elementCopy && !copied) {
        // A value of the target's type (fill): what it holds, not itself.
        if (operandLoanBearing(other)) {
          auto held = other.e->isGLValue() ? heldBy(other.e, s) : values(other.e, s);
          incoming.insert(incoming.end(), held.begin(), held.end());
        }
        continue;
      }
      if (copied) {
        if (QualType r = iteratorReferent(other.e->getType()); !r.isNull()) {
          auto inner = heldIn(values(other.e, s), r, other.e, s);
          incoming.insert(incoming.end(), inner.begin(), inner.end());
        }
        continue;
      }
      if (operandLoanBearing(other)) {
        auto held = other.object && other.e->getType()->isPointerType()
                        ? heldIn(values(other.e, s), other.e->getType()->getPointeeType(), other.e, s)
                    : other.e->isGLValue() ? heldBy(other.e, s)
                                           : values(other.e, s);
        incoming.insert(incoming.end(), held.begin(), held.end());
        // A lambda can give a view into what it captures by reference
        // (`[&v] { return View{v}; }`): also what is under the capture.
        if (const CXXRecordDecl* lrd = other.e->getType().getNonReferenceType()->getAsCXXRecordDecl();
            lrd != nullptr && lrd->isLambda())
          for (PlaceRef r : held) {
            r.place = opened(r.place);
            incoming.push_back(r);
          }
        // STN-117: what the elements an iterator points to hold (the source of
        // std::copy).
        if (QualType r = iteratorReferent(other.e->getType()); !r.isNull() && types_.loanBearing(r)) {
          auto inner = heldIn(values(other.e, s), r, other.e, s);
          incoming.insert(incoming.end(), inner.begin(), inner.end());
        }
      }
      // An argument of the container's element type is copied in (push_back(x),
      // insert({k, v})): the element holds what the argument holds, not a loan of
      // the argument itself (which can be a temporary).
      if (o.object && operandLoanBearing(other) && copiesElement(target, other.e->getType())) continue;
      if (o.object && operandLoanBearing(other) && variantTakesCopy(md, target, other.e->getType())) continue;
      // STN-168: an argument of the same type as the part it initializes is
      // copied in.
      if (auto part = parts.find(other.e);
          part != parts.end() && operandLoanBearing(other) &&
          fd_.getASTContext().hasSameUnqualifiedType(part->second.getCanonicalType(),
                                                     other.e->getType().getNonReferenceType().getCanonicalType()))
        continue;
      // An implicit or std assignment of a loan-carrying object
      // (`cs[0] = Cursor{t, 0}`): a memberwise copy of what that argument holds.
      if (o.object && md != nullptr && (md->isCopyAssignmentOperator() || md->isMoveAssignmentOperator()) &&
          (!md->isUserProvided() || inStd(*md)) && operandLoanBearing(other) &&
          fd_.getASTContext().hasSameUnqualifiedType(target.getCanonicalType(),
                                                     other.e->getType().getNonReferenceType().getCanonicalType()))
        continue;
      // A number or an enum copied into an element of only built-in and std types
      // (`m.emplace(1, s)`): nothing in the element can refer to it.
      if (o.object && scalarCopiedInto(other.e->getType(), valueType(target))) continue;
      // STN-141/142: exchange(obj, v) and *bi = v copy or move v in: the target
      // holds what v holds (above), not v itself.
      if (exchanges) continue;
      if (byReference(other))
        for (PlaceRef r : operandPlaces(other, s)) {
          r.place = opened(r.place);
          r.loan = -1;
          incoming.push_back(r);
        }
    }
    own.resize(incoming.size(), fromOwn);
    if (incoming.empty()) continue;
    storeIn(where, incoming, call, s, own);
    if (error_) return;
  }
}

// STN-117 for a range: a view given by reference to a free function or a
// niebloid (`std::ranges::fill(s, p)` with s a std::span) is written through. The
// range overload does what the iterator one does with ranges::begin(s)
// ([algorithms.requirements]), so the elements the view refers to get the
// loans, as `std::fill(s.begin(), s.end(), p)` gives them. Below, as for an
// iterator: a value of the element's type (or a position in elements of that
// type) is copied in, so the elements hold what it holds; a number or
// nullptr holds nothing; any other argument (a callable) can be stored as
// it is. The view object itself is left to storedByCall as before.
void LoanChecker::storedThroughView(const std::vector<Operand>& ops, std::size_t k, const Expr* call, State& s) {
  const Operand& o = ops[k];
  if (o.object || o.param.isNull() || !o.param->isReferenceType() || o.param->getPointeeType().isConstQualified())
    return;
  QualType view = o.param->getPointeeType();
  // A range (it has begin()), not an iterator: an iterator given by
  // reference (`std::ranges::iter_swap(c.begin(), c.end() - 1)`, forwarding
  // references) is a position, which STN-117 and the call's own rules cover.
  if (view->isPointerType() || !viewLike(view) || !rangeType(view)) return;
  QualType element = elementType(view);
  if (element.isNull() || element.isConstQualified() || !types_.loanBearing(element)) return;
  std::vector<PlaceRef> where;
  for (PlaceRef r : heldBy(o.e, s)) {
    r.place = opened(r.place);
    r.loan = -1;
    where.push_back(r);
  }
  if (where.empty()) return;
  auto sameType = [&](QualType t) {
    return fd_.getASTContext().hasSameUnqualifiedType(t.getNonReferenceType().getCanonicalType(),
                                                      element.getCanonicalType());
  };
  std::vector<PlaceRef> incoming;
  for (std::size_t j = 0; j < ops.size(); ++j) {
    if (j == k) continue;
    const Operand& other = ops[j];
    QualType t = other.e->getType().getNonReferenceType();
    if (t->isIntegralOrEnumerationType() || t->isNullPtrType() || callableOnly(other, element)) continue;
    if (QualType r = iteratorReferent(t); iteratorType(t) && !r.isNull() && sameType(r)) {
      auto inner = heldIn(values(other.e, s), r, other.e, s);
      incoming.insert(incoming.end(), inner.begin(), inner.end());
      continue;
    }
    if (operandLoanBearing(other)) {
      auto held = other.e->isGLValue() ? heldBy(other.e, s) : values(other.e, s);
      incoming.insert(incoming.end(), held.begin(), held.end());
    }
    if (sameType(t)) continue;
    if (byReference(other))
      for (PlaceRef r : operandPlaces(other, s)) {
        r.place = opened(r.place);
        r.loan = -1;
        incoming.push_back(r);
      }
  }
  if (!incoming.empty()) storeIn(where, incoming, call, s);
}

// STN-117: a std algorithm that only copies elements (`std::fill(first,
// last, p)`, fill_n, replace; [alg.fill], [alg.replace]): every argument is
// an iterator to elements of one type E or a range of them, a value of type
// E, a count or nullptr, and copying E runs no user code. The answer is E,
// otherwise null. A pointer can be an iterator and a value at once
// (`int*`): each kind the arguments offer is tried.
QualType LoanChecker::copiedElementType(const FunctionDecl* fd, const std::vector<Operand>& ops) {
  if (fd == nullptr || !freeStdFunction(fd)) return {};
  auto elementOf = [&](const Operand& o) {
    QualType t = o.e->getType().getNonReferenceType();
    if (QualType r = writableReferent(t); !r.isNull()) return r;
    if (!o.param.isNull() && o.param->isReferenceType() && !o.param->getPointeeType().isConstQualified() &&
        rangeType(o.param)) {
      QualType v = valueType(t);
      return v.isNull() ? elementType(t) : v;
    }
    return QualType{};
  };
  auto same = [&](QualType a, QualType b) {
    return !a.isNull() && !b.isNull() &&
           fd_.getASTContext().hasSameUnqualifiedType(a.getCanonicalType(), b.getCanonicalType());
  };
  for (const Operand& c : ops) {
    QualType e = elementOf(c);
    if (e.isNull() || !elementsRunNoUserCode(e)) continue;
    bool all = std::ranges::all_of(ops, [&](const Operand& o) {
      if (o.object) return false;
      QualType t = o.e->getType().getNonReferenceType();
      return same(elementOf(o), e) || same(t, e) || t->isIntegralOrEnumerationType() || t->isNullPtrType();
    });
    if (all) return e.getCanonicalType().getUnqualifiedType();
  }
  return {};
}

// STN-117: a callable argument (a comparator, a predicate) of a call that may
// write elements of a scalar or object pointer type: a lambda or class with
// operator() and no conversion but to a function pointer cannot become such
// an element, and when no operator() returns a type that can hold loans no
// call of it gives one ([alg.sort] permutes, [alg.replace] writes new_value). What it does
// through its captures is checked in its own body. A template operator()
// (a generic lambda) has no known result: not this case.
bool LoanChecker::callableOnly(const Operand& other, QualType element) {
  if (element.isNull()) return false;
  QualType e = element.getCanonicalType();
  if (!(e->isObjectPointerType() || e->isArithmeticType() || e->isEnumeralType())) return false;
  const CXXRecordDecl* rd = other.e->getType().getNonReferenceType()->getAsCXXRecordDecl();
  if (rd == nullptr || (rd = rd->getDefinition()) == nullptr) return false;
  // A lambda without captures converts to a function pointer, which no
  // element of these types can hold; any other conversion may give one.
  for (const NamedDecl* d : rd->getVisibleConversionFunctions()) {
    const auto* conv = dyn_cast<CXXConversionDecl>(d->getUnderlyingDecl());
    if (conv == nullptr || !conv->getConversionType()->isFunctionPointerType()) return false;
  }
  bool any = false;
  for (const NamedDecl* d :
       rd->lookup(fd_.getASTContext().DeclarationNames.getCXXOperatorName(OO_Call))) {
    const auto* m = dyn_cast<CXXMethodDecl>(d);
    if (m == nullptr || types_.loanBearing(m->getReturnType())) return false;
    any = true;
  }
  return any;
}

// The loans `incoming` may have been stored in `where`: a local variable gets
// them; a parameter or *this gets no loans of anything that does not outlive the
// function.
void LoanChecker::storeIn(const std::vector<PlaceRef>& where, const std::vector<PlaceRef>& incoming, const Expr* call,
             State& s, const std::vector<bool>& own) {
  for (const PlaceRef& w : where) {
    const auto* vd = dyn_cast_or_null<VarDecl>(w.place.root.decl);
    if ((w.place.root.kind == Root::object && w.place.path.empty() && vd != nullptr && vd->hasLocalStorage() &&
         !vd->getType()->isReferenceType()) ||
        localHolder(w.place) != nullptr) {
      vd = localHolder(w.place) != nullptr ? localHolder(w.place) : vd;
      growLocal(vd, incoming, call, s, false);
    } else if (w.place.root.kind == Root::referent || w.place.root.kind == Root::self) {
      if (checking_) record_.known = false;
      escape(incoming, call, "may store");
      // STN-92: also through a std call (`nodes_.push_back(n)` with n a view
      // into `buffer_`) the object would hold a loan of its own storage.
      for (std::size_t i = 0; i < incoming.size(); ++i) {
        if (i < own.size() && own[i]) continue;
        // What an object holds is not its own storage: views taken over
        // from another object (`views_.insert(views_.end(), o.views_.begin(),
        // o.views_.end())`), or the object's own views moved within it.
        if (incoming[i].place.root.held) continue;
        if (error_ || selfReference({w}, incoming[i], call, false)) return;
      }
      if (!error_)
        for (int id : bind(incoming)) s.heldOutside[id] = w.place;  // STN-92
    } else {
      fail(call, "cannot follow the loans the call may store in '" + text(w.place) + "'");
    }
    if (error_) return;
  }
}

// STN-125: an absolute place in a lambda's summary can be rooted in the target of
// one of its capture fields. At the call that is what the capture's initializer
// denotes at the caller (`[&p]` -> p). Other absolute places apply as they are.
std::vector<PlaceRef> LoanChecker::atCaller(const Place& m, bool exclusive, const FunctionDecl* fd,
                               const std::vector<Operand>& ops, const Expr* call, const State& s) {
  const auto* f = dyn_cast_or_null<FieldDecl>(m.root.decl);
  const auto* md = dyn_cast_or_null<CXXMethodDecl>(fd);
  const auto* cls = f != nullptr ? dyn_cast<CXXRecordDecl>(f->getParent()) : nullptr;
  if (m.root.kind == Root::referent && !m.root.held && cls != nullptr && !cls->isLambda() &&
      f->getType()->isLValueReferenceType())
    return contextAtCaller(m, exclusive, *cls, ops, s);
  if (m.root.kind != Root::referent || m.root.held || cls == nullptr || !cls->isLambda())
    return {{m, exclusive, -1}};

  bool callOfLambda = md != nullptr && md->getParent() == cls;
  // the closure as the lambda's own object, or as an argument of a
  // user function that calls it (a closure parameter).
  const Operand* closure = nullptr;
  if (callOfLambda) {
    if (!ops.empty() && ops.front().object) closure = &ops.front();
  } else {
    for (const Operand& o : ops)
      if (o.e->getType().getNonReferenceType()->getAsCXXRecordDecl() == cls) closure = &o;
    if (closure == nullptr) return {{m, exclusive, -1}};
  }
  // Through a closure parameter: what its capture refers to, here as there
  // (closureParamCapture).
  if (closure != nullptr)
    if (const auto* dr = dyn_cast<DeclRefExpr>(closure->e->IgnoreParenImpCasts());
        dr != nullptr && isa<ParmVarDecl>(dr->getDecl()))
      return {{m, exclusive, -1}};
  const LambdaExpr* le = closure != nullptr ? lambdaOf(closure->e) : nullptr;
  const Expr* init = nullptr;
  if (le != nullptr) {
    llvm::DenseMap<const ValueDecl*, FieldDecl*> fields;
    FieldDecl* thisField = nullptr;
    cls->getCaptureFields(fields, thisField);
    auto it = le->capture_init_begin();
    for (const LambdaCapture& c : le->captures()) {
      const Expr* e = it != le->capture_init_end() ? *it : nullptr;
      ++it;
      if (c.capturesVariable() && fields.lookup(c.getCapturedVar()) == f) init = e;
    }
  }
  if (init == nullptr) {
    fail(call, "cannot follow what the lambda captures by reference");
    return {};
  }
  std::vector<PlaceRef> out;
  for (PlaceRef r : places(init, s)) {
    for (unsigned i = 0; i < r.place.extra; ++i) r.place.path.push_back(nullptr);
    r.place.extra = 0;
    r.place.path.insert(r.place.path.end(), m.path.begin(), m.path.end());
    r.place.extra = m.extra;
    r.exclusive = r.exclusive && exclusive;
    r.loan = -1;
    out.push_back(r);
  }
  return out;
}

// STN-158: what a context reference (STN-53) of class C refers to, at the
// caller. For an operand that is a local object or a temporary of a type
// that reaches C, that is what the object holds (the loan its reference
// field took, `C c(v)`), with the place's path below it. The context
// reference's own root stays as well: it stands for every other object of
// type C the call may reach (a parameter of the caller, an object a local
// one borrows), whose target the caller's callers keep apart (STN-161).
std::vector<PlaceRef> LoanChecker::contextAtCaller(const Place& m, bool exclusive, const CXXRecordDecl& cls,
                                                   const std::vector<Operand>& ops, const State& s) {
  std::vector<PlaceRef> out;
  QualType target = fd_.getASTContext().getCanonicalTagType(&cls);
  for (const Operand& o : ops) {
    QualType t = operandType(o).getNonReferenceType();
    if (!types_.reaches(t, target)) continue;
    for (const PlaceRef& p : operandPlaces(o, s)) {
      if (!localPlace(p.place)) continue;
      for (PlaceRef r : heldIn({p}, t, o.e, s)) {
        for (unsigned i = 0; i < r.place.extra; ++i) r.place.path.push_back(nullptr);
        r.place.extra = 0;
        r.place.path.insert(r.place.path.end(), m.path.begin(), m.path.end());
        r.place.extra = m.extra;
        r.exclusive = r.exclusive && exclusive;
        r.loan = -1;
        out.push_back(r);
      }
    }
  }
  out.push_back({m, exclusive, -1});  // last: a message names the local target first
  return out;
}

// The type of an absolute place of a summary: what a reference field or a
// variable refers to, then its fields along the path. A null type when the
// path goes through anything but fields (an element, what a pointer points
// to) or the root has no declaration.
QualType LoanChecker::absolutePlaceType(const Place& m) {
  if (m.root.kind != Root::referent || m.root.held || m.extra != 0) return {};
  QualType t;
  if (const auto* f = dyn_cast_or_null<FieldDecl>(m.root.decl); f != nullptr && f->getType()->isReferenceType())
    t = f->getType().getNonReferenceType();
  else if (const auto* v = dyn_cast_or_null<VarDecl>(m.root.decl); v != nullptr && v->getType()->isReferenceType())
    t = v->getType().getNonReferenceType();
  else
    return {};
  for (const FieldDecl* f : m.path) {
    if (f == nullptr) return {};
    t = f->getType();
    if (t->isReferenceType()) return {};
  }
  return t;
}

std::vector<Place> LoanChecker::atCaller(const Place& m, const FunctionDecl* fd, const std::vector<Operand>& ops,
                            const Expr* call, const State& s) {
  std::vector<Place> out;
  for (const PlaceRef& r : atCaller(m, true, fd, ops, call, s)) out.push_back(norm(r.place));
  return out;
}

// Through local copies to the end; a local initialized with itself
// (`decltype(l) x = x;`) holds no known lambda.
const LambdaExpr* LoanChecker::lambdaOf(const Expr* e) {
  std::set<const VarDecl*> seen;
  while (e != nullptr) {
    e = e->IgnoreParenImpCasts();
    if (const auto* l = dyn_cast<LambdaExpr>(e)) return l;
    if (const auto* w = dyn_cast<ExprWithCleanups>(e)) e = w->getSubExpr();
    else if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(e)) e = m->getSubExpr();
    else if (const auto* b = dyn_cast<CXXBindTemporaryExpr>(e)) e = b->getSubExpr();
    else if (const auto* c = dyn_cast<CXXConstructExpr>(e); c != nullptr && c->getNumArgs() == 1) e = c->getArg(0);
    else if (const auto* dr = dyn_cast<DeclRefExpr>(e)) {
      const auto* vd = dyn_cast<VarDecl>(dr->getDecl());
      if (vd == nullptr || vd->getType()->isReferenceType() || !vd->hasLocalStorage() || !seen.insert(vd).second)
        return nullptr;
      e = vd->getInit();
    } else {
      return nullptr;
    }
  }
  return nullptr;
}

// STN-116: a lambda that is called can store loans in what it captures by
// reference (`[&w, &v] { w.s = v; }`): after the call each such loan-carrying
// capture can borrow what the lambda reaches (the other captures, and what they
// hold). The lambda's own summary sees only its reference fields.
void LoanChecker::storedByLambda(const CXXMethodDecl& op, const std::vector<Operand>& ops, const Expr* call, State& s) {
  const Operand& closure = ops.front();
  const CXXRecordDecl* cls = op.getParent();
  bool refCapture = false;
  for (const LambdaCapture& c : cls->captures())
    refCapture = refCapture || c.getCaptureKind() == LCK_ByRef;
  if (!refCapture) return;
  const LambdaExpr* le = lambdaOf(closure.e);
  // called through a closure parameter, or through a local that holds the
  // closure a function returned (STN-225). Nothing it captures by
  // reference can take a loan or be emptied, and no argument can take one
  // of what it captures: then it stores nothing.
  if (const auto* dr = dyn_cast<DeclRefExpr>(closure.e->IgnoreParenImpCasts());
      le == nullptr && dr != nullptr &&
      isa<VarDecl>(dr->getDecl())) {
    bool stores = false;
    for (const FieldDecl* f : cls->fields()) {
      QualType t = f->getType();
      if (!t->isReferenceType()) continue;
      QualType pt = t.getNonReferenceType();
      stores = stores || (!pt.isConstQualified() && (types_.loanBearing(pt) || containsUnique(pt)));
    }
    for (std::size_t j = 1; j < ops.size(); ++j) {
      const Operand& a = ops[j];
      stores = stores || (!a.param.isNull() && a.param->isLValueReferenceType() &&
                          !a.param->getPointeeType().isConstQualified() && types_.loanBearing(a.param->getPointeeType()));
    }
    if (!stores) return;
  }
  if (le == nullptr) {
    fail(call, "cannot follow the loans the lambda may store in what it captures by reference");
    return;
  }
  // Sources: what the reference captures and the arguments point to (opened) and
  // what they, and the value captures, hold. Targets: loan-carrying non-const
  // reference captures and T& arguments.
  std::vector<PlaceRef> sources = heldBy(closure.e, s);
  std::vector<std::vector<PlaceRef>> targets;
  // STN-139: a known summary without writes through reference fields (absolute
  // places), through what something holds, or in the closure object means the
  // body does not write what it captures: a write to a captured variable makes
  // the summary unknown (root in another function). Then nothing is stored in the
  // captures; the arguments are targets as before.
  bool capturesWritten = true;
  if (const Summary* own = ownSummary(&op)) {
    bool selfWritten = false;
    for (const auto& [slot, path] : own->writes) selfWritten = selfWritten || slot == 0;
    for (const Summary::Store& st : own->stores) selfWritten = selfWritten || st.slot == 0;
    // A write to a place whose type carries no loans (`o.reset()` on a
    // std::unique_ptr<int> through a reference field) stores none.
    auto storesNoLoan = [&](const Place& m) {
      QualType t = absolutePlaceType(m);
      return !t.isNull() && !types_.loanBearing(t);
    };
    capturesWritten = selfWritten || !std::ranges::all_of(own->absoluteWrites, storesNoLoan) ||
                      !own->heldWrites.empty() || !own->sharedWrites.empty();
  }
  auto addSource = [&](const Expr* e, bool reference) {
    if (reference)
      for (PlaceRef r : places(e, s)) {
        r.place = opened(r.place);
        sources.push_back(r);
      }
    if (types_.loanBearing(e->getType().getNonReferenceType())) {
      auto h = e->isGLValue() ? heldBy(e, s) : values(e, s);
      sources.insert(sources.end(), h.begin(), h.end());
    }
  };
  auto init = le->capture_init_begin();
  for (const LambdaCapture& c : le->captures()) {
    const Expr* e = init != le->capture_init_end() ? *init : nullptr;
    ++init;
    if (e == nullptr || c.getCaptureKind() != LCK_ByRef) continue;
    // STN-116: the lambda can also empty what it captures by reference
    // (`[&p] { p.reset(); }`), like a call with a T& argument.
    if (!e->getType().isConstQualified() && containsUnique(e->getType()))
      for (const PlaceRef& r : places(e, s)) setEmpty(norm(r.place), s);
    addSource(e, true);
    QualType t = e->getType();
    if (capturesWritten && !t.isConstQualified() && types_.loanBearing(t)) targets.push_back(places(e, s));
  }
  for (std::size_t j = 1; j < ops.size(); ++j) {
    const Operand& a = ops[j];
    addSource(a.e, byReference(a));
    if (!a.param.isNull() && a.param->isLValueReferenceType() && !a.param->getPointeeType().isConstQualified() &&
        types_.loanBearing(a.param->getPointeeType()))
      targets.push_back(operandPlaces(a, s));
  }
  for (const std::vector<PlaceRef>& where : targets) {
    std::vector<PlaceRef> incoming;
    for (PlaceRef r : sources) {
      bool same = false;
      for (const PlaceRef& w : where) same = same || (r.place.root.decl != nullptr && r.place.root.decl == w.place.root.decl);
      if (same) continue;
      r.loan = -1;
      incoming.push_back(r);
    }
    if (incoming.empty()) continue;
    storeIn(where, incoming, call, s);
    if (error_) return;
  }
}

}  // namespace pork::loancheck
