// Checker's rules for std::async, callees, user code, call parts, moves, ownership transfer.
#include "PositionMode.hpp"
#include "MutableLambda.hpp"
#include "DeclaredEffect.hpp"
#include "ArrayData.hpp"
#include "LibraryOrigin.hpp"
#include "OwnerConsumption.hpp"
#include "MovedOwner.hpp"
#include "OwnerAssignment.hpp"
#include "TaskThread.hpp"
#include "ThreadFlow.hpp"
#include "CompositionRoot.hpp"
#include "StdFunction.hpp"
#include "Checker.hpp"
#include "LiveAfter.hpp"
#include "PureExchange.hpp"

#include <clang/AST/DynamicRecursiveASTVisitor.h>
#include <clang/Analysis/AnalysisDeclContext.h>
#include <clang/Analysis/CFG.h>
#include <clang/Lex/Lexer.h>
#include <limits>
#include "QueuePorts.hpp"
#include "FunctionPointer.hpp"
#include "Lookup.hpp"

using namespace clang;

namespace pork::localcheck {

// STN-192: what a loan that only reads lends: T for
// std::reference_wrapper<const T>, std::span<const T, E>, const T*, and the
// characters of a std::basic_string_view. Null for any other type.
QualType Checker::readOnlyLoanTarget(QualType t) const {
  t = t.getCanonicalType().getUnqualifiedType();
  if (t->isPointerType()) {
    QualType p = t->getPointeeType();
    return p.isConstQualified() && !p->isFunctionType() ? p.getUnqualifiedType() : QualType();
  }
  const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(t->getAsCXXRecordDecl());
  if (spec == nullptr || !library::inStdNamespace(*spec) || spec->getTemplateArgs().size() < 1 ||
      spec->getTemplateArgs()[0].getKind() != TemplateArgument::Type ||
      pork::library::projectDeclaration(*spec))
    return QualType();
  std::string n = spec->getSpecializedTemplate()->getQualifiedNameAsString();
  QualType a = spec->getTemplateArgs()[0].getAsType();
  if (n == "std::basic_string_view") return a;
  if ((n == "std::reference_wrapper" || n == "std::span") && a.isConstQualified()) return a.getUnqualifiedType();
  return QualType();
}

// The std::async call initializes a local std::future variable (not a
// reference), or get() or wait() is called on its result right away: the
// loan model then keeps the loans until the task is waited for.
bool Checker::waitedForHere(const CallExpr& call) const {
  auto& ctx = const_cast<ASTContext&>(types_.context());
  const Stmt* cur = &call;
  for (;;) {
    auto parents = ctx.getParents(*cur);
    if (parents.size() != 1) return false;
    if (const auto* vd = parents[0].get<VarDecl>())
      return vd->hasLocalStorage() && !vd->getType()->isReferenceType() && TypeRules::isFutureType(vd->getType());
    const auto* x = parents[0].get<Expr>();
    if (x == nullptr) return false;
    if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(x)) {
      if (m->getExtendingDecl() != nullptr) return false;
      auto up = ctx.getParents(*m);
      // A method of a base of std::future (wait() of libstdc++'s
      // __basic_future) gets the object through a cast to the base.
      while (up.size() == 1) {
        const auto* c = up[0].get<ImplicitCastExpr>();
        if (c == nullptr || (c->getCastKind() != CK_NoOp && c->getCastKind() != CK_DerivedToBase &&
                             c->getCastKind() != CK_UncheckedDerivedToBase))
          break;
        up = ctx.getParents(*c);
      }
      const auto* me = up.size() == 1 ? up[0].get<MemberExpr>() : nullptr;
      auto upper = me != nullptr ? ctx.getParents(*me) : DynTypedNodeList(DynTypedNode());
      const auto* mc = me != nullptr && upper.size() == 1 ? upper[0].get<CXXMemberCallExpr>() : nullptr;
      if (mc == nullptr || mc->getMethodDecl() == nullptr) return false;
      std::string n = mc->getMethodDecl()->getNameAsString();
      return (n == "get" || n == "wait") && TypeRules::isFutureRecord(mc->getMethodDecl()->getParent());
    }
    if (isa<ExprWithCleanups, CXXBindTemporaryExpr, ParenExpr>(x) ||
        (isa<ImplicitCastExpr>(x) && cast<ImplicitCastExpr>(x)->getCastKind() == CK_NoOp)) {
      cur = x;
      continue;
    }
    return false;
  }
}

// STN-192: `v.push_back(std::async(...))` or emplace_back on a local
// std::vector<std::future<R>> (STN-190): the vector holds the task's loans
// that read until its end.
bool Checker::heldByFutureVector(const CallExpr& call) const {
  auto& ctx = const_cast<ASTContext&>(types_.context());
  const Stmt* cur = &call;
  for (;;) {
    auto parents = ctx.getParents(*cur);
    if (parents.size() != 1) return false;
    const auto* x = parents[0].get<Expr>();
    if (x == nullptr) return false;
    if (isa<MaterializeTemporaryExpr, ExprWithCleanups, CXXBindTemporaryExpr, ParenExpr>(x) ||
        (isa<ImplicitCastExpr>(x) && cast<ImplicitCastExpr>(x)->getCastKind() == CK_NoOp) ||
        (isa<CXXConstructExpr>(x) && cast<CXXConstructExpr>(x)->getNumArgs() == 1 &&
         cast<CXXConstructExpr>(x)->getConstructor()->isMoveConstructor())) {
      cur = x;
      continue;
    }
    const auto* mc = dyn_cast<CXXMemberCallExpr>(x);
    if (mc == nullptr || mc->getMethodDecl() == nullptr || mc->getNumArgs() != 1) return false;
    std::string n = mc->getMethodDecl()->getNameAsString();
    if (n != "push_back" && n != "emplace_back") return false;
    const auto* d = dyn_cast<DeclRefExpr>(mc->getImplicitObjectArgument()->IgnoreParenImpCasts());
    const auto* vd = d != nullptr ? dyn_cast<VarDecl>(d->getDecl()) : nullptr;
    return vd != nullptr && vd->isLocalVarDecl() && !futureVectorElement(vd->getType()).isNull();
  }
}

// STN-205: std::span<T> with T not const: a task may write through it.
bool Checker::mutableSpan(QualType t) {
  const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(
      t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl());
  return spec != nullptr && spec->getSpecializedTemplate()->getQualifiedNameAsString() == "std::span" &&
         spec->getTemplateArgs().size() >= 1 && spec->getTemplateArgs()[0].getKind() == TemplateArgument::Type &&
         !spec->getTemplateArgs()[0].getAsType().isConstQualified();
}

static const Expr* stripCopies(const Expr* e) {
  for (;;) {
    e = e->IgnoreParenImpCasts();
    if (const auto* w = dyn_cast<ExprWithCleanups>(e)) e = w->getSubExpr();
    else if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(e)) e = m->getSubExpr();
    else if (const auto* b = dyn_cast<CXXBindTemporaryExpr>(e)) e = b->getSubExpr();
    else if (const auto* f = dyn_cast<CXXFunctionalCastExpr>(e)) e = f->getSubExpr();
    else if (const auto* ce = dyn_cast<CXXConstructExpr>(e);
             ce != nullptr && ce->getNumArgs() == 1 && ce->getConstructor()->isCopyOrMoveConstructor())
      e = ce->getArg(0);
    else return e;
  }
}

// STN-205: e reaches an argument of std::async through copies, a span's
// first, last or subspan, or the making of a span.
// STN-206: the type std::jthread of the library.
static bool jthreadType(QualType t) {
  const CXXRecordDecl* rd = t.getCanonicalType()->getAsCXXRecordDecl();
  return rd != nullptr && rd->getQualifiedNameAsString() == "std::jthread" &&
         pork::library::systemDeclaration(*rd);
}

// STN-206, STN-249: std::jthread, or std::thread (only in the form
// jthreadLocal allows for it).
static bool taskThreadType(QualType t) { return pork::taskThreadRecord(t.getCanonicalType()->getAsCXXRecordDecl()); }

static bool toAsyncArgument(ASTContext& ctx, const Stmt* e) {
  for (;;) {
    DynTypedNodeList ps = ctx.getParents(*e);
    if (ps.size() != 1) return false;
    const auto* x = ps[0].get<Expr>();
    if (x == nullptr) return false;
    if (const auto* c = dyn_cast<CallExpr>(x); c != nullptr && !isa<CXXMemberCallExpr>(x)) {
      const FunctionDecl* f = c->getDirectCallee();
      return f != nullptr && library::inStdNamespace(*f) && f->getQualifiedNameAsString() == "std::async";
    }
    if (const auto* ce = dyn_cast<CXXConstructExpr>(x); ce != nullptr && taskThreadType(ce->getType()))
      return true;  // STN-206, STN-249
    if (const auto* m = dyn_cast<MemberExpr>(x)) {
      const auto* md = dyn_cast<CXXMethodDecl>(m->getMemberDecl());
      std::string n = md != nullptr ? md->getNameAsString() : "";
      if (n != "first" && n != "last" && n != "subspan") return false;
    } else if (!isa<ParenExpr, ImplicitCastExpr, MaterializeTemporaryExpr, CXXBindTemporaryExpr, ExprWithCleanups,
                    CXXConstructExpr, CXXFunctionalCastExpr, CXXMemberCallExpr>(x)) {
      return false;
    }
    e = x;
  }
}

// STN-205: a local std::span variable that is only used to give parts of its
// elements to std::async (toAsyncArgument), or for size() and empty(): the
// function writes nothing through it, and it keeps its elements.
bool Checker::spanOnlyRead(const VarDecl& s) {
  const auto* fd = dyn_cast_or_null<FunctionDecl>(s.getParentFunctionOrMethod());
  if (fd == nullptr || fd->getBody() == nullptr) return false;
  ASTContext& ctx = s.getASTContext();
  bool ok = true;
  std::function<void(const Stmt*)> walk = [&](const Stmt* st) {
    if (st == nullptr || !ok) return;
    if (const auto* d = dyn_cast<DeclRefExpr>(st); d != nullptr && d->getDecl() == &s) {
      const Stmt* at = d;
      for (;;) {
        DynTypedNodeList ps = ctx.getParents(*at);
        if (ps.size() != 1) { ok = false; return; }
        const auto* x = ps[0].get<Expr>();
        if (x == nullptr) { ok = false; return; }
        if (isa<ParenExpr>(x) || (isa<ImplicitCastExpr>(x) && cast<ImplicitCastExpr>(x)->getCastKind() == CK_NoOp)) {
          at = x;
          continue;
        }
        if (const auto* m = dyn_cast<MemberExpr>(x)) {
          const auto* md = dyn_cast<CXXMethodDecl>(m->getMemberDecl());
          std::string n = md != nullptr ? md->getNameAsString() : "";
          ok = n == "size" || n == "empty" || toAsyncArgument(ctx, d);
          return;
        }
        ok = toAsyncArgument(ctx, d);
        return;
      }
    }
    for (const Stmt* c : st->children()) walk(c);
  };
  walk(fd->getBody());
  return ok;
}

// STN-205: the array a std::span is made of, with its number of elements:
// `std::span<T>(a)`, or a local span variable that is only read and was
// made so, a a std::array<T, N> or T[N] (a variable or a parameter).
const ValueDecl* Checker::spanArray(const Expr* e, unsigned long long& n) const {
  e = stripCopies(e);
  if (const auto* d = dyn_cast<DeclRefExpr>(e)) {
    const auto* vd = dyn_cast<VarDecl>(d->getDecl());
    if (vd == nullptr || isa<ParmVarDecl>(vd) || !vd->hasLocalStorage() || vd->getType()->isReferenceType() ||
        !mutableSpan(vd->getType()) || vd->getInit() == nullptr || !spanOnlyRead(*vd))
      return nullptr;
    return spanArray(vd->getInit(), n);
  }
  const auto* ce = dyn_cast<CXXConstructExpr>(e);
  if (ce == nullptr || ce->getNumArgs() != 1 || !mutableSpan(ce->getType())) return nullptr;
  const auto* d = dyn_cast<DeclRefExpr>(ce->getArg(0)->IgnoreParenImpCasts());
  const auto* vd = d != nullptr ? dyn_cast<VarDecl>(d->getDecl()) : nullptr;
  if (vd == nullptr || (!vd->hasLocalStorage() && !isa<ParmVarDecl>(vd))) return nullptr;
  QualType t = vd->getType().getNonReferenceType().getCanonicalType();
  if (const auto* at = dyn_cast<ConstantArrayType>(t.getTypePtr())) {
    n = at->getSize().getZExtValue();
    return vd;
  }
  const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(t->getAsCXXRecordDecl());
  if (spec == nullptr || spec->getSpecializedTemplate()->getQualifiedNameAsString() != "std::array" ||
      spec->getTemplateArgs().size() != 2 || spec->getTemplateArgs()[1].getKind() != TemplateArgument::Integral)
    return nullptr;
  n = spec->getTemplateArgs()[1].getAsIntegral().getZExtValue();
  return vd;
}

// STN-205: k in `s.first(k)` or `s.subspan(k)` as a variable: a parameter
// or local of unsigned integer type that is only read in its function, after
// a guard `if (k > G) return ...;` (or `G < k`, `k >= G + 1`, `G + 1 <= k`;
// G an integer constant; the branch a return or a block ending in one, no
// else) in a statement at the top level of the function's body before the
// one with the call. Then k lies in [0, G] where the call is. The variable
// and G, or nullopt.
static std::optional<std::pair<const VarDecl*, unsigned long long>> guardedCut(const Expr* x, ASTContext& ctx) {
  x = x->IgnoreParenImpCasts();
  const auto* d = dyn_cast<DeclRefExpr>(x);
  const auto* k = d != nullptr ? dyn_cast<VarDecl>(d->getDecl()) : nullptr;
  if (k == nullptr || !k->hasLocalStorage() || k->getType()->isReferenceType() ||
      !k->getType()->isUnsignedIntegerType() || k->getType()->isBooleanType())
    return std::nullopt;
  // The top-level statement of the function's body that holds the call.
  const Stmt* top = x;
  const CompoundStmt* body = nullptr;
  for (DynTypedNodeList ps = ctx.getParents(*top); ps.size() == 1; ps = ctx.getParents(*top)) {
    if (const auto* fd = ps[0].get<FunctionDecl>()) {
      body = dyn_cast_or_null<CompoundStmt>(fd->getBody());
      if (body == nullptr || fd != k->getParentFunctionOrMethod()) return std::nullopt;
      break;
    }
    const Stmt* up = ps[0].get<Stmt>();
    if (up == nullptr) {
      // A declaration between statements (`auto a = std::async(...);`).
      const auto* vd = ps[0].get<VarDecl>();
      DynTypedNodeList ds = vd != nullptr ? ctx.getParents(*vd) : DynTypedNodeList(DynTypedNode());
      up = ds.size() == 1 ? ds[0].get<DeclStmt>() : nullptr;
      if (up == nullptr) return std::nullopt;
    }
    if (isa<CompoundStmt>(up) && ctx.getParents(*up).size() == 1 && ctx.getParents(*up)[0].get<FunctionDecl>()) {
      body = cast<CompoundStmt>(up);
      break;
    }
    top = up;
  }
  if (body == nullptr) return std::nullopt;
  // k is only read: every use is the operand of an lvalue-to-rvalue cast.
  struct Uses : DynamicRecursiveASTVisitor {
    const VarDecl* k;
    ASTContext* ctx;
    bool written = false;
    bool VisitDeclRefExpr(DeclRefExpr* e) override {
      if (e->getDecl() != k) return true;
      const Stmt* at = e;
      for (DynTypedNodeList ps = ctx->getParents(*at); ps.size() == 1; ps = ctx->getParents(*at)) {
        const auto* p = ps[0].get<Expr>();
        if (p != nullptr && isa<ParenExpr>(p)) {
          at = p;
          continue;
        }
        const auto* c = dyn_cast_or_null<ImplicitCastExpr>(p);
        if (c == nullptr || c->getCastKind() != CK_LValueToRValue) written = true;
        return true;
      }
      written = true;
      return true;
    }
  } uses;
  uses.k = k;
  uses.ctx = &ctx;
  uses.TraverseStmt(const_cast<CompoundStmt*>(body));
  if (uses.written) return std::nullopt;
  // The guard, before `top`.
  for (const Stmt* s : body->body()) {
    if (s == top) break;
    const auto* g = dyn_cast<IfStmt>(s);
    if (g == nullptr || g->getElse() != nullptr || g->getInit() != nullptr || g->hasVarStorage()) continue;
    const Stmt* then = g->getThen();
    if (const auto* cs = dyn_cast<CompoundStmt>(then)) then = cs->body_empty() ? nullptr : cs->body_back();
    if (!isa_and_nonnull<ReturnStmt>(then)) continue;
    const auto* b = dyn_cast<BinaryOperator>(g->getCond()->IgnoreParenImpCasts());
    if (b == nullptr) continue;
    auto isK = [&](const Expr* e) {
      const auto* r = dyn_cast<DeclRefExpr>(e->IgnoreParenImpCasts());
      return r != nullptr && r->getDecl() == k;
    };
    auto constant = [&](const Expr* e) -> std::optional<unsigned long long> {
      Expr::EvalResult r;
      if (!e->EvaluateAsInt(r, ctx) || r.Val.getInt().isNegative()) return std::nullopt;
      return r.Val.getInt().getZExtValue();
    };
    std::optional<unsigned long long> c;
    bool strict = false;  // k > c (else k >= c)
    if (b->getOpcode() == BO_GT && isK(b->getLHS())) c = constant(b->getRHS()), strict = true;
    else if (b->getOpcode() == BO_LT && isK(b->getRHS())) c = constant(b->getLHS()), strict = true;
    else if (b->getOpcode() == BO_GE && isK(b->getLHS())) c = constant(b->getRHS());
    else if (b->getOpcode() == BO_LE && isK(b->getRHS())) c = constant(b->getLHS());
    if (!c || (!strict && *c == 0)) continue;
    return std::pair{k, strict ? *c : *c - 1};
  }
  return std::nullopt;
}

// STN-205: `s.first(k)`, `s.last(k)`, `s.subspan(k)`, `s.subspan(k, m)` or
// `s` itself, k and m constants and s a span of an array (spanArray): the
// part [lo, hi) of its elements.
std::expected<Checker::ArrayPart, std::string> Checker::arrayPart(const Expr* a) const {
  ArrayPart p;
  p.shown = sourceOf(a);
  const Expr* e = stripCopies(a);
  const Expr* object = e;
  std::string member;
  std::vector<const Expr*> args;
  if (const auto* mc = dyn_cast<CXXMemberCallExpr>(e)) {
    const CXXMethodDecl* md = mc->getMethodDecl();
    member = md != nullptr ? md->getNameAsString() : "";
    if (member != "first" && member != "last" && member != "subspan")
      return std::unexpected(taskVia_ + " with " + p.shown + ", which is not a constant part of an array (STN-205)");
    if (md->getPrimaryTemplate() != nullptr || md->getDescribedFunctionTemplate() != nullptr)
      return std::unexpected(taskVia_ + " with " + p.shown + ": the part is given as a template argument (STN-205)");
    object = mc->getImplicitObjectArgument();
    args.assign(mc->arg_begin(), mc->arg_end());
  }
  p.array = spanArray(object, p.n);
  if (p.array == nullptr)
    return std::unexpected(taskVia_ + " with the argument " + p.shown +
                           ", a std::span that the task may write through: only a constant part (first, last, "
                           "subspan) of a span of a std::array or array, made from it and only read (STN-205)");
  std::vector<unsigned long long> k;
  for (const Expr* x : args) {
    if (isa<CXXDefaultArgExpr>(x)) break;  // subspan(k): to the end
    Expr::EvalResult r;
    if (x->EvaluateAsInt(r, types_.context()) && !r.Val.getInt().isNegative()) {
      k.push_back(r.Val.getInt().getZExtValue());
      continue;
    }
    // A guarded variable k in first(k) or subspan(k), the only argument.
    bool alone = args.size() == 1 || (args.size() == 2 && isa<CXXDefaultArgExpr>(args[1]));
    if (alone && (member == "first" || member == "subspan"))
      if (auto g = guardedCut(x, const_cast<ASTContext&>(types_.context()))) {
        if (g->second > p.n)
          return std::unexpected(taskVia_ + " with " + p.shown + ", whose part may pass the end of the " +
                                 std::to_string(p.n) + " elements of '" + p.array->getNameAsString() + "': the guard leaves '" +
                                 g->first->getNameAsString() + "' up to " + std::to_string(g->second) +
                                 " (STN-205, [span.sub])");
        p.cut = g->first;
        p.cutIsHi = member == "first";
        p.bound = g->second;
        p.lo = 0;
        p.hi = p.cutIsHi ? g->second : p.n;
        return p;
      }
    return std::unexpected(taskVia_ + " with " + p.shown +
                           ", whose part is not a constant, nor first(k) or subspan(k) with k an unsigned variable "
                           "that is only read, after a guard `if (k > N) return ...;` (STN-205)");
  }
  const unsigned long long n = p.n;
  auto past = [&]() {
    return std::unexpected(taskVia_ + " with " + p.shown + ", a part past the end of the " +
                           std::to_string(n) + " elements of '" + p.array->getNameAsString() +
                           "' (STN-205, [span.sub])");
  };
  if (member.empty()) {
    p.lo = 0, p.hi = n;
  } else if (member == "first") {
    if (k.size() != 1 || k[0] > n) return past();
    p.lo = 0, p.hi = k[0];
  } else if (member == "last") {
    if (k.size() != 1 || k[0] > n) return past();
    p.lo = n - k[0], p.hi = n;
  } else {
    if (k.empty() || k[0] > n) return past();
    p.lo = k[0];
    p.hi = k.size() == 1 ? n : k[0] + k[1];
    if (k.size() == 2 && (k[1] > n - k[0])) return past();
  }
  return p;
}

// STN-205: the parts that tasks may write are pairwise disjoint within the
// function, and parts of two arrays that may be one (two references) are
// not given at all.
Reason Checker::recordArrayPart(ArrayPart p) {
  // A local reference is the array it is bound to (`auto& b = a;`, also in
  // any number of steps); bound to anything else, or to itself, it may be
  // any array.
  p.root = p.array;
  std::set<const ValueDecl*> seen;
  for (;;) {
    const auto* vd = dyn_cast<VarDecl>(p.root);
    if (vd == nullptr || isa<ParmVarDecl>(vd) || !vd->getType()->isReferenceType()) break;
    const Expr* init = vd->getInit() != nullptr ? vd->getInit()->IgnoreParenImpCasts() : nullptr;
    const auto* d = dyn_cast_or_null<DeclRefExpr>(init);
    if (d == nullptr || !isa<VarDecl>(d->getDecl()) || !seen.insert(vd).second) {
      p.unknown = true;
      break;
    }
    p.root = d->getDecl();
  }
  auto mayBeOne = [](const ArrayPart& a, const ArrayPart& b) {
    if (a.root == b.root) return false;
    if (a.unknown || b.unknown) return true;
    return a.root->getType()->isReferenceType() && b.root->getType()->isReferenceType();
  };
  for (const ArrayPart& q : arrayParts_) {
    if (mayBeOne(p, q))
      return taskVia_ + " with " + p.shown + " and " + q.shown + ", parts of '" + p.array->getNameAsString() +
             "' and '" + q.array->getNameAsString() + "', which may be the same array (STN-205)";
    // first(k) and subspan(k) with the same k: [0, k) and [k, n).
    if (p.root == q.root && p.cut != nullptr && p.cut == q.cut && p.cutIsHi != q.cutIsHi) continue;
    auto span = [](const ArrayPart& a) {
      if (a.cut == nullptr) return "[" + std::to_string(a.lo) + ", " + std::to_string(a.hi) + ")";
      return a.cutIsHi ? "[0, " + a.cut->getNameAsString() + ")"
                       : "[" + a.cut->getNameAsString() + ", " + std::to_string(a.hi) + ")";
    };
    if (p.root == q.root && (p.cut != nullptr || q.cut != nullptr) && p.lo < q.hi && q.lo < p.hi)
      return taskVia_ + " with " + p.shown + " and " + q.shown + ", parts " + span(p) + " and " + span(q) + " of '" +
             p.root->getNameAsString() +
             "' that may overlap: a part at a variable k is disjoint only from the other side of the same cut "
             "(first(k) beside subspan(k)) and from a constant part past the guard's bound (STN-205)";
    if (p.root == q.root && p.lo < q.hi && q.lo < p.hi && p.lo < p.hi && q.lo < q.hi)
      return taskVia_ + " with " + p.shown + " and " + q.shown + ", parts [" + std::to_string(p.lo) + ", " +
             std::to_string(p.hi) + ") and [" + std::to_string(q.lo) + ", " + std::to_string(q.hi) + ") of '" +
             p.root->getNameAsString() + "' that overlap: two tasks may write the same elements (STN-205)";
  }
  arrayParts_.push_back(p);
  return std::nullopt;
}

// STN-207: a std type that hides what it holds (std::any, the function
// wrappers): it may hold a std::shared_ptr of anything, its type says
// nothing of it. Its name and why, or nullopt.
static std::optional<std::string> hidesWhatItHolds(const CXXRecordDecl* rd) {
  if (rd == nullptr || !library::inStdNamespace(*rd)) return std::nullopt;
  std::string n = rd->getQualifiedNameAsString();
  if (n == "std::any") return n + ", which may hold a std::shared_ptr that both sides may write";
  if (n == "std::function" || n == "std::move_only_function" || n == "std::copyable_function" ||
      n == "std::function_ref")
    return n + ", whose target may hold a std::shared_ptr that both sides may write";
  return std::nullopt;
}

