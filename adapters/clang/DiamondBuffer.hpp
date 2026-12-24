#pragma once

#include "Span.hpp"
#include <clang/AST/ASTContext.h>

namespace pork {

// DIA-1: the only change of signature is one dynamic read-only span in
// place of an observing pointer and a size_t count. Keep the return scalar.
inline clang::QualType diamondBufferElement(const clang::FunctionDecl& f) {
  using namespace clang;
  if (isa<CXXMethodDecl>(f) || f.isVariadic() || !f.getReturnType()->isIntegerType()) return {};
  QualType element;
  if (f.getNumParams() == 1) {
    QualType t = f.getParamDecl(0)->getType();
    const auto* span = constSpanSpec(t);
    if (!span || t->isReferenceType() || t.isVolatileQualified()) return {};
    element = span->getTemplateArgs()[0].getAsType();
  } else if (f.getNumParams() == 2) {
    const auto& ctx = f.getASTContext();
    QualType p = f.getParamDecl(0)->getType(), n = f.getParamDecl(1)->getType();
    if (!p->isPointerType() || p.isVolatileQualified() || n.isVolatileQualified() ||
        !ctx.hasSameUnqualifiedType(n, ctx.getSizeType())) return {};
    element = p->getPointeeType();
  } else return {};
  if (!element.isConstQualified() || element.isVolatileQualified() || !element->isIntegerType()) return {};
  return element;
}

inline bool diamondBufferPair(const clang::FunctionDecl& impl, const clang::FunctionDecl& ref) {
  const auto& ctx = impl.getASTContext();
  if (impl.getNumParams() != 1 || ref.getNumParams() != 2 ||
      !ctx.hasSameType(impl.getReturnType(), ref.getReturnType())) return false;
  auto a = diamondBufferElement(impl), b = diamondBufferElement(ref);
  return !a.isNull() && !b.isNull() && ctx.hasSameType(a, b);
}

}  // namespace pork
