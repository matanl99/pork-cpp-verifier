// A bounded array field and its length form one resource.
#include "ArrayOwnerCache.hpp"
#include "ArrayMethods.hpp"
#include "LocalCheck.hpp"

#include <expected>
#include <functional>

using namespace clang;

namespace pork {
namespace {
bool names(const Expr* e, const ValueDecl* decl) {
  const auto* ref = dyn_cast<DeclRefExpr>(e->IgnoreParenImpCasts());
  return ref && ref->getDecl() == decl;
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
    // PORK_PRE, recognised by its annotation as everywhere else (the C
    // header's function is not pork::pre).
    const Expr* condition = preCondition(body->body_front());
    if (!condition) return false;
    const auto* b = dyn_cast<BinaryOperator>(condition->IgnoreParenImpCasts());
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

// The length field of the array form, or why f's class is not in it.
static std::expected<const FieldDecl*, std::string> arrayShape(const FieldDecl& f) {
  using namespace owning_detail;
  auto no = [](const char* why) { return std::unexpected(std::string(why)); };
  if (!f.getType()->isPointerType() || !f.getType()->getPointeeType()->isArithmeticType() ||
      f.getType()->getPointeeType().isVolatileQualified())
    return no("the elements are not of an arithmetic type");
  if (f.getAccess() != AS_private || f.isMutable() || f.hasInClassInitializer() || f.getType().isVolatileQualified())
    return no("the pointer field is not private, or is mutable, volatile or has a default member initializer");
  const auto* rd = dyn_cast<CXXRecordDecl>(f.getParent());
  if (!rd || !rd->isCompleteDefinition() || rd->isDependentContext() || rd->isUnion() ||
      rd->getNumBases() || rd->isPolymorphic() || !rd->friends().empty() ||
      isa<ClassTemplateSpecializationDecl>(rd))
    return no("the class is not closed (it has bases, virtual functions or friends, or is a union or a template)");
  ASTContext& ctx = rd->getASTContext();
  const FieldDecl* size = nullptr;
  for (const Decl* d : rd->decls()) {
    if (d == &f || isa<AccessSpecDecl, CXXMethodDecl>(d)) continue;
    if (const auto* c = dyn_cast<CXXRecordDecl>(d); c && c->isInjectedClassName()) continue;
    const auto* length = dyn_cast<FieldDecl>(d);
    if (!length || size || length->getAccess() != AS_private || length->isMutable() || length->isBitField() ||
        length->hasInClassInitializer() || !ctx.hasSameType(length->getType(), ctx.getSizeType()))
      return no("the class has members other than the pointer and one private std::size_t length field");
    size = length;
  }
  if (!size) return no("the class has no private std::size_t length field");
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

static const FieldDecl* checkArray(const FieldDecl& f, OwningUses* accepted, std::optional<OwnerProof>* proofOut,
                                   bool* allowsEmpty = nullptr) {
  const auto shape = arrayShape(f);
  if (!shape) return nullptr;
  const FieldDecl* size = *shape;
  const auto proof = proveArrayMethods(f, *size);
  if (!proof.failure.empty()) return nullptr;
  // STN-108: a transfer-only owner requires a live source. An owner
  // with an independent empty state can transfer that state as well.
  if (allowsEmpty) {
    *allowsEmpty = std::ranges::any_of(proof.transitions, [](const ArrayTransition& row) {
      const auto* ctor = dyn_cast<CXXConstructorDecl>(row.method);
      return row.normal && !row.normal->receiver && !isa<CXXDestructorDecl>(row.method) &&
             (ctor ? !ctor->isMoveConstructor() : row.input.receiver && !row.method->isMoveAssignmentOperator());
    });
  }
  if (accepted) accepted->sanctioned.insert(proof.operations.begin(), proof.operations.end());
  if (proofOut) *proofOut = callerProof(f, *size, proof);
  return size;
}

const FieldDecl* arrayLength(const FieldDecl& f, OwningUses* accepted, std::optional<OwnerProof>* proofOut) {
  if (!f.getType()->isPointerType()) return nullptr;
  auto* cache = ArrayOwnerCache::current_;
  if (!cache || &cache->context_ != &f.getASTContext() || !f.getParent()->isCompleteDefinition())
    return checkArray(f, accepted, proofOut);
  auto [it, fresh] = cache->fields_.try_emplace(&f);
  auto& result = it->second;
  if (fresh) result.length = checkArray(f, &result.uses, &result.proof, &result.allowsEmptyTransfer);
  if (proofOut) *proofOut = result.proof;
  // A length-only lookup can precede a request for the sanctioned expressions.
  if (accepted && result.length)
    accepted->sanctioned.insert(result.uses.sanctioned.begin(), result.uses.sanctioned.end());
  return result.length;
}

namespace {
// A new[] of the field's element type that the class's own code stores in
// f: a constructor's initializer of f or an assignment to it.
bool allocatesArray(const FieldDecl& f) {
  const auto* rd = dyn_cast<CXXRecordDecl>(f.getParent());
  if (!rd || !rd->isCompleteDefinition() || !f.getType()->isPointerType()) return false;
  // `new T[n]...`, also braced as the one initializer (`f{new T[n]}`).
  auto arrayNew = [](const Expr* e) {
    if (e == nullptr) return false;
    e = e->IgnoreImplicit()->IgnoreParenImpCasts();
    if (const auto* list = dyn_cast<InitListExpr>(e); list && list->getNumInits() == 1)
      e = list->getInit(0)->IgnoreImplicit()->IgnoreParenImpCasts();
    const auto* n = dyn_cast<CXXNewExpr>(e);
    return n && n->isArray();
  };
  if (f.hasInClassInitializer() && arrayNew(f.getInClassInitializer())) return true;
  std::function<bool(const Stmt*)> stored = [&](const Stmt* s) {
    if (!s) return false;
    if (const auto* b = dyn_cast<BinaryOperator>(s); b && b->getOpcode() == BO_Assign && arrayNew(b->getRHS()))
      if (const auto* m = dyn_cast<MemberExpr>(b->getLHS()->IgnoreParenImpCasts()); m && m->getMemberDecl() == &f)
        return true;
    for (const Stmt* k : s->children())
      if (stored(k)) return true;
    return false;
  };
  for (const CXXMethodDecl* m : rd->methods()) {
    if (const auto* c = dyn_cast<CXXConstructorDecl>(m))
      for (const CXXCtorInitializer* init : c->inits())
        if (init->getMember() == &f && arrayNew(init->getInit())) return true;
    if (m->hasBody() && stored(m->getBody())) return true;
  }
  return false;
}
}  // namespace

std::optional<std::string> arrayOwnerProblem(const FieldDecl& f) {
  if (!allocatesArray(f) || arrayLength(f)) return std::nullopt;
  const auto shape = arrayShape(f);
  if (!shape) return shape.error();
  const auto proof = proveArrayMethods(f, **shape);
  if (!proof.failure.empty()) return proof.failure;
  return std::nullopt;
}

bool arrayAllowsEmptyTransfer(const FieldDecl& f) {
  auto* cache = ArrayOwnerCache::current_;
  if (cache && &cache->context_ == &f.getASTContext() && f.getParent()->isCompleteDefinition())
    return arrayLength(f) && cache->fields_.at(&f).allowsEmptyTransfer;
  bool allowed = false;
  return checkArray(f, nullptr, nullptr, &allowed) && allowed;
}
}  // namespace pork
