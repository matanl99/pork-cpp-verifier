// The loan model's checker: data() on a vector, span or view.
#include "LibraryOrigin.hpp"
#include "Intrinsics.hpp"
#include "VectorPlace.hpp"
#include "VectorSwap.hpp"
#include "ArrayOwnerCache.hpp"
#include "OwnerConsumption.hpp"
#include "TaskThread.hpp"
#include "StdFunction.hpp"
#include "LocalOwner.hpp"
#include "LoanChecker.hpp"
#include "Move.hpp"
#include "MovedOwner.hpp"
#include "PureExchange.hpp"
#include "JoinLoop.hpp"
#include "Lookup.hpp"

using namespace clang;

namespace pork::loancheck {

namespace {

// [variant.variant]: the std::variant specialization t names, or null.
const ClassTemplateSpecializationDecl* stdVariant(QualType t) {
  const auto* sp = dyn_cast_or_null<ClassTemplateSpecializationDecl>(
      t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl());
  if (sp == nullptr || sp->getName() != "variant" || !pork::library::inStdNamespace(*sp)) return nullptr;
  if (sp->getTemplateArgs().size() != 1 || sp->getTemplateArgs()[0].getKind() != TemplateArgument::Pack) return nullptr;
  return sp;
}

// The index of the one alternative of v with type t (unqualified: only the
// unqualified types are compared), or none when no alternative or several
// have it.
std::optional<unsigned> uniqueAlternative(const ClassTemplateSpecializationDecl& v, QualType t, bool unqualified) {
  auto canon = [&](QualType q) {
    q = q.getCanonicalType();
    return unqualified ? q.getUnqualifiedType() : q;
  };
  std::optional<unsigned> found;
  unsigned i = 0;
  for (const TemplateArgument& a : v.getTemplateArgs()[0].getPackAsArray()) {
    if (a.getKind() == TemplateArgument::Type && canon(a.getAsType()) == canon(t)) {
      if (found) return std::nullopt;
      found = i;
    }
    ++i;
  }
  return found;
}

// The alternative of v that a std function names with its first template
// argument: an index (get_if<I>, emplace<I>) or a type that occurs once
// (holds_alternative<T>, get_if<T>, emplace<T>).
std::optional<unsigned> namedAlternative(const ClassTemplateSpecializationDecl& v, const FunctionDecl& f) {
  const TemplateArgumentList* targs = f.getTemplateSpecializationArgs();
  if (targs == nullptr || targs->size() == 0) return std::nullopt;
  const TemplateArgument& a = targs->get(0);
  if (a.getKind() == TemplateArgument::Integral) {
    const llvm::APSInt& i = a.getAsIntegral();
    if (i.isNegative() || i.getActiveBits() > 32 || i.getZExtValue() >= v.getTemplateArgs()[0].pack_size())
      return std::nullopt;
    return static_cast<unsigned>(i.getZExtValue());
  }
  if (a.getKind() != TemplateArgument::Type) return std::nullopt;
  return uniqueAlternative(v, a.getAsType(), false);
}

bool stdFree(const FunctionDecl* f, llvm::StringRef name) {
  return f != nullptr && !isa<CXXMethodDecl>(f) && f->getIdentifier() != nullptr && f->getName() == name &&
         pork::library::inStdNamespace(*f);
}

// std::get_if(&v): the variant v and the alternative named.
std::optional<std::pair<const Expr*, unsigned>> getIfOf(const Expr* e) {
  const auto* call = dyn_cast<CallExpr>(e->IgnoreParenImpCasts());
  if (call == nullptr || call->getNumArgs() != 1 || !stdFree(call->getDirectCallee(), "get_if")) return std::nullopt;
  const auto* addr = dyn_cast<UnaryOperator>(call->getArg(0)->IgnoreParenImpCasts());
  if (addr == nullptr || addr->getOpcode() != UO_AddrOf) return std::nullopt;
  const Expr* v = addr->getSubExpr()->IgnoreParens();
  const auto* sp = stdVariant(v->getType());
  if (sp == nullptr) return std::nullopt;
  auto i = namedAlternative(*sp, *call->getDirectCallee());
  if (!i) return std::nullopt;
  return std::pair{v, *i};
}

struct AlternativeTest {
  const Expr* object;
  unsigned index;
  bool positive;  // the condition true means v holds the alternative
};

// [variant.get], [variant.status]: holds_alternative<T>(v), get_if<T>(&v)
// (as a condition, == nullptr, != nullptr) and v.index() == I or != I.
std::optional<AlternativeTest> alternativeTest(const Expr* c, ASTContext& ast) {
  c = c->IgnoreParenImpCasts();
  if (const auto* call = dyn_cast<CallExpr>(c);
      call != nullptr && call->getNumArgs() == 1 && stdFree(call->getDirectCallee(), "holds_alternative")) {
    const Expr* v = call->getArg(0)->IgnoreParenImpCasts();
    const auto* sp = stdVariant(v->getType());
    if (sp == nullptr) return std::nullopt;
    auto i = namedAlternative(*sp, *call->getDirectCallee());
    if (!i) return std::nullopt;
    return AlternativeTest{v, *i, true};
  }
  if (auto g = getIfOf(c)) return AlternativeTest{g->first, g->second, true};
  const auto* b = dyn_cast<BinaryOperator>(c);
  if (b == nullptr || (b->getOpcode() != BO_EQ && b->getOpcode() != BO_NE)) return std::nullopt;
  bool eq = b->getOpcode() == BO_EQ;
  for (auto [l, r] : {std::pair{b->getLHS(), b->getRHS()}, std::pair{b->getRHS(), b->getLHS()}}) {
    if (auto g = getIfOf(l); g && r->isNullPointerConstant(ast, Expr::NPC_ValueDependentIsNotNull))
      return AlternativeTest{g->first, g->second, !eq};
    const auto* mc = dyn_cast<CXXMemberCallExpr>(l->IgnoreParens());
    if (mc == nullptr || mc->getNumArgs() != 0 || mc->getMethodDecl() == nullptr ||
        mc->getMethodDecl()->getIdentifier() == nullptr || mc->getMethodDecl()->getName() != "index")
      continue;
    const Expr* v = mc->getImplicitObjectArgument()->IgnoreParenImpCasts();
    const auto* sp = stdVariant(v->getType());
    if (sp == nullptr || r->isValueDependent()) continue;
    std::optional<llvm::APSInt> k = r->getIntegerConstantExpr(ast);
    if (!k || k->isNegative() || k->getActiveBits() > 32 || k->getZExtValue() >= sp->getTemplateArgs()[0].pack_size())
      continue;
    return AlternativeTest{v, static_cast<unsigned>(k->getZExtValue()), eq};
  }
  return std::nullopt;
}

}  // namespace

bool LoanChecker::heldGetIf(const CallExpr* call, const State& s) {
  if (s.holds.empty()) return false;
  auto g = getIfOf(call);
  if (!g || !g->first->isGLValue()) return false;
  std::vector<Place> ps = trackedPlaces(g->first, s);
  return !ps.empty() && std::ranges::all_of(ps, [&](const Place& p) { return s.holds.contains({norm(p), g->second}); });
}

// [variant.mod]: v.emplace<T>(args...) and emplace<I> hold that alternative
// afterwards. [variant.assign]: v = t with t of exactly one alternative's
// type T (unqualified) chooses T: the conversion for T is the identity,
// better than any other alternative's.
std::vector<std::pair<Place, unsigned>> LoanChecker::alternativeAfter(const Stmt* st, const State& s) {
  if (!trackViews_) return {};
  if (const auto* w = dyn_cast<ExprWithCleanups>(st)) st = w->getSubExpr();
  const Expr* object = nullptr;
  std::optional<unsigned> index;
  if (const auto* mc = dyn_cast<CXXMemberCallExpr>(st)) {
    const CXXMethodDecl* md = mc->getMethodDecl();
    const Expr* o = mc->getImplicitObjectArgument();
    const auto* sp = o != nullptr ? stdVariant(o->getType()) : nullptr;
    if (sp != nullptr && md != nullptr && md->getIdentifier() != nullptr && md->getName() == "emplace") {
      object = o;
      index = namedAlternative(*sp, *md);
    }
  } else if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(st);
             oc != nullptr && oc->getOperator() == OO_Equal && oc->getNumArgs() == 2) {
    const auto* md = dyn_cast_or_null<CXXMethodDecl>(oc->getDirectCallee());
    const auto* sp = stdVariant(oc->getArg(0)->getType());
    if (sp != nullptr && md != nullptr && md->getPrimaryTemplate() != nullptr) {
      object = oc->getArg(0);
      index = uniqueAlternative(*sp, oc->getArg(1)->getType(), true);
    }
  }
  if (object == nullptr || !index || !object->isGLValue()) return {};
  std::vector<Place> ps = trackedPlaces(object, s);
  if (ps.size() != 1 || !strong(ps.front())) return {};
  return {{norm(ps.front()), *index}};
}

// STN-158: moving a vector leaves the vector object itself readable
// through a reference field. An unrelated reference in a holder says
// nothing about its pointers. For an unslotted constructor loan require
// a single possible field, with no inherited storage.
static bool vectorReader(const VarDecl* holder, QualType moved, const std::vector<const FieldDecl*>& slot) {
  const auto* rd = moved->getAsCXXRecordDecl();
  if (!rd || !inStd(*rd) || !hasName(rd, "vector")) return false;
  const auto* reader = holder->getType()->getAsCXXRecordDecl();
  if (!reader || !reader->hasDefinition() || reader->isAggregate()) return false;
  const FieldDecl* field = nullptr;
  if (slot.empty()) {
    if (reader->getNumBases() || reader->field_empty()) return false;
    auto it = reader->field_begin();
    field = *it++;
    if (it != reader->field_end()) return false;
  } else if (slot.size() == 1) {
    field = slot.front();
  }
  return field && field->getType()->isLValueReferenceType() &&
         holder->getASTContext().hasSameUnqualifiedType(field->getType()->getPointeeType(), moved);
}

static bool optionalOwner(QualType t) {
  const auto* rd = t.getNonReferenceType()->getAsCXXRecordDecl();
  return rd && inStd(*rd) && hasName(rd, "optional");
}

// STN-175: engagement is tracked only for an optional whose value holds no
// owner. For one that does, the emptiness of its place also stands for the
// owners inside it, and a held value says nothing about those.
bool LoanChecker::tracksEngagement(QualType t) {
  return optionalOwner(t) && !containsUnique(t) && !reachesUnique(t);
}

// At a visible, pure slot transfer the destination inherits the entry
// state of the source. Never relax requirements of arbitrary move bodies.
static bool slotTransfer(const CXXMethodDecl* m, OwningFields& fields) {
  if (!m || m->getNumParams() != 1 || !m->isUserProvided()) return false;
  const auto* rd = m->getParent();
  if (rd->getNumBases() || rd->field_empty() || std::distance(rd->field_begin(), rd->field_end()) != 1)
    return false;
  const auto* f = *rd->field_begin();
  if (!fields.owning(f)) return false;
  const auto* ctor = dyn_cast<CXXConstructorDecl>(m);
  const bool move = ctor ? ctor->isMoveConstructor() : m->isMoveAssignmentOperator();
  const bool copy = ctor ? ctor->isCopyConstructor() : m->isCopyAssignmentOperator();
  if (!move && !copy) return false;
  OwningUses uses;
  // Only the checked deep copy allocates exactly when the source is full.
  // The caller clears the source only for a move.
  if (fields.allowReset && resetField(*f, uses)) return true;
  if (copy) return false;
  const auto* body = dyn_cast_or_null<CompoundStmt>(m->getBody());
  if (!body) return false;
  if (ctor) {
    if (!body->body_empty() || ctor->getNumCtorInitializers() != 1) return false;
    const auto* i = *ctor->init_begin();
    return i->getMember() == f && owning_detail::literalExchange(i->getInit()) &&
           owning_detail::exchangeFrom(i->getInit(), *f, m->getParamDecl(0), m->getASTContext());
  }
  if (body->size() != 2 || owning_detail::moveAssignProblem(*m, *f, uses)) return false;
  const auto* test = dyn_cast<IfStmt>(body->body_front());
  const auto* block = test ? dyn_cast<CompoundStmt>(test->getThen()) : nullptr;
  if (!block || block->size() != 2 || test->isConstexpr() || test->isConsteval() ||
      test->getInit() || test->getConditionVariable() || test->getElse()) return false;
  const auto* expr = dyn_cast<Expr>(block->body_back());
  const auto* assign = expr ? dyn_cast<BinaryOperator>(owning_detail::skipParens(expr)) : nullptr;
  return assign && owning_detail::literalExchange(assign->getRHS());
}

// --- data() on a vector, span or view (STN-112) ---------------------
// resultNullIfEmpty on anything but unique_ptr: data() is null only if
// the object is empty. Unlike unique_ptr (STN-89), a parameter is assumed
// to be possibly empty at entry: only a check or a known non-empty
// origin makes it non-empty, and every change forgets that.
bool LoanChecker::viewData(const CXXMemberCallExpr* mc) const {
  return mc != nullptr && libraryRuleImpl(ctx_.lib, mc->getMethodDecl()).resultNullIfEmpty &&
         !isUniquePtr(mc->getImplicitObjectArgument()->IgnoreParenImpCasts()->getType().getNonReferenceType());
}

// The type has a data() as above, or a begin() that is null when it is
// empty (std::initializer_list, whose iterator is a pointer; STN-89).
bool LoanChecker::viewType(QualType t) const {
  const CXXRecordDecl* rd = t.getNonReferenceType()->getAsCXXRecordDecl();
  if (rd == nullptr || !rd->hasDefinition() || isUniquePtr(t.getNonReferenceType())) return false;
  for (const CXXMethodDecl* m : rd->getDefinition()->methods())
    if (m->getIdentifier() != nullptr && (m->getName() == "data" || m->getName() == "begin") &&
        libraryRuleImpl(ctx_.lib, m).resultNullIfEmpty)
      return true;
  return false;
}

// STN-205: `s.size()` or `s.empty()` on a std::span reads the size the span
// holds, no element: what the span borrows is not used. The same holds for
// the other types whose data() may be null when empty (viewType:
// std::basic_string_view, and std::vector, whose elements are its own
// place, so the call still uses the vector itself).
bool LoanChecker::readsOwnSize(const MemberExpr& m) const {
  const auto* md = dyn_cast<CXXMethodDecl>(m.getMemberDecl());
  if (md == nullptr || !md->isConst() || md->getIdentifier() == nullptr) return false;
  return (md->getName() == "size" || md->getName() == "empty") && viewType(m.getBase()->getType());
}

// The size is in the type and is > 0: T[N], std::array<T, N>, std::span<T, N>.
bool LoanChecker::fixedNonEmpty(QualType t) {
  t = t.getNonReferenceType().getCanonicalType();
  if (const auto* a = dyn_cast<ConstantArrayType>(t.getTypePtr())) return a->getSize().getZExtValue() > 0;
  const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
  if (rd == nullptr) return false;
  if (nonEmptyStdArray(*rd)) return true;
  const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(rd);
  if (spec == nullptr || !library::inStdNamespace(*rd) || spec->getSpecializedTemplate()->getName() != "span" ||
      spec->getTemplateArgs().size() < 2 || spec->getTemplateArgs()[1].getKind() != TemplateArgument::Integral)
    return false;
  llvm::APSInt n = spec->getTemplateArgs()[1].getAsIntegral();
  return n != 0 && !n.isMaxValue();  // dynamic_extent is size_t(-1)
}

// `std::vector<int> v{a}`: the constructor from a std::initializer_list
// with elements makes as many ([sequence.reqmts]), so data() is not null.
// Only a list written in place, whose size the program states.
static unsigned listSize(const Expr* e) {
  if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(e)) e = m->getSubExpr()->IgnoreParenImpCasts();
  const auto* l = dyn_cast<CXXStdInitializerListExpr>(e);
  if (l == nullptr) return 0;
  const auto* il = dyn_cast<InitListExpr>(l->getSubExpr()->IgnoreParenImpCasts());
  if (il == nullptr) {
    if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(l->getSubExpr()))
      il = dyn_cast<InitListExpr>(m->getSubExpr()->IgnoreParenImpCasts());
  }
  return il ? il->getNumInits() : 0;
}

bool LoanChecker::nonEmptyList(const Expr* e) { return listSize(e) != 0; }

bool LoanChecker::knownNonEmpty(const Expr* obj, const State& s) {
  if (fixedNonEmpty(obj->getType())) return true;
  if (!trackViews_ || !obj->isGLValue()) return false;
  std::vector<Place> ps = trackedPlaces(obj, s);
  return !ps.empty() && std::ranges::all_of(ps, [&](const Place& p) { return s.nonEmpty.contains(p); });
}

std::optional<LoanChecker::EmptinessTest> LoanChecker::emptinessTest(const Expr* c) const {
  for (;;) {
    c = c->IgnoreParens();
    if (const auto* w = dyn_cast<ExprWithCleanups>(c)) { c = w->getSubExpr(); continue; }
    if (const auto* ic = dyn_cast<ImplicitCastExpr>(c)) { c = ic->getSubExpr(); continue; }
    break;
  }
  auto member = [&](const Expr* x, const char* name) -> const Expr* {
    const auto* mc = dyn_cast<CXXMemberCallExpr>(x->IgnoreParenImpCasts());
    // getMethodDecl() is null for a call through a member pointer, `(s.*pm)()`.
    if (mc == nullptr || mc->getNumArgs() != 0 || mc->getMethodDecl() == nullptr ||
        mc->getMethodDecl()->getNameAsString() != name)
      return nullptr;
    const Expr* o = mc->getImplicitObjectArgument();
    return viewType(o->getType()) ? o : nullptr;
  };
  // std::empty(c) and std::size(c) are c.empty() and c.size()
  // ([iterator.range]; for an initializer_list, il.size() == 0 and
  // il.size()), and so are std::ranges::empty and size
  // ([range.prim.empty], [range.prim.size]): one rule, every spelling.
  auto free = [&](const Expr* x, const char* name) -> const Expr* {
    const auto* call = dyn_cast<CallExpr>(x->IgnoreParenImpCasts());
    const FunctionDecl* f = call != nullptr ? call->getDirectCallee() : nullptr;
    if (f == nullptr || isa<CXXMemberCallExpr>(call)) return nullptr;
    const unsigned first = isa<CXXOperatorCallExpr>(call) ? 1 : 0;  // a niebloid's operator()
    bool named = first == 0 ? !isa<CXXMethodDecl>(f) && library::inStdNamespace(*f) && f->getIdentifier() != nullptr &&
                                  f->getName() == name
                            : niebloid(*f) == name;
    if (!named || call->getNumArgs() != first + 1) return nullptr;
    const Expr* o = call->getArg(first);
    // A parameter by value (std::empty(initializer_list<T>)): the copy's source.
    if (const auto* ce = dyn_cast<CXXConstructExpr>(o->IgnoreParenImpCasts());
        ce != nullptr && ce->getNumArgs() == 1 && ce->getConstructor()->isCopyOrMoveConstructor())
      o = ce->getArg(0);
    return viewType(o->getType()) ? o : nullptr;
  };
  if (const Expr* o = member(c, "empty")) return EmptinessTest{o, false};
  if (const Expr* o = free(c, "empty")) return EmptinessTest{o, false};
  // `c.begin() != c.end()` (or ==, cbegin, cend): c is not empty (is
  // empty) on the true branch ([container.reqmts]: empty() is begin() == end()).
  {
    const Expr* l = nullptr;
    const Expr* r = nullptr;
    bool ne = false;
    if (const auto* b = dyn_cast<BinaryOperator>(c); b != nullptr && b->isEqualityOp())
      l = b->getLHS(), r = b->getRHS(), ne = b->getOpcode() == BO_NE;
    else if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(c);
             oc != nullptr && oc->getNumArgs() == 2 &&
             (oc->getOperator() == OO_EqualEqual || oc->getOperator() == OO_ExclaimEqual))
      l = oc->getArg(0), r = oc->getArg(1), ne = oc->getOperator() == OO_ExclaimEqual;
    if (l != nullptr) {
      auto ends = [&](const Expr* x, bool end) -> const Expr* {
        const Expr* o = member(x, end ? "end" : "begin");
        return o != nullptr ? o : member(x, end ? "cend" : "cbegin");
      };
      for (int swap = 0; swap < 2; ++swap, std::swap(l, r))
        if (const Expr* a = ends(l, false); a != nullptr)
          if (const Expr* z = ends(r, true); z != nullptr &&
                                                    Expr::isSameComparisonOperand(a->IgnoreParenImpCasts(),
                                                                                  z->IgnoreParenImpCasts()))
            return EmptinessTest{a, ne};
    }
  }
  auto size = [&](const Expr* x) -> const Expr* {
    const Expr* o = member(x, "size");
    return o != nullptr ? o : free(x, "size");
  };
  // In a condition the unmodified size is true exactly when nonzero.
  if (const Expr* o = size(c)) return EmptinessTest{o, true};
  // `n op k` with n = c.size() (or std::size(c), std::ranges::size(c)) and
  // k a constant that is not negative, either side: the branch on which n
  // is at least 1 is not empty. The other branch forgets what was known
  // (a test of n == 0 also makes it empty there, as before).
  const auto* b = dyn_cast<BinaryOperator>(c);
  if (b == nullptr || !b->isComparisonOp()) return std::nullopt;
  auto constant = [&](const Expr* x) -> std::optional<llvm::APSInt> {
    return x->IgnoreParenImpCasts()->getIntegerConstantExpr(fd_.getASTContext());
  };
  BinaryOperatorKind op = b->getOpcode();
  const Expr* l = b->getLHS();
  const Expr* r = b->getRHS();
  if (size(l) == nullptr && size(r) != nullptr) {  // k < n is n > k
    std::swap(l, r);
    op = BinaryOperator::reverseComparisonOp(op);
  }
  const Expr* o = size(l);
  std::optional<llvm::APSInt> k = constant(r);
  if (o == nullptr || !k || k->isNegative()) return std::nullopt;
  const bool zero = k->isZero();
  switch (op) {
    case BO_EQ: return EmptinessTest{o, !zero};  // n == 0: empty; n == k > 0: not empty
    case BO_NE: return EmptinessTest{o, zero};   // n != 0: not empty; n != k > 0: not empty if false
    case BO_GT: return EmptinessTest{o, true};   // n > k >= 0
    case BO_GE: return zero ? std::nullopt : std::optional(EmptinessTest{o, true});   // n >= k >= 1
    case BO_LT: return zero ? std::nullopt : std::optional(EmptinessTest{o, false});  // n < k >= 1: false gives n >= 1
    case BO_LE: return EmptinessTest{o, false};  // n <= k >= 0: false gives n > k
    default: return std::nullopt;
  }
}

