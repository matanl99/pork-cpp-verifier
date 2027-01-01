#include "StackGraph.hpp"

#include "LocalCheck.hpp"
#include "PorkHeader.hpp"

#include <clang/AST/ASTContext.h>
#include <clang/AST/DeclCXX.h>
#include <clang/AST/DynamicRecursiveASTVisitor.h>
#include <clang/AST/ExprCXX.h>
#include <clang/AST/Mangle.h>

#include <algorithm>
#include <tuple>

using namespace clang;

namespace pork {

namespace {

// The destructor that runs for an object of type t, or nullptr when it is
// trivial (no call is emitted) or t is not a class (arrays by element).
const CXXDestructorDecl* destructorOf(QualType t, const ASTContext& ctx) {
  t = ctx.getBaseElementType(t);
  const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
  if (rd == nullptr || !rd->hasDefinition()) return nullptr;
  const CXXDestructorDecl* d = rd->getDefinition()->getDestructor();
  return d == nullptr || d->isTrivial() ? nullptr : d;
}

class Graph {
 public:
  explicit Graph(ASTContext& ctx) : ctx_(ctx), names_(ctx) {}

  // A node for fd (its names), without its calls.
  StackNode& node(const FunctionDecl& fd) {
    std::string usr = usrOf(fd);
    auto [it, fresh] = graph_.try_emplace(usr);
    if (fresh) {
      it->second.name = fd.getQualifiedNameAsString();
      it->second.linkNames = isa<CXXConstructorDecl, CXXDestructorDecl>(fd) ? names_.getAllManglings(&fd)
                                                                             : std::vector<std::string>{names_.getName(&fd)};
    }
    return it->second;
  }

  void call(StackNode& from, const FunctionDecl* callee, SourceLocation at) {
    StackCall c;
    if (callee != nullptr) {
      node(*callee);
      c.usr = usrOf(*callee);
    }
    PresumedLoc p = ctx_.getSourceManager().getPresumedLoc(ctx_.getSourceManager().getExpansionLoc(at));
    if (p.isValid()) {
      c.file = p.getFilename();
      c.line = p.getLine();
      c.column = p.getColumn();
    }
    from.calls.push_back(std::move(c));
  }

  void define(const FunctionDecl& fd);

  StackGraph take() { return std::move(graph_); }

 private:
  ASTContext& ctx_;
  ASTNameGenerator names_;
  StackGraph graph_;
};

bool contractCall(const FunctionDecl& fd) {
  using A = Annotation;
  for (A a : {A::pre, A::throwsIf, A::provedFor, A::proofValue, A::post, A::unchanged, A::old, A::depends,
              A::dependsResult, A::loopInvariant})
    if (hasAnnotation(fd, a)) return true;
  return false;
}

// The calls in one body. A lambda's body is its call operator's, a node of
// its own; the call of the lambda is a call of that operator.
class Calls : public DynamicRecursiveASTVisitor {
 public:
  Calls(Graph& g, StackNode& n, const ASTContext& ctx) : graph_(g), node_(n), ctx_(ctx) {
    ShouldVisitImplicitCode = true;
    ShouldVisitTemplateInstantiations = true;
  }
  // The closure is built where the lambda stands: its captures'
  // initializers ([x = seed(n)], a copied class) run in the enclosing
  // function; the body is the call operator's.
  bool TraverseLambdaExpr(LambdaExpr* e) override {
    for (Expr* init : e->capture_inits())
      if (init != nullptr && !TraverseStmt(init)) return false;
    return true;
  }
  // A local class's member functions are nodes of their own; an unevaluated
  // operand runs nothing.
  bool TraverseCXXRecordDecl(CXXRecordDecl*) override { return true; }
  bool TraverseUnaryExprOrTypeTraitExpr(UnaryExprOrTypeTraitExpr*) override { return true; }
  bool TraverseCXXNoexceptExpr(CXXNoexceptExpr*) override { return true; }
  // Pork's contract markers (PORK_PRE, PORK_POST, ...) are calls only
  // under PORK_ANALYSIS: the build that wrote the frames has them, their
  // arguments too, as unevaluated operands.
  bool TraverseCallExpr(CallExpr* e) override {
    if (const FunctionDecl* callee = e->getDirectCallee(); callee != nullptr && contractCall(*callee)) return true;
    return DynamicRecursiveASTVisitor::TraverseCallExpr(e);
  }

