#pragma once

// STN-264, SLV-241: a std::function parameter (by value or const&) of a
// free function (not a member, not a template) with internal linkage, whose
// targets are known in the unit: every call of the function gives it a
// lambda, the name of a function, nullptr, the default, a local
// std::function of SLV-174 or such a parameter of the caller passed on, and
// the function only calls it, tests it or passes it on to such a parameter.

#include "FunctionPointer.hpp"
#include "StdFunction.hpp"
#include "StdFunctionLocals.hpp"
#include "LibraryOrigin.hpp"

#include <clang/AST/ASTContext.h>
#include <clang/AST/ExprCXX.h>
#include <clang/AST/RecursiveASTVisitor.h>

#include <algorithm>
#include <expected>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace pork {

// What an argument for such a parameter is: a target or empty (source), a
// local std::function of the caller (source.copy), or a parameter of the
// caller of this kind passed on (param).
struct StdFunctionArgument {
  StdFunctionSource source;
  const clang::ParmVarDecl* param = nullptr;
};

inline std::expected<StdFunctionArgument, std::string> stdFunctionArgumentOf(const clang::ParmVarDecl& p,
                                                                             const clang::Expr* arg) {
  using namespace clang;
  std::string name = "'" + p.getNameAsString() + "'";
  StdFunctionArgument out;
  const Expr* e = peelTemporary(arg);
  if (const auto* fc = dyn_cast<CXXFunctionalCastExpr>(e)) e = peelTemporary(fc->getSubExpr());
  if (const auto* ce = dyn_cast<CXXConstructExpr>(e)) {
    if (ce->getNumArgs() == 0) return out;  // `{}`: empty
    if (ce->getNumArgs() == 1 && stdFunctionConversion(*ce->getConstructor()) != nullptr) {
      const Expr* c = peelTemporary(ce->getArg(0));
      if (const auto* le = dyn_cast<LambdaExpr>(c)) {
        out.source.lambda = le;
        return out;
      }
      const FunctionDecl* f = namedFunctionOf(c);
      if (const auto* dr = dyn_cast<DeclRefExpr>(c); f == nullptr && dr != nullptr) f = dyn_cast<FunctionDecl>(dr->getDecl());
      if (f != nullptr && !isa<CXXMethodDecl>(f)) {
        out.source.fn = f->getCanonicalDecl();
        return out;
      }
      return std::unexpected(name + " is given a callable that is neither a lambda nor the name of a function");
    }
    if (ce->getNumArgs() == 1 && ce->getConstructor()->isCopyOrMoveConstructor()) e = peelTemporary(ce->getArg(0));
    else if (ce->getNumArgs() == 1 && isa<CXXNullPtrLiteralExpr>(peelTemporary(ce->getArg(0)))) return out;
    else return std::unexpected(name + " is given a std::function made in a way that is not followed yet");
  }
  const auto* dr = dyn_cast<DeclRefExpr>(e->IgnoreParenImpCasts());
  const auto* v = dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
  if (v != nullptr && !dr->refersToEnclosingVariableOrCapture() &&
      p.getASTContext().hasSameType(v->getType().getNonReferenceType().getUnqualifiedType(),
                                    p.getType().getNonReferenceType().getUnqualifiedType())) {
    if (stdFunctionLocalVar(*v)) {
      out.source.copy = v;
      return out;
    }
    if (const ParmVarDecl* q = stdFunctionParameter(*v)) {
      out.param = q;
      return out;
    }
  }
  return std::unexpected(name + " is given a std::function other than a local one or a parameter passed on");
}

// Why a target cannot be held by a std::function of the signature sig, or
// nullopt (SLV-174's checks).
inline std::optional<std::string> stdFunctionTargetProblem(const StdFunctionTarget& t, const clang::CXXMethodDecl& sig) {
  using namespace clang;
  if (t.fn != nullptr) {
    const FunctionDecl* def = t.fn->getDefinition() != nullptr ? t.fn->getDefinition() : t.fn;
    return sameStdFunctionSignature(*def, sig, "'" + t.fn->getNameAsString() + "'");
  }
  const CXXMethodDecl* op = t.lambda->getCallOperator();
  if (op == nullptr || t.lambda->getLambdaClass()->isGenericLambda()) return "a generic lambda in a std::function (not followed yet)";
  if (mutableCallOperator(*op)) return "a mutable lambda in a std::function (not followed yet)";
  if (auto r = sameStdFunctionSignature(*op, sig, "a lambda")) return r;
  for (const LambdaCapture& cap : t.lambda->captures())
    if (!cap.capturesVariable()) return "a lambda that captures this in a std::function (not followed yet)";
  return std::nullopt;
}

