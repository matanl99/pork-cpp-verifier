#pragma once

#include "LibraryOrigin.hpp"

#include <clang/AST/DeclTemplate.h>
#include <clang/AST/ExprCXX.h>

#include <optional>

namespace pork::library {

// std::data(c) can run arbitrary c.data(). Share the same restriction
// across trust, loan summaries and position tracking.
inline bool arrayData(const clang::FunctionDecl& f) {
  using namespace clang;
  if (!f.getIdentifier() || f.getName() != "data" || !inStdNamespace(f) || !systemDeclaration(f) ||
      f.getTemplateSpecializationKind() != TSK_ImplicitInstantiation || f.getNumParams() != 1 ||
      !f.getReturnType()->isPointerType() || !f.getParamDecl(0)->getType()->isLValueReferenceType())
    return false;
  QualType t = f.getParamDecl(0)->getType().getNonReferenceType();
  if (f.getASTContext().getAsConstantArrayType(t)) return true;
  const auto* a = llvm::dyn_cast_or_null<ClassTemplateSpecializationDecl>(t->getAsCXXRecordDecl());
  return a && a->getSpecializationKind() == TSK_ImplicitInstantiation && systemDeclaration(*a) &&
         a->getSpecializedTemplate()->getQualifiedNameAsString() == "std::array";
}

// `c.name()` with no arguments: the call, its method, the object c and the
// class template the method belongs to (null when its class is not a
// specialization). e is taken as it stands (the caller strips parentheses
// and casts as its rule says). Which templates, and which origin (std
// namespace, system header), count is the caller's.
struct MemberCall {
  const clang::CXXMemberCallExpr* call = nullptr;
  const clang::CXXMethodDecl* method = nullptr;
  const clang::Expr* object = nullptr;
  const clang::ClassTemplateSpecializationDecl* spec = nullptr;
};

inline std::optional<MemberCall> noArgumentCall(const clang::Expr* e, llvm::StringRef name) {
  using namespace clang;
  const auto* mc = llvm::dyn_cast_or_null<CXXMemberCallExpr>(e);
  const CXXMethodDecl* m = mc != nullptr ? mc->getMethodDecl() : nullptr;
  if (m == nullptr || mc->getNumArgs() != 0 || m->getIdentifier() == nullptr || m->getName() != name)
    return std::nullopt;
  return MemberCall{mc, m, mc->getImplicitObjectArgument(),
                    llvm::dyn_cast<ClassTemplateSpecializationDecl>(m->getParent())};
}

}  // namespace pork::library
