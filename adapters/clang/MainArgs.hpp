// STN-187: main(int argc, char** argv) whose only use of argc and argv is
// `std::vector<std::string> args(argv, argv + argc);`. Shared by the rules
// (LocalCheck) and the loan model (LoanCheck), so both see the same form.
#pragma once
#include "LibraryOrigin.hpp"
#include "PositionMode.hpp"

#include <clang/AST/Decl.h>
#include <clang/AST/DeclTemplate.h>
#include <clang/AST/Expr.h>
#include <clang/AST/ExprCXX.h>
#include <clang/AST/DynamicRecursiveASTVisitor.h>
#include <clang/AST/ParentMapContext.h>
#include <clang/AST/Stmt.h>
#include <clang/Basic/SourceManager.h>

#include <expected>
#include <optional>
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
  if (spec == nullptr || spec->getName() != "vector" || !library::inStdNamespace(*spec) ||
      spec->getTemplateArgs().size() != 2)
    return false;
  const auto* elem = dyn_cast_or_null<ClassTemplateSpecializationDecl>(
      spec->getTemplateArgs()[0].getAsType().getCanonicalType()->getAsCXXRecordDecl());
  if (elem == nullptr || elem->getName() != "basic_string" || !library::inStdNamespace(*elem) ||
      elem->getTemplateArgs().size() != 3)
    return false;
  if (!elem->getTemplateArgs()[0].getAsType()->isSpecificBuiltinType(BuiltinType::Char_S) &&
      !elem->getTemplateArgs()[0].getAsType()->isSpecificBuiltinType(BuiltinType::Char_U))
    return false;
  auto stdNamed = [](QualType q, llvm::StringRef name) {
    const auto* r = q.getCanonicalType()->getAsCXXRecordDecl();
    return r != nullptr && r->getName() == name && library::inStdNamespace(*r);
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

// STN-187: the smallest argc after `if (argc < n) return ...;` (also `!=`,
// `<=` and the same with the operands swapped; n an integer literal), when
// the guard returns on the other values: nullopt otherwise.
inline std::optional<unsigned long long> argcGuard(const IfStmt& is, const ParmVarDecl* argc) {
  if (is.getInit() != nullptr || is.getConditionVariable() != nullptr || is.getElse() != nullptr ||
      is.isConsteval() || is.isConstexpr())
    return std::nullopt;
  const Stmt* then = is.getThen();
  if (const auto* cs = dyn_cast<CompoundStmt>(then)) then = cs->body_empty() ? nullptr : cs->body_back();
  if (!isa_and_nonnull<ReturnStmt>(then)) return std::nullopt;
  const auto* b = dyn_cast<BinaryOperator>(is.getCond()->IgnoreParenImpCasts());
  if (b == nullptr) return std::nullopt;
  auto isArgc = [&](const Expr* e) {
    const auto* d = dyn_cast<DeclRefExpr>(e->IgnoreParenImpCasts());
    return d != nullptr && d->getDecl() == argc;
  };
  auto literal = [](const Expr* e) -> std::optional<unsigned long long> {
    const auto* l = dyn_cast<IntegerLiteral>(e->IgnoreParenImpCasts());
    if (l == nullptr || l->getValue().getActiveBits() > 31) return std::nullopt;
    return l->getValue().getZExtValue();
  };
  BinaryOperatorKind op = b->getOpcode();
  std::optional<unsigned long long> n;
  if (isArgc(b->getLHS())) {
    n = literal(b->getRHS());
  } else if (isArgc(b->getRHS())) {
    n = literal(b->getLHS());
    // `n > argc` is `argc < n`
    if (op == BO_GT) op = BO_LT;
    else if (op == BO_GE) op = BO_LE;
    else if (op != BO_NE) return std::nullopt;
  }
  if (!n) return std::nullopt;
  // The return is taken unless argc == n (!=), argc >= n (<), argc > n (<=).
  if (op == BO_NE || op == BO_LT) return *n;
  if (op == BO_LE) return *n + 1;
  return std::nullopt;
}

// STN-187: a C string of the command line given to a std function that only
// copies it: a constructor of std::basic_string, std::basic_ifstream,
// std::basic_ofstream or std::basic_fstream, at a parameter `const char*`.
inline bool argvTextCopied(const ArraySubscriptExpr& read, ASTContext& ctx) {
  const Stmt* at = &read;
  for (;;) {
    DynTypedNodeList ps = ctx.getParents(*at);
    if (ps.size() != 1) return false;
    const Stmt* up = ps[0].get<Stmt>();
    const auto* ic = dyn_cast_or_null<ImplicitCastExpr>(up);
    if (ic == nullptr || (ic->getCastKind() != CK_LValueToRValue && ic->getCastKind() != CK_NoOp)) {
      if (up == nullptr) return false;
      const FunctionDecl* f = nullptr;
      const CXXConstructExpr* call = nullptr;
      std::optional<unsigned> index;
      auto argIndex = [&](auto args) -> std::optional<unsigned> {
        unsigned i = 0;
        for (const Expr* a : args) {
          if (a == at) return i;
          ++i;
        }
        return std::nullopt;
      };
      if (const auto* ce = dyn_cast<CXXConstructExpr>(up)) {
        call = ce;
        f = ce->getConstructor();
        index = argIndex(ce->arguments());
      }
      if (f == nullptr || !index || *index >= f->getNumParams()) return false;
      if (!ctx.getSourceManager().isInSystemHeader(f->getLocation())) return false;
      QualType pt = f->getParamDecl(*index)->getType();
      if (!pt->isPointerType() || !pt->getPointeeType().isConstQualified() ||
          !pt->getPointeeType()->isCharType())
        return false;
      const auto* cls = dyn_cast<CXXMethodDecl>(f) != nullptr ? cast<CXXMethodDecl>(f)->getParent() : nullptr;
      if (cls == nullptr || !library::inStdNamespace(*cls)) return false;
      llvm::StringRef name = cls->getName();
      bool stream = name == "basic_ifstream" || name == "basic_ofstream" || name == "basic_fstream";
      if (name != "basic_string" && !stream) return false;
      // The text is the only argument read as characters: not
      // `std::string(argv[1], 3)` (a count that may pass the end) or a range
      // `std::string(argv[1], argv[2])`. The others are defaults, or a
      // stream's open mode.
      for (unsigned i = 0; i < call->getNumArgs(); ++i) {
        const Expr* other = call->getArg(i);
        if (i == *index || isa<CXXDefaultArgExpr>(other)) continue;
        if (!stream || !(other->getType()->isIntegerType() || other->getType()->isEnumeralType())) return false;
      }
      return true;
    }
    at = up;
  }
}

// STN-187: the other form. One guard `if (argc < n) return ...;` at the top
// level of main's body (or of its function-try-block's try block), and
// after it, in later statements of that level, reads `argv[k]` with k an
// integer literal below the smallest argc the guard leaves, each handed to a
// std function that copies the text (argvTextCopied). No other use of argc
// or argv, none in a lambda or a handler. [basic.start.main]/2: argv[0..argc)
// are null-terminated strings that live while main runs.
struct ArgvReads {
  const IfStmt* guard = nullptr;
  std::set<const ArraySubscriptExpr*> reads;
};

bool intervalArgv(const FunctionDecl& fd, const CompoundStmt& body, ArgvReads& out,
                  std::set<const DeclRefExpr*>& allowed);

inline bool guardedArgv(const FunctionDecl& fd, const CompoundStmt& block, ArgvReads& out,
                        std::set<const DeclRefExpr*>& allowed) {
  const ParmVarDecl* argc = fd.getParamDecl(0);
  const ParmVarDecl* argv = fd.getParamDecl(1);
  unsigned long long least = 0;
  std::set<const Stmt*> after;  // top-level statements after the guard
  for (const Stmt* st : block.body()) {
    if (out.guard != nullptr) {
      after.insert(st);
      continue;
    }
    const auto* is = dyn_cast<IfStmt>(st);
    if (is == nullptr) continue;
    if (auto n = argcGuard(*is, argc)) {
      out.guard = is;
      least = *n;
      const auto* b = cast<BinaryOperator>(is->getCond()->IgnoreParenImpCasts());
      for (const Expr* side : {b->getLHS(), b->getRHS()})
        if (const auto* d = dyn_cast<DeclRefExpr>(side->IgnoreParenImpCasts()); d != nullptr && d->getDecl() == argc)
          allowed.insert(d);
    }
  }
  if (out.guard == nullptr || least == 0) return false;
  ASTContext& ctx = fd.getASTContext();
  // Each read of argv in a later top-level statement, outside lambdas.
  struct Reads : DynamicRecursiveASTVisitor {
    const ParmVarDecl* argv;
    unsigned long long least;
    ASTContext& ctx;
    ArgvReads& out;
    std::set<const DeclRefExpr*>& allowed;
    bool bad = false;
    Reads(const ParmVarDecl* argv, unsigned long long least, ASTContext& ctx, ArgvReads& out,
          std::set<const DeclRefExpr*>& allowed)
        : argv(argv), least(least), ctx(ctx), out(out), allowed(allowed) {
      ShouldVisitImplicitCode = true;
    }
    bool TraverseLambdaExpr(LambdaExpr*) override { return true; }
    bool VisitArraySubscriptExpr(ArraySubscriptExpr* a) override {
      const auto* d = dyn_cast<DeclRefExpr>(a->getBase()->IgnoreParenImpCasts());
      if (d == nullptr || d->getDecl() != argv) return true;
      const auto* k = dyn_cast<IntegerLiteral>(a->getIdx()->IgnoreParenImpCasts());
      if (k == nullptr || k->getValue().getActiveBits() > 31 || k->getValue().getZExtValue() >= least ||
          !argvTextCopied(*a, ctx)) {
        bad = true;
        return true;
      }
      out.reads.insert(a);
      allowed.insert(d);
      return true;
    }
  } reads(argv, least, ctx, out, allowed);
  for (const Stmt* st : after) reads.TraverseStmt(const_cast<Stmt*>(st));
  if (reads.bad || out.reads.empty()) return false;
  return true;
}

inline std::expected<ArgvReads, std::string> argvReadsOf(const FunctionDecl& fd) {
  const ParmVarDecl* argc = fd.getParamDecl(0);
  const ParmVarDecl* argv = fd.getParamDecl(1);
  const std::string form =
      "main's argc and argv may only be copied as `std::vector<std::string> args(argv, argv + argc);` at the top of "
      "its body, or read as argv[k] after `if (argc < n) return ...;` with k < n (STN-187)";
  const auto* body = dyn_cast_or_null<CompoundStmt>(fd.getBody());
  if (const auto* ts = dyn_cast_or_null<CXXTryStmt>(fd.getBody())) body = ts->getTryBlock();
  if (body == nullptr) return std::unexpected(form);
  ArgvReads out;
  std::set<const DeclRefExpr*> allowed;
  if (positionIntervals) {
    if (!intervalArgv(fd, *body, out, allowed))
      return std::unexpected("main must prove 0 <= k < argc for every copied argv[k] and keep argc and argv local (STN-187)");
  } else if (!guardedArgv(fd, *body, out, allowed)) {
    return std::unexpected(form);
  }
  // No other use of argc or argv anywhere in main, lambdas and handlers
  // included.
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
  return out;
}

}  // namespace pork