// STN-207: a std::shared_ptr or std::weak_ptr through which both sides may
// write the same object, anywhere in t: in a field, a base, an element of
// an array or of a std class template (optional, variant, tuple, pair,
// array, vector, ...), or behind a std::shared_ptr<const T>.
static std::optional<std::string> sharedWritable(QualType t, std::set<const Type*>& seen) {
  t = t.getNonReferenceType().getCanonicalType();
  if (const auto* at = dyn_cast<ArrayType>(t.getTypePtr())) return sharedWritable(at->getElementType(), seen);
  if (!seen.insert(t.getUnqualifiedType().getTypePtr()).second) return std::nullopt;
  const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
  if (rd == nullptr || !rd->hasDefinition()) return std::nullopt;
  rd = rd->getDefinition();
  if (auto h = hidesWhatItHolds(rd)) return "a " + *h;
  if (const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(rd); spec != nullptr && library::inStdNamespace(*spec)) {
    std::string n = spec->getSpecializedTemplate()->getQualifiedNameAsString();
    const TemplateArgumentList& args = spec->getTemplateArgs();
    if ((n == "std::shared_ptr" || n == "std::weak_ptr") && args.size() >= 1 &&
        args[0].getKind() == TemplateArgument::Type) {
      QualType to = args[0].getAsType();
      if (!to.isConstQualified())
        return "a " + n + " of " + to.getAsString() + " that both sides may write";
      return sharedWritable(to, seen);
    }
    // The elements of a std template are its type arguments.
    for (const TemplateArgument& a : args.asArray()) {
      if (a.getKind() == TemplateArgument::Type) {
        if (auto w = sharedWritable(a.getAsType(), seen)) return w;
      } else if (a.getKind() == TemplateArgument::Pack) {
        for (const TemplateArgument& p : a.pack_elements())
          if (p.getKind() == TemplateArgument::Type)
            if (auto w = sharedWritable(p.getAsType(), seen)) return w;
      }
    }
    return std::nullopt;
  }
  for (const CXXBaseSpecifier& b : rd->bases())
    if (auto w = sharedWritable(b.getType(), seen)) return w;
  for (const FieldDecl* f : rd->fields())
    if (auto w = sharedWritable(f->getType(), seen))
      return *w + " in the field '" + f->getNameAsString() + "' of " + rd->getNameAsString();
  return std::nullopt;
}

// STN-207: why a parameter type (or, with `result`, the result type) of a
// queue port's message may let the other side share what the caller
// reaches; nullopt when it may not.
std::optional<std::string> Checker::queueTypeProblem(QualType t, bool result) {
  if (result && t->isVoidType()) return std::nullopt;
  QualType u = t;
  if (const auto* r = t->getAs<ReferenceType>()) {
    if (result) return std::string("a reference");
    u = r->getPointeeType();
    if (isa<LValueReferenceType>(r) && !u.isConstQualified())
      return std::string("a reference the port may write or keep");
  }
  u = u.getCanonicalType().getUnqualifiedType();
  if (u->isPointerType() || u->isMemberPointerType()) return std::string("a pointer the port may keep");
  const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(u->getAsCXXRecordDecl());
  std::string n = spec != nullptr && library::inStdNamespace(*spec) ? spec->getSpecializedTemplate()->getQualifiedNameAsString() : "";
  QualType arg = spec != nullptr && spec->getTemplateArgs().size() >= 1 &&
                         spec->getTemplateArgs()[0].getKind() == TemplateArgument::Type
                     ? spec->getTemplateArgs()[0].getAsType()
                     : QualType();
  auto plainValue = [&](QualType v) -> std::optional<std::string> {
    if (auto w = types_.whyNotValue(v.getUnqualifiedType())) return types_.typeName(v) + ", which is not a value type" + *w;
    if (types_.borrows(v)) return types_.typeName(v) + ", which borrows";
    if (auto h = hidesWhatItHolds(v.getNonReferenceType()->getAsCXXRecordDecl())) return *h;
    std::set<const Type*> seen;
    if (auto w = sharedWritable(v, seen)) return types_.typeName(v) + ", which holds " + *w;
    return std::nullopt;
  };
  // Ownership moved in: the sender keeps nothing of it (the loan model ends
  // the loans into it at the call).
  if (n == "std::unique_ptr" && !arg.isNull()) {
    if (t->isLValueReferenceType()) return std::string("a reference to a std::unique_ptr: only one moved in");
    if (auto w = plainValue(arg)) return "a std::unique_ptr of " + *w;
    return std::nullopt;
  }
  // Shared, but never written: as a value in both threads.
  if (n == "std::shared_ptr" && !arg.isNull()) {
    if (!arg.isConstQualified()) return "a std::shared_ptr of " + types_.typeName(arg) + " that both sides may write";
    if (auto w = plainValue(arg)) return "a std::shared_ptr of " + *w;
    return std::nullopt;
  }
  if (n == "std::reference_wrapper") return std::string("a std::reference_wrapper the port may keep");
  // A view read during the call; the implementation copies it before it
  // returns (the queue's contract, in the assumption).
  if (!result && (n == "std::basic_string_view" || n == "std::span")) {
    QualType target = readOnlyLoanTarget(u);
    if (target.isNull()) return types_.typeName(u) + " through which the port may write";
    if (auto w = plainValue(target)) return "a view of " + *w;
    return std::nullopt;
  }
  if (auto w = plainValue(u)) return w;
  return std::nullopt;
}

// STN-207: a queue port is an interface (only pure virtual functions and a
// virtual destructor, no fields, no bases) whose messages take and give
// only what the other side cannot share with the caller.
Reason Checker::queueProblem(const CXXRecordDecl& rd) {
  const CXXRecordDecl* def = rd.getDefinition() != nullptr ? rd.getDefinition() : &rd;
  if (auto it = queueChecked_.find(def); it != queueChecked_.end()) return it->second;
  Reason& verdict = queueChecked_[def];
  std::string head = "calls the queue port '" + def->getQualifiedNameAsString() + "', ";
  if (def->getNumBases() != 0 || !def->field_empty())
    return verdict = head + "which has bases or fields: a queue port is an interface (STN-207)";
  for (const CXXMethodDecl* m : def->methods()) {
    if (m->isImplicit()) continue;
    if (const auto* d = dyn_cast<CXXDestructorDecl>(m)) {
      if (!d->isVirtual()) return verdict = head + "whose destructor is not virtual (STN-207)";
      continue;
    }
    if (isa<CXXConstructorDecl>(m) || (m->isCopyAssignmentOperator() || m->isMoveAssignmentOperator())) continue;
    if (!m->isPureVirtual())
      return verdict = head + "whose member '" + m->getNameAsString() + "' is not pure virtual: a queue port is an interface (STN-207)";
    for (const ParmVarDecl* p : m->parameters())
      if (auto w = queueTypeProblem(p->getType(), false))
        return verdict = head + "whose message '" + m->getNameAsString() + "' takes '" + p->getNameAsString() +
                         "' as " + *w + ": the other side may share it with the caller (STN-207)";
    if (auto w = queueTypeProblem(m->getReturnType(), true))
      return verdict = head + "whose message '" + m->getNameAsString() + "' gives " + *w +
                       ": what is received shall be a new value (STN-207)";
  }
  return verdict;
}

// STN-190: std::async(f, args...) or std::async(policy, f, args...) that
// shares nothing with the task: f is a function of the program (by name)
// or a lambda expression whose captures are copies of value types and that
// is not mutable, every argument is a value type (copied in the calling
// thread, [futures.async]/3.1: no std::ref, std::cref, pointer, view or
// iterator), and the result is a value type or void. tasks: the functions
// that run in the other thread.
// STN-190 for std::async; STN-206 for a local std::jthread (`jthread`):
// args are the call's or the constructor's arguments, at the call or the
// variable's initializer.
Reason Checker::asyncCall(const Expr& call, const std::vector<const Expr*>& args, bool jthread,
                          std::vector<std::pair<const FunctionDecl*, std::string>>& tasks) {
  const std::string via = jthread ? "starts a std::jthread" : "calls std::async";
  taskVia_ = via;
  auto waited = [&]() { return jthread || waitedForHere(cast<CallExpr>(call)); };
  unsigned i = 0;
  if (!jthread && !args.empty()) {
    QualType p = args[0]->getType().getCanonicalType().getUnqualifiedType();
    if (const auto* et = p->getAs<EnumType>(); et != nullptr && et->getDecl()->getQualifiedNameAsString() == "std::launch")
      i = 1;
  }
  if (i >= args.size()) return std::string("std::async without a function (STN-190)");
  const Expr* f = args[i];
  bool refCaptures = false;            // STN-209: a lambda that captures by reference
  std::string who;                     // the callable, as messages name it
  std::vector<QualType> copied;        // types whose special members run in the task's thread
  // F&& binds a function lvalue without decay: `std::async(sum, v)`.
  const FunctionDecl* named = functionName(f);
  if (const auto* dr = dyn_cast<DeclRefExpr>(f->IgnoreParenImpCasts()); named == nullptr && dr != nullptr)
    if (const auto* fd = dyn_cast<FunctionDecl>(dr->getDecl());
        fd != nullptr && !(isa<CXXMethodDecl>(fd) && objectMember(cast<CXXMethodDecl>(fd))))
      named = fd;
  if (named != nullptr) {
    if (inSystemHeader(*named)) return via + " with the std function '" + displayName(*named) + "' (STN-190)";
    who = "'" + named->getNameAsString() + "'";
    tasks.emplace_back(named, who);
    // The stored copy initializes the parameter in the task's thread: a
    // converting constructor of the parameter's type may run there.
    // STN-211: std's own std::stop_token, whose copy is synchronized.
    for (const ParmVarDecl* p : named->parameters())
      if (!TypeRules::isStopToken(p->getType().getNonReferenceType()))
        copied.push_back(p->getType().getNonReferenceType());
    if (!named->getReturnType()->isVoidType()) copied.push_back(named->getReturnType().getNonReferenceType());
  } else if (const LambdaExpr* le = lambdaArgument(f)) {
    const CXXRecordDecl* cls = le->getLambdaClass();
    // STN-209: a capture by reference of a local variable of a value type
    // that borrows nothing lends the task that variable, as std::ref or
    // std::cref would (the loan model: to write when the lambda writes a
    // capture). this, a capture by reference of anything else, an init
    // capture by reference and a mutable lambda stay rejected.
    for (const LambdaCapture& cap : le->captures()) {
      if (cap.capturesThis() || cap.capturesVLAType() || !cap.capturesVariable())
        return std::string(via + " with a lambda that captures this: the task would share *this (STN-190)");
      if (cap.getCaptureKind() != LCK_ByRef) continue;
      const auto* vd = dyn_cast<VarDecl>(cap.getCapturedVar());
      if (vd == nullptr || vd->isInitCapture() || !vd->hasLocalStorage())
        return via + " with a lambda that captures '" + cap.getCapturedVar()->getNameAsString() +
               "' by reference, which is not a local variable (STN-209)";
      QualType target = vd->getType().getNonReferenceType();
      if (auto w = types_.whyNotSend(target))
        return via + " with a lambda that captures '" + vd->getNameAsString() + "' by reference, which lends the task a " +
               types_.typeName(target) + ", which may not change thread" + *w + " (STN-209, STN-250)";
      refCaptures = true;
    }
    taskLambdas_.insert(le);
    const CXXMethodDecl* callOp = cls->getLambdaCallOperator();
    if (callOp == nullptr || mutableCallOperator(*callOp))
      return std::string(via + " with a mutable lambda: the task would share its state (STN-190)");
    for (const FieldDecl* fd : cls->fields()) {
      if (fd->getType()->isReferenceType()) continue;  // a capture by reference, above
      if (auto w = types_.whyNotSend(fd->getType()))
        return via + " with a lambda that captures a " + types_.typeName(fd->getType()) +
               ", which may not change thread" + *w + " (STN-190, STN-250)";
    }
    if (refCaptures && !waited())
      return via + " with a lambda that captures by reference, which lends the task what it captures: only a "
             "local std::future initialized by the call, or get() or wait() on the call, may hold the task (STN-209)";
    // STN-237: a capture that holds a shared owner lends the task the object
    // behind it until it is waited for.
    for (const FieldDecl* fd : cls->fields()) {
      std::set<std::string> owned;
      std::set<const Type*> seenShared;
      sharedTargets(fd->getType(), owned, seenShared);
      if (!owned.empty() && !waited() && !(!jthread && heldByFutureVector(cast<CallExpr>(call))))
        return via + " with a lambda that captures a std::shared_ptr of " + *owned.begin() +
               ", which lends the task the object behind it: only a local std::future initialized by the call, a "
               "local vector of futures, or get() or wait() on the call, may hold the task (STN-237)";
    }
    std::string shown = "'lambda at line " +
                        std::to_string(cls->getASTContext().getSourceManager().getPresumedLineNumber(cls->getLocation())) + "'";
    who = shown;
    // The closure is moved into the shared state and destroyed in the
    // task's thread, with every capture (a reference has no destructor).
    for (const FieldDecl* fd : cls->fields())
      if (!fd->getType()->isReferenceType()) copied.push_back(fd->getType());
    std::vector<const CXXMethodDecl*> ops;
    if (const FunctionTemplateDecl* tmpl = cls->getDependentLambdaCallOperator()) {
      for (const FunctionDecl* s : tmpl->specializations())
        if (const auto* m = dyn_cast<CXXMethodDecl>(s)) ops.push_back(m);
    } else if (const CXXMethodDecl* op = cls->getLambdaCallOperator()) {
      ops.push_back(op);
    }
    if (ops.empty()) return std::string(via + " with a lambda without an instantiated call operator (STN-190)");
    // The body is checked as part of this function; what it calls runs in
    // the other thread: std there is checked here, the program's own
    // functions transitively where the verdicts are known (Classify).
    for (const CXXMethodDecl* op : ops) {
      // A default argument is evaluated where std::async's invoke calls the
      // lambda, in the task's thread, and is no part of the body.
      for (const ParmVarDecl* p : op->parameters())
        if (p->hasDefaultArg())
          return via + " with " + shown + ", which has a default argument for '" +
                 p->getNameAsString() + "', evaluated in the task's thread (STN-190)";
      // As for a named function: the stored copies initialize the call
      // operator's parameters in the task's thread (a converting
      // constructor may run there), and the result is moved from there.
      for (const ParmVarDecl* p : op->parameters()) copied.push_back(p->getType().getNonReferenceType());
      if (!op->getReturnType()->isVoidType()) copied.push_back(op->getReturnType().getNonReferenceType());
      const LambdaBody& body = lambdaBody(*op);
      if (body.reason) return "in lambda argument: " + *body.reason;
      for (const auto& [key, c] : body.callees) {
        if (key.starts_with(kAsyncPrefix) || key.starts_with(kOrderPrefix)) continue;
        bool leaf = !key.starts_with("c:") || c.qualifiedName.starts_with("std::") ||
                    c.qualifiedName.starts_with("__gnu_cxx::") || c.qualifiedName.find(' ') != std::string::npos;
        if (leaf) {
          if (auto r = asyncLeafProblem(key, c))
            return via + " with " + shown + ", which runs in another thread and " + *r + " (STN-190)";
        } else {
          tasks.emplace_back(nullptr, shown + "|" + key);
        }
      }
    }
  } else {
    return std::string(via + " with something other than the name of a function or a lambda "
                       "expression (STN-190)");
  }
  // STN-205: a part of an array that the task may write; then no other
  // argument borrows.
  bool writes = false;
  for (unsigned j = i + 1; j < args.size(); ++j) writes = writes || mutableSpan(args[j]->getType());
  if (writes && refCaptures)
    return via + " with a lambda that captures by reference beside a part of an array that the task may write: "
           "only that part may be borrowed (STN-205)";
  for (unsigned j = i + 1; j < args.size(); ++j) {
    const Expr* a = args[j];
    QualType at = a->getType().getNonReferenceType().getUnqualifiedType();
    if (mutableSpan(at)) {
      auto part = arrayPart(a);
      if (!part) return part.error();
      QualType element = cast<ClassTemplateSpecializationDecl>(at.getCanonicalType()->getAsCXXRecordDecl())
                             ->getTemplateArgs()[0].getAsType();
      if (auto w = types_.whyNotSend(element))
        return via + " with the argument " + sourceOf(a) + ", which lends the task a " +
               types_.typeName(element) + ", which may not change thread" + *w + " (STN-205, STN-250)";
      if (!waited())
        return via + " with the argument " + sourceOf(a) +
               ", which lends the task what it borrows: only a local std::future initialized by the call, or "
               "get() or wait() on the call, may hold the task (STN-205)";
      if (auto r = recordArrayPart(*part)) return r;
      copied.push_back(at);
      continue;
    }
    if (writes && types_.borrows(at))
      return via + " with " + sourceOf(a) +
             " beside a part of an array that the task may write: only that part may be borrowed (STN-205)";
    // STN-192: a loan the task only reads through, while the caller only
    // reads too (the loan model): std::cref, std::span<const T>,
    // std::string_view, const T*.
    if (QualType target = readOnlyLoanTarget(at); !target.isNull()) {
      // A value type has no mutable member (STN-2), so a const access
      // changes nothing the other thread reads.
      if (auto w = types_.whyNotSync(target))
        return via + " with the argument " + sourceOf(a) + ", which lends the task a " +
               types_.typeName(target) + ", which may not be shared" + *w + " (STN-192, STN-250)";
      if (!waited() && !(!jthread && heldByFutureVector(cast<CallExpr>(call))))
        return via + " with the argument " + sourceOf(a) +
               ", which lends the task what it borrows: only a local std::future initialized by the call, a local "
               "vector of futures, or get() or wait() on the call, may hold the task (STN-192)";
      copied.push_back(at);
      continue;
    }
    if (const CXXRecordDecl* rd = at->getAsCXXRecordDecl();
        rd != nullptr && rd->getQualifiedNameAsString() == "std::reference_wrapper") {
      // STN-206, STN-208: std::ref lends the task (a std::jthread's thread
      // or a std::async task) the object to write: the loan model keeps the
      // caller off it until join() or get().
      const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(rd);
      QualType target = spec != nullptr && spec->getTemplateArgs().size() == 1 ? spec->getTemplateArgs()[0].getAsType() : QualType();
      const std::string rule = jthread ? "STN-206" : "STN-208";
      if (target.isNull())
        return via + " with " + sourceOf(a) + ", which shares it with the task (STN-190)";
      // STN-224: only std::ref(x) in the call itself; the loan model keeps x
      // for the task from there. A copy of a wrapper the function holds
      // (`r`, `v[0]`) would let a second task or the wrapper write x too.
      const Expr* bare = a->IgnoreImplicit();
      for (;;) {
        if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(bare)) bare = m->getSubExpr()->IgnoreImplicit();
        else if (const auto* ce = dyn_cast<CXXConstructExpr>(bare);
                 ce != nullptr && ce->getNumArgs() == 1 && ce->getConstructor()->isCopyOrMoveConstructor())
          bare = ce->getArg(0)->IgnoreImplicit();
        else break;
      }
      const auto* refCall = dyn_cast<CallExpr>(bare);
      if (refCall == nullptr || refCall->getDirectCallee() == nullptr ||
          refCall->getDirectCallee()->getQualifiedNameAsString() != "std::ref")
        return via + " with the argument " + sourceOf(a) +
               ", a std::reference_wrapper other than std::ref(x) in the call: only that form lends the task x "
               "to write (" + rule + ", STN-224)";
      if (writes)
        return via + " with " + sourceOf(a) +
               " beside a part of an array that the task may write: only that part may be borrowed (STN-205)";
      if (auto w = types_.whyNotSend(target))
        return via + " with the argument " + sourceOf(a) + ", which lends the task a " + types_.typeName(target) +
               ", which may not change thread" + *w + " (" + rule + ", STN-250)";
      if (!waited())
        return via + " with the argument " + sourceOf(a) +
               ", which lends the task what it borrows: only a local std::future initialized by the call, or "
               "get() or wait() on the call, may hold the task (STN-208)";
      copied.push_back(at);
      continue;
    }
    if (auto w = types_.whyNotSend(at))
      return via + " with the argument " + sourceOf(a) + " of type " + types_.typeName(at) +
             ", which may not change thread" + *w + " (STN-190, STN-250)";
    // STN-237: a shared owner lends the task the object behind it until it
    // is waited for.
    {
      std::set<std::string> owned;
      std::set<const Type*> seenShared;
      sharedTargets(at, owned, seenShared);
      if (!owned.empty() && !waited() && !(!jthread && heldByFutureVector(cast<CallExpr>(call))))
        return via + " with the argument " + sourceOf(a) + ", which holds a std::shared_ptr of " + *owned.begin() +
               " and lends the task the object behind it: only a local std::future initialized by the call, a local "
               "vector of futures, or get() or wait() on the call, may hold the task (STN-237)";
    }
    copied.push_back(at);
  }
  // The result is moved into the shared state in the task's thread.
  if (const auto* fs = jthread ? nullptr : dyn_cast_or_null<ClassTemplateSpecializationDecl>(call.getType()->getAsCXXRecordDecl());
      fs != nullptr && fs->getTemplateArgs().size() == 1 && fs->getTemplateArgs()[0].getKind() == TemplateArgument::Type &&
      !fs->getTemplateArgs()[0].getAsType()->isVoidType())
    copied.push_back(fs->getTemplateArgs()[0].getAsType().getNonReferenceType());
  // The copies are moved (or converted) and destroyed in the task's thread:
  // the program's constructors, destructors and conversion functions of
  // those types, through fields, bases and template arguments, are tasks too.
  std::set<const CXXRecordDecl*> seen;
  Reason bad;
  std::function<void(QualType)> special;
  // An expression evaluated in the task's thread (a default member
  // initializer, a default argument): the program's functions it calls are
  // tasks, std there is checked here, and a lambda in it is not followed.
  std::function<void(const Expr*, const std::string&)> evaluatedInTask = [&](const Expr* e,
                                                                             const std::string& what) {
    std::function<void(const Stmt*)> walk = [&](const Stmt* s) {
      if (s == nullptr || bad) return;
      if (isa<LambdaExpr>(s)) {
        bad = via + " with " + who + ", whose thread evaluates " + what +
              ", which holds a lambda (STN-190)";
        return;
      }
      const FunctionDecl* fn = nullptr;
      if (const auto* c = dyn_cast<CallExpr>(s)) fn = c->getDirectCallee();
      else if (const auto* c = dyn_cast<CXXConstructExpr>(s)) fn = c->getConstructor();
      if (fn != nullptr) {
        if (inSystemHeader(*fn)) {
          Callee c{displayName(*fn), trustName(*fn), true, ""};
          if (auto r = asyncLeafProblem(usrOf(*fn), c))
            bad = via + " with " + who + ", whose thread evaluates " + what + ", which " + *r + " (STN-190)";
        } else if (!fn->isImplicit() && !fn->isDefaulted()) {
          const FunctionDecl* def = fn->getDefinition() != nullptr ? fn->getDefinition() : fn;
          tasks.emplace_back(def, who + " (whose thread evaluates " + what + ")");
        }
        if (const auto* ctor = dyn_cast<CXXConstructorDecl>(fn)) special(types_.context().getCanonicalTagType(ctor->getParent()));
      }
      if (const auto* d = dyn_cast<CXXDefaultArgExpr>(s)) walk(d->getExpr());
      if (const auto* d = dyn_cast<CXXDefaultInitExpr>(s)) walk(d->getExpr());
      for (const Stmt* c : s->children()) walk(c);
    };
    walk(e);
  };
  // Every class is followed once (seen), through any depth of fields,
  // bases, array elements and template arguments.
  special = [&](QualType ty) {
    ty = ty.getCanonicalType();
    if (const auto* arr = ty->getAsArrayTypeUnsafe()) return special(arr->getElementType());
    const CXXRecordDecl* rd = ty->getAsCXXRecordDecl();
    if (rd == nullptr || !rd->hasDefinition()) return;
    rd = rd->getDefinition();
    if (!seen.insert(rd).second) return;
    if (const auto* s = dyn_cast<ClassTemplateSpecializationDecl>(rd))
      for (QualType a : typeArguments(*s)) special(a);  // a pack too: std::tuple<int, M>
    if (pork::library::systemDeclaration(*rd)) return;
    std::string of = " (whose thread runs '";
    // An implicit or defaulted special member is made of the members' and
    // bases' ones (followed below) and the fields' default member
    // initializers (walked below).
    auto add = [&](const FunctionDecl* m) {
      if (m == nullptr || m->isImplicit() || m->isDefaulted()) return;
      const FunctionDecl* def = m->getDefinition() != nullptr ? m->getDefinition() : m;
      tasks.emplace_back(def, who + of + displayName(*def) + "')");
      for (const ParmVarDecl* p : def->parameters())  // a default argument is evaluated there too
        if (p->hasDefaultArg() && !p->hasUninstantiatedDefaultArg() && !p->hasUnparsedDefaultArg())
          evaluatedInTask(p->getDefaultArg(), "a default argument of '" + displayName(*def) + "'");
    };
    for (const CXXConstructorDecl* c : rd->ctors()) add(c);
    for (const Decl* d : rd->decls())
      if (const auto* ft = dyn_cast<FunctionTemplateDecl>(d))
        for (const FunctionDecl* s : ft->specializations())
          // A specialization that overload resolution only declared is
          // never called: not used, implicit, without a body. One that is
          // used stays, with or without a body here (`extern template`
          // keeps the body in another translation unit).
          if (isa<CXXConstructorDecl, CXXConversionDecl>(s) &&
              (s->isDefined() || s->isUsed() || s->getTemplateSpecializationKind() != TSK_ImplicitInstantiation))
            add(s);
    add(rd->getDestructor());
    for (const CXXMethodDecl* m : rd->methods())
      if (isa<CXXConversionDecl>(m)) add(m);
    for (const FieldDecl* fd : rd->fields()) {
      // `long v = side();`: run by any constructor that does not set v,
      // an implicit, defaulted or inherited one too.
      if (const Expr* init = fd->getInClassInitializer())
        evaluatedInTask(init, "the initializer of '" + fd->getNameAsString() + "'");
      special(fd->getType());
    }
    for (const CXXBaseSpecifier& b : rd->bases()) special(b.getType());
  };
  for (QualType ty : copied) special(ty);
  // STN-237: the shared owners the task gets are lent to it by the loan
  // model until it is waited for (not the whole program's rule, STN-236 (g)).
  return bad;
}

// The tasks a std::async call or a std::jthread runs, for Classify (STN-190).
void Checker::recordTasks(const std::vector<std::pair<const FunctionDecl*, std::string>>& tasks, bool jthread) {
  for (const auto& [task, shown] : tasks) {
    // A lambda's task is what its body calls of the program ("shown|usr").
    std::string u = task != nullptr ? usrOf(*task) : shown.substr(shown.find('|') + 1);
    std::string s = task != nullptr ? shown : shown.substr(0, shown.find('|'));
    if (!u.empty()) callees_.emplace(std::string(kAsyncPrefix) + u, Callee{s, jthread ? "std::jthread thread" : "std::async task", true, ""});
  }
}

