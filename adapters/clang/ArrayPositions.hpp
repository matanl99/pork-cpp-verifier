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
//     or three, first <= middle <= last of one array, that std.txt names
//     the ranges (i,j), (j,k), (i,k) (`std::partial_sort(a, a + 2, a + 4)`);
//     std::next(p, k) / std::prev(p, k) with a constant k are p + k, p - k;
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

// A std::array<T, N> specialisation with N in its arguments, else null.
inline const ClassTemplateSpecializationDecl* stdArrayClass(const CXXRecordDecl* rd) {
  const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(rd);
  if (spec == nullptr || !library::inStdNamespace(*spec) || spec->getSpecializedTemplate()->getName() != "array" ||
      spec->getTemplateArgs().size() < 2 || spec->getTemplateArgs()[1].getKind() != TemplateArgument::Integral)
    return nullptr;
  return spec;
}

// N of a std::array<T, N>, else none.
inline std::optional<std::uint64_t> stdArrayLength(const CXXRecordDecl* rd) {
  const auto* spec = stdArrayClass(rd);
  if (spec == nullptr) return std::nullopt;
  return spec->getTemplateArgs()[1].getAsIntegral().getZExtValue();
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
  p.length = stdArrayLength(obj->getType().getNonReferenceType()->getAsCXXRecordDecl());
  return p;
}

inline std::optional<std::int64_t> constant(const Expr* e, ASTContext& ctx) {
  Expr::EvalResult r;
  if (e->isValueDependent() || !e->getType()->isIntegerType() || !e->EvaluateAsInt(r, ctx)) return std::nullopt;
  const auto& value = r.Val.getInt();
  if (value.isNegative() ? !value.isSignedIntN(64) : value.getActiveBits() > 63) return std::nullopt;
  return value.getExtValue();
}

// --- std::array: one model of its positions --------------------------------
// Every spelling of a position in a std::array<T, N> (N in the type) is
// computed here, once: the range check (STN-191), the null rule of the loan
// model (STN-89) and dataStart take their facts from these functions.

// The std::array whose member `member` a call on an object of class rd
// runs: rd itself, or its one std::array base, reached through single
// non-virtual bases none of which declares a member of that name (one that
// does hides the std::array's). Else null. `path` gets the bases passed,
// from rd towards the std::array.
inline const ClassTemplateSpecializationDecl* stdArrayOwning(const CXXRecordDecl* rd, llvm::StringRef member,
                                                            std::vector<std::string>& path) {
  while (rd != nullptr && rd->hasDefinition()) {  // single bases, to the end of the chain
    rd = rd->getDefinition();
    if (const auto* spec = stdArrayClass(rd)) return spec;
    if (!rd->lookup(DeclarationName(&rd->getASTContext().Idents.get(member))).empty()) return nullptr;
    if (rd->getNumBases() != 1 || rd->getNumVBases() != 0) return nullptr;
    QualType base = rd->bases_begin()->getType();
    path.push_back(base.getCanonicalType().getAsString());
    rd = base->getAsCXXRecordDecl();
  }
  return nullptr;
}

// The object under the conversions to a base class around it (`m` in the
// object `(const A3&)m` of `m.A3::begin()`), and the bases converted to,
// from the object's class towards the last base. NoOp casts are passed.
inline const Expr* baseConversions(const Expr* e, std::vector<std::string>& path) {
  for (;;) {
    e = e->IgnoreParens();
    const auto* c = dyn_cast<ImplicitCastExpr>(e);
    if (c == nullptr) return e;
    if (c->getCastKind() == CK_DerivedToBase || c->getCastKind() == CK_UncheckedDerivedToBase) {
      std::vector<std::string> here;
      for (const CXXBaseSpecifier* b : c->path()) here.push_back(b->getType().getCanonicalType().getAsString());
      path.insert(path.begin(), here.begin(), here.end());  // an outer cast converts after the inner ones
    } else if (c->getCastKind() != CK_NoOp && c->getCastKind() != CK_LValueToRValue) {
      return e;
    }
    e = c->getSubExpr();
  }
}

