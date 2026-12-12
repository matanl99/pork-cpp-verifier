#pragma once

// STN-191: pointers into an owned array in the forms where Stone can see
// that they stay inside it. N is the length in the array's type.
//
//   - a constant position read through: `*(a + k)`, `(a + k)->m`,
//     `*(std::begin(a) + k)` with 0 <= k < N;
//   - one range of one array given to a std function: two pointer
//     arguments that summaries/std.txt names a range (interval(i,j), so not
//     `std::iter_swap(a, a + 4)`), positions first <= last <= N of the same
//     array, and no other pointer among the arguments (`std::sort(a, a + 4)`);
//   - the canonical loop `for (T* p = a; p != a + N; ++p)` (std::begin and
//     std::end too, start <= end <= N), in whose body p is only read
//     through (`*p`, `p->m`).
//
// The pass only permits: it collects the decays of the arrays and the steps
// (`a + k`, `++p`) of these forms, and LocalCheck lets exactly those nodes
// through. Any other decay or arithmetic is rejected as before (STN-39).

#include <clang/AST/ASTContext.h>
#include <clang/AST/Expr.h>
#include <clang/AST/ExprCXX.h>
#include <clang/AST/ParentMapContext.h>
#include <clang/AST/RecursiveASTVisitor.h>
#include <clang/AST/Stmt.h>
#include <clang/AST/StmtCXX.h>
#include <clang/Basic/SourceManager.h>

#include <cstdint>
#include <functional>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace pork {

struct ArrayPositions {
  std::set<const clang::CastExpr*> decays;  // `a` as a pointer
  std::set<const clang::Expr*> steps;       // `a + k`, `++p`
};