bool Checker::isJthread(QualType t) { return jthreadType(t); }
bool Checker::isTaskThread(QualType t) { return taskThreadType(t); }

// STN-206: `std::jthread t(f, args...);` a local that starts a thread and
// joins it at the end of its block (its destructor: request_stop(), join()).
// f and the arguments as for std::async (STN-190, STN-192, STN-205), and
// std::ref; t is only joined, asked whether joinable or asked to stop.
// STN-249: the thread must be joined on every path to destruction.
Reason Checker::jthreadLocal(const VarDecl& vd) {
  const bool plain = pork::plainThreadRecord(vd.getType().getCanonicalType()->getAsCXXRecordDecl());
  const std::string rule = plain ? "STN-249" : "STN-206";
  std::string head = "local variable '" + localName(vd) + "' of type " + (plain ? "std::thread" : "std::jthread");
  if (vd.isStaticLocal() || !vd.hasLocalStorage())
    return head + " is static: its thread may outlive what it borrows (" + rule + ")";
  if (vd.getType().isConstQualified() || vd.getType().isVolatileQualified())
    return head + " shall not be const or volatile (" + rule + ")";
  const Expr* init = vd.getInit();
  if (const auto* w = dyn_cast_or_null<ExprWithCleanups>(init)) init = w->getSubExpr();
  // `auto t = std::jthread(f, args...);` constructs t itself (the
  // temporary is elided, [dcl.init]): no move. A move or copy is still the
  // constructor of that name below.
  if (const auto* b = dyn_cast_or_null<CXXBindTemporaryExpr>(init); b != nullptr && isa<CXXTemporaryObjectExpr>(b->getSubExpr()))
    init = b->getSubExpr();
  const auto* ce = dyn_cast_or_null<CXXConstructExpr>(init);
  if (ce == nullptr || ce->getNumArgs() == 0 || ce->getConstructor()->isCopyOrMoveConstructor())
    return head + " does not start a thread of its own: only `" + std::string(plain ? "std::thread" : "std::jthread") + " t(f, args...);` (" + rule + ")";
  // The body t is a local of: the function's, or a lambda's, which is
  // checked as a function of its own (its loans too, STN-125). A thread
  // started in a lambda's body ends before the call of the lambda returns.
  const FunctionDecl* owner = moveFunction_;
  if (lambdaOperator_ != nullptr && vd.getDeclContext() == lambdaOperator_) owner = lambdaOperator_;
  if (owner == nullptr || !owner->hasBody()) {
    if (const auto* m = dyn_cast<CXXMethodDecl>(vd.getDeclContext()); m != nullptr && m->getParent()->isLambda())
      return head + ": a thread is allowed as a local of a function or of the lambda being checked (" + rule + ")";
    return head + ": cannot see the function's body (" + rule + ")";
  }
  if (plain) {
    if (const char* problem = threadJoinProblem(vd, *owner))
      return head + ": " + problem + " (STN-249)";
  } else {
    ASTContext& ctx = const_cast<ASTContext&>(types_.context());
    Reason bad;
    std::function<void(const Stmt*)> walk = [&](const Stmt* st) {
      if (st == nullptr || bad) return;
      if (const auto* d = dyn_cast<DeclRefExpr>(st); d != nullptr && d->getDecl() == &vd) {
        auto ps = ctx.getParents(*d);
        // `t.joinable()`: t is converted to const.
        while (ps.size() == 1 && ps[0].get<ImplicitCastExpr>() != nullptr &&
               ps[0].get<ImplicitCastExpr>()->getCastKind() == CK_NoOp)
          ps = ctx.getParents(*ps[0].get<ImplicitCastExpr>());
        const auto* m = ps.size() == 1 ? ps[0].get<MemberExpr>() : nullptr;
        const auto* md = m != nullptr ? dyn_cast<CXXMethodDecl>(m->getMemberDecl()) : nullptr;
        std::string n = md != nullptr ? md->getNameAsString() : "";
        if (n != "join" && n != "joinable" && n != "request_stop")
          bad = head + " is used other than by join(), joinable() or request_stop(): its thread may outlive what "
                       "it borrows (" + rule + ")";
      }
      for (const Stmt* c : st->children()) walk(c);
    };
    walk(owner->getBody());
    if (bad) return bad;
  }
  std::vector<std::pair<const FunctionDecl*, std::string>> tasks;
  if (auto r = asyncCall(*ce, std::vector<const Expr*>(ce->arg_begin(), ce->arg_end()), true, tasks)) return r;
  recordTasks(tasks, true);
  // The arguments are evaluated in the calling thread, as any argument.
  jthreadInit_ = ce;
  Reason r;
  for (const Expr* a : ce->arguments()) {
    // The name of a function: asyncCall has checked it.
    if (const auto* dr = dyn_cast<DeclRefExpr>(a->IgnoreParenImpCasts()); dr != nullptr && isa<FunctionDecl>(dr->getDecl()))
      continue;
    // std::ref(x): x is lent to the thread, not written here.
    if (const auto* c = dyn_cast<CallExpr>(a->IgnoreImplicit()); c != nullptr && c->getDirectCallee() != nullptr &&
                                                                  c->getNumArgs() == 1 &&
                                                                  c->getDirectCallee()->getQualifiedNameAsString() == "std::ref") {
      if (!r) r = expr(c->getArg(0));
      continue;
    }
    if (!r) r = expr(a);
  }
  jthreadInit_ = nullptr;
  if (r) return r;
  std::string typeLabel = plain ? "type std::thread" : "type std::jthread";
  callees_.emplace(typeLabel, Callee{plain ? "std::thread" : "std::jthread", typeLabel, true, ""});
  jthreadLocals_.insert(&vd);
  // The constructor copies the arguments in the calling thread
  // ([thread.jthread.cons]): the program's copy constructors it runs are
  // calls here, as for std::async.
  return recordUserCode(*ce->getConstructor());
}

// STN-208: every std::ref call in e is an argument of a std::async call or
// of a std::jthread's constructor (and there is one).
bool Checker::onlyTaskRefs(const Expr* e) const {
  if (e == nullptr) return false;
  // The whole full-expression (or the initializer of a variable).
  ASTContext& ctx = const_cast<ASTContext&>(types_.context());
  for (;;) {
    DynTypedNodeList ps = ctx.getParents(*e);
    if (ps.size() != 1) break;
    const auto* up = ps[0].get<Expr>();
    if (up == nullptr) break;
    e = up;
  }
  std::set<const CallExpr*> refs, args;
  auto isRef = [](const CallExpr* c) {
    const FunctionDecl* f = c->getDirectCallee();
    return f != nullptr && library::inStdNamespace(*f) && f->getQualifiedNameAsString() == "std::ref";
  };
  auto strip = [](const Expr* x) {
    for (;;) {
      x = x->IgnoreImplicit();
      if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(x)) x = m->getSubExpr();
      else if (const auto* b = dyn_cast<CXXBindTemporaryExpr>(x)) x = b->getSubExpr();
      else if (const auto* ce = dyn_cast<CXXConstructExpr>(x); ce != nullptr && ce->getNumArgs() == 1 &&
                                                               ce->getConstructor()->isCopyOrMoveConstructor())
        x = ce->getArg(0);
      else return x;
    }
  };
  std::function<void(const Stmt*)> walk = [&](const Stmt* st) {
    if (st == nullptr) return;
    if (const auto* c = dyn_cast<CallExpr>(st)) {
      if (isRef(c)) refs.insert(c);
      const FunctionDecl* f = c->getDirectCallee();
      if (f != nullptr && library::inStdNamespace(*f) && f->getQualifiedNameAsString() == "std::async")
        for (const Expr* a : c->arguments())
          if (const auto* r = dyn_cast<CallExpr>(strip(a)); r != nullptr && isRef(r)) args.insert(r);
    }
    if (const auto* ce = dyn_cast<CXXConstructExpr>(st); ce != nullptr && isTaskThread(ce->getType()))
      for (const Expr* a : ce->arguments())
        if (const auto* r = dyn_cast<CallExpr>(strip(a)); r != nullptr && isRef(r)) args.insert(r);
    for (const Stmt* c : st->children()) walk(c);
  };
  walk(e);
  return !refs.empty() && refs == args;
}

// STN-224: e (a std::ref call) is an argument of a std::async call or of a
// std::jthread's constructor, through copies and temporaries. Unknown
// (null): yes.
bool Checker::taskArgument(const Expr* e) const {
  if (e == nullptr) return true;
  ASTContext& ctx = const_cast<ASTContext&>(types_.context());
  for (;;) {
    DynTypedNodeList ps = ctx.getParents(*e);
    if (ps.size() != 1) return false;
    const auto* up = ps[0].get<Expr>();
    if (up == nullptr) return false;
    if (const auto* c = dyn_cast<CallExpr>(up)) {
      const FunctionDecl* f = c->getDirectCallee();
      return f != nullptr && library::inStdNamespace(*f) && f->getQualifiedNameAsString() == "std::async";
    }
    if (const auto* ce = dyn_cast<CXXConstructExpr>(up); ce != nullptr && isTaskThread(ce->getType())) return true;
    if (const auto* ce = dyn_cast<CXXConstructExpr>(up);
        ce != nullptr && !(ce->getNumArgs() == 1 && ce->getConstructor()->isCopyOrMoveConstructor()))
      return false;
    if (!isa<ImplicitCastExpr, MaterializeTemporaryExpr, CXXBindTemporaryExpr, CXXConstructExpr, ParenExpr>(up))
      return false;
    e = up;
  }
}

// STN-191, [iterator.requirements.general]: a range [first, last) given to
// std is valid only when last is reachable from first. Two positions in one
// array whose length the type gives, with first after last, make the call
// undefined whatever the elements are (`std::find(std::end(a),
// std::begin(a), x)`). With a run-time length (`c.data() + c.size()`,
// `c.data()`) the call is undefined only for a non-empty container: a
// question of values, Silver's.
namespace {
// A local pointer variable whose every use in its function reads its value
// (no assignment, step, address, reference or capture that writes): its
// value is its initialiser's wherever it is read.
const Expr* readOnlyInit(const Expr* e, ASTContext& ctx) {
  const auto* dr = dyn_cast<DeclRefExpr>(e);
  const auto* vd = dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
  if (vd == nullptr || isa<ParmVarDecl>(vd) || !vd->hasLocalStorage() || !vd->getType()->isPointerType() ||
      vd->getInit() == nullptr)
    return nullptr;
  const auto* fn = dyn_cast_or_null<FunctionDecl>(vd->getParentFunctionOrMethod());
  if (fn == nullptr || !fn->hasBody()) return nullptr;
  struct Uses : DynamicRecursiveASTVisitor {
    const VarDecl* v;
    std::vector<const DeclRefExpr*> found;
    explicit Uses(const VarDecl* v) : v(v) { ShouldVisitLambdaBody = true; }
    bool VisitDeclRefExpr(DeclRefExpr* d) override {
      if (d->getDecl() == v) found.push_back(d);
      return true;
    }
  } uses(vd);
  uses.TraverseStmt(const_cast<Stmt*>(fn->getBody()));
  for (const DeclRefExpr* d : uses.found) {
    DynTypedNodeList up = ctx.getParentMapContext().getParents(*d);
    const auto* read = up.empty() ? nullptr : up[0].get<ImplicitCastExpr>();
    if (read == nullptr || read->getCastKind() != CK_LValueToRValue) return nullptr;
  }
  return vd->getInit();
}

// A local pointer variable that the function writes only by assignment
// statements `v = x;` standing directly in a block (not in a lambda, a
// condition or a larger expression), and otherwise only reads, in a
// function without goto: the values that may reach a read `e`. In
// straight-line code that is the last such assignment, or the declaration,
// before it. Where more than one may reach (a statement before the read that
// assigns v deeper down, `if (c) v = x;`, a loop around the read that
// assigns v, a read in a switch body), the definitions that reach the read
// in the function's CFG (reachingInCfg). A try around the read that assigns
// v gives none, as an uninitialised declaration does.
std::vector<const Expr*> reachingInCfg(const DeclRefExpr& read, const VarDecl& vd, const FunctionDecl& fn,
                                       const std::vector<const BinaryOperator*>& assignments);

std::vector<const Expr*> reachingAssignment(const Expr* e, ASTContext& ctx) {
  const auto* dr = dyn_cast<DeclRefExpr>(e);
  const auto* vd = dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
  if (vd == nullptr || isa<ParmVarDecl>(vd) || !vd->hasLocalStorage() || !vd->getType()->isPointerType())
    return {};
  const auto* fn = dyn_cast_or_null<FunctionDecl>(vd->getParentFunctionOrMethod());
  if (fn == nullptr || !fn->hasBody()) return {};
  struct Uses : DynamicRecursiveASTVisitor {
    const VarDecl* v;
    std::vector<const DeclRefExpr*> found;
    bool jumps = false;
    explicit Uses(const VarDecl* v) : v(v) { ShouldVisitLambdaBody = true; }
    bool VisitDeclRefExpr(DeclRefExpr* d) override {
      if (d->getDecl() == v) found.push_back(d);
      return true;
    }
    bool VisitGotoStmt(GotoStmt*) override { return !(jumps = true); }
    bool VisitIndirectGotoStmt(IndirectGotoStmt*) override { return !(jumps = true); }
  } uses(vd);
  uses.TraverseStmt(const_cast<Stmt*>(fn->getBody()));
  if (uses.jumps) return {};
  ParentMapContext& parents = ctx.getParentMapContext();
  auto parentOf = [&](const DynTypedNode& n) -> std::optional<DynTypedNode> {
    DynTypedNodeList up = parents.getParents(n);
    if (up.empty()) return std::nullopt;
    return up[0];
  };
  // Every ancestor up to the body, none of them a lambda.
  auto inBody = [&](const Stmt* s) {
    for (std::optional<DynTypedNode> n = DynTypedNode::create(*s); n; n = parentOf(*n)) {
      if (n->get<LambdaExpr>() != nullptr) return false;
      if (n->get<Stmt>() == fn->getBody()) return true;
    }
    return false;
  };
  // An assignment statement as it stands in its block: `v = x;`, or with
  // the temporaries of x (`v = std::find(v, e, 1);`, the 1 bound to a
  // const T&) in an ExprWithCleanups around it.
  auto statement = [](const Stmt* s) -> const BinaryOperator* {
    if (const auto* w = dyn_cast_or_null<ExprWithCleanups>(s)) s = w->getSubExpr();
    return dyn_cast_or_null<BinaryOperator>(s);
  };
  std::vector<const BinaryOperator*> assignments;
  for (const DeclRefExpr* d : uses.found) {
    std::optional<DynTypedNode> up = parentOf(DynTypedNode::create(*d));
    // `return v;` reads v as an xvalue (the implicit move, [class.copy.elision]):
    // a NoOp cast before the read.
    if (const auto* x = up ? up->get<ImplicitCastExpr>() : nullptr; x != nullptr && x->getCastKind() == CK_NoOp)
      up = parentOf(*up);
    if (!up) return {};
    if (const auto* read = up->get<ImplicitCastExpr>(); read != nullptr && read->getCastKind() == CK_LValueToRValue)
      continue;
    const auto* a = up->get<BinaryOperator>();
    if (a == nullptr || a->getOpcode() != BO_Assign || a->getLHS()->IgnoreParens() != d) return {};
    // The statement `v = x;` (with its temporaries) and where it stands: in
    // a block, or as the whole body of an if, else, loop or case label.
    const Stmt* stmt = a;
    std::optional<DynTypedNode> block = parentOf(*up);
    if (block && block->get<ExprWithCleanups>() != nullptr) {
      stmt = block->get<ExprWithCleanups>();
      block = parentOf(*block);
    }
    const Stmt* holder = block ? block->get<Stmt>() : nullptr;
    bool body = false;
    if (holder == nullptr) body = false;
    else if (isa<CompoundStmt>(holder)) body = true;
    else if (const auto* i = dyn_cast<IfStmt>(holder)) body = i->getThen() == stmt || i->getElse() == stmt;
    else if (const auto* f = dyn_cast<ForStmt>(holder)) body = f->getBody() == stmt;
    else if (const auto* w = dyn_cast<WhileStmt>(holder)) body = w->getBody() == stmt;
    else if (const auto* d = dyn_cast<DoStmt>(holder)) body = d->getBody() == stmt;
    else if (const auto* r = dyn_cast<CXXForRangeStmt>(holder)) body = r->getBody() == stmt;
    else if (const auto* c = dyn_cast<SwitchCase>(holder)) body = c->getSubStmt() == stmt;
    if (!body || !inBody(a)) return {};
    assignments.push_back(a);
  }
  if (assignments.empty() || !inBody(e)) return {};
  auto holdsAssignment = [&](const Stmt* outer) {
    for (const BinaryOperator* a : assignments)
      for (std::optional<DynTypedNode> n = DynTypedNode::create(*a); n; n = parentOf(*n)) {
        if (n->get<Stmt>() == outer) return true;
        if (n->get<Stmt>() == fn->getBody()) break;
      }
    return false;
  };
  const Stmt* node = e;
  while (node != fn->getBody()) {
    std::optional<DynTypedNode> up = parentOf(DynTypedNode::create(*node));
    // A read in an initialiser (`long n = std::count(lo, hi, 1);`): on
    // from the variable to its declaration statement.
    while (up && up->get<Stmt>() == nullptr && up->get<VarDecl>() != nullptr) up = parentOf(*up);
    const Stmt* p = up ? up->get<Stmt>() : nullptr;
    if (p == nullptr) return {};
    if (isa<SwitchStmt, SwitchCase, LabelStmt>(p)) return reachingInCfg(*dr, *vd, *fn, assignments);
    if (const auto* block = dyn_cast<CompoundStmt>(p)) {
      const Stmt* const* at = std::find(block->body_begin(), block->body_end(), node);
      while (at != block->body_begin()) {
        const Stmt* before = *--at;
        if (const BinaryOperator* a = statement(before);
            a != nullptr && std::find(assignments.begin(), assignments.end(), a) != assignments.end())
          return {a->getRHS()};
        if (const auto* ds = dyn_cast<DeclStmt>(before))
          for (const Decl* d : ds->decls())
            if (d == vd) return vd->getInit() != nullptr ? std::vector<const Expr*>{vd->getInit()} : std::vector<const Expr*>{};
        if (holdsAssignment(before)) return reachingInCfg(*dr, *vd, *fn, assignments);
      }
    } else if (isa<CXXTryStmt>(p) && holdsAssignment(p)) {
      return {};
    } else if (isa<ForStmt, WhileStmt, DoStmt, CXXForRangeStmt>(p) && holdsAssignment(p)) {
      return reachingInCfg(*dr, *vd, *fn, assignments);
    }
    node = p;
  }
  return {};
}

// Reaching definitions of vd over fn's CFG, for one read: the declaration
// (definition 0) and the assignment statements (1..n) are the only writes
// (reachingAssignment checked that). A definition reaches the read when a
// path from it to the read assigns vd nowhere else. The values: the
// initialiser and the right-hand sides; none when the uninitialised
// declaration reaches, the read is not in the CFG, or a try holds an
// assignment (its exception edges).
std::vector<const Expr*> reachingInCfg(const DeclRefExpr& read, const VarDecl& vd, const FunctionDecl& fn,
                                       const std::vector<const BinaryOperator*>& assignments) {
  struct Tries : DynamicRecursiveASTVisitor {
    bool any = false;
    bool VisitCXXTryStmt(CXXTryStmt*) override { return !(any = true); }
  } tries;
  tries.TraverseStmt(const_cast<Stmt*>(fn.getBody()));
  if (tries.any) return {};
  AnalysisDeclContextManager mgr(fn.getASTContext());
  mgr.getCFGBuildOptions().setAllAlwaysAdd();
  AnalysisDeclContext* ac = mgr.getContext(&fn);
  const CFG* cfg = ac != nullptr ? ac->getCFG() : nullptr;
  if (cfg == nullptr) return {};
  auto definition = [&](const Stmt* s) -> int {
    if (const auto* ds = dyn_cast<DeclStmt>(s))
      for (const Decl* d : ds->decls())
        if (d == &vd) return 0;
    for (std::size_t i = 0; i < assignments.size(); ++i)
      if (s == assignments[i]) return static_cast<int>(i) + 1;
    return -1;
  };
  using Defs = std::set<int>;
  std::vector<Defs> out(cfg->getNumBlockIDs());
  auto in = [&](const CFGBlock& b) {
    Defs d;
    for (const CFGBlock::AdjacentBlock& p : b.preds())
      if (const CFGBlock* pb = p.getReachableBlock()) d.insert(out[pb->getBlockID()].begin(), out[pb->getBlockID()].end());
    return d;
  };
  for (bool changed = true; changed;) {
    changed = false;
    for (const CFGBlock* b : *cfg) {
      Defs cur = in(*b);
      for (const CFGElement& el : *b)
        if (auto cs = el.getAs<CFGStmt>())
          if (int d = definition(cs->getStmt()); d >= 0) cur = {d};
      if (cur != out[b->getBlockID()]) {
        out[b->getBlockID()] = std::move(cur);
        changed = true;
      }
    }
  }
  Defs reaching;
  bool found = false;
  for (const CFGBlock* b : *cfg) {
    Defs cur = in(*b);
    for (const CFGElement& el : *b)
      if (auto cs = el.getAs<CFGStmt>()) {
        if (cs->getStmt() == &read) {
          found = true;
          reaching.insert(cur.begin(), cur.end());
        }
        if (int d = definition(cs->getStmt()); d >= 0) cur = {d};
      }
  }
  if (!found) return {};
  std::vector<const Expr*> values;
  for (int d : reaching) {
    const Expr* v = d == 0 ? vd.getInit() : assignments[static_cast<std::size_t>(d) - 1]->getRHS();
    if (v == nullptr) return {};
    values.push_back(v);
  }
  return values;
}

// The positions a bound of the range check below may have:
// array_positions::position, and the spellings that need no permission
// there: the address of `a[k]` (also `m[1][k]`) or of `*p` (`&*(a + 3)`),
// std::next/std::prev of a position with a constant count (1 without one),
// a local pointer that is only read (readOnlyInit, followed through any
// number of copies) or whose value at the read is that of one assignment
// before it (reachingAssignment), and each arm of `c ? x : y`, on its own. A spelling
// outside these, or a position outside [0, N], gives none for that path;
// the others still count. Each position found is one the bound may have,
// so when the budget of nodes or positions runs out, those found so far
// are kept: a reversed pair among them is still a reason. A walk that runs
// out of nodes may have missed one, so the range is not accepted either
// The cap of 64 positions drops positions too, but only past 64 distinct
// ones of the bound, all of which are checked.
using Positions = std::vector<array_positions::Position>;
struct Bound {
  Positions positions;
  bool chosen = false;     // a conditional chooses at run time
  bool exhausted = false;  // the walk stopped on its node budget: positions may be missing
};

class BoundWalk {
 public:
  explicit BoundWalk(ASTContext& ctx) : ctx_(ctx) {}
  Bound of(const Expr* e) {
    Bound b;
    walk(e, b);
    b.exhausted = b.exhausted || nodes_ > rangeBoundNodes;
    return b;
  }

 private:
  // A position past rangeBoundPositions is not kept: the bound is then
  // exhausted, as past the node budget, so a reversed pair among the
  // dropped ones is not missed (unknown is rejected).
  static void add(Bound& b, const array_positions::Position& p) {
    for (const auto& q : b.positions)
      if (q.key == p.key && q.at == p.at && q.length == p.length) return;
    if (b.positions.size() >= rangeBoundPositions) {
      b.exhausted = true;
      return;
    }
    b.positions.push_back(p);
  }
  static void moved(const Bound& from, std::int64_t k, Bound& out) {
    out.chosen = out.chosen || from.chosen;
    out.exhausted = out.exhausted || from.exhausted;
    for (array_positions::Position p : from.positions) {
      if (!p.length) continue;
      std::int64_t at = static_cast<std::int64_t>(p.at) + k;
      if (at < 0 || static_cast<std::uint64_t>(at) > *p.length) continue;
      p.at = static_cast<std::uint64_t>(at);
      add(out, p);
    }
  }
  static void merge(const Bound& from, Bound& out) {
    out.chosen = out.chosen || from.chosen;
    out.exhausted = out.exhausted || from.exhausted;
    for (const auto& p : from.positions) add(out, p);
  }

  void walk(const Expr* e, Bound& out) {
    if (++nodes_ > rangeBoundNodes) return;
    e = e->IgnoreParenImpCasts();
    // `const int* e = std::end(a); ... std::find(e, b, x)` (STN-191): the
    // initialiser's positions, computed once however often it is reached.
    if (const Expr* init = readOnlyInit(e, ctx_)) {
      if (auto m = memo_.find(init); m != memo_.end()) return merge(m->second, out);
      // `const int* p = p;` reads itself: no position.
      if (!following_.insert(init).second) return;
      Bound b;
      walk(init, b);
      following_.erase(init);
      memo_.emplace(init, b);
      return merge(b, out);
    }
    // `lo = &a[3]; hi = &a[1]; std::count(lo, hi, 1)` (STN-191): the values
    // of the assignments (or the declaration) that may reach the read; more
    // than one (`if (c) lo = &a[3];`, a loop) is a choice at run time.
    if (std::vector<const Expr*> values = reachingAssignment(e, ctx_); !values.empty()) {
      if (values.size() > 1) out.chosen = true;
      for (const Expr* value : values) {
        if (auto m = memo_.find(value); m != memo_.end()) {
          merge(m->second, out);
          continue;
        }
        if (!following_.insert(value).second) continue;
        Bound b;
        walk(value, b);
        following_.erase(value);
        memo_.emplace(value, b);
        merge(b, out);
      }
      return;
    }
    // `c ? &a[3] : &a[0]`: either arm may be the bound.
    if (const auto* c = dyn_cast<AbstractConditionalOperator>(e)) {
      out.chosen = true;
      walk(c->getTrueExpr(), out);
      walk(c->getFalseExpr(), out);
      return;
    }
    if (const Expr* operand = array_positions::addressOperand(e)) {
      if (const auto* s = dyn_cast<ArraySubscriptExpr>(operand)) {
        if (auto k = array_positions::constant(s->getIdx(), ctx_))
          if (auto p = array_positions::position(s->getBase(), ctx_)) moved(Bound{{*p}}, *k, out);
        return;
      }
      if (const auto* d = dyn_cast<UnaryOperator>(operand); d != nullptr && d->getOpcode() == UO_Deref)
        return walk(d->getSubExpr(), out);
    }
    if (auto step = library::iteratorStep(e)) {  // std::next/prev, std::ranges::next/prev
      std::optional<std::int64_t> k = 1;
      if (step->count != nullptr) k = array_positions::constant(step->count, ctx_);
      if (!k || *k == std::numeric_limits<std::int64_t>::min()) return;
      Bound from;
      walk(step->base, from);
      return moved(from, step->next ? *k : -*k, out);
    }
    if (auto p = array_positions::stdArrayPosition(e, ctx_)) return add(out, *p);
    // `a.begin() + 3`, `std::end(a) - 1` on a std::array: a constant step of
    // a position above (array_positions::position knows the built-in forms).
    if (const auto* b = dyn_cast<BinaryOperator>(e);
        b != nullptr && (b->getOpcode() == BO_Add || b->getOpcode() == BO_Sub) && b->getType()->isPointerType()) {
      bool left = b->getLHS()->getType()->isPointerType();
      if (left || b->getOpcode() == BO_Add)
        if (auto k = array_positions::constant(left ? b->getRHS() : b->getLHS(), ctx_);
            k && *k != std::numeric_limits<std::int64_t>::min())
          if (auto p = array_positions::stdArrayPosition((left ? b->getLHS() : b->getRHS())->IgnoreParenImpCasts(), ctx_))
            return moved(Bound{{*p}}, b->getOpcode() == BO_Sub ? -*k : *k, out);
    }
    if (auto p = array_positions::position(e, ctx_)) add(out, *p);
  }

