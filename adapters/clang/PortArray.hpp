#pragma once

// A port array (STN-51): a field `std::array<std::reference_wrapper<I>, N>`
// where I is an interface, used as N port references chosen by index. Shared
// by LocalCheck (Stone: which types and uses are allowed) and LoanCheck (the
// place an element refers to).
//
// The only uses of the array are `ports_[i].get()` and `ports_[i]` converted
// to I&, on a field of *this (portElement); anything else on it is rejected
// by LocalCheck, so the elements are not rebound outside the constructor.

#include <clang/AST/DeclCXX.h>
#include <clang/AST/DeclTemplate.h>
#include <clang/AST/Expr.h>
#include <clang/AST/ExprCXX.h>

#include <optional>

namespace pork {

// I for `std::array<std::reference_wrapper<I>, N>` (also const), else a null type.
inline clang::QualType portArrayTarget(clang::QualType t) {
  using namespace clang;
  if (t.isNull()) return {};
  const auto* arr = dyn_cast_or_null<ClassTemplateSpecializationDecl>(
      t.getNonReferenceType().getCanonicalType().getUnqualifiedType()->getAsCXXRecordDecl());
  if (arr == nullptr || arr->getSpecializedTemplate()->getQualifiedNameAsString() != "std::array" ||
      arr->getTemplateArgs().size() != 2 || arr->getTemplateArgs()[0].getKind() != TemplateArgument::Type)
    return {};
  const auto* wrap = dyn_cast_or_null<ClassTemplateSpecializationDecl>(
      arr->getTemplateArgs()[0].getAsType().getCanonicalType().getUnqualifiedType()->getAsCXXRecordDecl());
  if (wrap == nullptr || wrap->getSpecializedTemplate()->getQualifiedNameAsString() != "std::reference_wrapper" ||
      wrap->getTemplateArgs().size() != 1 || wrap->getTemplateArgs()[0].getKind() != TemplateArgument::Type)
    return {};
  return wrap->getTemplateArgs()[0].getAsType();
}

struct PortElement {
  const clang::FieldDecl* field;                  // the array field of *this
  const clang::CXXOperatorCallExpr* subscript;    // ports_[i]
  const clang::CXXMemberCallExpr* unwrap;         // .get() or the conversion to I&
  const clang::Expr* index() const { return subscript->getArg(1); }
};

// `ports_[i].get()` or `ports_[i]` converted to I&, where ports_ is a field of
// *this whose type has a portArrayTarget. Whether I is an interface is
// LocalCheck's question.
inline std::optional<PortElement> portElement(const clang::Expr* e) {
  using namespace clang;
  if (e == nullptr) return std::nullopt;
  const auto* unwrap = dyn_cast<CXXMemberCallExpr>(e->IgnoreParenImpCasts());
  const CXXMethodDecl* m = unwrap == nullptr ? nullptr : unwrap->getMethodDecl();
  if (m == nullptr || m->getParent()->getQualifiedNameAsString() != "std::reference_wrapper" ||
      !(m->getNameAsString() == "get" || isa<CXXConversionDecl>(m)))
    return std::nullopt;
  const auto* sub = dyn_cast<CXXOperatorCallExpr>(unwrap->getImplicitObjectArgument()->IgnoreParenImpCasts());
  if (sub == nullptr || sub->getOperator() != OO_Subscript || sub->getNumArgs() != 2) return std::nullopt;
  const auto* member = dyn_cast<MemberExpr>(sub->getArg(0)->IgnoreParenImpCasts());
  const auto* field = member == nullptr ? nullptr : dyn_cast<FieldDecl>(member->getMemberDecl());
  if (field == nullptr || !isa<CXXThisExpr>(member->getBase()->IgnoreParenImpCasts()) ||
      portArrayTarget(field->getType()).isNull())
    return std::nullopt;
  return PortElement{field, sub, unwrap};
}

}  // namespace pork
