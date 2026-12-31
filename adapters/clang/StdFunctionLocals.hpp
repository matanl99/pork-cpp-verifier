#pragma once

// SLV-174, BRZ-10: the local std::function objects of a function whose
// values are all seen in it. Each is declared, assigned, copied to another
// such local, called, tested (operator bool) or given to std::transform or
// std::for_each, and given only function names, lambdas, nullptr, the
// default or such a local. The locals a copy joins share one list of
// targets (a group). With passOn (SLV-241) a local may also be handed to a
// std::function parameter of a function of the program.

#include "FunctionPointer.hpp"
#include "MutableLambda.hpp"
#include "StdFunction.hpp"
#include "LibraryOrigin.hpp"

#include <clang/AST/ASTContext.h>
#include <clang/AST/ExprCXX.h>
#include <clang/AST/StmtVisitor.h>

#include <expected>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace pork {

struct StdFunctionTarget {
  const clang::FunctionDecl* fn = nullptr;   // a function name (canonical)
  const clang::LambdaExpr* lambda = nullptr;  // or a lambda
};

struct StdFunctionSource {
  const clang::FunctionDecl* fn = nullptr;
  const clang::LambdaExpr* lambda = nullptr;
  const clang::VarDecl* copy = nullptr;  // a copy of another local
  // all null: empty
};

struct StdFunctionGroup {
  std::vector<StdFunctionTarget> targets;
  std::string reason;   // why the group is not followed; empty: it is
  bool inAlgorithm = false;  // a local of it is given to std::transform or std::for_each
  bool mayBeEmpty = false;   // a local of it is made or set empty
};

inline const clang::Expr* peelTemporary(const clang::Expr* e) {
  using namespace clang;
  for (;;) {
    e = e->IgnoreImplicit();
    if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(e)) e = m->getSubExpr();
    else if (const auto* b = dyn_cast<CXXBindTemporaryExpr>(e)) e = b->getSubExpr();
    else if (const auto* w = dyn_cast<ExprWithCleanups>(e)) e = w->getSubExpr();
    else if (const auto* p = dyn_cast<ParenExpr>(e)) e = p->getSubExpr();
    else return e;
  }
}

// The argument of a std algorithm without its copy into the parameter.
inline const clang::Expr* callableArgument(const clang::Expr* e) {
  using namespace clang;
  for (;;) {
    e = peelTemporary(e);
    if (const auto* ce = dyn_cast<CXXConstructExpr>(e);
        ce != nullptr && ce->getNumArgs() == 1 && ce->getConstructor()->isCopyOrMoveConstructor())
      e = ce->getArg(0);
    else
      return e;
  }
}

inline bool stdFunctionLocalVar(const clang::VarDecl& vd) {
  return vd.hasLocalStorage() && !clang::isa<clang::ParmVarDecl>(vd) && !vd.getType()->isReferenceType() &&
         stdFunctionClass(vd.getType()->getAsCXXRecordDecl()) != nullptr;
}

// The operator() of std::function<Sig> for the type of v (a reference for
// a parameter of SLV-241).
inline const clang::CXXMethodDecl* stdFunctionSignature(const clang::VarDecl& v) {
  const auto* rd = stdFunctionClass(v.getType().getNonReferenceType()->getAsCXXRecordDecl());
  return rd != nullptr ? stdFunctionCallOperator(*rd) : nullptr;
}

// Each parameter by value and of the signature's type, the same return type.
inline std::optional<std::string> sameStdFunctionSignature(const clang::FunctionDecl& f, const clang::CXXMethodDecl& sig,
                                                           const std::string& what) {
  using namespace clang;
  if (f.getNumParams() != sig.getNumParams() || f.isVariadic())
    return what + " with another number of parameters than the std::function";
  for (unsigned i = 0; i < f.getNumParams(); ++i) {
    QualType a = f.getParamDecl(i)->getType(), b = sig.getParamDecl(i)->getType();
    if (a->isReferenceType() || b->isReferenceType()) return what + " with a reference parameter (not followed yet)";
    if (a.getCanonicalType().getUnqualifiedType() != b.getCanonicalType().getUnqualifiedType())
      return what + " whose parameter " + std::to_string(i + 1) + " has another type than the std::function's";
  }
  QualType r = sig.getReturnType();
  if (!r->isVoidType() &&
      f.getReturnType().getCanonicalType().getUnqualifiedType() != r.getCanonicalType().getUnqualifiedType())
    return what + " whose return type is not the std::function's";
  return std::nullopt;
}

