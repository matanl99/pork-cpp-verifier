// STN-47: constrain proofs to floating-point semantics represented by Silver.
#pragma once
#include <clang/AST/ASTContext.h>
#include <clang/AST/ExprCXX.h>
#include <clang/AST/Attr.h>
#include <clang/Basic/TargetInfo.h>
#include <llvm/ADT/SmallPtrSet.h>

namespace pork {
inline bool localFloatingMode(const clang::Stmt* stmt) {
  if (!stmt) return false;
  if (const auto* block = llvm::dyn_cast<clang::CompoundStmt>(stmt); block && block->hasStoredFPFeatures())
    return true;
  if (const auto* op = llvm::dyn_cast<clang::BinaryOperator>(stmt); op && op->hasStoredFPFeatures())
    return true;
  for (const auto* child : stmt->children())
    if (localFloatingMode(child)) return true;
  return false;
}

inline const char* unsupportedFloatingMode(const clang::FunctionDecl& fd) {
  const auto& ctx = fd.getASTContext();
  const auto& opts = ctx.getLangOpts();
  if (opts.FastMath) return "-ffast-math";
  if (opts.NoHonorNaNs && opts.NoHonorInfs) return "-ffinite-math-only";
  if (opts.NoHonorNaNs) return "-fno-honor-nans";
  if (opts.NoHonorInfs) return "-fno-honor-infinities";
  if (opts.UnsafeFPMath) return "-funsafe-math-optimizations";
  if (opts.AllowFPReassoc) return "-fassociative-math";
  if (opts.NoSignedZero) return "-fno-signed-zeros";
  if (opts.AllowRecip) return "-freciprocal-math";
  if (opts.ApproxFunc) return "-fapprox-func";
  if (opts.RoundingMath) return "dynamic rounding (-frounding-math)";
  if (opts.getDefaultFPContractMode() == clang::LangOptions::FPM_Fast ||
      opts.getDefaultFPContractMode() == clang::LangOptions::FPM_FastHonorPragmas)
    return "-ffp-contract=fast";
  const auto& target = ctx.getTargetInfo();
  if (opts.getDefaultFPContractMode() != clang::LangOptions::FPM_Off &&
      (target.getTriple().getArch() != llvm::Triple::x86_64 || target.hasFeature("fma") || target.hasFeature("fma4") ||
       fd.hasAttr<clang::TargetAttr>() || fd.hasAttr<clang::TargetClonesAttr>()))
    return "floating-point contraction (FMA)";
  if (localFloatingMode(fd.getBody())) return "local floating-point pragma";
  return nullptr;
}

class FloatingUse {
 public:
  bool function(const clang::FunctionDecl& fd) {
    if (type(fd.getReturnType())) return true;
    for (const auto* p : fd.parameters())
      if (type(p->getType())) return true;
    if (const auto* c = llvm::dyn_cast<clang::CXXConstructorDecl>(&fd))
      for (const auto* i : c->inits())
        if (body(i->getInit())) return true;
    return body(fd.getBody());
  }

 private:
  llvm::SmallPtrSet<const clang::Type*, 16> seen_;
  bool type(clang::QualType t) {
    if (t.isNull() || t->isDependentType()) return false;
    t = t.getCanonicalType();
    if (!seen_.insert(t.getTypePtr()).second) return false;
    if (t->isFloatingType()) return true;
    if (t->isReferenceType() || t->isPointerType()) return type(t->getPointeeType());
    if (const auto* a = llvm::dyn_cast<clang::ArrayType>(t.getTypePtr())) return type(a->getElementType());
    if (const auto* rd = t->getAsCXXRecordDecl(); rd && rd->hasDefinition()) {
      for (const auto* f : rd->getDefinition()->fields())
        if (type(f->getType())) return true;
      for (const auto& b : rd->getDefinition()->bases())
        if (type(b.getType())) return true;
    }
    return false;
  }
  bool body(const clang::Stmt* s) {
    if (!s) return false;
    if (const auto* e = llvm::dyn_cast<clang::Expr>(s); e && type(e->getType())) return true;
    if (const auto* ds = llvm::dyn_cast<clang::DeclStmt>(s))
      for (const auto* d : ds->decls())
        if (const auto* v = llvm::dyn_cast<clang::VarDecl>(d); v && type(v->getType())) return true;
    for (const auto* child : s->children())
      if (body(child)) return true;
    return false;
  }
};
}
