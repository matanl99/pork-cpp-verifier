#pragma once
#include "OwningField.hpp"

namespace pork {
// Silver translates only the original allocation, destruction and move
// protocols. This compatibility check has no bearing on the Stone verdict.
inline std::optional<std::string> silverOwnerProblem(const clang::FieldDecl& f) {
  using namespace clang;
  using namespace owning_detail;
  if (isa<ClassTemplateSpecializationDecl>(f.getParent()))
    return "its class is a template specialization";
  if (auto problem = ownerStructureProblem(f)) return problem;
  ASTContext& ctx = f.getASTContext();
  QualType pointee = f.getType().getCanonicalType()->getPointeeType();
  const auto* rd = cast<CXXRecordDecl>(f.getParent())->getDefinition();
  const auto* dtor = rd->getDestructor();
  std::string n = "'" + f.getNameAsString() + "'";
  OwningUses local;
  const ParmVarDecl* moveSelf = nullptr;
  for (const CXXMethodDecl* m : rd->methods()) {
    if (m->isDeleted()) continue;
    std::string mn = "'" + m->getNameAsString() + "'";
    if (m->isCopyAssignmentOperator()) return "its class is copyable (copy assignment)";
    if (m->isMoveAssignmentOperator() && m->isUserProvided() && m->doesThisDeclarationHaveABody())
      if (auto p = moveAssignProblem(*cast<CXXMethodDecl>(m), f, local)) return p;
    if (const auto* c = dyn_cast<CXXConstructorDecl>(m); c != nullptr && c->isCopyConstructor())
      return "its class is copyable (copy constructor)";
    if (!m->isUserProvided()) return "member function " + mn + " is not user-provided";
    if (!m->doesThisDeclarationHaveABody()) return "member function " + mn + " is not defined in the class";
  }

  for (const CXXMethodDecl* m : rd->methods()) {
    if (m->isDeleted()) continue;
    const auto* c = dyn_cast<CXXConstructorDecl>(m);
    if (c == nullptr || c->isDelegatingConstructor()) continue;
    moveSelf = c->isMoveConstructor() ? c->getParamDecl(0) : nullptr;
    const CXXCtorInitializer* mine = nullptr;
    for (const CXXCtorInitializer* i : c->inits())
      if (i->getMember() == &f) mine = i;
    std::string cn = "constructor '" + c->getQualifiedNameAsString() + "'";
    if (mine == nullptr || mine->getInit() == nullptr) {
      if (f.getInClassInitializer() == nullptr) return cn + " does not initialize " + n;
      continue;
    }
    const Expr* init = mine->getInit();
    if (!mine->isWritten()) {
      if (f.getInClassInitializer() == nullptr) return cn + " does not initialize " + n;
      continue;  // standardinitieraren nullptr
    }
    if (const CXXNewExpr* ne = plainNew(init, pointee, ctx)) {
      local.sanctioned.insert(ne);
      continue;
    }
    if (nullConstant(skipParens(init), ctx)) continue;
    if (const MemberExpr* from = exchangeFrom(init, f, moveSelf, ctx)) {
      local.sanctioned.insert(from);
      continue;
    }
    if (auto byHand = nulledByHand(*c, init, f, moveSelf, ctx); !byHand.empty()) {
      local.sanctioned.insert(byHand.begin(), byHand.end());
      continue;
    }
    return cn + " initializes " + n + " with something other than new " + pointee.getAsString() +
           ", nullptr or std::exchange(o." + f.getNameAsString() + ", nullptr) (or o." + f.getNameAsString() +
           " with 'o." + f.getNameAsString() + " = nullptr;' first in the body)";
  }

  // Användningar (f, d): initierarna och kropparna.
  unsigned deletes = 0;
  for (const CXXMethodDecl* m : rd->methods()) {
    if (m->isDeleted()) continue;
    UseScan scan(f, ctx, local);
    if (const auto* c = dyn_cast<CXXConstructorDecl>(m))
      for (const CXXCtorInitializer* i : c->inits())
        if (i->getInit() != nullptr && i->isWritten())
          if (auto p = scan.body(*m, i->getInit())) return p;
    if (auto p = scan.body(*m, m->getBody())) return p;
    if (isa<CXXDestructorDecl>(m)) deletes = scan.deletes;
  }
  // Standardinitierare i andra fält ser this->f.
  for (const FieldDecl* other : rd->fields())
    if (other != &f && other->getInClassInitializer() != nullptr) {
      UseScan scan(f, ctx, local);
      if (auto p = scan.body(*dtor, other->getInClassInitializer()))
        return n + " is used in a default member initializer";
    }
  if (deletes != 1) return "the destructor does not have 'delete " + f.getNameAsString() + ";' once as a statement of its body";
  return std::nullopt;
}

}  // namespace pork