// What e gives the local v: a target when converting, otherwise a copy of
// another local, or empty (nullptr). An error: anything else.
inline std::expected<StdFunctionSource, std::string> stdFunctionSource(const clang::VarDecl& v, const clang::Expr* e,
                                                                       bool converting) {
  using namespace clang;
  const Expr* p = peelTemporary(e);
  StdFunctionSource s;
  if (isa<CXXNullPtrLiteralExpr>(p)) return s;
  std::string name = "std::function '" + v.getNameAsString() + "'";
  if (converting) {
    if (const auto* le = dyn_cast<LambdaExpr>(p)) {
      s.lambda = le;
      return s;
    }
    const FunctionDecl* f = namedFunctionOf(p);
    if (const auto* dr = dyn_cast<DeclRefExpr>(p); f == nullptr && dr != nullptr) f = dyn_cast<FunctionDecl>(dr->getDecl());
    if (f != nullptr && !isa<CXXMethodDecl>(f)) {
      s.fn = f->getCanonicalDecl();
      return s;
    }
    return std::unexpected(name + " given a callable that is neither a lambda nor the name of a function");
  }
  if (const auto* dr = dyn_cast<DeclRefExpr>(p->IgnoreParenImpCasts()))
    if (const auto* w = dyn_cast<VarDecl>(dr->getDecl());
        w != nullptr && stdFunctionLocalVar(*w) && v.getASTContext().hasSameType(w->getType(), v.getType())) {
      s.copy = w;
      return s;
    }
  return std::unexpected(name + " given another std::function than a local one");
}

// The source of a local's initializer: nullopt when it has none (the
// default constructor) or an error.
inline std::expected<StdFunctionSource, std::string> stdFunctionInit(const clang::VarDecl& v) {
  using namespace clang;
  const Expr* init = v.getInit();
  const auto* ce = init != nullptr ? dyn_cast<CXXConstructExpr>(peelTemporary(init)) : nullptr;
  if (init == nullptr || (ce != nullptr && ce->getNumArgs() == 0)) return StdFunctionSource{};
  if (ce != nullptr && ce->getNumArgs() == 1)
    return stdFunctionSource(v, ce->getArg(0), stdFunctionConversion(*ce->getConstructor()) != nullptr);
  return std::unexpected("std::function '" + v.getNameAsString() + "' initialised in a way that is not followed yet");
}

// A std::function parameter (callableParameter) of a free function that is
// not a template.
inline const clang::ParmVarDecl* stdFunctionParameter(const clang::VarDecl& v) {
  using namespace clang;
  const auto* p = dyn_cast<ParmVarDecl>(&v);
  if (p == nullptr || !callableParameter(*p)) return nullptr;
  const auto* fn = dyn_cast_or_null<FunctionDecl>(p->getParentFunctionOrMethod());
  if (fn == nullptr || isa<CXXMethodDecl>(fn) || fn->getTemplatedKind() != FunctionDecl::TK_NonTemplate) return nullptr;
  return p;
}

// Parameter k of the definition of callee, when it is such a parameter of
// a function of the program.
inline const clang::ParmVarDecl* stdFunctionParameterAt(const clang::FunctionDecl& callee, unsigned k) {
  const clang::FunctionDecl* def = callee.getDefinition();
  if (def == nullptr || k >= def->getNumParams() || pork::library::systemDeclaration(*def)) return nullptr;
  return stdFunctionParameter(*def->getParamDecl(k));
}

