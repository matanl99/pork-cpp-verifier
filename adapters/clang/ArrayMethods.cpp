// Prove the array invariant and collect transitions for callers.
#include "ArrayMethods.hpp"
#include "OwnerSlot.hpp"
#include "LocalCheck.hpp"
#include "PureExchange.hpp"
#include "LibraryOrigin.hpp"
#include <clang/Basic/SourceManager.h>

#include <cstdint>

namespace pork {
namespace {
using namespace clang;
using namespace owning_detail;

// A length: a symbol (a parameter's value, or an entry length) or a
// constant. Null with constant 0 denotes zero, not absence of an
// allocation. Distinct entry lengths use distinct symbols even when the
// caller might pass equal sized arrays; a constant equals only itself.
struct Extent {
  const ValueDecl* symbol = nullptr;
  std::uint64_t constant = 0;
  Extent() = default;
  Extent(const ValueDecl* s) : symbol(s) {}
  static Extent of(std::uint64_t k) {
    Extent e;
    e.constant = k;
    return e;
  }
  bool operator==(const Extent&) const = default;
};
struct Allocation {
  OwnerSlot slot;
  Extent extent{};
};
struct Buffer {
  Allocation data;
  std::optional<Extent> length;

  bool initialize(bool full, Extent symbol) {
    length = data.extent = full ? symbol : Extent{};
    return full ? data.slot.acquire() : data.slot.clear();
  }
  bool matches() const {
    return data.slot.valid() && length && *length == data.extent;
  }
};

const ValueDecl* named(const Expr* e) {
  const auto* ref = dyn_cast<DeclRefExpr>(e->IgnoreParenImpCasts());
  return ref ? ref->getDecl() : nullptr;
}

struct Execution {
  const FieldDecl& pointer;
  const FieldDecl& size;
  const CXXMethodDecl& method;
  const ParmVarDecl* peer;
  ArrayTransition& row;
  std::set<const Expr*>& operations;
  Buffer self{}, other{};
  Allocation temporary{};
  const VarDecl* local = nullptr;
  const VarDecl* alias = nullptr;
  Extent aliasValue{};
  bool stopped = false;
  std::string error{};

  Buffer& source() { return row.same ? self : other; }
  bool fail(std::string why) {
    error = method.getQualifiedNameAsString() + ": " + why;
    return false;
  }

  bool publish(bool throwing) {
    const bool ctor = isa<CXXConstructorDecl>(method);
    const bool dtor = isa<CXXDestructorDecl>(method);
    if (dtor) {
      if (throwing || !self.data.slot.destructorExit()) return fail("array still owned at destruction");
    } else if (!(ctor && throwing) && !self.matches()) {
      return fail(throwing ? "invalid array at exceptional exit" : "invalid array at normal exit");
    }
    if (peer && !source().matches()) return fail("invalid source array");
    // A temporary must be consumed on normal return. An exceptional
    // leak does not affect the invariant of a surviving object.
    if (!throwing && !temporary.slot.canDiscard()) return fail("temporary still owns array");
    const bool survives = !dtor && !(ctor && throwing);
    ArrayOccupancy out{survives && self.data.slot.canDereference(), peer && source().data.slot.canDereference()};
    if (throwing && ((!ctor && out.receiver != row.input.receiver) || out.peer != row.input.peer))
      return fail("exceptional exit changes occupancy");
    (throwing ? row.exceptional : row.normal) = out;
    return true;
  }

  std::optional<Extent> value(const Expr* e) {
    e = e->IgnoreParenImpCasts();
    // An integer literal is its value (`new T[4]{}` with `n_(4)`).
    if (const auto* n = dyn_cast<IntegerLiteral>(e); n && n->getValue().getActiveBits() <= 64)
      return Extent::of(n->getValue().getZExtValue());
    if (isThisField(e, size)) return self.length;
    const auto* v = named(e);
    if (alias && alias == v) return aliasValue;
    if (v && isa<ParmVarDecl>(v) && v->getDeclContext() == &method &&
        method.getASTContext().hasSameType(v->getType(), size.getType())) return v;
    return std::nullopt;
  }