// The operand whose address `e` takes: `&x`, std::addressof(x) and
// __builtin_addressof(x) alike (one rule, every spelling); else none.
inline const Expr* addressOperand(const Expr* e) {
  if (const auto* u = dyn_cast<UnaryOperator>(e); u != nullptr && u->getOpcode() == UO_AddrOf)
    return u->getSubExpr()->IgnoreParens();
  if (const auto* call = dyn_cast<CallExpr>(e); call != nullptr && call->getNumArgs() == 1) {
    if (call->getBuiltinCallee() == Builtin::BI__builtin_addressof) return call->getArg(0)->IgnoreParens();
    if (const FunctionDecl* f = call->getDirectCallee();
        f != nullptr && library::inStdNamespace(*f) && f->getIdentifier() != nullptr && f->getName() == "addressof")
      return call->getArg(0)->IgnoreParens();
  }
  return nullptr;
}

// A place in a std::array<T, N>, before it is named: the object (under its
// conversions to a base), the std::array, the bases from the object's class
// to it, and the element index in [0, N] (N for the end).
struct StdArrayPlace {
  const Expr* object = nullptr;
  const ClassTemplateSpecializationDecl* spec = nullptr;
  std::vector<std::string> bases;
  std::uint64_t length = 0;
  std::uint64_t at = 0;
  bool member = false;  // a member call `a.begin()`, `a.end()` (no free function, no address)
  bool end() const { return at == length; }
};

// `a.begin()`, `a.cbegin()` (0), `a.end()`, `a.cend()` (N) and `a.data()` (0)
// as a member of the std::array that runs it (the class of the method, so a
// class derived from it too), with a pointer result.
inline std::optional<StdArrayPlace> stdArrayMemberPlace(const Expr* e) {
  const auto* mc = dyn_cast_or_null<CXXMemberCallExpr>(e != nullptr ? e->IgnoreParenImpCasts() : nullptr);
  const CXXMethodDecl* md = mc != nullptr ? mc->getMethodDecl() : nullptr;
  if (md == nullptr || mc->getNumArgs() != 0 || md->getIdentifier() == nullptr || !mc->getType()->isPointerType())
    return std::nullopt;
  llvm::StringRef name = md->getName();
  if (name != "begin" && name != "cbegin" && name != "end" && name != "cend" && name != "data") return std::nullopt;
  StdArrayPlace p;
  p.spec = stdArrayClass(md->getParent());  // the class whose member runs
  if (p.spec == nullptr) return std::nullopt;
  p.object = baseConversions(mc->getImplicitObjectArgument(), p.bases);
  p.length = p.spec->getTemplateArgs()[1].getAsIntegral().getZExtValue();
  p.at = name == "end" || name == "cend" ? p.length : 0;
  p.member = true;
  return p;
}