// set by callEffects, applied by afterStmt
// `c.push_back(x)` or `c.emplace_back(...)` on a std::vector, deque
// or list: the new element is c.back().
bool LoanChecker::backContainer(const CXXRecordDecl* rd) {
  if (rd == nullptr) return false;
  const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(rd);
  if (spec == nullptr || !inStd(*rd)) return false;
  std::string n = spec->getSpecializedTemplate()->getQualifiedNameAsString();
  return n == "std::vector" || n == "std::deque" || n == "std::list" || n == "std::__cxx11::list";
}

bool LoanChecker::appendsAtBack(const Expr* call, const FunctionDecl* fd) {
  const auto* md = dyn_cast_or_null<CXXMethodDecl>(fd);
  if (md == nullptr || !isa<CXXMemberCallExpr>(call) || !md->getIdentifier()) return false;
  return (md->getName() == "push_back" || md->getName() == "emplace_back") && backContainer(md->getParent());
}

// `c.back()` where c's last element is known non-empty.
bool LoanChecker::backKnownFull(const Expr* e, const State& s) {
  const auto* mc = dyn_cast<CXXMemberCallExpr>(e->IgnoreParenImpCasts());
  if (mc == nullptr || mc->getMethodDecl() == nullptr || !mc->getMethodDecl()->getIdentifier() ||
      mc->getMethodDecl()->getName() != "back" || !backContainer(mc->getMethodDecl()->getParent()))
    return false;
  std::vector<Place> ps = trackedPlaces(mc->getImplicitObjectArgument(), s);
  return !ps.empty() && std::ranges::all_of(ps, [&](const Place& p) { return s.backFull.contains(norm(p)); });
}

// STN-160: a local std::vector, std::deque or std::list of pointers,
// declared without arguments: it has no elements, so none is null.
bool LoanChecker::declaredEmptyOfPointers(const VarDecl& v) const {
  if (!v.hasLocalStorage() || isa<ParmVarDecl>(v) || v.getType()->isReferenceType()) return false;
  if (!backContainer(v.getType()->getAsCXXRecordDecl())) return false;
  QualType el = elementType(v.getType());
  if (el.isNull() || !el->isPointerType()) return false;
  const Expr* init = v.getInit();
  if (init == nullptr) return false;
  if (const auto* w = dyn_cast<ExprWithCleanups>(init)) init = w->getSubExpr();
  const auto* ce = dyn_cast<CXXConstructExpr>(init->IgnoreParenImpCasts());
  return ce != nullptr && ce->getNumArgs() == 0;
}

// STN-227: a local std::vector (not static, not a reference, not a
// parameter) named directly as the object of a call, or nullptr.
const VarDecl* LoanChecker::localVectorOf(const Expr* object) const {
  const auto* dr = dyn_cast<DeclRefExpr>(object->IgnoreParenImpCasts());
  const auto* v = dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
  if (v == nullptr || !v->hasLocalStorage() || isa<ParmVarDecl>(v) || v->getType()->isReferenceType()) return nullptr;
  const CXXRecordDecl* rd = v->getType()->getAsCXXRecordDecl();
  if (rd == nullptr || !inStd(*rd) || rd->getName() != "vector") return nullptr;
  return v;
}

// A saved iterator can still denote its initial position if the program
// only dereferences it. A copy, a capture or a possible change needs a
// separate proof. References cannot be rebound.
static bool onlyDereferenced(const Stmt* st, const VarDecl* holder) {
  if (!st) return true;
  if (const auto* d = dyn_cast<DeclRefExpr>(st)) return d->getDecl() != holder;
  if (const auto* l = dyn_cast<LambdaExpr>(st))
    for (const auto& c : l->captures())
      if (c.capturesVariable() && c.getCapturedVar() == holder) return false;
  if (const auto* op = dyn_cast<CXXOperatorCallExpr>(st);
      op && op->getOperator() == OO_Star && op->getNumArgs() == 1 && op->getDirectCallee() &&
      library::usesLibraryLoanRules(*op->getDirectCallee())) {
    const auto* d = dyn_cast<DeclRefExpr>(op->getArg(0)->IgnoreParenImpCasts());
    if (d && d->getDecl() == holder) return true;
  }
  for (const Stmt* child : st->children())
    if (!onlyDereferenced(child, holder)) return false;
  return true;
}

// [container.reqmts], [vector.capacity]: the element survives the swap,
// but the past-the-end position need not. Only transfer direct loans of
// definite elements of two distinct local vectors with equal allocators.
std::map<const VarDecl*, int, SrcLess> LoanChecker::vectorSwapLoans(
    const FunctionDecl* fd, const std::vector<Operand>& ops, const State& s) {
  if (!fd || !fd->getIdentifier() || fd->getName() != "swap" || ops.size() != 2 || !ops[0].object ||
      !library::systemDeclaration(*fd) || !trackViews_) return {};
  const auto* a = localVectorOf(ops[0].e);
  const auto* b = localVectorOf(ops[1].e);
  if (!a || !b || a == b || a->getParentFunctionOrMethod() != &fd_ || b->getParentFunctionOrMethod() != &fd_)
    return {};
  const auto* sp = dyn_cast<ClassTemplateSpecializationDecl>(a->getType()->getAsCXXRecordDecl());
  if (!sp || !library::systemDeclaration(*sp) || sp->getTemplateArgs().size() != 2) return {};
  QualType t = sp->getTemplateArgs()[0].getAsType();
  const auto* alloc = sp->getTemplateArgs()[1].getAsType()->getAsCXXRecordDecl();
  if (!t->isArithmeticType() || t->isBooleanType() || !alloc || !inStd(*alloc) ||
      !hasName(alloc, "allocator") || !library::systemDeclaration(*alloc)) return {};
  std::map<const VarDecl*, int, SrcLess> moved;
  for (const auto& [v, ids] : s) {
    if (ids.size() != 1 || !v->hasInit() || v->getParentFunctionOrMethod() != &fd_) continue;
    Loan loan = loans_[*ids.begin()];
    const auto* from = loan.place.root.decl == a ? a : b;
    Place source{rootOf(from, Root::object), {}};
    Place element = opened(source);
    if (v->getType()->isReferenceType()) {
      element.via = v;
      element.viaDepth = 1;
    }
    if (loan.place != element || !loan.slot.empty()) continue;
    const auto* mc = library::savedElement(*v);
    if (!mc || localVectorOf(mc->getImplicitObjectArgument()) != from) continue;
    const bool reference = v->getType()->isReferenceType();
    const Expr* e = v->getInit()->IgnoreParenImpCasts();
    unsigned long long offset = 0;
    if (!reference) {
      if (const auto* w = dyn_cast<ExprWithCleanups>(e)) e = w->getSubExpr()->IgnoreParenImpCasts();
      if (auto step = library::iteratorStep(e)) {
        if (!step->next) continue;
        offset = 1;
        if (step->count) {
          auto k = step->count->getIntegerConstantExpr(fd_.getASTContext());
          if (!k || k->isNegative() || k->getActiveBits() > 64) continue;
          offset = k->getZExtValue();
        }
      }
      auto it = s.sizeCap.find(source);
      if (it == s.sizeCap.end() || offset >= it->second.first || !onlyDereferenced(fd_.getBody(), v)) continue;
    }
    loan.place.root = rootOf(from == a ? b : a, Root::object);
    moved.emplace(v, issue(loan.place, loan.exclusive));
  }
  return moved;
}

// STN-227: what a statement makes of a vector's known size and capacity.
// `std::vector<T> v;` is empty with capacity at least 0 ([vector.cons]);
// `v.reserve(n)` with a constant n makes the capacity at least n
// ([vector.capacity]/3); `v.push_back(x)` and `v.emplace_back(...)` add one,
// keeping the capacity when the size was below it and otherwise making it
// at least the new size. Only for a vector whose size is known.
std::optional<std::pair<Place, std::pair<unsigned long long, unsigned long long>>> LoanChecker::sizeCapAfter(
    const Stmt* st, const State& s) const {
  if (const auto* ds = dyn_cast<DeclStmt>(st); ds != nullptr && ds->isSingleDecl())
    if (const auto* v = dyn_cast<VarDecl>(ds->getSingleDecl()); v != nullptr && v->hasLocalStorage() &&
                                                               !isa<ParmVarDecl>(v) && !v->getType()->isReferenceType()) {
      const CXXRecordDecl* rd = v->getType()->getAsCXXRecordDecl();
      const Expr* init = v->getInit();
      if (init != nullptr)
        if (const auto* w = dyn_cast<ExprWithCleanups>(init)) init = w->getSubExpr();
      const auto* ce = init != nullptr ? dyn_cast<CXXConstructExpr>(init->IgnoreParenImpCasts()) : nullptr;
      if (rd != nullptr && inStd(*rd) && rd->getName() == "vector" && ce != nullptr && ce->getNumArgs() == 0)
        return std::make_pair(Place{rootOf(v, Root::object), {}}, std::make_pair(0ULL, 0ULL));
      return std::nullopt;
    }
  const auto* e = dyn_cast<Expr>(st);
  if (e == nullptr) return std::nullopt;
  if (const auto* w = dyn_cast<ExprWithCleanups>(e)) e = w->getSubExpr();
  const auto* mc = dyn_cast<CXXMemberCallExpr>(e->IgnoreParens());
  if (mc == nullptr || mc->getMethodDecl() == nullptr || !mc->getMethodDecl()->getIdentifier()) return std::nullopt;
  const VarDecl* v = localVectorOf(mc->getImplicitObjectArgument());
  if (v == nullptr) return std::nullopt;
  Place p{rootOf(v, Root::object), {}};
  auto it = s.sizeCap.find(p);
  if (it == s.sizeCap.end()) return std::nullopt;
  auto [size, cap] = it->second;
  llvm::StringRef name = mc->getMethodDecl()->getName();
  if (name == "reserve" && mc->getNumArgs() == 1) {
    Expr::EvalResult r;
    if (!mc->getArg(0)->EvaluateAsInt(r, fd_.getASTContext()) || r.Val.getInt().isNegative())
      return std::nullopt;
    unsigned long long n = r.Val.getInt().getZExtValue();
    return std::make_pair(p, std::make_pair(size, std::max(cap, n)));
  }
  if (name == "push_back" || name == "emplace_back")
    return std::make_pair(p, std::make_pair(size + 1, size < cap ? cap : size + 1));
  return std::nullopt;
}

// STN-227: `v.push_back(x)` or `v.emplace_back(...)` on a local vector whose
// known size is below its known capacity: no reallocation happens, so
// references and pointers to the elements stay valid; iterators do not
// ([vector.modifiers]/1: the past-the-end iterator is invalidated).
bool LoanChecker::appendsWithinCapacity(const Expr* call, const State& s) const {
  const auto* mc = dyn_cast<CXXMemberCallExpr>(call);
  if (mc == nullptr || mc->getMethodDecl() == nullptr || !mc->getMethodDecl()->getIdentifier()) return false;
  llvm::StringRef name = mc->getMethodDecl()->getName();
  if (name != "push_back" && name != "emplace_back") return false;
  const VarDecl* v = localVectorOf(mc->getImplicitObjectArgument());
  if (v == nullptr) return false;
  auto it = s.sizeCap.find(Place{rootOf(v, Root::object), {}});
  return it != s.sizeCap.end() && it->second.first < it->second.second;
}

// STN-160: the same declared from a list written in place whose elements
// are all known non-null (`std::vector<const int*> v{&x, &y};`).
bool LoanChecker::declaredNonNullList(const VarDecl& v, const State& s) {
  if (!v.hasLocalStorage() || isa<ParmVarDecl>(v) || v.getType()->isReferenceType()) return false;
  if (!backContainer(v.getType()->getAsCXXRecordDecl())) return false;
  QualType el = elementType(v.getType());
  if (el.isNull() || !el->isPointerType()) return false;
  const Expr* init = v.getInit();
  if (init == nullptr) return false;
  if (const auto* w = dyn_cast<ExprWithCleanups>(init)) init = w->getSubExpr();
  const auto* ce = dyn_cast<CXXConstructExpr>(init->IgnoreParenImpCasts());
  if (ce == nullptr || ce->getNumArgs() == 0) return false;
  if (!std::all_of(ce->arg_begin() + 1, ce->arg_end(), [](const Expr* a) { return isa<CXXDefaultArgExpr>(a); }))
    return false;
  const InitListExpr* il = listWrittenInPlace(ce->getArg(0));
  if (il == nullptr) return false;
  for (const Expr* i : il->inits())
    if (pointerNull(i, s) != Null::no) return false;
  return true;
}

// STN-160: `c.push_back(p)` or `c.emplace_back(p)` with p known non-null,
// on a container whose elements are all known non-null: they stay so.
std::vector<Place> LoanChecker::appendsNonNull(const Stmt* st, State& s) {
  const auto* e = dyn_cast<Expr>(st);
  if (e == nullptr) return {};
  if (const auto* w = dyn_cast<ExprWithCleanups>(e)) e = w->getSubExpr();
  const auto* mc = dyn_cast<CXXMemberCallExpr>(e->IgnoreParens());
  if (mc == nullptr || mc->getNumArgs() != 1 || !appendsAtBack(mc, mc->getMethodDecl())) return {};
  QualType el = elementType(mc->getImplicitObjectArgument()->getType());
  if (el.isNull() || !el->isPointerType()) return {};
  std::vector<Place> ps = trackedPlaces(mc->getImplicitObjectArgument(), s);
  if (ps.empty()) return {};
  for (Place& p : ps) {
    p = norm(p);
    if (!s.elementsFull.contains(p)) return {};
  }
  if (pointerNull(mc->getArg(0), s) != Null::no) return {};
  return ps;
}

// STN-160: `c.clear()` on a local std::vector, std::deque or std::list of
// pointers: it has no elements afterwards, so none is null.
std::vector<Place> LoanChecker::clearsPointers(const Stmt* st) {
  const auto* e = dyn_cast<Expr>(st);
  if (e == nullptr) return {};
  if (const auto* w = dyn_cast<ExprWithCleanups>(e)) e = w->getSubExpr();
  const auto* mc = dyn_cast<CXXMemberCallExpr>(e->IgnoreParens());
  if (mc == nullptr || mc->getNumArgs() != 0 || mc->getMethodDecl() == nullptr ||
      !mc->getMethodDecl()->getIdentifier() || mc->getMethodDecl()->getName() != "clear" ||
      !backContainer(mc->getMethodDecl()->getParent()))
    return {};
  const auto* dr = dyn_cast<DeclRefExpr>(mc->getImplicitObjectArgument()->IgnoreParenImpCasts());
  const auto* v = dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
  if (v == nullptr || !v->hasLocalStorage() || isa<ParmVarDecl>(v) || v->getType()->isReferenceType()) return {};
  QualType el = elementType(v->getType());
  if (el.isNull() || !el->isPointerType()) return {};
  return {Place{rootOf(v, Root::object), {}}};
}

// STN-160: the place is an element of a container whose elements are all
// known non-null.
bool LoanChecker::elementKnownNonNull(const Place& p, const State& s) const {
  return std::ranges::any_of(s.elementsFull, [&](const Place& c) { return opened(c) == p; });
}

void LoanChecker::afterStmt(const Stmt* st, State& s) {
  std::vector<Place> pushed = std::move(pushedBack_);
  pushedBack_.clear();
  // STN-160: push_back or emplace_back of a non-null pointer keeps the
  // container's elements known non-null, and clear() makes them so; decided
  // before the call's change is forgotten below.
  std::vector<Place> keepElements = appendsNonNull(st, s);
  for (const Place& c : clearsPointers(st)) keepElements.push_back(c);
  // STN-227: the size and capacity after reserve or push_back, decided
  // before the call's change is forgotten below.
  auto sizeCap = sizeCapAfter(st, s);
  // `c.push_back(x)`, `c.emplace_back(...)`: c has an element after the
  // call ([sequence.reqmts]), so its data() is no null pointer, until
  // anything may change it again. Only one place: an alias may be another
  // object.
  std::vector<Place> grown;
  {
    const Stmt* x = st;
    if (const auto* w = dyn_cast<ExprWithCleanups>(x)) x = w->getSubExpr();
    if (const auto* mc = dyn_cast<CXXMemberCallExpr>(x); mc != nullptr && trackViews_ &&
                                                         appendsAtBack(mc, mc->getMethodDecl()) &&
                                                         viewType(mc->getImplicitObjectArgument()->getType())) {
      std::vector<Place> ps = trackedPlaces(mc->getImplicitObjectArgument(), s);
      if (ps.size() == 1 && strong(ps.front())) grown = ps;
    }
  }
  std::vector<std::pair<Place, unsigned>> chosen = alternativeAfter(st, s);
  if (s.nonEmpty.empty() && s.backFull.empty() && s.elementsFull.empty() && pushed.empty() && keepElements.empty() &&
      s.sizeCap.empty() && !sizeCap && grown.empty() && s.holds.empty() && chosen.empty() && !isa<DeclStmt>(st))
    return;
  auto forget = [&](const Place& c) {
    // STN-236: also through another owner of the object behind a std::shared_ptr.
    std::erase_if(s.nonEmpty, [&](const Place& p) { return sameOrShared(c, p); });
    std::erase_if(s.backFull, [&](const Place& p) { return sameOrShared(c, p); });
    std::erase_if(s.elementsFull, [&](const Place& p) { return sameOrShared(c, p); });
    std::erase_if(s.sizeCap, [&](const auto& kv) { return sameOrShared(c, kv.first); });
    std::erase_if(s.holds, [&](const auto& h) { return sameOrShared(c, h.first); });
  };
  for (const Place& c : changed_) forget(norm(c));
  // after everything the statement changed is forgotten.
  struct Pushed {
    std::vector<Place>& to;
    State& s;
    std::vector<Place>& keep;
    std::optional<std::pair<Place, std::pair<unsigned long long, unsigned long long>>>& sizeCap;
    std::vector<Place>& grown;
    std::vector<std::pair<Place, unsigned>>& chosen;
    ~Pushed() {
      for (const auto& h : chosen) s.holds.insert(h);
      for (const Place& p : grown) s.nonEmpty.insert(p);
      for (const Place& p : to) s.backFull.insert(p);
      for (const Place& p : keep) s.elementsFull.insert(p);
      if (sizeCap) s.sizeCap[sizeCap->first] = sizeCap->second;
    }
  } apply{pushed, s, keepElements, sizeCap, grown, chosen};
  auto operands = [&](const FunctionDecl* fd, const Expr* object, llvm::ArrayRef<const Expr*> args) {
    const LoanRule rule = fd != nullptr ? libraryRuleImpl(ctx_.lib, fd) : LoanRule{};
    bool std = fd != nullptr && library::usesLibraryLoanRules(*fd);
    if (std && !rule.origin.empty() && (rule.effect == Effect::reads || rule.effect == Effect::access)) return;
    // std::as_const(x) gives x as a const lvalue and changes nothing in it
    // ([utility.as.const]): what is known of x stays.
    if (std && fd->getIdentifier() != nullptr && fd->getName() == "as_const" && library::inStdNamespace(*fd) &&
        args.size() == 1)
      return;
    const auto* md = dyn_cast_or_null<CXXMethodDecl>(fd);
    if (object != nullptr && !(md != nullptr && md->isConst()) && object->isGLValue())
      for (const Place& p : trackedPlaces(object, s)) forget(p);
    for (const Expr* a : args) {
      QualType t = a->getType();
      if (a->isGLValue() && !t.isConstQualified())
        for (const Place& p : trackedPlaces(a, s)) forget(p);
    }
  };
  if (const auto* mc = dyn_cast<CXXMemberCallExpr>(st)) {
    operands(mc->getMethodDecl(), mc->getImplicitObjectArgument(), {mc->getArgs(), mc->getNumArgs()});
  } else if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(st); oc != nullptr && oc->getNumArgs() > 0 &&
                                                                 objectBeforeParameters(oc, oc->getDirectCallee())) {
    operands(oc->getDirectCallee(), oc->getArg(0), {oc->getArgs() + 1, oc->getNumArgs() - 1});
  } else if (const auto* c = dyn_cast<CallExpr>(st)) {
    operands(c->getDirectCallee(), nullptr, {c->getArgs(), c->getNumArgs()});
  } else if (const auto* ce = dyn_cast<CXXConstructExpr>(st)) {
    operands(ce->getConstructor(), nullptr, {ce->getArgs(), ce->getNumArgs()});
  }
  // A variable declared anew (again in a loop) holds what its
  // initialization gives, not what a test of the earlier one said.
  if (const auto* ds = dyn_cast<DeclStmt>(st); ds != nullptr && !s.holds.empty())
    for (const Decl* d : ds->decls())
      std::erase_if(s.holds, [&](const auto& h) { return h.first.root.decl == d; });
  if (const auto* ds = dyn_cast<DeclStmt>(st))
    for (const Decl* d : ds->decls())
      if (const auto* v = dyn_cast<VarDecl>(d); v != nullptr && (declaredEmptyOfPointers(*v) || declaredNonNullList(*v, s)))
        s.elementsFull.insert(Place{rootOf(v, Root::object), {}});
  if (const auto* ds = dyn_cast<DeclStmt>(st))
    for (const Decl* d : ds->decls()) {
      const auto* v = dyn_cast<VarDecl>(d);
      if (v == nullptr || v->getType()->isReferenceType() || !viewType(v->getType())) continue;
      Place p{rootOf(v, Root::object), {}};
      s.nonEmpty.erase(p);
      const Expr* init = v->getInit();
      for (bool more = init != nullptr; more;) {
        init = init->IgnoreParenImpCasts();
        more = false;
        if (const auto* w = dyn_cast<ExprWithCleanups>(init)) init = w->getSubExpr(), more = true;
        else if (const auto* b = dyn_cast<CXXBindTemporaryExpr>(init)) init = b->getSubExpr(), more = true;
        else if (const auto* f = dyn_cast<CXXFunctionalCastExpr>(init)) init = f->getSubExpr(), more = true;
        else if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(init)) init = m->getSubExpr(), more = true;
      }
      // `std::initializer_list<int> l = {1, 2}`: a list written in place
      // with elements ([dcl.init.list]: its array has as many).
      if (init != nullptr && trackViews_ && nonEmptyList(init)) {
        s.nonEmpty.insert(p);
        continue;
      }
      const auto* ce = dyn_cast_or_null<CXXConstructExpr>(init);
      if (ce == nullptr || ce->getNumArgs() == 0 || !trackViews_) continue;
      const Expr* src = ce->getArg(0)->IgnoreParenImpCasts();
      // vector(initializer_list, const Allocator& = Allocator()).
      bool restDefault = std::all_of(ce->arg_begin() + 1, ce->arg_end(),
                                     [](const Expr* a) { return isa<CXXDefaultArgExpr>(a); });
      if (ce->getNumArgs() == 1 && (fixedNonEmpty(src->getType()) || (src->isGLValue() && knownNonEmpty(src, s))))
        s.nonEmpty.insert(p);
      else if (restDefault && nonEmptyList(src)) {
        s.nonEmpty.insert(p);
        if (const auto* rd = v->getType()->getAsCXXRecordDecl(); rd && inStd(*rd) && hasName(rd, "vector")) {
          unsigned n = listSize(src);
          s.sizeCap[p] = {n, n};
        }
      }
    }
}