  ASTContext& ctx_;
  std::size_t nodes_ = 0;
  std::set<const Expr*> following_;
  std::map<const Expr*, Bound> memo_;
};
}  // namespace

Reason Checker::reversedRange(const CallParts& c) const {
  const FunctionDecl& callee = *c.callee;
  // A std::ranges algorithm is a call of its function object
  // (`std::ranges::find(first, last, x)`); other operators are not ranges.
  if (!inSystemHeader(callee) || !library::loanNamespace(callee) ||
      (isa_and_nonnull<CXXOperatorCallExpr>(c.call) && localcheck::niebloidName(callee).empty()))
    return std::nullopt;
  ASTContext& ctx = const_cast<ASTContext&>(types_.context());
  for (unsigned i = 0; i < c.args.size(); ++i)
    for (unsigned j = i + 1; j < c.args.size(); ++j) {
      if (!c.args[i]->getType()->isPointerType() || !c.args[j]->getType()->isPointerType() ||
          !types_.libraryInterval(callee, i, j))
        continue;
      // Each pair of positions the bounds may have: a reversed one is a run
      // of the call that is undefined (`c ? &a[3] : &a[0], &a[1]`).
      Bound firsts = BoundWalk(ctx).of(c.args[i]);
      Bound lasts = BoundWalk(ctx).of(c.args[j]);
      const array_positions::Position* first = nullptr;
      const array_positions::Position* last = nullptr;
      for (const auto& f : firsts.positions)
        for (const auto& l : lasts.positions)
          // midpoint needs two positions in one array but permits a
          // negative distance. Keep the distinct-base check below.
          if (first == nullptr && f.key == l.key && f.length && l.length && f.at > l.at &&
              trustName(callee) != "std::midpoint") {
            first = &f;
            last = &l;
          }
      // Two std::array bases of one object (`m.A3::begin(), m.A4::end()`):
      // two arrays, so last is not reachable from first whatever the order.
      if (first == nullptr)
        for (const auto& f : firsts.positions)
          for (const auto& l : lasts.positions)
            if (!f.whole.empty() && f.whole == l.whole && f.key != l.key) {
              std::string object = "the object";
              if (f.array != nullptr) {
                llvm::StringRef text = Lexer::getSourceText(CharSourceRange::getTokenRange(f.array->getSourceRange()),
                                                            ctx.getSourceManager(), ctx.getLangOpts());
                if (!text.empty() && !f.array->getBeginLoc().isMacroID()) object = "'" + text.str() + "'";
              }
              return "calls " + trustName(callee) + " with a range from one std::array base of " + object +
                     " to another: they are two arrays, so the end is not reached from the start (STN-191, "
                     "[iterator.requirements.general])";
            }
      if (first == nullptr) {
        // Unknown is rejected: positions the walk did not reach may be
        // reversed ones.
        if (firsts.exhausted || lasts.exhausted)
          return "calls " + trustName(callee) +
                 " with a range whose bounds have more positions than Stone follows, so it cannot check "
                 "that the end is reached from the start (STN-191, [iterator.requirements.general])";
        continue;
      }
      const bool chosen = firsts.chosen || lasts.chosen;
      std::string array = "a";
      if (first->array != nullptr) {
        llvm::StringRef text = Lexer::getSourceText(CharSourceRange::getTokenRange(first->array->getSourceRange()),
                                                    ctx.getSourceManager(), ctx.getLangOpts());
        if (!text.empty() && !first->array->getBeginLoc().isMacroID()) array = text.str();
      }
      return "calls " + trustName(callee) + " with a range of '" + array + "' " + (chosen ? "that may run " : "") +
             "from element " +
             std::to_string(first->at) + " to element " + std::to_string(last->at) +
             ": the end lies before the start, so it is not reached from it (STN-191, "
             "[iterator.requirements.general]; the whole array is std::begin(" + array + "), std::end(" + array + "))";
    }
  return std::nullopt;
}

// STN-191: how far a std algorithm reaches from a pointer argument, by its
// rule in std.txt (reach, reachBack, reachCount, reachOne): as far as a
// range given with it ([alg.copy] copy's result), as a count
// ([alg.fill] fill_n), or one position ([alg.swap] iter_swap). Where the
// pointer is a position Stone knows in an array whose length its type gives
// (a std::array's iterator or data(), std::begin of a built-in array) and
// the reach is a constant, a reach past the array's end makes the call
// undefined whatever the elements are. A position or a reach known only at
// run time is Silver's question, as a variable step is (STN-39).
Reason Checker::pointerReach(const CallParts& c) const {
  const FunctionDecl& callee = *c.callee;
  if (!inSystemHeader(callee) || !library::loanNamespace(callee) ||
      (isa<CXXMethodDecl>(callee) && localcheck::niebloidName(callee).empty()))
    return std::nullopt;
  const LoanRule rule = types_.libraryRuleOf(callee);
  if (rule.reach.empty() && rule.reachBack.empty() && rule.reachCount.empty() && rule.reachOne.empty() &&
      rule.reachSum.empty() && rule.reachMin.empty())
    return std::nullopt;
  ASTContext& ctx = const_cast<ASTContext&>(types_.context());
  auto arg = [&](unsigned i) -> const Expr* { return i < c.args.size() ? c.args[i] : nullptr; };
  // A built-in array's decay that the forms of STN-191 do not permit is
  // rejected where it stands, with its own reason.
  auto decayRejected = [&](const Expr* e) {
    for (;;) {
      e = e->IgnoreParens();
      if (const auto* ic = dyn_cast<ImplicitCastExpr>(e)) {
        if (ic->getCastKind() == CK_ArrayToPointerDecay) return !positions_.decays.contains(ic);
        e = ic->getSubExpr();
      } else if (const auto* b = dyn_cast<BinaryOperator>(e); b != nullptr && b->isAdditiveOp()) {
        e = b->getLHS()->getType()->isPointerType() ? b->getLHS() : b->getRHS();
      } else {
        return false;
      }
    }
  };
  if (const auto* call = dyn_cast_or_null<CallExpr>(c.call))
    for (const Expr* e : call->arguments())
      if (e->getType()->isPointerType() && decayRejected(e)) return std::nullopt;
  // The positions of a pointer argument in arrays of a known length; none
  // when one of them is not known.
  auto fixed = [&](const Expr* e) {
    std::vector<array_positions::Position> out;
    if (e == nullptr || !e->getType()->isPointerType()) return out;
    Bound b = BoundWalk(ctx).of(e);
    if (b.positions.empty())
      if (auto p = array_positions::position(e, ctx)) b.positions.push_back(*p);
    if (b.exhausted) return out;
    for (const auto& p : b.positions) {
      if (!p.length) return std::vector<array_positions::Position>{};
      out.push_back(p);
    }
    return out;
  };
  // The most positions two pointers span: both at known positions of one
  // array, the end not before the start.
  auto between = [&](const Expr* first, const Expr* last) -> std::optional<std::uint64_t> {
    auto firsts = fixed(first);
    auto lasts = fixed(last);
    if (firsts.empty() || lasts.empty()) return std::nullopt;
    std::uint64_t most = 0;
    for (const auto& f : firsts)
      for (const auto& l : lasts) {
        if (f.key != l.key || f.at > l.at) return std::nullopt;
        most = std::max(most, l.at - f.at);
      }
    return most;
  };
  // A range argument that is a view of an array: a std::span of static
  // extent ([views.span]: N elements), or a std::span or
  // std::ranges::subrange built here from a whole array of a length in its
  // type, from two known positions of one array, or (a span) from a
  // pointer and a constant count ([span.cons], [range.subrange.ctor]).
  auto viewLength = [&](const Expr* e, const CXXRecordDecl* rd) -> std::optional<std::uint64_t> {
    const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(rd);
    if (spec == nullptr) return std::nullopt;
    const std::string name = spec->getSpecializedTemplate()->getQualifiedNameAsString();
    if (name != "std::span" && name != "std::ranges::subrange") return std::nullopt;
    const auto& targs = spec->getTemplateArgs();
    if (name == "std::span" && targs.size() >= 2 && targs[1].getKind() == TemplateArgument::Integral &&
        !targs[1].getAsIntegral().isMaxValue())
      return targs[1].getAsIntegral().getZExtValue();
    // The object built in the argument itself, through the temporary and
    // a functional cast (`std::ranges::subrange(f, l)`, `std::span<int>(a)`).
    for (;;) {
      e = e->IgnoreImplicit()->IgnoreParens();
      if (const auto* fc = dyn_cast<CXXFunctionalCastExpr>(e)) e = fc->getSubExpr();
      else break;
    }
    const auto* ce = dyn_cast<CXXConstructExpr>(e);
    if (ce == nullptr || ce->getConstructor()->isCopyOrMoveConstructor()) return std::nullopt;
    // (first, last): both of either view ([span.cons], [range.subrange.ctor]).
    if (ce->getNumArgs() == 2 && ce->getArg(0)->getType()->isPointerType() &&
        ce->getArg(1)->getType()->isPointerType())
      return between(ce->getArg(0), ce->getArg(1));
    // std::span(first, count) with a constant count: count elements.
    if (name == "std::span" && ce->getNumArgs() == 2 && ce->getArg(0)->getType()->isPointerType() &&
        ce->getArg(1)->getType()->isIntegerType()) {
      Expr::EvalResult r;
      const Expr* size = ce->getArg(1);
      if (size->isValueDependent() || !size->EvaluateAsInt(r, ctx) || r.Val.getInt().isNegative() ||
          r.Val.getInt().getActiveBits() > 63)
        return std::nullopt;
      return r.Val.getInt().getZExtValue();
    }
    // Either view of a whole array whose length is in its type.
    if (ce->getNumArgs() == 1) {
      QualType from = ce->getArg(0)->IgnoreImplicit()->getType().getNonReferenceType();
      if (const auto* at = ctx.getAsConstantArrayType(from)) return at->getSize().getZExtValue();
      if (const CXXRecordDecl* fr = from->getAsCXXRecordDecl()) return array_positions::stdArrayLength(fr);
    }
    return std::nullopt;
  };
  // The most positions a range reaches: the range from arg i at
  // known positions of one array, or a range argument of an array type.
  auto rangeLength = [&](unsigned i) -> std::optional<std::uint64_t> {
    const Expr* e = arg(i);
    if (e == nullptr) return std::nullopt;
    QualType t = e->getType().getNonReferenceType();
    if (const auto* at = ctx.getAsConstantArrayType(t)) return at->getSize().getZExtValue();
    if (const CXXRecordDecl* rd = t->getAsCXXRecordDecl()) {
      if (auto n = array_positions::stdArrayLength(rd)) return n;
      if (auto n = viewLength(e, rd)) return n;
    }
    // the longest range i starts: rotate_copy's [first, last), not
    // [first, middle)
    std::optional<unsigned> end;
    for (const auto& [x, y] : rule.intervals)
      if (x == i && (!end || y > *end)) end = y;
    if (!end) return std::nullopt;
    return between(e, arg(*end));
  };
  auto count = [&](unsigned n) -> std::optional<std::uint64_t> {
    const Expr* e = arg(n);
    Expr::EvalResult r;
    if (e == nullptr || e->isValueDependent() || !e->EvaluateAsInt(r, ctx)) return std::nullopt;
    if (r.Val.getInt().isNegative()) return 0;  // [alg.fill]: n <= 0 does nothing
    if (r.Val.getInt().getActiveBits() > 63) return std::nullopt;
    return r.Val.getInt().getZExtValue();
  };
  auto text = [&](const Expr* e) {
    llvm::StringRef s = Lexer::getSourceText(CharSourceRange::getTokenRange(e->getSourceRange()),
                                             ctx.getSourceManager(), ctx.getLangOpts());
    return s.empty() || e->getBeginLoc().isMacroID() ? std::string("a pointer") : "'" + s.str() + "'";
  };
  auto past = [&](unsigned k, std::uint64_t reach, bool back) -> Reason {
    for (const auto& p : fixed(arg(k))) {
      const std::uint64_t room = back ? p.at : *p.length - p.at;
      if (reach <= room) continue;
      return "calls " + trustName(callee) + " so that it may reach " + std::to_string(reach) + " position" +
             (reach == 1 ? "" : "s") + (back ? " back" : "") + " from " + text(arg(k)) + ", which has " +
             std::to_string(room) + " element" + (room == 1 ? "" : "s") + (back ? " before it" : " from it on") +
             " in its array of " + std::to_string(*p.length) + ": past the array (STN-191)";
    }
    return std::nullopt;
  };
  for (const auto& [k, i] : rule.reach)
    if (auto n = rangeLength(i))
      if (auto r = past(k, *n, false)) return r;
  for (const auto& [k, i] : rule.reachBack)
    if (auto n = rangeLength(i))
      if (auto r = past(k, *n, true)) return r;
  for (const auto& [k, n] : rule.reachCount)
    if (auto m = count(n))
      if (auto r = past(k, *m, false)) return r;
  for (unsigned k : rule.reachOne)
    if (auto r = past(k, 1, false)) return r;
  // reachAtMost (copy_if, remove_copy(_if), unique_copy): how many elements
  // are written depends on their values, so a destination shorter than the
  // range is Silver's question, as a run-time position is. Nothing here.
  // [alg.merge] merge writes both ranges, the set operations at most that
  // ([alg.set.operations]); set_intersection and the two-range
  // std::ranges::transform at most the shorter one ([alg.transform]).
  for (const auto& t : rule.reachSum)
    if (auto a = rangeLength(t.i))
      if (auto b = rangeLength(t.j))
        if (auto r = past(t.k, *a + *b, false)) return r;
  for (const auto& t : rule.reachMin)
    if (auto a = rangeLength(t.i))
      if (auto b = rangeLength(t.j))
        if (auto r = past(t.k, std::min(*a, *b), false)) return r;
  return std::nullopt;
}

Reason Checker::recordCallee(const FunctionDecl& callee, bool dispatch) {
  // remove_prefix(n) and remove_suffix(n) of
  // std::basic_string_view and of a view type (STN-173), and a member of a
  // view type in S's remove_suffix form (pop_back: `--size_`), require
  // n <= size(): after a larger n the size wraps, and no later index check
  // on size() can see it. An assumption in the verdict, Silver's to prove.
  if (const auto* m = dyn_cast<CXXMethodDecl>(&callee); m != nullptr && objectMember(m)) {
    std::string n = m->getNameAsString();
    bool shrinkName = n == "remove_prefix" || n == "remove_suffix";
    std::optional<std::string> amount;
    if (shrinkName && inSystemHeader(*m) && m->getParent()->getName() == "basic_string_view") amount = "n";
    else if (auto v = viewOf(*m->getParent(), types_.trust())) {
      if (shrinkName && matchesViewMember(*m, *v)) amount = "n";
      else if (auto a = suffixShrink(*m, *v)) amount = *a;
    }
    if (amount) {
      std::string what = m->getParent()->getQualifiedNameAsString() + "::" + n + ": " + *amount + " <= size()";
      callees_.emplace("precondition:" + what, Callee{what, "precondition " + what, true, ""});
    }
  }
  // [time.clock]: now() of steady_clock, system_clock (and
  // high_resolution_clock, an alias of one of them) reads the system's
  // clock: input, like std::cin.
  if (const auto* m = dyn_cast<CXXMethodDecl>(&callee); m != nullptr && m->getNameAsString() == "now" &&
                                                        inSystemHeader(*m)) {
    std::string clock = m->getParent()->getQualifiedNameAsString();
    for (const char* known : {"steady_clock", "system_clock"})
      if (clock == std::string("std::chrono::") + known || clock == std::string("std::chrono::_V2::") + known) {
        std::string name = "std::chrono::" + std::string(known) + "::now";
        callees_.emplace("input:" + name, Callee{name, "input " + name, true, ""});
        return std::nullopt;
      }
  }
  // [sf.cmath]: libstdc++'s special math functions throw
  // std::domain_error outside their domain, an assumption Silver proves is
  // not thrown (SLV-43), as for std::string::at.
  if (specialMath(callee))
    callees_.emplace("throws:std::domain_error", Callee{"std::domain_error", "throws std::domain_error", true, ""});
  // [rand.device]: g(), entropy(), min() and max() on a std::random_device
  // read the operating system (as input, like std::cin).
  if (const auto* m = dyn_cast<CXXMethodDecl>(&callee); m != nullptr && randomDevice(m->getParent())) {
    std::string n = m->getNameAsString();
    if (n == "operator()" || n == "entropy" || n == "min" || n == "max") {
      randomDeviceInput();
      return std::nullopt;
    }
  }
  if (inSystemHeader(callee))
    if (auto r = narrowStdContract(callee)) return r;
  // Operationer på std-iteratorer och -vyer ([[gsl::Pointer]]: *, ->, ++,
  // ==, ...) registreras inte, som i range-for: deras låneeffekter står i
  // std-sammanfattningarna och kontrolleras av lånemodellen.
  if (stdLoanOperation(callee)) return std::nullopt;
  if (conditionHint(callee)) return std::nullopt;
  // STN-5: ett anrop av en C-variadisk funktion (`...`), också en
  // betrodd. En trust-post gäller argument av de deklarerade typerna; för
  // `...` finns inga (printf läser dem ur formatsträngen). Variadiska mallar
  // är inte variadiska här: varje instans har sina parametertyper.
  if (callee.isVariadic())
    return "calls the variadic function '" + callee.getQualifiedNameAsString() +
           "' (the arguments for '...' have no declared types)";
  std::string usr = usrOf(callee);
  if (usr.empty()) return "calls '" + callee.getNameAsString() + "' (no USR)";
  // STN-174: filsystemet under antagandet att ingen annan rör filerna, och
  // std::error_category:s virtuella metoder bara utan egna kategorier.
  if (touchesFilesystem(callee))
    callees_.emplace(std::string(kFilesystemKey), Callee{"filesystem", "filesystem: no race", true, ""});
  for (const CXXMethodDecl* m : errorCategoryCalls(callee))
    if (std::string u = usrOf(*m); !u.empty())
      callees_.emplace(std::string(kNoOverridePrefix) + u, Callee{displayName(callee), trustName(callee), true, ""});
  if (dispatch) {
    // STN-199, [func.wrap.func.inv]: calling an empty std::function throws
    // std::bad_function_call.
    if (const auto* m = dyn_cast<CXXMethodDecl>(&callee); m != nullptr && stdFunctionCall(*m))
      callees_.emplace("throws:std::bad_function_call",
                       Callee{"std::bad_function_call", "throws std::bad_function_call", true, ""});
    // STN-207: a message of a queue port.
    if (const auto* m = dyn_cast<CXXMethodDecl>(&callee))
      if (const CXXRecordDecl* q = queuePortOf(*m, types_.trust())) {
        if (auto r = queueProblem(*q)) return r;
        if (effects_ != nullptr) {  // STN-236: what its messages share with the other side
          std::set<const Type*> seenShared;
          for (const CXXMethodDecl* qm : q->methods()) {
            for (const ParmVarDecl* p : qm->parameters()) sharedTargets(p->getType(), effects_->sharedSent, seenShared);
            sharedTargets(qm->getReturnType(), effects_->sharedSent, seenShared);
          }
        }
        callees_.emplace(std::string(kDispatchPrefix) + usr,
                         Callee{displayName(callee), "queue " + q->getQualifiedNameAsString(), true, ""});
        return std::nullopt;
      }
    callees_.emplace(std::string(kDispatchPrefix) + usr, Callee{displayName(callee), "dispatch " + trustName(callee), true, ""});
    return std::nullopt;
  }
  // STN-190: std::async in the form that shares nothing with the task, and
  // the members of std::future that such a call needs.
  if (trustName(callee) == "std::async") {
    const CallExpr* call = currentCall(callee);
    if (call == nullptr) return std::string("std::async other than in a call (STN-190)");
    std::vector<std::pair<const FunctionDecl*, std::string>> tasks;
    if (auto r = asyncCall(*call, std::vector<const Expr*>(call->arg_begin(), call->arg_end()), false, tasks)) return r;
    recordTasks(tasks, false);
    Callee called{displayName(callee), "std::async", true, ""};
    called.at = callSite();
    callees_.emplace(usr, called);
    return recordUserCode(callee);
  }
  // STN-211: stop_requested() and stop_possible() of a std::stop_token,
  // and its copy and destruction, which the library synchronizes
  // ([thread.stoptoken.mem]). Nothing else of it (no stop_callback).
  if (const auto* m = dyn_cast<CXXMethodDecl>(&callee);
      m != nullptr && inSystemHeader(*m) && m->getParent()->getQualifiedNameAsString() == "std::stop_token") {
    std::string n = m->getNameAsString();
    const auto* ctor = dyn_cast<CXXConstructorDecl>(m);
    bool known = isa<CXXDestructorDecl>(m) || n == "stop_requested" || n == "stop_possible" ||
                 (ctor != nullptr && ctor->isCopyOrMoveConstructor());
    if (!known) return "calls std::stop_token::" + n + ": only stop_requested() and stop_possible() (STN-211)";
    if (n == "stop_requested" || n == "stop_possible")
      callees_.emplace(usr, Callee{displayName(callee), "std::stop_token::" + n, true, ""});
    return std::nullopt;
  }
  // STN-206: the members of a local std::jthread that the form allows; its
  // constructor only as the initializer jthreadLocal checks.
  // STN-249: allow the verified join() and joinable() calls, the
  // constructor jthreadLocal checks and the destructor (a joined thread is
  // not joinable: nothing to terminate). join() on a joinable thread that is
  // not the calling one meets none of its error conditions
  // ([thread.thread.member]); it is named as an assumption.
  if (const auto* m = dyn_cast<CXXMethodDecl>(&callee);
      m != nullptr && inSystemHeader(*m) && pork::plainThreadRecord(m->getParent())) {
    std::string n = m->getNameAsString();
    const auto* ctor = dyn_cast<CXXConstructorDecl>(m);
    bool known = isa<CXXDestructorDecl>(m) || n == "join" || n == "joinable" ||
                 (ctor != nullptr && jthreadInit_ != nullptr && jthreadInit_->getConstructor() == ctor);
    if (!known) return "calls std::thread::" + n + " (" + std::string(threadsNotSupported) + ")";
    callees_.emplace(usr, Callee{displayName(callee), "std::thread::" + n, true, ""});
    return std::nullopt;
  }
  if (const auto* m = dyn_cast<CXXMethodDecl>(&callee);
      m != nullptr && inSystemHeader(*m) && m->getParent()->getQualifiedNameAsString() == "std::jthread") {
    std::string n = m->getNameAsString();
    const auto* ctor = dyn_cast<CXXConstructorDecl>(m);
    bool known = isa<CXXDestructorDecl>(m) || n == "join" || n == "joinable" || n == "request_stop" ||
                 (ctor != nullptr && jthreadInit_ != nullptr && jthreadInit_->getConstructor() == ctor);
    if (!known) return "calls std::jthread::" + n + " (" + std::string(threadsNotSupported) + ")";
    // [thread.jthread.mem]: join() throws std::system_error when the thread
    // is not joinable (a second join()).
    if (n == "join")
      callees_.emplace("throws:std::system_error", Callee{"std::system_error", "throws std::system_error", true, ""});
    callees_.emplace(usr, Callee{displayName(callee), "std::jthread::" + n, true, ""});
    return std::nullopt;
  }
  if (const auto* m = dyn_cast<CXXMethodDecl>(&callee);
      m != nullptr && inSystemHeader(*m) && TypeRules::isFutureRecord(m->getParent())) {
    if (const auto* ctor = dyn_cast<CXXConstructorDecl>(m); ctor != nullptr && !ctor->isMoveConstructor())
      return std::string("a std::future that std::async did not make holds no shared state (STN-190)");
    std::string n = m->getNameAsString();
    bool known = isa<CXXConstructorDecl>(m) || isa<CXXDestructorDecl>(m) || n == "get" || n == "wait" ||
                 n == "valid" || (n == "operator=" && m->isMoveAssignmentOperator());
    if (!known) return "calls std::future::" + n + " (" + std::string(threadsNotSupported) + ")";
    callees_.emplace(usr, Callee{displayName(callee), "std::future::" + n, true, ""});
    return std::nullopt;
  }
  // STN-170: utskrifter redovisas som `output std::println` (som `output
  // std::cout`), så att allt som skriver ut går att söka fram; trust-listan
  // matchar fortfarande det vanliga namnet (alias). format skriver inget.
  if (printsOutput(callee)) {
    Callee called{displayName(callee), "output " + trustName(callee), hasAnnotation(callee, Annotation::trusted),
                  trustName(callee), inProject(callee)};
    called.at = callSite();
    callees_.emplace(usr, called);
    return recordUserCode(callee);
  }
  // STN-177: en sorterande algoritm med <=, >=, == eller != som jämförare.
  // A niebloid (std::ranges::sort) is named by its alias.
  if (types_.ordersBy(trustName(callee)) || types_.ordersBy(trustAlias(callee))) {
    // STN-177: [alg.sorting.general]/3 asks a strict weak ordering of every
    // algorithm but the binary searches ([alg.binary.search]). std::lower_bound
    // and std::upper_bound ask only that the range be partitioned by the
    // comparator, which Silver's: a non-strict one (<=) is accepted there.
    // std::equal_range and std::binary_search also need comp(e, value) to
    // rule out comp(value, e), and the std::ranges forms a strict weak order
    // (indirect_strict_weak_order): they refuse it, naming their clause.
    const std::string named = trustName(callee), alias = trustAlias(callee);
    auto is = [&](std::string_view n) { return named == n || alias == n; };
    const bool partitionOnly = is("std::lower_bound") || is("std::upper_bound");
    const bool search = is("std::equal_range") || is("std::binary_search") || is("std::ranges::lower_bound") ||
                        is("std::ranges::upper_bound") || is("std::ranges::equal_range") ||
                        is("std::ranges::binary_search");
    const std::string notOrder =
        !search ? std::string(", which is not a strict weak ordering (STN-177, [alg.sorting])")
        : is("std::equal_range") || is("std::binary_search")
            ? std::string(", for which comp(a, b) does not rule out comp(b, a) (STN-177, [alg.binary.search])")
            : std::string(", which is not a strict weak ordering (STN-177, [alg.binary.search], "
                          "indirect_strict_weak_order)");
    for (const ParmVarDecl* p : callee.parameters())
      if (auto bad = invalidOrdering(p->getType()); bad && !partitionOnly)
        return "calls " + trustName(callee) + " with the comparator " + *bad + notOrder;
    if (const CallExpr* call = currentCall(callee))
      for (const Expr* arg : call->arguments())
        if (auto bad = nonStrictComparator(arg); bad && !partitionOnly)
          return "calls " + trustName(callee) + " with the comparator " + *bad + notOrder;
    // a comparator that may change the elements it compares.
    if (const CallExpr* call = currentCall(callee))
      for (const Expr* arg : call->arguments())
        if (auto bad = writingComparator(arg))
          return "calls " + trustName(callee) + " with the comparator " + *bad + kWritingComparator;
    // a comparator from the program is assumed to be a strict weak
    // order; Silver proves it on the function that compares.
    std::vector<std::pair<const FunctionDecl*, std::string>> cmps;
    // The last parameter of a ranges sort is its projection. A unary
    // projection is not a predicate on two values (STN-177).
    const bool projected = trustName(callee) == "std::ranges::sort" ||
                           trustName(callee) == "std::ranges::stable_sort";
    for (const ParmVarDecl* p : callee.parameters()) {
      if (projected && p == callee.parameters().back()) continue;
      for (auto& c : comparatorsOfType(p->getType())) cmps.push_back(std::move(c));
    }
    if (const CallExpr* call = currentCall(callee))
      for (const Expr* arg : call->arguments()) {
        if (projected && arg == call->getArg(call->getNumArgs() - 1)) continue;
        for (auto& c : programComparators(arg)) cmps.push_back(std::move(c));
      }
    // with no comparator of the program, the elements' own operator<
    // (operator> for std::greater) is the function that compares.
    if (const CallExpr* call = currentCall(callee); call != nullptr && cmps.empty())
      if (auto own = elementOrdering(*call, callee)) {
        for (const FunctionDecl* op : *own) {
          std::string shown = orderingName(*op);
          if (auto bad = nonStrictBody(op) ? nonStrictBody(op) : nonStrictMember(op); bad && !partitionOnly)
            return "calls " + trustName(callee) + ", which compares by " + shown + " (" + *bad + ")" + notOrder;
          if (auto bad = writingOrdering(*op))
            return "calls " + trustName(callee) + ", which compares by " + shown + " (" + *bad + ")" +
                   kWritingComparator;
          cmps.emplace_back(op, shown);
        }
      }
    // lower_bound and upper_bound ask no order of the comparator.
    if (!partitionOnly)
      for (const auto& [cmp, shown] : cmps)
        if (std::string u = usrOf(*cmp); !u.empty())
          callees_.emplace(std::string(kOrderPrefix) + u, Callee{shown, "strict weak order " + shown, true, ""});
  }
  // STN-177, [alg.unique], [alg.is.permutation], [list.ops]: the predicate
  // of std::unique, unique_copy, is_permutation and list::unique shall be
  // an equivalence relation. One whose form is never one is rejected; one
  // of the program is assumed to be one, by name.
  if (equivalenceAlgorithm(trustName(callee)) || equivalenceAlgorithm(trustAlias(callee)))
    if (const CallExpr* call = currentCall(callee)) {
      std::string n = trustName(callee) + " " + trustAlias(callee);
      const char* section = n.find("is_permutation") != std::string::npos ? "[alg.is.permutation]"
                            : n.find("list::unique") != std::string::npos ? "[list.ops]"
                                                                           : "[alg.unique]";
      for (const Expr* arg : call->arguments())
        if (auto bad = nonEquivalencePredicate(arg))
          return "calls " + trustName(callee) + " with the predicate " + *bad +
                 ", which is not an equivalence relation (STN-177, " + section + ")";
      for (const Expr* arg : call->arguments())
        for (const auto& [cmp, shown] : programComparators(arg))
          if (std::string u = usrOf(*cmp); !u.empty())
            callees_.emplace(std::string(kEquivalencePrefix) + u,
                             Callee{shown, "equivalence relation " + shown, true, ""});
    }
  // STN-189: a predicate, transform's op or accumulate's binary_op
  // shall not modify the elements it is given ([algorithms.requirements],
  // [alg.transform], [accumulate]); one that takes an element as a non-const
  // reference may, as a comparator may.
  if (types_.readsThrough(trustName(callee)) || types_.readsThrough(trustAlias(callee)))
    if (const CallExpr* call = currentCall(callee))
      for (const Expr* arg : call->arguments())
        if (auto bad = writingComparator(arg))
          return "calls " + trustName(callee) + " with " + *bad +
                 ", which may change the elements it is given (STN-189, [algorithms.requirements])";
  Callee called{displayName(callee), trustName(callee), hasAnnotation(callee, Annotation::trusted),
                trustAlias(callee), inProject(callee), assumptionGroup(callee)};
  called.at = callSite();
  // STN-258: what a trusted function declares is part of what is assumed.
  if (called.trusted)
    if (auto effect = declaredEffect(callee); effect && *effect) called.claim = effectText(**effect);
  // STN-206, STN-208: std::ref is not trusted, except as an argument of a
  // std::async call or a std::jthread, which the loan model follows: under
  // its own key, so that another std::ref elsewhere is not covered.
  if (trustName(callee) == "std::ref" && onlyTaskRefs(currentExpr_)) {
    called.trusted = true;
    usr = "task-argument:" + usr;
  }
  if (viewTrust(callee) && viewArgument_) {
    called.alias = "view-argument:" + trustName(callee);
  } else if (viewTrust(callee)) {
    if (!viewRangeFor_) {
      called.alias.clear();
      // The same view function inside a range-for, elsewhere in the
      // function, must not lend its alias here: its own key.
      usr = "view-outside-range-for:" + usr;
    } else {
      called.alias = "range-for:" + trustName(callee);
    }
  }
  callees_.emplace(usr, called);
  // STN-67: egen kod som std-funktionen kör är också anrop.
  if (pork::library::systemDeclaration(callee)) return recordUserCode(callee);
  return std::nullopt;
}