// Every spelling of a place in a std::array<T, N>: the members above,
// std::begin/std::end/std::cbegin/std::cend and std::data of it (also of
// an object of a class derived from std::array that runs the std::array's
// own member: `struct D : std::array<int, 4> {}`, `std::end(d)`), and
// `&a[k]`, `&a.at(k)` and `&std::get<k>(a)` with a constant k < N (k). Only
// a place: whether such a pointer may be stepped or read is the array
// model's, and the null rule's.
inline std::optional<StdArrayPlace> stdArrayPlace(const Expr* e, ASTContext& ctx) {
  StdArrayPlace p;
  bool indexed = false;
  // `&a[k]` (also std::addressof) through std::array::operator[] with a
  // constant 0 <= k < N: element k ([array.overview]: a contiguous
  // container, a[k] is *(a.begin() + k)). `&a.at(k)` ([sequence.reqmts]:
  // *(a.begin() + k), or a throw when k >= N) and `&std::get<k>(a)`
  // ([array.tuple]): element k, as `&a[k]`.
  if (const Expr* operand = addressOperand(e)) {
    operand = operand->IgnoreParens();
    if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(operand);
        oc != nullptr && oc->getOperator() == OO_Subscript && oc->getNumArgs() == 2)
      if (const auto* md = dyn_cast_or_null<CXXMethodDecl>(oc->getDirectCallee()))
        if (auto k = constant(oc->getArg(1), ctx); k && *k >= 0) {
          p.object = baseConversions(oc->getArg(0), p.bases);
          p.spec = stdArrayClass(md->getParent());
          p.at = static_cast<std::uint64_t>(*k);
          indexed = true;
        }
    if (const auto* mc = dyn_cast<CXXMemberCallExpr>(operand); !indexed && mc != nullptr && mc->getNumArgs() == 1)
      if (const CXXMethodDecl* md = mc->getMethodDecl();
          md != nullptr && md->getIdentifier() != nullptr && md->getName() == "at")
        if (auto k = constant(mc->getArg(0), ctx); k && *k >= 0) {
          p.object = baseConversions(mc->getImplicitObjectArgument(), p.bases);
          p.spec = stdArrayClass(md->getParent());
          p.at = static_cast<std::uint64_t>(*k);
          indexed = true;
        }
    if (const auto* c = dyn_cast<CallExpr>(operand);
        !indexed && c != nullptr && !isa<CXXMemberCallExpr, CXXOperatorCallExpr>(c) && c->getNumArgs() == 1)
      if (const FunctionDecl* f = c->getDirectCallee(); f != nullptr && library::inStdNamespace(*f) &&
                                                         f->getIdentifier() != nullptr && f->getName() == "get")
        if (const TemplateArgumentList* targs = f->getTemplateSpecializationArgs();
            targs != nullptr && targs->size() >= 1 && targs->get(0).getKind() == TemplateArgument::Integral &&
            f->getNumParams() == 1)
          if (const auto* spec = stdArrayClass(f->getParamDecl(0)->getType().getNonReferenceType()->getAsCXXRecordDecl())) {
            p.object = baseConversions(c->getArg(0), p.bases);
            p.spec = spec;
            p.at = targs->get(0).getAsIntegral().getZExtValue();
            indexed = true;
          }
    if (!indexed) return std::nullopt;
    if (p.spec == nullptr || !e->getType()->isPointerType()) return std::nullopt;
    p.length = p.spec->getTemplateArgs()[1].getAsIntegral().getZExtValue();
    if (p.at >= p.length) return std::nullopt;
    return p;
  }
  if (isa<CXXMemberCallExpr>(e)) return stdArrayMemberPlace(e);
  // std::ranges::begin(a), end, cbegin and cend run a.begin() and a.end()
  // ([range.access]).
  if (auto r = library::rangesAccess(e); r && e->getType()->isPointerType()) {
    llvm::StringRef member = r->name == "end" || r->name == "cend" ? "end" : "begin";
    p.object = r->range;
    p.spec = stdArrayOwning(p.object->IgnoreParenImpCasts()->getType().getNonReferenceType()->getAsCXXRecordDecl(),
                            member, p.bases);
    if (p.spec == nullptr) return std::nullopt;
    p.length = p.spec->getTemplateArgs()[1].getAsIntegral().getZExtValue();
    p.at = member == "end" ? p.length : 0;
    return p;
  }
  const auto* c = dyn_cast<CallExpr>(e);
  if (c == nullptr || isa<CXXOperatorCallExpr>(c) || c->getNumArgs() != 1 || !e->getType()->isPointerType())
    return std::nullopt;
  const FunctionDecl* f = c->getDirectCallee();
  if (f == nullptr || !library::inStdNamespace(*f) || f->getIdentifier() == nullptr) return std::nullopt;
  llvm::StringRef name = f->getName();
  if (name != "begin" && name != "cbegin" && name != "end" && name != "cend" && name != "data") return std::nullopt;
  // [iterator.range]: std::begin(c) runs c.begin(), std::cbegin(c) runs
  // std::begin(c); end and cend likewise; std::data(c) runs c.data().
  llvm::StringRef member = name == "end" || name == "cend" ? "end" : name == "data" ? "data" : "begin";
  p.object = c->getArg(0);
  p.spec = stdArrayOwning(p.object->IgnoreParenImpCasts()->getType().getNonReferenceType()->getAsCXXRecordDecl(),
                          member, p.bases);
  if (p.spec == nullptr) return std::nullopt;
  p.length = p.spec->getTemplateArgs()[1].getAsIntegral().getZExtValue();
  p.at = member == "end" ? p.length : 0;
  return p;
}