std::optional<LoanChecker::NullTest> LoanChecker::nullTest(const Expr* c) const {
  ASTContext& ast = fd_.getASTContext();
  for (;;) {
    c = c->IgnoreParens();
    if (const auto* w = dyn_cast<ExprWithCleanups>(c)) { c = w->getSubExpr(); continue; }
    if (const auto* ic = dyn_cast<ImplicitCastExpr>(c)) {
      if (ic->getCastKind() == CK_PointerToBoolean) return NullTest{ic->getSubExpr(), true};
      c = ic->getSubExpr();
      continue;
    }
    break;
  }
  // C: a condition is a scalar compared with 0 (C17 6.8.4.1; the operand
  // of !, 6.5.3.3; of && and ||, 6.5.13, 6.5.14; the first operand of ?:,
  // 6.5.15), with no conversion to bool in the tree: a pointer standing as
  // the condition is `p != 0`. In C++ the conversion is there
  // (PointerToBoolean, above).
  if (c->getType()->isPointerType()) return NullTest{c, true};
  if (const auto* mc = dyn_cast<CXXMemberCallExpr>(c);
      mc != nullptr && isa_and_nonnull<CXXConversionDecl>(mc->getMethodDecl()) &&
      isUniquePtr(mc->getImplicitObjectArgument()->IgnoreParenImpCasts()->getType()))
    return NullTest{mc->getImplicitObjectArgument(), true};
  if (const auto* mc = dyn_cast<CXXMemberCallExpr>(c);
      mc && (hasName(mc->getMethodDecl(), "has_value") || isa_and_nonnull<CXXConversionDecl>(mc->getMethodDecl())) &&
      optionalOwner(mc->getImplicitObjectArgument()->getType()))
    return NullTest{mc->getImplicitObjectArgument(), true};
  // STN-196, STN-197: `p.valueless_after_move()` holds exactly when p is empty.
  if (const auto* mc = dyn_cast<CXXMemberCallExpr>(c);
      mc != nullptr && hasName(mc->getMethodDecl(), "valueless_after_move") &&
      isValuelessOwner(mc->getImplicitObjectArgument()->IgnoreParenImpCasts()->getType()))
    return NullTest{mc->getImplicitObjectArgument(), false};
  // STN-191: `p != e` of a permitted loop, p from the start of the same
  // elements: p is e only when the elements are empty, so p is no null
  // pointer while the condition holds.
  if (const auto* b = dyn_cast<BinaryOperator>(c); b != nullptr && loopConditions_.contains(b)) {
    const VarDecl* l = array_positions::localRef(b->getLHS());
    return NullTest{l != nullptr && l->getType()->isPointerType() ? b->getLHS() : b->getRHS(), true};
  }
  const Expr* l = nullptr;
  const Expr* r = nullptr;
  bool ne = false;
  if (const auto* b = dyn_cast<BinaryOperator>(c); b != nullptr && b->isEqualityOp()) {
    l = b->getLHS(), r = b->getRHS(), ne = b->getOpcode() == BO_NE;
  } else if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(c);
             oc != nullptr && oc->getNumArgs() == 2 &&
             (oc->getOperator() == OO_EqualEqual || oc->getOperator() == OO_ExclaimEqual)) {
    l = oc->getArg(0), r = oc->getArg(1), ne = oc->getOperator() == OO_ExclaimEqual;
  }
  if (l == nullptr) return std::nullopt;
  if (r->isNullPointerConstant(ast, Expr::NPC_ValueDependentIsNotNull)) return NullTest{l, ne};
  if (l->isNullPointerConstant(ast, Expr::NPC_ValueDependentIsNotNull)) return NullTest{r, ne};
  // `it != a.end()` on a std::array<T, 0>: the end is the null of the model;
  // so is the end of any std class whose iterator is a pointer
  // (`p != s.end()` on a std::string_view or an initializer_list), also
  // spelled std::end(s), std::cend(s) or std::ranges::end(s) (STN-89).
  // STN-191: the end of an owned array, std::end(a), std::cend(a),
  // std::ranges::end(a): `r != std::end(a)` with r a position in a
  // (std::find(a, std::end(a), x)) is an element.
  auto arrayEnd = [&](const Expr* x) {
    auto p = array_positions::position(x, fd_.getASTContext());
    return p && !p->runTimeLength() && p->atEnd();
  };
  if (emptyArrayPosition(r) || pointerEndObject(r) != nullptr || arrayEnd(r)) return NullTest{l, ne, r};
  if (emptyArrayPosition(l) || pointerEndObject(l) != nullptr || arrayEnd(l)) return NullTest{r, ne, l};
  return std::nullopt;
}

std::vector<Place> LoanChecker::testedPlaces(const Expr* e, const State& s) {
  const Expr* x = e->IgnoreParenImpCasts();
  if (x->isGLValue() && (isUniquePtr(x->getType()) || tracksEngagement(x->getType()))) return trackedPlaces(x, s);
  // A test of an optional that holds an owner refines nothing: the owner
  // inside may still be empty.
  if (optionalOwner(x->getType())) return {};
  if (const auto* mc = dyn_cast<CXXMemberCallExpr>(x))
    if (libraryRuleImpl(ctx_.lib, mc->getMethodDecl()).resultNullIfEmpty && !viewData(mc))
      return trackedPlaces(mc->getImplicitObjectArgument(), s);
  if (const VarDecl* v = localPointer(x)) return {{rootOf(v, Root::object), {}}};
  if (types_.owningFields().owningMember(x) != nullptr && x->isGLValue()) return trackedPlaces(x, s);  // STN-106
  if (observingMember(x) != nullptr && x->isGLValue()) return trackedPlaces(x, s);
  return {};
}

// A conversion is a presence test only when its whole body returns the
// built-in comparison of this owner's field with nullptr. An arbitrary
// operator bool can report a different field or have unrelated semantics.
static const FieldDecl* testedOwnerField(const CXXMemberCallExpr& call, OwningFields& owners) {
  const auto* method = dyn_cast_or_null<CXXConversionDecl>(call.getMethodDecl());
  if (!method || !method->isConst() || method->isVirtual() ||
      !method->getConversionType()->isBooleanType()) return nullptr;
  const auto* body = dyn_cast_or_null<CompoundStmt>(method->getBody());
  if (!body || body->size() != 1) return nullptr;
  const auto* ret = dyn_cast<ReturnStmt>(body->body_front());
  if (!ret || !ret->getRetValue()) return nullptr;
  const auto* cmp = dyn_cast<BinaryOperator>(ret->getRetValue()->IgnoreParens());
  if (!cmp || cmp->getOpcode() != BO_NE) return nullptr;
  const Expr* member = cmp->getLHS()->IgnoreParenImpCasts();
  const Expr* other = cmp->getRHS()->IgnoreParenImpCasts();
  if (isa<CXXNullPtrLiteralExpr>(member)) std::swap(member, other);
  if (!isa<CXXNullPtrLiteralExpr>(other)) return nullptr;
  const auto* f = owners.owningMember(member);
  return f && f->getParent() == method->getParent() && owning_detail::isThisField(member, *f) ? f : nullptr;
}

void LoanChecker::refineWith(State& e, const Expr* c, bool truth) {
  c = c->IgnoreParens();
  if (const auto* rw = dyn_cast<CXXRewrittenBinaryOperator>(c)) return refineWith(e, rw->getSemanticForm(), truth);
  if (const auto* w = dyn_cast<ExprWithCleanups>(c)) return refineWith(e, w->getSubExpr(), truth);
  if (const auto* u = dyn_cast<UnaryOperator>(c); u != nullptr && u->getOpcode() == UO_LNot)
    return refineWith(e, u->getSubExpr(), !truth);
  if (const auto* ic = dyn_cast<ImplicitCastExpr>(c); ic != nullptr && ic->getCastKind() != CK_PointerToBoolean)
    if (const auto* inner = dyn_cast<UnaryOperator>(ic->getSubExpr()->IgnoreParens());
        inner != nullptr && inner->getOpcode() == UO_LNot)
      return refineWith(e, inner, truth);
  if (const auto* b = dyn_cast<BinaryOperator>(c)) {
    if (b->getOpcode() == BO_LAnd && truth) {
      refineWith(e, b->getLHS(), true);
      return refineWith(e, b->getRHS(), true);
    }
    if (b->getOpcode() == BO_LOr && !truth) {
      refineWith(e, b->getLHS(), false);
      return refineWith(e, b->getRHS(), false);
    }
  }
  if (const auto* call = dyn_cast<CXXMemberCallExpr>(c->IgnoreParenImpCasts()))
    if (const auto* field = testedOwnerField(*call, types_.owningFields())) {
      auto places = trackedPlaces(call->getImplicitObjectArgument(), e);
      // A test through one of several aliases cannot refine all of them.
      if (places.size() == 1 && strong(places.front())) {
        Place& p = places.front();
        p.path.push_back(field);
        if (truth) setFull(p, e);
        else testedEmpty(p, e);
      }
      return;
    }
  if (auto t = alternativeTest(c, fd_.getASTContext())) {
    std::vector<Place> ps = t->object->isGLValue() ? trackedPlaces(t->object, e) : std::vector<Place>{};
    if (truth == t->positive) {
      // A test through one of several aliases says nothing of the others.
      if (trackViews_ && ps.size() == 1 && strong(ps.front())) e.holds.insert({norm(ps.front()), t->index});
    } else {
      for (const Place& p : ps) e.holds.erase({norm(p), t->index});
    }
    return;
  }
  if (auto t = emptinessTest(c)) {
    bool nonEmpty = truth == t->positive;
    // Testing a choice of views cannot prove both nonempty.
    auto places = trackedPlaces(t->e, e);
    if (nonEmpty) {
      // An ambiguous test adds no fact but preserves earlier proofs.
      if (trackViews_ && places.size() == 1 && strong(places.front())) e.nonEmpty.insert(places.front());
    } else {
      for (const Place& p : places) e.nonEmpty.erase(p);
    }
    return;
  }
  auto test = nullTest(c);
  if (!test) return;
  // STN-89: an end is the model's null only for a pointer into the same
  // object. `it == t.end()` with `it` into s says nothing of it: it may
  // be s's end ([iterator.requirements]: an end is no element).
  if (test->end != nullptr) {
    std::vector<PlaceRef> mine = heldBy(test->e, e);
    std::vector<PlaceRef> theirs = heldBy(test->end, e);
    if (mine.empty() || theirs.size() != 1 ||
        !std::ranges::all_of(mine, [&](const PlaceRef& r) { return covers(theirs.front().place, r.place); }))
      return;
  }
  bool nonEmpty = truth == test->positive;
  for (const Place& p : testedPlaces(test->e, e)) {
    if (nonEmpty) setFull(p, e);
    else testedEmpty(p, e);
    if (nonEmpty) e.mayBeEnd.erase(p);  // `if (r != a.end())`
  }
}

// STN-108: the false edge from the guard `this != &o` in an approved move assignment.
// No analyzed caller moves an object to itself (STN-57: x must not
// occur twice in the expression; G3: two references to the same
// object in the same call are rejected), so the summary holds for this != &o.
// std code that does so (std::swap(x, x)) does not use the summary.
bool LoanChecker::selfMoveEdge(const CFGBlock& pred, const CFGBlock& b) {
  if (pred.succ_size() != 2) return false;
  const auto* cond = dyn_cast_or_null<Expr>(pred.getTerminatorCondition(false));
  if (cond == nullptr || !types_.owningFields().sanctioned(cond->IgnoreParens())) return false;
  const auto* test = dyn_cast<BinaryOperator>(cond->IgnoreParens());
  if (!test || !test->isEqualityOp()) return false;
  // Early return on equality has the opposite self edge.
  const unsigned self = test->getOpcode() == BO_EQ ? 0 : 1;
  return (pred.succ_begin() + self)->getReachableBlock() == &b &&
         (pred.succ_begin() + (1 - self))->getReachableBlock() != &b;
}

// STN-130: an assert(c) gives no knowledge after it. assert is checked
// only without NDEBUG, and only on the paths that run, so it is an assertion,
// not `if (c)`. Inside the condition the branches apply as usual (`assert(p &&
// p->n > 0)`), but at the exit from the assert emptiness and fullness are
// restored to what they were at entry. The condition is pure (LocalCheck), so nothing
// else changes inside. The key is the place of the macro call.
std::optional<unsigned> LoanChecker::assertKey(SourceLocation loc) const {
  if (!loc.isValid() || !loc.isMacroID()) return std::nullopt;
  const LangOptions& lang = fd_.getASTContext().getLangOpts();
  for (SourceLocation l = loc; l.isMacroID(); l = sm_.getImmediateMacroCallerLoc(l))
    if (Lexer::getImmediateMacroName(l, sm_, lang) == "assert")
      return sm_.getExpansionLoc(l).getRawEncoding();
  return std::nullopt;
}

std::optional<unsigned> LoanChecker::assertKey(const CFGBlock& b) const {
  for (const CFGElement& el : b)
    if (auto cs = el.getAs<CFGStmt>()) return assertKey(cs->getStmt()->getBeginLoc());
  if (const Stmt* t = b.getTerminatorStmt()) return assertKey(t->getBeginLoc());
  return std::nullopt;
}

// The block runs something from the assert with the key `key` (an element or the condition).
bool LoanChecker::touchesAssert(const CFGBlock& b, unsigned key) const {
  for (const CFGElement& el : b)
    if (auto cs = el.getAs<CFGStmt>(); cs && assertKey(cs->getStmt()->getBeginLoc()) == key) return true;
  const Stmt* t = b.getTerminatorStmt();
  return t != nullptr && assertKey(t->getBeginLoc()) == key;
}

void LoanChecker::leaveAssert(State& e, unsigned key) const {
  auto it = assertEntry_.find(key);
  if (it == assertEntry_.end()) {
    e.full.clear();  // entry not seen yet (first round): nothing certain
    e.nonEmpty.clear();
    e.backFull.clear();
    e.elementsFull.clear();
    e.atEnd.clear();
    e.sizeCap.clear();
    e.holds.clear();
    return;
  }
  e.holds.clear();  // not followed through an assert
  e.backFull.clear();  // not followed through an assert
  e.elementsFull.clear();
  e.sizeCap.clear();
  e.atEnd.clear();
  std::erase_if(e.full, [&](const Place& f) { return !it->second.full.contains(f); });
  std::erase_if(e.nonEmpty, [&](const Place& f) { return !it->second.nonEmpty.contains(f); });
  e.empty.insert(it->second.empty.begin(), it->second.empty.end());
  e.mayBeEnd.insert(it->second.mayBeEnd.begin(), it->second.mayBeEnd.end());  // an assert tests nothing
}

// The edge pred -> b: the condition in pred is true or false.
void LoanChecker::refine(State& e, const CFGBlock& pred, const CFGBlock& b) {
  // STN-210: leaving `for (std::jthread& t : v) t.join();` the normal way
  // (the body has nothing else, so no break) joined every thread of v.
  if (const auto* rf = dyn_cast_or_null<CXXForRangeStmt>(pred.getTerminatorStmt());
      rf != nullptr && pred.succ_size() == 2 && (pred.succ_begin() + 1)->getReachableBlock() == &b)
    if (const VarDecl* v = joinLoopVector(*rf)) e.erase(v);
  if (pred.succ_size() != 2) return;
  const auto* cond = dyn_cast_or_null<Expr>(pred.getTerminatorCondition(false));
  if (cond == nullptr) return;
  const CFGBlock* t = pred.succ_begin()->getReachableBlock();
  const CFGBlock* f = (pred.succ_begin() + 1)->getReachableBlock();
  bool onTrue = t == &b, onFalse = f == &b;
  if (onTrue == onFalse) return;
  // STN-206, STN-249: t.joinable() is false only after t.join(): t is only joined,
  // asked whether joinable or asked to stop, never moved or detached. On
  // that edge the thread has ended, and so have its loans
  // (`if (t.joinable()) t.join();`).
  {
    bool joinable = onTrue;
    const Expr* c = cond;
    for (;;) {
      c = c->IgnoreParenImpCasts();
      if (const auto* u = dyn_cast<UnaryOperator>(c); u != nullptr && u->getOpcode() == UO_LNot) {
        joinable = !joinable;
        c = u->getSubExpr();
      } else break;
    }
    if (const auto* mc = dyn_cast<CXXMemberCallExpr>(c); !joinable && mc != nullptr && mc->getMethodDecl() != nullptr &&
                                                         mc->getMethodDecl()->getNameAsString() == "joinable")
      if (const auto* d = dyn_cast<DeclRefExpr>(mc->getImplicitObjectArgument()->IgnoreParenImpCasts()))
        if (const auto* vd = dyn_cast<VarDecl>(d->getDecl()); vd != nullptr && futureLocal(vd) && !threadVector(vd) &&
                                                               taskThreadRecord(vd->getType()->getAsCXXRecordDecl()))
          e.erase(vd);
  }
  refineWith(e, cond, onTrue);
}

void LoanChecker::ownershipStep(const Stmt* st, State& s) {
  auto line = [&](const Stmt* at) {
    return std::to_string(sm_.getExpansionLineNumber(at->getBeginLoc()));
  };
  if (ownership_.checked(st)) {
    if (ownership_.acquire(st)) {
      // A repeated site is fresh only after all paths discharged the
      // previous obligation. The grammar confines all loans to this block.
      if (checking_ && s.ownerLive)
        fail(st, "local ownership: live owner at next iteration");
      s.ownerReleased = nullptr;
      s.ownerLive = true;
    } else {
      if (checking_ && (s.ownerReleased || !s.ownerLive))
        fail(nullptr, "local ownership: second delete at line " + line(st));
      s.ownerReleased = st;
      s.ownerLive = false;
    }
    return;
  }
  if (!checking_) return;
  if (isa<ReturnStmt>(st) && s.ownerLive)
    fail(nullptr, "local ownership: live owner at return on line " + line(st));
  // STN-244, local arrays: no element write while a loan into the array is
  // live (a reference or pointer to an element, or a copy of the owner).
  if (const auto* op = dyn_cast<BinaryOperator>(st); op && op->isAssignmentOp()) {
    const auto* a = dyn_cast<ArraySubscriptExpr>(op->getLHS()->IgnoreParenImpCasts());
    const auto* base = a ? dyn_cast<DeclRefExpr>(a->getBase()->IgnoreParenImpCasts()) : nullptr;
    if (base && base->getDecl() == ownership_.owner()) {
      const Root array = rootOf(ownership_.owner(), Root::object);
      for (const VarDecl* v : liveAt(st, s)) {
        if (v == ownership_.owner()) continue;
        auto held = s.find(v);
        if (held != s.end() &&
            std::ranges::any_of(held->second, [&](int id) { return loans_[id].place.root == array; })) {
          fail(nullptr, "local ownership: element written at line " + line(st) + " while '" + v->getNameAsString() +
                            "' borrows the array");
          return;
        }
      }
    }
  }
  const auto* ref = dyn_cast<DeclRefExpr>(st);
  if (!ref) return;
  const auto* v = dyn_cast<VarDecl>(ref->getDecl());
  if (!v || !v->isLocalVarDecl() ||
      !(v->getType()->isPointerType() || v->getType()->isReferenceType())) return;
  // A missing origin is never evidence that a read is independent.
  const auto it = s.find(v);
  if (it == s.end() || it->second.empty()) {
    fail(st, "local ownership: missing loan origin");
    return;
  }
  for (int id : it->second)
    if (loans_[id].place.root != rootOf(ownership_.owner(), Root::object)) {
      fail(st, "local ownership: unknown loan origin");
      return;
    }
  if (s.ownerReleased && !ownership_.deleteOperand(st))
    fail(nullptr, "local ownership: released at line " + line(s.ownerReleased) + ", used at line " + line(st));
}