// STN-67/68: de egna funktioner som f kör (f själv om den är skriven av
// användaren, annars det som dess kropp, implicita medlemmar och std når).
Reason Checker::recordUserCode(const FunctionDecl& f) {
  for (const FunctionDecl* user : userCode_.from(f)) {
    if (isContractHelper(*user)) continue;  // a misplaced requirement is not run (BRZ-4)
    std::string u = usrOf(*user);
    if (u.empty()) return "calls '" + user->getNameAsString() + "' (no USR)";
    callees_.emplace(u, Callee{displayName(*user), trustName(*user), hasAnnotation(*user, Annotation::trusted),
                               trustAlias(*user), inProject(*user)});
  }
  // STN-122: en implicit standardkonstruktor som std-koden kör granskas som
  // i egen kod (STN-66/104): varje fält får ett värde, och en fältinitierare
  // läser inget senare fält.
  std::vector<const CXXConstructorDecl*> ctors = userCode_.implicitCtors();
  for (const CXXConstructorDecl* ctor : ctors)
    if (auto r = defaultInit(*ctor->getParent(), true))
      return "in the implicit default constructor of " + recordName(*ctor->getParent()) + ", run by '" +
             f.getQualifiedNameAsString() + "': " + *r;
  // Standardargument och fältinitierare i användarkod som den här koden
  // utvärderar (`std::vector<Setting> v(3)` med `Setting(unsigned =
  // current_setting)`): de granskas som om de stod här.
  std::vector<const Expr*> evaluated = userCode_.exprs();
  for (const Expr* e : evaluated) {
    if (staticStringInit(e, e->getType())) continue;  // ett `const char*`-startvärde
    if (auto r = e->getType()->isConstantArrayType() ? arrayElements(e) : expr(e)) return r;
  }
  return std::nullopt;
}

// STN-68: ett objekt av typen t förstörs här.
Reason Checker::destroyed(QualType t) {
  if (t.isNull() || t->isReferenceType()) return std::nullopt;
  t = t.getCanonicalType();
  while (const auto* a = dyn_cast<ArrayType>(t.getTypePtr())) t = a->getElementType().getCanonicalType();
  const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
  if (rd == nullptr || !rd->hasDefinition()) return std::nullopt;
  const CXXDestructorDecl* d = rd->getDefinition()->getDestructor();
  if (d == nullptr || d->isTrivial()) return std::nullopt;
  return recordUserCode(*d);
}

// STN-68: fälten och baserna förstörs efter en destruktors kropp.
Reason Checker::destroyedMembers(const CXXRecordDecl& rd) {
  for (const Subobject& o : subobjects(rd))
    if (auto r = destroyed(o.type())) return r;
  return std::nullopt;
}

// Kan användarkod som `callee` (i std) når skriva ett objekt av typen `t`?
// En icke-const metod i t:s klass (en konverteringsfunktion), eller en
// funktion med en icke-const referensparameter till t.
bool Checker::userCodeMayWrite(const FunctionDecl& callee, QualType t) const {
  QualType key = t.getCanonicalType().getUnqualifiedType();
  const CXXRecordDecl* rd = key->getAsCXXRecordDecl();
  UserCodeScan scan;  // egen: userCode_ minns det redan sedda
  for (const FunctionDecl* f : scan.from(callee)) {
    if (const auto* md = dyn_cast<CXXMethodDecl>(f);
        md != nullptr && rd != nullptr && objectMember(md) && !md->isConst() &&
        md->getParent()->getCanonicalDecl() == rd->getCanonicalDecl())
      return true;
    for (const ParmVarDecl* p : f->parameters()) {
      const auto* r = p->getType()->getAs<ReferenceType>();
      if (r == nullptr || r->getPointeeType().isConstQualified()) continue;
      QualType pt = r->getPointeeType().getCanonicalType().getUnqualifiedType();
      if (pt == key || pt->isTemplateTypeParmType()) return true;
    }
  }
  return false;
}

// Forwarding-referens (U&& där U är funktionens templateparameter) i en
// funktion från en systemheader: behandlas som en läsning. Det ingår i att
// lita på den funktionen (t.ex. std::optional(U&&), value_or(U&&)).
bool Checker::isTrustedForwarding(const FunctionDecl& callee, unsigned i) {
  if (pork::library::projectDeclaration(callee))
    return false;
  const FunctionDecl* pattern = callee.getTemplateInstantiationPattern();
  if (pattern == nullptr || pattern->getNumParams() == 0) return false;
  // Ett parameterpaket (Args&&... args) står för resten av argumenten.
  const ParmVarDecl* last = pattern->getParamDecl(pattern->getNumParams() - 1);
  bool pack = last->isParameterPack();
  if (i >= pattern->getNumParams() - (pack ? 1 : 0) && !pack) return false;
  const ParmVarDecl* p = i < pattern->getNumParams() - (pack ? 1 : 0) ? pattern->getParamDecl(i) : last;
  QualType pt = p->getType();
  if (const auto* pe = pt->getAs<PackExpansionType>()) pt = pe->getPattern();
  const auto* rr = pt->getAs<RValueReferenceType>();
  return rr != nullptr && !rr->getPointeeType().hasQualifiers() &&
         rr->getPointeeType()->getAs<TemplateTypeParmType>() != nullptr;
}

// STN-25: en forwarding-referens i std har instansens typ (U&& med U = T&
// blir T&) och kan skriva (std::ranges::sort(R&&), std::invoke), utom i en
// std-konstruktor (den bygger sitt objekt av argumentet: en kopia av ett
// lvalue, eller en vy som lånemodellen följer) och där std.txt säger att
// funktionen bara läser (reads/access).
Checker::Mode Checker::paramMode(const FunctionDecl& callee, unsigned i) const {
  if (i >= callee.getNumParams()) return Mode::value;  // C-variadiskt
  const auto* ref = callee.getParamDecl(i)->getType()->getAs<ReferenceType>();
  if (ref == nullptr) return Mode::value;
  if (ref->getPointeeType().isConstQualified()) return Mode::constRef;
  // Getting the array address only reads the argument (std::data(a), and
  // std::begin(a) and std::end(a) of a built-in array; std::data(c) of a
  // view, a vector or a string). Writes through the result belong to the
  // enclosing expression.
  if ((library::arrayData(callee) || library::arrayBound(callee) || library::viewData(callee) ||
       library::ownerData(callee)) &&
      types_.libraryReads(callee))
    return Mode::constRef;
  // STN-72, [forward]: std::forward<T&>(x) is x as an lvalue
  // (static_cast<T&>(x)); the call itself changes nothing, and what is done
  // with its result is the outer expression's. std::forward<T>(x) with T
  // not a reference is a move (moveArg) and does not come here.
  if (callee.getQualifiedNameAsString() == "std::forward" &&
      pork::library::systemDeclaration(callee))
    return Mode::constRef;
  // [any.nonmembers]: any_cast<T>(a) with a std::any& and T not a reference
  // is static_cast<T>(*any_cast<U>(&a)), a copy of the held value; a is not
  // changed. (A reference T gives access into a, which the loan model
  // follows; the std::any&& form moves and is a write.)
  if (callee.getQualifiedNameAsString() == "std::any_cast" && pork::library::systemDeclaration(callee) &&
      ref->isLValueReferenceType() && !callee.getReturnType()->isReferenceType())
    if (const CXXRecordDecl* rd = ref->getPointeeType()->getAsCXXRecordDecl();
        rd != nullptr && rd->getQualifiedNameAsString() == "std::any")
      return Mode::constRef;
  // [utility.as.const]: std::as_const(x) takes T& and gives x as a const
  // lvalue: it changes nothing in x.
  if (callee.getQualifiedNameAsString() == "std::as_const" &&
      pork::library::systemDeclaration(callee))
    return Mode::constRef;
  // P-d: en std-konstruktor bygger *this av sitt forwarding-argument (en
  // kopia, eller en vy som lånemodellen följer): bibliotekets egen effekt.
  // Användarkod som konstruktorn når (T(U&), U::operator T()) kan skriva
  // argumentet, och den avgör: då är det en skrivning.
  // std::make_unique<T>(args...) bygger T av argumenten på samma sätt, och
  // std::make_pair/std::make_tuple bygger ett par eller en tupel av kopior
  // (std::tie och std::forward_as_tuple ger referenser: inte här), and
  // std::make_optional builds optional<T> from its arguments as its
  // constructor does ([optional.specalg]).
  static const std::set<std::string> makers = {"std::make_unique", "std::make_pair", "std::make_tuple",
                                               "std::make_optional"};
  if (isTrustedForwarding(callee, i) &&
      (isa<CXXConstructorDecl>(callee) || makers.contains(callee.getQualifiedNameAsString())) &&
      !userCodeMayWrite(callee, ref->getPointeeType()))
    return Mode::constRef;
  // STN-20, [span.cons]: a std constructor that std.txt says only reads or
  // gives access (std::span from a std::array or a built-in array, `access`)
  // builds a view of its T& argument and changes nothing in it, as the
  // forwarding case above. The loan model follows the view.
  if (isa<CXXConstructorDecl>(callee) && pork::library::systemDeclaration(callee) &&
      types_.libraryReads(callee) && !userCodeMayWrite(callee, ref->getPointeeType()))
    return Mode::constRef;
  return Mode::mutRef;
}

// STN-21: a pointer parameter of std code that writes nothing through it.
// std.txt says the call only reads (reads, access: std::get_if,
// std::next), or the call is a constructor and the pointer is an end of the
// range it builds its elements from (interval(i,j): [sequence.reqmts]
// X(i, j), [string.cons]). Code of the program that the call reaches (a
// predicate, a T(T&) constructor) may still write what the pointer points to:
// then it is a write.
bool Checker::constAccessOfStdClass(const FunctionDecl& callee) const {
  std::string name = niebloid(callee);
  if (name.empty() && !isa<CXXMethodDecl>(callee) && callee.getIdentifier() != nullptr &&
      library::inStdNamespace(callee))
    name = callee.getName().str();
  if (name != "begin" && name != "end" && name != "cbegin" && name != "cend" && name != "data" && name != "cdata")
    return false;
  if (callee.getNumParams() != 1 || !inSystemHeader(callee)) return false;
  const CXXRecordDecl* rd = callee.getParamDecl(0)->getType().getNonReferenceType()->getAsCXXRecordDecl();
  if (rd == nullptr || (rd = rd->getDefinition()) == nullptr || !library::inStdNamespace(*rd)) return false;
  std::string member = name.starts_with("c") ? name.substr(1) : name;
  bool any = false;
  for (const NamedDecl* d : lookupName(*rd, member)) {
    const auto* m = dyn_cast<CXXMethodDecl>(d);
    if (m == nullptr || m->isStatic() || m->getNumParams() != 0) continue;
    if (!m->isConst() || !types_.libraryReads(*m)) return false;
    any = true;
  }
  return any;
}

bool Checker::libraryReadsThrough(const FunctionDecl& callee, unsigned i) const {
  if (i >= callee.getNumParams() || !inSystemHeader(callee) ||
      callee.getTemplateSpecializationKind() != TSK_ImplicitInstantiation)
    return false;
  QualType t = callee.getParamDecl(i)->getType();
  if (!t->isPointerType() || t->getPointeeType()->isFunctionType()) return false;
  const bool reads =
      types_.libraryReads(callee) || (isa<CXXConstructorDecl>(callee) && types_.libraryIntervalArg(callee, i));
  return reads && !userCodeMayWrite(callee, t->getPointeeType());
}

// Dela upp ett anrop. Bara rena funktionsanrop, medlemsanrop och
// operatoranrop; övriga subklasser av CallExpr underkänns. Callee-uttrycket
// (DeclRefExpr + FunctionToPointerDecay, eller MemberExpr) granskas inte;
// bara objekt och argument.
// STN-203: a local function pointer whose signature has only value types
// (no reference, no pointer: nothing is lent through the call) and that is
// given only names of the program's functions. Each is a callee here.
Reason Checker::functionPointerLocal(const VarDecl& vd) {
  const bool param = isa<ParmVarDecl>(vd);
  std::string shown = (param ? "parameter '" + vd.getNameAsString() : "local variable '" + localName(vd)) + "' has type " +
                      types_.typeName(vd.getType());
  const auto* fp = vd.getType()->getPointeeType()->getAs<FunctionProtoType>();
  if (fp == nullptr || fp->isVariadic())
    return shown + " (STN-203: a function pointer needs a prototype without '...')";
  QualType ret = fp->getReturnType();
  if (!ret->isVoidType()) {
    if (ret->isReferenceType()) return shown + " (STN-203: a function pointer that returns a reference)";
    if (auto w = types_.whyNotValue(ret)) return shown + *w + " (STN-203: the return type)";
  }
  for (QualType pt : fp->param_types()) {
    if (pt->isReferenceType()) return shown + " (STN-203: a function pointer with a reference parameter)";
    if (auto w = types_.whyNotValue(pt)) return shown + *w + " (STN-203: a parameter type)";
  }
  // STN-234: a parameter of a function with external linkage: its targets
  // are not known; each caller pork sees gives a Stone function that does
  // not throw (callArgument), and the function requires it.
  if (openFunctionPointer(vd)) {
    if (auto bad = openPointerProblem(vd)) return shown + ": " + *bad + " (STN-234)";
    openPointers_.insert(&vd);
    return std::nullopt;
  }
  auto targets = pointerTargets(vd);
  if (!targets) return shown + ": " + targets.error() + (param ? " (STN-223)" : " (STN-203)");
  for (const FunctionDecl* f : *targets)
    if (auto r = recordCallee(*f)) return r;
  functionPointers_[&vd] = std::move(*targets);
  return std::nullopt;
}

std::expected<Checker::CallParts, std::string> Checker::callParts(const Expr* e) const {
  auto parts = callPartsOf(e);
  if (parts) parts->call = e;
  return parts;
}

std::expected<Checker::CallParts, std::string> Checker::callPartsOf(const Expr* e) const {
  if (const auto* mc = dyn_cast<CXXMemberCallExpr>(e)) {
    const CXXMethodDecl* md = mc->getMethodDecl();
    const auto* callee = dyn_cast<MemberExpr>(mc->getCallee()->IgnoreParens());
    if (md == nullptr || callee == nullptr) return std::unexpected("indirect member call");
    CallParts parts{md, sharedOwnerObject(callee->getBase()), callee->isArrow(), objectMode(*md, e),
                    argList(mc->arguments())};
    parts.dispatch = isDispatch(*mc, *md, callee->getBase());
    // [syserr.errcat.objects]: name() on the object a std category function
    // returns runs std's own override (cStringSource), not the program's.
    if (parts.dispatch && md->getNameAsString() == "name" && systemStdClass(md->getParent(), "std::error_category") &&
        stdCategoryObject(callee->getBase()))
      parts.dispatch = false;
    return parts;
  }
  if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(e)) {
    const FunctionDecl* callee = oc->getDirectCallee();
    if (callee == nullptr)
      return std::unexpected(std::string("unsupported operator call: ") +
                             getOperatorSpelling(oc->getOperator()));
    std::vector<const Expr*> all = argList(oc->arguments());
    // Medlemsoperator: argument 0 är objektet.
    if (const auto* md = dyn_cast<CXXMethodDecl>(callee); md != nullptr && objectMember(md)) {
      const Expr* object = sharedOwnerObject(all.front());
      all.erase(all.begin());
      CallParts parts{md, object, false, objectMode(*md, e), all};
      parts.dispatch = isDispatch(*oc, *md, object);
      return parts;
    }
    // STN-164: C++23 `static operator()`/`operator[]`: argument 0 är ändå
    // objektet. Det utvärderas och granskas som en läsning, som en statisk
    // metod genom ett objekt; parametrarna börjar efter det (granskning 2026-12-04, L3).
    if (const auto* md = dyn_cast<CXXMethodDecl>(callee); md != nullptr && md->isStatic() && !all.empty()) {
      const Expr* object = all.front();
      all.erase(all.begin());
      return CallParts{callee, object, false, Mode::constRef, all};
    }
    return CallParts{callee, nullptr, false, Mode::value, all};
  }
  if (e->getStmtClass() == Stmt::CallExprClass) {
    const auto* c = llvm::cast<CallExpr>(e);
    const FunctionDecl* callee = c->getDirectCallee();
    if (callee == nullptr) {
      // STN-203: through a local function pointer, a dispatch to the
      // functions it may hold (the same signature, so the same parameters).
      if (const VarDecl* p = pointerCalleeOf(*c))
        if (auto it = functionPointers_.find(p); it != functionPointers_.end() && !it->second.empty()) {
          CallParts parts{it->second.front(), nullptr, false, Mode::value, argList(c->arguments())};
          parts.dispatch = true;
          parts.pointer = p;
          return parts;
        }
      return std::unexpected("indirect call");
    }
    // En statisk metod genom ett objekt (`Version{++counter}.format()`,
    // `p->make()`): objektuttrycket utvärderas ändå ([expr.ref]) och
    // granskas som en läsning.
    if (const auto* me = dyn_cast<MemberExpr>(c->getCallee()->IgnoreParenImpCasts()))
      return CallParts{callee, me->getBase(), me->isArrow(), Mode::constRef, argList(c->arguments())};
    return CallParts{callee, nullptr, false, Mode::value, argList(c->arguments())};
  }
  // a user-defined literal calls its literal operator with the
  // literal's value (or characters) as arguments.
  if (const auto* udl = dyn_cast<UserDefinedLiteral>(e)) {
    const FunctionDecl* callee = udl->getDirectCallee();
    if (callee == nullptr) return std::unexpected("indirect call");
    return CallParts{callee, nullptr, false, Mode::value, argList(udl->arguments())};
  }
  return std::unexpected(std::string("not a call: ") + e->getStmtClassName());
}

// emplace/emplace_back/emplace_front i std::vector, deque, list eller
// forward_list med std::string (basic_string<char>) som element.
bool Checker::emplacesString(const CallParts& c) {
  const auto* md = dyn_cast<CXXMethodDecl>(c.callee);
  if (md == nullptr || !inSystemHeader(*md) || md->getIdentifier() == nullptr) return false;
  std::string name = md->getName().str();
  if (name != "emplace" && name != "emplace_back" && name != "emplace_front") return false;
  const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(md->getParent());
  if (spec == nullptr || spec->getTemplateArgs().size() == 0) return false;
  std::string container = spec->getSpecializedTemplate()->getQualifiedNameAsString();
  if (container != "std::vector" && container != "std::deque" && container != "std::list" &&
      container != "std::forward_list")
    return false;
  const TemplateArgument& a = spec->getTemplateArgs()[0];
  if (a.getKind() != TemplateArgument::Type) return false;
  const auto* str = dyn_cast_or_null<ClassTemplateSpecializationDecl>(a.getAsType()->getAsCXXRecordDecl());
  return str != nullptr && str->getSpecializedTemplate()->getQualifiedNameAsString() == "std::basic_string" &&
         str->getTemplateArgs()[0].getAsType()->isCharType();
}

