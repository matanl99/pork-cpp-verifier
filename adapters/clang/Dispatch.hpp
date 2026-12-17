#pragma once

// Dispatchande anrop: ett virtuellt anrop som inte går att avgöra statiskt
// (inte kvalificerat som Base::f(), inte på en final klass eller metod). Det
// kan nå vilken override som helst. Delas av LocalCheck (Stone: alla kända
// implementationer måste hålla, okända är ett antagande) och CTranslate
// (Silver: kräver gränssnittets kontrakt, finns inte än).

#include <clang/AST/ASTContext.h>
#include <clang/AST/DeclCXX.h>
#include <clang/AST/Expr.h>
#include <clang/AST/ExprCXX.h>
#include <clang/AST/ParentMapContext.h>

#include "StdFunction.hpp"

namespace pork {

// Klassen vars konstruktor eller destruktor kör `call` direkt i sin
// kropp (inte i initieringslistan, inte i en lambda), annars nullptr.
inline const clang::CXXRecordDecl* constructingClass(const clang::Stmt& call, clang::ASTContext& ctx) {
  using namespace clang;
  DynTypedNode node = DynTypedNode::create(call);
  for (;;) {
    DynTypedNodeList parents = ctx.getParents(node);
    if (parents.empty()) return nullptr;
    const DynTypedNode& p = parents[0];
    if (p.get<LambdaExpr>() != nullptr || p.get<BlockExpr>() != nullptr || p.get<CXXCtorInitializer>() != nullptr)
      return nullptr;
    if (const auto* fd = p.get<FunctionDecl>()) {
      if (!isa<CXXConstructorDecl>(fd) && !isa<CXXDestructorDecl>(fd)) return nullptr;
      const Stmt* body = fd->getBody();
      if (body == nullptr || node.get<Stmt>() != body) return nullptr;
      return cast<CXXMethodDecl>(fd)->getParent();
    }
    if (p.get<Decl>() != nullptr && p.get<VarDecl>() == nullptr) return nullptr;  // lokal klass m.m.
    node = p;
  }
}

// Ett virtuellt anrop på *this direkt i en konstruktors eller
// destruktors kropp. Den dynamiska typen är då klassen C vars konstruktor
// eller destruktor körs ([class.cdtor]/4), så anropet når C:s slutliga
// override, och inga overrides i härledda klasser. Gäller när den namngivna
// metoden är just den overriden och inte är ren (ett rent virtuellt anrop
// där är odefinierat och förblir dispatch, alltså underkänt).
inline bool constructionCall(const clang::CallExpr& call, const clang::CXXMethodDecl& md, const clang::Expr* object) {
  using namespace clang;
  if (!md.isVirtual() || md.isPureVirtual() || object == nullptr) return false;
  const Expr* o = object->IgnoreParenImpCasts();
  if (const auto* u = dyn_cast<UnaryOperator>(o); u != nullptr && u->getOpcode() == UO_Deref)
    o = u->getSubExpr()->IgnoreParenImpCasts();
  if (!isa<CXXThisExpr>(o)) return false;
  const CXXRecordDecl* c = constructingClass(call, md.getASTContext());
  if (c == nullptr) return false;
  const CXXMethodDecl* overrider = md.getCorrespondingMethodInClass(c);
  return overrider != nullptr && overrider->getCanonicalDecl() == md.getCanonicalDecl();
}

// `call` är anropet, `md` den anropade metoden och `object` objektuttrycket.
inline bool isDispatch(const clang::CallExpr& call, const clang::CXXMethodDecl& md, const clang::Expr* object) {
  using namespace clang;
  // STN-199: a call of a std::function reaches whatever was converted to it.
  if (stdFunctionCall(md)) return true;
  if (!md.isVirtual() || object == nullptr) return false;
  if (const auto* mc = dyn_cast<CXXMemberCallExpr>(&call))
    if (const auto* me = dyn_cast<MemberExpr>(mc->getCallee()->IgnoreParens()); me != nullptr && me->hasQualifier())
      return false;
  if (constructionCall(call, md, object)) return false;
  // HJ2 (granskning 2026-12-04): clang kan avvirtualisera till en annan
  // override än den namngivna (`static_cast<const B&>(d).get()` med D final).
  // Då körs inte `md`: behandla anropet som dispatch.
  const CXXMethodDecl* target = md.getDevirtualizedMethod(object, /*IsAppleKext=*/false);
  return target == nullptr || target->getCanonicalDecl() != md.getCanonicalDecl();
}

}  // namespace pork
