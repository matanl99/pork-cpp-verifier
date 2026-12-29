#pragma once

#include "StdOutput.hpp"

namespace pork {

// STN-170: a discarded temporary file stream. The rvalue inserter can
// forward to an overload found by ADL, so check the inserted types too.
// Keep the arguments for the usual expression and side-effect checks.
inline const clang::CXXConstructExpr* temporaryFileOutput(const clang::Expr* e,
                                                           std::vector<const clang::Expr*>* args = nullptr) {
  using namespace clang;
  const bool chain = isa<CXXOperatorCallExpr>(e);
  while (const auto* op = dyn_cast<CXXOperatorCallExpr>(e)) {
    const auto* fd = op->getDirectCallee();
    if (op->getOperator() != OO_LessLess || op->getNumArgs() != 2 || !fd ||
        !library::systemDeclaration(*fd) || !library::inStdNamespace(*fd))
      return nullptr;
    const auto* arg = op->getArg(1)->IgnoreParenImpCasts();
    const auto* text = dyn_cast<StringLiteral>(arg);
    if (!arg->getType()->isArithmeticType() && !(text && text->isOrdinary())) return nullptr;
    if (args) args->push_back(op->getArg(1));
    e = op->getArg(0)->IgnoreParenImpCasts();
  }
  if (const auto* call = dyn_cast<CXXMemberCallExpr>(e)) {
    const auto* m = dyn_cast<MemberExpr>(call->getCallee()->IgnoreParens());
    const auto* md = m ? dyn_cast<CXXMethodDecl>(m->getMemberDecl()) : nullptr;
    if (chain || !md || m->isArrow() || !md->getIdentifier() || md->getName() != "put" ||
        !library::systemDeclaration(*md) || call->getNumArgs() != 1)
      return nullptr;
    if (args) args->push_back(call->getArg(0));
    e = m->getBase()->IgnoreParenImpCasts();
  }
  if (const auto* temp = dyn_cast<MaterializeTemporaryExpr>(e)) e = temp->getSubExpr()->IgnoreParens();
  if (const auto* cast = dyn_cast<CXXFunctionalCastExpr>(e)) {
    if (cast->getCastKind() != CK_ConstructorConversion) return nullptr;
    e = cast->getSubExpr()->IgnoreParens();
  }
  if (const auto* b = dyn_cast<CXXBindTemporaryExpr>(e)) e = b->getSubExpr()->IgnoreParens();
  const auto* ctor = dyn_cast<CXXConstructExpr>(e);
  if (!ctor || !library::systemDeclaration(*ctor->getConstructor()) ||
      localOutputStreamType(e->getType()) != "std::ofstream")
    return nullptr;
  const auto* rd = dyn_cast<ClassTemplateSpecializationDecl>(ctor->getConstructor()->getParent());
  if (!rd || !library::systemDeclaration(*rd) || rd->getTemplateArgs().size() != 2 ||
      rd->getTemplateArgs()[1].getKind() != TemplateArgument::Type)
    return nullptr;
  const auto* traits = dyn_cast_or_null<ClassTemplateSpecializationDecl>(
      rd->getTemplateArgs()[1].getAsType()->getAsCXXRecordDecl());
  if (!traits || !library::systemDeclaration(*traits) ||
      traits->getSpecializedTemplate()->getQualifiedNameAsString() != "std::char_traits" ||
      traits->getTemplateArgs().size() != 1 || traits->getTemplateArgs()[0].getKind() != TemplateArgument::Type ||
      traits->getTemplateArgs()[0].getAsType().getCanonicalType() != rd->getASTContext().CharTy)
    return nullptr;
  if (ctor->getNumArgs() == 0) return ctor;
  if (ctor->getNumArgs() != 2 || !isa<CXXDefaultArgExpr>(ctor->getArg(1))) return nullptr;
  const auto* path = dyn_cast<StringLiteral>(ctor->getArg(0)->IgnoreParenImpCasts());
  return path && path->isOrdinary() ? ctor : nullptr;
}

}  // namespace pork