  bool fromPeer(const Expr* e, const FieldDecl& field) {
    const auto* m = dyn_cast<MemberExpr>(e->IgnoreParenImpCasts());
    return peer && m && !m->isArrow() && m->getMemberDecl() == &field && named(m->getBase()) == peer;
  }

  bool write(const FieldDecl* field, const Expr* rhs) {
    const auto* e = skipParens(rhs)->IgnoreParenImpCasts();
    if (field && literalExchange(e, field == &size)) {
      const auto* call = cast<CallExpr>(e);
      if (!fromPeer(call->getArg(0), *field) || row.same ||
          pork::library::projectDeclaration(*call->getDirectCallee()))
        return fail("invalid exchange");
      if (field == &size) {
        self.length = std::exchange(other.length, Extent{});
        return self.length.has_value() || fail("unknown source length");
      }
      operations.insert(call->getArg(0)->IgnoreParenImpCasts());
      if (!self.data.slot.takeFrom(other.data.slot)) return fail("invalid array transfer");
      self.data.extent = std::exchange(other.data.extent, Extent{});
      return true;
    }
    if (field == &size) {
      self.length = value(e);
      return self.length.has_value() || fail("unknown length");
    }
    Allocation& dest = field ? self.data : temporary;
    if (isa<CXXNullPtrLiteralExpr>(e)) {
      dest.extent = Extent{};
      return dest.slot.clear() || fail("discard of live array");
    }
    if (field && local && named(e) == local) {
      if (!dest.slot.takeFrom(temporary.slot)) return fail("invalid temporary transfer");
      dest.extent = std::exchange(temporary.extent, Extent{});
      local = nullptr;
      return true;
    }
    const auto* n = dyn_cast<CXXNewExpr>(e);
    if (!n || !n->isArray() || !n->getArraySize() || n->getNumPlacementArgs() ||
        !globalAllocation(n->getOperatorNew()) ||
        (n->getOperatorDelete() && !globalAllocation(n->getOperatorDelete())) ||
        !method.getASTContext().hasSameUnqualifiedType(n->getAllocatedType(), pointer.getType()->getPointeeType()))
      return fail("unsupported array allocation");
    const auto* list = dyn_cast_or_null<InitListExpr>(n->getInitializer());
    const auto count = value(*n->getArraySize());
    if (!list || list->getNumInits() || !count) return fail("unknown array extent or initializer");
    if (!publish(true)) return false;
    operations.insert(n);
    dest.extent = *count;
    return dest.slot.acquire() || fail("overwrite of live array");
  }

  bool branch(const IfStmt& test) {
    if (test.getInit() || test.getConditionVariable() || test.isConstexpr() || test.isConsteval())
      return fail("unsupported conditional");
    const auto* c = test.getCond()->IgnoreParenImpCasts();
    bool yes = false;
    if (peer && selfGuard(c, *peer)) {
      operations.insert(c);
      yes = !row.same;
    } else if (peer && selfComparison(c, *peer, BO_EQ)) {
      operations.insert(c);
      yes = row.same;
    } else {
      bool positive = true;
      if (const auto* u = dyn_cast<UnaryOperator>(c); u && u->getOpcode() == UO_LNot) {
        positive = false;
        c = u->getSubExpr()->IgnoreParenImpCasts();
      } else if (const auto* b = dyn_cast<BinaryOperator>(c); b && b->isEqualityOp() &&
                 isa<CXXNullPtrLiteralExpr>(b->getRHS()->IgnoreParenImpCasts())) {
        positive = b->getOpcode() == BO_NE;
        c = b->getLHS()->IgnoreParenImpCasts();
      }
      if (!isThisField(c, pointer) || !self.data.slot.valid()) return fail("invalid array test");
      yes = self.data.slot.canDereference() == positive;
    }
    return walk(yes ? test.getThen() : test.getElse());
  }