struct StdFunctionParamTargets {
  std::vector<StdFunctionTarget> targets;
  bool mayBeEmpty = false;  // a call may give it an empty std::function
};

// The local std::function groups of a function, computed once per call of
// stdFunctionParamTargets.
using StdFunctionLocalsCache = std::map<const clang::FunctionDecl*, std::map<const clang::VarDecl*, std::shared_ptr<StdFunctionGroup>>>;

inline std::expected<StdFunctionParamTargets, std::string> stdFunctionParamTargets(
    const clang::ParmVarDecl& p, std::set<const clang::ParmVarDecl*>& visiting, StdFunctionLocalsCache& locals);

// STN-264: the targets of a std::function parameter, in the order the
// unit's calls give them, or why they are not known.
inline std::expected<StdFunctionParamTargets, std::string> stdFunctionParamTargets(const clang::ParmVarDecl& p) {
  std::set<const clang::ParmVarDecl*> visiting;
  StdFunctionLocalsCache locals;
  return stdFunctionParamTargets(p, visiting, locals);
}

inline std::expected<StdFunctionParamTargets, std::string> stdFunctionParamTargets(
    const clang::ParmVarDecl& p, std::set<const clang::ParmVarDecl*>& visiting, StdFunctionLocalsCache& locals) {
  using namespace clang;
  std::string name = "'" + p.getNameAsString() + "'";
  if (stdFunctionParameter(p) == nullptr) return std::unexpected(name + " is not a std::function parameter of a free function");
  visiting.insert(&p);
  const auto* fn = cast<FunctionDecl>(p.getParentFunctionOrMethod());
  if (fn->isExternallyVisible())
    return std::unexpected(name + " is a parameter of '" + fn->getNameAsString() +
                           "', which another file may call with other callables: make it static or put it in an "
                           "anonymous namespace");
  const Stmt* body = fn->getBody();
  if (body == nullptr) return std::unexpected(name + " is not in a function body");
  const auto* rd = stdFunctionClass(p.getType().getNonReferenceType()->getAsCXXRecordDecl());
  const CXXMethodDecl* sig = rd != nullptr ? stdFunctionCallOperator(*rd) : nullptr;
  if (sig == nullptr) return std::unexpected(name + " is a std::function without a call operator");
  StdFunctionParamTargets out;
  std::optional<std::string> bad;
  auto add = [&](const StdFunctionTarget& t) {
    if (std::ranges::any_of(out.targets, [&](const StdFunctionTarget& u) { return u.fn == t.fn && u.lambda == t.lambda; }))
      return;
    if (auto r = stdFunctionTargetProblem(t, *sig)) {
      if (!bad) bad = *r;
      return;
    }
    out.targets.push_back(t);
  };
  // Every call of the function in the unit: its argument for p.
  const FunctionDecl* canon = fn->getCanonicalDecl();
  const unsigned at = p.getFunctionScopeIndex();
  unsigned calls = 0;
  std::function<void(const Stmt*)> scan = [&](const Stmt* s) {
    if (s == nullptr || bad) return;
    if (const auto* ds = dyn_cast<DeclStmt>(s))  // a local class
      for (const Decl* d : ds->decls())
        if (const auto* dc = dyn_cast<DeclContext>(d)) forEachBody(*dc, [&](const Stmt* b) { scan(b); });
    if (const auto* c = dyn_cast<CallExpr>(s); c != nullptr && c->getDirectCallee() != nullptr &&
                                               c->getDirectCallee()->getCanonicalDecl() == canon) {
      ++calls;
      if (at >= c->getNumArgs()) {
        bad = name + " has no argument in a call";
        return;
      }
      auto a = stdFunctionArgumentOf(p, c->getArg(at));
      if (!a) {
        bad = a.error();
        return;
      }
      if (a->source.copy != nullptr) {
        const VarDecl* w = a->source.copy;
        const auto* owner = dyn_cast_or_null<FunctionDecl>(w->getParentFunctionOrMethod());
        if (owner == nullptr) {
          bad = name + " is given '" + w->getNameAsString() + "', which is not in a function";
          return;
        }
        auto it = locals.find(owner);
        if (it == locals.end()) it = locals.emplace(owner, stdFunctionLocals(*owner, true)).first;
        auto g = it->second.find(w);
        if (g == it->second.end() || !g->second->reason.empty()) {
          bad = name + " is given '" + w->getNameAsString() + "', and " +
                (g == it->second.end() ? std::string("its values are not seen") : g->second->reason);
          return;
        }
        for (const StdFunctionTarget& t : g->second->targets) add(t);
        out.mayBeEmpty = out.mayBeEmpty || g->second->mayBeEmpty;
      } else if (a->param != nullptr) {
        if (!visiting.contains(a->param)) {
          auto t = stdFunctionParamTargets(*a->param, visiting, locals);
          if (!t) {
            bad = name + " is given '" + a->param->getNameAsString() + "', and " + t.error();
            return;
          }
          for (const StdFunctionTarget& u : t->targets) add(u);
          out.mayBeEmpty = out.mayBeEmpty || t->mayBeEmpty;
        }
      } else if (a->source.fn == nullptr && a->source.lambda == nullptr) {
        out.mayBeEmpty = true;
      } else {
        add(StdFunctionTarget{a->source.fn, a->source.lambda});
      }
      // the arguments may call it again
      for (const Expr* x : c->arguments()) scan(x);
      return;
    }
    for (const Stmt* k : s->children()) scan(k);
  };
  forEachBody(*p.getASTContext().getTranslationUnitDecl(), [&](const Stmt* b) { scan(b); });
  if (bad) return std::unexpected(*bad);
  // Anything else that names the function (its address taken) could give
  // it other callables: the names in the unit, template instantiations
  // included, shall be its calls.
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
  counter.TraverseDecl(const_cast<TranslationUnitDecl*>(p.getASTContext().getTranslationUnitDecl()));
  if (names != calls)
    return std::unexpected("'" + fn->getNameAsString() + "' is used other than to be called, so " + name +
                           " may be given other callables");
  if (calls == 0) return std::unexpected(name + " is given no callable by a call in this unit");
  // In the body p is only called, tested (operator bool) or passed on to a
  // parameter of this kind.
  std::set<const DeclRefExpr*> used;
  std::vector<const DeclRefExpr*> refs;
  std::function<void(const Stmt*)> walk = [&](const Stmt* s) {
    if (s == nullptr) return;
    if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(s); oc != nullptr && oc->getOperator() == OO_Call &&
                                                          oc->getNumArgs() >= 1)
      if (const auto* md = dyn_cast_or_null<CXXMethodDecl>(oc->getDirectCallee());
          md != nullptr && stdFunctionClass(md->getParent()) != nullptr)
        if (const auto* dr = dyn_cast<DeclRefExpr>(oc->getArg(0)->IgnoreParenImpCasts())) used.insert(dr);
    if (const auto* mc = dyn_cast<CXXMemberCallExpr>(s))
      if (const auto* cd = dyn_cast_or_null<CXXConversionDecl>(mc->getMethodDecl());
          cd != nullptr && stdFunctionClass(cd->getParent()) != nullptr && cd->getConversionType()->isBooleanType())
        if (const auto* dr = dyn_cast<DeclRefExpr>(mc->getImplicitObjectArgument()->IgnoreParenImpCasts()))
          used.insert(dr);
    if (const auto* c = dyn_cast<CallExpr>(s))
      for (unsigned k = 0; k < c->getNumArgs(); ++k)
        if (const DeclRefExpr* dr = stdFunctionPassedOn(*c, k)) used.insert(dr);
    if (const auto* dr = dyn_cast<DeclRefExpr>(s); dr != nullptr && dr->getDecl() == &p) refs.push_back(dr);
    for (const Stmt* k : s->children()) walk(k);
  };
  walk(body);
  for (const DeclRefExpr* dr : refs) {
    if (dr->refersToEnclosingVariableOrCapture()) return std::unexpected(name + " is used in a lambda");
    if (!used.contains(dr))
      return std::unexpected(name + " is used other than called, tested or passed on to such a parameter");
  }
  if (bad) return std::unexpected(*bad);
  return out;
}

}  // namespace pork