namespace array_positions {

using namespace clang;

// A name for the array an expression denotes, when it is a plain path to an
// array: a local or a parameter, its fields through `.`, fields of *this, and
// rows with a constant index (`m[1]`). Two expressions with the same name are
// the same array.
inline std::optional<std::string> pathKey(const Expr* e, ASTContext& ctx) {
  e = e->IgnoreParens();
  for (const auto* c = dyn_cast<ImplicitCastExpr>(e); c != nullptr && c->getCastKind() == CK_NoOp;
       c = dyn_cast<ImplicitCastExpr>(e))
    e = c->getSubExpr()->IgnoreParens();  // `a` as `const int[3]` (std::cbegin)
  if (const auto* d = dyn_cast<DeclRefExpr>(e)) {
    const auto* v = dyn_cast<VarDecl>(d->getDecl());
    if (v == nullptr || !v->hasLocalStorage()) return std::nullopt;
    return "v" + std::to_string(reinterpret_cast<std::uintptr_t>(v->getCanonicalDecl()));
  }
  if (const auto* m = dyn_cast<MemberExpr>(e)) {
    const auto* f = dyn_cast<FieldDecl>(m->getMemberDecl());
    if (f == nullptr) return std::nullopt;
    const Expr* base = m->getBase()->IgnoreParenImpCasts();
    std::string b;
    if (isa<CXXThisExpr>(base)) b = "this";
    else if (m->isArrow()) return std::nullopt;
    else if (auto k = pathKey(base, ctx)) b = *k;
    else return std::nullopt;
    return b + ".f" + std::to_string(reinterpret_cast<std::uintptr_t>(f->getCanonicalDecl()));
  }
  if (const auto* a = dyn_cast<ArraySubscriptExpr>(e)) {
    const auto* decay = dyn_cast<ImplicitCastExpr>(a->getBase()->IgnoreParens());
    if (decay == nullptr || decay->getCastKind() != CK_ArrayToPointerDecay) return std::nullopt;
    Expr::EvalResult r;
    if (a->getIdx()->isValueDependent() || !a->getIdx()->EvaluateAsInt(r, ctx)) return std::nullopt;
    auto k = pathKey(decay->getSubExpr(), ctx);
    if (!k) return std::nullopt;
    return *k + "[" + std::to_string(r.Val.getInt().getExtValue()) + "]";
  }
  return std::nullopt;
}

// A position in an array, with the nodes that would be permitted.
struct Position {
  std::string key;
  std::uint64_t n = 0;
  QualType element;
  std::uint64_t at = 0;
  std::vector<const CastExpr*> decays;
  std::vector<const Expr*> steps;
};

inline std::optional<Position> arrayOf(const Expr* e, ASTContext& ctx) {
  const ConstantArrayType* t = ctx.getAsConstantArrayType(e->IgnoreParens()->getType());
  if (t == nullptr) return std::nullopt;
  auto key = pathKey(e, ctx);
  if (!key) return std::nullopt;
  Position p;
  p.key = *key;
  p.n = t->getSize().getZExtValue();
  p.element = t->getElementType().getCanonicalType().getUnqualifiedType();
  return p;
}

inline std::optional<std::int64_t> constant(const Expr* e, ASTContext& ctx) {
  Expr::EvalResult r;
  if (e->isValueDependent() || !e->getType()->isIntegerType() || !e->EvaluateAsInt(r, ctx)) return std::nullopt;
  return r.Val.getInt().getExtValue();
}

// `a` (decayed), `std::begin(a)`, `std::end(a)`, and those plus or minus a
// constant, inside [0, N]. A conversion other than adding const ends it: a
// pointer to a base is no position (STN-167, [expr.add]/6).
inline std::optional<Position> position(const Expr* e, ASTContext& ctx) {
  e = e->IgnoreParens();
  while (const auto* c = dyn_cast<ImplicitCastExpr>(e)) {
    if (c->getCastKind() == CK_ArrayToPointerDecay) {
      auto p = arrayOf(c->getSubExpr(), ctx);
      if (p) p->decays.push_back(c);
      return p;
    }
    if (c->getCastKind() != CK_NoOp) return std::nullopt;
    e = c->getSubExpr()->IgnoreParens();
  }
  if (const auto* call = dyn_cast<CallExpr>(e); call != nullptr && call->getNumArgs() == 1) {
    const FunctionDecl* f = call->getDirectCallee();
    if (f == nullptr || !f->isInStdNamespace()) return std::nullopt;
    std::string name = f->getNameAsString();
    if (name != "begin" && name != "end" && name != "cbegin" && name != "cend") return std::nullopt;
    auto p = arrayOf(call->getArg(0), ctx);
    if (p && (name == "end" || name == "cend")) p->at = p->n;
    return p;
  }
  if (const auto* b = dyn_cast<BinaryOperator>(e);
      b != nullptr && (b->getOpcode() == BO_Add || b->getOpcode() == BO_Sub)) {
    bool left = b->getLHS()->getType()->isPointerType();
    if (!left && b->getOpcode() == BO_Sub) return std::nullopt;
    auto p = position(left ? b->getLHS() : b->getRHS(), ctx);
    auto k = constant(left ? b->getRHS() : b->getLHS(), ctx);
    if (!p || !k) return std::nullopt;
    std::int64_t at = static_cast<std::int64_t>(p->at) + (b->getOpcode() == BO_Add ? *k : -*k);
    if (at < 0 || at > static_cast<std::int64_t>(p->n)) return std::nullopt;
    p->at = static_cast<std::uint64_t>(at);
    p->steps.push_back(b);
    return p;
  }
  return std::nullopt;
}

// e is an array's decay, std::begin/std::end of it or arithmetic on one of
// those: a pointer into an array, whether or not a permitted form.
inline bool intoArray(const Expr* e, const ASTContext& ctx) {
  e = e->IgnoreParens();
  while (const auto* c = dyn_cast<ImplicitCastExpr>(e)) {
    if (c->getCastKind() == CK_ArrayToPointerDecay) return ctx.getAsConstantArrayType(c->getSubExpr()->getType());
    e = c->getSubExpr()->IgnoreParens();
  }
  if (const auto* b = dyn_cast<BinaryOperator>(e); b != nullptr && b->isAdditiveOp())
    return intoArray(b->getLHS()->getType()->isPointerType() ? b->getLHS() : b->getRHS(), ctx);
  if (const auto* call = dyn_cast<CallExpr>(e); call != nullptr && call->getNumArgs() == 1) {
    const FunctionDecl* f = call->getDirectCallee();
    return f != nullptr && f->isInStdNamespace() && ctx.getAsConstantArrayType(call->getArg(0)->getType()) &&
           (f->getName() == "begin" || f->getName() == "end" || f->getName() == "cbegin" || f->getName() == "cend");
  }
  return false;
}

inline const VarDecl* localRef(const Expr* e) {
  const auto* d = dyn_cast<DeclRefExpr>(e->IgnoreParenImpCasts());
  return d != nullptr ? dyn_cast<VarDecl>(d->getDecl()) : nullptr;
}

// p is used in the body only as `*p` or `p->m`.
class OnlyReadThrough : public RecursiveASTVisitor<OnlyReadThrough> {
 public:
  OnlyReadThrough(const VarDecl* p, ASTContext& ctx) : p_(p), ctx_(ctx) {}
  bool ok = true;
  bool shouldVisitImplicitCode() const { return true; }
  bool VisitDeclRefExpr(DeclRefExpr* d) {
    if (d->getDecl() != p_) return true;
    const Stmt* at = d;
    DynTypedNodeList ps = ctx_.getParents(*at);
    while (!ps.empty()) {  // through parentheses and the read
      const auto* x = ps[0].get<Expr>();
      if (x == nullptr) break;
      if (isa<ParenExpr>(x) ||
          (isa<ImplicitCastExpr>(x) && cast<ImplicitCastExpr>(x)->getCastKind() == CK_LValueToRValue)) {
        at = x;
        ps = ctx_.getParents(*x);
        continue;
      }
      if (const auto* u = dyn_cast<UnaryOperator>(x); u != nullptr && u->getOpcode() == UO_Deref && at != d)
        return true;
      if (const auto* m = dyn_cast<MemberExpr>(x); m != nullptr && m->isArrow() && at != d) return true;
      break;
    }
    ok = false;
    return false;
  }