  bool walk(const Stmt* s) {
    if (!s || stopped || isa<NullStmt>(s)) return true;
    if (const auto* block = dyn_cast<CompoundStmt>(s)) {
      for (const auto* child : block->body())
        if (!walk(child)) return false;
      return true;
    }
    if (const auto* test = dyn_cast<IfStmt>(s)) return branch(*test);
    if (const auto* ret = dyn_cast<ReturnStmt>(s)) {
      if (const auto* e = ret->getRetValue()) {
        const auto* u = dyn_cast<UnaryOperator>(e->IgnoreParenImpCasts());
        const bool ref = method.isMoveAssignmentOperator() && method.getReturnType()->isLValueReferenceType() &&
                         u && u->getOpcode() == UO_Deref && isa<CXXThisExpr>(u->getSubExpr()->IgnoreParenImpCasts());
        if (!ref && !(self.length && isThisField(e->IgnoreParenImpCasts(), size) &&
                      method.getASTContext().hasSameType(method.getReturnType(), size.getType())))
          return fail("unsupported return");
      }
      stopped = true;
      return publish(false);
    }
    if (const auto* d = dyn_cast<DeclStmt>(s); d && d->isSingleDecl()) {
      const auto* v = dyn_cast<VarDecl>(d->getSingleDecl());
      if (!v || !v->hasLocalStorage() || !v->hasInit()) return fail("unsupported local");
      if (!local && method.getASTContext().hasSameType(v->getType(), pointer.getType())) {
        if (!write(nullptr, v->getInit())) return false;
        local = v;
        return true;
      }
      if (!alias && v->getType().isConstQualified() &&
          method.getASTContext().hasSameType(v->getType().getUnqualifiedType(), size.getType())) {
        const auto count = value(v->getInit());
        if (!count) return fail("unknown local length");
        alias = v;
        aliasValue = *count;
        return true;
      }
    }
    if (const auto* e = dyn_cast<Expr>(s)) s = skipParens(e);
    if (const auto* t = dyn_cast<CXXThrowExpr>(s)) {
      if (!isa_and_nonnull<IntegerLiteral>(t->getSubExpr())) return fail("unsupported throw");
      stopped = true;
      return publish(true);
    }
    if (const auto* d = dyn_cast<CXXDeleteExpr>(s)) {
      if (!d->isArrayForm() || !globalAllocation(d->getOperatorDelete()) ||
          !isThisField(d->getArgument()->IgnoreParenImpCasts(), pointer)) return fail("invalid delete form");
      operations.insert(d);
      return self.data.slot.erase() || fail("invalid array deletion");
    }
    if (const auto* b = dyn_cast<BinaryOperator>(s); b && b->getOpcode() == BO_Assign) {
      if (isThisField(b->getLHS(), pointer)) {
        operations.insert(b);
        return write(&pointer, b->getRHS());
      }
      if (isThisField(b->getLHS(), size)) return write(&size, b->getRHS());
    }
    if (const auto* call = dyn_cast<CallExpr>(s); call && call->getNumArgs() == 2 &&
        call->getDirectCallee() && call->getDirectCallee()->getQualifiedNameAsString() == "std::swap" &&
        isa<DeclRefExpr>(call->getCallee()->IgnoreParenImpCasts()) &&
        pork::library::systemDeclaration(*call->getDirectCallee())) {
      const auto* a = call->getArg(0);
      const auto* b = call->getArg(1);
      if (isThisField(a, pointer) && fromPeer(b, pointer) && self.data.slot.valid() && source().data.slot.valid()) {
        std::swap(self.data, source().data);
        return true;
      }
      if (isThisField(a, size) && fromPeer(b, size) && self.length && source().length) {
        std::swap(self.length, source().length);
        return true;
      }
    }
    return fail("unsupported statement");
  }

