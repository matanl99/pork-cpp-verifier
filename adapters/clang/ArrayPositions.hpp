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
// `c.data()` of a std::array<T, N> is a position as `a` is. Of a std::vector,
// std::basic_string or std::span only the start `c.data()` and the end
// `c.data() + c.size()` are known, so only the range and the loop take them.
// That c stays valid (no push_back while p is used) is the loan model's
// (p borrows c[*], as an iterator does).
//
// The pass only permits: it collects the decays of the arrays and the steps
// (`a + k`, `++p`) of these forms, and LocalCheck lets exactly those nodes
// through. Any other decay or arithmetic is rejected as before (STN-39).

#include "ArrayData.hpp"
#include "LibraryOrigin.hpp"
#include "PositionMode.hpp"

#include <clang/AST/ASTContext.h>
#include <clang/AST/Expr.h>
#include <clang/AST/ExprCXX.h>
#include <clang/AST/ParentMapContext.h>
#include <clang/AST/DynamicRecursiveASTVisitor.h>
#include <clang/AST/Stmt.h>
#include <clang/AST/StmtCXX.h>
#include <clang/Basic/SourceManager.h>

#include <cstdint>
#include <functional>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "Lookup.hpp"

namespace pork {

struct ArrayPositions {
  std::set<const clang::CastExpr*> decays;  // `a` as a pointer
  std::set<const clang::Expr*> steps;       // `a + k`, `++p`
  // `p != e` of a permitted loop: on its true branch p is no null pointer
  // (an empty container's start is its end), for the loan model.
  std::set<const clang::Expr*> loopConditions;
};

namespace array_positions {

using namespace clang;

// A name for the array an expression denotes, when it is a plain path to an
// array: a local or a parameter, its fields through `.`, fields of *this, and
// rows with a constant index (`m[1]`). Two expressions with the same name are
// the same array.
inline std::optional<std::string> pathKey(const Expr* e, ASTContext& ctx) {
  e = e->IgnoreParens();
  for (;;) {
    if (const auto* c = dyn_cast<ImplicitCastExpr>(e); c != nullptr && c->getCastKind() == CK_NoOp)
      e = c->getSubExpr()->IgnoreParens();  // `a` as `const int[3]` (std::cbegin)
    else if (const Expr* x = library::asConstOperand(e))
      e = x;  // std::as_const(a): the same array, const
    else
      break;
  }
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

// A position in an array, with the nodes that would be permitted. The
// same start has one position however it is written: `a`, `std::begin(a)`
// and `std::data(a)` of a built-in array (key "a"), `c.data()` and
// `std::data(c)` of a std::array or a container (key "c.data").
struct Position {
  std::string key;
  // The number of elements, when the type gives it (a built-in array, a
  // std::array). nullopt for a container whose size is known only at run
  // time (std::vector, std::basic_string, std::span): of those only the
  // start `c.data()` and the end `c.data() + c.size()` are positions, and
  // nothing is read through by position.
  std::optional<std::uint64_t> length;
  // With a run-time length: the end `c.data() + c.size()`, not the start.
  bool runTimeEnd = false;
  const Expr* array = nullptr;  // the array, or the object of data()
  // For an array that is a std::array base subobject of an object (`m` of
  // `struct M : std::array<int, 4>, std::array<int, 3>`): that object's key.
  // Two positions with this key and different keys are in two different
  // arrays of the same object. Empty otherwise.
  std::string whole;
  QualType element;
  // The element index with a known length: in [0, *length], the end at
  // *length. 0 when the length is not known.
  std::uint64_t at = 0;
  std::vector<const CastExpr*> decays;
  std::vector<const Expr*> steps;

  bool runTimeLength() const { return !length.has_value(); }
  bool atEnd() const { return length ? at == *length : runTimeEnd; }
  // The position names an element (it may be read through).
  bool readable() const { return length && at < *length; }
  // The order of positions in the same array: the index, or with a run-time
  // length 0 for the start and 1 for the end.
  std::uint64_t place() const { return length ? at : (runTimeEnd ? 1 : 0); }
};

inline std::optional<Position> arrayOf(const Expr* e, ASTContext& ctx) {
  const ConstantArrayType* t = ctx.getAsConstantArrayType(e->IgnoreParens()->getType());
  if (t == nullptr) return std::nullopt;
  auto key = pathKey(e, ctx);
  if (!key) return std::nullopt;
  Position p;
  p.key = *key;
  p.array = e;
  p.length = t->getSize().getZExtValue();
  p.element = t->getElementType().getCanonicalType().getUnqualifiedType();
  return p;
}

// `c.data()` on std::vector, std::basic_string, std::span or std::array: the
// object c.
inline const Expr* dataObject(const Expr* e, const char* method) {
  auto mc = library::noArgumentCall(e->IgnoreParens(), method);
  const CXXRecordDecl* rd = mc ? mc->method->getParent() : nullptr;
  if (rd == nullptr || !library::inStdNamespace(*rd)) return nullptr;
  std::string n = rd->getNameAsString();
  if (n != "vector" && n != "basic_string" && n != "span" && n != "array") return nullptr;
  return mc->object;
}

// STN-191 (data()): position 0 of c's elements.
inline std::optional<Position> dataStart(const Expr* e, ASTContext& ctx) {
  const Expr* obj = dataObject(e, "data");
  if (const auto* call = dyn_cast<CallExpr>(e->IgnoreParens()); call && call->getNumArgs() == 1) {
    if (const auto* f = call->getDirectCallee(); f && library::arrayData(*f)) {
      obj = call->getArg(0);
      if (ctx.getAsConstantArrayType(obj->getType())) return arrayOf(obj, ctx);
    }
  }
  if (obj == nullptr) return std::nullopt;
  auto key = pathKey(obj, ctx);
  if (!key) return std::nullopt;
  QualType r = e->IgnoreParens()->getType();
  if (!r->isPointerType()) return std::nullopt;
  Position p;
  p.key = *key + ".data";
  p.array = obj;
  p.element = r->getPointeeType().getCanonicalType().getUnqualifiedType();
  const auto* rd = obj->getType().getNonReferenceType()->getAsCXXRecordDecl();
  const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(rd);
  if (spec != nullptr && spec->getSpecializedTemplate()->getName() == "array" && spec->getTemplateArgs().size() >= 2 &&
      spec->getTemplateArgs()[1].getKind() == TemplateArgument::Integral) {
    p.length = spec->getTemplateArgs()[1].getAsIntegral().getZExtValue();
  }
  return p;
}

inline std::optional<std::int64_t> constant(const Expr* e, ASTContext& ctx) {
  Expr::EvalResult r;
  if (e->isValueDependent() || !e->getType()->isIntegerType() || !e->EvaluateAsInt(r, ctx)) return std::nullopt;
  const auto& value = r.Val.getInt();
  if (value.isNegative() ? !value.isSignedIntN(64) : value.getActiveBits() > 63) return std::nullopt;
  return value.getExtValue();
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
  if (auto d = dataStart(e, ctx)) return d;
  if (const auto* call = dyn_cast<CallExpr>(e); call != nullptr && call->getNumArgs() == 1) {
    const FunctionDecl* f = call->getDirectCallee();
    if (f == nullptr || !library::inStdNamespace(*f)) return std::nullopt;
    std::string name = f->getNameAsString();
    if (name != "begin" && name != "end" && name != "cbegin" && name != "cend") return std::nullopt;
    auto p = arrayOf(call->getArg(0), ctx);
    if (p && (name == "end" || name == "cend")) p->at = *p->length;
    return p;
  }
  if (const auto* b = dyn_cast<BinaryOperator>(e);
      b != nullptr && (b->getOpcode() == BO_Add || b->getOpcode() == BO_Sub)) {
    bool left = b->getLHS()->getType()->isPointerType();
    if (!left && b->getOpcode() == BO_Sub) return std::nullopt;
    auto p = position(left ? b->getLHS() : b->getRHS(), ctx);
    if (p && p->runTimeLength()) {
      // only `c.data() + c.size()`, the same c
      const Expr* size = dataObject(left ? b->getRHS() : b->getLHS(), "size");
      const Expr* other = left ? b->getRHS() : b->getLHS();
      if (const auto* ic = dyn_cast<ImplicitCastExpr>(other->IgnoreParens()); size == nullptr && ic != nullptr)
        size = dataObject(ic->getSubExpr(), "size");
      auto key = size != nullptr ? pathKey(size, ctx) : std::nullopt;
      if (b->getOpcode() != BO_Add || p->runTimeEnd || !key || *key + ".data" != p->key) return std::nullopt;
      p->runTimeEnd = true;
      p->steps.push_back(b);
      return p;
    }
    auto k = constant(left ? b->getRHS() : b->getLHS(), ctx);
    if (!p || !k) return std::nullopt;
    // Check distance before arithmetic, including subtraction of INT64_MIN.
    const bool backwards = (b->getOpcode() == BO_Sub) != (*k < 0);
    const auto distance = *k < 0 ? 0 - static_cast<std::uint64_t>(*k) : static_cast<std::uint64_t>(*k);
    if (distance > (backwards ? p->at : *p->length - p->at)) return std::nullopt;
    p->at = backwards ? p->at - distance : p->at + distance;
    p->steps.push_back(b);
    return p;
  }
  return std::nullopt;
}

// e is an array's decay, std::begin/std::end of it or arithmetic on one of
// those: a pointer into an array, whether or not a permitted form.
inline bool intoArray(const Expr* e, const ASTContext& ctx) {
  e = e->IgnoreParens();
  if (dataObject(e, "data") != nullptr) return true;
  while (const auto* c = dyn_cast<ImplicitCastExpr>(e)) {
    if (c->getCastKind() == CK_ArrayToPointerDecay) return ctx.getAsConstantArrayType(c->getSubExpr()->getType());
    e = c->getSubExpr()->IgnoreParens();
  }
  if (const auto* b = dyn_cast<BinaryOperator>(e); b != nullptr && b->isAdditiveOp())
    return intoArray(b->getLHS()->getType()->isPointerType() ? b->getLHS() : b->getRHS(), ctx);
  if (const auto* call = dyn_cast<CallExpr>(e); call != nullptr && call->getNumArgs() == 1) {
    const FunctionDecl* f = call->getDirectCallee();
    if (f && library::arrayData(*f)) return true;
    return f != nullptr && library::inStdNamespace(*f) && ctx.getAsConstantArrayType(call->getArg(0)->getType()) &&
           (hasName(f, "begin") || hasName(f, "end") || hasName(f, "cbegin") || hasName(f, "cend"));
  }
  return false;
}

inline const VarDecl* localRef(const Expr* e) {
  const auto* d = dyn_cast<DeclRefExpr>(e->IgnoreParenImpCasts());
  return d != nullptr ? dyn_cast<VarDecl>(d->getDecl()) : nullptr;
}

// p is used in the body only as `*p` or `p->m`.
class OnlyReadThrough : public DynamicRecursiveASTVisitor {
 public:
  OnlyReadThrough(const VarDecl* p, ASTContext& ctx) : p_(p), ctx_(ctx) { ShouldVisitImplicitCode = true; }
  bool ok = true;
  bool VisitDeclRefExpr(DeclRefExpr* d) override {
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

// A permitted loop: the pointer, its start and its end.
struct Loop {
  const VarDecl* pointer;
  Position start, end;
};

inline std::optional<Loop> permittedLoop(const ForStmt& f, ASTContext& ctx);
std::optional<Loop> intervalLoop(const ForStmt& f, ASTContext& ctx);

class Finder : public DynamicRecursiveASTVisitor {
 public:
  Finder(ASTContext& ctx, IsRange isRange) : ctx_(ctx), isRange_(std::move(isRange)) {}
  ArrayPositions out;

  bool VisitUnaryOperator(UnaryOperator* u) override {
    if (u->getOpcode() == UO_Deref) readThrough(u->getSubExpr());
    return true;
  }
  bool VisitMemberExpr(MemberExpr* m) override {
    if (m->isArrow()) readThrough(m->getBase());
    return true;
  }
  bool VisitCallExpr(CallExpr* call) override {
    const FunctionDecl* f = call->getDirectCallee();
    if (f == nullptr || !ctx_.getSourceManager().isInSystemHeader(f->getLocation())) return true;
    if (const auto* mc = dyn_cast<CXXMemberCallExpr>(call)) {
      stringCopy(*mc);
      return true;
    }
    if (!library::inStdNamespace(*f)) return true;
    std::vector<unsigned> pointers;
    for (unsigned i = 0; i < call->getNumArgs(); ++i)
      if (call->getArg(i)->getType()->isPointerType()) pointers.push_back(i);
    if (pointers.size() != 2 || pointers[1] != pointers[0] + 1 || !isRange_(*f, pointers[0], pointers[1]))
      return true;
    auto first = position(call->getArg(pointers[0]), ctx_);
    auto last = position(call->getArg(pointers[1]), ctx_);
    if (!first || !last || first->key != last->key || first->place() > last->place()) return true;
    commit(*first);
    commit(*last);
    return true;
  }
  // STN-243: `std::mdspan<T, std::extents<I, e...>> m(a)` with every extent
  // static: the elements it views, [a + k, a + k + e0 * e1 * ...), lie in
  // the array (checked here), of the element type T.
  bool VisitCXXConstructExpr(CXXConstructExpr* ce) override {
    const CXXConstructorDecl* ctor = ce->getConstructor();
    if (ctor == nullptr || ce->getNumArgs() != 1 || !ctx_.getSourceManager().isInSystemHeader(ctor->getLocation()))
      return true;
    const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(ctor->getParent());
    if (spec == nullptr || spec->getSpecializedTemplate()->getQualifiedNameAsString() != "std::mdspan" ||
        spec->getTemplateArgs().size() < 2 || spec->getTemplateArgs()[1].getKind() != TemplateArgument::Type)
      return true;
    const auto* ext = dyn_cast_or_null<ClassTemplateSpecializationDecl>(
        spec->getTemplateArgs()[1].getAsType()->getAsCXXRecordDecl());
    if (ext == nullptr || ext->getSpecializedTemplate()->getQualifiedNameAsString() != "std::extents" ||
        ext->getTemplateArgs().size() != 2 || ext->getTemplateArgs()[1].getKind() != TemplateArgument::Pack)
      return true;
    std::uint64_t count = 1;
    for (const TemplateArgument& e : ext->getTemplateArgs()[1].pack_elements()) {
      if (e.getKind() != TemplateArgument::Integral) return true;
      llvm::APSInt v = e.getAsIntegral();
      if (v.isSigned() ? v.isNegative() : false) return true;
      if (v.getActiveBits() > 32) return true;  // std::dynamic_extent, or too large
      count *= v.getZExtValue();
      if (count > (std::uint64_t{1} << 32)) return true;
    }
    auto first = position(ce->getArg(0), ctx_);
    if (!first || first->runTimeLength() || first->at > *first->length || count > *first->length - first->at) return true;
    QualType element = spec->getTemplateArgs()[0].getAsType().getCanonicalType().getUnqualifiedType();
    if (element != first->element) return true;
    commit(*first);
    return true;
  }
  bool VisitForStmt(ForStmt* f) override {
    auto loop = positionIntervals ? intervalLoop(*f, ctx_) : permittedLoop(*f, ctx_);
    if (!loop) return true;
    commit(loop->start);
    commit(loop->end);
    out.steps.insert(f->getInc());
    if (positionIntervals) out.steps.insert(f->getCond());
    out.loopConditions.insert(f->getCond());
    return true;
  }

 private:
  // `s.copy(a, k)` and `s.copy(a, k, pos)` of a std::basic_string or
  // std::basic_string_view ([string.copy], [string.view.ops]): it writes at
  // most k characters from a position of an array, so a constant k with
  // the position plus k at most N stays inside.
  void stringCopy(const CXXMemberCallExpr& mc) {
    const CXXMethodDecl* md = mc.getMethodDecl();
    const CXXRecordDecl* rd = md != nullptr ? md->getParent() : nullptr;
    if (rd == nullptr || !library::inStdNamespace(*rd) || md->getIdentifier() == nullptr || md->getName() != "copy" ||
        rd->getIdentifier() == nullptr ||
        (rd->getName() != "basic_string" && rd->getName() != "basic_string_view") || mc.getNumArgs() < 2)
      return;
    auto p = position(mc.getArg(0), ctx_);
    if (!p || p->runTimeLength() || p->element.getCanonicalType() != md->getParamDecl(0)->getType()->getPointeeType().getCanonicalType())
      return;
    Expr::EvalResult r;
    const Expr* count = mc.getArg(1);
    if (count->isValueDependent() || !count->EvaluateAsInt(r, ctx_) || r.Val.getInt().isNegative()) return;
    if (r.Val.getInt().getActiveBits() > 63 || p->at + r.Val.getInt().getZExtValue() > *p->length) return;
    commit(*p);
  }

  void readThrough(const Expr* e) {
    auto p = position(e, ctx_);
    if (p && p->readable()) commit(*p);
  }
  void commit(const Position& p) {
    out.decays.insert(p.decays.begin(), p.decays.end());
    out.steps.insert(p.steps.begin(), p.steps.end());
  }
  ASTContext& ctx_;
  IsRange isRange_;
};

// `for (T* p = s; p != e; ++p)`: s <= e positions of the same array, T the
// element type, and the body uses p only as `*p` or `p->m`.
inline std::optional<Loop> permittedLoop(const ForStmt& f, ASTContext& ctx) {
  const auto* ds = dyn_cast_or_null<DeclStmt>(f.getInit());
  if (ds == nullptr || !ds->isSingleDecl()) return std::nullopt;
  const auto* p = dyn_cast<VarDecl>(ds->getSingleDecl());
  if (p == nullptr || !p->getType()->isPointerType() || p->getInit() == nullptr) return std::nullopt;
  auto start = position(p->getInit(), ctx);
  if (!start || p->getType()->getPointeeType().getCanonicalType().getUnqualifiedType() != start->element)
    return std::nullopt;
  // p != end, or end != p
  const auto* cond = dyn_cast_or_null<BinaryOperator>(f.getCond());
  if (cond == nullptr || cond->getOpcode() != BO_NE) return std::nullopt;
  const Expr* other = localRef(cond->getLHS()) == p   ? cond->getRHS()
                      : localRef(cond->getRHS()) == p ? cond->getLHS()
                                                      : nullptr;
  if (other == nullptr) return std::nullopt;
  auto end = position(other, ctx);
  if (!end || end->key != start->key || start->place() > end->place()) return std::nullopt;
  // ++p or p++
  const auto* inc = dyn_cast_or_null<UnaryOperator>(f.getInc());
  if (inc == nullptr || inc->getOpcode() == UO_PreDec || inc->getOpcode() == UO_PostDec ||
      !inc->isIncrementDecrementOp() || localRef(inc->getSubExpr()) != p)
    return std::nullopt;
  OnlyReadThrough reads(p, ctx);
  reads.TraverseStmt(const_cast<Stmt*>(f.getBody()));
  if (!reads.ok) return std::nullopt;
  return Loop{p, std::move(*start), std::move(*end)};
}

}  // namespace array_positions

inline ArrayPositions arrayPositions(const clang::Stmt* body, clang::ASTContext& ctx,
                                     array_positions::IsRange isRange) {
  array_positions::Finder f(ctx, std::move(isRange));
  if (body != nullptr) f.TraverseStmt(const_cast<clang::Stmt*>(body));
  return std::move(f.out);
}

}  // namespace pork
