#pragma once

// STN-203: a local pointer to a function that is given only the names of
// functions of the program (`int (*p)(int) = twice; ... p = thrice;`) and is
// otherwise only called (`p(x)`, `(*p)(x)`). Its targets are known: every
// function named in its initializer or an assignment. A call through it may
// reach any of them, so each is a callee of the function, and the call
// itself is a dispatch to them (Dispatch.hpp) for every rule that looks at
// what a call may change.

#include <clang/AST/ASTContext.h>
#include <clang/AST/Decl.h>
#include <clang/AST/DeclCXX.h>
#include <clang/AST/Expr.h>
#include <clang/AST/ParentMap.h>
#include <clang/Basic/SourceManager.h>

#include <algorithm>
#include <expected>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace pork {

// The function a name decays to (`f`, `&f`): a function that is not a
// non-static member. Otherwise nullptr.
inline const clang::FunctionDecl* namedFunctionOf(const clang::Expr* e) {
  using namespace clang;
  e = e->IgnoreParens();
  if (const auto* ic = dyn_cast<ImplicitCastExpr>(e); ic != nullptr && ic->getCastKind() == CK_FunctionToPointerDecay)
    e = ic->getSubExpr()->IgnoreParens();
  else if (const auto* u = dyn_cast<UnaryOperator>(e); u != nullptr && u->getOpcode() == UO_AddrOf)
    e = u->getSubExpr()->IgnoreParens();
  else
    return nullptr;
  const auto* dr = dyn_cast<DeclRefExpr>(e);
  const auto* fd = dr != nullptr ? dyn_cast<FunctionDecl>(dr->getDecl()) : nullptr;
  if (fd == nullptr) return nullptr;
  if (const auto* md = dyn_cast<CXXMethodDecl>(fd); md != nullptr && !md->isStatic()) return nullptr;
  return fd;
}

// A local variable (not a parameter, not static) of pointer-to-function
// type.
inline bool localFunctionPointer(const clang::VarDecl& v) {
  return !clang::isa<clang::ParmVarDecl>(v) && v.hasLocalStorage() && v.getType()->isFunctionPointerType();
}

// The local function pointer a call goes through (`p(x)` or `(*p)(x)`),
// or nullptr.
inline const clang::VarDecl* pointerCalleeOf(const clang::CallExpr& c) {
  using namespace clang;
  if (c.getDirectCallee() != nullptr) return nullptr;
  const Expr* e = c.getCallee()->IgnoreParens();
  if (const auto* ic = dyn_cast<ImplicitCastExpr>(e); ic != nullptr && ic->getCastKind() == CK_FunctionToPointerDecay) {
    const auto* u = dyn_cast<UnaryOperator>(ic->getSubExpr()->IgnoreParens());
    if (u == nullptr || u->getOpcode() != UO_Deref) return nullptr;
    e = u->getSubExpr()->IgnoreParens();
  }
  const auto* rv = dyn_cast<ImplicitCastExpr>(e);
  if (rv == nullptr || rv->getCastKind() != CK_LValueToRValue) return nullptr;
  const auto* dr = dyn_cast<DeclRefExpr>(rv->getSubExpr()->IgnoreParens());
  const auto* v = dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
  return v != nullptr && localFunctionPointer(*v) ? v : nullptr;
}

// The local function pointer an expression reads (`p` as an argument), or
// nullptr.
inline const clang::VarDecl* pointerValueOf(const clang::Expr* e) {
  using namespace clang;
  const auto* rv = dyn_cast<ImplicitCastExpr>(e->IgnoreParens());
  if (rv == nullptr || rv->getCastKind() != CK_LValueToRValue) return nullptr;
  const auto* dr = dyn_cast<DeclRefExpr>(rv->getSubExpr()->IgnoreParens());
  const auto* v = dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
  return v != nullptr && localFunctionPointer(*v) ? v : nullptr;
}