// Argument i är en strängliteral till en `const char*`-parameter
// (StringLiteralArg.hpp): konstant data, ingen användning av något.
bool Checker::literalArg(const CallParts& c, unsigned i) {
  // STN-170: `stdout`/`stderr` och literaler till std::format och dess
  // syskon (formatArguments har prövat dem).
  if (formatOutput(*c.callee) && i < c.args.size() &&
      (standardFile(c.args[i]) ||
       (i == 0 && c.callee->getNumParams() > 0 && isOutputStreamRef(c.callee->getParamDecl(0)->getType()) &&
        (!standardStream(c.args[i]).empty() || !streamParameter(c.args[i]).empty())) ||
       literalChoice(c.args[i])))
    return true;
  if (i >= c.callee->getNumParams()) return false;
  if (stringLiteralArg(c.args[i], c.callee->getParamDecl(i)->getType()) != nullptr) return true;
  // STN-229: a typed literal to a member of std::basic_string or
  // std::basic_string_view of its character type, which copies or views it.
  // Also an operator of std (`w == L"ab"`, `w + L"c"`) with a string or
  // view operand.
  if (typedStringLiteralArg(c.args[i], c.callee->getParamDecl(i)->getType()) != nullptr && inSystemHeader(*c.callee)) {
    auto stringClass = [](const CXXRecordDecl* rd) {
      return rd != nullptr && library::inStdNamespace(*rd) &&
             (rd->getName() == "basic_string" || rd->getName() == "basic_string_view");
    };
    if (const auto* md = dyn_cast<CXXMethodDecl>(c.callee); md != nullptr && stringClass(md->getParent()))
      return true;
    if (!isa<CXXMethodDecl>(c.callee) && library::inStdNamespace(*c.callee) && c.callee->isOverloadedOperator())
      for (const ParmVarDecl* p : c.callee->parameters())
        if (stringClass(p->getType().getNonReferenceType()->getAsCXXRecordDecl())) return true;
  }
  // std::pair vidarebefordrar ofta literalen som const char(&)[N].
  // Godta det för en ägd std::string, med parkonstruktorn som antagande.
  const auto* literal = dyn_cast<StringLiteral>(c.args[i]->IgnoreParenImpCasts());
  // Samma sak för emplace i en sekvensbehållare av std::string
  // (`v.emplace_back("abc")`): elementet blir en egen kopia av texten.
  if (literal != nullptr && literal->isOrdinary() && emplacesString(c)) return true;
  // STN-174: std::filesystem::path kopierar texten till egen lagring
  // (`path p("a")`, `p /= "b"`, `p.replace_extension(".txt")`).
  if (literal != nullptr && literal->isOrdinary() && inSystemHeader(*c.callee))
    if (const auto* md = dyn_cast<CXXMethodDecl>(c.callee))
      if (std::string cls = md->getParent()->getQualifiedNameAsString();
          cls == "std::filesystem::path" || cls == "std::filesystem::__cxx11::path")
        return true;
  const auto* ctor = dyn_cast<CXXConstructorDecl>(c.callee);
  // STN-29 (d): `std::unexpected("text")` (E = const char*, en pekare till
  // literalens statiska text) och `std::unexpected<std::string>("text")`
  // (en egen kopia). Felvärdet i std::expected<T, std::string> blir sedan
  // en kopia av texten.
  if (literal != nullptr && literal->isOrdinary() && ctor != nullptr && i == 0 && inSystemHeader(*ctor) &&
      trustName(*ctor) == "std::unexpected::unexpected")
    if (const auto* u = dyn_cast<ClassTemplateSpecializationDecl>(ctor->getParent());
        u != nullptr && u->getTemplateArgs().size() == 1 && u->getTemplateArgs()[0].getKind() == TemplateArgument::Type) {
      QualType e = u->getTemplateArgs()[0].getAsType();
      if (e->isPointerType() && e->getPointeeType().isConstQualified() && e->getPointeeType()->isCharType())
        return true;
      const auto* str = dyn_cast_or_null<ClassTemplateSpecializationDecl>(e->getAsCXXRecordDecl());
      if (str != nullptr && str->getSpecializedTemplate()->getQualifiedNameAsString() == "std::basic_string" &&
          str->getTemplateArgs()[0].getAsType()->isCharType())
        return true;
    }
  if (literal == nullptr || !literal->isOrdinary() || ctor == nullptr || i >= 2 ||
      trustName(*ctor) != "std::pair::pair" || !inSystemHeader(*ctor))
    return false;
  const auto* pair = dyn_cast<ClassTemplateSpecializationDecl>(ctor->getParent());
  if (pair == nullptr) return false;
  const auto* str = dyn_cast_or_null<ClassTemplateSpecializationDecl>(
      pair->getTemplateArgs()[i].getAsType()->getAsCXXRecordDecl());
  return str != nullptr && str->getSpecializedTemplate()->getQualifiedNameAsString() == "std::basic_string" &&
         str->getTemplateArgs()[0].getAsType()->isCharType();
}

// STN-172: målet för ett observerande pekarfält f med icke-const
// mål, i `o.f->m(...)`, `(*o.f).m(...)`, `this->f->x`: en okänd plats
// utanför objektet. Vägen har fältet som rot (öppen): skrivningar genom
// samma fält överlappar varandra, oavsett objekt. Om något annat når samma
// mål avgör lånemodellen (G2/G3).
std::optional<Path> Checker::pointerTargetPath(const Expr* e, bool arrow) const {
  e = stripNoOp(e);
  if (!arrow) {
    const auto* u = dyn_cast<UnaryOperator>(e);
    if (u == nullptr || u->getOpcode() != UO_Deref) return std::nullopt;
    e = stripNoOp(u->getSubExpr());
  }
  const auto* read = dyn_cast<ImplicitCastExpr>(e);
  if (read == nullptr || read->getCastKind() != CK_LValueToRValue) return std::nullopt;
  const auto* m = dyn_cast<MemberExpr>(stripNoOp(read->getSubExpr()));
  const auto* f = m != nullptr ? dyn_cast<FieldDecl>(m->getMemberDecl()) : nullptr;
  if (f == nullptr || !f->getType()->isPointerType() || f->getType()->getPointeeType().isConstQualified())
    return std::nullopt;
  const auto* rd = dyn_cast<CXXRecordDecl>(f->getParent());
  if (rd == nullptr || types_.owning().owning(f) || types_.whyNotObservingField(*f, *rd)) return std::nullopt;
  return Path{f, {}, "*" + f->getNameAsString(), true};
}

// STN-106 f: objektet i f->m(...) eller (*f).m(...), där f är ett ägande
// fält i *this: det f äger, en okänd del av *this (som *o för en unique_ptr).
std::optional<Path> Checker::owningObjectPath(const Expr* e, bool arrow) const {
  e = stripNoOp(e);
  if (!arrow) {
    const auto* u = dyn_cast<UnaryOperator>(e);
    if (u == nullptr || u->getOpcode() != UO_Deref) return std::nullopt;
    e = stripNoOp(u->getSubExpr());
  }
  const auto* read = dyn_cast<ImplicitCastExpr>(e);
  if (read == nullptr || read->getCastKind() != CK_LValueToRValue) return std::nullopt;
  const auto* m = dyn_cast<MemberExpr>(stripNoOp(read->getSubExpr()));
  const auto* f = m != nullptr ? dyn_cast<FieldDecl>(m->getMemberDecl()) : nullptr;
  if (f == nullptr || !isa<CXXThisExpr>(m->getBase()->IgnoreParenImpCasts()) || !types_.owning().owning(f))
    return std::nullopt;
  return Path{nullptr, {f}, "*" + f->getNameAsString(), true};
}

std::vector<Checker::Use> Checker::usesOf(const CallParts& c) const {
  std::vector<Use> uses;
  if (c.object != nullptr) {
    std::optional<Path> p = owningObjectPath(c.object, c.arrow);
    if (!p) p = pointerTargetPath(c.object, c.arrow);
    uses.push_back({c.object, c.objectMode, p});
  }
  for (unsigned i = 0; i < c.args.size(); ++i) {
    if (literalArg(c, i)) continue;
    // std::begin(v) som v.begin() (STN-78): det fria anropets behållare läses.
    // std::ranges::begin(v) likewise (the object is the
    // customization point object, the range its first argument).
    bool freeForm = c.object == nullptr || (isa_and_nonnull<CXXOperatorCallExpr>(c.call) &&
                                            llvm::cast<CXXOperatorCallExpr>(c.call)->getOperator() == OO_Call);
    Mode m = i == 0 && freeForm && c.call != nullptr && readCalls_.contains(c.call)
                 ? Mode::constRef
                 : paramMode(*c.callee, i);
    // STN-78: std::begin(s) and std::ranges::begin(s) (end, cbegin, cend,
    // data, cdata) of a std class whose member of that name is only const
    // (std::string_view, std::span) read s, as `s.begin()` does.
    if (m == Mode::mutRef && i == 0 && freeForm && constAccessOfStdClass(*c.callee)) m = Mode::constRef;
    // STN-170: std::format and the print functions take their arguments as
    // Args&&, but format a value that std's own formatter handles (a scalar,
    // a string) by reading it: `std::cout << std::format("{}", x) << '\n'`.
    if (m == Mode::mutRef && formatOutput(*c.callee) && formattable(c.args[i])) m = Mode::constRef;
    // STN-190: std::async copies an lvalue argument (decay-copy in the
    // calling thread, [futures.async]/3.1) and never writes it; an xvalue
    // (std::move) is moved from, which STN-57 checks.
    if (m == Mode::mutRef && trustName(*c.callee) == "std::async" && c.args[i]->isLValue()) m = Mode::constRef;
    uses.push_back({c.args[i], m});
    uses.back().readsThrough = libraryReadsThrough(*c.callee, i);
  }
  return uses;
}

// std::move(x): x (en väg) ska börja i en lokal variabel eller en
// värdeparameter, och roten får inte vara levande efter anropet: efter en
// move är värdet giltigt men ospecificerat, och ingen får läsa det.
// STN-108 also covers scalar metadata transferred together with an owner.
static bool mixedOwner(QualType t, OwningFields& owners, std::string& problem) {
  const auto* rd = t->getAsCXXRecordDecl();
  if (!rd || !rd->hasDefinition() || rd->getNumBases() || rd->isUnion() || rd->isPolymorphic())
    return false;
  rd = rd->getDefinition();
  bool owns = false, moves = false;
  for (const auto* f : rd->fields()) {
    if (owners.owning(f)) owns = true;
    else if (!f->getType()->isArithmeticType() || f->isMutable() || f->getType().isVolatileQualified())
      return false;
  }
  if (!owns) return false;
  for (const auto* m : rd->methods()) {
    const auto* ctor = dyn_cast<CXXConstructorDecl>(m);
    if (m->isDeleted() || !(ctor ? ctor->isMoveConstructor() : m->isMoveAssignmentOperator())) continue;
    const auto* body = dyn_cast_or_null<CompoundStmt>(m->getBody());
    if (!body || m->getNumParams() != 1) return false;
    moves = true;
    // The pair proof covers both metadata and storage on every assignment
    // path. Keep the existing constructor and scalar metadata checks.
    if (!ctor && owners.transitions(m) &&
        std::ranges::any_of(rd->fields(), [](const FieldDecl* f) { return arrayLength(*f); }))
      continue;
    const CompoundStmt* block = nullptr;
    if (ctor) {
      if (!body->body_empty()) return false;
    } else {
      const auto* test = body->size() == 2 ? dyn_cast<IfStmt>(body->body_front()) : nullptr;
      if (!test || test->isConstexpr() || test->isConsteval() || test->getInit() ||
          test->getConditionVariable() || test->getElse() ||
          !owning_detail::selfGuard(test->getCond(), *m->getParamDecl(0))) return false;
      block = dyn_cast<CompoundStmt>(test->getThen());
      if (!block) return false;
    }
    // Account for every statement. Each owner needs its validated delete
    // and exchange pair, each metadata field exactly one direct assignment.
    unsigned expected = 0;
    for (const auto* f : rd->fields()) {
      const bool owner = owners.owning(f);
      expected += owner ? 2 : 1;
      const Expr* rhs = nullptr;
      if (ctor) {
        for (const auto* i : ctor->inits())
          if (i->isWritten() && i->getMember() == f) rhs = i->getInit();
      } else {
        if (owner && !arrayLength(*f)) {
          OwningUses uses;
          if (owning_detail::moveAssignProblem(*m, *f, uses)) return false;
        }
        for (const auto* s : block->body()) {
          const auto* b = isa<Expr>(s) ? dyn_cast<BinaryOperator>(owning_detail::skipParens(cast<Expr>(s))) : nullptr;
          if (b && b->getOpcode() == BO_Assign && owning_detail::isThisField(b->getLHS(), *f)) {
            if (rhs) return false;
            rhs = b->getRHS();
          }
        }
      }
      if (owner) {
        if (!rhs || !owning_detail::literalExchange(rhs) ||
            !owning_detail::exchangeFrom(rhs, *f, m->getParamDecl(0), m->getASTContext())) return false;
        continue;
      }
      if (!rhs) {
        problem = (ctor ? "move does not transfer field '" : "no direct move assignment found for field '") +
                  f->getNameAsString() + "'";
        return false;
      }
      problem = "cannot verify move of field '" + f->getNameAsString() + "'";
      rhs = owning_detail::skipParens(rhs)->IgnoreParenImpCasts();
      if (const auto* call = dyn_cast<CallExpr>(rhs)) {
        if (!owning_detail::literalExchange(call, true)) return false;
        rhs = call->getArg(0)->IgnoreParenImpCasts();
      }
      const auto* field = dyn_cast<MemberExpr>(rhs);
      if (!field || field->getMemberDecl() != f) return false;
      const auto* base = dyn_cast<DeclRefExpr>(field->getBase()->IgnoreParenImpCasts());
      if (!base || base->getDecl() != m->getParamDecl(0)) return false;
      problem.clear();
    }
    if (block && block->size() != expected) {
      problem = "cannot verify metadata transfer with additional statements";
      return false;
    }
  }
  return moves;
}

bool trackedMovedOwner(QualType t, OwningFields& owners, std::string& problem) {
  return isUniquePtrType(t) || isValuelessOwnerType(t) || owners.ownerOnly(t) || mixedOwner(t, owners, problem);
}

static const Stmt* fullMoveExpression(const Expr* call, const ASTContext& context) {
  auto& ctx = const_cast<ASTContext&>(context);
  const Stmt* top = call;
  for (;;) {
    auto parents = ctx.getParents(*top);
    const Expr* up = parents.size() == 1 ? parents[0].get<Expr>() : nullptr;
    if (up == nullptr) break;
    top = up;
  }
  return top;
}

// A direct optional<T>::operator-> selects its sole T. Keep ordinary
// indexed paths open, and refine only move checks for direct fields.
static const FieldDecl* optionalField(const Expr* e, const Decl* root) {
  const auto* m = dyn_cast<MemberExpr>(e->IgnoreParenImpCasts());
  if (!m || !m->isArrow()) return nullptr;
  const auto* field = dyn_cast<FieldDecl>(m->getMemberDecl());
  const auto* op = dyn_cast<CXXOperatorCallExpr>(m->getBase()->IgnoreParenImpCasts());
  if (!field || field->getParent()->isUnion() || !op || op->getOperator() != OO_Arrow || op->getNumArgs() != 1)
    return nullptr;
  const auto* dr = dyn_cast<DeclRefExpr>(op->getArg(0)->IgnoreParenImpCasts());
  if (!dr || dr->getDecl() != root) return nullptr;
  const auto* rd = dyn_cast_or_null<ClassTemplateSpecializationDecl>(dr->getType()->getAsCXXRecordDecl());
  if (!rd || rd->getSpecializedTemplate()->getQualifiedNameAsString() != "std::optional" ||
      pork::library::projectDeclaration(*rd) || rd->getTemplateArgs()[0].getAsType()->getAsCXXRecordDecl() != field->getParent())
    return nullptr;
  return field;
}

Reason Checker::movedFrom(const Expr* call, const Expr* arg) {
  std::string metadataProblem;
  std::optional<Path> p = pathOf(arg);
  // STN-90: en flyttad std::unique_ptr är tom ([unique.ptr.single.ctor],
  // [unique.ptr.single.asgn]: u.get() == nullptr), och lånemodellen följer
  // tomheten (STN-89). Vilken väg som helst får flyttas och användas efteråt;
  // i samma fullständiga uttryck får ingen överlappande väg förekomma.
  // STN-108: en klass med bara ägande fält, som en unique_ptr: lånemodellen
  // följer tomheten genom klassens flyttkonstruktor och flyttilldelning.
  // STN-196, STN-197: a std::indirect or std::polymorphic moved from is
  // valueless, followed the same way.
  if (p && trackedMovedOwner(arg->getType(), types_.owning(), metadataProblem)) {
    noteWrite(*p);
    markWrite(arg);  // v[0], v.front(): skrivningen är flytten, som i `v[0] = x`
    if (auto r = sameExpression(call, *p, true)) return r;
    return expr(arg);
  }
  const auto* root = p ? dyn_cast_or_null<VarDecl>(p->root) : nullptr;
  // An && receiver is consumed by its caller. Check uses of *this on
  // every successor, including handlers, and the enclosing destructors.
  const auto* md = dyn_cast_or_null<CXXMethodDecl>(moveFunction_);
  if (p && !p->root && !p->fields.empty() && md && md->getRefQualifier() == RQ_RValue && !md->isConst() &&
      std::ranges::none_of(p->fields, [](const FieldDecl* f) { return !f || f->getType()->isReferenceType(); })) {
    if (p->open) {
      const Expr* obj = accessorObject(arg);
      const auto* rd = obj ? obj->getType()->getAsCXXRecordDecl() : nullptr;
      if (!rd || !library::inStdNamespace(*rd) || rd->getNameAsString() != "optional")
        return std::string("std::move of something other than a local variable or value parameter");
      markWrite(arg);
    }
    noteWrite(*p);
    if (auto r = sameExpression(call, *p, true)) return r;
    if (auto r = destructorsMayRead(*p, md->getThisType()->getPointeeType())) return r;
    if (auto r = usedAfterMove(call, *p)) return r;
    return expr(arg);
  }
  // STN-190: the variable of a range-for over a local vector of futures
  // (futureLoop) is a new reference each turn, to an element no other turn
  // reaches: it may be emptied (get(), std::move) once in the turn.
  if (root != nullptr && p->fields.empty() && !p->open && futureElements_.contains(root)) {
    noteWrite(*p);
    if (auto r = sameExpression(call, *p, false)) return r;
    if (auto r = usedAfterMove(call, *p)) {
      if (!metadataProblem.empty()) return *r + " (" + metadataProblem + ", STN-57)";
      return r;
    }
    return expr(arg);
  }
  const auto* parm = dyn_cast_or_null<ParmVarDecl>(root);
  // STN-72: rhs.x i T(T&& rhs), and any other non-const T&& parameter: the
  // caller gave the object up (a temporary or std::move(x)).
  bool moveSource = parm != nullptr && (TypeRules::isMoveSource(*parm) ||
                                        (parm->getType()->isRValueReferenceType() &&
                                         !parm->getType().getNonReferenceType().isConstQualified()));
  if (root == nullptr || (root->getType()->isReferenceType() && !moveSource) || !root->hasLocalStorage())
    return std::string("std::move of something other than a local variable or value parameter");
  noteWrite(*p);
  const auto* payload = p->open && p->fields.empty() ? optionalField(arg, root) : nullptr;
  if (payload) {
    p->open = false;
    p->fields.push_back(payload);
    // The standard optional accessor selects the moved field. Its
    // mutable borrow is part of the move already checked here.
    const auto* member = cast<MemberExpr>(arg->IgnoreParenImpCasts());
    effectGranted_.insert(member->getBase()->IgnoreParenImpCasts());
  }
  // std::move(*opt) writes the contained value. Dereferencing the
  // optional is part of that path, not another modifying call.
  if (const Expr* obj = accessorObject(arg)) {
    const auto* rd = obj->getType()->getAsCXXRecordDecl();
    if (rd && library::inStdNamespace(*rd) && rd->getNameAsString() == "optional") markWrite(arg);
  }
  // STN-100: för en väg (bara fält) räcker att inget överlappande förekommer.
  bool pathMove = !p->fields.empty() && !p->open;
  if (auto r = sameExpression(call, *p, moveSource || pathMove)) return r;
  // A direct self assignment uses the same-object transition even if a
  // separate move constructor does not match the metadata transfer form.
  if (guardedSelfMove(fullMoveExpression(call, types_.context()), types_.owning())) return expr(arg);
  if (moveSource) {
    if (auto r = movedFromSource(call, arg, *p, *parm)) return r;
    return expr(arg);
  }
  // STN-102: destruktorerna som körs när roten dör ser det flyttade fältet.
  QualType owner = payload ? types_.context().getCanonicalTagType(payload->getParent()) : root->getType();
  if (auto r = destructorsMayRead(*p, owner)) return r;
  if (moveFunction_ == nullptr) {
    // In a lambda's body only a local of the lambda: a capture lives on in
    // the function around it.
    if (moveBody(root) == nullptr)
      return "cannot tell whether '" + root->getNameAsString() + "' is used after std::move";
    if (!lambdaLiveness_) {
      liveAfter_ = liveAfterStatements(*lambdaOperator_);
      lambdaLiveness_ = true;
    }
  }
  auto it = liveAfter_.find(call);
  if (it == liveAfter_.end())
    return "cannot tell whether '" + root->getNameAsString() + "' is used after std::move";
  bool live = it->second.contains(root);
  const VarDecl* liveRef = nullptr;
  for (const auto& entry : refs_)  // en referens in i roten som används efteråt
    if (const VarDecl* var = entry.first; refersInto(var, root) && it->second.contains(var)) liveRef = var;
  // STN-96: lambdor som fångar roten med referens räknas inte av
  // LiveVariables; sökningen nedan ser anropen av dem.
  if (!live && liveRef == nullptr && !capturedByReference(root)) return expr(arg);
  if (p->open) {  // v[i].f: vilket element är okänt, roten ska vara död
    if (live) return "'" + root->getNameAsString() + "' is used after std::move(" + p->text + ")";
    if (liveRef != nullptr) return "'" + liveRef->getNameAsString() + "' is used after std::move(" + p->text + ")";
  }
  if (auto r = usedAfterMove(call, *p)) {
    if (!metadataProblem.empty()) return *r + " (" + metadataProblem + ", STN-57)";
    return r;
  }
  return expr(arg);
}

// STN-96: finns en lokal lambda som fångar v med referens?
const FunctionDecl* Checker::moveBody(const VarDecl* root) const {
  if (moveFunction_ != nullptr) return moveFunction_;
  if (lambdaOperator_ != nullptr && root != nullptr && root->getDeclContext() == lambdaOperator_) return lambdaOperator_;
  return nullptr;
}

bool Checker::capturedByReference(const VarDecl* v) const {
  const FunctionDecl* body = moveBody(v);
  if (body == nullptr || !body->hasBody()) return false;
  bool found = false;
  std::function<void(const Stmt*)> walk = [&](const Stmt* s) {
    if (s == nullptr || found) return;
    if (const auto* l = dyn_cast<LambdaExpr>(s))
      for (const LambdaCapture& c : l->captures())
        if (c.capturesVariable() && c.getCaptureKind() == LCK_ByRef && c.getCapturedVar() == v) found = true;
    for (const Stmt* c : s->children()) walk(c);
  };
  walk(body->getBody());
  return found;
}

// En lokal variabel vars typ är en lambda som fångar root med referens:
// att använda den (anropa, kopiera) använder root.
bool Checker::closureOf(const ValueDecl* d, const Decl* root) const {
  const auto* vd = dyn_cast<VarDecl>(d);
  const CXXRecordDecl* rd = vd ? vd->getType().getNonReferenceType()->getAsCXXRecordDecl() : nullptr;
  if (rd == nullptr || !rd->isLambda()) return false;
  for (const LambdaCapture& c : rd->captures())
    if ((!root && c.capturesThis()) ||
        (c.capturesVariable() && c.getCaptureKind() == LCK_ByRef && c.getCapturedVar() == root)) return true;
  return false;
}

const CFG* Checker::moveCfg() {
  // In a lambda's body: reached only for a local of the lambda (moveBody).
  const FunctionDecl* fn = moveFunction_ != nullptr ? moveFunction_ : lambdaOperator_;
  if (moveCfg_ != nullptr || fn == nullptr || !fn->hasBody()) return moveCfg_;
  moveCfgManager_ = std::make_unique<AnalysisDeclContextManager>(const_cast<ASTContext&>(types_.context()));
  moveCfgManager_->getCFGBuildOptions().setAllAlwaysAdd();
  moveCfgManager_->getCFGBuildOptions().AddInitializers = true;
  AnalysisDeclContext* ac = moveCfgManager_->getContext(fn);
  if (ac == nullptr || ac->getCFG() == nullptr) return nullptr;
  prepareCfg(*ac->getCFG());
  moveCfg_ = ac->getCFG();
  moveTries_ = tryPaths(*moveCfg_);
  return moveCfg_;
}

