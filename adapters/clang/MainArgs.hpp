// STN-187: main(int argc, char** argv) whose only use of argc and argv is
// `std::vector<std::string> args(argv, argv + argc);`. Shared by the rules
// (LocalCheck) and the loan model (LoanCheck), so both see the same form.
#pragma once

#include <clang/AST/Decl.h>
#include <clang/AST/DeclTemplate.h>
#include <clang/AST/Expr.h>
#include <clang/AST/ExprCXX.h>
#include <clang/AST/DynamicRecursiveASTVisitor.h>
#include <clang/AST/Stmt.h>

#include <expected>
#include <set>
#include <string>

namespace pork {

using namespace clang;

// STN-187: main with exactly the parameters (int argc, char** argv), argv also
// as `char* argv[]`, `const char**` or `const char* argv[]`.
inline bool isMainWithArgv(const FunctionDecl& fd) {
  if (!fd.isMain() || fd.getNumParams() != 2) return false;
  QualType c = fd.getParamDecl(0)->getType().getCanonicalType();
  QualType v = fd.getParamDecl(1)->getType().getCanonicalType();
  if (!c->isSpecificBuiltinType(BuiltinType::Int) || !v->isPointerType()) return false;
  QualType inner = v->getPointeeType();  // char* or const char*, not char* const
  if (!inner->isPointerType() || inner.isConstQualified()) return false;
  QualType ch = inner->getPointeeType().getUnqualifiedType();
  return ch->isSpecificBuiltinType(BuiltinType::Char_S) || ch->isSpecificBuiltinType(BuiltinType::Char_U);
}

// std::vector<std::string> with std's default allocators.
inline bool vectorOfStrings(QualType t) {
  const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(t.getCanonicalType()->getAsCXXRecordDecl());
  if (spec == nullptr || spec->getName() != "vector" || !spec->isInStdNamespace() ||
      spec->getTemplateArgs().size() != 2)
    return false;
  const auto* elem = dyn_cast_or_null<ClassTemplateSpecializationDecl>(
      spec->getTemplateArgs()[0].getAsType().getCanonicalType()->getAsCXXRecordDecl());
  if (elem == nullptr || elem->getName() != "basic_string" || !elem->isInStdNamespace() ||
      elem->getTemplateArgs().size() != 3)
    return false;
  if (!elem->getTemplateArgs()[0].getAsType()->isSpecificBuiltinType(BuiltinType::Char_S) &&
      !elem->getTemplateArgs()[0].getAsType()->isSpecificBuiltinType(BuiltinType::Char_U))
    return false;
  auto stdNamed = [](QualType q, llvm::StringRef name) {
    const auto* r = q.getCanonicalType()->getAsCXXRecordDecl();
    return r != nullptr && r->getName() == name && r->isInStdNamespace();
  };
  return stdNamed(elem->getTemplateArgs()[1].getAsType(), "char_traits") &&
         stdNamed(elem->getTemplateArgs()[2].getAsType(), "allocator") &&
         stdNamed(spec->getTemplateArgs()[1].getAsType(), "allocator");
}

// STN-187: the declaration `std::vector<std::string> args(argv, argv + argc);`
// at the top level of main's body (or of its function-try-block's try
// block), and no other use of argc or argv.
inline std::expected<const VarDecl*, std::string> argvCopyOf(const FunctionDecl& fd) {
  const ParmVarDecl* argc = fd.getParamDecl(0);
  const ParmVarDecl* argv = fd.getParamDecl(1);
  const std::string form = "main's argc and argv may only be copied as `std::vector<std::string> args(argv, argv + "
                           "argc);` at the top of its body (STN-187)";
  auto refersTo = [](const Expr* e, const ParmVarDecl* p) {
    const auto* d = e != nullptr ? dyn_cast<DeclRefExpr>(e->IgnoreParenImpCasts()) : nullptr;
    return d != nullptr && d->getDecl() == p;
  };
  // With a function-try-block (STN-175) the top of the body is the top of
  // its try block; a handler may not use argc or argv (checked below).
  const auto* body = dyn_cast_or_null<CompoundStmt>(fd.getBody());
  if (const auto* ts = dyn_cast_or_null<CXXTryStmt>(fd.getBody())) body = ts->getTryBlock();
  if (body == nullptr) return std::unexpected(form);
  const VarDecl* copy = nullptr;
  std::set<const DeclRefExpr*> allowed;
  for (const Stmt* st : body->body()) {
    const auto* ds = dyn_cast<DeclStmt>(st);
    if (ds == nullptr || !ds->isSingleDecl()) continue;
    const auto* vd = dyn_cast<VarDecl>(ds->getSingleDecl());
    if (vd == nullptr || !vd->hasLocalStorage() || !vectorOfStrings(vd->getType()) || vd->getInit() == nullptr) continue;
    const Expr* init = vd->getInit();
    if (const auto* w = dyn_cast<ExprWithCleanups>(init)) init = w->getSubExpr();
    const auto* ce = dyn_cast<CXXConstructExpr>(init->IgnoreImplicit());
    if (ce == nullptr || ce->getNumArgs() < 2) continue;
    bool defaultsOnly = true;
    for (unsigned i = 2; i < ce->getNumArgs(); ++i) defaultsOnly = defaultsOnly && isa<CXXDefaultArgExpr>(ce->getArg(i));
    const auto* end = dyn_cast<BinaryOperator>(ce->getArg(1)->IgnoreParenImpCasts());
    if (!defaultsOnly || !refersTo(ce->getArg(0), argv) || end == nullptr || end->getOpcode() != BO_Add ||
        !refersTo(end->getLHS(), argv) || !refersTo(end->getRHS(), argc))
      continue;
    if (copy != nullptr) return std::unexpected(form);  // twice
    copy = vd;
    allowed = {cast<DeclRefExpr>(ce->getArg(0)->IgnoreParenImpCasts()),
               cast<DeclRefExpr>(end->getLHS()->IgnoreParenImpCasts()),
               cast<DeclRefExpr>(end->getRHS()->IgnoreParenImpCasts())};
  }
  if (copy == nullptr) return std::unexpected(form);
  struct Uses : DynamicRecursiveASTVisitor {
    const ParmVarDecl* a;
    const ParmVarDecl* b;
    const std::set<const DeclRefExpr*>& allowed;
    bool other = false;
    Uses(const ParmVarDecl* a, const ParmVarDecl* b, const std::set<const DeclRefExpr*>& allowed)
        : a(a), b(b), allowed(allowed) {
      ShouldVisitImplicitCode = true;
      ShouldVisitLambdaBody = true;
    }
    bool VisitDeclRefExpr(DeclRefExpr* d) override {
      if ((d->getDecl() == a || d->getDecl() == b) && !allowed.contains(d)) other = true;
      return true;
    }
  } uses(argc, argv, allowed);
  uses.TraverseStmt(const_cast<Stmt*>(fd.getBody()));
  if (uses.other) return std::unexpected(form);
  return copy;
}

}  // namespace pork
