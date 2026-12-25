#pragma once

// STN-203: a local pointer to a function that is given only the names of
// functions of the program (`int (*p)(int) = twice; ... p = thrice;`) and is
// otherwise only called (`p(x)`, `(*p)(x)`). Its targets are known: every
// function named in its initializer or an assignment. A call through it may
// reach any of them, so each is a callee of the function, and the call
// itself is a dispatch to them (Dispatch.hpp) for every rule that looks at
// what a call may change.

#include "PorkHeader.hpp"
#include "LibraryOrigin.hpp"

#include <clang/AST/ASTContext.h>
#include <clang/AST/Decl.h>
#include <clang/AST/DeclCXX.h>
#include <clang/AST/DeclTemplate.h>
#include <clang/AST/Expr.h>
#include <clang/AST/ParentMap.h>
#include <clang/AST/RecursiveASTVisitor.h>
#include <clang/Basic/SourceManager.h>

#include <algorithm>
#include <expected>
#include <functional>
#include <optional>
#include <set>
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

// A local variable (not static) of pointer-to-function type, or such a
// parameter of a free function (STN-223: its targets are the functions the
// calls in the unit give it).
inline bool localFunctionPointer(const clang::VarDecl& v) {
  using namespace clang;
  if (!v.getType()->isFunctionPointerType() || !v.hasLocalStorage()) return false;
  if (const auto* p = dyn_cast<ParmVarDecl>(&v)) {
    const auto* fn = dyn_cast_or_null<FunctionDecl>(p->getParentFunctionOrMethod());
    return fn != nullptr && !isa<CXXMethodDecl>(fn) && fn->getTemplatedKind() == FunctionDecl::TK_NonTemplate;
  }
  return true;
}

// STN-234: a function pointer parameter of a free function (not a member,
// not a template) with external linkage: another file may call it, so its
// targets are not known. The function requires that each is a Stone
// function that does not throw; every call pork sees is checked for it.
inline bool openFunctionPointer(const clang::VarDecl& v) {
  using namespace clang;
  const auto* p = dyn_cast<ParmVarDecl>(&v);
  if (p == nullptr || !localFunctionPointer(v)) return false;
  const auto* fn = dyn_cast_or_null<FunctionDecl>(p->getParentFunctionOrMethod());
  return fn != nullptr && fn->isExternallyVisible();
}

// STN-234: parameter i of callee (any declaration of it) is an open
// function pointer parameter.
inline const clang::ParmVarDecl* openParameterAt(const clang::FunctionDecl& callee, unsigned i) {
  const clang::FunctionDecl* d = callee.getDefinition() != nullptr ? callee.getDefinition() : &callee;
  if (i >= d->getNumParams()) return nullptr;
  const clang::ParmVarDecl* p = d->getParamDecl(i);
  return p->getType()->isFunctionPointerType() && openFunctionPointer(*p) ? p : nullptr;
}