// The targets of a local function pointer of the STN-203 form, in the order
// they are named, or why it is not of that form.
inline std::expected<std::vector<const clang::FunctionDecl*>, std::string> pointerTargets(const clang::VarDecl& v) {
  using namespace clang;
  std::string name = "'" + v.getNameAsString() + "'";
  if (!localFunctionPointer(v)) return std::unexpected(name + " is not a local function pointer");
  if (v.getType().isVolatileQualified()) return std::unexpected(name + " is volatile");
  const auto* fn = dyn_cast_or_null<FunctionDecl>(v.getParentFunctionOrMethod());
  const Stmt* body = fn != nullptr ? fn->getBody() : nullptr;
  if (body == nullptr) return std::unexpected(name + " is not in a function body");
  std::vector<const FunctionDecl*> targets;
  const SourceManager& sm = v.getASTContext().getSourceManager();
  auto add = [&](const Expr* e) -> std::optional<std::string> {
    const FunctionDecl* f = e != nullptr ? namedFunctionOf(e) : nullptr;
    if (f == nullptr) return name + " is given something other than the name of a function";
    // [namespace.std]/6: the address of a standard library function is
    // unspecified (it may not exist).
    if (sm.isInSystemHeader(sm.getExpansionLoc(f->getLocation())))
      return name + " is given '" + f->getQualifiedNameAsString() + "', a function of the standard library";
    f = f->getCanonicalDecl();
    if (std::ranges::find(targets, f) == targets.end()) targets.push_back(f);
    return std::nullopt;
  };
  if (v.getInit() == nullptr) return std::unexpected(name + " is not initialized");
  if (auto r = add(v.getInit())) return std::unexpected(*r);
  ParentMap pm(const_cast<Stmt*>(body));
  auto parentOf = [&](const Stmt* s) -> const Stmt* { return pm.getParentIgnoreParens(const_cast<Stmt*>(s)); };
  std::optional<std::string> bad;
  std::function<void(const Stmt*)> visit = [&](const Stmt* s) {
    if (s == nullptr || bad) return;
    if (const auto* d = dyn_cast<DeclRefExpr>(s); d != nullptr && d->getDecl() == &v) {
      if (d->refersToEnclosingVariableOrCapture()) {
        bad = name + " is used in a lambda";
        return;
      }
      const Stmt* p = parentOf(d);
      // `p = f;` as a statement
      if (const auto* a = dyn_cast_or_null<BinaryOperator>(p);
          a != nullptr && a->getOpcode() == BO_Assign && a->getLHS()->IgnoreParens() == d) {
        if (isa_and_nonnull<Expr>(parentOf(a))) {
          bad = "the assignment to " + name + " is used as a value";
          return;
        }
        if (auto r = add(a->getRHS())) bad = r;
        return;
      }
      // `p(x)` or `(*p)(x)`
      if (const auto* rv = dyn_cast_or_null<ImplicitCastExpr>(p); rv != nullptr && rv->getCastKind() == CK_LValueToRValue) {
        const Stmt* q = parentOf(rv);
        if (const auto* c = dyn_cast_or_null<CallExpr>(q); c != nullptr && c->getCallee()->IgnoreParens() == rv) return;
        if (const auto* u = dyn_cast_or_null<UnaryOperator>(q); u != nullptr && u->getOpcode() == UO_Deref)
          if (const auto* decay = dyn_cast_or_null<ImplicitCastExpr>(parentOf(u));
              decay != nullptr && decay->getCastKind() == CK_FunctionToPointerDecay)
            if (const auto* c = dyn_cast_or_null<CallExpr>(parentOf(decay));
                c != nullptr && c->getCallee()->IgnoreParens() == decay)
              return;
        // `std::transform(b, e, o, p)`: an argument of a std function, which
        // gets a copy with the same targets. Whether that function may
        // take it (it calls it before it returns) is the caller's check.
        if (const auto* c = dyn_cast_or_null<CallExpr>(q); c != nullptr && c->getCallee()->IgnoreParens() != rv)
          if (const FunctionDecl* f = c->getDirectCallee();
              f != nullptr && sm.isInSystemHeader(sm.getExpansionLoc(f->getLocation())) &&
              std::ranges::any_of(c->arguments(), [&](const Expr* a) { return a->IgnoreParens() == rv; }))
            return;
      }
      bad = name + " is used other than to be called or assigned the name of a function";
      return;
    }
    for (const Stmt* k : s->children()) visit(k);
  };
  visit(body);
  if (bad) return std::unexpected(*bad);
  return targets;
}

}  // namespace pork