// The position of a place above, for the range check: all spellings of one
// std::array have one key, `<a>.data`; a std::array base subobject is an
// array of its own, keyed by the bases to it, `<a>.base(<bases>).data` (two
// std::array bases of one object are two arrays).
inline std::optional<Position> stdArrayPosition(const Expr* e, ASTContext& ctx) {
  auto place = stdArrayPlace(e, ctx);
  if (!place) return std::nullopt;
  const Expr* object = place->object->IgnoreParenImpCasts();
  auto key = pathKey(object, ctx);
  if (!key) return std::nullopt;
  Position p;
  std::string bases;
  for (const std::string& b : place->bases) bases += "." + b;
  p.key = place->bases.empty() ? *key + ".data" : *key + ".base(" + bases + ").data";
  if (!place->bases.empty()) p.whole = *key;
  p.array = object;
  p.element = e->getType()->getPointeeType().getCanonicalType().getUnqualifiedType();
  p.length = place->length;
  p.at = place->at;
  return p;
}

// STN-39: the constant position an expression gives in a std::array<T, N>:
// a position stdArrayPosition knows, stepped by constants with + or -, or
// with std::next and std::prev (also the std::ranges objects; 1 without a
// count, [iterator.operations], [range.iter.op.next]). Unlike position(), a
// step outside [0, N] is kept, so that it can be rejected ([expr.add]/4).
struct ConstantPlace {
  std::int64_t at;
  std::uint64_t length;
};