  // Bounds constrain Silver inputs only. Stone still checks every path
  // without assuming the inequality or evaluating arbitrary user code.
  bool sizeBound(const Stmt* s) const {
    const auto* e = preCondition(s);
    const auto* b = e ? dyn_cast<BinaryOperator>(e->IgnoreParenImpCasts()) : nullptr;
    if (!b || (b->getOpcode() != BO_LT && b->getOpcode() != BO_LE) ||
        !isa<IntegerLiteral>(b->getRHS()->IgnoreParenImpCasts())) return false;
    const auto* p = dyn_cast_or_null<ParmVarDecl>(named(b->getLHS()));
    return p && p->getDeclContext() == &method &&
           method.getASTContext().hasSameType(p->getType(), size.getType());
  }

  bool run() {
    const auto* ctor = dyn_cast<CXXConstructorDecl>(&method);
    if (!ctor && !self.initialize(row.input.receiver, &pointer)) return fail("invalid input");
    if (peer && !row.same && !other.initialize(row.input.peer, &size)) return fail("invalid peer");
    if (ctor) {
      for (const auto* i : ctor->inits()) {
        if (!i->getMember() || !i->isWritten()) return fail("unsupported initializer");
        if (!write(i->getMember(), i->getInit())) return false;
      }
    }
    bool leading = true;
    for (const auto* stmt : cast<CompoundStmt>(method.getBody())->body()) {
      if (leading && sizeBound(stmt)) continue;
      leading = false;
      if (!walk(stmt)) return false;
    }
    return stopped || publish(false);
  }
};
}  // namespace

ArrayProof proveArrayMethods(const FieldDecl& pointer, const FieldDecl& length) {
  const auto& rd = *cast<CXXRecordDecl>(pointer.getParent());
  ArrayProof proof;
  bool copy = false, assign = false, cleanup = false, construct = false;
  auto reject = [](std::string reason) { return ArrayProof{{}, std::move(reason)}; };
  for (const auto* m : rd.methods()) {
    const auto* ctor = dyn_cast<CXXConstructorDecl>(m);
    if (m->isDeleted()) {
      copy |= ctor && ctor->isCopyConstructor();
      assign |= m->isCopyAssignmentOperator();
      continue;
    }
    if (m->isImplicit() || !isa_and_nonnull<CompoundStmt>(m->getBody()) || m->isStatic() ||
        m->isVariadic() || m->isCopyAssignmentOperator() || (ctor && ctor->isCopyConstructor()))
      return reject("unsupported method");
    cleanup |= isa<CXXDestructorDecl>(m);
    construct |= ctor && !ctor->isMoveConstructor();
    const ParmVarDecl* peer = nullptr;
    for (const auto* param : m->parameters()) {
      if (param->hasDefaultArg()) return reject("default argument");
      const auto t = param->getType();
      if (rd.getASTContext().hasSameType(t, length.getType())) continue;
      if (peer || m->getNumParams() != 1 || !t->isReferenceType() ||
          t.getNonReferenceType()->getAsCXXRecordDecl() != &rd) return reject("unsupported parameter");
      peer = param;
    }
    if (!ctor && !isa<CXXDestructorDecl>(m) && arrayAccessor(*m, pointer, length)) {
      // The accessor requires a live allocation (STN-89) and preserves it.
      const ArrayOccupancy live{true, false};
      proof.transitions.push_back({m, false, live, live, {}});
      continue;
    }
    // Concrete occupancy makes every supported branch deterministic. Keep
    // equal-object rows separate so a self move cannot use a disjoint proof.
    for (bool same : {false, true}) {
      if (same && (!peer || ctor)) continue;
      for (bool full : {false, true}) {
        if (ctor && full) continue;
        for (bool other : {false, true}) {
          if ((!peer && other) || (same && full != other)) continue;
          ArrayTransition row{m, same, {full, other}, {}, {}};
          Execution execution{pointer, length, *m, peer, row, proof.operations};
          if (!execution.run()) return reject(execution.error);
          proof.transitions.push_back(row);
        }
      }
    }
  }
  if (!copy || !assign || !cleanup || !construct) return reject("incomplete protocol");
  return proof;
}
}  // namespace pork