// The DeclRefExpr of a std::function local or parameter handed to a
// parameter of this kind (stdFunctionParameterAt) in the call c, or nullptr.
inline const clang::DeclRefExpr* stdFunctionPassedOn(const clang::CallExpr& c, unsigned k) {
  using namespace clang;
  const FunctionDecl* f = c.getDirectCallee();
  if (f == nullptr || isa<CXXOperatorCallExpr>(c) || k >= c.getNumArgs()) return nullptr;
  const ParmVarDecl* to = stdFunctionParameterAt(*f, k);
  if (to == nullptr) return nullptr;
  const Expr* e = peelTemporary(c.getArg(k));
  if (const auto* ce = dyn_cast<CXXConstructExpr>(e);
      ce != nullptr && ce->getNumArgs() == 1 && ce->getConstructor()->isCopyOrMoveConstructor())
    e = peelTemporary(ce->getArg(0));
  const auto* dr = dyn_cast<DeclRefExpr>(e->IgnoreParenImpCasts());
  if (dr == nullptr || dr->refersToEnclosingVariableOrCapture()) return nullptr;
  const auto* v = dyn_cast<VarDecl>(dr->getDecl());
  if (v == nullptr || !f->getASTContext().hasSameType(v->getType().getNonReferenceType().getUnqualifiedType(),
                                                      to->getType().getNonReferenceType().getUnqualifiedType()))
    return nullptr;
  return dr;
}