void LoanChecker::stmt(const Stmt* st, State& s) {
  if (ownership_.owner()) ownershipStep(st, s);
  if (inArgvCopy(st)) return;  // STN-187: argv and argc in the copy are no loans
  // STN-175: the catch statement binds the exception object, which is nothing in
  // the program's data and borrows nothing.
  if (isa<CXXCatchStmt>(st)) return;
  // STN-192: a local future's task may read what it borrows until get()
  // returns (the call is here after its object and arguments).
  if (const auto* d = dyn_cast<DeclRefExpr>(st)) {
    futureUse(*d, s);
    futureWrites(*d, s);  // STN-205
  }
  // A field through this, also implicit (`n`, `peek()`): a use of *this.
  if (const auto* t = dyn_cast<CXXThisExpr>(st)) futureWrites(*t, s);
  // STN-206: join() ends a std::jthread's loans as get() a future's; and
  // STN-210: clear() those of a vector of std::jthread, which joins them.
  if (const auto* mc = dyn_cast<CXXMemberCallExpr>(st); mc != nullptr && mc->getMethodDecl() != nullptr)
    if (const auto* d = dyn_cast<DeclRefExpr>(mc->getImplicitObjectArgument()->IgnoreParenImpCasts()))
      if (const auto* vd = dyn_cast<VarDecl>(d->getDecl()); vd != nullptr && futureLocal(vd)) {
        std::string n = mc->getMethodDecl()->getNameAsString();
        if (futureVector(vd)) {
          // STN-192: push_back(std::async(...)) adds the task's loans, which
          // the vector holds until its end (its futures wait then).
          if ((n == "push_back" || n == "emplace_back") && mc->getNumArgs() == 1)
            if (const CallExpr* async = asyncInit(mc->getArg(0)))
              futureInit(vd, std::vector<const Expr*>(async->arg_begin(), async->arg_end()), st, s, true);
        } else if (threadVector(vd)) {
          if (n == "clear") s.erase(vd);
          // STN-210: emplace_back(f, args...) starts one more thread, which
          // the vector holds with the others.
          if (n == "emplace_back")
            futureInit(vd, std::vector<const Expr*>(mc->arg_begin(), mc->arg_end()), st, s, true);
        } else if (n == "get" || n == "join") {
          s.erase(vd);
        } else if (n == "wait" && vd->getType()->getAsCXXRecordDecl()->getQualifiedNameAsString() == "std::future") {
          // STN-192: wait() on a future from std::async returns when the
          // task has ended, as if joined ([futures.async]); deferred runs it
          // here. Not wait_for or wait_until, which may give up first.
          s.erase(vd);
        }
      }
  // STN-208: get() or wait() right on a std::async call.
  if (const auto* c = dyn_cast<CallExpr>(st); c != nullptr && asyncInit(c) == c) asyncWaitedHere(*c, st, s);
  // STN-17 (memset over the whole object): a write of the whole x. The argument
  // `&x` and its conversion to void* are not read.
  if (memsetParts_.contains(st)) return;
  // STN-273: a vector load at a position in a buffer gives a vector, which
  // holds no loan; the position's own nodes read the buffer as they are. A
  // store changes the elements, as `b[k] = v` does: a task that reads them
  // races, and the summary records the write (as STN-255).
  if (const auto* c = dyn_cast<CallExpr>(st); c != nullptr && intrinsicCall(*c, fd_.getASTContext()))
    if (auto mem = memoryIntrinsic(c->getDirectCallee()->getName()); mem && mem->pointer < c->getNumArgs())
      if (auto place = vectorPlace(c->getArg(mem->pointer), fd_.getASTContext())) {
        if (!mem->store) return;
        // The elements the position points into: `b.data()` of `b.data() +
        // k`, the array of `b + k` and `&b[k]`, or the element `&b[k]`. An
        // array named as the position (`(__m128i*)b`) keeps its decay to a
        // pointer: only the casts above it are skipped.
        auto skipCasts = [](const Expr* e) {
          e = e->IgnoreParens();
          for (const auto* ic = dyn_cast<ImplicitCastExpr>(e);
               ic != nullptr && (ic->getCastKind() == CK_BitCast || ic->getCastKind() == CK_NoOp);
               ic = dyn_cast<ImplicitCastExpr>(e))
            e = ic->getSubExpr()->IgnoreParens();
          return e;
        };
        const Expr* to = skipCasts(c->getArg(mem->pointer));
        if (const auto* cast = dyn_cast<ExplicitCastExpr>(to)) to = skipCasts(cast->getSubExpr());
        if (const auto* b = dyn_cast<BinaryOperator>(to); b != nullptr && b->isAdditiveOp())
          to = b->getLHS()->IgnoreParens();
        else if (const auto* u = dyn_cast<UnaryOperator>(to); u != nullptr && u->getOpcode() == UO_AddrOf)
          if (const auto* a = dyn_cast<ArraySubscriptExpr>(u->getSubExpr()->IgnoreParens())) to = a->getBase();
        std::vector<PlaceRef> targets = values(to, s);
        if (targets.empty()) return fail(st, "a vector store into a buffer whose elements are not known (STN-273)");
        for (PlaceRef& r : targets) {
          change(opened(r.place, false), st, s);
          if (error_) return;
        }
        return;
      }
  if (const auto* c = dyn_cast<CallExpr>(st))
    if (auto m = wholeWrite(*c)) {
      for (const PlaceRef& r : places(m->second, s)) changeParts(r.place, m->second->getType(), st, s);
      return;
    }
  // STN-255: a write into a buffer of bytes changes the elements, as
  // `s[k] = v` does: a task that reads them races (STN-192, STN-206), and
  // the summary records the write, so that callers see two views of one
  // buffer. The buffers inside it are used as they are (their own nodes).
  if (const auto* c = dyn_cast<CallExpr>(st); c != nullptr && bufferWrite(*c)) {
    // Only the conversion to void*: `*a` keeps its decay to a pointer.
    const Expr* to = c->getArg(0)->IgnoreParens();
    for (const auto* ic = dyn_cast<ImplicitCastExpr>(to);
         ic != nullptr && (ic->getCastKind() == CK_BitCast || ic->getCastKind() == CK_NoOp);
         ic = dyn_cast<ImplicitCastExpr>(to))
      to = ic->getSubExpr()->IgnoreParens();
    // The buffer's start: `p + k` and `&(*a)[k]` (bytePlace) are positions in
    // the elements p and *a point to.
    if (const auto* b = dyn_cast<BinaryOperator>(to); b != nullptr && b->isAdditiveOp())
      to = (b->getLHS()->getType()->isPointerType() ? b->getLHS() : b->getRHS())->IgnoreParens();
    else if (const auto* u = dyn_cast<UnaryOperator>(to); u != nullptr && u->getOpcode() == UO_AddrOf)
      if (const auto* a = dyn_cast<ArraySubscriptExpr>(u->getSubExpr()->IgnoreParens())) to = a->getBase();
    for (PlaceRef& r : values(to, s)) {
      change(opened(r.place, false), st, s);
      if (error_) return;
    }
    return;
  }
  // STN-39: the end pointer is compared only with a pointer into
  // the same object (r.ptr == text.data() + text.size()).
  if (const auto* b = dyn_cast<BinaryOperator>(st);
      checking_ && b != nullptr && b->isEqualityOp() && b->getLHS()->getType()->isPointerType() &&
      b->getRHS()->getType()->isPointerType() &&
      (endPointerExpr(b->getLHS()) || endPointerExpr(b->getRHS()))) {
    std::vector<PlaceRef> l = values(b->getLHS(), s), r = values(b->getRHS(), s);
    if (l.empty() || r.empty())
      fail(st, "compares an end pointer with a pointer that is not known to point into the same object");
    else if (auto d = differentObjects(l, r))
      fail(st, "compares '" + d->first + "' with '" + d->second + "', which are not known to be the same object");
  }
  // STN-136: p - q for two pointers requires elements in the same array ([expr.add]/5).
  if (const auto* b = dyn_cast<BinaryOperator>(st);
      checking_ && b != nullptr && b->getOpcode() == BO_Sub && b->getLHS()->getType()->isPointerType() &&
      b->getRHS()->getType()->isPointerType()) {
    std::vector<PlaceRef> l = values(b->getLHS(), s), r = values(b->getRHS(), s);
    if (!l.empty() && !r.empty())
      if (auto d = differentObjects(l, r))
        fail(st, "subtracts '" + d->second + "' from '" + d->first + "', which are not known to be the same object");
  }
  // STN-89: dereference of a local pointer that may be null, and
  // aggregate initialization of a type with a unique_ptr.
  if (const auto* u = dyn_cast<UnaryOperator>(st); u != nullptr && u->getOpcode() == UO_Deref)
    derefPointer(u->getSubExpr(), st, s);
  if (const auto* m = dyn_cast<MemberExpr>(st); m != nullptr && m->isArrow()) derefPointer(m->getBase(), st, s);
  if (const auto* a = dyn_cast<ArraySubscriptExpr>(st))
    if (const auto* f = types_.owningFields().owningMember(a->getBase()); f && arrayLength(*f))
      derefPointer(a->getBase(), st, s);
  // STN-18: `v.data()[k]` of a std::string_view reads through data(), which
  // is null for an empty view, as `*v.data()` does.
  if (const auto* a = dyn_cast<ArraySubscriptExpr>(st))
    if (const auto* mc = dyn_cast<CXXMemberCallExpr>(a->getBase()->IgnoreParenImpCasts()); viewData(mc))
      derefPointer(mc, st, s);
  if (const Expr* stepped = steppedIterator(st)) {
    stepPointer(stepped, st, s);
    // A step leaves the end; `--it` from the end of a non-empty array is
    // its last element (STN-191).
    if (const VarDecl* v = localPointer(stepped->IgnoreParenImpCasts())) {
      Place p{rootOf(v, Root::object), {}};
      if (decremented(st) == v && s.atEnd.contains(p)) {
        s.empty.erase(p);
        s.full.insert(p);
      }
      s.atEnd.erase(p);
    }
  }
  if (const auto* il = dyn_cast<InitListExpr>(st)) listEmptiness(il, s);
  if (const auto* ds = dyn_cast<DeclStmt>(st)) return stmtDecl(ds, st, s);
  // STN-106: f = std::exchange(o.f, nullptr) in a move assignment: the field takes
  // over o.f (owningInit); after `delete f` it no longer dangles.
  if (const auto* b = dyn_cast<BinaryOperator>(st);
      b != nullptr && b->getOpcode() == BO_Assign && types_.owningFields().sanctioned(b)) {
    std::vector<PlaceRef> target = places(b->getLHS(), s);
    change(target, st, s);
    if (const FieldDecl* f = types_.owningFields().owningMember(b->getLHS())) {
      // Moving the source slot already emptied it. The explicit null
      // store to the source must not empty the destination as well.
      const auto* lhs = cast<MemberExpr>(b->getLHS()->IgnoreParenImpCasts());
      if (!ownership_.reset() || isa<CXXThisExpr>(lhs->getBase()->IgnoreParenImpCasts()))
        owningInit(*f, b->getRHS(), s);
    }
    return;
  }
  if (const auto* b = dyn_cast<BinaryOperator>(st); b != nullptr && b->isAssignmentOp()) return stmtAssign(b, st, s);
  if (const auto* u = dyn_cast<UnaryOperator>(st); u != nullptr && u->isIncrementDecrementOp()) {
    change(places(u->getSubExpr(), s), st, s);
    return;
  }
  if (const auto* c = dyn_cast<CallExpr>(st)) return stmtCall(c, st, s);
  if (const auto* c = dyn_cast<CXXConstructExpr>(st)) return stmtConstruct(c, s);
  if (const auto* r = dyn_cast<ReturnStmt>(st)) return stmtReturn(r, st, s);
  // STN-83: a throw ends the function (no use afterwards). The
  // thrown object must not carry loans out of the function.
  if (const auto* te = dyn_cast<CXXThrowExpr>(st)) return stmtThrow(te, st, s);
  if (ownership_.checked(st)) return;
  // STN-106: new in an owning field's initializer (owningInit takes the rest),
  // delete of an owning field in the destructor (the field dangles: as empty).
  if (const auto* n = dyn_cast<CXXNewExpr>(st); n != nullptr && types_.owningFields().sanctioned(n)) return;
  if (const auto* d = dyn_cast<CXXDeleteExpr>(st)) {
    if (consumesOwner(*d, types_.owningFields())) return;
    if (types_.owningFields().owningMember(d->getArgument()) != nullptr && types_.owningFields().sanctioned(d)) {
      for (const Place& p : trackedPlaces(d->getArgument()->IgnoreParenImpCasts(), s)) setEmpty(p, s);
      return;
    }
  }
  // Allow-list (design decision): an element that no branch
  // above handles must be known to have no loan effect, otherwise no.
  if (!withoutLoanEffect(st)) {
    // glibc's assert in GNU C (-std=gnu11) is a statement expression; with
    // -std=c11 or -std=c23 it is the form STN-20 knows.
    if (isa<StmtExpr>(st) && st->getBeginLoc().isMacroID()) {
      const LangOptions& lang = fd_.getASTContext().getLangOpts();
      for (SourceLocation loc = st->getBeginLoc(); loc.isMacroID(); loc = sm_.getImmediateMacroCallerLoc(loc))
        if (Lexer::getImmediateMacroName(loc, sm_, lang) == "assert") {
          fail(st, "cannot follow the loans of StmtExpr, the GNU form of assert");
          return;
        }
    }
    fail(st, std::string("cannot follow the loans of ") + st->getStmtClassName());
  }
}

// A declaration (stmt).
void LoanChecker::stmtDecl(const DeclStmt* ds, const Stmt* st, State& s) {
  for (const Decl* d : ds->decls()) {
    const auto* vd = dyn_cast<VarDecl>(d);
    const Expr* init = vd ? vd->getInit() : nullptr;
    if (init == nullptr) continue;
    // STN-170 part 1, STN-171, [ofstream.cons], [ostringstream.cons],
    // [ifstream.cons], [istringstream.cons]: a local stream is opened with
    // the path and the mode, or copies the text, and holds neither of them.
    if (vd->hasLocalStorage() && !localStreamType(vd->getType()).empty()) continue;
    // STN-187: `std::vector<std::string> args(argv, argv + argc);` in main
    // copies the command line and borrows nothing.
    if (isArgvCopy(vd)) continue;
    // STN-188: a composition root's borrows are kept by the rules
    // (LocalCheck: the borrowed locals are not used while it lives, and
    // the root is only used in ways that keep no borrow); the loan model
    // does not follow them.
    if (std::optional<RootForm> form = rootCandidate(*vd, fd_.getASTContext()); form && rootLoans(*form)) continue;
    if (const CallExpr* async = futureLocal(vd) ? asyncInit(init) : nullptr) {
      futureInit(vd, std::vector<const Expr*>(async->arg_begin(), async->arg_end()), st, s);  // STN-192
      continue;
    }
    if (const CXXConstructExpr* ce = jthreadInit(vd)) {
      futureInit(vd, std::vector<const Expr*>(ce->arg_begin(), ce->arg_end()), st, s);  // STN-206
      continue;
    }
    if (vd->hasLocalStorage()) {
      assignOrigin(vd, init, st, s);
      listObserving({rootOf(vd, Root::object), {}}, init, s);  // STN-172
      // STN-260: a copy of a struct with `const T *p[N]` (`A q = r;`, the
      // trivial copy constructor in C++) gives p[*] the source's states,
      // a call's result unknown ones.
      if (holdsObservingArray(vd->getType())) {
        const Expr* from = init->IgnoreParenImpCasts();
        if (const auto* ce = dyn_cast<CXXConstructExpr>(from);
            ce != nullptr && ce->getNumArgs() == 1 && ce->getConstructor()->isCopyOrMoveConstructor() &&
            ce->getConstructor()->isTrivial())
          from = ce->getArg(0)->IgnoreParenImpCasts();
        // A compound literal (a glvalue in C) is a braced value, which
        // listObserving has followed.
        bool braced = isa<CompoundLiteralExpr, InitListExpr>(from);
        if (!braced && from->isGLValue()) {
          std::vector<Place> src = trackedPlaces(from, s);
          copyObservingArrays({rootOf(vd, Root::object), {}}, src.size() == 1 ? &src.front() : nullptr,
                              vd->getType(), s);
        } else if (!braced && isa<CallExpr>(from)) {
          copyObservingArrays({rootOf(vd, Root::object), {}}, nullptr, vd->getType(), s);
        }
      }
      if (vd->getType()->isPointerType()) assignPointer(vd, init, s);
      else if (!vd->getType()->isReferenceType() && containsUnique(vd->getType()))
        initFrom({rootOf(vd, Root::object), {}}, init, s);
    } else if (vd->getType()->isReferenceType() || types_.loanBearing(vd->getType())) {
      // A static local variable outlives the function: as a store.
      escape(vd->getType()->isReferenceType() ? places(init, s) : values(init, s), st, "stores");
    }
  }
  return;
}

// An assignment (stmt).
void LoanChecker::stmtAssign(const BinaryOperator* b, const Stmt* st, State& s) {
  std::vector<PlaceRef> target = places(b->getLHS(), s);
  for (const PlaceRef& r : target) changeParts(r.place, b->getLHS()->getType(), st, s);  // STN-129
  const Expr* lhs = strip(b->getLHS());
  const auto* dr = dyn_cast<DeclRefExpr>(lhs);
  const auto* vd = dr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
  bool origin = vd != nullptr && vd->hasLocalStorage() && !vd->getType()->isReferenceType();
  if (origin && b->getOpcode() == BO_Assign && vd->getType()->isPointerType()) assignPointer(vd, b->getRHS(), s);
  // An observing pointer field gets the value's null state.
  if (b->getOpcode() == BO_Assign && (observingMember(b->getLHS()) != nullptr || observingElement(b->getLHS())))
    assignObserving(b->getLHS(), b->getRHS(), s);
  // STN-172, STN-260: a struct of C assigned whole is a plain `=` (no
  // operator= to follow): what was known of the observing fields under
  // the place is gone, and a braced or compound-literal value gives them
  // what its elements give (one place only: of several, one is changed).
  if (b->getOpcode() == BO_Assign && !fd_.getASTContext().getLangOpts().CPlusPlus &&
      b->getLHS()->getType()->isRecordType()) {
    std::vector<Place> assigned = trackedPlaces(b->getLHS(), s);
    // STN-260: p[*] gets the states of the source's (a parameter's is
    // then required of the caller), or may be null: the place's own
    // entry no longer says what it holds (`r = r2; r.p[0]->n`).
    // A braced value or a compound literal gives them its elements'
    // states (listObserving).
    const Expr* rhs = b->getRHS()->IgnoreParenImpCasts();
    bool braced = isa<InitListExpr, CompoundLiteralExpr>(rhs);
    std::vector<Place> from = rhs->isGLValue() ? trackedPlaces(rhs, s) : std::vector<Place>{};
    std::vector<std::pair<Place, bool>> copied;
    for (const Place& p : assigned)
      if (!braced || assigned.size() != 1)
        for (auto& c : observingArrayCopy(p, assigned.size() == 1 && from.size() == 1 ? &from.front() : nullptr,
                                          b->getLHS()->getType(), s))
          copied.push_back(std::move(c));
    for (const Place& p : assigned) clearUnder(p, s);
    if (assigned.size() == 1) listObserving(assigned.front(), b->getRHS(), s);
    setObservingArrays(copied, s);
  }
  // `(c ? p : q) = v`: which one is changed is unknown, so a pointer that may
  // become null may be null afterwards (weak update).
  if (vd == nullptr && b->getOpcode() == BO_Assign && b->getLHS()->getType()->isPointerType())
    for (const VarDecl* w : assignedPointers(b->getLHS())) {
      std::vector<Place> assumed;
      Null null = pointerNull(b->getRHS(), s, &assumed);
      Place p{rootOf(w, Root::object), {}};
      if (null == Null::maybe) {
        s.full.erase(p);
        s.empty.insert(p);
        s.emptied.insert(p);
      }
      for (const Place& a : assumed) recordRequire(a, false);
    }
  if (origin && b->getOpcode() == BO_Assign && types_.loanBearing(vd->getType())) {
    growLocal(vd, values(b->getRHS(), s), st, s, true);
  } else if (b->getOpcode() == BO_Assign && types_.loanBearing(b->getLHS()->getType())) {
    std::vector<PlaceRef> rhs = values(b->getRHS(), s);
    if (!origin && !storeInLocal(target, rhs, st, s, b->getOpcode() == BO_Assign, b->getLHS()->getType())) {
      escape(rhs, st, "stores");
      if (!error_) storeOutside(target, rhs, st, s);
    }
  }
  return;
}

// A call (stmt).
// STN-268: whether t is a union of the program or a class with one in its
// fields (also in arrays and nested classes).
bool LoanChecker::holdsUnion(QualType t, unsigned depth) {
  if (depth > 8) return false;
  t = fd_.getASTContext().getBaseElementType(t.getNonReferenceType());
  const RecordDecl* rd = t->getAsRecordDecl();
  if (rd == nullptr || pork::library::systemDeclaration(*rd) || (rd = rd->getDefinition()) == nullptr) return false;
  if (rd->isUnion()) return true;
  return std::ranges::any_of(rd->fields(), [&](const FieldDecl* f) { return holdsUnion(f->getType(), depth + 1); });
}

