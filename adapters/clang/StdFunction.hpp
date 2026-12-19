#pragma once

// STN-199: std::function<Sig> that holds no loans. A call of its operator()
// dispatches (Dispatch.hpp) to every function of the program that converts
// a callable to std::function<Sig>: the function where the conversion is
// written is the target (a lambda's body is checked as part of it, a
// function name or a function object's operator() is its callee).

#include <clang/AST/ASTContext.h>
#include <clang/AST/DeclCXX.h>
#include <clang/AST/DeclTemplate.h>
#include <clang/AST/DynamicRecursiveASTVisitor.h>
#include <clang/AST/ExprCXX.h>
#include <clang/Basic/SourceManager.h>

#include <clang/AST/ParentMapContext.h>

#include <tuple>
#include <map>
#include <optional>
#include <set>
#include <utility>
#include <vector>

namespace pork {

// The class std::function<Sig> (a specialization in a system header), or nullptr.
inline const clang::ClassTemplateSpecializationDecl* stdFunctionClass(const clang::DeclContext* dc) {
  using namespace clang;
  const auto* rd = dyn_cast_or_null<ClassTemplateSpecializationDecl>(dc);
  if (rd == nullptr || rd->getQualifiedNameAsString() != "std::function") return nullptr;
  if (!rd->getASTContext().getSourceManager().isInSystemHeader(rd->getLocation())) return nullptr;
  return rd;
}

// std::function<Sig>::operator() of that class.
inline const clang::CXXMethodDecl* stdFunctionCallOperator(const clang::ClassTemplateSpecializationDecl& rd) {
  using namespace clang;
  for (const CXXMethodDecl* m : rd.methods())
    if (m->getOverloadedOperator() == OO_Call) return m;
  return nullptr;
}

// STN-201: std::function<bool(A, A)>::operator(): the signature of a comparator.
inline bool comparatorSignature(const clang::CXXMethodDecl& op) {
  using namespace clang;
  if (!op.getReturnType()->isBooleanType() || op.getNumParams() != 2) return false;
  QualType a = op.getParamDecl(0)->getType().getNonReferenceType().getUnqualifiedType().getCanonicalType();
  QualType b = op.getParamDecl(1)->getType().getNonReferenceType().getUnqualifiedType().getCanonicalType();
  return a == b;
}

// A call of std::function<Sig>::operator().
inline bool stdFunctionCall(const clang::CXXMethodDecl& md) {
  return md.getOverloadedOperator() == clang::OO_Call && stdFunctionClass(md.getParent()) != nullptr;
}

// A constructor or assignment of std::function<Sig> that converts a
// callable (the templates `function(F&&)` and `operator=(F&&)`; not the
// copy, the move, the default or the one from nullptr): the
// std::function<Sig>::operator() it gives a target, or nullptr.
inline const clang::CXXMethodDecl* stdFunctionConversion(const clang::FunctionDecl& fd) {
  using namespace clang;
  const auto* md = dyn_cast<CXXMethodDecl>(&fd);
  if (md == nullptr || (!isa<CXXConstructorDecl>(md) && md->getOverloadedOperator() != OO_Equal)) return nullptr;
  if (md->getPrimaryTemplate() == nullptr) return nullptr;
  const ClassTemplateSpecializationDecl* rd = stdFunctionClass(md->getParent());
  return rd != nullptr ? stdFunctionCallOperator(*rd) : nullptr;
}

// Every conversion to a std::function in the body of fd, its lambdas, the
// default member initializers its constructors use and the default
// arguments of its calls: the std::function<Sig>::operator() of each. A
// scan of its own, apart from the checks, so that a function that is not
// Stone is a target too. With `init`: the initializer of a variable with
// static storage, which is no function.
inline std::vector<const clang::CXXMethodDecl*> stdFunctionConversions(const clang::FunctionDecl* fd,
                                                                       const clang::Stmt* init = nullptr) {
  using namespace clang;
  class Scan : public DynamicRecursiveASTVisitor {
   public:
    Scan() {
      ShouldVisitImplicitCode = true;
      ShouldVisitLambdaBody = true;
      ShouldVisitTemplateInstantiations = true;
    }
    std::vector<const CXXMethodDecl*> found;
    void note(const FunctionDecl* f) {
      if (f == nullptr) return;
      if (const CXXMethodDecl* op = stdFunctionConversion(*f)) found.push_back(op);
    }
    bool VisitCXXConstructExpr(CXXConstructExpr* e) override {
      note(e->getConstructor());
      return true;
    }
    bool VisitCallExpr(CallExpr* e) override {
      note(e->getDirectCallee());
      return true;
    }
    bool VisitCXXDefaultArgExpr(CXXDefaultArgExpr* e) override {
      if (const Expr* x = e->getExpr()) TraverseStmt(const_cast<Expr*>(x));
      return true;
    }
    bool VisitCXXDefaultInitExpr(CXXDefaultInitExpr* e) override {
      if (const Expr* x = e->getExpr()) TraverseStmt(const_cast<Expr*>(x));
      return true;
    }
  } scan;
  if (const auto* ctor = dyn_cast_or_null<CXXConstructorDecl>(fd))
    for (const CXXCtorInitializer* i : ctor->inits())
      if (i->getInit() != nullptr) scan.TraverseStmt(i->getInit());
  if (fd != nullptr && fd->getBody() != nullptr) scan.TraverseStmt(fd->getBody());
  if (init != nullptr) scan.TraverseStmt(const_cast<Stmt*>(init));
  return scan.found;
}


// STN-200: the lambda of a callback: an argument that converts a lambda to
// a temporary std::function (`f(v, [&sum](int x) { sum += x; })`), and the
// conversion; {nullptr, nullptr} otherwise.
inline std::pair<const clang::LambdaExpr*, const clang::CXXConstructExpr*> callbackLambda(const clang::Expr* arg) {
  using namespace clang;
  if (arg == nullptr) return {nullptr, nullptr};
  const Expr* e = arg->IgnoreImplicit();
  if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(e)) e = m->getSubExpr()->IgnoreImplicit();
  if (const auto* b = dyn_cast<CXXBindTemporaryExpr>(e)) e = b->getSubExpr()->IgnoreImplicit();
  if (const auto* f = dyn_cast<CXXFunctionalCastExpr>(e)) e = f->getSubExpr()->IgnoreImplicit();
  if (const auto* b = dyn_cast<CXXBindTemporaryExpr>(e)) e = b->getSubExpr()->IgnoreImplicit();
  const auto* ce = dyn_cast<CXXConstructExpr>(e);
  if (ce == nullptr || ce->getNumArgs() != 1 || stdFunctionConversion(*ce->getConstructor()) == nullptr)
    return {nullptr, nullptr};
  const Expr* l = ce->getArg(0)->IgnoreImplicit();
  if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(l)) l = m->getSubExpr()->IgnoreImplicit();
  const auto* le = dyn_cast<LambdaExpr>(l);
  return le != nullptr ? std::pair{le, ce} : std::pair<const LambdaExpr*, const CXXConstructExpr*>{nullptr, nullptr};
}