inline std::optional<ConstantPlace> stdArrayConstantPlace(const Expr* e, ASTContext& ctx) {
  constexpr std::int64_t limit = std::int64_t{1} << 40;
  e = e->IgnoreParenImpCasts();
  if (auto p = stdArrayPosition(e, ctx); p && p->length) return ConstantPlace{static_cast<std::int64_t>(p->at), *p->length};
  const Expr* from = nullptr;
  std::optional<std::int64_t> k;
  bool back = false;
  if (const auto* b = dyn_cast<BinaryOperator>(e); b != nullptr && b->isAdditiveOp() && b->getType()->isPointerType()) {
    const bool left = b->getLHS()->getType()->isPointerType();
    if (!left && b->getOpcode() == BO_Sub) return std::nullopt;
    from = left ? b->getLHS() : b->getRHS();
    k = constant(left ? b->getRHS() : b->getLHS(), ctx);
    back = b->getOpcode() == BO_Sub;
  } else if (auto step = library::iteratorStep(e); step && e->getType()->isPointerType()) {
    from = step->base;
    k = step->count != nullptr ? constant(step->count, ctx) : std::optional<std::int64_t>{1};
    back = !step->next;
  }
  if (from == nullptr || !k || *k < -limit || *k > limit) return std::nullopt;
  auto p = stdArrayConstantPlace(from, ctx);
  if (!p || p->at < -limit || p->at > limit) return std::nullopt;
  p->at = back ? p->at - *k : p->at + *k;
  return p;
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
  // std::ranges::begin(a) and end(a) of an array are a and a + N
  // ([range.access.begin], [range.access.end]), as std::begin and std::end.
  if (auto r = library::rangesAccess(e)) {
    auto p = arrayOf(r->range, ctx);
    if (p && (r->name == "end" || r->name == "cend")) p->at = *p->length;
    return p;
  }
  // STN-191: std::next(p, k) and std::prev(p, k), also the std::ranges
  // function objects, with a constant k (1 without it): p + k and p - k
  // ([iterator.operations], [range.iter.ops]).
  if (const auto* call = dyn_cast<CallExpr>(e); call != nullptr && call->getDirectCallee() != nullptr) {
    const FunctionDecl* f = call->getDirectCallee();
    const auto* md = dyn_cast<CXXMethodDecl>(f);
    const bool object = isa<CXXOperatorCallExpr>(call) && md != nullptr && !md->isStatic();
    std::string name;
    if (object && library::systemDeclaration(*md) &&
        md->getParent()->getQualifiedNameAsString().starts_with("std::ranges::")) {
      llvm::StringRef n = md->getParent()->getName();
      if (n.consume_front("__") && n.consume_back("_fn")) name = n.str();
    } else if (md == nullptr && library::inStdNamespace(*f) && f->getIdentifier() != nullptr) {
      name = f->getName().str();
    }
    if (name == "next" || name == "prev") {
      std::vector<const Expr*> given;
      for (unsigned i = object ? 1 : 0; i < call->getNumArgs(); ++i)
        if (!isa<CXXDefaultArgExpr>(call->getArg(i))) given.push_back(call->getArg(i));
      if (given.empty() || given.size() > 2 || !given[0]->getType()->isPointerType()) return std::nullopt;
      std::optional<std::int64_t> k = given.size() == 2 ? constant(given[1], ctx) : std::optional<std::int64_t>(1);
      auto p = position(given[0], ctx);
      if (!p || !k || p->runTimeLength()) return std::nullopt;
      const bool backwards = (name == "prev") != (*k < 0);
      const auto distance = *k < 0 ? 0 - static_cast<std::uint64_t>(*k) : static_cast<std::uint64_t>(*k);
      if (distance > (backwards ? p->at : *p->length - p->at)) return std::nullopt;
      p->at = backwards ? p->at - distance : p->at + distance;
      return p;
    }
  }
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
  if (auto r = library::rangesAccess(e)) return ctx.getAsConstantArrayType(r->range->getType()) != nullptr;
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
    if (f == nullptr || pork::library::projectDeclaration(*f)) return true;
    if (const auto* mc = dyn_cast<CXXMemberCallExpr>(call)) {
      stringCopy(*mc);
      return true;
    }
    // A std::ranges algorithm is a call operator of a function object in
    // std::ranges (a niebloid), not a function in namespace std. Only a
    // call whose result is discarded (`std::ranges::sort(a, a + 4);`): the
    // position it returns may be the end, and nothing reads it then.
    // A result that is no position (a bool, or only the `found` of an
    // in_found_result) counts as one discarded.
    const auto* niebloid = isa<CXXOperatorCallExpr>(call) ? dyn_cast<CXXMethodDecl>(f) : nullptr;
    if (!library::inStdNamespace(*f) &&
        (niebloid == nullptr || !library::systemDeclaration(*niebloid) ||
         !niebloid->getParent()->getQualifiedNameAsString().starts_with("std::ranges::") ||
         !(discarded(*call) || noPosition(*call))))
      return true;
    // The range: the two object pointers. A function pointer (a
    // comparator `less_int`) points into no array, and the rules of what
    // it calls are its own (STN-177), but only in a call whose result is
    // discarded (`std::sort(a, a + 4, less_int);`): std::find_if(a, a + 4,
    // f) returns a position that may be the end.
    const bool unused = discarded(*call) || noPosition(*call);
    std::vector<unsigned> pointers;
    for (unsigned i = 0; i < call->getNumArgs(); ++i)
      if (call->getArg(i)->getType()->isPointerType() &&
          !(unused && call->getArg(i)->getType()->isFunctionPointerType()))
        pointers.push_back(i);
    if (!niebloid && call->getNumArgs() == 3 && !pointers.empty() && pointers.front() == 0 &&
        boundedWrite(*call, *f, unused))
      return true;
    // A niebloid's call (`std::ranges::sort(a, a + 4)`): argument 0 is
    // the object; isRange_ counts the arguments without it.
    const unsigned object = isa<CXXOperatorCallExpr>(call) && isa<CXXMethodDecl>(f) &&
                                    !cast<CXXMethodDecl>(f)->isStatic()
                                ? 1
                                : 0;
    // One range, or two ranges of two distinct arrays (`std::includes(c,
    // c + 4, d, d + 3)`): each a pair of pointer arguments next to each
    // other that summaries/std.txt names a range, with positions i <= j of
    // one array. Two ranges of the same array are not taken: a range that
    // is written may then overlap the other.
    // STN-191: a range with a position inside it, three pointer
    // arguments next to each other that summaries/std.txt names the ranges
    // (i,j), (j,k) and (i,k) (`std::partial_sort(a, a + 2, a + 4)`,
    // nth_element, inplace_merge, rotate), positions first <= middle <=
    // last of one array.
    if (pointers.size() == 3 && pointers[0] >= object && pointers[1] == pointers[0] + 1 &&
        pointers[2] == pointers[1] + 1) {
      const unsigned i = pointers[0] - object;
      // STN-191: scans write exactly last - first elements. Require
      // known bounds and either in-place output or distinct storage.
      if (i == 0 && object == 0 && unused && isRange_(*f, 0, 1)) {
        const auto name = f->getQualifiedNameAsString();
        if (name == "std::partial_sum" || name == "std::adjacent_difference" ||
            name == "std::inclusive_scan" || name == "std::exclusive_scan") {
          auto first = position(call->getArg(0), ctx_);
          auto last = position(call->getArg(1), ctx_);
          auto dest = position(call->getArg(2), ctx_);
          if (!first || !last || !dest || !first->length || !last->length || !dest->length ||
              first->key != last->key || first->at > last->at ||
              last->at - first->at > *dest->length - dest->at)
            return true;
          if (first->key == dest->key ? first->at != dest->at
                                      : throughReference(first->array) || throughReference(dest->array))
            return true;
          commit(*first);
          commit(*last);
          commit(*dest);
          return true;
        }
      }
      if (!isRange_(*f, i, i + 1) || !isRange_(*f, i + 1, i + 2) || !isRange_(*f, i, i + 2)) return true;
      auto first = position(call->getArg(pointers[0]), ctx_);
      auto middle = position(call->getArg(pointers[1]), ctx_);
      auto last = position(call->getArg(pointers[2]), ctx_);
      if (!first || !middle || !last || first->key != middle->key || middle->key != last->key ||
          first->place() > middle->place() || middle->place() > last->place())
        return true;
      commit(*first);
      commit(*middle);
      commit(*last);
      return true;
    }
    if ((pointers.size() != 2 && pointers.size() != 4) || pointers[0] < object) return true;
    std::vector<Position> ends;
    for (std::size_t k = 0; k < pointers.size(); k += 2) {
      if (pointers[k + 1] != pointers[k] + 1 || !isRange_(*f, pointers[k] - object, pointers[k + 1] - object))
        return true;
      auto first = position(call->getArg(pointers[k]), ctx_);
      auto last = position(call->getArg(pointers[k + 1]), ctx_);
      if (!first || !last || first->key != last->key || first->place() > last->place()) return true;
      ends.push_back(std::move(*first));
      ends.push_back(std::move(*last));
    }
    if (ends.size() == 4 &&
        (ends[0].key == ends[2].key || throughReference(ends[0].array) || throughReference(ends[2].array)))
      return true;
    for (const Position& e : ends) commit(e);
    return true;
  }
  // STN-243: `std::mdspan<T, std::extents<I, e...>> m(a)` with every extent
  // static: the elements it views, [a + k, a + k + e0 * e1 * ...), lie in
  // the array (checked here), of the element type T.
  bool VisitCXXConstructExpr(CXXConstructExpr* ce) override {
    const CXXConstructorDecl* ctor = ce->getConstructor();
    if (ctor == nullptr || ce->getNumArgs() != 1 || pork::library::projectDeclaration(*ctor))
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

  // The array e denotes is reached through a reference (`int (&r)[4]`, a
  // reference parameter), or its root is not known: two such arrays with
  // different keys may be the same object.
  static bool throughReference(const Expr* e) {
    for (;;) {
      if (e == nullptr) return true;
      e = e->IgnoreParenImpCasts();
      if (const Expr* x = library::asConstOperand(e)) {
        e = x;
        continue;
      }
      if (isa<CXXThisExpr>(e)) return false;
      if (const auto* d = dyn_cast<DeclRefExpr>(e)) {
        const auto* v = dyn_cast<VarDecl>(d->getDecl());
        return v == nullptr || v->getType()->isReferenceType();
      }
      if (const auto* m = dyn_cast<MemberExpr>(e)) {
        if (m->isArrow() && !isa<CXXThisExpr>(m->getBase()->IgnoreParenImpCasts())) return true;
        e = m->getBase();
      } else if (const auto* a = dyn_cast<ArraySubscriptExpr>(e)) {
        e = a->getBase();
      } else {
        return true;
      }
    }
  }
  // The value of e is not used: e is a statement of a block (behind the
  // implicit nodes of a full expression), or cast to void.
  bool discarded(const Expr& e) {
    const Stmt* at = &e;
    for (;;) {
      DynTypedNodeList ps = ctx_.getParents(*at);
      if (ps.size() != 1) return false;
      if (ps[0].get<CompoundStmt>() != nullptr) return true;
      const auto* up = ps[0].get<Expr>();
      if (up == nullptr) return false;
      if (const auto* c = dyn_cast<CastExpr>(up); c != nullptr && c->getCastKind() == CK_ToVoid) return true;
      if (!isa<ExprWithCleanups, CXXBindTemporaryExpr, MaterializeTemporaryExpr, ImplicitCastExpr, ParenExpr>(up))
        return false;
      at = up;
    }
  }
  // The value of the call is no position: a bool ([alg.permutation.generators],
  // [includes], [alg.equal], [alg.sorted]: next_permutation, includes, equal,
  // is_sorted, binary_search), or a std::ranges::in_found_result whose
  // `found` alone is read, at the call or through a local of it, as a bool
  // ([algorithms.results]: `in` is last).
  bool noPosition(const CallExpr& call) {
    QualType t = call.getType();
    if (t->isBooleanType()) return true;
    const auto* rd = t->getAsCXXRecordDecl();
    if (rd == nullptr || !library::systemDeclaration(*rd) || rd->getIdentifier() == nullptr ||
        rd->getName() != "in_found_result")
      return false;
    const Stmt* at = &call;
    for (;;) {
      DynTypedNodeList ps = ctx_.getParents(*at);
      if (ps.size() != 1) return false;
      if (const auto* m = ps[0].get<MemberExpr>()) return !m->isArrow() && foundMember(*m);
      if (const auto* v = ps[0].get<VarDecl>()) return v->getInit() != nullptr && onlyFound(*v);
      const auto* up = ps[0].get<Expr>();
      if (up == nullptr ||
          !isa<ExprWithCleanups, CXXBindTemporaryExpr, MaterializeTemporaryExpr, ImplicitCastExpr, ParenExpr>(up))
        return false;
      at = up;
    }
  }
  static bool foundMember(const MemberExpr& m) {
    const auto* f = dyn_cast<FieldDecl>(m.getMemberDecl());
    return f != nullptr && f->getIdentifier() != nullptr && f->getName() == "found";
  }
  // Every use of v in the block that declares it is `v.found`.
  bool onlyFound(const VarDecl& v) {
    DynTypedNodeList ds = ctx_.getParents(v);
    if (ds.size() != 1 || ds[0].get<DeclStmt>() == nullptr) return false;
    DynTypedNodeList block = ctx_.getParents(*ds[0].get<DeclStmt>());
    if (block.size() != 1 || block[0].get<CompoundStmt>() == nullptr) return false;
    OnlyFound uses(&v, ctx_);
    uses.TraverseStmt(const_cast<CompoundStmt*>(block[0].get<CompoundStmt>()));
    return uses.ok;
  }
  class OnlyFound : public DynamicRecursiveASTVisitor {
   public:
    OnlyFound(const VarDecl* v, ASTContext& ctx) : v_(v), ctx_(ctx) { ShouldVisitImplicitCode = true; }
    bool ok = true;
    bool VisitDeclRefExpr(DeclRefExpr* d) override {
      if (d->getDecl() != v_) return true;
      const Stmt* at = d;
      for (;;) {
        DynTypedNodeList ps = ctx_.getParents(*at);
        if (ps.size() != 1) break;
        const auto* x = ps[0].get<Expr>();
        if (x == nullptr) break;
        if (isa<ParenExpr>(x) || (isa<ImplicitCastExpr>(x) && cast<ImplicitCastExpr>(x)->getCastKind() == CK_NoOp)) {
          at = x;
          continue;
        }
        if (const auto* m = dyn_cast<MemberExpr>(x); m != nullptr && !m->isArrow() && foundMember(*m)) return true;
        break;
      }
      ok = false;
      return false;
    }

   private:
    const VarDecl* v_;
    ASTContext& ctx_;
  };
  bool boundedWrite(const CallExpr& call, const FunctionDecl& f, bool unused);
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
