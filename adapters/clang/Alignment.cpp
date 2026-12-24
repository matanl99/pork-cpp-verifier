// STN-245: scalar loads and stores carry the field alignment. Escaping
// an address or passing a receiver requires the full type alignment.
#include "Alignment.hpp"
#include <clang/AST/ASTContext.h>
#include <clang/AST/ExprCXX.h>
#include <clang/AST/ParentMapContext.h>
#include <clang/AST/RecordLayout.h>

using namespace clang;
namespace pork {
namespace {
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
  const auto* bad = packedUse(fd.getBody());
  if (const auto* ctor = dyn_cast<CXXConstructorDecl>(&fd))
    for (const auto* init : ctor->inits())
      if (!bad) bad = packedUse(init->getInit());
  if (bad) return "packed field '" + bad->getNameAsString() + "' may be misaligned (STN-245)";
  return std::nullopt;
}
}
