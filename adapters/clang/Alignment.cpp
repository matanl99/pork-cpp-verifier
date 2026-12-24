// STN-245: scalar loads and stores carry the field alignment. Escaping
// an address or passing a receiver requires the full type alignment.
#include "Alignment.hpp"
#include <clang/AST/Attr.h>
#include <clang/Basic/SourceManager.h>
#include <llvm/ADT/SmallPtrSet.h>
#include <clang/AST/ASTContext.h>
#include <clang/AST/ExprCXX.h>
#include <clang/AST/ParentMapContext.h>
#include <clang/AST/RecordLayout.h>

using namespace clang;
namespace pork {
namespace {
// STN-246: inspect aliases before canonicalization erases their promises.
struct AlignmentPromises {
  ASTContext& ctx;
  llvm::SmallPtrSet<const Type*, 16> seen;
  const char* problem = nullptr;

  void type(QualType t) {
    if (problem || t.isNull() || t->isDependentType() || !seen.insert(t.getTypePtr()).second) return;
    if (const auto* alias = dyn_cast<TypedefType>(t.getTypePtr())) {
      const auto* d = alias->getDecl();
      if (d->hasAttr<AlignValueAttr>()) problem = "align_value";
      if (d->hasAttr<AlignedAttr>() &&
          d->getMaxAlignment() > ctx.getTypeAlignIfKnown(d->getUnderlyingType().getCanonicalType()))
        problem = "aligned";
      return type(d->getUnderlyingType());
    }
    if (const auto* ts = dyn_cast<TemplateSpecializationType>(t.getTypePtr()))
      for (const auto& a : ts->template_arguments())
        if (a.getKind() == TemplateArgument::Type) type(a.getAsType());
    QualType next = t.getSingleStepDesugaredType(ctx);
    if (next != t) return type(next);
    if (t->isPointerType() || t->isReferenceType()) return type(t->getPointeeType());
    if (const auto* a = ctx.getAsArrayType(t)) return type(a->getElementType());
    if (const auto* fn = t->getAs<FunctionProtoType>()) {
      type(fn->getReturnType());
      for (QualType p : fn->param_types()) type(p);
    }
    const auto* rd = t->getAsCXXRecordDecl();
    if (!rd || !rd->hasDefinition() || ctx.getSourceManager().isInSystemHeader(rd->getLocation())) return;
    for (const auto* f : rd->getDefinition()->fields()) decl(f);
    for (const auto& b : rd->getDefinition()->bases()) type(b.getType());
  }

  void decl(const ValueDecl* d) {
    if (d->hasAttr<AlignValueAttr>()) problem = "align_value";
    type(d->getType());
  }

  void body(const Stmt* s) {
    if (!s || problem) return;
    if (const auto* ds = dyn_cast<DeclStmt>(s))
      for (const auto* d : ds->decls())
        if (const auto* v = dyn_cast<ValueDecl>(d)) decl(v);
    if (const auto* e = dyn_cast<Expr>(s)) type(e->getType());
    if (const auto* c = dyn_cast<ExplicitCastExpr>(s)) type(c->getTypeAsWritten());
    if (const auto* d = dyn_cast<DeclRefExpr>(s)) {
      decl(d->getDecl());
      for (const auto& a : d->template_arguments())
        if (a.getArgument().getKind() == TemplateArgument::Type) type(a.getArgument().getAsType());
    }
    for (const auto* child : s->children()) body(child);
  }
};

bool underaligned(const FieldDecl& f) {
  const auto* rd = f.getParent();
  if (!rd || !rd->isCompleteDefinition() || rd->isDependentContext() ||
      f.isBitField() || f.getType()->isReferenceType() || f.getType()->isDependentType()) return false;
  auto& ctx = f.getASTContext();
  const unsigned need = ctx.getTypeAlignIfKnown(f.getType().getCanonicalType());
  if (!need || need <= ctx.getCharWidth()) return false;
  const auto& layout = ctx.getASTRecordLayout(rd);
  return ctx.toBits(layout.getAlignment()) < need || layout.getFieldOffset(f.getFieldIndex()) % need;
}

bool valueAccess(const MemberExpr& m) {
  auto& ctx = m.getMemberDecl()->getASTContext();
  const Stmt* s = &m;
  while (true) {
    auto parents = ctx.getParents(*s);
    if (parents.size() != 1) return false;
    const auto* up = parents[0].get<Stmt>();
    if (!up) return false;
    if (const auto* c = dyn_cast<ImplicitCastExpr>(up))
      return c->getCastKind() == CK_LValueToRValue && m.getType()->isScalarType();
    if (isa<CompoundStmt>(up)) return true;
    if (const auto* b = dyn_cast<BinaryOperator>(up); b && b->isAssignmentOp() && b->getLHS() == s) {
      s = b;
      continue;
    }
    if (const auto* u = dyn_cast<UnaryOperator>(up); u && u->isIncrementDecrementOp()) {
      if (u->isPostfix()) return true;
      s = u;
      continue;
    }
    if (!isa<ParenExpr, ExprWithCleanups>(up)) return false;
    s = up;
  }
}

const FieldDecl* packedUse(const Stmt* s) {
  if (!s) return nullptr;
  if (const auto* m = dyn_cast<MemberExpr>(s)) {
    const auto* f = dyn_cast<FieldDecl>(m->getMemberDecl());
    if (f && underaligned(*f) && !valueAccess(*m)) return f;
  }
  for (const auto* child : s->children())
    if (const auto* bad = packedUse(child)) return bad;
  return nullptr;
}
}

std::optional<std::string> alignmentProblem(const FunctionDecl& fd) {
  AlignmentPromises promises{fd.getASTContext(), {}};
  for (const auto* d : fd.redecls()) {
    promises.type(d->getReturnType());
    for (const auto* p : d->parameters()) promises.decl(p);
  }
  if (const auto* m = dyn_cast<CXXMethodDecl>(&fd))
    promises.type(fd.getASTContext().getCanonicalTagType(m->getParent()));
  promises.body(fd.getBody());
  if (const auto* ctor = dyn_cast<CXXConstructorDecl>(&fd))
    for (const auto* init : ctor->inits()) promises.body(init->getInit());
  if (promises.problem) return std::string("unsupported alignment promise '") + promises.problem + "' (STN-246)";
  const auto* bad = packedUse(fd.getBody());
  if (const auto* ctor = dyn_cast<CXXConstructorDecl>(&fd))
    for (const auto* init : ctor->inits())
      if (!bad) bad = packedUse(init->getInit());
  if (bad) return "packed field '" + bad->getNameAsString() + "' may be misaligned (STN-245)";
  return std::nullopt;
}
}