// STN-223: every body in the unit, for the calls of a function.
inline void forEachBody(const clang::DeclContext& dc, const std::function<void(const clang::Stmt*)>& f) {
  using namespace clang;
  const SourceManager& sm = cast<Decl>(dc).getASTContext().getSourceManager();
  for (const Decl* d : dc.decls()) {
    if (d->getLocation().isValid() && pork::library::systemLocation(sm, sm.getExpansionLoc(d->getLocation()))) continue;
    if (const auto* fd = dyn_cast<FunctionDecl>(d); fd != nullptr && fd->doesThisDeclarationHaveABody())
      f(fd->getBody());
    if (const auto* ft = dyn_cast<FunctionTemplateDecl>(d))
      for (const FunctionDecl* s : ft->specializations())
        if (s->doesThisDeclarationHaveABody()) f(s->getBody());
    if (const auto* inner = dyn_cast<DeclContext>(d); inner != nullptr && !isa<FunctionDecl>(d))
      forEachBody(*inner, f);
    if (const auto* fd = dyn_cast<FunctionDecl>(d))
      for (const ParmVarDecl* p : fd->parameters())
        if (p->hasDefaultArg() && !p->hasUninstantiatedDefaultArg() && !p->hasUnparsedDefaultArg())
          f(p->getDefaultArg());
    // initializers outside a body: a variable, a default member
    // initializer, a constructor's member initializers
    if (const auto* vd = dyn_cast<VarDecl>(d); vd != nullptr && vd->getInit() != nullptr && !vd->isLocalVarDecl())
      f(vd->getInit());
    if (const auto* fdl = dyn_cast<FieldDecl>(d); fdl != nullptr && fdl->hasInClassInitializer())
      f(fdl->getInClassInitializer());
    if (const auto* ctor = dyn_cast<CXXConstructorDecl>(d); ctor != nullptr && ctor->doesThisDeclarationHaveABody())
      for (const CXXCtorInitializer* i : ctor->inits())
        if (i->isWritten()) f(i->getInit());
  }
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

inline std::optional<std::string> pointerUseProblem(
    const clang::VarDecl& v, const clang::Stmt& bodyStmt,
    const std::function<std::optional<std::string>(const clang::Expr*)>& add);

// The targets of a local function pointer of the STN-203 form, in the order
// they are named, or why it is not of that form.
inline std::expected<std::vector<const clang::FunctionDecl*>, std::string> pointerTargets(
    const clang::VarDecl& v, std::set<const clang::VarDecl*>& visiting);

inline std::expected<std::vector<const clang::FunctionDecl*>, std::string> pointerTargets(const clang::VarDecl& v) {
  std::set<const clang::VarDecl*> visiting;
  return pointerTargets(v, visiting);
}

inline std::expected<std::vector<const clang::FunctionDecl*>, std::string> pointerTargets(
    const clang::VarDecl& v, std::set<const clang::VarDecl*>& visiting) {
  using namespace clang;
  std::string name = "'" + v.getNameAsString() + "'";
  if (!localFunctionPointer(v)) return std::unexpected(name + " is not a local function pointer");
  visiting.insert(&v);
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
    if (pork::library::systemLocation(sm, sm.getExpansionLoc(f->getLocation())))
      return name + " is given '" + f->getQualifiedNameAsString() + "', a function of the standard library";
    f = f->getCanonicalDecl();
    if (std::ranges::find(targets, f) == targets.end()) targets.push_back(f);
    return std::nullopt;
  };
  if (const auto* param = dyn_cast<ParmVarDecl>(&v)) {
    // STN-223: the argument of every call of the function in the unit: the
    // name of a function, or a pointer of this form (a local, or a
    // parameter of the caller passing its own on). The function shall be
    // only called.
    // Only with internal linkage (static, an anonymous namespace): a
    // function another unit may call may be given other functions there.
    if (fn->isExternallyVisible())
      return std::unexpected(name + " is a parameter of '" + fn->getNameAsString() +
                             "', which another file may call with other functions: make it static or put it in an "
                             "anonymous namespace");
    const FunctionDecl* canon = fn->getCanonicalDecl();
    const unsigned at = param->getFunctionScopeIndex();
    std::optional<std::string> bad;
    unsigned calls = 0;
    std::function<void(const Stmt*, const Stmt*)> scan = [&](const Stmt* s, const Stmt*) {
      if (s == nullptr || bad) return;
      if (const auto* ds = dyn_cast<DeclStmt>(s))  // a local class
        for (const Decl* d : ds->decls())
          if (const auto* dc = dyn_cast<DeclContext>(d))
            forEachBody(*dc, [&](const Stmt* b) { scan(b, nullptr); });
      if (const auto* c = dyn_cast<CallExpr>(s)) {
        const FunctionDecl* f = c->getDirectCallee();
        if (f != nullptr && f->getCanonicalDecl() == canon) {
          ++calls;
          if (at >= c->getNumArgs()) {
            bad = name + " has no argument in a call";
            return;
          }
          const Expr* a = c->getArg(at);
          if (namedFunctionOf(a) != nullptr) {
            if (auto r = add(a)) bad = r;
          } else if (const VarDecl* other = pointerValueOf(a)) {
            if (!visiting.contains(other)) {
              auto t = pointerTargets(*other, visiting);
              if (!t) {
                bad = name + " is given '" + other->getNameAsString() + "', and " + t.error();
                return;
              }
              for (const FunctionDecl* g : *t)
                if (std::ranges::find(targets, g) == targets.end()) targets.push_back(g);
            }
          } else {
            bad = name + " is given something other than the name of a function by a call";
            return;
          }
          // the arguments may call it again
          for (const Expr* x : c->arguments()) scan(x, c);
          return;
        }
      }
      for (const Stmt* k : s->children()) scan(k, s);
    };
    forEachBody(*v.getASTContext().getTranslationUnitDecl(), [&](const Stmt* b) { scan(b, nullptr); });
    if (bad) return std::unexpected(*bad);
    // Anything else that names the function (its address taken) could give
    // it other targets. Counted over the whole unit with clang's own walk,
    // template instantiations included: a call the scan above missed is a
    // name it did not count, and the parameter is rejected.
    unsigned names = 0;
    struct Names : RecursiveASTVisitor<Names> {
      const FunctionDecl* canon;
      unsigned& n;
      Names(const FunctionDecl* c, unsigned& k) : canon(c), n(k) {}
      bool shouldVisitTemplateInstantiations() const { return true; }
      bool shouldVisitImplicitCode() const { return true; }
      bool VisitDeclRefExpr(DeclRefExpr* d) {
        if (const auto* f = dyn_cast<FunctionDecl>(d->getDecl()); f != nullptr && f->getCanonicalDecl() == canon) ++n;
        return true;
      }
    } counter(canon, names);
    counter.TraverseDecl(const_cast<TranslationUnitDecl*>(v.getASTContext().getTranslationUnitDecl()));
    if (names != calls)
      return std::unexpected("'" + fn->getNameAsString() + "' is used other than to be called, so " + name +
                             " may be given other functions");
    if (calls == 0) return std::unexpected(name + " is given no function by a call in this unit");
  } else {
    if (v.getInit() == nullptr) return std::unexpected(name + " is not initialized");
    if (auto r = add(v.getInit())) return std::unexpected(*r);
  }
  if (auto bad = pointerUseProblem(v, *body, add)) return std::unexpected(*bad);
  return targets;
}