 private:
  const VarDecl* p_;
  ASTContext& ctx_;
};

// Are arguments i and j of a std function a range [first, last)?
using IsRange = std::function<bool(const FunctionDecl&, unsigned, unsigned)>;

class Finder : public RecursiveASTVisitor<Finder> {
 public:
  Finder(ASTContext& ctx, IsRange isRange) : ctx_(ctx), isRange_(std::move(isRange)) {}
  ArrayPositions out;

  bool VisitUnaryOperator(UnaryOperator* u) {
    if (u->getOpcode() == UO_Deref) readThrough(u->getSubExpr());
    return true;
  }
  bool VisitMemberExpr(MemberExpr* m) {
    if (m->isArrow()) readThrough(m->getBase());
    return true;
  }
  bool VisitCallExpr(CallExpr* call) {
    const FunctionDecl* f = call->getDirectCallee();
    if (f == nullptr || !f->isInStdNamespace() || !ctx_.getSourceManager().isInSystemHeader(f->getLocation()))
      return true;
    std::vector<unsigned> pointers;
    for (unsigned i = 0; i < call->getNumArgs(); ++i)
      if (call->getArg(i)->getType()->isPointerType()) pointers.push_back(i);
    if (pointers.size() != 2 || pointers[1] != pointers[0] + 1 || !isRange_(*f, pointers[0], pointers[1]))
      return true;
    auto first = position(call->getArg(pointers[0]), ctx_);
    auto last = position(call->getArg(pointers[1]), ctx_);
    if (!first || !last || first->key != last->key || first->at > last->at) return true;
    commit(*first);
    commit(*last);
    return true;
  }
  bool VisitForStmt(ForStmt* f) {
    const auto* ds = dyn_cast_or_null<DeclStmt>(f->getInit());
    if (ds == nullptr || !ds->isSingleDecl()) return true;
    const auto* p = dyn_cast<VarDecl>(ds->getSingleDecl());
    if (p == nullptr || !p->getType()->isPointerType() || p->getInit() == nullptr) return true;
    auto start = position(p->getInit(), ctx_);
    if (!start ||
        p->getType()->getPointeeType().getCanonicalType().getUnqualifiedType() != start->element)
      return true;
    // p != end, or end != p
    const auto* cond = dyn_cast_or_null<BinaryOperator>(f->getCond());
    if (cond == nullptr || cond->getOpcode() != BO_NE) return true;
    const Expr* other = localRef(cond->getLHS()) == p   ? cond->getRHS()
                        : localRef(cond->getRHS()) == p ? cond->getLHS()
                                                        : nullptr;
    if (other == nullptr) return true;
    auto end = position(other, ctx_);
    if (!end || end->key != start->key || start->at > end->at) return true;
    // ++p or p++
    const auto* inc = dyn_cast_or_null<UnaryOperator>(f->getInc());
    if (inc == nullptr || inc->getOpcode() == UO_PreDec || inc->getOpcode() == UO_PostDec ||
        !inc->isIncrementDecrementOp() || localRef(inc->getSubExpr()) != p)
      return true;
    OnlyReadThrough reads(p, ctx_);
    reads.TraverseStmt(f->getBody());
    if (!reads.ok) return true;
    commit(*start);
    commit(*end);
    out.steps.insert(inc);
    return true;
  }

 private:
  void readThrough(const Expr* e) {
    auto p = position(e, ctx_);
    if (p && p->at < p->n) commit(*p);
  }
  void commit(const Position& p) {
    out.decays.insert(p.decays.begin(), p.decays.end());
    out.steps.insert(p.steps.begin(), p.steps.end());
  }
  ASTContext& ctx_;
  IsRange isRange_;
};

}  // namespace array_positions

inline ArrayPositions arrayPositions(const clang::Stmt* body, clang::ASTContext& ctx,
                                     array_positions::IsRange isRange) {
  array_positions::Finder f(ctx, std::move(isRange));
  if (body != nullptr) f.TraverseStmt(const_cast<clang::Stmt*>(body));
  return std::move(f.out);
}

}  // namespace pork