// STN-96: std::move(p) där roten lever vidare. Från flytten framåt i CFG:n
// (alla vägar) får ingen väg som överlappar p förekomma (p, något i p, ett
// objekt som rymmer p, en referens eller lambda som når dem) förrän p eller
// något som rymmer p tilldelas helt, eller roten deklareras på nytt. Når
// sökningen flytten igen är den i en loop utan ny tilldelning.
Reason Checker::usedAfterMove(const Expr* call, const Path& moved) {
  const auto* root = cast_or_null<VarDecl>(moved.root);
  const std::string rootName = root ? root->getNameAsString() : "*this";
  const std::string what = "std::move(" + moved.text + ")";
  const CFG* cfg = moveCfg();
  if (cfg == nullptr) return "cannot tell whether '" + rootName + "' is used after std::move";
  std::set<const DeclRefExpr*> own;
  std::function<void(const Stmt*)> mark = [&](const Stmt* s) {
    if (s == nullptr) return;
    if (const auto* dr = dyn_cast<DeclRefExpr>(s)) own.insert(dr);
    for (const Stmt* c : s->children()) mark(c);
  };
  mark(call);
  std::function<bool(const Stmt*)> usesThis = [&](const Stmt* s) {
    if (!s || s == call) return false;
    if (const auto* self = dyn_cast<CXXThisExpr>(s)) {
      // A direct use of a different field cannot observe the moved one.
      auto parents = moveFunction_->getASTContext().getParents(*self);
      const auto* member = parents.size() == 1 ? parents[0].get<MemberExpr>() : nullptr;
      const auto* field = member ? dyn_cast<FieldDecl>(member->getMemberDecl()) : nullptr;
      return !field || field == moved.fields.front();
    }
    for (const Stmt* child : s->children())
      if (usesThis(child)) return true;
    return false;
  };
  if (!root && usesThis(fullMoveExpression(call, types_.context())))
    return "'*this' is used in the same expression as " + what;
  std::vector<std::pair<const CFGBlock*, unsigned>> todo;
  for (const CFGBlock* b : *cfg)
    for (unsigned i = 0; i < b->size(); ++i)
      if (auto cs = (*b)[i].getAs<CFGStmt>(); cs && cs->getStmt() == call) todo.push_back({b, i + 1});
  if (todo.empty()) return "cannot tell whether '" + rootName + "' is used after std::move";
  std::map<const DeclRefExpr*, bool> seen;  // true = tilldelning som avslutar sökningen
  std::set<const CFGBlock*> visited;
  while (!todo.empty()) {
    auto [b, i] = todo.back();
    todo.pop_back();
    bool stop = false;
    for (; i < b->size() && !stop; ++i) {
      const Stmt* s = nullptr;
      if (auto cs = (*b)[i].getAs<CFGStmt>()) s = cs->getStmt();
      else if (auto ci = (*b)[i].getAs<CFGInitializer>()) s = ci->getInitializer()->getInit();
      if (s == nullptr) continue;
      // STN-175: ett undantag före satsen går till hanteraren med p flyttad.
      if (const auto* ds = moveTries_.dispatches(s))
        for (const CFGBlock* d : *ds)
          if (visited.insert(d).second) todo.push_back({d, 0});
      if (s == call) return what + " in a loop";
      if (!root && usesThis(s)) return "'*this' is used after " + what;
      if (const auto* ds = dyn_cast<DeclStmt>(s); ds != nullptr && llvm::is_contained(ds->decls(), root)) {
        stop = true;  // en ny variabel (loopkroppen)
        break;
      }
      if (auto r = usesAfterMove(s, moved, own, seen, stop)) return r;
    }
    if (stop) continue;
    for (const CFGBlock::AdjacentBlock& succ : b->succs())
      if (const CFGBlock* n = succ.getReachableBlock(); n != nullptr && visited.insert(n).second)
        todo.push_back({n, 0});
  }
  return std::nullopt;
}

// STN-102: för varje typ som rymmer den flyttade vägen (roten, sedan fälten)
// och dess baser: en egen destruktor får inte kunna läsa resten av vägen.
Reason Checker::destructorsMayRead(const Path& moved, QualType rootType) const {
  const std::string what = "std::move(" + moved.text + ")";
  for (std::size_t i = 0; i < moved.fields.size(); ++i) {
    // Typen längs vägen, och klassen som äger fältet: efter ett index
    // (v[0].namn) är typen behållaren, men elementets destruktor körs också.
    QualType t = i == 0 ? rootType : moved.fields[i - 1]->getType();
    std::vector<const FieldDecl*> rest(moved.fields.begin() + static_cast<std::ptrdiff_t>(i), moved.fields.end());
    std::vector<const CXXRecordDecl*> todo;
    const CXXRecordDecl* owners[] = {t.getNonReferenceType()->getAsCXXRecordDecl(), dyn_cast<CXXRecordDecl>(moved.fields[i]->getParent())};
    for (const CXXRecordDecl* rd : owners)
      if (rd != nullptr && rd->hasDefinition()) todo.push_back(rd->getDefinition());
    if (todo.empty()) continue;
    const CXXRecordDecl* rd = todo.front();
    while (!todo.empty()) {
      const CXXRecordDecl* r = todo.back();
      todo.pop_back();
      if (const CXXDestructorDecl* d = r->getDestructor(); d != nullptr && d->isUserProvided() && mayRead(*d, rest))
        return what + " out of " + recordName(*rd->getDefinition()) + ", whose destructor may read it";
      for (const CXXBaseSpecifier& b : r->bases())
        if (const CXXRecordDecl* base = b.getType()->getAsCXXRecordDecl(); base && base->hasDefinition())
          todo.push_back(base->getDefinition());
    }
  }
  return std::nullopt;
}

// Kan destruktorn d läsa vägen `rest` i *this? Varje `this` ska vara basen i
// en kedja av fält som inte överlappar rest (den ena ett prefix av den
// andra), eller objektet i ett anrop av en icke-virtuell metod vars kropp i
// sin tur uppfyller detta (rekursivt, samma objekt). Annan användning av this
// (*this som argument, en virtuell metod, en lambda som fångar this) och en
// funktion utan kropp räknas som läsning.
bool Checker::mayRead(const CXXDestructorDecl& d, const std::vector<const FieldDecl*>& rest) const {
  std::set<const FunctionDecl*> seen;
  return bodyMayRead(d, rest, seen);
}

bool Checker::bodyMayRead(const FunctionDecl& f, const std::vector<const FieldDecl*>& rest,
                 std::set<const FunctionDecl*>& seen) const {
  const FunctionDecl* def = nullptr;
  if (!f.hasBody(def) || def->getBody() == nullptr) return true;
  if (!seen.insert(def).second) return false;  // redan granskad (rekursion)
  auto& ctx = const_cast<ASTContext&>(types_.context());
  bool found = false;
  std::function<void(const Stmt*)> walk = [&](const Stmt* s) {
    if (s == nullptr || found) return;
    if (isa<CXXThisExpr>(s)) {
      std::vector<const FieldDecl*> chain;
      const Stmt* cur = s;
      const MemberExpr* method = nullptr;
      for (;;) {
        auto parents = ctx.getParents(*cur);
        const Stmt* up = parents.size() == 1 ? parents[0].get<Stmt>() : nullptr;
        if (const auto* ic = dyn_cast_or_null<ImplicitCastExpr>(up);
            ic != nullptr && (ic->getCastKind() == CK_UncheckedDerivedToBase || ic->getCastKind() == CK_DerivedToBase ||
                              ic->getCastKind() == CK_NoOp)) {
          cur = up;
          continue;
        }
        const auto* me = dyn_cast_or_null<MemberExpr>(up);
        if (me != nullptr && chain.empty() && isa<CXXMethodDecl>(me->getMemberDecl())) method = me;
        const auto* fd = me ? dyn_cast<FieldDecl>(me->getMemberDecl()) : nullptr;
        if (fd == nullptr) break;
        chain.push_back(fd);
        cur = up;
      }
      if (chain.empty()) {
        // this->g(...): g:s kropp granskas mot samma väg; argumenten granskas
        // som vanliga deluttryck av anropet.
        const auto* md = method ? dyn_cast<CXXMethodDecl>(method->getMemberDecl()) : nullptr;
        const CXXMemberCallExpr* call = nullptr;
        if (method != nullptr)
          if (auto up = ctx.getParents(*method); up.size() == 1) call = up[0].get<CXXMemberCallExpr>();
        if (md == nullptr || call == nullptr || call->getCallee()->IgnoreParens() != method || md->isVirtual() ||
            bodyMayRead(*md, rest, seen))
          found = true;
        return;
      }
      std::size_t n = std::min(chain.size(), rest.size());
      found = std::equal(chain.begin(), chain.begin() + static_cast<std::ptrdiff_t>(n), rest.begin());
      return;
    }
    for (const Stmt* c : s->children()) walk(c);
  };
  walk(def->getBody());
  return found;
}

// Förekomster i s av vägar som överlappar den flyttade. `stop` sätts vid en
// tilldelning till den flyttade vägen eller något som rymmer den.
Reason Checker::usesAfterMove(const Stmt* s, const Path& moved, const std::set<const DeclRefExpr*>& own,
                     std::map<const DeclRefExpr*, bool>& seen, bool& stop) {
  Reason found;
  std::function<void(const Stmt*)> walk = [&](const Stmt* x) {
    if (x == nullptr || found || stop) return;
    if (const auto* dr = dyn_cast<DeclRefExpr>(x); dr != nullptr && !own.contains(dr)) {
      if (auto it = seen.find(dr); it != seen.end()) {
        if (it->second) stop = true;
        return;
      }
      bool kill = false;
      found = useAfterMove(dr, moved, own, kill);
      seen[dr] = kill;
      if (kill) stop = true;
      return;
    }
    if (const auto* l = dyn_cast<LambdaExpr>(x)) walk(l->getBody());
    for (const Stmt* c : x->children()) walk(c);
  };
  walk(s);
  return found;
}

Reason Checker::useAfterMove(const DeclRefExpr* dr, const Path& moved, const std::set<const DeclRefExpr*>& own, bool& kill) {
  const std::string what = "std::move(" + moved.text + ")";
  const ValueDecl* d = dr->getDecl();
  if (closureOf(d, moved.root)) return "'" + d->getNameAsString() + "' is used after " + what;
  bool relevant = d == moved.root;
  if (const auto* vd = dyn_cast<VarDecl>(d))
    if (refersInto(vd, moved.root)) relevant = true;
  if (const auto* bd = dyn_cast<BindingDecl>(d)) {
    if (auto it = bindingPaths_.find(bd); it != bindingPaths_.end()) {
      relevant = relevant || it->second.root == moved.root;
    } else if (const auto* dd = dyn_cast_or_null<VarDecl>(bd->getDecomposedDecl())) {
      relevant = relevant || dd == moved.root || refersInto(dd, moved.root);
    }
  }
  if (!relevant) return std::nullopt;
  const Expr* top = largestPath(dr);
  if (d == moved.root && moved.fields.empty() && futureValidCall(dr)) return std::nullopt;  // STN-190: false, not undefined
  // STN-96: has_value() of the optional itself, whether the whole was moved
  // or its value (the path to the payload, std::move(p) of an optional).
  if (d == moved.root && optionalStateCall(dr)) return std::nullopt;
  std::optional<Path> q = pathOf(top);
  if (!q) return "'" + d->getNameAsString() + "' is used after " + what;
  if (q->open && q->fields.empty())
    if (const auto* field = optionalField(top, q->root)) q->fields.push_back(field);
  // v[i].f: vilket element är okänt, så varje väg i roten överlappar.
  if (!moved.open && !q->overlaps(moved)) return std::nullopt;
  bool whole = !q->open && (moved.open ? q->fields.empty() : q->fields.size() <= moved.fields.size());
  if (const CXXMemberCallExpr* reset = whole ? resetCall(top) : nullptr) {  // STN-101: clear(), assign(...)
    std::map<const DeclRefExpr*, bool> inner;
    bool ignored = false;
    for (const Expr* a : reset->arguments())
      if (auto r = usesAfterMove(a, moved, own, inner, ignored)) return r;
    kill = true;
    return std::nullopt;
  }
  if (const Expr* rhs = whole ? assignedFrom(top) : nullptr) {
    std::map<const DeclRefExpr*, bool> inner;
    bool ignored = false;
    if (auto r = usesAfterMove(rhs, moved, own, inner, ignored)) return r;
    kill = true;
    return std::nullopt;
  }
  if (whole && futureValidCall(top)) return std::nullopt;  // STN-190
  return "'" + q->text + "' is used after " + what;
}

// STN-190: is e the object of valid() on a std::future or
// std::shared_future? valid() needs no shared state: after get() or a move
// it is false ([futures.unique.future]/3, [futures.shared.future]).
bool Checker::futureValidCall(const Expr* e) const {
  if (!TypeRules::isFutureType(e->getType())) return false;
  auto& ctx = const_cast<ASTContext&>(types_.context());
  auto parents = ctx.getParents(*e);
  // valid() is const and, in libstdc++, a member of a base of std::future
  while (parents.size() == 1 && parents[0].get<ImplicitCastExpr>() != nullptr &&
         (parents[0].get<ImplicitCastExpr>()->getCastKind() == CK_NoOp ||
          parents[0].get<ImplicitCastExpr>()->getCastKind() == CK_UncheckedDerivedToBase ||
          parents[0].get<ImplicitCastExpr>()->getCastKind() == CK_DerivedToBase))
    parents = ctx.getParents(*parents[0].get<ImplicitCastExpr>());
  const auto* me = parents.size() == 1 ? parents[0].get<MemberExpr>() : nullptr;
  if (me == nullptr || me->getBase()->IgnoreImpCasts() != e) return false;
  auto up = ctx.getParents(*me);
  const auto* mc = up.size() == 1 ? up[0].get<CXXMemberCallExpr>() : nullptr;
  const CXXMethodDecl* md = mc ? mc->getMethodDecl() : nullptr;
  return md != nullptr && md->getIdentifier() != nullptr && md->getName() == "valid" && md->getNumParams() == 0;
}

// STN-96: is e a std::optional, the object of has_value() or of its
// operator bool (`if (p)`, `static_cast<bool>(p)`)? A move from an optional
// keeps whether it has a value ([optional.ctor], [optional.assign]: the
// moved-from object's has_value() is unchanged), so asking is defined; the
// value itself is moved-from, unspecified, and stays a use.
bool Checker::optionalStateCall(const Expr* e) const {
  const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(
      e->getType().getNonReferenceType()->getAsCXXRecordDecl());
  if (spec == nullptr || !library::inStdNamespace(*spec) || spec->getName() != "optional") return false;
  auto& ctx = const_cast<ASTContext&>(types_.context());
  auto parents = ctx.getParents(*e);
  while (parents.size() == 1 && parents[0].get<ImplicitCastExpr>() != nullptr &&
         (parents[0].get<ImplicitCastExpr>()->getCastKind() == CK_NoOp ||
          parents[0].get<ImplicitCastExpr>()->getCastKind() == CK_UncheckedDerivedToBase ||
          parents[0].get<ImplicitCastExpr>()->getCastKind() == CK_DerivedToBase))
    parents = ctx.getParents(*parents[0].get<ImplicitCastExpr>());
  const auto* me = parents.size() == 1 ? parents[0].get<MemberExpr>() : nullptr;
  if (me == nullptr || me->isArrow() || me->getBase()->IgnoreImpCasts() != e) return false;
  auto up = ctx.getParents(*me);
  const auto* mc = up.size() == 1 ? up[0].get<CXXMemberCallExpr>() : nullptr;
  const CXXMethodDecl* md = mc ? mc->getMethodDecl() : nullptr;
  if (md == nullptr || md->getNumParams() != 0 || !library::systemDeclaration(*md)) return false;
  if (md->getIdentifier() != nullptr && md->getName() == "has_value") return true;
  const auto* conv = dyn_cast<CXXConversionDecl>(md);
  return conv != nullptr && conv->getConversionType()->isBooleanType();
}

// STN-101: är e objektet i ett anrop som std.txt märker `resets`? Då anropet.
const CXXMemberCallExpr* Checker::resetCall(const Expr* e) const {
  auto& ctx = const_cast<ASTContext&>(types_.context());
  auto parents = ctx.getParents(*e);
  const auto* me = parents.size() == 1 ? parents[0].get<MemberExpr>() : nullptr;
  if (me == nullptr || stripNoOp(me->getBase()) != e) return nullptr;
  auto up = ctx.getParents(*me);
  const auto* mc = up.size() == 1 ? up[0].get<CXXMemberCallExpr>() : nullptr;
  const CXXMethodDecl* md = mc ? mc->getMethodDecl() : nullptr;
  return md != nullptr && types_.libraryResets(*md) ? mc : nullptr;
}

// Är e målet för en hel tilldelning (`e = x`: inbyggd, eller operator= som
// är implicit/defaulted eller från std)? Då högerledet, annars nullptr.
const Expr* Checker::assignedFrom(const Expr* e) const {
  auto& ctx = const_cast<ASTContext&>(types_.context());
  auto parents = ctx.getParents(*e);
  const Expr* up = parents.size() == 1 ? parents[0].get<Expr>() : nullptr;
  if (const auto* bo = dyn_cast_or_null<BinaryOperator>(up);
      bo != nullptr && bo->getOpcode() == BO_Assign && stripNoOp(bo->getLHS()) == e)
    return bo->getRHS();
  const auto* oc = dyn_cast_or_null<CXXOperatorCallExpr>(up);
  if (oc == nullptr || oc->getOperator() != OO_Equal || oc->getNumArgs() != 2 || stripNoOp(oc->getArg(0)) != e)
    return nullptr;
  const auto* md = dyn_cast_or_null<CXXMethodDecl>(oc->getDirectCallee());
  if (md == nullptr) return nullptr;
  bool system = pork::library::systemDeclaration(*md);
  if (!system && md->isUserProvided()) return nullptr;
  return oc->getArg(1);
}

// STN-57/72: ordningen mellan operander och argument är ospecificerad, så
// varken källordningen (movedFromSource) eller CFG:n (liveAfter_) säger om
// en annan förekomst i samma fullständiga uttryck körs före flytten
// (`add(*p, take(std::move(p)))`, g++ räknar från höger). Där får roten inte
// förekomma alls, direkt eller genom en lokal referens; för en flyttkälla
// (STN-72) ingen väg som överlappar den flyttade.
Reason Checker::sameExpression(const Expr* call, const Path& moved, bool source) {
  const Stmt* top = fullMoveExpression(call, types_.context());
  std::optional<std::string> found;
  std::function<void(const Stmt*)> walk = [&](const Stmt* s) {
    if (s == nullptr || s == call || found) return;
    if (const auto* dr = dyn_cast<DeclRefExpr>(s)) {
      if (dr->getDecl() == moved.root) {
        if (!source) {
          found = dr->getDecl()->getNameAsString();
          return;
        }
        std::optional<Path> p = pathOf(largestPath(dr));
        if (!p || p->overlaps(moved)) found = p ? p->text : dr->getDecl()->getNameAsString();
        return;
      }
      if (const auto* vd = dyn_cast<VarDecl>(dr->getDecl()))
        if (refersInto(vd, moved.root)) {
          found = vd->getNameAsString();
          return;
        }
    }
    for (const Stmt* c : s->children()) walk(c);
  };
  if (guardedSelfMove(top, types_.owning())) return std::nullopt;
  walk(top);
  if (found) return "'" + *found + "' is used in the same expression as std::move(" + moved.text + ")";
  return std::nullopt;
}

// Den största vägen från en DeclRefExpr: o.f.g, inte bara o.
const Expr* Checker::largestPath(const DeclRefExpr* dr) const {
  auto& ctx = const_cast<ASTContext&>(types_.context());
  const Expr* top = dr;
  for (;;) {
    auto parents = ctx.getParents(*top);
    const Expr* up = parents.size() == 1 ? parents[0].get<Expr>() : nullptr;
    const auto* me = dyn_cast_or_null<MemberExpr>(up);
    const auto* cast = dyn_cast_or_null<ImplicitCastExpr>(up);
    if (isa_and_nonnull<ParenExpr>(up) || (cast != nullptr && cast->getCastKind() == CK_NoOp)) {
      top = up;
      continue;
    }
    if (const auto* op = dyn_cast_or_null<CXXOperatorCallExpr>(up); op && op->getOperator() == OO_Arrow) {
      auto outer = ctx.getParents(*op);
      const auto* member = outer.size() == 1 ? outer[0].get<MemberExpr>() : nullptr;
      if (member && optionalField(member, dr->getDecl())) return member;
    }
    if (me == nullptr || !isa<FieldDecl>(me->getMemberDecl())) break;
    top = up;
  }
  return top;
}

// STN-72: std::move(o.f) ur källan o i T(T&& o) / operator=(T&& o). Fält
// för fält är idiomet (`a(std::move(o.a)), b(std::move(o.b))`), så här
// gäller vägar och inte roten: ingen väg som överlappar o.f (o själv, o.f,
// o.f.g) får förekomma efter flytten. Ordningen är utvärderingsordningen:
// initierarna i konstruktorns ordning (deklarationsordningen), sedan
// kroppen; inom en del källordningen. En flytt i en loop underkänns.
Reason Checker::movedFromSource(const Expr* call, const Expr* arg, const Path& moved, const ParmVarDecl& source) {
  auto& ctx = const_cast<ASTContext&>(types_.context());
  for (const Stmt* cur = call;;) {
    auto parents = ctx.getParents(*cur);
    if (parents.empty()) break;
    const Stmt* up = parents[0].get<Stmt>();
    if (up == nullptr) break;
    if (isa<ForStmt, WhileStmt, DoStmt, CXXForRangeStmt>(up))
      return "std::move(" + moved.text + ") in a loop";
    cur = up;
  }
  const auto* fn = cast<FunctionDecl>(source.getDeclContext());
  const SourceManager& sm = ctx.getSourceManager();
  // (del, initierare, position, ordning). Inne i ett makro har alla
  // användningar samma position (där makrot står): ordningen i trädet
  // (satserna i makrot i tur och ordning) avgör då.
  using Key = std::tuple<int, unsigned, unsigned, unsigned>;
  struct Use { Key key; std::optional<Path> path; const DeclRefExpr* ref; };
  std::vector<Use> uses;
  unsigned order = 0;
  std::function<void(const Stmt*, int, unsigned)> collect = [&](const Stmt* s, int part, unsigned init) {
    if (s == nullptr) return;
    if (const auto* dr = dyn_cast<DeclRefExpr>(s); dr != nullptr && dr->getDecl() == &source) {
      const Expr* top = largestPath(dr);
      unsigned offset = sm.getFileOffset(sm.getExpansionLoc(dr->getBeginLoc()));
      uses.push_back({Key{part, init, offset, order++}, pathOf(top), dr});
    }
    for (const Stmt* c : s->children()) collect(c, part, init);
  };
  if (const auto* ctor = dyn_cast<CXXConstructorDecl>(fn)) {
    unsigned i = 0;
    for (const CXXCtorInitializer* in : ctor->inits()) collect(in->getInit(), 0, i++);
  }
  collect(fn->getBody(), 1, 0);
  const DeclRefExpr* own = nullptr;
  std::function<void(const Stmt*)> find = [&](const Stmt* s) {
    if (s == nullptr || own != nullptr) return;
    if (const auto* dr = dyn_cast<DeclRefExpr>(s); dr != nullptr && dr->getDecl() == &source) own = dr;
    for (const Stmt* c : s->children()) find(c);
  };
  find(arg);
  auto at = std::ranges::find_if(uses, [&](const Use& u) { return u.ref == own; });
  if (own == nullptr || at == uses.end())
    return "cannot tell whether '" + source.getNameAsString() + "' is used after std::move";
  for (const Use& u : uses) {
    if (u.ref == own || !(at->key < u.key)) continue;
    if (!u.path || u.path->overlaps(moved))
      return "'" + (u.path ? u.path->text : source.getNameAsString()) + "' is used after std::move(" +
             moved.text + ")";
  }
  return std::nullopt;
}

// Roten i en std::move bland argumenten får inte förekomma i ett annat
// argument: ordningen mellan argumenten är ospecificerad.
Reason Checker::moveOrder(const CallParts& c) {
  if (guardedSelfMove(c.call, types_.owning())) return std::nullopt;
  std::vector<const Expr*> all(c.args.begin(), c.args.end());
  if (c.object != nullptr) all.push_back(c.object);
  for (const Expr* a : all) {
    const Expr* m = moveArg(a);
    if (m == nullptr) continue;
    std::optional<Path> p = pathOf(m);
    if (!p || p->root == nullptr) continue;
    bool pathMove = !p->fields.empty() && !p->open;  // STN-100
    for (const Expr* other : all)
      if (other != a && (pathMove ? mentionsOverlapping(other, *p) : mentions(other, p->root)))
        return "'" + cast<NamedDecl>(p->root)->getNameAsString() + "' is used in the same call as std::move(" + p->text + ")";
  }
  return std::nullopt;
}

// STN-100: förekommer en väg som överlappar moved (eller en referens in i roten)?
bool Checker::mentionsOverlapping(const Stmt* s, const Path& moved) const {
  if (s == nullptr) return false;
  if (const auto* dr = dyn_cast<DeclRefExpr>(s)) {
    if (dr->getDecl() == moved.root) {
      std::optional<Path> q = pathOf(largestPath(dr));
      return !q || q->overlaps(moved);
    }
    if (const auto* vd = dyn_cast<VarDecl>(dr->getDecl()))
      if (refersInto(vd, moved.root)) return true;
  }
  for (const Stmt* child : s->children())
    if (mentionsOverlapping(child, moved)) return true;
  return false;
}

bool Checker::mentions(const Stmt* s, const Decl* root) const {
  if (s == nullptr) return false;
  if (const auto* dr = dyn_cast<DeclRefExpr>(s)) {
    if (dr->getDecl() == root) return true;
    if (const auto* vd = dyn_cast<VarDecl>(dr->getDecl()))
      if (refersInto(vd, root)) return true;
  }
  for (const Stmt* child : s->children())
    if (mentions(child, root)) return true;
  return false;
}

// En initializer_list som argument till en betrodd std-funktion är en vy
// av en temporär backing array som finns kvar under anropet. Granska
// elementen utan att göra initializer_list till en värdetyp som får
// sparas eller returneras (den är varken värde eller lånevärde).
// STN-79: the name of a function, decayed to a pointer (`good`,
// `::toupper`, `&good`); otherwise nullptr. Not a member function.
const FunctionDecl* Checker::functionName(const Expr* e) {
  e = e->IgnoreParens();
  if (const auto* ic = dyn_cast<ImplicitCastExpr>(e); ic != nullptr && ic->getCastKind() == CK_FunctionToPointerDecay)
    e = ic->getSubExpr()->IgnoreParens();
  else if (const auto* u = dyn_cast<UnaryOperator>(e); u != nullptr && u->getOpcode() == UO_AddrOf)
    e = u->getSubExpr()->IgnoreParens();
  else
    return nullptr;
  const auto* dr = dyn_cast<DeclRefExpr>(e);
  const auto* fd = dr != nullptr ? dyn_cast<FunctionDecl>(dr->getDecl()) : nullptr;
  if (fd == nullptr || (isa<CXXMethodDecl>(fd) && objectMember(cast<CXXMethodDecl>(fd)))) return nullptr;
  return fd;
}

// STN-223: parameter i of callee (its definition in this unit) is a
// function pointer parameter whose targets are known.
bool Checker::functionPointerParameterAt(const FunctionDecl& callee, unsigned i) const {
  const FunctionDecl* def = callee.getDefinition();
  if (def == nullptr || i >= def->getNumParams()) return false;
  const ParmVarDecl& p = *def->getParamDecl(i);
  return p.getType()->isFunctionPointerType() && localFunctionPointer(p) && pointerTargets(p).has_value();
}