void LoanChecker::stmtCall(const CallExpr* c, const Stmt* st, State& s) {
  // STN-210: emplace_back on a local vector of std::jthread starts a
  // thread (above), which copies its arguments as the constructor of a
  // std::jthread does ([thread.jthread.cons]): the vector keeps no
  // reference to them, and holds the thread's loans.
  if (const auto* mc = dyn_cast<CXXMemberCallExpr>(c); mc != nullptr && mc->getMethodDecl() != nullptr &&
                                                       mc->getMethodDecl()->getNameAsString() == "emplace_back")
    if (const auto* d = dyn_cast<DeclRefExpr>(mc->getImplicitObjectArgument()->IgnoreParenImpCasts()))
      if (threadVector(dyn_cast<VarDecl>(d->getDecl()))) return;
  // STN-192: the same for push_back(std::async(...)) on a local vector of
  // futures: the future moves in, and the vector holds its loans.
  if (const auto* mc = dyn_cast<CXXMemberCallExpr>(c); mc != nullptr && mc->getMethodDecl() != nullptr &&
                                                       mc->getNumArgs() == 1 &&
                                                       (mc->getMethodDecl()->getNameAsString() == "push_back" ||
                                                        mc->getMethodDecl()->getNameAsString() == "emplace_back") &&
                                                       asyncInit(mc->getArg(0)) != nullptr)
    if (const auto* d = dyn_cast<DeclRefExpr>(mc->getImplicitObjectArgument()->IgnoreParenImpCasts()))
      if (futureVector(dyn_cast<VarDecl>(d->getDecl()))) return;
  // STN-268: an assignment of a union of the program, or of an object that
  // holds one, makes the source's member active: it ends a borrowed
  // member's lifetime, however trivial the operator= is.
  if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(c);
      oc != nullptr && oc->getOperator() == OO_Equal && oc->getNumArgs() == 2 && holdsUnion(oc->getArg(0)->getType(), 0))
    change(places(oc->getArg(0), s), c, s);
  const FunctionDecl* fd = c->getDirectCallee();
  // The verified self guard skips every write in a direct x = x.
  // Keep normal alias checks for references and indirect operands.
  if (ownership_.reset() && isa<CXXOperatorCallExpr>(c) && c->getNumArgs() == 2) {
    const auto* m = dyn_cast_or_null<CXXMethodDecl>(fd);
    const auto* a = dyn_cast<DeclRefExpr>(c->getArg(0)->IgnoreParenImpCasts());
    const auto* b = dyn_cast<DeclRefExpr>(c->getArg(1)->IgnoreParenImpCasts());
    const auto* x = a ? dyn_cast<VarDecl>(a->getDecl()) : nullptr;
    if (m && m->isCopyAssignmentOperator() && x && x->isLocalVarDecl() &&
        !x->getType()->isReferenceType() && b && x == b->getDecl() && ctx_.ownership(*m).reset())
      return;
  }
  std::vector<Operand> ops = operands(c, fd);
  // STN-106: std::exchange(o.f, nullptr) in a move constructor. Ownership passes
  // over (owningInit); nullptr is no loan. The call writes only o.f.
  if (const auto* m = c->getNumArgs() == 2 ? dyn_cast<MemberExpr>(strip(c->getArg(0))) : nullptr;
      m != nullptr && types_.owningFields().sanctioned(m) && ops.size() == 2) {
    ops.pop_back();
    if (fd != nullptr && libraryRuleImpl(ctx_.lib, fd).exchanges && ownSummary(fd, c) == nullptr) exchangeResult(c, s);
    callEffects(c, fd, ops, s);
    return;
  }
  // STN-89: precondition (not empty), requirement in the summary, move between
  // unique_ptr, the state of the result.
  const LoanRule lrule = libraryRuleImpl(ctx_.lib, fd);
  const Summary* own = ownSummary(fd, c);
  // STN-57: a saved pointer can read the moved value even when its
  // address stays valid. For optional, also check loans of the payload.
  if (const Expr* arg = moveArg(c); checking_ && arg) {
    const auto* access = dyn_cast<CallExpr>(arg->IgnoreParenImpCasts());
    const auto* method = access ? dyn_cast_or_null<CXXMethodDecl>(access->getDirectCallee()) : nullptr;
    const bool optional = optionalOwner(arg->getType()) ||
        (method && library::inStdNamespace(*method->getParent()) && method->getParent()->getNameAsString() == "optional" &&
         (method->getOverloadedOperator() == OO_Star || method->getNameAsString() == "value"));
    std::string problem;
    const bool tracked = localcheck::trackedMovedOwner(arg->getType(), types_.owningFields(), problem);
    if (optional || !tracked) {
      const auto live = liveAt(c, s);
      for (const PlaceRef& source : places(arg, s)) {
        const Place& p = source.place;
        if (p.root.kind != Root::object) continue;
        for (const auto& [v, ids] : s) {
          if (!live.contains(v)) continue;
          // Keep the existing checks for self-loans and concurrent tasks.
          if (!optional && (v == rootVar(p) || futureLocal(v))) continue;
          const bool pointer = v->getType()->isPointerType();
          for (int id : ids) {
            const Place& loan = loans_[id].place;
            // Ordinary invalidation already handles loans into storage.
            if (!optional && invalidates(p, loan)) continue;
            if (!optional && loan.root == p.root && loan.path == p.path && loan.extra == p.extra &&
                vectorReader(v, arg->getType(), loans_[id].slot)) continue;
            // Direct arrow accesses and reference bindings may read
            // a sibling field without observing the moved field.
            if (!optional && (pointer || isa<DecompositionDecl>(v)) && loan.path.empty() && !loan.extra && !p.path.empty() && p.path.front() &&
                fieldVars_.contains(v) && !p.path.front()->getParent()->isUnion() &&
                v->getType()->getPointeeType()->getAsRecordDecl() == p.path.front()->getParent()) {
              auto it = fieldLiveAfter_.find(c);
              if (it != fieldLiveAfter_.end() && !it->second.contains({v, p.path.front()})) continue;
            }
            // STN-96: the moved place is assigned again before the
            // holder is used: it then reads the new value.
            if (!optional && !tracked && overlap(p, loan) && assignedBeforeUse(c, p, v, s)) continue;
            if ((tracked ? invalidates : overlap)(p, loan) && !deadSlot(v, id, c, s, live))
              return failChange(c, "moves '" + text(p) + "' while " + name(v) + " borrows '" +
                                       text(loan) + "' and is used later", v);
          }
        }
      }
    }
  }
  // `this Self&& self` (libstdc++'s std::indirect::operator*): argument 0
  // is the object, though operands() keeps it as parameter 0.
  bool explicitObject = isa_and_nonnull<CXXMethodDecl>(fd) && cast<CXXMethodDecl>(fd)->isExplicitObjectMemberFunction();
  if (lrule.nonEmpty && !ops.empty() && (ops.front().object || explicitObject) && !backKnownFull(ops.front().e, s))
    requireFull(trackedPlaces(ops.front().e, s), st, s);
  const auto* assign = dyn_cast<CXXOperatorCallExpr>(c);
  // An implicit copy or move assignment of a class with a
  // unique_ptr: as for the constructor the state is carried over field by field,
  // and the summary (counted under the requirement that the source is full) does not apply.
  const auto* amd = dyn_cast_or_null<CXXMethodDecl>(fd);
  const auto* transitions = types_.owningFields().transitions(amd);
  struct FieldUpdate {
    std::vector<Place> receiver, peer;
    std::optional<OwnerTransition::Slots> after;
  };
  std::vector<FieldUpdate> updates;
  bool releasedFull = false;
  if (transitions) for (const auto& transition : *transitions) {
    auto& [receiver, peer, after] = updates.emplace_back();
    // Snapshot both inputs before callEffects invalidates any loans.
    const Path field{transition.field};
    receiver = targetsFor(c, ops, 0, field, s);
    if (transition.hasPeer) peer = targetsFor(c, ops, 1, field, s);
    if (receiver.empty() || (transition.hasPeer && peer.empty()))
      return fail(c, "cannot resolve owner operands");
    const bool same = receiver.size() == 1 && receiver == peer && strong(receiver.front());
    auto full = [&](const std::vector<Place>& places) {
      // Absence of an empty marker for a parameter may be an entry
      // assumption. Do not silently export it as a guaranteed result.
      return std::ranges::all_of(places, [&](const Place& p) {
        return s.full.contains(p) || (!emptySlot(p.root) && !maybeEmpty(p, s));
      });
    };
    const bool selfFull = full(receiver), peerFull = full(peer);
    releasedFull = transition.releases && selfFull;
    for (bool x : {false, true}) {
      if (!x && selfFull) continue;
      for (bool y : {false, true}) {
        if (!same && transition.hasPeer && !y && peerFull) continue;
        const auto& row = same ? transition.same[x] : transition.distinct[x][y];
        if (after) after->join(row.normal);
        else after = row.normal;
        if (!transition.hasPeer || same) break;
      }
    }
    if (same) peer.clear();
  }
  bool transfer = !transitions && assign != nullptr && amd != nullptr &&
                  (amd->isCopyAssignmentOperator() || amd->isMoveAssignmentOperator()) &&
                  (!amd->isUserProvided() || slotTransfer(amd, types_.owningFields())) && !inStd(*amd) && assign->getNumArgs() == 2 &&
                  containsUnique(assign->getArg(0)->getType());
  if (assign != nullptr && (assign->getOperator() != OO_Equal || assign->getNumArgs() != 2 ||
                            !(isUniquePtr(assign->getArg(0)->getType()) || transfer)))
    assign = nullptr;
  // The source is saved before the call (which empties what it is moved from).
  const Expr* lhs = assign ? assign->getArg(0) : nullptr;
  const Expr* rhs = assign ? assign->getArg(1) : nullptr;
  std::optional<Place> source;
  // STN-260: C++'s trivial operator= of a struct of C that holds `const T
  // *p[N]` gives p[*] the source's states (worked out before the call, as
  // in C's `=`; set after its effects).
  std::vector<std::pair<Place, bool>> observingCopy;
  if (const auto* op = dyn_cast<CXXOperatorCallExpr>(c);
      op != nullptr && op->getOperator() == OO_Equal && op->getNumArgs() == 2 && amd != nullptr &&
      !amd->isUserProvided() && (amd->isCopyAssignmentOperator() || amd->isMoveAssignmentOperator()) &&
      holdsObservingArray(op->getArg(0)->getType())) {
    std::vector<Place> to = trackedPlaces(op->getArg(0), s);
    const Expr* from = op->getArg(1)->IgnoreParenImpCasts();
    std::vector<Place> src = from->isGLValue() ? trackedPlaces(from, s) : std::vector<Place>{};
    for (const Place& t : to)
      for (auto& p : observingArrayCopy(t, to.size() == 1 && src.size() == 1 ? &src.front() : nullptr,
                                        op->getArg(0)->getType(), s))
        observingCopy.push_back(std::move(p));
  }
  if (rhs && !rhs->isNullPointerConstant(fd_.getASTContext(), Expr::NPC_ValueDependentIsNotNull)) {
    source = Place{rootOf(c, Root::temporary), {}};
    initFrom(*source, rhs, s);
  }
  // [optional.assign]: x = u on an optional<unique_ptr<T>> (engagement not
  // tracked, STN-175) constructs or assigns the contained value from u:
  // x[*] gets u's state, saved here as the source above is.
  // A std move assignment from another such optional (`x =
  // std::optional<U>(...)`) gives x the source's states, x[*] included.
  std::optional<Place> intoOptional;
  bool wholeOptional = false;
  if (amd && !ops.empty() && ops.front().object && amd->getOverloadedOperator() == OO_Equal &&
      c->getNumArgs() == 2 && !tracksEngagement(ops.front().e->getType())) {
    const Expr* from = ownerIntoOptional(ops.front().e->getType(), c->getArg(1));
    if (from == nullptr && inStd(*amd) && amd->isMoveAssignmentOperator() &&
        !ownerOptionalValue(ops.front().e->getType()).isNull() &&
        fd_.getASTContext().hasSameUnqualifiedType(c->getArg(1)->getType().getNonReferenceType(),
                                                   ops.front().e->getType().getNonReferenceType())) {
      from = c->getArg(1);
      wholeOptional = true;
    }
    if (from != nullptr) {
      intoOptional = Place{rootOf(c->getArg(0), Root::temporary), {}};
      initFrom(*intoOptional, from, s);
    }
  }
  // release(): the pointer is null exactly when the source was empty; the state is saved
  // before the call (which empties the source) for the new owner (STN-90).
  if (std::optional<Place> key = releaseKey(c); key && ops.front().object) {
    if (transitions && transitions->size() == 1 && transitions->front().releases) {
      // The returned pointer carries the field's pre-call occupancy.
      if (releasedFull) setFull(*key, s);
      else setEmpty(*key, s);
    } else {
      std::vector<Place> from = trackedPlaces(ops.front().e, s);
      if (from.size() == 1) copyStates(*key, from.front(), ops.front().e->getType(), s);
      else setEmpty(*key, s);
    }
  }
  // reset(o.release()): the new owner inherits the source's state.
  std::optional<Place> handed;
  if (const auto* mc = dyn_cast<CXXMemberCallExpr>(c);
      mc != nullptr && mc->getNumArgs() == 1 && isUniquePtr(mc->getImplicitObjectArgument()->IgnoreParenImpCasts()->getType()))
    handed = releaseKey(mc->getArg(0));
  // swap: the states swap places ([unique.ptr.single.modifiers], [utility.swap]).
  std::vector<Place> swapped;
  std::vector<std::vector<Place>> swapTargets;
  if (lrule.swaps && ops.size() == 2) {
    for (unsigned k = 0; k < 2; ++k) {
      swapTargets.push_back(trackedPlaces(ops[k].e, s));
      Place key{rootOf(k == 0 ? static_cast<const Stmt*>(c) : c->getCallee(), Root::temporary), {}};
      if (swapTargets.back().size() == 1) copyStates(key, swapTargets.back().front(), ops[k].e->getType(), s);
      else setEmpty(key, s);
      swapped.push_back(key);
    }
  }
  // STN-141: exchange(p, v) with a pointer: p is null like v after the call.
  std::optional<Null> exchangedNull;
  std::vector<Place> exchangedAssumed;
  if (lrule.exchanges && own == nullptr && c->getNumArgs() == 2 && c->getArg(0)->getType()->isPointerType()) {
    exchangedNull = pointerNull(c->getArg(1)->IgnoreParenImpCasts(), s, &exchangedAssumed);
    // The result (p's old value) is counted after the effects: save it now.
    OldNull& old = exchangedOld_[c];
    old.assumed.clear();
    old.null = pointerNull(c->getArg(0)->IgnoreParenImpCasts(), s, &old.assumed);
  }
  if (lrule.exchanges && own == nullptr) exchangeResult(c, s);
  // STN-141, [utility.exchange]: exchange(obj, v) of an owner (a
  // std::unique_ptr, an optional of one, ...) moves obj's value out into
  // the result and then v into obj: the result has obj's old states, obj
  // v's, saved here before the call's effects as swap's are.
  std::vector<Place> exchangeTargets;
  std::optional<Place> exchangedIn, exchangedOut;
  if (lrule.exchanges && own == nullptr && c->getNumArgs() == 2 && !c->isGLValue() &&
      !c->getArg(0)->getType()->isPointerType() && containsUnique(c->getArg(0)->getType().getNonReferenceType())) {
    exchangeTargets = trackedPlaces(c->getArg(0), s);
    exchangedOut = Place{rootOf(c->getArg(0), Root::temporary), {}};
    clearUnder(*exchangedOut, s);
    if (exchangeTargets.size() == 1) copyStates(*exchangedOut, exchangeTargets.front(), c->getType(), s);
    else setEmpty(*exchangedOut, s);
    exchangedIn = Place{rootOf(c->getCallee(), Root::temporary), {}};
    initFrom(*exchangedIn, c->getArg(1), s);
  }
  // STN-260: a struct of C passed by value is a copy without a
  // constructor: its temporary gets the states of what it copies, a
  // local's or a compound literal's (`f((struct A){{&a, NULL}, 1})`), so
  // that the callee's requirements on its parts are checked against them.
  // In C++, an aggregate that is a struct of C and holds `const T *p[N]`
  // (STN-260) is copied by its trivial copy constructor, or initialised
  // in place from a braced list (`f(A{{&a, nullptr}, 1})`).
  for (const Expr* arg : c->arguments()) {
    const RecordDecl* rd = arg->getType()->getAsRecordDecl();
    if (rd == nullptr || arg->isGLValue()) continue;
    if (isa<CXXRecordDecl>(rd) && !holdsObservingArray(arg->getType())) continue;
    Place copy = tempPlace(arg);
    const Expr* from = arg->IgnoreParenImpCasts();
    if (const auto* fc = dyn_cast<CXXFunctionalCastExpr>(from)) from = fc->getSubExpr()->IgnoreParenImpCasts();
    if (const auto* ce = dyn_cast<CXXConstructExpr>(from);
        ce != nullptr && ce->getNumArgs() == 1 && ce->getConstructor()->isCopyOrMoveConstructor() &&
        ce->getConstructor()->isTrivial())
      from = ce->getArg(0)->IgnoreParenImpCasts();
    if (const auto* list = dyn_cast<InitListExpr>(from); list != nullptr && isa<CXXRecordDecl>(rd)) {
      clearUnder(copy, s);
      setEmpty(copy, s);
      listObserving(copy, list, s);
      continue;
    }
    if (const auto* cl = dyn_cast<CompoundLiteralExpr>(from)) {
      clearUnder(copy, s);
      listObserving(copy, cl, s);
    } else if (from->isGLValue()) {
      std::vector<Place> src = trackedPlaces(from, s);
      clearUnder(copy, s);
      if (src.size() == 1) {
        copyStates(copy, src.front(), from->getType(), s);
        copyObservingArrays(copy, &src.front(), from->getType(), s);
      } else {
        setEmpty(copy, s);
      }
    } else {
      // A call's result, or anything else: what it holds is not known.
      clearUnder(copy, s);
      setEmpty(copy, s);
    }
  }
  // Array transitions describe exits. Keep the independent entry
  // requirements inferred for direct exchange from a live source.
  if (!transfer && (!transitions || (own && amd->isMoveAssignmentOperator() &&
      transitions->size() == 1 && arrayLength(*transitions->front().field)))) {
    if (own) ownRequirements(c, fd, ops, *own, s);
    else unknownRequirements(c, fd, lrule, ops, s);
  }
  // Exempt only the proven holders from this call's invalidations.
  // Other loans and writes still pass through the usual call checks.
  auto moved = vectorSwapLoans(fd, ops, s);
  for (const auto& entry : moved) s.erase(entry.first);
  callEffects(c, fd, ops, s);
  for (const auto& [holder, id] : moved) s[holder] = {id};
  if (own && !transfer && !transitions) ownExit(c, fd, ops, *own, s);
  for (const auto& [receiver, peer, after] : updates) {
    auto update = [&](const std::vector<Place>& places, OwnerSlot result) {
      for (const Place& place : places) {
        if (result.canDereference()) {
          if (places.size() == 1) setFull(place, s);
        } else setEmpty(place, s);
      }
    };
    update(receiver, after->receiver);
    update(peer, after->peer);
  }
  if (transfer && amd->isMoveAssignmentOperator())
    for (const Place& p : trackedPlaces(rhs, s)) setEmpty(p, s);
  if (exchangedIn) {
    for (const Place& t : exchangeTargets) {
      if (exchangeTargets.size() == 1 && strong(t)) {
        clearUnder(t, s);
        copyStates(t, *exchangedIn, c->getArg(0)->getType().getNonReferenceType(), s);
      } else if (anyEmpty(*exchangedIn, s)) {
        setEmpty(t, s);
      }
    }
    clearUnder(*exchangedIn, s);
  }
  if (intoOptional) {
    auto targets = trackedPlaces(ops.front().e, s);
    for (const Place& t : targets) {
      Place inner = wholeOptional ? t : opened(t);
      if (targets.size() == 1 && strong(t)) {
        // The optional now holds exactly that value: what the call's
        // effects said of x (may be empty) is replaced.
        clearUnder(t, s);
        copyStates(inner, *intoOptional, c->getArg(1)->getType().getNonReferenceType(), s);
      } else if (anyEmpty(*intoOptional, s)) {
        setEmpty(inner, s);
      }
    }
    clearUnder(*intoOptional, s);
  }
  if (lhs) {
    std::vector<Place> target = trackedPlaces(lhs, s);
    for (const Place& t : target) {
      if (!source) setEmpty(t, s);
      else if (target.size() == 1) copyStates(t, *source, lhs->getType(), s);
      else if (anyEmpty(*source, s)) setEmpty(t, s);
    }
    if (source) clearUnder(*source, s);
  }
  setObservingArrays(observingCopy, s);
  for (std::size_t k = 0; k < swapped.size(); ++k) {
    const std::vector<Place>& to = swapTargets[1 - k];
    for (const Place& t : to) {
      if (to.size() == 1) copyStates(t, swapped[k], ops[1 - k].e->getType(), s);
      else if (anyEmpty(swapped[k], s)) setEmpty(t, s);
    }
    clearUnder(swapped[k], s);
  }
  if (handed) {
    for (const Place& t : trackedPlaces(ops.front().e, s)) {
      if (trackedPlaces(ops.front().e, s).size() == 1) copyStates(t, *handed, ops.front().e->getType(), s);
      else if (anyEmpty(*handed, s)) setEmpty(t, s);
    }
    clearUnder(*handed, s);
  }
  if (exchangedNull && *exchangedNull != Null::maybe) {
    std::vector<Place> to = trackedPlaces(c->getArg(0), s);
    if (to.size() == 1) setFull(to.front(), s);
    if (*exchangedNull == Null::assumed)
      for (const Place& a : exchangedAssumed) recordRequire(a, false);
  }
  // STN-175 tracks explicit engagement changes. General optional
  // value preconditions still belong to Silver (STN-198).
  if (lrule.exchanges && !own && c->getNumArgs() == 2 && tracksEngagement(c->getType())) {
    const auto* rhs = c->getArg(1)->getType()->getAsCXXRecordDecl();
    if (rhs && inStd(*rhs) && hasName(rhs, "nullopt_t"))
      for (const Place& p : trackedPlaces(c->getArg(0), s)) setEmpty(p, s);
  }
  if (amd && !ops.empty() && ops.front().object && tracksEngagement(ops.front().e->getType())) {
    auto targets = trackedPlaces(ops.front().e, s);
    auto op = amd->getOverloadedOperator();
    if (op == OO_Star || op == OO_Arrow) {
      for (const auto& p : targets)
        if (s.emptied.contains(p) || p.root.kind == Root::referent || p.root.kind == Root::self)
          requireFull({p}, c, s);
    } else if (hasName(amd, "reset")) {
      for (const auto& p : targets) setEmpty(p, s);
    } else if (hasName(amd, "emplace")) {
      // Construction can fail after destroying the old value.
      State edge = s;
      for (const auto& p : targets) setEmpty(p, edge);
      exceptionEdge(c, edge);
      if (targets.size() == 1) setFull(targets.front(), s);
    } else if (op == OO_Equal && c->getNumArgs() == 2) {
      // Scalar assignment can select move assignment through a
      // converting optional temporary. Its value constructor engages it.
      const Expr* value = strip(c->getArg(1));
      if (const auto* tmp = dyn_cast<MaterializeTemporaryExpr>(value)) value = strip(tmp->getSubExpr());
      const auto* ctor = dyn_cast<CXXConstructExpr>(value);
      const bool temporary = ctor && optionalOwner(ctor->getType());
      if (temporary && ctor->getNumArgs() == 1) value = ctor->getArg(0);
      QualType rhs = value->getType();
      const auto* rd = rhs->getAsCXXRecordDecl();
      if ((temporary && ctor->getNumArgs() == 0) || (rd && inStd(*rd) && hasName(rd, "nullopt_t"))) {
        for (const auto& p : targets) setEmpty(p, s);
      } else if (!optionalOwner(rhs) && targets.size() == 1) setFull(targets.front(), s);
    }
  }
  resultEmptiness(c, lrule, own, s);
  if (exchangedOut) {  // the result: obj's value from before the call
    Place result = tempPlace(c);
    clearUnder(result, s);
    copyStates(result, *exchangedOut, c->getType(), s);
    clearUnder(*exchangedOut, s);
  }
  // Assignment to a loan-bearing local variable: it = m.find(k). To
  // anything else (a field, `out.text = t`): as a built-in assignment, a
  // store that the model checks but does not follow (storeOutside).
  if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(c);
      oc != nullptr && oc->getOperator() == OO_Equal && oc->getNumArgs() == 2 &&
      types_.loanBearing(oc->getArg(0)->getType())) {
    const auto* dr = dyn_cast<DeclRefExpr>(strip(oc->getArg(0)));
    const auto* vd = dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
    // The same type: a copy or move, the target holds exactly what the right-hand side
    // holds. A converting assignment (`o = s` for a
    // std::optional<std::string_view>) builds the target from the right-hand side: the target may
    // borrow what the right-hand side denotes, and the old origin remains.
    const Expr* rhsExpr = oc->getArg(1);
    bool sameType = fd_.getASTContext().hasSameUnqualifiedType(
        oc->getArg(0)->getType().getNonReferenceType().getCanonicalType(),
        rhsExpr->getType().getNonReferenceType().getCanonicalType());
    // LC9 (review 2026-12-04): a custom operator= (also in a field
    // or element) may leave loan-bearing parts untouched: the target then keeps
    // its old loans, and the right-hand side's are added.
    std::set<const CXXRecordDecl*, SrcLess> seenAssign;
    bool replaces = sameType && memberwiseRunsNoUserCode(oc->getArg(0)->getType().getNonReferenceType(), seenAssign);
    std::vector<PlaceRef> rhs;
    if (types_.loanBearing(rhsExpr->getType()))
      rhs = rhsExpr->isGLValue() ? heldBy(rhsExpr, s) : values(rhsExpr, s);
    // STN-142: copiesIn (*bi = x) copies in the right-hand side, does not borrow it.
    // STN-199: `f = callable` for a std::function keeps a copy too.
    bool copiesIn = libraryRuleImpl(ctx_.lib, oc->getDirectCallee()).copiesIn ||
                    (oc->getDirectCallee() != nullptr && stdFunctionConversion(*oc->getDirectCallee()) != nullptr);
    if (!sameType && !copiesIn && !types_.loanBearing(rhsExpr->getType()) && rhsExpr->isGLValue())
      for (PlaceRef r : places(rhsExpr, s)) {
        r.place = opened(r.place);
        r.loan = -1;
        rhs.push_back(r);
      }
    if (vd != nullptr && vd->hasLocalStorage() && !vd->getType()->isReferenceType()) {
      growLocal(vd, rhs, st, s, replaces);
    } else if (std::vector<PlaceRef> target = places(oc->getArg(0), s);
               !storeInLocal(target, rhs, st, s, replaces && !copiesIn, oc->getArg(0)->getType())) {
      escape(rhs, st, "stores");
      if (!error_) storeOutside(target, rhs, st, s);
    }
  }
  return;
}

