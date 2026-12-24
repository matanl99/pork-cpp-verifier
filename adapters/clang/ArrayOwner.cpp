// A bounded array field and its length form one resource.
#include "ArrayOwnerCache.hpp"
#include "ArrayMethods.hpp"
#include <cstdlib>
#include <iostream>
#include <syncstream>
#include "PureExchange.hpp"

using namespace clang;

namespace pork {
namespace {
bool names(const Expr* e, const ValueDecl* decl) {
  const auto* ref = dyn_cast<DeclRefExpr>(e->IgnoreParenImpCasts());
  return ref && ref->getDecl() == decl;
}

bool metadata(const Expr* e, const FieldDecl* size, const ParmVarDecl* other) {
  const auto* call = dyn_cast<CallExpr>(owning_detail::skipParens(e));
  if (!call || call->getNumArgs() != 2 || !call->getDirectCallee() ||
      call->getDirectCallee()->getQualifiedNameAsString() != "std::exchange") return false;
  const auto* m = dyn_cast<MemberExpr>(call->getArg(0)->IgnoreParenImpCasts());
  if (!owning_detail::literalExchange(e, true)) return false;
  return m && m->getMemberDecl() == size && names(m->getBase(), other);
}

// Only an explicit index contract may precede the returned element.
bool accessor(const CompoundStmt* body, const CXXMethodDecl* m,
              const FieldDecl& f, const FieldDecl& size) {
  if (m->getNumParams() != 1 || !body->size() || body->size() > 2 ||
      !m->getASTContext().hasSameType(m->getParamDecl(0)->getType(), size.getType())) return false;
  auto* index = m->getParamDecl(0);
  QualType result = m->getReturnType();
  if ((m->isConst() && result->isReferenceType()) || result->isRValueReferenceType() ||
      !m->getASTContext().hasSameUnqualifiedType(result.getNonReferenceType(), f.getType()->getPointeeType()))
    return false;
  if (body->size() == 2) {
    const auto* call = dyn_cast<CallExpr>(body->body_front());
    if (!call || !call->getDirectCallee() || call->getDirectCallee()->getQualifiedNameAsString() != "pork::pre" ||
        call->getNumArgs() != 1) return false;
    const auto* b = dyn_cast<BinaryOperator>(call->getArg(0)->IgnoreParenImpCasts());
    if (!b || b->getOpcode() != BO_LT || !names(b->getLHS(), index) ||
        !owning_detail::isThisField(b->getRHS()->IgnoreParenImpCasts(), size)) return false;
  }
  const auto* r = dyn_cast<ReturnStmt>(body->body_back());
  const auto* a = r && r->getRetValue() ? dyn_cast<ArraySubscriptExpr>(r->getRetValue()->IgnoreParenImpCasts()) : nullptr;
  return a && names(a->getIdx(), index) && owning_detail::isThisField(a->getBase()->IgnoreParenImpCasts(), f);
}
}  // namespace

bool arrayAccessor(const CXXMethodDecl& method, const FieldDecl& pointer, const FieldDecl& length) {
  const auto* body = dyn_cast_or_null<CompoundStmt>(method.getBody());
  return body && accessor(body, &method, pointer, length);
}

static const FieldDecl* arrayShape(const FieldDecl& f) {
  using namespace owning_detail;
  if (!f.getType()->isPointerType() || f.getAccess() != AS_private || f.isMutable() ||
      f.hasInClassInitializer() || f.getType().isVolatileQualified() ||
      !f.getType()->getPointeeType()->isArithmeticType() ||
      f.getType()->getPointeeType().isVolatileQualified()) return nullptr;
  const auto* rd = dyn_cast<CXXRecordDecl>(f.getParent());
  if (!rd || !rd->isCompleteDefinition() || rd->isDependentContext() || rd->isUnion() ||
      rd->getNumBases() || rd->isPolymorphic() || !rd->friends().empty() ||
      isa<ClassTemplateSpecializationDecl>(rd)) return nullptr;
  ASTContext& ctx = rd->getASTContext();
  const FieldDecl* size = nullptr;
  for (const Decl* d : rd->decls()) {
    if (d == &f || isa<AccessSpecDecl, CXXMethodDecl>(d)) continue;
    if (const auto* c = dyn_cast<CXXRecordDecl>(d); c && c->isInjectedClassName()) continue;
    const auto* length = dyn_cast<FieldDecl>(d);
    if (!length || size || length->getAccess() != AS_private || length->isMutable() || length->isBitField() ||
        length->hasInClassInitializer() || !ctx.hasSameType(length->getType(), ctx.getSizeType())) return nullptr;
    size = length;
  }
  return size;
}

static const FieldDecl* fixedArray(const FieldDecl& f, const FieldDecl* size, OwningUses* accepted) {
  using namespace owning_detail;
  const auto* rd = cast<CXXRecordDecl>(f.getParent());
  ASTContext& ctx = rd->getASTContext();
  bool copy = false, assign = false, init = false, cleanup = false;
  OwningUses uses;
  for (const auto* m : rd->methods()) {
    const auto* c = dyn_cast<CXXConstructorDecl>(m);
    if (m->isDeleted()) {
      copy |= c && c->isCopyConstructor();
      assign |= m->isCopyAssignmentOperator();
      continue;
    }
    const auto* body = dyn_cast_or_null<CompoundStmt>(m->getBody());
    if (m->isImplicit() || !body || m->isStatic() || m->isVariadic()) return nullptr;
    for (const auto* p : m->parameters())
      if (p->hasDefaultArg()) return nullptr;
    if (c) {
      if (!body->body_empty() || c->getNumParams() != 1 || c->getNumCtorInitializers() != 2) return nullptr;
      const auto* param = c->getParamDecl(0);
      if (!c->isMoveConstructor() && !ctx.hasSameType(param->getType(), size->getType())) return nullptr;
      for (const auto* i : c->inits()) {
        const auto* e = i->getInit();
        if (i->getMember() == size) {
          if (!(c->isMoveConstructor() ? metadata(e, size, param) : names(e, param))) return nullptr;
        } else if (i->getMember() != &f) {
          return nullptr;
        } else if (c->isMoveConstructor()) {
          if (!literalExchange(e)) return nullptr;
          const auto* from = exchangeFrom(e, f, param, ctx);
          if (!from) return nullptr;
          uses.sanctioned.insert(from);
        } else {
          const auto* n = dyn_cast<CXXNewExpr>(e->IgnoreParenImpCasts());
          if (!n || !n->isArray() || !n->getArraySize() || !names(*n->getArraySize(), param) ||
              n->getNumPlacementArgs() || !globalAllocation(n->getOperatorNew()) ||
              (n->getOperatorDelete() && !globalAllocation(n->getOperatorDelete())) ||
              !ctx.hasSameUnqualifiedType(n->getAllocatedType(), f.getType()->getPointeeType())) return nullptr;
          const auto* list = dyn_cast_or_null<InitListExpr>(n->getInitializer());
          if (!list || list->getNumInits()) return nullptr;
          uses.sanctioned.insert(n);
          init = true;
        }
      }
    } else if (m->isMoveAssignmentOperator()) {
      if (body->size() != 2 || m->getNumParams() != 1) return nullptr;
      const auto* other = m->getParamDecl(0);
      const auto* test = dyn_cast<IfStmt>(body->body_front());
      if (!test || test->isConsteval() || test->isConstexpr() || test->getInit() ||
          test->getConditionVariable() || test->getElse() || !selfGuard(test->getCond(), *other)) return nullptr;
      const auto* block = dyn_cast<CompoundStmt>(test->getThen());
      if (!block || block->size() != 3) return nullptr;
      const auto* d = dyn_cast<CXXDeleteExpr>(block->body_front());
      if (!d || !d->isArrayForm() || !globalAllocation(d->getOperatorDelete()) ||
          !isThisField(d->getArgument()->IgnoreParenImpCasts(), f)) return nullptr;
      const auto assignment = [](const Stmt* s) {
        const auto* b = isa<Expr>(s) ? dyn_cast<BinaryOperator>(skipParens(cast<Expr>(s))) : nullptr;
        return b && b->getOpcode() == BO_Assign ? b : nullptr;
      };
      const auto* take = assignment(block->body_begin()[1]);
      const auto* length = assignment(block->body_back());
      if (!take || !length || !isThisField(take->getLHS(), f) || !isThisField(length->getLHS(), *size) ||
          !metadata(length->getRHS(), size, other)) return nullptr;
      if (!literalExchange(take->getRHS())) return nullptr;
      const auto* from = exchangeFrom(take->getRHS(), f, other, ctx);
      const auto* ret = dyn_cast<ReturnStmt>(body->body_back());
      const auto* u = ret && ret->getRetValue() ? dyn_cast<UnaryOperator>(ret->getRetValue()->IgnoreParenImpCasts()) : nullptr;
      if (!from || !u || u->getOpcode() != UO_Deref ||
          !isa<CXXThisExpr>(u->getSubExpr()->IgnoreParenImpCasts())) return nullptr;
      uses.sanctioned.insert(d);
      uses.sanctioned.insert(take);
      uses.sanctioned.insert(from);
      uses.sanctioned.insert(test->getCond()->IgnoreParens());
    } else if (isa<CXXDestructorDecl>(m)) {
      const auto* d = body->size() == 1 ? dyn_cast<CXXDeleteExpr>(body->body_front()) : nullptr;
      if (!d || !d->isArrayForm() || !globalAllocation(d->getOperatorDelete()) ||
          !isThisField(d->getArgument()->IgnoreParenImpCasts(), f)) return nullptr;
      uses.sanctioned.insert(d);
      cleanup = true;
    } else if (!accessor(body, m, f, *size)) {
      return nullptr;
    }
  }
  if (!copy || !assign || !init || !cleanup) return nullptr;
  if (accepted) accepted->sanctioned.insert(uses.sanctioned.begin(), uses.sanctioned.end());
  return size;
}

// The caller uses the same slot transitions as scalar owners. Keep the
// ordinary STN-89 preconditions for accessors and the constructor model.
static OwnerProof callerProof(const FieldDecl& f, const FieldDecl& length, const ArrayProof& proof) {
  OwnerProof result;
  auto slots = [](ArrayOccupancy state) {
    auto slot = [](bool full) {
      auto s = OwnerSlot::entry();
      (void)s.refine(full);
      return s;
    };
    return OwnerTransition::Slots{slot(state.receiver), slot(state.peer)};
  };
  for (const auto& row : proof.transitions) {
    const auto* m = row.method;
    if (isa<CXXConstructorDecl, CXXDestructorDecl>(m) || arrayAccessor(*m, f, length)) continue;
    auto& effect = result.effects[m->getCanonicalDecl()];
    effect.field = &f;
    effect.hasPeer = m->getNumParams() == 1 && m->getParamDecl(0)->getType()->isReferenceType();
    auto& exit = row.same ? effect.same[row.input.receiver] : effect.distinct[row.input.receiver][row.input.peer];
    // An unreachable continuation must never grant a non-empty guarantee.
    exit.normal = slots(row.normal.value_or(ArrayOccupancy{}));
    if (row.exceptional) exit.exceptional = slots(*row.exceptional);
  }
  return result;
}

static const FieldDecl* checkArray(const FieldDecl& f, OwningUses* accepted, std::optional<OwnerProof>* proofOut) {
  const auto* size = arrayShape(f);
  if (!size) return nullptr;
  const char* mode = std::getenv("PORK_TEST_ARRAY_FLOW");
  if (mode && std::string_view(mode) == "primary") {
    const auto proof = proveArrayMethods(f, *size);
    if (!proof.failure.empty()) return nullptr;
    // Keep the existing translation and caller model for the proven subset.
    if (fixedArray(f, size, accepted)) return size;
    if (accepted) accepted->sanctioned.insert(proof.operations.begin(), proof.operations.end());
    if (proofOut) *proofOut = callerProof(f, *size, proof);
    return size;
  }
  const auto* fixed = fixedArray(f, size, accepted);
  if (mode && std::string_view(mode) == "compare") {
    const auto proof = proveArrayMethods(f, *size);
    std::osyncstream(std::cerr) << "array-flow " << f.getQualifiedNameAsString()
        << " fixed=" << (fixed ? "yes" : "no") << " proof="
        << (proof.failure.empty() ? "yes" : "no " + proof.failure) << '\n';
  }
  return fixed;
}

const FieldDecl* arrayLength(const FieldDecl& f, OwningUses* accepted, std::optional<OwnerProof>* proofOut) {
  if (!f.getType()->isPointerType()) return nullptr;
  auto* cache = ArrayOwnerCache::current_;
  if (!cache || &cache->context_ != &f.getASTContext() || !f.getParent()->isCompleteDefinition())
    return checkArray(f, accepted, proofOut);
  auto [it, fresh] = cache->fields_.try_emplace(&f);
  auto& result = it->second;
  if (fresh) result.length = checkArray(f, &result.uses, &result.proof);
  if (proofOut) *proofOut = result.proof;
  // A length-only lookup can precede a request for the sanctioned expressions.
  if (accepted && result.length)
    accepted->sanctioned.insert(result.uses.sanctioned.begin(), result.uses.sanctioned.end());
  return result.length;
}
}  // namespace pork
