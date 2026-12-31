// Closed protocol for C allocation functions in C++.
#include <clang/AST/ASTContext.h>
#include <clang/AST/ExprCXX.h>
#include <clang/Basic/SourceManager.h>

#include <algorithm>
#include <initializer_list>
#include <optional>
#include <set>
#include <string_view>
#include "LibraryOrigin.hpp"

using namespace clang;

namespace pork {
namespace {

// STN-244: the reasons that name a form this rule does not cover. Any other
// reason breaks the lifetime rules in a covered form (cStorageForm).
constexpr const char* kLiveBase = "realloc requires a live base with known positive length";
constexpr const char* kPositiveSize = "realloc requires a positive size without overflow";
constexpr const char* kGuardedBlock = "requires a guarded element block";
constexpr const char* kUnsupported = "unsupported C storage operation";
constexpr const char* kIntStorage = "requires int storage of the matching size";
constexpr const char* kNullGuard = "requires a null guard before access";
constexpr const char* kElementCount = "requires a literal or size_t element count";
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

bool libraryCall(const CallExpr* call, llvm::StringRef id, unsigned arity) {
  if (!call || call->getNumArgs() != arity ||
      !isa<DeclRefExpr>(call->getCallee()->IgnoreParenImpCasts())) return false;
  const auto* f = call->getDirectCallee();
  return f && f->getIdentifier() && f->getName() == id && f->isExternC() &&
         pork::library::systemDeclaration(*f) &&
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
  uint64_t prefix = 0;
  std::set<uint64_t> written{};
  std::set<const VarDecl*> retired{};
  std::set<const VarDecl*> loans{};

  // A dynamic count proves only the first element, under a positive
  // count guard. No multiplication or general range inference is used.
  const ParmVarDecl* dynamicCount = nullptr;
  uint64_t count = 1;

  // A positive literal multiple of sizeof(int) cannot wrap size_t.
  uint64_t length(const Expr* e) const {
    if (intSize(e, ctx)) return 1;
    const auto* b = dyn_cast<BinaryOperator>(e->IgnoreParenImpCasts());
    if (!b || b->getOpcode() != BO_Mul || !ctx.hasSameType(b->getType(), ctx.getSizeType())) return 0;
    const Expr* factor = intSize(b->getRHS(), ctx) ? b->getLHS() :
                         intSize(b->getLHS(), ctx) ? b->getRHS() : nullptr;
    if (!factor) return 0;
    const auto* n = dyn_cast<IntegerLiteral>(factor->IgnoreParenImpCasts());
    if (!n || n->getValue().getActiveBits() > 63) return 0;
    const auto bytes = ctx.getTypeSizeInChars(ctx.IntTy).getQuantity();
    const auto max = llvm::APInt::getMaxValue(ctx.getTypeSize(ctx.getSizeType())).getLimitedValue();
    const auto size = n->getValue().getZExtValue();
    return size <= max / bytes ? size : 0;
  }

  std::string resize(const VarDecl* fresh, const CallExpr* call, const Stmt* guard) {
    if (!live || !ctx.hasSameType(fresh->getType(), owner->getType()) ||
        var(call->getArg(0)) != owner || dynamicCount || !count)
      return kLiveBase;
    const auto n = length(call->getArg(1));
    if (!n) return kPositiveSize;
    const auto* failure = dyn_cast_or_null<CompoundStmt>(failed(guard, fresh));
    if (!failure || failure->size() != 2 || !exits(failure->body_back()))
      return "realloc failure must release the original owner and return";
    const auto* cleanup = dyn_cast<CallExpr>(failure->body_front());
    if (!libraryCall(cleanup, "free", 1) || var(cleanup->getArg(0)) != owner)
      return "realloc failure retains the original owner";
    calls.push_back(call->getDirectCallee());
    calls.push_back(cleanup->getDirectCallee());
    // Success ends the old identity even when both addresses compare equal.
    retired.insert(owner);
    retired.insert(loans.begin(), loans.end());
    loans.clear();
    owner = fresh;
    count = n;
    prefix = std::min(prefix, n);
    std::erase_if(written, [n](uint64_t i) { return i >= n; });
    return {};
  }

  std::optional<uint64_t> element(const Expr* e) const {
    if (const auto* a = dyn_cast<ArraySubscriptExpr>(e->IgnoreParenImpCasts())) {
      const auto* i = dyn_cast<IntegerLiteral>(a->getIdx()->IgnoreParenImpCasts());
      if (i && i->getValue().getLimitedValue() < count && var(a->getBase()) == owner)
        return i->getValue().getLimitedValue();
      return {};
    }
    if (!count) return {};
    const auto* u = dyn_cast<UnaryOperator>(e->IgnoreParenImpCasts());
    if (!u || u->getOpcode() != UO_Deref) return {};
    const auto* v = var(u->getSubExpr());
    if (v == owner || loans.contains(v)) return 0;
    return {};
  }

  std::string step(const Stmt* s) {
    const auto* call = dyn_cast<CallExpr>(s);
    if (libraryCall(call, "free", 1)) {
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
      if (!body) return kGuardedBlock;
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
        var(b->getLHS()) == owner) return "realloc must use a temporary owner";
    if (const auto* b = dyn_cast<BinaryOperator>(s); b && b->getOpcode() == BO_Assign &&
        element(b->getLHS()) && isa<IntegerLiteral>(b->getRHS()->IgnoreParenImpCasts())) {
      written.insert(*element(b->getLHS()));
      return {};
    }
    if (const auto* v = localVar(s)) {
      if (ctx.hasSameType(v->getType(), owner->getType()) &&
          (var(v->getInit()) == owner || loans.contains(var(v->getInit())))) {
        loans.insert(v);
        return {};
      }
      if (const auto* u = dyn_cast<UnaryOperator>(v->getInit()->IgnoreParenImpCasts());
          u && u->getOpcode() == UO_Deref && retired.contains(var(u->getSubExpr())))
        return "retired allocation used after realloc";
      if (ctx.hasSameType(v->getType(), ctx.IntTy))
        if (auto i = element(v->getInit()))
          return *i < prefix || written.contains(*i) ? "" : "read before initialization";
    }
    return kUnsupported;
  }
};
}  // namespace

bool cStorageForm(std::string_view reason) {
  return std::ranges::any_of(std::initializer_list<std::string_view>{kLiveBase, kPositiveSize, kGuardedBlock,
                                                                      kUnsupported, kIntStorage, kNullGuard,
                                                                      kElementCount},
                             [&](std::string_view form) { return reason == form; });
}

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
  if (const auto* call = dyn_cast<CallExpr>(first); body->size() == 1 && libraryCall(call, "free", 1) &&
      isa<CXXNullPtrLiteralExpr>(call->getArg(0)->IgnoreParenImpCasts())) {
    calls.push_back(call->getDirectCallee());
    return true;
  }
  const auto* owner = localVar(first);
  const auto* call = allocation(owner);
  const bool zeroed = libraryCall(call, "calloc", 2);
  if (!zeroed && !libraryCall(call, "malloc", 1)) return false;
  ASTContext& ctx = fd.getASTContext();
  if (!ctx.hasSameType(owner->getType(), ctx.getPointerType(ctx.IntTy)) || !intSize(call->getArg(zeroed ? 1 : 0), ctx)) {
    reason = kIntStorage;
    return true;
  }
  calls.push_back(call->getDirectCallee());
  if (body->size() < 2 || !exits(failed(body->body_begin()[1], owner))) {
    reason = kNullGuard;
    return true;
  }
  Storage state{ctx, calls, owner};
  if (zeroed) {
    const auto* n = call->getArg(0)->IgnoreParenImpCasts();
    state.prefix = UINT64_MAX;
    if (const auto* literal = dyn_cast<IntegerLiteral>(n);
        literal && literal->getValue().getActiveBits() <= ctx.getTypeSize(ctx.getSizeType())) {
      state.count = literal->getValue().getLimitedValue();
    } else if (count && var(n) == count) {
      state.dynamicCount = count;
      state.count = 0;
    } else {
      reason = kElementCount;
      return true;
    }
  }
  for (auto it = body->body_begin() + 2; it != body->body_end(); ++it) {
    const auto* candidate = localVar(*it);
    if (const auto* resize = allocation(candidate); libraryCall(resize, "realloc", 2)) {
      if (++it == body->body_end()) {
        reason = "realloc failure requires cleanup";
        return true;
      }
      state.prefix = std::min(state.prefix, state.count);
      reason = state.resize(candidate, resize, *it);
    } else {
      reason = state.step(*it);
    }
    if (!reason.empty()) return true;
  }
  if (state.live) reason = "live C allocation at exit";
  return true;
}
}  // namespace pork