// STN-203, STN-223, STN-234: how the pointer v is used in body: called,
// assigned the name of a function (`add` takes the right-hand side), passed
// to a function of the program whose parameter is of this form or to a std
// function, or named by PORK_DEPENDS. Why not, or nullopt.
inline std::optional<std::string> pointerUseProblem(
    const clang::VarDecl& v, const clang::Stmt& bodyStmt,
    const std::function<std::optional<std::string>(const clang::Expr*)>& add) {
  using namespace clang;
  std::string name = "'" + v.getNameAsString() + "'";
  const Stmt* body = &bodyStmt;
  const SourceManager& sm = v.getASTContext().getSourceManager();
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
      // PORK_DEPENDS names it (BRZ-1): no use of its value.
      const Stmt* up = p;
      while (const auto* nc = dyn_cast_or_null<ImplicitCastExpr>(up)) {
        if (nc->getCastKind() != CK_NoOp) break;
        up = parentOf(nc);
      }
      if (const auto* c = dyn_cast_or_null<CallExpr>(up))
        if (const FunctionDecl* f = c->getDirectCallee();
            f != nullptr && (hasAnnotation(*f, Annotation::depends) || hasAnnotation(*f, Annotation::dependsResult)))
          return;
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
        // STN-223: an argument of a function of the unit whose parameter is
        // of this form: its targets include these (pointerTargets there).
        // STN-234: or of a function with external linkage, defined here or
        // not, whose parameter's targets are not known: the caller's check
        // (Checker::callArgument) requires each to be Stone and not throw.
        if (const auto* c = dyn_cast_or_null<CallExpr>(q); c != nullptr && c->getCallee()->IgnoreParens() != rv)
          if (const FunctionDecl* f = c->getDirectCallee();
              f != nullptr && !pork::library::systemLocation(sm, sm.getExpansionLoc(f->getLocation())))
            for (unsigned k = 0; k < c->getNumArgs() && k < f->getNumParams(); ++k)
              if (c->getArg(k)->IgnoreParens() == rv &&
                  ((f->getDefinition() != nullptr && localFunctionPointer(*f->getDefinition()->getParamDecl(k))) ||
                   openParameterAt(*f, k) != nullptr))
                return;
        // `std::transform(b, e, o, p)`: an argument of a std function, which
        // gets a copy with the same targets. Whether that function may
        // take it (it calls it before it returns) is the caller's check.
        if (const auto* c = dyn_cast_or_null<CallExpr>(q); c != nullptr && c->getCallee()->IgnoreParens() != rv)
          if (const FunctionDecl* f = c->getDirectCallee();
              f != nullptr && pork::library::systemLocation(sm, sm.getExpansionLoc(f->getLocation())) &&
              std::ranges::any_of(c->arguments(), [&](const Expr* a) { return a->IgnoreParens() == rv; }))
            return;
      }
      bad = name + " is used other than to be called or assigned the name of a function";
      return;
    }
    for (const Stmt* k : s->children()) visit(k);
  };
  visit(body);
  return bad;
}

// STN-234: why the uses of an open function pointer parameter are not of the
// form (called, passed on, never assigned), or nullopt.
inline std::optional<std::string> openPointerProblem(const clang::VarDecl& v) {
  using namespace clang;
  const auto* fn = dyn_cast_or_null<FunctionDecl>(v.getParentFunctionOrMethod());
  const Stmt* body = fn != nullptr ? fn->getBody() : nullptr;
  if (body == nullptr) return "'" + v.getNameAsString() + "' is not in a function body";
  if (v.getType().isVolatileQualified()) return "'" + v.getNameAsString() + "' is volatile";
  return pointerUseProblem(v, *body, [&](const Expr* rhs) -> std::optional<std::string> {
    // The hint is a form this rule accepts: a local copy would be used as
    // a value, so the chosen function is called where it is chosen.
    std::string chosen = "the function";
    if (const auto* d = dyn_cast_or_null<DeclRefExpr>(rhs != nullptr ? rhs->IgnoreParenImpCasts() : nullptr))
      if (const auto* g = dyn_cast<FunctionDecl>(d->getDecl())) chosen = "'" + g->getNameAsString() + "'";
    std::string name = "'" + v.getNameAsString() + "'";
    return name + " is assigned in '" + fn->getNameAsString() + "', whose callers give it the function (call " +
           chosen + " where it is chosen and " + name + " where it is not)";
  });
}

}  // namespace pork