// A construction (stmt).
void LoanChecker::stmtConstruct(const CXXConstructExpr* c, State& s) {
  std::vector<Operand> ops;
  const CXXConstructorDecl* ctor = c->getConstructor();
  for (unsigned i = 0; i < c->getNumArgs(); ++i) {
    // STN-170: std::ostream_iterator<T>(std::cout, "sep"): the stream and
    // the literal are no place in the program's data (LocalCheck has
    // checked both).
    if (ostreamIteratorCtor(*ctor) &&
        (!standardStream(c->getArg(i)).empty() ||
         isa<StringLiteral>(c->getArg(i)->IgnoreParenImpCasts())))
      continue;
    // STN-187: argv[k] after main's guard on argc, copied by the
    // constructor: no place in the program's data.
    if (inArgvCopy(c->getArg(i))) continue;
    ops.push_back({c->getArg(i), paramType(ctor, i), false});
  }
  constructEmptiness(c, s);
  const Summary* own = ownSummary(ctor);
  // An implicit copy or move constructor: constructEmptiness has
  // carried the state over field by field. The summary is counted under
  // the requirement that the source's fields are not empty, so neither the requirement nor
  // the exit state applies (an empty unique_ptr may be moved); the source of
  // a move may be empty afterwards.
  bool transfer = ctor->isCopyOrMoveConstructor() && !ctor->isUserProvided() && !inStd(*ctor);
  if (own && c->getNumArgs() == 1 && slotTransfer(ctor, types_.owningFields())) {
    initFrom(tempPlace(c), c->getArg(0), s);
    transfer = true;
  }
  if (own != nullptr && !transfer) ownRequirements(c, ctor, ops, *own, s);
  // A move or implicit copy constructor only moves the state
  // (constructEmptiness): it dereferences nothing.
  else if (!transfer && !(ctor->isCopyOrMoveConstructor() && (inStd(*ctor) || !ctor->isUserProvided())))
    unknownRequirements(c, ctor, libraryRuleImpl(ctx_.lib, ctor), ops, s);
  callEffects(c, ctor, ops, s);
  if (own != nullptr && !transfer) ownExit(c, ctor, ops, *own, s);
  if (transfer && ctor->isMoveConstructor() && c->getNumArgs() >= 1)
    for (const Place& p : trackedPlaces(c->getArg(0), s)) setEmpty(p, s);
  return;
}

// A return (stmt).
void LoanChecker::stmtReturn(const ReturnStmt* r, const Stmt* st, State& s) {
  const Expr* v = r->getRetValue();
  if (v == nullptr) return;
  QualType rt = fd_.getReturnType();
  std::vector<PlaceRef> refs;
  if (rt->isReferenceType())
    refs = places(v, s);
  else if (types_.loanBearing(rt))
    refs = values(v, s);
  escape(refs, st, "returns");
  // STN-10, STN-11: a writable result (`T&`, `T*`, not const) gives the
  // caller write access: it may only come from what the function itself
  // may write, not from a loan it only reads through (`return u.get();`
  // with a `const std::unique_ptr<V>&`: its const is shallow). What a
  // parameter holds in its loans (`return v[0];` with a
  // `const std::vector<int*>&`) is not its own: whoever stored the
  // writable pointer there gave that access already.
  if (QualType pointee = rt->getPointeeType();
      !pointee.isNull() && (rt->isLValueReferenceType() || rt->isPointerType()) && !pointee.isConstQualified() &&
      // a stream or a port (polymorphic, never a value type; STN-170)
      !(pointee->getAsCXXRecordDecl() != nullptr && pointee->getAsCXXRecordDecl()->hasDefinition() &&
        pointee->getAsCXXRecordDecl()->isPolymorphic()))
    for (const PlaceRef& ref : refs)
      if (!ref.exclusive && !ref.place.root.held) {
        fail(st, "returns a writable " + std::string(rt->isPointerType() ? "pointer" : "reference") + " to '" +
                     text(ref.place) + "', which it may only read");
        break;
      }
  if (checking_) recordReturns(refs);
  if (!rt->isReferenceType() && containsUnique(rt) && valueMaybeEmpty(v, s)) record_.returnsMaybeEmpty = true;
  if (rt->isPointerType() && pointerNull(v, s) != Null::no) record_.returnsNonNull = false;
  return;
}

// A throw (stmt).
void LoanChecker::stmtThrow(const CXXThrowExpr* te, const Stmt* st, State& s) {
  const Expr* op = te->getSubExpr();
  if (op == nullptr) {
    if (!ownership_.owner()) fail(st, "rethrow");
    return;
  }
  for (;;) {  // T("...") is a construction: follow it
    op = op->IgnoreParens();
    if (const auto* x = dyn_cast<CXXFunctionalCastExpr>(op)) op = x->getSubExpr();
    else if (const auto* x = dyn_cast<CXXBindTemporaryExpr>(op)) op = x->getSubExpr();
    else if (const auto* x = dyn_cast<MaterializeTemporaryExpr>(op)) op = x->getSubExpr();
    else break;
  }
  // [std.exceptions]: a <stdexcept> object built from a string literal or
  // a std::string holds a copy of the message, no loan (LocalCheck allows
  // no other argument, STN-83).
  if (types_.loanBearing(op->getType()) && !stdExceptionFromMessage(op) && !ownExceptionWithoutLoans(op))
    for (const PlaceRef& r : values(op, s))
      if (r.place.root.kind != Root::staticStorage || r.place.root.decl != nullptr) {
        fail(st, "throws an object that borrows '" + text(r.place) + "'");
        return;
      }
  if (checking_ && !error_) unwinding(st, s);
  return;
}

// Nodes that only read or count: they create, move or change no
// loans. What they denote is followed when a handled node uses them.
bool LoanChecker::withoutLoanEffect(const Stmt* st) {
  if (const auto* u = dyn_cast<UnaryOperator>(st)) {
    switch (u->getOpcode()) {
      case UO_Deref: case UO_AddrOf: case UO_Plus: case UO_Minus: case UO_Not: case UO_LNot:
      case UO_Real: case UO_Imag: case UO_Extension:
        return true;
      default:
        return false;  // ++/-- are handled above, co_await etc. are unknown
    }
  }
  if (const auto* c = dyn_cast<ExplicitCastExpr>(st))
    return isa<CStyleCastExpr, CXXStaticCastExpr, CXXFunctionalCastExpr, CXXDynamicCastExpr>(c) &&
           c->getCastKind() != CK_BitCast && c->getCastKind() != CK_IntegralToPointer &&
           c->getCastKind() != CK_LValueBitCast;
  return isa<IntegerLiteral, FloatingLiteral, CharacterLiteral, StringLiteral, CXXBoolLiteralExpr,
             CXXNullPtrLiteralExpr, GNUNullExpr, SourceLocExpr, PredefinedExpr, DeclRefExpr, MemberExpr,
             CXXThisExpr, ParenExpr, ImplicitCastExpr, BinaryOperator, AbstractConditionalOperator,
             OpaqueValueExpr, ArraySubscriptExpr, MaterializeTemporaryExpr, CXXBindTemporaryExpr,
             ExprWithCleanups, CXXDefaultArgExpr, CXXDefaultInitExpr, InitListExpr, ImplicitValueInitExpr,
             CXXScalarValueInitExpr, LambdaExpr, CXXStdInitializerListExpr, UnaryExprOrTypeTraitExpr,
             SizeOfPackExpr, CXXNoexceptExpr, RequiresExpr, TypeTraitExpr, ConstantExpr, SubstNonTypeTemplateParmExpr, ArrayInitLoopExpr,
             CXXTypeidExpr,  // an object with static storage (places); LocalCheck allows only queries
             CXXInheritedCtorInitExpr,  // STN-217: LocalCheck allows only values that borrow nothing
             ArrayInitIndexExpr, CXXRewrittenBinaryOperator, CXXParenListInitExpr, NullStmt,
             CompoundLiteralExpr,  // STN-260: a struct of C, which holds no loan
             ShuffleVectorExpr, ConvertVectorExpr>(st) ||  // STN-269: vector values, which hold no loan
         (isa<AttributedStmt>(st) && isHintOnly(*llvm::cast<AttributedStmt>(st))) ||
         !assumptions(st).empty();  // STN-221: not evaluated; LocalCheck allows only a pure condition
}

// The source text of a temporary in a message (`: '1'`), when it is short and
// on one line; otherwise nothing.
std::string LoanChecker::temporaryText(const Place& p) const {
  const auto* e = dyn_cast_or_null<Expr>(p.root.stmt);
  if (e == nullptr) return "";
  CharSourceRange range = CharSourceRange::getTokenRange(sm_.getExpansionRange(e->getSourceRange()).getAsRange());
  StringRef text = Lexer::getSourceText(range, sm_, fd_.getASTContext().getLangOpts());
  if (text.empty() || text.size() > 40 || text.contains('\n')) return "";
  return ": '" + text.str() + "'";
}

// A loan is stored in something other than a local variable (a field, an element):
// the model cannot follow it. Loans of parameters and *this are allowed
// (they outlive the function), local ones not.
// The local variable `vd` also borrows `refs` (after a store in it). A
// temporary dies at the end of the full expression: if a loan of
// it is stored in a variable that is used later it dangles (STN-93).
void LoanChecker::growLocal(const VarDecl* vd, const std::vector<PlaceRef>& refs, const Stmt* at, State& s, bool replace) {
  std::set<int> more = bind(refs);
  if (replace) s[vd] = more;
  else s[vd].insert(more.begin(), more.end());
  if (!checking_ || error_ || !liveAt(at, s).contains(vd)) return;
  for (int id : more)
    if (loans_[id].place.root.kind == Root::temporary)
      return fail(at, name(vd) + " borrows a temporary that is destroyed at the end of the full-expression" +
                          temporaryText(loans_[id].place));
}

// STN-93: a store in a field of an own local variable (`c.text = t`):
// the variable also borrows what is stored (the origin grows). STN-159: if the store replaces
// the whole field (`whole`: built-in `=`, or copy/move of the same type)
// and the field is the object's only loan-bearing part, then the field's loans are all the loans
// the object holds: they are replaced (strong update).
bool LoanChecker::storeInLocal(const std::vector<PlaceRef>& target, const std::vector<PlaceRef>& refs, const Stmt* at,
                  State& s, bool whole, QualType assigned) {
  if (target.size() != 1) return false;
  const VarDecl* vd = localHolder(target.front().place);
  if (vd == nullptr || target.front().place.path.empty()) return false;
  // the loans are in the field that the store goes to (the fields up to the
  // first element).
  std::vector<const FieldDecl*> slot;
  for (const FieldDecl* f : target.front().place.path) {
    if (f == nullptr) break;
    slot.push_back(f);
  }
  std::vector<PlaceRef> tagged = refs;
  for (PlaceRef& r : tagged) r.slot = slot;
  growLocal(vd, tagged, at, s, whole && soleLoanPath(vd->getType(), target.front().place, assigned));
  return true;
}

// STN-159: the path from t is field by field (no elements, no shortening),
// ends in the type `assigned`, and at every level no other field or
// base is loan-bearing.
bool LoanChecker::soleLoanPath(QualType t, const Place& p, QualType assigned) {
  if (assigned.isNull() || p.extra != 0) return false;
  for (const FieldDecl* f : p.path) {
    if (f == nullptr || f->getType()->isReferenceType()) return false;
    const CXXRecordDecl* rd = t.getCanonicalType()->getAsCXXRecordDecl();
    if (rd == nullptr || !rd->hasDefinition() || rd->getDefinition() != f->getParent()) return false;
    rd = rd->getDefinition();
    if (rd->isUnion()) return false;
    for (const CXXBaseSpecifier& b : rd->bases())
      if (types_.loanBearing(b.getType())) return false;
    for (const FieldDecl* g : rd->fields())
      if (g != f && (types_.owning(g) ? types_.loanBearing(g->getType()->getPointeeType())
                                       : types_.loanBearing(g->getType())))
        return false;
    t = f->getType();
  }
  return fd_.getASTContext().hasSameUnqualifiedType(t.getCanonicalType(),
                                                    assigned.getNonReferenceType().getCanonicalType());
}

// The class of the object a root denotes: a parameter's, or *this's.
const CXXRecordDecl* LoanChecker::rootClass(const Root& r) const {
  QualType t;
  if (const auto* pv = dyn_cast_or_null<ParmVarDecl>(r.decl)) t = pv->getType().getNonReferenceType();
  else if (const auto* md = dyn_cast<CXXMethodDecl>(&fd_); md != nullptr && (r.kind == Root::self || r.decl == &fd_))
    t = fd_.getASTContext().getCanonicalTagType(md->getParent());
  const CXXRecordDecl* rd = t.isNull() ? nullptr : t->getAsCXXRecordDecl();
  return rd != nullptr && rd->hasDefinition() ? rd->getDefinition() : nullptr;
}

// A scalar of type t anywhere inside an object of class rd (fields, bases,
// arrays, nested classes), or something pork cannot see through.
bool LoanChecker::mayContainScalar(const CXXRecordDecl& rd, QualType t, int depth) {
  if (depth > 8 || rd.isUnion()) return true;
  for (const CXXBaseSpecifier& b : rd.bases()) {
    const CXXRecordDecl* bd = b.getType()->getAsCXXRecordDecl();
    if (bd == nullptr || !bd->hasDefinition() || mayContainScalar(*bd->getDefinition(), t, depth + 1)) return true;
  }
  for (const FieldDecl* f : rd.fields()) {
    QualType ft = f->getType().getCanonicalType();
    while (const ArrayType* at = ft->getAsArrayTypeUnsafe()) ft = at->getElementType().getCanonicalType();
    if (ft.getUnqualifiedType() == t) return true;
    if (const CXXRecordDecl* fr = ft->getAsCXXRecordDecl()) {
      if (!fr->hasDefinition() || mayContainScalar(*fr->getDefinition(), t, depth + 1)) return true;
    } else if (ft->isRecordType()) {
      return true;
    }
  }
  return false;
}

// what an object holds (`held`), when every loan field of its class
// points to scalars of types that no object of `target`'s class contains
// (a view's `const char* data_`, stored in a view, which has no char): the
// held objects are not the target object nor part of it, so storing them
// in it (a copy assignment `data_ = o.data_` with o possibly *this), or
// writing its fields, is no self-reference (STN-92). A std::span
// field points at its elements as a pointer does (`std::span<const int>`
// in a struct that holds no int).
bool LoanChecker::heldScalars(const Root& r, const Root& target) const {
  if (!r.held) return false;
  // What a std::vector holds are its elements (`v[i] = v[j]`).
  auto elements = [](const CXXRecordDecl* c) -> const CXXRecordDecl* {
    const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(c);
    if (spec == nullptr || spec->getSpecializedTemplate()->getQualifiedNameAsString() != "std::vector" ||
        spec->getTemplateArgs().size() < 1 || spec->getTemplateArgs()[0].getKind() != TemplateArgument::Type)
      return c;
    const CXXRecordDecl* e = spec->getTemplateArgs()[0].getAsType()->getAsCXXRecordDecl();
    return e != nullptr && e->hasDefinition() ? e->getDefinition() : nullptr;
  };
  const CXXRecordDecl* rd = elements(rootClass(r));
  const CXXRecordDecl* into = elements(rootClass(target));
  if (rd == nullptr || into == nullptr || rd->isUnion() || rd->getNumBases() != 0) return false;
  for (const FieldDecl* f : rd->fields()) {
    QualType ft = f->getType();
    if (ft->isReferenceType()) return false;
    if (const auto* span = dyn_cast_or_null<ClassTemplateSpecializationDecl>(
            ft.getCanonicalType()->getAsCXXRecordDecl());
        span != nullptr && span->getSpecializedTemplate()->getQualifiedNameAsString() == "std::span") {
      const TemplateArgumentList& args = span->getTemplateArgs();
      if (args.size() < 1 || args[0].getKind() != TemplateArgument::Type) return false;
      QualType et = args[0].getAsType();
      if (!et->isScalarType() || et->isPointerType() || et->isMemberPointerType()) return false;
      if (mayContainScalar(*into, et.getCanonicalType().getUnqualifiedType())) return false;
      continue;
    }
    if (ft->isPointerType()) {
      QualType pt = ft->getPointeeType();
      if (!pt->isScalarType() || pt->isPointerType() || pt->isMemberPointerType()) return false;
      if (mayContainScalar(*into, pt.getCanonicalType().getUnqualifiedType())) return false;
      continue;
    }
    if (!ft->isScalarType() || ft->isMemberPointerType()) return false;
  }
  return true;
}

// STN-193: `changed` is the object outside the function (a reference
// parameter or *this) whose loan fields hold `loan` (what it holds), and
// its class has only scalar fields and std::span / std::basic_string_view
// fields, also in nested classes and arrays. Such an object owns no storage,
// so writing it, or a field of it, frees nothing: a view taken from one of
// its views still points at the same elements.
bool LoanChecker::holderOfViews(const Root& changed, const Root& loan) const {
  if (!loan.held || loan.decl == nullptr || changed.held) return false;
  bool same = loan.decl == &fd_ ? changed.kind == Root::self
                                : changed.kind == Root::referent && changed.decl == loan.decl &&
                                      isa<ParmVarDecl>(changed.decl);
  const CXXRecordDecl* rd = same ? rootClass(changed) : nullptr;
  return rd != nullptr && viewsOnly(*rd);
}

bool LoanChecker::viewsOnly(const CXXRecordDecl& rd, int depth) const {
  if (depth > 8 || rd.isUnion() || rd.isLambda() || rd.getNumBases() != 0 || rd.isPolymorphic()) return false;
  for (const FieldDecl* f : rd.fields()) {
    QualType ft = f->getType().getCanonicalType();
    while (const ArrayType* at = ft->getAsArrayTypeUnsafe()) ft = at->getElementType().getCanonicalType();
    if (ft->isReferenceType() || ft->isMemberPointerType()) return false;
    if (ft->isPointerType()) {
      if (types_.owning(f)) return false;  // STN-106
      continue;
    }
    if (ft->isScalarType()) continue;
    const CXXRecordDecl* fr = ft->getAsCXXRecordDecl();
    if (fr == nullptr) return false;
    if (const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(fr)) {
      std::string n = spec->getSpecializedTemplate()->getQualifiedNameAsString();
      if (n == "std::span" || n == "std::basic_string_view") continue;
    }
    if (!fr->hasDefinition() || !viewsOnly(*fr->getDefinition(), depth + 1)) return false;
  }
  return true;
}

// STN-92: a loan of an object's own storage stored in that object, or in one
// that may be it. A copy of the object would borrow the original, and moving
// or changing the object invalidates the loan. Fails and returns true then.
bool LoanChecker::selfReference(const std::vector<PlaceRef>& target, const PlaceRef& r, const Stmt* at,
                                bool initializing) {
  for (const PlaceRef& t : target)
    if ((t.place.root == r.place.root || (!initializing && mayAlias(t.place.root, r.place.root, false))) &&
        !heldScalars(r.place.root, t.place.root)) {
      fail(at, "stores a loan of '" + text(r.place) + "' in '" + text(t.place) +
                   "', which may be the same object (a copy would borrow the original)");
      return true;
    }
  return false;
}

