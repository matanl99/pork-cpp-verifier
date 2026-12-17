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

}  // namespace pork