// STN-234: target is given to an open function pointer parameter (`what`
// names it): Classify requires that it does not throw.
void Checker::noThrowCall(const FunctionDecl& target, const std::string& what) {
  if (effects_ == nullptr) return;
  std::string u = usrOf(target);
  if (u.empty()) return;
  effects_->noThrowCalls.push_back({u, 0, "gives '" + displayName(target) + "' to " + what, std::nullopt});
}

// STN-234: a call through an open function pointer parameter. Its target
// is a Stone function with only value parameters that does not throw: it
// reads its arguments and changes nothing the caller reaches, but it is
// code pork does not see, as a call through a port (STN-203).
Reason Checker::openPointerCall(const CallExpr& c, const VarDecl& p, bool effectHere) {
  for (const Expr* a : c.arguments()) {
    markRead(a);
    if (auto r = expr(a)) return r;
  }
  std::vector<Use> uses;
  for (const Expr* a : c.arguments()) uses.push_back({a, Mode::value});
  if (auto r = checkUses(uses, effectHere, "'" + p.getNameAsString() + "'", nullptr)) return r;
  if (!effectHere)
    return "side effect inside expression: call to '" + p.getNameAsString() +
           "' (a function pointer parameter, STN-234) reaches a port" + oneCallSuffix();
  return std::nullopt;
}

Reason Checker::callArgument(const CallParts& c, unsigned i) {
  const Expr* argument = c.args[i];
  cStringArgument(*c.callee, i, argument);
  // STN-79: a function name handed to a std function that calls it
  // before it returns (count_if(b, e, is_even)) is a lambda without
  // captures that calls the function: the function is a callee. A pointer
  // in a variable or parameter is an indirect call and stays rejected.
  const FunctionDecl* named = functionName(argument);
  // STN-190: std::async takes F&&, which binds a function lvalue without
  // decay; asyncCall has checked the form.
  const bool converts = inSystemHeader(*c.callee) && stdFunctionConversion(*c.callee) != nullptr;  // STN-199
  // STN-199: a std function that gets a std::function may call it (std::sort
  // as a comparator, std::for_each), and that call is not seen: neither its
  // dispatch nor, for a comparator, the order its targets give. Only
  // std::function's own members and the std functions that only move it on.
  // STN-201: one that calls it before it returns (`calls`) is a dispatching
  // call of it, and as a comparator every target shall be a strict weak
  // ordering (Classify).
  if (const ClassTemplateSpecializationDecl* fn =
          stdFunctionClass(argument->getType().getNonReferenceType()->getAsCXXRecordDecl());
      fn != nullptr && inSystemHeader(*c.callee) && stdFunctionClass(c.callee->getDeclContext()) == nullptr) {
    static const std::set<std::string> movesOn = {"std::move", "std::forward", "std::swap", "std::exchange",
                                                  "std::as_const"};
    std::string name = trustName(*c.callee);
    std::string shown = types_.typeName(argument->getType().getNonReferenceType());
    const CXXMethodDecl* op = stdFunctionCallOperator(*fn);
    if (!movesOn.contains(name)) {
      if (parallelAlgorithm(*c.callee))
        return "calls " + name + " with an execution policy and " + shown +
               ": only a lambda or the name of a function (STN-204)";
      if (callsNow(*c.callee) || op == nullptr)
        return "passes " + shown + " to '" + name +
               "', which may keep it or call it after it returns (STN-201)";
      std::string u = usrOf(*op);
      if (u.empty()) return "passes " + shown + " to '" + name + "' (no USR)";
      // STN-189: a predicate or an operation that shall not change the
      // elements: a target may, through a non-const reference parameter.
      if (types_.readsThrough(name) || types_.readsThrough(trustAlias(*c.callee)))
        for (const ParmVarDecl* p : op->parameters())
          if (p->getType()->isLValueReferenceType() && !p->getType().getNonReferenceType().isConstQualified())
            return "calls " + name + " with " + shown +
                   ", which may change the elements it is given (STN-189, [algorithms.requirements])";
      callees_.emplace("throws:std::bad_function_call",
                       Callee{"std::bad_function_call", "throws std::bad_function_call", true, ""});
      callees_.emplace(std::string(kDispatchPrefix) + u,
                       Callee{displayName(*op), "dispatch " + trustName(*op), true, ""});
      if (types_.ordersBy(name) || types_.ordersBy(trustAlias(*c.callee)))
        callees_.emplace(std::string(kCallableOrderPrefix) + u, Callee{shown, "strict weak order " + shown, true, ""});
    }
  }
  // STN-201: a conversion to a std::function with a comparator's signature:
  // what is wrong with the callable as a comparator, for the calls that
  // order by it.
  if (converts && effects_ != nullptr)
    if (const CXXMethodDecl* op = stdFunctionConversion(*c.callee); op != nullptr && comparatorSignature(*op))
      if (std::string u = usrOf(*op); !u.empty()) {
        std::string& bad = effects_->callableOrder[u];
        if (bad.empty()) {
          if (auto n = nonStrictComparator(argument))
            bad = *n + ", which is not a strict weak ordering (STN-177, [alg.sorting])";
          else if (auto w = writingComparator(argument))
            bad = *w + kWritingComparator;
        }
      }
  if (const auto* dr = dyn_cast<DeclRefExpr>(argument->IgnoreParens());
      named == nullptr && dr != nullptr && (trustName(*c.callee) == "std::async" || converts))
    if (const auto* fd = dyn_cast<FunctionDecl>(dr->getDecl());
        fd != nullptr && !(isa<CXXMethodDecl>(fd) && objectMember(cast<CXXMethodDecl>(fd))))
      named = fd;
  // STN-203: a local function pointer handed to a std function that calls
  // it before it returns: each of its targets is called there, and each is
  // a callee since the declaration (functionPointerLocal). Its signature
  // has only value types, so no call changes the elements (STN-189).
  const ParmVarDecl* open = inSystemHeader(*c.callee) ? nullptr : openParameterAt(*c.callee, i);  // STN-234
  auto openText = [&] {
    return (open->getName().empty() ? "parameter " + std::to_string(open->getFunctionScopeIndex() + 1)
                                    : "'" + open->getNameAsString() + "'") +
           " of '" + displayName(*c.callee) + "'";
  };
  if (const VarDecl* p = pointerValueOf(argument); p != nullptr && named == nullptr) {
    auto it = functionPointers_.find(p);
    // STN-234: an open parameter passed on: to another open parameter or
    // to a std function that calls it before it returns.
    if (openPointers_.contains(p)) {
      if (!inSystemHeader(*c.callee)) {
        if (open != nullptr) return std::nullopt;
        return "passes '" + p->getNameAsString() + "', whose targets are not known, to '" + displayName(*c.callee) +
               "', which assumes it knows them (STN-234)";
      }
    } else if (it == functionPointers_.end()) {
      return "'" + p->getNameAsString() + "' is not a function pointer of the STN-203 form";
    } else if (!inSystemHeader(*c.callee)) {
      if (functionPointerParameterAt(*c.callee, i)) return std::nullopt;  // STN-223
      // STN-234: each target is given to a parameter that requires a Stone
      // function that does not throw.
      if (open != nullptr) {
        for (const FunctionDecl* t : it->second) noThrowCall(*t, openText());
        return std::nullopt;
      }
      return std::string("function pointer as an argument of a user function");
    }
    if (auto r = callsNow(*c.callee)) return r;
    if (parallelAlgorithm(*c.callee))
      return "calls " + trustName(*c.callee) + " with an execution policy and the function pointer '" +
             p->getNameAsString() + "': only a lambda or the name of a function (STN-204)";
    return std::nullopt;
  }
  if (named != nullptr) {
    if (!inSystemHeader(*c.callee)) {
      // STN-223: to a function pointer parameter of a function defined in
      // the unit, whose targets this call gives; that function calls it.
      if (functionPointerParameterAt(*c.callee, i)) return recordCallee(*named);
      if (open != nullptr) {  // STN-234
        if (inSystemHeader(*named))
          return "gives '" + displayName(*named) + "', a function of the standard library, to " + openText() +
                 ", which requires a Stone function (STN-234)";
        noThrowCall(*named, openText());
        return recordCallee(*named);
      }
      return std::string("function name as an argument of a user function");
    }
    if (auto r = callsNow(*c.callee)) return r;
    // STN-204: the function runs in several threads at once.
    if (parallelAlgorithm(*c.callee)) {
      if (inSystemHeader(*named))
        return "calls " + trustName(*c.callee) + " with an execution policy and the std function '" +
               displayName(*named) + "' (STN-204)";
      if (auto r = parallelElements(c)) return r;
      if (std::string u = usrOf(*named); !u.empty())
        callees_.emplace(std::string(kParallelPrefix) + u,
                         Callee{"'" + named->getNameAsString() + "'", "parallel algorithm element function", true,
                                trustName(*c.callee)});
    }
    // the std function calls it with arguments Stone does not see.
    if (effects_ != nullptr)
      for (unsigned j = 0; j < named->getNumParams(); ++j)
        if (constCharPointer(named->getParamDecl(j)->getType()))
          effects_->cStringCalls.push_back({usrOf(*named), j,
                                            "'" + displayName(*named) + "' is called by '" + displayName(*c.callee) +
                                                "' with arguments Stone does not see",
                                            std::nullopt});
    return recordCallee(*named);
  }
  // STN-234: null, a lambda or any other pointer gives the parameter a
  // target pork does not know.
  if (open != nullptr)
    return "gives something other than the name of a function or a function pointer of the STN-203 form to " +
           openText() + " (STN-234)";
  // STN-199: a function object converted to std::function: a value type
  // (it borrows nothing) whose call operators are const and not templates;
  // they are callees here. Another std::function (of another signature)
  // would bring its own targets, and is rejected.
  if (converts) {
    QualType t = argument->getType().getNonReferenceType();
    const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
    if (rd != nullptr && !rd->isLambda()) {
      std::string shown = types_.typeName(t);
      if (stdFunctionClass(rd) != nullptr)
        return "converts " + shown + " to another std::function (STN-199)";
      if (auto w = types_.whyNotValue(t))
        return "converts " + shown + ", which is not a value type" + *w + ", to std::function (STN-199)";
      if (!borrowFree(t))
        return "converts " + shown + ", which may hold a reference, pointer or view, to std::function (STN-199)";
      bool any = false;
      for (const CXXMethodDecl* m : rd->getDefinition()->methods())
        if (m->getOverloadedOperator() == OO_Call) {
          if (!m->isConst() || m->isVolatile())
            return "converts " + shown + ", whose operator() is not const, to std::function (STN-199)";
          if (auto r = recordCallee(*m)) return r;
          any = true;
        }
      for (const Decl* d : rd->getDefinition()->decls())
        if (const auto* ft = dyn_cast<FunctionTemplateDecl>(d);
            ft != nullptr && ft->getTemplatedDecl()->getOverloadedOperator() == OO_Call)
          return "converts " + shown + ", whose operator() is a template, to std::function (STN-199)";
      if (!any) return "converts " + shown + " to std::function without an operator() of its own (STN-199)";
    }
  }
  // STN-170 del 1: en lokal utström till en std::ostream&-parameter i egen
  // kod; den anropade har antagandet `output std::ostream&`.
  if (i < c.callee->getNumParams() && isOutputStreamRef(c.callee->getParamDecl(i)->getType()) &&
      !inSystemHeader(*c.callee) && !localStream(argument).empty())
    return std::nullopt;
  // STN-170, STN-171: std::cout, std::cerr or std::clog for a
  // std::ostream& parameter, std::cin or a local input stream for a
  // std::istream& parameter of the program's own function; the caller
  // carries the standard stream's assumption.
  if (i < c.callee->getNumParams() && !inSystemHeader(*c.callee)) {
    QualType pt = c.callee->getParamDecl(i)->getType();
    std::string standard = standardStream(argument);
    if (isOutputStreamRef(pt) && (standard == "std::cout" || standard == "std::cerr" || standard == "std::clog")) {
      callees_.emplace("output:" + standard, Callee{standard, "output " + standard, true, ""});
      return std::nullopt;
    }
    if (isInputStreamRef(pt) && inputStream(argument) == "std::cin") {
      callees_.emplace("input:std::cin", Callee{"std::cin", "input std::cin", true, ""});
      return std::nullopt;
    }
    if (isInputStreamRef(pt) && !localInStream(argument).empty()) {
      markWrite(argument);  // the callee reads from it: its position moves
      return std::nullopt;
    }
  }
  const Expr* init = argument->IgnoreImplicit();
  const auto* list = dyn_cast<CXXStdInitializerListExpr>(init);
  const auto* empty = dyn_cast<CXXConstructExpr>(init);
  bool emptyBraces = empty != nullptr && empty->isListInitialization() && empty->getNumArgs() == 0;
  if ((list == nullptr && !emptyBraces) || i >= c.callee->getNumParams() ||
      !inSystemHeader(*c.callee))
    return expr(argument);
  const auto* parameter = dyn_cast_or_null<ClassTemplateSpecializationDecl>(
      c.callee->getParamDecl(i)->getType()->getAsCXXRecordDecl());
  if (parameter == nullptr ||
      parameter->getSpecializedTemplate()->getQualifiedNameAsString() != "std::initializer_list")
    return expr(argument);
  if (list == nullptr && inSystemHeader(*empty->getConstructor()) &&
      types_.context().hasSameUnqualifiedType(argument->getType(), c.callee->getParamDecl(i)->getType()))
    return std::nullopt;
  if (list == nullptr) return expr(argument);
  const Expr* backing = list->getSubExpr()->IgnoreImplicit();
  const auto* array = dyn_cast<InitListExpr>(backing);
  if (array == nullptr || !array->getType()->isConstantArrayType())
    return "unsupported initializer_list backing array";
  return args(array->inits());
}

// Ett anrop: callee registreras, objekt och argument granskas som rena
// uttryck, och för referensargument gäller
//  - ett T&-argument (som inte är en temporär) är en sidoeffekt: bara
//    tillåtet där effectHere är satt,
//  - det måste vara en väg (variabel/fält),
//  - det får inte överlappa ett annat referensargument eller tilldelningsmålet,
//  - det får inte ändra något som ett levande lån pekar in i.
// STN-69: en rå pekare är ett lån i Stone, så en ägande smartpekare får
// aldrig ta över den (eller lämna ifrån sig sin).
// STN-69: unique_ptr<T> från unique_ptr<U> med en annan T (en bas): T:s
// destruktor förstör sedan objektet, vilket bara är definierat när den är
// virtuell ([expr.delete]/3; pork_unique_ptr_review, check_base_owner).
Reason Checker::convertingOwner(const CXXRecordDecl& target, llvm::ArrayRef<const Expr*> args) {
  auto element = [](const CXXRecordDecl* rd) -> std::optional<QualType> {
    const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(rd);
    if (spec == nullptr || spec->getQualifiedNameAsString() != "std::unique_ptr" ||
        spec->getTemplateArgs().size() == 0 || spec->getTemplateArgs()[0].getKind() != TemplateArgument::Type)
      return std::nullopt;
    return spec->getTemplateArgs()[0].getAsType().getCanonicalType().getUnqualifiedType();
  };
  std::optional<QualType> to = element(&target);
  if (!to) return std::nullopt;
  for (const Expr* a : args) {
    if (a == nullptr) continue;
    std::optional<QualType> from = element(a->getType().getNonReferenceType()->getAsCXXRecordDecl());
    if (!from || *from == *to) continue;
    const CXXRecordDecl* base = (*to)->getAsCXXRecordDecl();
    const CXXDestructorDecl* dtor = base != nullptr && base->hasDefinition() ? base->getDestructor() : nullptr;
    if (dtor != nullptr && dtor->isVirtual()) continue;
    PrintingPolicy pp(target.getASTContext().getLangOpts());
    pp.SuppressTagKeyword = true;
    return "moves a std::unique_ptr<" + from->getAsString(pp) + "> into a std::unique_ptr<" + to->getAsString(pp) +
           ">, whose destructor is not virtual (deleting it is undefined)";
  }
  return std::nullopt;
}

// STN-90: `std::unique_ptr<T> t{o.release()}` och `t.reset(o.release())`
// lämnar över ägandet direkt, som en flytt: samma typ (pekare och
// deleter), och pekaren passerar ingen annanstans.
const CXXMemberCallExpr* Checker::handedOver(const CXXMethodDecl& md, const Expr* a) const {
  const auto* rc = dyn_cast<CXXMemberCallExpr>(a->IgnoreParenImpCasts());
  if (rc && types_.owning().releases(rc->getMethodDecl())) {
    const auto* dest = dyn_cast<ClassTemplateSpecializationDecl>(md.getParent());
    if (!dest || dest->getQualifiedNameAsString() != "std::unique_ptr" ||
        !releasedDefault(*dest)) return nullptr;
    const auto& arg = dest->getTemplateArgs()[0];
    // A scalar unique_ptr can still explicitly select default_delete<T[]>.
    const auto* del = dyn_cast<ClassTemplateSpecializationDecl>(
        dest->getTemplateArgs()[1].getAsType()->getAsCXXRecordDecl());
    if (!del || del->getTemplateArgs().size() != 1 || arg.getKind() != TemplateArgument::Type) return nullptr;
    const auto& deleted = del->getTemplateArgs()[0];
    const auto& ctx = md.getASTContext();
    if (deleted.getKind() != TemplateArgument::Type || !ctx.hasSameType(deleted.getAsType(), arg.getAsType()) ||
        !ctx.hasSameType(arg.getAsType(), rc->getType()->getPointeeType())) return nullptr;
    return rc;
  }
  if (rc == nullptr || rc->getMethodDecl() == nullptr || rc->getMethodDecl()->getNameAsString() != "release")
    return nullptr;
  const CXXRecordDecl* from = rc->getMethodDecl()->getParent();
  if (from->getQualifiedNameAsString() != "std::unique_ptr") return nullptr;
  ASTContext& ctx = md.getASTContext();
  if (ctx.hasSameType(ctx.getCanonicalTagType(from), ctx.getCanonicalTagType(md.getParent()))) return rc;
  // into a std::unique_ptr<B> or std::shared_ptr<B> (also from a
  // std::unique_ptr<D>): see releasedInto.
  const auto* target = dyn_cast<ClassTemplateSpecializationDecl>(md.getParent());
  if (target == nullptr || target->getTemplateArgs().size() == 0 ||
      target->getTemplateArgs()[0].getKind() != TemplateArgument::Type || !releasedDefault(*from))
    return nullptr;
  std::string cls = target->getQualifiedNameAsString();
  bool unique = cls == "std::unique_ptr" && releasedDefault(*target);
  bool shared = cls == "std::shared_ptr" || cls == "std::__shared_ptr";
  if (!unique && !shared) return nullptr;
  return releasedInto(*from, target->getTemplateArgs()[0].getAsType()) ? rc : nullptr;
}

// STN-90: the object a std::unique_ptr<D> with std::default_delete
// releases may be owned as a `to`: D itself, or a public unambiguous base
// B of D with a virtual destructor (deleting it as a B is defined, as for
// STN-90's moves between std::unique_ptr). An array only as itself.
bool Checker::releasedInto(const CXXRecordDecl& released, QualType to) {
  const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(&released);
  if (spec == nullptr || spec->getTemplateArgs().size() == 0 ||
      spec->getTemplateArgs()[0].getKind() != TemplateArgument::Type)
    return false;
  const ASTContext& ctx = released.getASTContext();
  QualType from = spec->getTemplateArgs()[0].getAsType().getCanonicalType().getUnqualifiedType();
  to = to.getCanonicalType().getUnqualifiedType();
  if (ctx.hasSameType(from, to)) return true;
  if (from->isArrayType() || to->isArrayType()) return false;
  const CXXRecordDecl* d = from->getAsCXXRecordDecl();
  const CXXRecordDecl* b = to->getAsCXXRecordDecl();
  if (d == nullptr || b == nullptr || !d->hasDefinition() || !b->hasDefinition()) return false;
  const CXXDestructorDecl* dtor = b->getDestructor();
  if (dtor == nullptr || !dtor->isVirtual()) return false;
  CXXBasePaths paths(/*FindAmbiguities=*/true, /*RecordPaths=*/true, /*DetectVirtual=*/false);
  if (!d->isDerivedFrom(b, paths)) return false;
  if (paths.isAmbiguous(ctx.getCanonicalTagType(b).getUnqualifiedType())) return false;
  for (const CXXBasePath& path : paths)
    for (const CXXBasePathElement& e : path)
      if (e.Base->getAccessSpecifier() != AS_public) return false;
  return true;
}

Reason Checker::ownershipTransfer(const CallParts& c) {
  const FunctionDecl& callee = *c.callee;
  const auto* md = dyn_cast<CXXMethodDecl>(&callee);
  if (types_.owning().releases(md) && !handedOver_.contains(c.call) &&
      !ownerConsumer(c.call, callee.getASTContext()))
    return "released ownership requires scalar delete or direct transfer to a matching unique_ptr";
  if (pork::library::projectDeclaration(callee)) return std::nullopt;
  if (md == nullptr || (md->getParent()->getQualifiedNameAsString() != "std::unique_ptr" &&
                        md->getParent()->getQualifiedNameAsString() != "std::shared_ptr" &&
                        md->getParent()->getQualifiedNameAsString() != "std::__shared_ptr"))
    return ownershipThroughStd(c);
  std::string cls = md->getParent()->getQualifiedNameAsString();
  if (cls != "std::unique_ptr" && cls != "std::shared_ptr" && cls != "std::__shared_ptr") return std::nullopt;
  return ownerOwnTransfer(c, md, cls);
}

// std code that builds a std::unique_ptr<T> or std::shared_ptr<T>
// inside its own templates from a T* argument (`v.emplace_back(&x)`,
// `o.emplace(&x)`, `std::pair<std::unique_ptr<T>, int>(&x, 1)`,
// `m.emplace(k, &x)`, `std::make_shared<std::unique_ptr<T>>(&x)`): a T*
// argument of a std call whose class, result or template arguments hold an
// owner of T takes ownership of a raw pointer as well.
Reason Checker::ownershipThroughStd(const CallParts& c) {
  const FunctionDecl& callee = *c.callee;
  if (variantConversion(callee)) return std::nullopt;
  const ASTContext& ctx = callee.getASTContext();
  std::set<std::string> owned;
  std::set<const CXXRecordDecl*> seen;
  if (const auto* md = dyn_cast<CXXMethodDecl>(&callee))
    collectOwnerTypes(ctx.getCanonicalTagType(md->getParent()), ctx, owned, seen, false);
  collectOwnerTypes(callee.getReturnType(), ctx, owned, seen, false);
  if (const TemplateArgumentList* ta = callee.getTemplateSpecializationArgs()) {
    std::vector<QualType> types;
    appendTypeArguments(ta->asArray(), types);  // a pack too
    for (QualType t : types) collectOwnerTypes(t, ctx, owned, seen, false);
  }
  if (owned.empty()) return std::nullopt;
  for (unsigned i = 0; i < c.args.size(); ++i) {
    const Expr* a = c.args[i];
    if (a == nullptr || keptAsPointer(callee, i)) continue;
    for (const OwnedPointee& p : ownedPointees(a->getType(), ctx, owned)) {
      if (p.direct) {
        const Expr* x = a->IgnoreParenImpCasts();
        if (isa<CXXNullPtrLiteralExpr, GNUNullExpr, CXXScalarValueInitExpr, ImplicitValueInitExpr>(x)) continue;
        if (a->isNullPointerConstant(const_cast<ASTContext&>(ctx), Expr::NPC_ValueDependentIsNotNull)) continue;
        // STN-90: `o.release()` of a std::unique_ptr<T> straight into
        // std code that makes the owner of T hands the object over.
        if (const auto* rc = dyn_cast<CXXMemberCallExpr>(x);
            rc != nullptr && rc->getMethodDecl() != nullptr && rc->getMethodDecl()->getNameAsString() == "release" &&
            isUniquePtrType(ctx.getCanonicalTagType(rc->getMethodDecl()->getParent())) &&
            releasedDefault(*rc->getMethodDecl()->getParent()) &&
            releasedInto(*rc->getMethodDecl()->getParent(), p.to)) {
          handedOver_.insert(rc);
          continue;
        }
      }
      return "takes ownership of a raw pointer (std code makes an owner of it)";
    }
  }
  return std::nullopt;
}

// The released owner deletes with std::default_delete (a std::unique_ptr<T>).
bool Checker::releasedDefault(const CXXRecordDecl& rd) {
  const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(&rd);
  if (spec == nullptr || spec->getTemplateArgs().size() < 2) return false;
  const TemplateArgument& d = spec->getTemplateArgs()[1];
  const CXXRecordDecl* del = d.getKind() == TemplateArgument::Type ? d.getAsType()->getAsCXXRecordDecl() : nullptr;
  return del != nullptr && del->getQualifiedNameAsString() == "std::default_delete";
}

Reason Checker::ownerOwnTransfer(const CallParts& c, const CXXMethodDecl* md, const std::string& cls) {
  const FunctionDecl& callee = *c.callee;
  if (md->getNameAsString() == "release") {
    if (c.call != nullptr && handedOver_.contains(stripNoOp(c.call))) return std::nullopt;
    return "releases ownership to a raw pointer";
  }
  if (cls == "std::unique_ptr" && (isa<CXXConstructorDecl>(md) || md->getOverloadedOperator() == OO_Equal))
    if (Reason r = convertingOwner(*md->getParent(), c.args)) return r;
  if (!isa<CXXConstructorDecl>(md) && md->getNameAsString() != "reset") return std::nullopt;
  for (const Expr* a : c.args) {
    if (a == nullptr || !a->getType()->isPointerType()) continue;
    const Expr* x = a->IgnoreParenImpCasts();
    if (const auto* d = dyn_cast<CXXDefaultArgExpr>(x)) x = d->getExpr()->IgnoreParenImpCasts();
    if (isa<CXXNullPtrLiteralExpr, GNUNullExpr, CXXScalarValueInitExpr, ImplicitValueInitExpr>(x)) continue;
    if (a->isNullPointerConstant(callee.getASTContext(), Expr::NPC_ValueDependentIsNotNull)) continue;
    if (cls == "std::unique_ptr" || cls == "std::shared_ptr" || cls == "std::__shared_ptr")
      if (const CXXMemberCallExpr* rc = handedOver(*md, a)) {
        handedOver_.insert(rc);
        continue;
      }
    return "takes ownership of a raw pointer";
  }
  return std::nullopt;
}

}  // namespace pork::localcheck