inline std::map<const clang::VarDecl*, std::shared_ptr<StdFunctionGroup>> stdFunctionLocals(const clang::FunctionDecl& fd,
                                                                                          bool passOn = false) {
  using namespace clang;
  std::map<const VarDecl*, std::shared_ptr<StdFunctionGroup>> out;
  const Stmt* body = fd.getBody();
  if (body == nullptr) return out;
  std::set<const DeclRefExpr*> used;
  std::map<const VarDecl*, std::vector<StdFunctionSource>> sources;
  std::map<const VarDecl*, std::string> bad;
  std::set<const VarDecl*> inAlgorithm;
  std::vector<const VarDecl*> vars;
  std::vector<const DeclRefExpr*> refs;
  auto add = [&](const VarDecl& v, const std::expected<StdFunctionSource, std::string>& s, const Expr* e) {
    if (!s) {
      bad.emplace(&v, s.error());
      return;
    }
    if (s->copy != nullptr && e != nullptr)
      if (const auto* dr = dyn_cast<DeclRefExpr>(peelTemporary(e)->IgnoreParenImpCasts())) used.insert(dr);
    sources[&v].push_back(*s);
  };
  auto localOf = [&](const Expr* e) -> const VarDecl* {
    const auto* dr = e != nullptr ? dyn_cast<DeclRefExpr>(e->IgnoreParenImpCasts()) : nullptr;
    const auto* v = dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
    if (v == nullptr || !stdFunctionLocalVar(*v)) return nullptr;
    used.insert(dr);
    return v;
  };
  std::function<void(const Stmt*)> walk = [&](const Stmt* s) {
    if (s == nullptr) return;
    if (const auto* ds = dyn_cast<DeclStmt>(s))
      for (const Decl* d : ds->decls())
        if (const auto* v = dyn_cast<VarDecl>(d); v != nullptr && stdFunctionLocalVar(*v)) {
          vars.push_back(v);
          sources[v];
          const Expr* init = v->getInit();
          const auto* ce = init != nullptr ? dyn_cast<CXXConstructExpr>(peelTemporary(init)) : nullptr;
          add(*v, stdFunctionInit(*v), ce != nullptr && ce->getNumArgs() == 1 ? ce->getArg(0) : nullptr);
        }
    if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(s); oc != nullptr && oc->getNumArgs() >= 1) {
      const auto* md = dyn_cast_or_null<CXXMethodDecl>(oc->getDirectCallee());
      if (md != nullptr && stdFunctionClass(md->getParent()) != nullptr) {
        if (oc->getOperator() == OO_Equal && oc->getNumArgs() == 2) {
          if (const VarDecl* v = localOf(oc->getArg(0)))
            add(*v, stdFunctionSource(*v, oc->getArg(1), stdFunctionConversion(*md) != nullptr), oc->getArg(1));
        } else if (oc->getOperator() == OO_Call) {
          localOf(oc->getArg(0));
        }
      }
    }
    if (const auto* mc = dyn_cast<CXXMemberCallExpr>(s))
      if (const auto* cd = dyn_cast_or_null<CXXConversionDecl>(mc->getMethodDecl());
          cd != nullptr && stdFunctionClass(cd->getParent()) != nullptr && cd->getConversionType()->isBooleanType())
        localOf(mc->getImplicitObjectArgument());
    if (const auto* ce = dyn_cast<CallExpr>(s); ce != nullptr && ce->getNumArgs() >= 3)
      if (const FunctionDecl* f = ce->getDirectCallee();
          f != nullptr && pork::library::systemDeclaration(*f) &&
          (f->getQualifiedNameAsString() == "std::transform" || f->getQualifiedNameAsString() == "std::for_each"))
        if (const VarDecl* v = localOf(callableArgument(ce->getArg(ce->getNumArgs() - 1)))) inAlgorithm.insert(v);
    // SLV-241: with passOn, handed to a std::function parameter of a
    // function of the program (whose targets include the local's).
    if (const auto* ce = dyn_cast<CallExpr>(s); ce != nullptr && passOn)
      for (unsigned k = 0; k < ce->getNumArgs(); ++k)
        if (const DeclRefExpr* dr = stdFunctionPassedOn(*ce, k))
          if (const auto* v = dyn_cast<VarDecl>(dr->getDecl()); v != nullptr && stdFunctionLocalVar(*v)) used.insert(dr);
    if (const auto* dr = dyn_cast<DeclRefExpr>(s)) refs.push_back(dr);
    for (const Stmt* c : s->children()) walk(c);
  };
  walk(body);
  for (const DeclRefExpr* dr : refs)
    if (const auto* v = dyn_cast<VarDecl>(dr->getDecl()); v != nullptr && stdFunctionLocalVar(*v) && !used.contains(dr))
      bad.emplace(v, "std::function '" + v->getNameAsString() +
                         "' used other than called, tested, assigned or copied to another local (not followed yet)");
  std::map<const VarDecl*, const VarDecl*> parent;
  std::function<const VarDecl*(const VarDecl*)> root = [&](const VarDecl* v) {
    auto it = parent.find(v);
    if (it == parent.end() || it->second == v) return v;
    return it->second = root(it->second);
  };
  for (const VarDecl* v : vars) parent[v] = v;
  for (auto& [v, list] : sources)
    for (const StdFunctionSource& s : list)
      if (s.copy != nullptr && parent.contains(s.copy)) parent[root(v)] = root(s.copy);
  std::map<const VarDecl*, std::shared_ptr<StdFunctionGroup>> groups;
  for (const VarDecl* v : vars) {
    auto& g = groups[root(v)];
    if (!g) g = std::make_shared<StdFunctionGroup>();
    out[v] = g;
  }
  for (const VarDecl* v : vars) {
    StdFunctionGroup& g = *out[v];
    if (inAlgorithm.contains(v)) g.inAlgorithm = true;
    if (auto it = bad.find(v); it != bad.end() && g.reason.empty()) g.reason = it->second;
    const CXXMethodDecl* sig = stdFunctionSignature(*v);
    if (sig == nullptr && g.reason.empty()) g.reason = "std::function '" + v->getNameAsString() + "' without a call operator";
    for (const StdFunctionSource& s : sources[v]) {
      if (s.fn == nullptr && s.lambda == nullptr) {
        if (s.copy == nullptr) g.mayBeEmpty = true;
        continue;
      }
      if (std::ranges::any_of(g.targets, [&](const StdFunctionTarget& t) { return t.fn == s.fn && t.lambda == s.lambda; }))
        continue;
      g.targets.push_back(StdFunctionTarget{s.fn, s.lambda});
      if (sig == nullptr || !g.reason.empty()) continue;
      if (s.fn != nullptr) {
        const FunctionDecl* def = s.fn->getDefinition() != nullptr ? s.fn->getDefinition() : s.fn;
        if (auto r = sameStdFunctionSignature(*def, *sig, "'" + s.fn->getNameAsString() + "'")) g.reason = *r;
        continue;
      }
      const CXXMethodDecl* op = s.lambda->getCallOperator();
      if (op == nullptr || s.lambda->getLambdaClass()->isGenericLambda())
        g.reason = "a generic lambda in a std::function (not followed yet)";
      else if (mutableCallOperator(*op))
        g.reason = "a mutable lambda in a std::function (not followed yet)";
      else if (auto r = sameStdFunctionSignature(*op, *sig, "a lambda"))
        g.reason = *r;
      else
        for (const LambdaCapture& cap : s.lambda->captures())
          if (!cap.capturesVariable()) g.reason = "a lambda that captures this in a std::function (not followed yet)";
    }
  }
  return out;
}

}  // namespace pork