// STN-202: a local std::function initialised with a lambda that captures by
// reference (`std::function<void(int)> add = [&sum](int x) { sum += x; };`):
// the lambda and the conversion, or {nullptr, nullptr}.
inline std::pair<const clang::LambdaExpr*, const clang::CXXConstructExpr*> borrowingFunctionLocal(
    const clang::VarDecl& vd) {
  using namespace clang;
  if (!vd.hasLocalStorage() || isa<ParmVarDecl>(vd) || vd.getType()->isReferenceType() || vd.getInit() == nullptr ||
      stdFunctionClass(vd.getType()->getAsCXXRecordDecl()) == nullptr)
    return {nullptr, nullptr};
  auto [le, ce] = callbackLambda(vd.getInit());
  if (le == nullptr) return {nullptr, nullptr};
  for (const LambdaCapture& c : le->captures())
    if (c.capturesVariable() && c.getCaptureKind() == LCK_ByRef) return {le, ce};
  return {nullptr, nullptr};
}

// The local of borrowingFunctionLocal that `e` names, itself or a copy of it
// (`void f(std::function<void(int)> g)`), or nullptr.
inline const clang::VarDecl* borrowingFunctionArgument(const clang::Expr* e) {
  using namespace clang;
  if (e == nullptr) return nullptr;
  e = e->IgnoreImplicit();
  if (const auto* b = dyn_cast<CXXBindTemporaryExpr>(e)) e = b->getSubExpr()->IgnoreImplicit();
  if (const auto* ce = dyn_cast<CXXConstructExpr>(e);
      ce != nullptr && ce->getNumArgs() == 1 && ce->getConstructor()->isCopyConstructor())
    e = ce->getArg(0)->IgnoreImplicit();
  const auto* dr = dyn_cast<DeclRefExpr>(e->IgnoreParens());
  const auto* vd = dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
  return vd != nullptr && borrowingFunctionLocal(*vd).first != nullptr ? vd : nullptr;
}

