// Closed protocol for C allocation functions in C++.
#include <clang/AST/ASTContext.h>
#include <clang/AST/ExprCXX.h>
#include <clang/Basic/SourceManager.h>

#include <set>

using namespace clang;

namespace pork {
namespace {
using Calls = std::vector<const FunctionDecl*>;

const VarDecl* var(const Expr* e) {
  const auto* ref = dyn_cast<DeclRefExpr>(e->IgnoreParenImpCasts());
  return ref ? dyn_cast<VarDecl>(ref->getDecl()) : nullptr;
}

const VarDecl* localVar(const Stmt* s) {
  const auto* d = dyn_cast<DeclStmt>(s);
  const auto* v = d && d->isSingleDecl() ? dyn_cast<VarDecl>(d->getSingleDecl()) : nullptr;
  return v && v->hasLocalStorage() && v->hasInit() && !v->hasAttrs() && !isa<DecompositionDecl>(v) ? v : nullptr;
}

bool library(const CallExpr* call, llvm::StringRef id, unsigned arity) {
  if (!call || call->getNumArgs() != arity ||
      !isa<DeclRefExpr>(call->getCallee()->IgnoreParenImpCasts())) return false;
  const auto* f = call->getDirectCallee();
  return f && f->getIdentifier() && f->getName() == id && f->isExternC() &&
         f->getASTContext().getSourceManager().isInSystemHeader(f->getLocation()) &&
         !f->getDefinition() && f->getBuiltinID();
}

const CallExpr* allocation(const VarDecl* v) {
  const auto* c = v ? dyn_cast<CXXStaticCastExpr>(v->getInit()->IgnoreParens()) : nullptr;
  return c && c->getCastKind() == CK_BitCast ? dyn_cast<CallExpr>(c->getSubExpr()->IgnoreParens()) : nullptr;
}

bool intSize(const Expr* e, ASTContext& ctx) {
  const auto* size = dyn_cast<UnaryExprOrTypeTraitExpr>(e->IgnoreParenImpCasts());
  return size && size->getKind() == UETT_SizeOf && size->isArgumentType() &&
         ctx.hasSameType(size->getArgumentType(), ctx.IntTy);
}

const Stmt* failed(const Stmt* s, const VarDecl* p) {
  const auto* test = dyn_cast<IfStmt>(s);
  if (!test || test->isConsteval() || test->isConstexpr() || test->getInit() ||
      test->getConditionVariable() || test->getElse()) return nullptr;
  const auto* neg = dyn_cast<UnaryOperator>(test->getCond()->IgnoreParenImpCasts());
  return neg && neg->getOpcode() == UO_LNot && var(neg->getSubExpr()) == p ? test->getThen() : nullptr;
}

bool exits(const Stmt* s) {
  const auto* ret = dyn_cast_or_null<ReturnStmt>(s);
  return ret && !ret->getRetValue();
}

struct Storage {
  ASTContext& ctx;
  Calls& calls;
  const VarDecl* owner;
  bool live = true;
  bool initialized = false;
  std::set<const VarDecl*> loans{};

  // A dynamic count proves only the first element, under a positive
  // count guard. No multiplication or general range inference is used.
  const ParmVarDecl* dynamicCount = nullptr;
  uint64_t count = 1;

  bool deref(const Expr* e) const {
    if (const auto* a = dyn_cast<ArraySubscriptExpr>(e->IgnoreParenImpCasts())) {
      const auto* i = dyn_cast<IntegerLiteral>(a->getIdx()->IgnoreParenImpCasts());
      return i && i->getValue().getLimitedValue() < count && var(a->getBase()) == owner;
    }
    if (!count) return false;
    const auto* u = dyn_cast<UnaryOperator>(e->IgnoreParenImpCasts());
    if (!u || u->getOpcode() != UO_Deref) return false;
    const auto* v = var(u->getSubExpr());
    return v == owner || loans.contains(v);
  }