// `initializing`: a member initializer. The object does not exist before the
// constructor, so only loans rooted in *this can be self-reference.
void LoanChecker::storeOutside(const std::vector<PlaceRef>& target, const std::vector<PlaceRef>& refs, const Stmt* at,
                  State& s, bool initializing) {
  // The saved loan is part of the summary (STN-93).
  if (checking_ && !refs.empty()) recordStores(target, refs);
  std::string to = target.empty() ? std::string("?") : text(target.front().place);
  for (const PlaceRef& r : refs) {
    if (r.place.root.kind != Root::referent && r.place.root.kind != Root::self &&
        r.place.root.kind != Root::staticStorage)
      return fail(at, "stores a loan of '" + text(r.place) + "' in '" + to + "'");
    if (selfReference(target, r, at, initializing)) return;
  }
  // STN-92: the loan outlives the function; a later change of what is borrowed is rejected.
  for (int id : bind(refs)) s.heldOutside[id] = target.empty() ? Place{} : target.front().place;
}

void LoanChecker::initializer(const CXXCtorInitializer& init, State& s) {
  const FieldDecl* f = init.getMember();
  // STN-93: a base or delegating initializer stores in *this what the
  // object it builds holds (`Derived(const Names& h) : Base(h.s)`), so that
  // the summary's stores cover every loan the constructor gives the object.
  if (f == nullptr && init.getInit() != nullptr && (init.isBaseInitializer() || init.isDelegatingInitializer())) {
    const Expr* e = init.getInit()->IgnoreParenImpCasts();
    if (const auto* w = dyn_cast<ExprWithCleanups>(e)) e = w->getSubExpr()->IgnoreParenImpCasts();
    // As for a field: only a part of a type that bears loans holds any
    // (not a std::runtime_error built from a string).
    if (!types_.loanBearing(e->getType())) return;
    std::vector<PlaceRef> refs;
    if (const auto* ce = dyn_cast<CXXConstructExpr>(e)) refs = constructResult(ce, s);
    else refs = values(e, s);
    escape(refs, init.getInit(), "stores");
    if (!error_ && !refs.empty()) {
      PlaceRef target;
      target.place = Place{rootOf(&fd_, Root::self), {}};
      storeOutside({target}, refs, init.getInit(), s, true);
    }
    return;
  }
  if (f == nullptr || init.getInit() == nullptr) return;
  if (types_.owning(f)) return owningInit(*f, init.getInit(), s);
  std::vector<PlaceRef> refs;
  if (f->getType()->isReferenceType())
    refs = places(init.getInit(), s);
  else if (types_.loanBearing(f->getType()))
    refs = values(init.getInit(), s);
  escape(refs, init.getInit(), "stores");
  // LC7 (review 2026-12-04): the loan lives in *this.f after the constructor,
  // as with assignment in the body (STN-92: self-reference, later change).
  if (!error_ && !refs.empty()) {
    PlaceRef target;
    target.place = Place{rootOf(&fd_, Root::self), {f}};
    storeOutside({target}, refs, init.getInit(), s, true);
  }
  // STN-89: the field gets its state from the initializer. The construction or
  // list in it has already been visited as a statement in the CFG (before the initializer),
  // with the call's effects: building it again here would see the source of
  // a move as already emptied.
  if (!f->getType()->isReferenceType() && containsUnique(f->getType()))
    initFrom({rootOf(&fd_, Root::self), {f}}, init.getInit(), s);
  if (observingField(f) != nullptr) {
    Place p{rootOf(&fd_, Root::self), {f}};
    if (pointerNull(init.getInit(), s) == Null::no) setFull(p, s);
    else setEmpty(p, s);
  }
}

// STN-106: an owning field takes its object (new: not null), becomes null, or
// takes over o.f in a move constructor (std::exchange(o.f, nullptr): o.f becomes
// null). No loans are stored: what is owned moves along.
// STN-141: the result of exchange(obj, v) carries obj's state from before the
// call (empty/full), like swap: obj is changed by the call, the temporary is not. Not
// known full (a parameter): a requirement at entry.
void LoanChecker::exchangeResult(const CallExpr* c, State& s) {
  // Arithmetic values (including zero lengths) have no empty owner state.
  if (c->getNumArgs() != 2 || c->isGLValue() || c->getType()->isArithmeticType()) return;
  std::vector<Place> from = trackedPlaces(c->getArg(0), s);
  Place t = tempPlace(c);
  clearUnder(t, s);
  if (from.size() != 1 || maybeEmpty(from.front(), s)) return setEmpty(t, s);
  if (!s.full.contains(from.front())) {
    // Exchanging an optional does not inspect its value. Preserve an
    // unknown engagement on the result instead of demanding a full input.
    if (tracksEngagement(c->getType())) return setEmpty(t, s);
    // The caller of a pure owner move transfers the actual slot state.
    // The exchange itself never dereferences a possibly empty source.
    const auto* m = dyn_cast<CXXMethodDecl>(&fd_);
    auto& owners = types_.owningFields();
    const auto* effects = m && m->isMoveAssignmentOperator() ? owners.transitions(m) : nullptr;
    const bool arrayTransfer = effects && effects->size() == 1 && arrayAllowsEmptyTransfer(*effects->front().field);
    if ((arrayTransfer || slotTransfer(m, owners)) && owning_detail::literalExchange(c) &&
        owners.sanctioned(c->getArg(0)->IgnoreParenImpCasts()))
      return setEmpty(t, s);
    recordRequire(from.front(), false);
  }
  setFull(t, s);
}

void LoanChecker::owningInit(const FieldDecl& f, const Expr* init, State& s) {
  Place dst{rootOf(&fd_, Root::self), {&f}};
  const Expr* c = init->IgnoreParenImpCasts();
  if (const auto* w = dyn_cast<ExprWithCleanups>(c)) c = w->getSubExpr()->IgnoreParenImpCasts();
  clearUnder(dst, s);
  if (isa<CXXNewExpr>(c)) return setFull(dst, s);
  if (const auto* call = dyn_cast<CallExpr>(c); call != nullptr && call->getNumArgs() == 2) {
    // STN-141: std::exchange has already emptied the source; the result's temporary
    // carries the source's state from before the call.
    if (const FunctionDecl* callee = call->getDirectCallee();
        callee != nullptr && libraryRuleImpl(ctx_.lib, callee).exchanges && ownSummary(callee) == nullptr) {
      Place t = tempPlace(call);
      bool full = !maybeEmpty(t, s);
      copyStates(dst, t, f.getType(), s);
      if (full) setFull(dst, s);
      return clearUnder(t, s);
    }
    std::vector<Place> from = trackedPlaces(call->getArg(0), s);
    if (from.size() == 1) {
      // The field itself is the place (no tracked fields under a pointer): full
      // if the source cannot be empty.
      bool full = !maybeEmpty(from.front(), s);
      copyStates(dst, from.front(), f.getType(), s);
      if (full) setFull(dst, s);
      clearUnder(from.front(), s);
      return setEmpty(from.front(), s);
    }
  }
  // `f(o.f)` with `o.f = nullptr;` first in the body (STN-106): the field
  // takes over o.f's state, and o.f is empty (nothing reaches o.f between the steps).
  if (types_.owningFields().sanctioned(c)) {
    std::vector<Place> from = trackedPlaces(c, s);
    if (from.size() == 1) {
      bool full = !maybeEmpty(from.front(), s);
      copyStates(dst, from.front(), f.getType(), s);
      if (full) setFull(dst, s);
      clearUnder(from.front(), s);
      return setEmpty(from.front(), s);
    }
  }
  setEmpty(dst, s);
}

bool LoanChecker::selfLockPart(const Stmt* st) {
  if (selfLock_.empty()) {
    selfLock_.insert(nullptr);  // computed
    std::vector<const Stmt*> todo;
    for (const auto& [guard, stmt] : guards_) todo.push_back(stmt);
    if (!todo.empty()) {
      while (!todo.empty()) {
        const Stmt* t = todo.back();
        todo.pop_back();
        if (t == nullptr || !selfLock_.insert(t).second) continue;
        for (const Stmt* c : t->children()) todo.push_back(c);
        if (const auto* ds = dyn_cast<DeclStmt>(t))
          for (const Decl* d : ds->decls())
            if (const auto* vd = dyn_cast<VarDecl>(d); vd != nullptr && vd->getInit() != nullptr)
              todo.push_back(vd->getInit());
      }
    }
  }
  return st != nullptr && selfLock_.contains(st);
}

void LoanChecker::block(const CFGBlock& b, State& s) {
  const Stmt* last = nullptr;
  for (const CFGElement& e : b) {
    if (auto cs = e.getAs<CFGStmt>(); cs && selfLockPart(cs->getStmt())) continue;  // STN-238
    if (auto cs = e.getAs<CFGStmt>()) {
      // STN-130: into an assert in the middle of the block, and out of it at the
      // outermost expression (the one that contains __assert_fail).
      std::optional<unsigned> k = assertKey(cs->getStmt()->getBeginLoc());
      if (k && last != nullptr && assertKey(last->getBeginLoc()) != k)
        assertEntry_[*k] = AssertEntry{s.full, s.empty, s.nonEmpty, s.mayBeEnd};
      changed_.clear();
      exceptionEdge(cs->getStmt(), s);
      stmt(cs->getStmt(), s);
      afterStmt(cs->getStmt(), s);
      temporariesEnd(cs->getStmt(), s);
      exceptionEdge(cs->getStmt(), s);
      if (k && detail::findAssertFail(cs->getStmt()) != nullptr) leaveAssert(s, *k);
      last = cs->getStmt();
    } else if (auto ci = e.getAs<CFGInitializer>()) {
      initializer(*ci->getInitializer(), s);
    } else if (auto le = e.getAs<CFGLifetimeEnds>()) {
      const VarDecl* vd = le->getVarDecl();
      if (vd == nullptr) continue;
      destructorEffects(*vd, s);
      if (checking_ && !error_) {
        std::set<const VarDecl*, SrcLess> live = last ? liveAt(last, s) : std::set<const VarDecl*, SrcLess>{};
        // STN-57: in a block of only ends of lifetimes, what lives where it
        // ends; else (a statement follows) everything.
        bool onlyEnds = std::ranges::none_of(b, [](const CFGElement& x) { return x.getAs<CFGStmt>().has_value(); });
        if (last == nullptr && onlyEnds) live = liveAtEndOf(b, s);
        else if (last == nullptr)
          for (const auto& [v, ids] : s) live.insert(v);
        lifetimeEnds(*vd, le->getTriggerStmt(), live, last, s);
      }
      s.erase(vd);
    }
  }
}

// A destructor that runs program code (its own body, or one of a base, a
// field or a standard container's element), or nullptr. A destructor of
// the standard library itself only frees what the object owns.
const CXXDestructorDecl* LoanChecker::userDestructor(QualType t, std::set<const CXXRecordDecl*>& seen) const {
  t = t.getNonReferenceType();
  while (const ArrayType* at = t->getAsArrayTypeUnsafe()) t = at->getElementType();
  const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
  if (rd == nullptr || !rd->hasDefinition()) return nullptr;
  rd = rd->getDefinition();
  if (!seen.insert(rd).second) return nullptr;
  const CXXDestructorDecl* dtor = rd->getDestructor();
  if (dtor == nullptr || dtor->isTrivial()) return nullptr;
  auto found = [&](QualType sub) { return userDestructor(sub, seen) != nullptr; };
  if (pork::library::systemDeclaration(*dtor)) {
    if (const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(rd))
      for (const TemplateArgument& a : spec->getTemplateArgs().asArray()) {
        if (a.getKind() == TemplateArgument::Type && found(a.getAsType())) return dtor;
        if (a.getKind() == TemplateArgument::Pack)
          for (const TemplateArgument& p : a.pack_elements())
            if (p.getKind() == TemplateArgument::Type && found(p.getAsType())) return dtor;
      }
    return nullptr;
  }
  if (!dtor->isDefaulted()) return dtor;
  for (const CXXBaseSpecifier& b : rd->bases())
    if (found(b.getType())) return dtor;
  for (const CXXBaseSpecifier& b : rd->vbases())
    if (found(b.getType())) return dtor;
  for (const FieldDecl* f : rd->fields())
    if (found(f->getType())) return dtor;
  return nullptr;
}

// Can an object of type t write through what it holds: a reference or a
// pointer to non-const in it (in its own classes), or a standard type that
// carries loans (a std::span<int>, a container of such objects; cautious)?
bool LoanChecker::writesThroughHeld(QualType t, std::set<const CXXRecordDecl*>& seen) const {
  t = t.getCanonicalType();
  while (const ArrayType* at = t->getAsArrayTypeUnsafe()) t = at->getElementType().getCanonicalType();
  if (t->isReferenceType() || t->isPointerType()) return !t->getPointeeType().isConstQualified();
  const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
  if (rd == nullptr || !rd->hasDefinition()) return false;
  rd = rd->getDefinition();
  if (pork::library::systemDeclaration(*rd)) return types_.loanBearing(t);
  if (!seen.insert(rd).second) return false;
  for (const CXXBaseSpecifier& b : rd->bases())
    if (writesThroughHeld(b.getType(), seen)) return true;
  for (const FieldDecl* f : rd->fields())
    if (writesThroughHeld(f->getType(), seen)) return true;
  return false;
}

// STN-172, STN-17: a local whose destructor runs program code is the
// operand of a call of that destructor where its lifetime ends: the
// destructor may write what the object borrows (`~W() { c.r = nullptr; }`
// with a member `Chain& c`), so what was known there is forgotten as
// after any such call. Also a reference that extends a temporary's life.
void LoanChecker::destructorEffects(const VarDecl& vd, State& s) {
  // The temporaries whose life the declaration extends (`const X& w =
  // X{x};`, also inside the initializer: a range-for's range in C++23).
  std::function<void(const Stmt*, bool)> walk = [&](const Stmt* x, bool extended) {
    if (x == nullptr || isa<LambdaExpr>(x)) return;
    if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(x)) extended = m->getExtendingDecl() == &vd;
    if (const auto* b = dyn_cast<CXXBindTemporaryExpr>(x); b != nullptr && extended) destroy(b, s);
    for (const Stmt* c : x->children()) walk(c, extended);
  };
  walk(vd.getInit(), false);
  QualType t = vd.getType();
  if (t->isReferenceType()) return;
  ASTContext& ctx = fd_.getASTContext();
  auto* object = DeclRefExpr::Create(ctx, NestedNameSpecifierLoc(), SourceLocation(), const_cast<VarDecl*>(&vd), false,
                                     vd.getLocation(), t, VK_LValue);
  destroy(object, s);
}

// STN-172, STN-17: the temporaries of a full-expression are destroyed at
// its end (`X{x};`, `f(X{x})`), unless a reference extends their life (as
// a local, above). `st` ends one when it is the expression of an
// ExprWithCleanups (the CFG has no element for that node itself).
void LoanChecker::temporariesEnd(const Stmt* st, State& s) {
  const auto* e = dyn_cast<Expr>(st);
  if (e == nullptr) return;
  // Parentheses have no element of their own: the last element of the
  // full-expression is the first node under them.
  const FullExpr* full = nullptr;
  const Stmt* at = e;
  for (bool up = true; up && full == nullptr;) {
    up = false;
    for (const DynTypedNode& p : fd_.getASTContext().getParents(*at)) {
      if (const auto* f = p.get<ExprWithCleanups>()) full = f;
      else if (const auto* paren = p.get<ParenExpr>()) at = paren, up = true;
    }
  }
  if (full == nullptr) return;
  std::vector<const CXXBindTemporaryExpr*> bound;
  std::function<void(const Stmt*, bool)> walk = [&](const Stmt* x, bool extended) {
    if (x == nullptr || isa<LambdaExpr>(x)) return;
    if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(x)) extended = extended || m->getExtendingDecl() != nullptr;
    if (const auto* b = dyn_cast<CXXBindTemporaryExpr>(x); b != nullptr && !extended) bound.push_back(b);
    for (const Stmt* c : x->children()) walk(c, extended);
  };
  walk(full->getSubExpr(), false);
  for (const CXXBindTemporaryExpr* b : bound) destroy(b, s);
}

// The destructor of `object` (a local or a temporary) runs.
void LoanChecker::destroy(const Expr* object, State& s) {
  QualType t = object->getType().getNonReferenceType();
  std::set<const CXXRecordDecl*> seen;
  const CXXDestructorDecl* dtor = userDestructor(t, seen);
  if (dtor == nullptr) return;
  std::vector<PlaceRef> borrowed = object->isGLValue() ? heldBy(object, s) : values(object, s);
  std::set<const CXXRecordDecl*> classes;
  if (!writesThroughHeld(t, classes)) return;
  auto forget = [&](Place p) {
    widen(p);
    auto under = [&](const Place& f) { return covers(p, f) || overlap(p, f); };
    std::erase_if(s.full, under);
    std::erase_if(s.nonEmpty, under);
    std::erase_if(s.backFull, under);
    std::erase_if(s.elementsFull, under);
    std::erase_if(s.atEnd, under);
    std::erase_if(s.holds, [&](const auto& h) { return under(h.first); });
    s.empty.insert(p);
    s.emptied.insert(p);
  };
  // STN-172: when the summaries of all the destructors the death runs are
  // known, it changes what they say they write through the references the
  // object holds (`~W() { s.n = s.n + 1; }` writes s.n, not s.p).
  if (std::vector<const Summary*> sums = destructorSummaries(t); !sums.empty()) {
    // A place behind a reference field of the class is that place in each
    // object the dying one borrows (as contextAtCaller maps it at a call);
    // any other place is changed as it is.
    auto written = [&](const Place& m) {
      const auto* f = dyn_cast_or_null<FieldDecl>(m.root.decl);
      if (m.root.kind != Root::referent || m.root.held || f == nullptr || !f->getType()->isLValueReferenceType())
        return forget(m);
      for (const PlaceRef& r : borrowed) {
        if (!r.exclusive) continue;
        Place p = r.place;
        for (unsigned i = 0; i < p.extra; ++i) p.path.push_back(nullptr);
        p.extra = 0;
        p.path.insert(p.path.end(), m.path.begin(), m.path.end());
        p.extra = m.extra;
        forget(p);
      }
      forget(m);
    };
    for (const Summary* own : sums) {
      for (const Place& m : own->absoluteWrites) written(m);
      for (const Place& m : own->exitEmptyAbs) written(m);
      // Through a pointer-like field ([*] first, as callEffects maps it):
      // that place in each object the dying one borrows.
      for (const auto& [slot, path] : own->heldWrites)
        for (const PlaceRef& r : borrowed) {
          if (!r.exclusive) continue;
          Place p = r.place;
          if (!path.empty()) p.path.insert(p.path.end(), path.begin() + 1, path.end());
          forget(p);
        }
    }
    return;
  }
  // Otherwise what the destructor may write: everything under what the
  // object borrows exclusively may be empty or null afterwards.
  for (const PlaceRef& r : borrowed)
    if (r.exclusive) forget(r.place);
}

// The summaries of every destructor of program code that the death of a t
// runs: its own class's, those of its bases and fields, and of the
// elements of a standard type it holds (userDestructor's walk), when each
// is known and says all it changes outside its object in its absolute
// writes and its writes through what the object holds: no shared objects,
// no stored loans, no virtual base. Else empty.
std::vector<const Summary*> LoanChecker::destructorSummaries(QualType t) {
  std::vector<const Summary*> out;
  std::set<const CXXRecordDecl*> seen;
  bool ok = true;
  std::function<void(QualType)> walk = [&](QualType u) {
    if (!ok) return;
    u = u.getNonReferenceType();
    while (const ArrayType* at = u->getAsArrayTypeUnsafe()) u = at->getElementType();
    if (u->isReferenceType() || u->isPointerType()) return;
    const CXXRecordDecl* rd = u->getAsCXXRecordDecl();
    if (rd == nullptr || !rd->hasDefinition()) return;
    rd = rd->getDefinition();
    if (!seen.insert(rd).second) return;
    const CXXDestructorDecl* dtor = rd->getDestructor();
    if (dtor == nullptr || dtor->isTrivial()) return;
    if (pork::library::systemDeclaration(*dtor)) {
      if (const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(rd))
        for (const TemplateArgument& a : spec->getTemplateArgs().asArray()) {
          if (a.getKind() == TemplateArgument::Type) walk(a.getAsType());
          if (a.getKind() == TemplateArgument::Pack)
            for (const TemplateArgument& q : a.pack_elements())
              if (q.getKind() == TemplateArgument::Type) walk(q.getAsType());
        }
      return;
    }
    if (rd->getNumVBases() != 0) {
      ok = false;
      return;
    }
    if (dtor->isUserProvided()) {
      const Summary* own = ownSummary(dtor);
      if (own == nullptr || !own->known || !own->sharedWrites.empty() || !own->stores.empty() ||
          own->exitOutsideEmpty || own->throwOutsideEmpty) {
        ok = false;
        return;
      }
      out.push_back(own);
    } else if (!dtor->isDefaulted()) {
      ok = false;
      return;
    }
    for (const CXXBaseSpecifier& b : rd->bases()) walk(b.getType());
    for (const FieldDecl* f : rd->fields()) walk(f->getType());
  };
  walk(t);
  if (!ok) out.clear();
  return out;
}