// A parameter of std::function type, by value or by const reference.
inline bool callableParameter(const clang::ParmVarDecl& p) {
  clang::QualType t = p.getType();
  if (t->isRValueReferenceType()) return false;
  if (t->isLValueReferenceType() && !t.getNonReferenceType().isConstQualified()) return false;
  return stdFunctionClass(t.getNonReferenceType()->getAsCXXRecordDecl()) != nullptr;
}

// STN-200: what fd does with its std::function parameters (callableParameter)
// and which callbacks it hands to others.
struct CallableUses {
  // a parameter used otherwise than called, tested, captured by reference
  // or handed on (copied, stored, returned, moved, given to std).
  std::set<unsigned> kept;
  // parameter i handed to parameter j of callee (callableParameter there).
  std::vector<std::tuple<unsigned, const clang::FunctionDecl*, unsigned>> flows;
  // a callback (callbackLambda) whose lambda captures by reference, given
  // to parameter j of callee.
  std::vector<std::pair<const clang::FunctionDecl*, unsigned>> borrowed;
};

inline CallableUses callableUses(const clang::FunctionDecl& fd) {
  using namespace clang;
  CallableUses out;
  std::map<const ParmVarDecl*, unsigned> params;
  for (unsigned i = 0; i < fd.getNumParams(); ++i)
    if (callableParameter(*fd.getParamDecl(i))) params[fd.getParamDecl(i)] = i;
  const Stmt* body = fd.getBody();
  if (body == nullptr) return out;
  ASTContext& ctx = fd.getASTContext();
  // the argument position of `e` in a call of a function of the program,
  // when the parameter there is a callableParameter.
  auto handedTo = [&](const Expr* e, const DynTypedNode& parent) -> std::optional<std::pair<const FunctionDecl*, unsigned>> {
    const FunctionDecl* callee = nullptr;
    std::vector<const Expr*> args;
    if (const auto* call = parent.get<CallExpr>(); call != nullptr && !isa<CXXOperatorCallExpr>(call)) {
      callee = call->getDirectCallee();
      args.assign(call->arg_begin(), call->arg_end());
    } else if (const auto* ce = parent.get<CXXConstructExpr>()) {  // a constructor of the program
      callee = ce->getConstructor();
      args.assign(ce->arg_begin(), ce->arg_end());
    }
    if (callee == nullptr || ctx.getSourceManager().isInSystemHeader(callee->getLocation())) return std::nullopt;
    for (unsigned j = 0; j < args.size() && j < callee->getNumParams(); ++j)
      if (args[j]->IgnoreImplicit() == e->IgnoreImplicit() && callableParameter(*callee->getParamDecl(j)))
        return std::pair{callee, j};
    return std::nullopt;
  };
  class Scan : public DynamicRecursiveASTVisitor {
   public:
    Scan() {
      ShouldVisitImplicitCode = true;
      ShouldVisitLambdaBody = true;
    }
    std::vector<const DeclRefExpr*> refs;
    // calls and constructions: the callee and its arguments.
    std::vector<std::pair<const FunctionDecl*, std::vector<const Expr*>>> calls;
    bool VisitDeclRefExpr(DeclRefExpr* d) override {
      refs.push_back(d);
      return true;
    }
    bool VisitCallExpr(CallExpr* c) override {
      calls.emplace_back(c->getDirectCallee(), std::vector<const Expr*>(c->arg_begin(), c->arg_end()));
      return true;
    }
    // a constructor keeps what it is given as a function does
    // (`Holder h([&n](int x) { n += x; });`).
    bool VisitCXXConstructExpr(CXXConstructExpr* c) override {
      calls.emplace_back(c->getConstructor(), std::vector<const Expr*>(c->arg_begin(), c->arg_end()));
      return true;
    }
  } scan;
  scan.TraverseStmt(const_cast<Stmt*>(body));
  // a constructor's member initializers use its parameters too (`f(g)`).
  if (const auto* ctor = dyn_cast<CXXConstructorDecl>(&fd))
    for (const CXXCtorInitializer* i : ctor->inits())
      if (i->getInit() != nullptr) scan.TraverseStmt(const_cast<Expr*>(i->getInit()));
  for (const DeclRefExpr* d : scan.refs) {
    const auto* p = dyn_cast<ParmVarDecl>(d->getDecl());
    auto it = p != nullptr ? params.find(p) : params.end();
    if (it == params.end()) continue;
    // climb over casts that keep the object (no copy).
    DynTypedNode node = DynTypedNode::create(*static_cast<const Stmt*>(d));
    const Expr* top = d;
    DynTypedNodeList parents = ctx.getParents(node);
    while (!parents.empty()) {
      const auto* ic = parents[0].get<ImplicitCastExpr>();
      const auto* pe = parents[0].get<ParenExpr>();
      if ((ic == nullptr || (ic->getCastKind() != CK_NoOp && ic->getCastKind() != CK_LValueToRValue)) && pe == nullptr)
        break;
      top = parents[0].get<Expr>();
      parents = ctx.getParents(parents[0]);
    }
    bool ok = false;
    if (!parents.empty()) {
      const DynTypedNode& up = parents[0];
      // f(x): the object of operator().
      if (const auto* oc = up.get<CXXOperatorCallExpr>(); oc != nullptr && oc->getOperator() == OO_Call &&
                                                          oc->getNumArgs() >= 1 && oc->getArg(0) == top)
        ok = true;
      // if (f), !f, f != nullptr through operator bool.
      if (const auto* me = up.get<MemberExpr>(); me != nullptr && me->getBase() == top)
        if (const auto* m = dyn_cast<CXXMethodDecl>(me->getMemberDecl());
            m != nullptr && (isa<CXXConversionDecl>(m) || m->getOverloadedOperator() == OO_Call))
          ok = true;
      // [&f] { ... }: a capture by reference.
      if (const auto* le = up.get<LambdaExpr>())
        for (const LambdaCapture& c : le->captures())
          if (c.capturesVariable() && c.getCapturedVar() == p && c.getCaptureKind() == LCK_ByRef) ok = true;
      // handed on to a parameter of the program's own function.
      if (auto to = handedTo(top, up)) {
        out.flows.emplace_back(it->second, to->first, to->second);
        ok = true;
      }
    }
    if (!ok) out.kept.insert(it->second);
  }
  for (const auto& [callee, args] : scan.calls) {
    if (callee == nullptr) continue;
    for (unsigned j = 0; j < args.size() && j < callee->getNumParams(); ++j) {
      // STN-202: a local std::function that borrows, handed to a parameter of
      // the program's own function, borrows as a callback does.
      if (const VarDecl* local = borrowingFunctionArgument(args[j]);
          local != nullptr && !ctx.getSourceManager().isInSystemHeader(callee->getLocation()) &&
          callableParameter(*callee->getParamDecl(j))) {
        out.borrowed.emplace_back(callee, j);
        continue;
      }
      auto [le, ce] = callbackLambda(args[j]);
      if (le == nullptr) continue;
      bool byRef = false;
      for (const LambdaCapture& cap : le->captures()) byRef = byRef || cap.getCaptureKind() == LCK_ByRef;
      if (byRef) out.borrowed.emplace_back(callee, j);
    }
  }
  return out;
}

}  // namespace pork