  std::string step(const Stmt* s) {
    const auto* call = dyn_cast<CallExpr>(s);
    if (library(call, "free", 1)) {
      if (!live) return "second free";
      if (var(call->getArg(0)) != owner) return "free requires the original base";
      live = false;
      calls.push_back(call->getDirectCallee());
      return {};
    }
    if (!live) return "use after free";
    if (const auto* test = dyn_cast<IfStmt>(s); test && dynamicCount && !test->isConsteval() &&
        !test->isConstexpr() && !test->getInit() && !test->getConditionVariable() && !test->getElse() &&
        var(test->getCond()) == dynamicCount) {
      const auto* body = dyn_cast<CompoundStmt>(test->getThen());
      if (!body) return "requires a guarded element block";
      Storage branch = *this;
      branch.dynamicCount = nullptr;
      branch.count = 1;
      for (const auto* child : body->body()) {
        if (auto why = branch.step(child); !why.empty()) return why;
        if (!branch.live) return "conditional free leaves a live alternative";
      }
      return {};
    }
    if (isa<CXXDeleteExpr>(s)) return "delete cannot release C storage";
    if (const auto* b = dyn_cast<BinaryOperator>(s); b && b->getOpcode() == BO_Assign &&
        deref(b->getLHS()) && isa<IntegerLiteral>(b->getRHS()->IgnoreParenImpCasts())) {
      initialized = true;
      return {};
    }
    if (const auto* v = localVar(s)) {
      if (ctx.hasSameType(v->getType(), owner->getType()) &&
          (var(v->getInit()) == owner || loans.contains(var(v->getInit())))) {
        loans.insert(v);
        return {};
      }
      if (ctx.hasSameType(v->getType(), ctx.IntTy) && deref(v->getInit()))
        return initialized ? "" : "read before initialization";
    }
    return "unsupported C storage operation";
  }
};
}  // namespace

// Return true only for this protocol. A nonempty reason rejects the body.
bool cStorage(const FunctionDecl& fd, std::vector<const FunctionDecl*>& calls, std::string& reason) {
  if (isa<CXXMethodDecl>(fd) || fd.isTemplated() || fd.isVariadic() || fd.hasAttrs() ||
      !fd.getReturnType()->isVoidType() || fd.getNumParams() > 1 || !fd.getASTContext().getLangOpts().CPlusPlus20)
    return false;
  const auto* count = fd.getNumParams() ? fd.getParamDecl(0) : nullptr;
  if (count && (!fd.getASTContext().hasSameType(count->getType(), fd.getASTContext().getSizeType()) ||
                count->hasDefaultArg() || count->hasAttrs())) return false;
  const auto* body = dyn_cast_or_null<CompoundStmt>(fd.getBody());
  if (!body || body->body_empty()) return false;
  const auto* first = body->body_front();
  if (const auto* call = dyn_cast<CallExpr>(first); body->size() == 1 && library(call, "free", 1) &&
      isa<CXXNullPtrLiteralExpr>(call->getArg(0)->IgnoreParenImpCasts())) {
    calls.push_back(call->getDirectCallee());
    return true;
  }
  const auto* owner = localVar(first);
  const auto* call = allocation(owner);
  const bool zeroed = library(call, "calloc", 2);
  if (!zeroed && !library(call, "malloc", 1)) return false;
  ASTContext& ctx = fd.getASTContext();
  if (!ctx.hasSameType(owner->getType(), ctx.getPointerType(ctx.IntTy)) || !intSize(call->getArg(zeroed ? 1 : 0), ctx)) {
    reason = "requires int storage of the matching size";
    return true;
  }
  calls.push_back(call->getDirectCallee());
  if (body->size() < 2 || !exits(failed(body->body_begin()[1], owner))) {
    reason = "requires a null guard before access";
    return true;
  }
  Storage state{ctx, calls, owner};
  if (zeroed) {
    const auto* n = call->getArg(0)->IgnoreParenImpCasts();
    state.initialized = true;
    if (const auto* literal = dyn_cast<IntegerLiteral>(n);
        literal && literal->getValue().getActiveBits() <= ctx.getTypeSize(ctx.getSizeType())) {
      state.count = literal->getValue().getLimitedValue();
    } else if (count && var(n) == count) {
      state.dynamicCount = count;
      state.count = 0;
    } else {
      reason = "requires a literal or size_t element count";
      return true;
    }
  }
  for (auto it = body->body_begin() + 2; it != body->body_end(); ++it) {
    reason = state.step(*it);
    if (!reason.empty()) return true;
  }
  if (state.live) reason = "live C allocation at exit";
  return true;
}
}  // namespace pork