// vd goes out of scope at `trigger`: nothing that lives (`live`) may borrow it.
// `last`: the statement before (for fields not used after it), or nullptr.
void LoanChecker::lifetimeEnds(const VarDecl& vd, const Stmt* trigger, const std::set<const VarDecl*, SrcLess>& live, const Stmt* last,
                  const State& s) {
  // The protected state stops being available at guard destruction.
  // leaveTry calls this same check for loans live in a handler.
  if (guards_.contains(&vd)) {
    auto fromReceiver = [&](int id) { return loans_[id].place.root.kind == Root::self; };
    for (const auto& [id, target] : s.heldOutside)
      if (fromReceiver(id)) fail(nullptr, "receiver loan stored outside the lock");
    // A reference capture observes the current binding, not the loans
    // stored in the closure at construction. Follow nested live closures
    // on normal block exits and on the edge to a handler.
    auto reachable = live;
    std::vector<const VarDecl*> todo(live.begin(), live.end());
    while (!todo.empty()) {
      const auto* v = todo.back();
      todo.pop_back();
      const auto* rd = v->getType().getNonReferenceType()->getAsCXXRecordDecl();
      if (rd && rd->isLambda()) {
        for (const auto& capture : rd->captures()) {
          if (!capture.capturesVariable()) continue;
          const auto* ref = dyn_cast<VarDecl>(capture.getCapturedVar());
          if (!ref) continue;
          // Copying a closure copies its references. Copying an ordinary
          // view, in contrast, does not see later rebindings of that view.
          const auto* nested = ref->getType().getNonReferenceType()->getAsCXXRecordDecl();
          if ((capture.getCaptureKind() == LCK_ByRef || (nested && nested->isLambda())) &&
              reachable.insert(ref).second) todo.push_back(ref);
        }
      }
      if (v->getType()->isReferenceType() && v->hasInit()) {
        // An init-capture has no local declaration in the enclosing CFG.
        for (const auto& ref : places(v->getInit(), s))
          if (const auto* root = rootVar(ref.place); root && reachable.insert(root).second)
            todo.push_back(root);
      }
      if (const auto it = s.find(v); it != s.end())
        for (int id : it->second) {
          if (const auto* root = rootVar(loans_[id].place); root && reachable.insert(root).second)
            todo.push_back(root);
          if (fromReceiver(id) && (!live.contains(v) || !deadSlot(v, id, last, s, live)))
            fail(nullptr, name(v) + " borrows from the receiver after unlocking");
        }
    }
  }
  Place dead{rootOf(&vd, Root::object), {}};
  // Temporaries whose lifetime vd extends die with vd (a reference
  // bound to a temporary, the range-for's __range).
  std::vector<Place> deadTemporaries = extendedTemporaries(vd);
  for (const VarDecl* v : live) {
    if (v == &vd) continue;
    if (auto st = s.find(v); st != s.end())
      for (int id : st->second) {
        if (ends(dead, loans_[id].place) && !deadSlot(v, id, last, s, live))
          fail(nullptr, name(v) + " borrows '" + text(loans_[id].place) + "', which goes out of scope" +
                            scopeEndUse(v, trigger, " while "));
        // The range-for's own __begin/__end die with __range.
        for (const Place& t : deadTemporaries)
          if (!(v->isImplicit() && vd.isImplicit()) && ends(t, loans_[id].place))
            fail(nullptr, name(v) + " borrows " + text(loans_[id].place) + temporaryText(t) + ", which " +
                              name(&vd) + " keeps alive only until it goes out of scope" +
                              scopeEndUse(v, trigger, ", while "));
      }
  }
  selfLoanOrder(vd, trigger, s);
}

// STN-175: into the handlers. The try block's local variables are destroyed before the
// handler: what lives in the handlers must not borrow them.
void LoanChecker::leaveTry(const CFGBlock& d, State& s) {
  const std::set<const VarDecl*>& found = tries_.localsOf.at(&d);
  const std::set<const VarDecl*, SrcLess> locals(found.begin(), found.end());
  if (checking_ && !error_) {
    std::set<const VarDecl*, SrcLess> live;
    for (const CFGBlock::AdjacentBlock& h : d.succs())
      if (const CFGBlock* hb = h.getReachableBlock())
        if (const Stmt* label = hb->getLabel(); label != nullptr && isa<CXXCatchStmt>(label)) {
          std::set<const VarDecl*, SrcLess> l = liveAt(label, s);
          live.insert(l.begin(), l.end());
        }
    std::erase_if(live, [&](const VarDecl* v) { return locals.contains(v); });
    for (const VarDecl* vd : locals)
      if (!error_) lifetimeEnds(*vd, tryOf(d), live, nullptr, s);
  }
  for (const VarDecl* vd : locals) s.erase(vd);
}

// STN-175: the state at a point in the try block d is merged into d.
void LoanChecker::exceptionEdge(const Stmt* st, const State& s) {
  // Export the same losses a local handler would see, even in a wrapper
  // with no try block. Only the final pass contributes to the summary.
  if (checking_ && (!s.empty.empty() || s.outsideEmpty)) recordExit(s, true);
  if (const auto* handlers = tries_.dispatches(st))
    for (const CFGBlock* d : *handlers) toHandler(*d, s);
}

void LoanChecker::toHandler(const CFGBlock& d, const State& s) {
  auto [it, fresh] = thrown_.try_emplace(&d, s);
  if (fresh) {
    thrownChanged_ = true;
    return;
  }
  State before = it->second;
  join(it->second, s);
  if (it->second != before) thrownChanged_ = true;
}

// The parts of the copy's initializer, `argv`, `argv + argc` and their casts;
// or the reads argv[k] after the guard on argc, with the conversions
// above them: each is a C string of the command line, which lives while
// main runs and which a std function copies (argvReadsOf).
bool LoanChecker::inArgvCopy(const Stmt* st) {
  if (!argvParts_) {
    argvParts_.emplace();
    if (isMainWithArgv(fd_)) {
      std::vector<const Stmt*> todo;
      if (auto copy = argvCopyOf(fd_)) {
        todo.push_back((*copy)->getInit());
      } else if (auto reads = argvReadsOf(fd_)) {
        for (const ArraySubscriptExpr* a : reads->reads) {
          todo.push_back(a);
          const Stmt* at = a;
          for (;;) {
            DynTypedNodeList ps = fd_.getASTContext().getParents(*at);
            const auto* ic = ps.size() == 1 ? ps[0].get<ImplicitCastExpr>() : nullptr;
            if (ic == nullptr) break;
            argvParts_->insert(ic);
            at = ic;
          }
        }
      }
      while (!todo.empty()) {
        const Stmt* x = todo.back();
        todo.pop_back();
        if (x == nullptr) continue;
        argvParts_->insert(x);
        for (const Stmt* c : x->children()) todo.push_back(c);
      }
    }
  }
  return argvParts_->contains(st);
}

bool LoanChecker::isArgvCopy(const VarDecl* vd) const {
  if (!isMainWithArgv(fd_)) return false;
  auto copy = argvCopyOf(fd_);
  return copy && *copy == vd;
}

// --- STN-192: std::async with const loans ------------------------------------

// A local variable of type std::future, std::jthread (STN-206) or
// std::vector<std::jthread> (STN-210), not a reference: it holds the loans
// of its tasks until they are waited for.
bool LoanChecker::futureLocal(const VarDecl* vd) {
  if (vd == nullptr || !vd->hasLocalStorage() || vd->getType()->isReferenceType()) return false;
  const CXXRecordDecl* rd = vd->getType()->getAsCXXRecordDecl();
  if (rd == nullptr || pork::library::projectDeclaration(*rd)) return false;
  std::string n = rd->getQualifiedNameAsString();
  return n == "std::future" || pork::taskThreadRecord(rd) || threadVector(vd) || futureVector(vd);  // STN-249
}

// STN-192, STN-190: a local std::vector<std::future<R>>, which holds the
// read loans of the tasks pushed into it until its end.
bool LoanChecker::futureVector(const VarDecl* vd) {
  if (vd == nullptr || !vd->hasLocalStorage() || vd->getType()->isReferenceType()) return false;
  const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(vd->getType()->getAsCXXRecordDecl());
  if (spec == nullptr || spec->getQualifiedNameAsString() != "std::vector" || spec->getTemplateArgs().size() < 1 ||
      spec->getTemplateArgs()[0].getKind() != TemplateArgument::Type)
    return false;
  const CXXRecordDecl* e = spec->getTemplateArgs()[0].getAsType()->getAsCXXRecordDecl();
  return e != nullptr && e->getQualifiedNameAsString() == "std::future" &&
         pork::library::systemDeclaration(*e);
}

// STN-210: the vector of a join loop (JoinLoop.hpp), else nullptr.
const VarDecl* LoanChecker::joinLoopVector(const CXXForRangeStmt& rf) const { return pork::joinLoopVector(rf); }

// STN-210: a local std::vector<std::jthread>.
bool LoanChecker::threadVector(const VarDecl* vd) {
  if (vd == nullptr || !vd->hasLocalStorage() || vd->getType()->isReferenceType()) return false;
  const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(vd->getType()->getAsCXXRecordDecl());
  if (spec == nullptr || spec->getQualifiedNameAsString() != "std::vector" || spec->getTemplateArgs().size() < 1 ||
      spec->getTemplateArgs()[0].getKind() != TemplateArgument::Type)
    return false;
  const CXXRecordDecl* e = spec->getTemplateArgs()[0].getAsType()->getAsCXXRecordDecl();
  return e != nullptr && e->getQualifiedNameAsString() == "std::jthread" &&
         pork::library::systemDeclaration(*e);
}

// STN-206: the constructor that starts the thread of a local std::jthread.
const CXXConstructExpr* LoanChecker::jthreadInit(const VarDecl* vd) {
  if (!futureLocal(vd) || vd->getInit() == nullptr) return nullptr;
  if (!pork::taskThreadRecord(vd->getType()->getAsCXXRecordDecl())) return nullptr;  // STN-206, STN-249
  const Expr* init = vd->getInit();
  if (const auto* w = dyn_cast<ExprWithCleanups>(init)) init = w->getSubExpr();
  const auto* ce = dyn_cast<CXXConstructExpr>(init);
  return ce != nullptr && ce->getNumArgs() > 0 && !ce->getConstructor()->isCopyOrMoveConstructor() ? ce : nullptr;
}

// The std::async call that initializes a variable, if it is one.
const CallExpr* LoanChecker::asyncInit(const Expr* init) {
  for (;;) {
    init = init->IgnoreParens();
    if (const auto* w = dyn_cast<ExprWithCleanups>(init)) init = w->getSubExpr();
    else if (const auto* b = dyn_cast<CXXBindTemporaryExpr>(init)) init = b->getSubExpr();
    else if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(init)) init = m->getSubExpr();
    else if (const auto* c = dyn_cast<ImplicitCastExpr>(init); c != nullptr && c->getCastKind() == CK_NoOp) init = c->getSubExpr();
    else if (const auto* ce = dyn_cast<CXXConstructExpr>(init); ce != nullptr && ce->getNumArgs() == 1 &&
                                                                 ce->getConstructor()->isMoveConstructor())
      init = ce->getArg(0);
    else break;
  }
  const auto* c = dyn_cast<CallExpr>(init);
  const FunctionDecl* f = c != nullptr ? c->getDirectCallee() : nullptr;
  return f != nullptr && library::inStdNamespace(*f) && f->getQualifiedNameAsString() == "std::async" ? c : nullptr;
}

// `auto f = std::async(task, std::cref(v));`: f holds the task's loans of v
// (shared) until f.get() returns or f ends, whose destructor waits for the
// task ([futures.async]/5); the liveness keeps f live to its end. A loan of
// a temporary would end with the full-expression, while the task reads it.
void LoanChecker::futureInit(const VarDecl* vd, const std::vector<const Expr*>& args, const Stmt* at, State& s,
                             bool add) {
  std::vector<PlaceRef> refs = asyncLoans(args, s);
  // STN-192: a loan that only reads stays one, also of what a T& parameter
  // borrows to write (`std::cref(v)`, v an int&): bind would reuse the
  // parameter's own loan, and with it its right to write.
  for (PlaceRef& r : refs)
    if (!r.exclusive && r.loan >= 0 && loans_[r.loan].exclusive) r.loan = -1;
  for (const Expr* a : args) {
    const CXXRecordDecl* rd = a->getType().getNonReferenceType()->getAsCXXRecordDecl();
    if (rd == nullptr) continue;
    if (rd->getQualifiedNameAsString() == "std::reference_wrapper") refFutures_.insert(vd);
    if (rd->isLambda())
      for (const LambdaCapture& c : rd->captures())
        if (c.capturesVariable() && c.getCaptureKind() == LCK_ByRef) lambdaFutures_.insert(vd);
  }
  if (refs.empty()) {
    if (!add) s.erase(vd);
    return;
  }
  // What the task may write, the function changes when the task starts, as
  // with a call with a T&: its summary says so (the caller's aliasing rule,
  // G3, and the caller's loans see it), a task that reads it already races
  // (STN-192), and a loan of it from before is invalid when the task is
  // waited for. Using it while the task runs is rejected (futureWrites), so
  // the change counts from the start. The new future's own loans are not
  // there yet.
  // Another task's loan to write is no read here: a new use of what it
  // borrows is rejected already (futureWrites), except the disjoint parts
  // of an array that Stone checks (STN-205), which are one place here.
  // STN-210: the threads already in a vector read what they borrow while
  // the new one starts; a new thread replaces nothing.
  // STN-237: two tasks that may reach the object behind the shared owners of
  // one T, one to write it, run at the same time.
  if (checking_)
    for (const PlaceRef& r : refs) {
      if (r.place.root.kind != Root::shared) continue;
      for (const auto& [v, ids] : s) {
        if (!futureLocal(v) || (v == vd && !add)) continue;
        for (int id : ids)
          if (const Place& o = loans_[id].place;
              o.root.kind == Root::shared && (r.exclusive || loans_[id].exclusive) &&
              (o.root.type == nullptr || r.place.root.type == nullptr || o.root.type == r.place.root.type))
            return fail(at, name(vd) + " gives its task '" + text(r.place) + "'" +
                                (r.exclusive ? ", which it may write," : "") + " while the task of " + name(v) +
                                " may " + (loans_[id].exclusive ? "write" : "read") + " it (STN-237)");
      }
    }
  taskStarts(args, add ? nullptr : vd, at, s);
  if (error_) return;
  std::set<int> fresh = bind(refs);
  if (add) s[vd].insert(fresh.begin(), fresh.end());
  else s[vd] = fresh;
  if (!checking_ || error_) return;
  if (auto o = overlappingTaskArguments(args, s))
    return fail(at, name(vd) + " lends its task '" + text(o->first) + "' and '" + text(o->second) +
                        "' in two arguments, one to write: the task's function may get two references "
                        "to the same object (STN-208)");
  // STN-210: a local declared after the vector is destroyed before the
  // vector's destructor joins the thread that borrows it ([stmt.jump]/2,
  // reverse order of construction).
  if (add)
    for (int id : fresh)
      if (const VarDecl* r = rootVar(loans_[id].place);
          r != nullptr && r != vd && r->hasLocalStorage() && !isa<ParmVarDecl>(r) &&
          fd_.getASTContext().getSourceManager().isBeforeInTranslationUnit(vd->getLocation(), r->getLocation()))
        return fail(at, futureVector(vd)
                            ? name(vd) + " lends its task '" + text(loans_[id].place) + "', which is declared after " +
                                  name(vd) + " and so is destroyed before " + name(vd) + " waits for the task (STN-192)"
                            : name(vd) + " lends its thread '" + text(loans_[id].place) + "', which is declared after " +
                                  name(vd) + " and so is destroyed before " + name(vd) + " joins the thread (STN-210)");
  for (int id : fresh)
    if (loans_[id].place.root.kind == Root::temporary || loans_[id].place.root.kind == Root::extended)
      return fail(at, name(vd) + " borrows a temporary for its task, which may still read it after the "
                                 "full-expression" + temporaryText(loans_[id].place));
}

// What a task may write, the function changes when the task starts (see
// futureInit). Other futures' loans to write are left out, and so are
// those of holder, which the new task replaces.
void LoanChecker::taskStarts(const std::vector<const Expr*>& args, const VarDecl* holder, const Stmt* at,
                             const State& s) {
  State before = s;
  if (holder != nullptr) before.erase(holder);
  for (auto& [v, ids] : before)
    if (futureLocal(v)) std::erase_if(ids, [&](int id) { return loans_[id].exclusive; });
  for (const PlaceRef& r : asyncLoans(args, s))
    if (r.exclusive) change(r.place, at, before);
}

// STN-208: the task's function gets each argument as its own parameter,
// inside std where the aliasing rule at a call (G3) does not look: a loan
// to write shall not overlap another argument's loan.
std::optional<std::pair<Place, Place>> LoanChecker::overlappingTaskArguments(const std::vector<const Expr*>& args,
                                                                             const State& s) {
  std::vector<std::vector<PlaceRef>> perArg = taskParameters(args, s);
  for (std::size_t i = 0; i < perArg.size(); ++i)
    for (std::size_t j = i + 1; j < perArg.size(); ++j)
      for (const PlaceRef& x : perArg[i])
        for (const PlaceRef& y : perArg[j])
          if ((x.exclusive || y.exclusive) && (x.place.root == y.place.root || mayOverlap(x.place, y.place)))
            return std::pair{x.place, y.place};
  return std::nullopt;
}

// STN-208, STN-209: get() or wait() called right away on a std::async call
// (`std::async(f, std::ref(v)).wait();`). The task runs while the
// full-expression waits, and the temporary future ends with it, so it holds
// no loans afterwards; but what the task may write, the function changes,
// as for a local future (futureInit), and two arguments shall not lend the
// same object, one to write.
void LoanChecker::asyncWaitedHere(const CallExpr& c, const Stmt* at, State& s) {
  auto& ctx = fd_.getASTContext();
  const Stmt* cur = &c;
  const CXXMemberCallExpr* mc = nullptr;
  for (;;) {
    auto ps = ctx.getParents(*cur);
    if (ps.size() != 1) return;
    if (const auto* m = ps[0].get<MemberExpr>()) {
      auto up = ctx.getParents(*m);
      mc = up.size() == 1 ? up[0].get<CXXMemberCallExpr>() : nullptr;
      break;
    }
    const auto* x = ps[0].get<Expr>();
    if (x == nullptr) return;
    if (const auto* ic = dyn_cast<ImplicitCastExpr>(x); ic != nullptr && ic->getCastKind() != CK_NoOp &&
                                                        ic->getCastKind() != CK_DerivedToBase &&
                                                        ic->getCastKind() != CK_UncheckedDerivedToBase)
      return;
    if (!isa<ImplicitCastExpr, MaterializeTemporaryExpr, CXXBindTemporaryExpr, ParenExpr>(x)) return;
    cur = x;
  }
  if (mc == nullptr || mc->getMethodDecl() == nullptr) return;
  std::string owner = mc->getMethodDecl()->getParent()->getQualifiedNameAsString();
  std::string n = mc->getMethodDecl()->getNameAsString();
  if ((owner != "std::future" && owner != "std::__basic_future") || (n != "get" && n != "wait")) return;
  std::vector<const Expr*> args(c.arg_begin(), c.arg_end());
  taskStarts(args, nullptr, at, s);
  if (!checking_ || error_) return;
  if (auto o = overlappingTaskArguments(args, s))
    fail(at, "the call of std::async lends its task '" + text(o->first) + "' and '" + text(o->second) +
                 "' in two arguments, one to write: the task's function may get two references to the same "
                 "object (STN-208)");
}

// A future that holds loans is only waited for: get(), wait() or valid() on
// it. Anything else (a move, a return, an argument) could take the task
// away from the loans' end.
void LoanChecker::futureUse(const DeclRefExpr& d, State& s) {
  const auto* vd = dyn_cast<VarDecl>(d.getDecl());
  if (!checking_ || error_ || vd == nullptr || !futureLocal(vd)) return;
  auto it = s.find(vd);
  if (it == s.end() || it->second.empty()) return;
  ASTContext& ctx = fd_.getASTContext();
  const Stmt* at = &d;
  for (DynTypedNodeList ps = ctx.getParents(*at); !ps.empty(); ps = ctx.getParents(*at)) {
    const auto* x = ps[0].get<Expr>();
    // wait() and valid() of libstdc++'s std::future sit in its base
    // __basic_future: the object reaches them through a cast to the base.
    if (const auto* ic = dyn_cast_or_null<ImplicitCastExpr>(x);
        isa_and_nonnull<ParenExpr>(x) ||
        (ic != nullptr && (ic->getCastKind() == CK_NoOp || ic->getCastKind() == CK_DerivedToBase ||
                           ic->getCastKind() == CK_UncheckedDerivedToBase))) {
      at = x;
      continue;
    }
    if (const auto* m = dyn_cast_or_null<MemberExpr>(x))
      if (const auto* mc = ctx.getParents(*m).empty() ? nullptr : ctx.getParents(*m)[0].get<CXXMemberCallExpr>();
          mc != nullptr && mc->getMethodDecl() != nullptr) {
        std::string n = mc->getMethodDecl()->getNameAsString();
        if (n == "get" || n == "wait" || n == "valid") return;
        if (n == "join" || n == "joinable" || n == "request_stop") return;  // STN-206
        if (threadVector(vd) && (n == "emplace_back" || n == "size" || n == "empty" || n == "reserve" ||
                                 n == "clear"))
          return;  // STN-210
        if (futureVector(vd) && (n == "push_back" || n == "emplace_back" || n == "size" || n == "empty" ||
                                 n == "reserve"))
          return;  // STN-192
      }
    break;
  }
  // STN-190: the range of the range-for that waits for a vector's futures
  // (`auto&& __range = v;`); the vector keeps its loans to its end.
  if (futureVector(vd))
    if (DynTypedNodeList ps = ctx.getParents(*at); ps.size() == 1)
      if (const auto* rv = ps[0].get<VarDecl>(); rv != nullptr && rv->isImplicit()) return;
  // STN-210: the range of a join loop (`auto&& __range = v;`).
  if (threadVector(vd))
    if (DynTypedNodeList ps = ctx.getParents(*at); ps.size() == 1)
      if (const auto* rv = ps[0].get<VarDecl>(); rv != nullptr && rv->isImplicit())
        if (DynTypedNodeList up = ctx.getParents(*rv); up.size() == 1)
          if (const auto* ds = up[0].get<DeclStmt>())
            if (DynTypedNodeList loop = ctx.getParents(*ds); loop.size() == 1)
              if (const auto* rf = loop[0].get<CXXForRangeStmt>(); rf != nullptr && joinLoopVector(*rf) == vd) return;
  fail(&d, name(vd) + " holds loans of its task, so it may only be waited for with get() or wait() (STN-192)");
}

}  // namespace pork::loancheck