  bool VisitCallExpr(CallExpr* e) override {
    const FunctionDecl* callee = e->getDirectCallee();
    // A builtin spelled `__builtin_...` is code the compiler emits in place
    // (or a call it inserts, SLV-251's `inserted`); one with a library
    // function's name (memcpy, std::memcpy) is a call of that function.
    if (callee != nullptr && callee->getBuiltinID() != 0 && callee->getName().starts_with("__builtin")) return true;
    // Another builtin that is no library function (`__atomic_load_n`,
    // `__atomic_always_lock_free`) is emitted in place too, or as a call the
    // compiler inserts (libatomic for a large object): `inserted`.
    if (unsigned id = callee != nullptr ? callee->getBuiltinID() : 0;
        id != 0 && !callee->isInStdNamespace() && !ctx_.BuiltinInfo.isLibFunction(id) &&
        !ctx_.BuiltinInfo.isPredefinedLibFunction(id))
      return true;
    // Casts clang always emits in place, as builtins of std ([utility]).
    if (callee != nullptr && callee->getBuiltinID() != 0 && callee->isInStdNamespace() &&
        (callee->getName() == "move" || callee->getName() == "forward" || callee->getName() == "move_if_noexcept" ||
         callee->getName() == "as_const" || callee->getName() == "addressof" || callee->getName() == "forward_like" ||
         callee->getName() == "__addressof"))
      return true;
    if (const auto* m = dyn_cast<CXXMemberCallExpr>(e)) {
      const CXXMethodDecl* md = m->getMethodDecl();
      if (md != nullptr && md->isVirtual() && md->getDevirtualizedMethod(m->getImplicitObjectArgument(), false) == nullptr)
        callee = nullptr;
    }
    graph_.call(node_, callee, e->getBeginLoc());
    return true;
  }
  bool VisitCXXConstructExpr(CXXConstructExpr* e) override {
    const CXXConstructorDecl* c = e->getConstructor();
    if (c != nullptr && !c->isTrivial()) graph_.call(node_, c, e->getBeginLoc());
    return true;
  }
  bool VisitCXXNewExpr(CXXNewExpr* e) override {
    graph_.call(node_, e->getOperatorNew(), e->getBeginLoc());
    return true;
  }
  bool VisitCXXDeleteExpr(CXXDeleteExpr* e) override {
    if (const CXXDestructorDecl* d = destructorOf(e->getDestroyedType(), ctx_)) graph_.call(node_, d, e->getBeginLoc());
    graph_.call(node_, e->getOperatorDelete(), e->getBeginLoc());
    return true;
  }
  bool VisitCXXBindTemporaryExpr(CXXBindTemporaryExpr* e) override {
    if (const CXXTemporary* t = e->getTemporary(); t != nullptr && t->getDestructor() != nullptr)
      graph_.call(node_, t->getDestructor(), e->getBeginLoc());
    return true;
  }
  bool VisitVarDecl(VarDecl* v) override {
    // A parameter is destroyed by the caller (Itanium ABI).
    if (v->hasLocalStorage() && !isa<ParmVarDecl>(v) && !v->getType()->isReferenceType())
      if (const CXXDestructorDecl* d = destructorOf(v->getType(), ctx_)) graph_.call(node_, d, v->getLocation());
    return true;
  }

 private:
  Graph& graph_;
  StackNode& node_;
  const ASTContext& ctx_;
};

void Graph::define(const FunctionDecl& fd) {
  StackNode& n = node(fd);
  if (n.defined) return;
  n.defined = true;
  Calls calls(*this, n, ctx_);
  // Constructors: the initializers are part of the body; destructors: the
  // members' and bases' destructors run after it.
  if (const auto* c = dyn_cast<CXXConstructorDecl>(&fd))
    for (const CXXCtorInitializer* init : c->inits())
      if (init->getInit() != nullptr) calls.TraverseStmt(init->getInit());
  calls.TraverseStmt(fd.getBody());
  if (const auto* d = dyn_cast<CXXDestructorDecl>(&fd)) {
    const CXXRecordDecl* rd = d->getParent();
    for (const FieldDecl* f : rd->fields())
      if (const CXXDestructorDecl* m = destructorOf(f->getType(), ctx_)) call(n, m, d->getLocation());
    for (const CXXBaseSpecifier& b : rd->bases())
      if (const CXXDestructorDecl* m = destructorOf(b.getType(), ctx_)) call(n, m, d->getLocation());
  }
  // Source order, so that the first unknown on a path is the same every run.
  std::ranges::stable_sort(n.calls, {}, [](const StackCall& c) { return std::tie(c.file, c.line, c.column); });
}

class Bodies : public DynamicRecursiveASTVisitor {
 public:
  explicit Bodies(Graph& g) : graph_(g) {
    ShouldVisitImplicitCode = true;
    ShouldVisitTemplateInstantiations = true;
    ShouldVisitLambdaBody = true;
  }
  bool VisitFunctionDecl(FunctionDecl* fd) override {
    if (fd->doesThisDeclarationHaveABody() && !fd->isDependentContext() && fd->getBody() != nullptr) graph_.define(*fd);
    return true;
  }
  bool VisitLambdaExpr(LambdaExpr* e) override {
    if (const CXXMethodDecl* op = e->getCallOperator(); op != nullptr && !op->isDependentContext() && op->getBody())
      graph_.define(*op);
    return true;
  }

 private:
  Graph& graph_;
};

}  // namespace

StackGraph collectStackGraph(ASTContext& ctx) {
  Graph graph(ctx);
  Bodies bodies(graph);
  bodies.TraverseDecl(ctx.getTranslationUnitDecl());
  return graph.take();
}

}  // namespace pork
