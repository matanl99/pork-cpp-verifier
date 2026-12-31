// The translation to C: copy, swap, transform, generate and for_each.
#include "Translator.hpp"
#include "MutableLambda.hpp"
#include "LibraryOrigin.hpp"

using namespace clang;

namespace pork::ctranslate {

// std::copy(first, last, d_first): resultatet är d_first + (last - first).
// SLV-95: the source may be a whole std::span (`s.begin(), s.end()`) and
// d_first `d.begin()` on a writable std::span; std::ranges::copy(r, out)
// copies all of r, a span or a sequence, as a statement. With a span as
// the destination only the index is given (indexOnly): no iterator into a
// span is followed further.
std::optional<std::expected<Translator::Iter, std::string>> Translator::copyLoop(const CallExpr& c, bool indexOnly) {
  const FunctionDecl* fd = c.getDirectCallee();
  if (fd == nullptr) return std::nullopt;
  const std::string name = fd->getQualifiedNameAsString();
  if (name == "std::partition" || name == "std::stable_partition" || name == "std::partition_point")
    return partitionRange(c, name);
  if (isa<CXXOperatorCallExpr>(c) && trustName(*fd) == "std::ranges::partition_point")
    return partitionRange(c, "std::ranges::partition_point");
  if (name == "std::set_intersection" || name == "std::set_union" || name == "std::set_difference" ||
      name == "std::set_symmetric_difference")
    return setOperation(c, name, indexOnly);
  if (name == "std::unique_copy" || name == "std::remove_copy_if" || name == "std::copy_if")  // SLV-225
    return filteredCopy(c, name, indexOnly);
  if (name == "std::copy_backward" || name == "std::move_backward" || name == "std::swap_ranges")  // SLV-225
    return sequencePairLoop(c, name);
  if (auto r = rangesCopy(c, indexOnly)) return *r;  // SLV-229
  std::string n = "std::copy";
  const Expr* whole = nullptr;
  if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(&c)) {
    if (oc->getOperator() != OO_Call || fd->getQualifiedNameAsString() != "std::ranges::__copy_fn::operator()")
      return std::nullopt;
    n = "std::ranges::copy";
    if (c.getNumArgs() != 3) return fail(n + " with these arguments (not translated yet)");
    if (!indexOnly || !discarded(c)) return fail(n + " whose result is used (not translated yet)");
    whole = c.getArg(1);
  } else if (fd->getQualifiedNameAsString() != "std::copy" &&
             !(fd->getQualifiedNameAsString() == "std::move" && c.getNumArgs() == 3)) {  // SLV-224
    return std::nullopt;
  } else if (c.getNumArgs() != 3) {
    return fail(n + " with these arguments (not translated yet)");
  } else {
    n = fd->getQualifiedNameAsString();  // std::copy or std::move
  }
  const Expr* out = c.getArg(2);
  if (whole == nullptr)
    if (const Expr* a = wholeArray(c.getArg(0), c.getArg(1)); a != nullptr && spanBegin(out) == nullptr)
      return copyFromArray(*a, out, n);
  std::expected<AlgoRange, std::string> r = std::unexpected(std::string());
  if (whole != nullptr) r = wholeRange(n, whole);
  else if (const Expr* s = wholeSpan(c.getArg(0), c.getArg(1))) r = spanRange(n, s, false);
  else r = algoRange(n, c.getArg(0), c.getArg(1), false);
  if (!r) return std::unexpected(r.error());
  // SLV-230: into std::back_inserter(v): one push_back per element.
  if (const auto* bi = dyn_cast<CallExpr>(out->IgnoreImplicit()->IgnoreParens());
      bi != nullptr && bi->getDirectCallee() != nullptr &&
      bi->getDirectCallee()->getQualifiedNameAsString() == "std::back_inserter") {
    auto vo = vectorOutput(c, n, 2, elementOf(*r).getCanonicalType().getUnqualifiedType(), indexOnly);
    if (!vo) return std::unexpected(vo.error());
    if (vo->object == r->o) return fail(n + " appending to its input (not translated yet)");
    std::string i = "pork_ai" + std::to_string(++loops_);
    return Iter{vo->container, "({ " + rangeHead(*r, n) + vo->setup + "for (unsigned long " + i + " = " + r->f +
                                   "; " + inRange(*r, i) + "; ++" + i + ") { " +
                                   writeElement(*vo, r->o + r->data + "[" + i + "]", n) + "} " + vo->cursor + "; })"};
  }
  Iter d;
  QualType delement;
  if (const Expr* s = spanBegin(out)) {
    if (!indexOnly) return fail(n + " into a std::span, with the resulting iterator used (not translated yet)");
    d = Iter{s, "0ul"};
    delement = spanElement(*silverSpanSpec(s->getType().getNonReferenceType()));
  } else {
    auto it = iterOf(out);
    if (!it) return std::unexpected(n + ": " + it.error());
    const auto* dspec = sequenceSpec(it->container->getType());
    if (dspec == nullptr) return fail(n + " into this container (not translated yet)");
    d = *it;
    delement = optionalValue(*dspec);
  }
  if (!ctx_.hasSameType(delement.getCanonicalType().getUnqualifiedType(),
                        elementOf(*r).getCanonicalType().getUnqualifiedType()))
    return fail(n + " into another element type (not translated yet)");
  TRY(dobj, expr(d.container));
  std::string k = std::to_string(loops_);
  std::string dd = "pork_ad" + k, i = "pork_ai" + k;
  const std::string pre = "precondition of '" + n + "': ";
  std::string overlap = dobj == r->o ? "__CPROVER_assert(!(" + r->f + " <= " + dd + " && " + dd + " < " + r->l + "), " +
                                           quoted(pre + "d_first is not in [first, last)") + "); "
                                     : "";
  return Iter{d.container,
              "({ " + rangeHead(*r, n) + "unsigned long " + dd + " = " + d.index + "; __CPROVER_assert(" + dd +
                  " <= " + dobj + ".size && " + r->l + " - " + r->f + " <= " + dobj + ".size - " + dd + ", " +
                  quoted(pre + "the destination holds [first, last)") + "); " + overlap +
                  "for (unsigned long " + i + " = " + r->f + "; " + inRange(*r, i) + " && " + dd + " + (" + i +
                  " - " + r->f + ") < " + dobj + ".size; ++" + i + ") " + dobj + ".data[" + dd + " + (" + i + " - " +
                  r->f + ")] = " + r->o + r->data + "[" + i + "]; " + dd + " + (" + r->l + " - " + r->f + "); })"};
}

// SLV-225: from a range of a sequence (or the whole of a std::span) to a
// position in a sequence, with elements of one type:
//   - copy_backward(first, last, d_last) and move_backward ([alg.copy],
//     [alg.move]): the elements from the back, *(d_last - k) = *(last - k)
//     for k = 1 .. last - first; the destination holds them before d_last,
//     and d_last is not in (first, last]. The result is d_last - (last -
//     first).
//   - swap_ranges(first1, last1, first2) ([alg.swap]): element i of the
//     two ranges exchanged; first2 holds [first1, last1) and the two ranges
//     do not overlap. The result is first2 + (last1 - first1).
std::expected<Translator::Iter, std::string> Translator::sequencePairLoop(const CallExpr& c, const std::string& n,
                                                                       const AlgoRange* given, unsigned out) {
  const bool swap = n == "std::swap_ranges";
  std::expected<AlgoRange, std::string> r = std::unexpected(std::string());
  if (given != nullptr) {
    r = *given;
  } else {
    if (c.getNumArgs() != 3 || policyFirst(c)) return fail(n + " with these arguments (not translated yet)");
    if (const Expr* s = wholeSpan(c.getArg(0), c.getArg(1))) r = spanRange(n, s, swap);
    else r = algoRange(n, c.getArg(0), c.getArg(1), swap);
  }
  if (!r) return std::unexpected(r.error());
  auto it = iterOf(c.getArg(out));
  if (!it) return std::unexpected(n + ": " + it.error());
  const auto* dspec = sequenceSpec(it->container->getType());
  if (dspec == nullptr) return fail(n + " into this container (not translated yet)");
  if (!ctx_.hasSameType(optionalValue(*dspec).getCanonicalType().getUnqualifiedType(),
                        elementOf(*r).getCanonicalType().getUnqualifiedType()))
    return fail(n + " into another element type (not translated yet)");
  TRY(dobj, expr(it->container));
  std::string k = std::to_string(++loops_);
  std::string dd = "pork_bd" + k, i = "pork_bi" + k, t = "pork_bt" + k;
  const std::string pre = "precondition of '" + n + "': ";
  const std::string count = "(" + r->l + " - " + r->f + ")";
  const std::string head = "({ " + rangeHead(*r, n) + "unsigned long " + dd + " = " + it->index + "; ";
  const bool same = dobj == r->o;
  if (swap) {
    std::string code = head + "__CPROVER_assert(" + dd + " <= " + dobj + ".size && " + count + " <= " + dobj +
                       ".size - " + dd + ", " + quoted(pre + "first2 holds [first1, last1)") + "); ";
    if (same)
      code += "__CPROVER_assert(" + dd + " + " + count + " <= " + r->f + " || " + r->l + " <= " + dd + ", " +
              quoted(pre + "the two ranges do not overlap") + "); ";
    const std::string a = r->o + r->data + "[" + i + "]", b = dobj + ".data[" + dd + " + (" + i + " - " + r->f + ")]";
    return Iter{it->container, code + "for (unsigned long " + i + " = " + r->f + "; " + inRange(*r, i) + " && " + dd +
                                   " + (" + i + " - " + r->f + ") < " + dobj + ".size; ++" + i + ") { " + r->et +
                                   " " + t + " = " + a + "; " + a + " = " + b + "; " + b + " = " + t + "; } " + dd +
                                   " + " + count + "; })"};
  }
  std::string code = head + "__CPROVER_assert(" + dd + " <= " + dobj + ".size && " + count + " <= " + dd + ", " +
                     quoted(pre + "the destination holds [first, last) before d_last") + "); ";
  if (same)
    code += "__CPROVER_assert(!(" + r->f + " < " + dd + " && " + dd + " <= " + r->l + "), " +
            quoted(pre + "d_last is not in (first, last]") + "); ";
  // From the back: the index i runs from last - 1 down to first.
  return Iter{it->container, code + "for (unsigned long " + i + " = " + r->l + "; " + i + " > " + r->f + " && " + i +
                                 " - 1 < " + sizeOf(*r) + rangeLimit(*r, i + " - 1") + " && " + dd + " - (" + r->l + " - " +
                                 i + ") >= 1 && " + dd + " - (" + r->l + " - " + i + ") - 1 < " + dobj +
                                 ".size; --" + i + ") " + dobj + ".data[" + dd + " - (" + r->l + " - " + i +
                                 ") - 1] = " + r->o + r->data + "[" + i + " - 1]; " + dd + " - " + count + "; })"};
}

// SLV-229: std::ranges::copy_if(r, out, pred) and copy_backward(r, out), and
// their forms with two iterators in place of r, as std::copy_if's and
// std::copy_backward's translations (SLV-225) over [ranges::begin(r),
// ranges::end(r)) or [first, last); the default projection only. As
// statements: their result ({in, out}) is not translated yet.
std::optional<std::expected<Translator::Iter, std::string>> Translator::rangesCopy(const CallExpr& c,
                                                                                   bool indexOnly) {
  const auto* oc = dyn_cast<CXXOperatorCallExpr>(&c);
  const auto* md = dyn_cast_or_null<CXXMethodDecl>(c.getDirectCallee());
  if (oc == nullptr || md == nullptr || oc->getOperator() != OO_Call) return std::nullopt;
  const std::string p = md->getParent()->getQualifiedNameAsString();
  if (p != "std::ranges::__copy_if_fn" && p != "std::ranges::__copy_backward_fn") return std::nullopt;
  const bool filter = p == "std::ranges::__copy_if_fn";
  const std::string n = filter ? "std::ranges::copy_if" : "std::ranges::copy_backward";
  if (!indexOnly || !discarded(c)) return fail(n + " whose result is used (not translated yet)");
  if (c.getNumArgs() < 3) return fail(n + " with these arguments (not translated yet)");
  QualType t1 = c.getArg(1)->getType().getCanonicalType().getNonReferenceType();
  const bool pair = c.getNumArgs() >= 4 && (iterSpec(t1) != nullptr || spanIterator(t1)) &&
                    ctx_.hasSameUnqualifiedType(t1, c.getArg(2)->getType().getNonReferenceType());
  const unsigned out = pair ? 3u : 2u, need = out + (filter ? 2u : 1u);
  if (c.getNumArgs() < need) return fail(n + " with these arguments (not translated yet)");
  for (unsigned a = need; a < c.getNumArgs(); ++a)
    if (!isa<CXXDefaultArgExpr>(c.getArg(a))) return fail(n + " with a projection (not translated yet)");
  std::expected<AlgoRange, std::string> r = std::unexpected(std::string());
  if (!pair) r = wholeRange(n, c.getArg(1));
  else if (const Expr* s = wholeSpan(c.getArg(1), c.getArg(2))) r = spanRange(n, s, false);
  else r = algoRange(n, c.getArg(1), c.getArg(2), filter);
  if (!r) return std::unexpected(r.error());
  return filter ? filteredCopy(c, n, indexOnly, &*r, out) : sequencePairLoop(c, n, &*r, out);
}

// SLV-231: std::ranges::swap_ranges(r1, r2) and swap_ranges(first1, last1,
// first2, last2) ([alg.swap]) exchange the first M elements of the two
// ranges, M the length of the shorter one; the ranges shall not overlap.
// Each range is all of a vector, deque or std::span, or two iterators;
// arithmetic or enumeration elements of one type. As a statement: the
// result ({in1, in2}) is not translated yet.
std::optional<Text> Translator::rangesSwap(const CallExpr& c) {
  const auto* oc = dyn_cast<CXXOperatorCallExpr>(&c);
  const auto* md = dyn_cast_or_null<CXXMethodDecl>(c.getDirectCallee());
  if (oc == nullptr || md == nullptr || oc->getOperator() != OO_Call ||
      md->getParent()->getQualifiedNameAsString() != "std::ranges::__swap_ranges_fn")
    return std::nullopt;
  const std::string n = "std::ranges::swap_ranges";
  if (!resultUnused(c)) return Text(fail(n + " whose result is used (not translated yet)"));
  if (c.getNumArgs() != 3 && c.getNumArgs() != 5) return Text(fail(n + " with these arguments (not translated yet)"));
  auto rangeAt = [&](unsigned i, bool pair) -> std::expected<AlgoRange, std::string> {
    if (!pair) return wholeRange(n, c.getArg(i));
    if (const Expr* s = wholeSpan(c.getArg(i), c.getArg(i + 1))) return spanRange(n, s, true);
    return algoRange(n, c.getArg(i), c.getArg(i + 1), true);
  };
  const bool pair = c.getNumArgs() == 5;
  auto x = rangeAt(1, pair);
  if (!x) return Text(std::unexpected(x.error()));
  auto y = rangeAt(pair ? 3 : 2, pair);
  if (!y) return Text(std::unexpected(y.error()));
  const AlgoRange& a = *x;
  const AlgoRange& b = *y;
  QualType et = elementOf(a).getCanonicalType().getUnqualifiedType();
  if (!ctx_.hasSameType(et, elementOf(b).getCanonicalType().getUnqualifiedType()))
    return Text(fail(n + " of two element types (not translated yet)"));
  if (!et->isIntegralOrEnumerationType() && !et->isRealFloatingType())
    return Text(fail(n + " with a non-scalar element type (not translated yet)"));
  std::string k = std::to_string(++loops_);
  std::string m = "pork_sm" + k, i = "pork_si" + k, t = "pork_st" + k;
  std::string code = "({ " + rangeHead(a, n) + rangeHead(b, n) + "unsigned long " + m + " = " + a.l + " - " + a.f +
                     " < " + b.l + " - " + b.f + " ? " + a.l + " - " + a.f + " : " + b.l + " - " + b.f + "; ";
  if (a.o == b.o)
    code += "__CPROVER_assert(" + a.f + " + " + m + " <= " + b.f + " || " + b.f + " + " + m + " <= " + a.f + ", " +
            quoted("precondition of '" + n + "': the two ranges do not overlap") + "); ";
  const std::string p = a.o + a.data + "[" + a.f + " + " + i + "]", q = b.o + b.data + "[" + b.f + " + " + i + "]";
  return Text(code + "for (unsigned long " + i + " = 0; " + i + " < " + m + " && " + a.f + " + " + i + " < " +
              sizeOf(a) + " && " + b.f + " + " + i + " < " + sizeOf(b) + rangeLimit(a, i) + "; ++" + i + ") { " +
              a.et + " " + t + " = " + p + "; " + p + " = " + q + "; " + q + " = " + t + "; } })");
}

// SLV-95: std::copy(a.begin(), a.end(), d_first) with a a whole std::array:
// its N elements go to d_first + i, and the result is d_first + N.
// a is another object than the destination (Stone), so there is no
// overlap to check; the destination must hold N elements from d_first.
std::expected<Translator::Iter, std::string> Translator::copyFromArray(const Expr& a, const Expr* dFirst,
                                                                     const std::string& n) {
  const ConstantArrayType* at = ownedArray(a.getType().getNonReferenceType());
  if (at == nullptr) return fail(n + " from this array (not translated yet)");
  auto d = iterOf(dFirst);
  if (!d) return std::unexpected(n + ": " + d.error());
  const auto* dspec = sequenceSpec(d->container->getType());
  QualType et = at->getElementType().getCanonicalType().getUnqualifiedType();
  if (dspec == nullptr || !ctx_.hasSameType(et, optionalValue(*dspec).getCanonicalType()))
    return fail(n + " into another element type (not translated yet)");
  if (!et->isScalarType()) return fail(n + " with a non-scalar element type (not translated yet)");
  TRY(ca, expr(&a));
  TRY(dobj, expr(d->container));
  std::string k = std::to_string(++loops_);
  std::string dd = "pork_ad" + k, i = "pork_ai" + k;
  std::string size = std::to_string(at->getSize().getZExtValue()) + "ul";
  return Iter{d->container,
              "({ unsigned long " + dd + " = " + d->index + "; __CPROVER_assert(" + dd + " <= " + dobj +
                  ".size && " + size + " <= " + dobj + ".size - " + dd + ", " +
                  quoted("precondition of '" + n + "': the destination holds [first, last)") + "); for (unsigned long " +
                  i + " = 0ul; " + i + " < " + size + " && " + dd + " + " + i + " < " + dobj + ".size; ++" + i + ") " +
                  dobj + ".data[" + dd + " + " + i + "] = (" + ca + ").v[" + i + "]; " + dd + " + " + size + "; })"};
}

// std::transform(first, last, d_first, op) with one input sequence
// ([alg.transform]): out[d + i] = op(in[first + i]) for each i, and the
// result d_first + (last - first). The standard does not fix the order in
// which op is applied, so op is a lambda that captures nothing by
// reference (and is not mutable), and in the same container d_first is
// first itself (allowed, [alg.transform] Remarks) or outside [first, last)
// with no overlap. op's result is converted to the destination's element
// type as by an assignment (SLV-71).
//
// SLV-157: with an execution policy first (STN-204), Stone has shown that no
// call writes what another call reads or writes: every order of the calls,
// and every interleaving, gives what the order of the elements gives, so
// the call is translated as the one without the policy. A capture by
// reference is then only read (STN-204 (b)), in any order.
// With position, the call is the value of a position in a std::array
// (arrayPosition): its result, d_first + (last - first), is used.
// SLV-112: vd is a local scalar variable, not a reference (so no element of
// a range), and body only reads it (onlyRead).
bool Translator::readOnlyCapture(const VarDecl& vd, const Stmt* body) {
  QualType t = vd.getType().getCanonicalType();
  if (!vd.hasLocalStorage() || t->isReferenceType() || (!t->isIntegralOrEnumerationType() && !t->isRealFloatingType()))
    return false;
  return body != nullptr && onlyRead(vd, body);
}

// The call operator of a function object of type t (SLV-112): nullopt when
// t is no class of the program, an error when it is one that is not
// translated.
// `templates` (SLV-203): one call operator that is a template is taken
// too, as its templated declaration; the caller picks the instance.
std::optional<std::expected<const CXXMethodDecl*, std::string>> Translator::functionObjectOperator(QualType t,
                                                                                                 const std::string& n,
                                                                                                 bool templates) {
  using Result = std::expected<const CXXMethodDecl*, std::string>;
  const CXXRecordDecl* rd = t.getCanonicalType().getNonReferenceType()->getAsCXXRecordDecl();
  if (rd == nullptr || rd->isLambda() || !rd->hasDefinition() || pork::library::systemDeclaration(*rd))
    return std::nullopt;
  const std::string what = n + " with the function object " + recordName(*rd);
  const CXXMethodDecl* op = nullptr;
  for (const Decl* d : rd->decls()) {
    const auto* ft = dyn_cast<FunctionTemplateDecl>(d);
    const auto* md = ft != nullptr ? dyn_cast<CXXMethodDecl>(ft->getTemplatedDecl()) : dyn_cast<CXXMethodDecl>(d);
    if (md == nullptr || md->getOverloadedOperator() != OO_Call) continue;
    if ((ft != nullptr && !templates) || op != nullptr)
      return Result(fail(what + ", whose call operator is overloaded or a template (not translated yet)"));
    op = md;
  }
  if (op == nullptr || rd->getNumBases() != 0)
    return Result(fail(what + " (not translated yet)"));
  if (!op->isConst() || !objectMember(*op) || !op->isDefined())
    return Result(fail(what + ", whose call operator is not a const member function (the order of the calls is not fixed)"));
  for (const FieldDecl* f : rd->fields()) {
    QualType ft = f->getType().getCanonicalType();
    if (f->isMutable() || ft->isReferenceType() || ft->isPointerType() ||
        (!ft->isIntegralOrEnumerationType() && !ft->isRealFloatingType()))
      return Result(fail(what + ", which has a field that is not a scalar value (not translated yet)"));
  }
  if (userMove(ctx_.getCanonicalTagType(rd)))
    return Result(fail(what + ", which runs a user-provided copy constructor (not translated yet)"));
  return Result(op);
}

std::optional<std::expected<Translator::Iter, std::string>> Translator::transformLoop(const CallExpr& c, bool position) {
  const FunctionDecl* fd = c.getDirectCallee();
  if (fd == nullptr || isa<CXXOperatorCallExpr>(c)) return std::nullopt;
  const std::string n = fd->getQualifiedNameAsString();
  // SLV-112: std::partial_sum(first, last, d_first) shares the ranges, the
  // destination and the result of std::transform; only the loop differs.
  // SLV-175: std::inclusive_scan(first, last, d_first) and
  // std::exclusive_scan(first, last, d_first, init) too, with std::plus.
  const bool inclusive = n == "std::inclusive_scan", exclusive = n == "std::exclusive_scan";
  const bool adjacent = n == "std::adjacent_difference";
  const bool partial = n == "std::partial_sum" || inclusive || exclusive || adjacent;
  if (n != "std::transform" && !partial) return std::nullopt;
  const unsigned a0 = policyFirst(c) ? 1 : 0;
  if (partial && (a0 != 0 || c.getNumArgs() < (exclusive ? 4u : 3u) ||
                  c.getNumArgs() > (inclusive || exclusive ? 5u : 4u)))
    return fail(n + " with these arguments (not translated yet)");
  // The binary form (first1, last1, first2, d_first, op) has one argument
  // more: the second input, read as far as the first range reaches.
  if (!partial && c.getNumArgs() != a0 + 4 && c.getNumArgs() != a0 + 5)
    return fail(n + " with these arguments (not translated yet)");
  const bool binary = !partial && c.getNumArgs() == a0 + 5;
  const unsigned ad = a0 + (binary ? 3 : 2);  // d_first
  // The input: positions in a std::array (STN-191, as for std::for_each,
  // std::fill and std::sort), else a std::vector or std::string. The
  // destination: the same kind of container.
  AlgoRange r;
  const Expr* dcont = nullptr;
  std::string dobj, ddata = ".data", dsize, dindex;
  QualType dt;
  // SLV-230: std::back_inserter(v) as d_first appends one element per
  // input element to a std::vector (the result is not used).
  std::optional<VectorOutput> append;
  if (auto pr = positionRange(n, c.getArg(a0), c.getArg(a0 + 1), true)) {
    if (!*pr) return std::unexpected(pr->error());
    r = **pr;
    // The result is a position in the destination array: a statement of its
    // own, or a position (arrayPosition).
    if (!position && !resultUnused(c))
      return fail(n + " over an array whose result is used (not translated yet)");
    // For scans Stone also checks a fixed-size C array destination.
    const Expr* d = c.getArg(ad);
    if (auto ap = arrayPosition(d)) {
      if (!*ap) return std::unexpected(ap->error());
      TRY(o, expr((*ap)->array));
      dobj = o;
      dindex = "(unsigned long)(" + (*ap)->index + ")";
      dsize = std::to_string((*ap)->n) + "ul";
      dt = ownedArray((*ap)->array->getType())->getElementType();
    } else if (auto pos = array_positions::position(d, ctx_); partial && pos && pos->length && pos->array &&
               pos->array->getType()->isArrayType() && stablePath(pos->array)) {
      TRY(o, expr(pos->array));
      dobj = o;
      dindex = std::to_string(pos->at) + "ul";
      dsize = std::to_string(*pos->length) + "ul";
      dt = pos->element;
    } else {
      return fail(n + " from an array into this container (not translated yet)");
    }
    ddata = ".v";
  } else if (partial && wholeSpan(c.getArg(0), c.getArg(1))) {
    const Expr* dest = spanBegin(c.getArg(ad));
    if (!dest || !resultUnused(c)) return fail(n + " with this span destination");
    auto src = spanRange(n, wholeSpan(c.getArg(0), c.getArg(1)), true);
    if (!src) return std::unexpected(src.error());
    r = *src;
    TRY(o, expr(dest));
    dobj = o;
    dsize = o + ".size";
    dindex = "0ul";
    dt = spanElement(*silverSpanSpec(dest->getType().getNonReferenceType()));
  } else {
    auto ar = algoRange(n, c.getArg(a0), c.getArg(a0 + 1), true);
    if (!ar) return std::unexpected(ar.error());
    r = *ar;
    const auto* bi = dyn_cast<CallExpr>(c.getArg(ad)->IgnoreImplicit()->IgnoreParens());
    if (bi != nullptr && bi->getDirectCallee() != nullptr &&
        bi->getDirectCallee()->getQualifiedNameAsString() == "std::back_inserter") {
      if (partial) return fail(n + " into std::back_inserter (not translated yet)");
      const auto* vspec = vectorSpec(bi->getNumArgs() == 1
                                         ? bi->getArg(0)->getType().getNonReferenceType()->getAsCXXRecordDecl()
                                         : nullptr);
      if (vspec == nullptr) return fail(n + " into std::back_inserter of another container than std::vector");
      dt = optionalValue(*vspec);
      auto out = vectorOutput(c, n, ad, dt.getCanonicalType(), true);
      if (!out) return std::unexpected(out.error());
      if (out->object == r.o) return fail(n + " appending to its input (not translated yet)");
      append = *out;
      dcont = out->container;
      dobj = out->object;
    } else {
      auto d = iterOf(c.getArg(ad));
      if (!d) return std::unexpected(n + ": " + d.error());
      const auto* dspec = sequenceSpec(d->container->getType());
      if (dspec == nullptr) return fail(n + " into this container (not translated yet)");
      TRY(o, expr(d->container));
      dobj = o;
      dcont = d->container;
      dindex = d->index;
      dsize = dobj + ".size";
      dt = optionalValue(*dspec);
    }
  }
  dt = dt.getCanonicalType().getUnqualifiedType();
  if (!dt->isIntegralOrEnumerationType() && !dt->isRealFloatingType())
    return fail(n + " into a non-scalar element type (not translated yet)");
  // [partial.sum]: an empty range writes nothing; otherwise acc = *first,
  // *d_first = acc, and for each next element acc = acc + *i (in the type
  // of the elements, acc's type) and the next destination element = acc.
  // d_first may be first itself; otherwise in the same container the
  // ranges do not overlap.
  if (partial) {
    QualType at = elementOf(r).getCanonicalType().getUnqualifiedType();
    if (!at->isIntegralOrEnumerationType() && !at->isRealFloatingType())
      return fail(n + " over non-scalar elements (not translated yet)");
    std::string k = std::to_string(loops_);
    std::string dd = "pork_ad" + k, i = "pork_ai" + k, acc = "pork_acc" + k;
    const std::string room = "__CPROVER_assert(" + dd + " <= " + dsize + " && " + r.l + " - " + r.f + " <= " + dsize +
                             " - " + dd + ", " + quoted("precondition of '" + n + "': the destination holds [first, last)") +
                             "); ";
    const std::string overlapCheck =
        dobj == r.o ? "__CPROVER_assert(" + dd + " == " + r.f + " || " + dd + " + (" + r.l + " - " + r.f + ") <= " + r.f +
                          " || " + r.l + " <= " + dd + ", " +
                          quoted("precondition of '" + n + "': d_first is first or the ranges do not overlap") + "); "
                    : "";
    const std::string at_dest = dobj + ddata + "[" + dd + " + (" + i + " - " + r.f + ")]";
    if (adjacent) {
      // Save the original element before the write, including in place.
      if (dt != at || !at->isIntegerType() || at->isBooleanType() || ctx_.getTypeSize(at) < ctx_.getTypeSize(ctx_.IntTy))
        return fail(n + " with these operand types");
      TRY(ct, cType(at));
      std::string prev = acc + "_prev", cur = acc + "_cur";
      std::string step = acc + " = " + acc + " - " + prev + "; ";
      if (c.getNumArgs() == 4) {
        TRY(apply, accumulateStep(n, c.getArg(3), at, at, acc, prev));
        step = apply;
      }
      return Iter{dcont, "({ " + rangeHead(r, n) + "unsigned long " + dd + " = " + dindex + "; " + room +
                         overlapCheck + ct + " " + prev + "; for (unsigned long " + i + " = " + r.f + "; " +
                         inRange(r, i) + " && " + dd + " + (" + i + " - " + r.f + ") < " + dsize + "; ++" + i +
                         ") { " + ct + " " + cur + " = " + r.o + r.data + "[" + i + "], " + acc + " = " + cur +
                         "; if (" + i + " != " + r.f + ") { " + step + " } " + at_dest + " = " + acc + "; " +
                         prev + " = " + cur + "; } " + dd + " + (" + r.l + " - " + r.f + "); })"};
    }
    if (c.getNumArgs() > (exclusive ? 4u : 3u)) {
      const Expr* op = c.getArg(exclusive ? 4 : 3);
      if (dt != at || !at->isIntegerType() || at->isBooleanType() || ctx_.getTypeSize(at) < ctx_.getTypeSize(ctx_.IntTy))
        return fail(n + " with these operand types");
      TRY(ct, cType(at));
      const bool seeded = exclusive || (inclusive && c.getNumArgs() == 5);
      const std::string src = r.o + r.data + "[" + i + "]";
      std::string code = "({ " + rangeHead(r, n) + "unsigned long " + dd + " = " + dindex + "; " + room + overlapCheck;
      std::string loop = "for (unsigned long " + i + " = " + r.f + "; " + inRange(r, i) +
                         " && " + dd + " + (" + i + " - " + r.f + ") < " + dsize + "; ++" + i + ") { ";
      if (!inclusive && !exclusive) {
        TRY(step, accumulateStep(n, op, at, at, acc, src));
        code += ct + " " + acc + "; " + loop + "if (" + i + " == " + r.f + ") " + acc + " = " + src +
                "; else { " + step + " } " + at_dest + " = " + acc + "; } ";
      } else {
        // A scan preserves the order of its terms. Collapsing any
        // adjacent pair repeatedly gives exactly all parenthesizations.
        std::string terms = acc + "_terms", work = acc + "_work", len = acc + "_n", m = acc + "_m";
        std::string h = acc + "_h", j = acc + "_j", cur = acc + "_cur";
        std::string cap = "(" + (r.size.empty() ? bound() : r.size) + " + 1)";
        code += ct + " " + terms + "[" + cap + "], " + work + "[" + cap + "]; unsigned long " + len + " = 0; ";
        if (seeded) {
          const Expr* init = c.getArg(exclusive ? 3 : 4);
          if (!ctx_.hasSameUnqualifiedType(init->getType(), at)) return fail(n + " with a converting init");
          TRY(v, expr(init));
          code += terms + "[" + len + "++] = " + v + "; ";
        }
        code += loop + ct + " " + cur + " = " + src + "; ";
        const std::string add = terms + "[" + len + "++] = " + cur + "; ";
        if (inclusive) code += add;
        TRY(step, accumulateStep(n, op, at, at, work + "[" + j + "]", work + "[" + j + " + 1]"));
        code += "unsigned long " + m + " = " + len + "; for (unsigned long " + h + " = 0; " + h + " < " + m +
                "; ++" + h + ") " + work + "[" + h + "] = " + terms + "[" + h + "]; while (" + m +
                " > 1) { unsigned long " + j + " = " + nondet("unsigned long") + " % (" + m + " - 1); " + step +
                " --" + m + "; for (unsigned long " + h + " = " + j + " + 1; " + h + " < " + m + "; ++" + h +
                ") " + work + "[" + h + "] = " + work + "[" + h + " + 1]; } " + at_dest + " = " + work + "[0]; ";
        if (exclusive) code += add;
        code += "} ";
      }
      return Iter{dcont, code + dd + " + (" + r.l + " - " + r.f + "); })"};
    }
    if (inclusive || exclusive) {
      // SLV-175: GENERALIZED_NONCOMMUTATIVE_SUM ([numerics.defns]) lets the
      // terms of each output be grouped in any way, in their order: every
      // sum it may compute is a sum of consecutive terms. Integers of int's
      // rank or above, whose + has no promotion. For a signed type each
      // such sum, P[k] - P[j] with P the prefix sums from P[0] = 0, is
      // checked to fit: P[k] fits, and so do P[k] - min and P[k] - max over
      // the earlier prefixes. The value is then the one of adding from the
      // left. exclusive_scan: init, of the elements' type, is the first term,
      // and the last element is in no output.
      if (!at->isIntegerType() || at->isBooleanType() || at->isAnyCharacterType() || at->isEnumeralType() ||
          ctx_.getTypeSize(at) < ctx_.getTypeSize(ctx_.IntTy))
        return fail(n + " over elements that are not integers of at least the rank of int (not translated yet)");
      if (dt != at) return fail(n + " into elements of another type (not translated yet)");
      std::string init;
      if (exclusive) {
        if (fd->getParamDecl(3)->getType().getNonReferenceType().getCanonicalType().getUnqualifiedType() != at)
          return fail(n + " with an init of another type than the elements (not translated yet)");
        TRY(iv, expr(c.getArg(3)));
        init = iv;
      }
      const bool sign = at->isSignedIntegerType();
      TRY(act, cType(at));
      const unsigned width = static_cast<unsigned>(ctx_.getTypeSize(at));
      const std::string suffix =
          width > ctx_.getTypeSize(ctx_.IntTy) ? (at->isSpecificBuiltinType(BuiltinType::LongLong) ? "LL" : "L") : "";
      const std::string max =
          "((" + act + ")" + llvm::toString(llvm::APInt::getSignedMaxValue(width), 10, true) + suffix + ")";
      const std::string min = "(-" + max + " - 1)";
      const std::string msg = quoted("arithmetic overflow in '" + n +
                                     "': a grouping of the terms the standard allows ([numerics.defns]) overflows");
      std::string lo = "pork_ap" + k, hi = "pork_ag" + k, v = "pork_av" + k;
      // acc = acc + x, with the sums of consecutive terms that end at x
      auto term = [&](const std::string& x) {
        if (!sign) return acc + " = " + acc + " + " + x + "; ";
        std::string fits = "(" + x + " > 0 ? " + acc + " <= " + max + " - " + x + " : " + acc + " >= " + min + " - " + x + ")";
        return "__CPROVER_assert(" + fits + ", " + msg + "); " + acc + " = " + fits + " ? " + acc + " + " + x + " : " + acc +
               "; __CPROVER_assert((" + lo + " >= 0 || " + acc + " <= " + max + " + " + lo + ") && (" + hi + " <= 0 || " +
               acc + " >= " + min + " + " + hi + "), " + msg + "); if (" + acc + " < " + lo + ") " + lo + " = " + acc +
               "; if (" + acc + " > " + hi + ") " + hi + " = " + acc + "; ";
      };
      std::string head = "({ " + rangeHead(r, n) + "unsigned long " + dd + " = " + dindex + "; " + room + overlapCheck +
                         act + " " + acc + " = 0; " + act + " " + lo + " = 0; " + act + " " + hi + " = 0; " +
                         (exclusive ? term(init) : std::string()) + "for (unsigned long " + i + " = " + r.f + "; " +
                         inRange(r, i) + " && " + dd + " + (" + i + " - " + r.f + ") < " + dsize + "; ++" + i + ") { " +
                         act + " " + v + " = " + r.o + r.data + "[" + i + "]; ";
      std::string body = inclusive ? term(v) + at_dest + " = " + acc + "; "
                                   : at_dest + " = " + acc + "; if (" + i + " + 1 < " + r.l + ") { " + term(v) + "} ";
      return Iter{dcont, head + body + "} " + dd + " + (" + r.l + " - " + r.f + "); })"};
    }
    QualType st = arithmeticCommon(at, at);
    TRY(act, cType(at));
    TRY(sct, cType(st));
    // acc = acc + *i is converted back as in std::accumulate (SLV-95, op=).
    TRY(sum, convertedValue(st, at, "((" + sct + ")" + acc + " + (" + sct + ")" + r.o + r.data + "[" + i + "])",
                            nullptr, true));
    TRY(store, convertedValue(at, dt, acc));
    std::string overlap = dobj == r.o ? "__CPROVER_assert(" + dd + " == " + r.f + " || " + dd + " + (" + r.l + " - " +
                                            r.f + ") <= " + r.f + " || " + r.l + " <= " + dd + ", " +
                                            quoted("precondition of 'std::partial_sum': d_first is first or the "
                                                   "ranges do not overlap") + "); "
                                      : "";
    std::string at_d = dobj + ddata + "[" + dd + " + (" + i + " - " + r.f + ")]";
    return Iter{dcont,
                "({ " + rangeHead(r, n) + "unsigned long " + dd + " = " + dindex + "; __CPROVER_assert(" + dd +
                    " <= " + dsize + " && " + r.l + " - " + r.f + " <= " + dsize + " - " + dd + ", " +
                    quoted("precondition of 'std::partial_sum': the destination holds [first, last)") + "); " +
                    overlap + act + " " + acc + "; for (unsigned long " + i + " = " + r.f + "; " + inRange(r, i) +
                    " && " + dd + " + (" + i + " - " + r.f + ") < " + dsize + "; ++" + i + ") { " + acc + " = " + i +
                    " == " + r.f + " ? " + r.o + r.data + "[" + i + "] : " + sum + "; " + at_d + " = " + store +
                    "; } " + dd + " + (" + r.l + " - " + r.f + "); })"};
  }
  // The second input of the binary form: a position in a std::array or an
  // iterator of a sequence, like the destination.
  std::string sobj, sdata, ssize, sindex;
  QualType st;
  if (binary) {
    const Expr* s2 = c.getArg(a0 + 2);
    if (auto ap = arrayPosition(s2)) {
      if (!*ap) return std::unexpected(ap->error());
      TRY(o, expr((*ap)->array));
      sobj = o;
      sdata = ".v";
      sindex = "(unsigned long)(" + (*ap)->index + ")";
      ssize = std::to_string((*ap)->n) + "ul";
      st = ownedArray((*ap)->array->getType())->getElementType();
    } else {
      auto it = iterOf(s2);
      if (!it) return std::unexpected(n + ": " + it.error());
      const auto* sspec = sequenceSpec(it->container->getType());
      if (sspec == nullptr) return fail(n + " with a second input in this container (not translated yet)");
      TRY(o, expr(it->container));
      sobj = o;
      sdata = ".data";
      sindex = it->index;
      ssize = sobj + ".size";
      st = optionalValue(*sspec);
    }
    st = st.getCanonicalType().getUnqualifiedType();
    if (!st->isIntegralOrEnumerationType() && !st->isRealFloatingType())
      return fail(n + " with a non-scalar second input (not translated yet)");
  }
  const Expr* p = c.getArg(a0 + (binary ? 4 : 3));
  for (;;) {
    p = p->IgnoreImplicit();
    if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(p)) p = m->getSubExpr();
    else if (const auto* ce = dyn_cast<CXXConstructExpr>(p); ce != nullptr && ce->getNumArgs() == 1) p = ce->getArg(0);
    else break;
  }
  std::string k = std::to_string(loops_);
  std::string dd = "pork_ad" + k, i = "pork_ai" + k, t = "pork_at" + k, s2 = "pork_as" + k;
  std::string elem = r.o + r.data + "[" + i + "]";
  std::string call, second, secondGuard, fhead;
  QualType rt;
  // SLV-172: the name of a function or a local function pointer (SLV-160):
  // a call of the target it names, with the element as the argument.
  if (auto sf = stdFunctionElementCall(c.getArg(a0 + 3), elem, elementOf(r), false, c.getBeginLoc(), &rt)) {
    if (binary) return fail(n + " with two input sequences and a std::function (not translated yet)");
    if (!*sf) return std::unexpected(sf->error());  // SLV-174
    if (!rt->isIntegralOrEnumerationType() && !rt->isRealFloatingType())
      return fail(n + " with a std::function that returns a non-scalar (not translated yet)");
    call = **sf;
  } else if (auto fc = functionCallable(c.getArg(a0 + 3))) {
    if (binary) return fail(n + " with two input sequences and a function (not translated yet)");
    const FunctionDecl& f0 = *fc->targets.front();
    if (f0.getNumParams() != 1 || f0.getParamDecl(0)->getType()->isReferenceType())
      return fail(n + " with a function whose parameter is not a value (not translated yet)");
    rt = f0.getReturnType().getCanonicalType().getUnqualifiedType();
    if (!rt->isIntegralOrEnumerationType() && !rt->isRealFloatingType())
      return fail(n + " with a function that returns a non-scalar (not translated yet)");
    TRY(x, targetsCall(fc->targets, fc->sel, elem, c.getBeginLoc()));
    call = x;
  } else {
  const LambdaExpr* le = dyn_cast<LambdaExpr>(p);
  const VarDecl* var = nullptr;
  // A function object of the program: a class with one call operator, a
  // const member function that is not a template, and only scalar fields
  // that are not mutable, so that a call changes nothing and the copy
  // std::transform makes has the object's values ([alg.transform] takes op
  // by value).
  const CXXMethodDecl* fop = nullptr;
  if (le == nullptr && !isa<DeclRefExpr>(p->IgnoreParenImpCasts())) {
    if (auto f = functionObjectOperator(p->getType()); f && !*f) return std::unexpected(f->error());
    else if (f) fop = **f;
  }
  if (le == nullptr && fop == nullptr) {
    const auto* dr = dyn_cast<DeclRefExpr>(p->IgnoreParenImpCasts());
    var = dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
    if (var != nullptr && lambdaVars_.contains(var)) {
      le = lambdaVars_.at(var);
    } else if (auto f = functionObjectOperator(p->getType()); f && !*f) {
      return std::unexpected(f->error());
    } else if (f) {
      fop = **f;
      var = nullptr;
    } else {
      return fail(n + " without a lambda or function object");
    }
  }
  if (le != nullptr)
    for (const LambdaCapture& cap : le->captures())
      if (cap.capturesThis())
        return fail(n + " with a lambda that captures by reference (the order of the calls is not fixed)");
  QualType et = elementOf(r);
  const CXXMethodDecl* op = fop != nullptr ? fop : callOperatorFor(*le, et);
  if (binary && le != nullptr && op != nullptr && le->getCallOperator()->getDescribedFunctionTemplate() != nullptr) {
    // A generic lambda: the instance for both element types.
    op = nullptr;
    for (const FunctionDecl* sp : le->getCallOperator()->getDescribedFunctionTemplate()->specializations()) {
      auto same = [&](unsigned k, QualType t) {
        return sp->getASTContext().hasSameUnqualifiedType(
            sp->getParamDecl(k)->getType().getNonReferenceType().getUnqualifiedType(), t);
      };
      if (sp->getNumParams() == 2 && same(0, et) && same(1, st)) op = cast<CXXMethodDecl>(sp);
    }
  }
  if (op == nullptr || op->getNumParams() != (binary ? 2u : 1u))
    return fail("no lambda call operator for " + et.getAsString());
  if (mutableCallOperator(*op)) return fail(n + " with a mutable lambda (the order of the calls is not fixed)");
  // Without a policy, a capture by reference is read only: a local scalar
  // variable (not a reference, so no element of a range) that the body only
  // reads. The order of the calls then changes nothing. With a policy,
  // Stone has checked that no call writes it (STN-204).
  if (le != nullptr && a0 == 0)
    for (const LambdaCapture& cap : le->captures())
      if (cap.capturesVariable() && cap.getCaptureKind() == LCK_ByRef &&
          !readOnlyCapture(*cast<VarDecl>(cap.getCapturedVar()), op->getBody()))
        return fail(n + " with a lambda that captures by reference (the order of the calls is not fixed)");
  // The function object: its value once, as the copy op is.
  std::string fobj;
  if (fop != nullptr) {
    TRY(ft, cType(p->getType().getCanonicalType().getUnqualifiedType()));
    TRY(fv, expr(p));
    fobj = "pork_tfo" + std::to_string(loops_);
    fhead = ft + " " + fobj + " = " + fv + "; ";
  }
  rt = op->getReturnType().getNonReferenceType().getUnqualifiedType().getCanonicalType();
  if (!rt->isIntegralOrEnumerationType() && !rt->isRealFloatingType())
    return fail(n + " with a lambda that returns a non-scalar (not translated yet)");
  std::vector<std::string> args{viaPointer(op->getParamDecl(0)->getType(), op) ? "&" + elem : elem};
  // The binary form: first2 holds last1 - first1 elements, and d_first is
  // first2 or does not overlap it ([alg.transform] p8: "result may be equal
  // to first1 or first2").
  if (binary) {
    std::string e2 = sobj + sdata + "[" + s2 + " + (" + i + " - " + r.f + ")]";
    args.push_back(viaPointer(op->getParamDecl(1)->getType(), op) ? "&" + e2 : e2);
    second = "unsigned long " + s2 + " = " + sindex + "; __CPROVER_assert(" + s2 + " <= " + ssize + " && " + r.l +
             " - " + r.f + " <= " + ssize + " - " + s2 + ", " +
             quoted("precondition of 'std::transform': [first2, first2 + (last1 - first1)) is a valid range") +
             "); ";
    if (append && append->object == sobj) return fail(n + " appending to its second input (not translated yet)");
    if (!append && dobj == sobj)
      second += "__CPROVER_assert(" + dd + " == " + s2 + " || " + dd + " + (" + r.l + " - " + r.f + ") <= " + s2 +
                " || " + s2 + " + (" + r.l + " - " + r.f + ") <= " + dd + ", " +
                quoted("precondition of 'std::transform': d_first is first2 or the ranges do not overlap") + "); ";
    secondGuard = " && " + s2 + " + (" + i + " - " + r.f + ") < " + ssize;
  }
  if (fop != nullptr) {
    call = cFunctionName(*op) + "(" + (constSelfPointer(*op) ? "&" + fobj : fobj);
    for (const std::string& a : args) call += ", " + a;
    call += ")";
  } else {
    TRY(lc, lambdaCall(*op, *le, var, args));
    call = lc;
  }
  }
  TRY(rct, cType(rt));
  TRY(conv, convertedValue(rt, dt, t));
  if (append)  // SLV-230: one push_back per element, up to the model's bound
    return Iter{dcont, "({ " + fhead + rangeHead(r, n) + append->setup + second + "for (unsigned long " + i + " = " +
                           r.f + "; " + inRange(r, i) + secondGuard + "; ++" + i + ") { " + rct + " " + t + " = " +
                           call + "; " + writeElement(*append, conv, n) + "} " + append->cursor + "; })"};
  std::string overlap = dobj == r.o ? "__CPROVER_assert(" + dd + " == " + r.f + " || " + dd + " + (" + r.l +
                                          " - " + r.f + ") <= " + r.f + " || " + r.l + " <= " + dd + ", " +
                                          quoted("precondition of 'std::transform': d_first is first or the "
                                                 "ranges do not overlap") + "); "
                                    : "";
  return Iter{dcont,
              "({ " + fhead + rangeHead(r, n) + "unsigned long " + dd + " = " + dindex + "; __CPROVER_assert(" + dd +
                  " <= " + dsize + " && " + r.l + " - " + r.f + " <= " + dsize + " - " + dd + ", " +
                  quoted("precondition of 'std::transform': the destination holds [first, last)") + "); " +
                  overlap + second + "for (unsigned long " + i + " = " + r.f + "; " + inRange(r, i) + " && " + dd +
                  " + (" + i + " - " + r.f + ") < " + dsize + secondGuard + "; ++" + i + ") { " + rct + " " + t + " = " + call + "; " +
                  dobj + ddata + "[" + dd + " + (" + i + " - " + r.f + ")] = " + conv + "; } " + dd + " + (" + r.l +
                  " - " + r.f + "); })"};
}

// SLV-217, [alg.generate]. Keep the generator invocation inside the
// checked loop, including any checks in the generator and its conversion.
std::optional<Text> Translator::generateCall(const CallExpr& c) {
  const auto* fd = c.getDirectCallee();
  if (!fd || !library::systemDeclaration(*fd)) return std::nullopt;
  std::string n = trustName(*fd);
  const bool ranges = n == "std::ranges::generate" || n == "std::ranges::generate_n";
  if (!ranges && n != "std::generate" && n != "std::generate_n") return std::nullopt;
  const bool counted = n.ends_with("_n");
  const unsigned base = ranges ? 1 : 0;
  const bool whole = ranges && !counted && c.getNumArgs() == 3;
  if (c.getNumArgs() != base + (whole ? 2 : 3) || ranges != isa<CXXOperatorCallExpr>(c) || !resultUnused(c))
    return Text(fail(n + " with these arguments or a used result"));
  const Expr* first = c.getArg(base);
  const Expr* last = whole ? nullptr : c.getArg(base + 1);
  // A counted call needs only the initial position. Build the empty
  // interval at first and replace its upper bound after checking n.
  auto range = inputRange(n, first, counted ? first : last);
  if (!range) return Text(std::unexpected(range.error()));
  const auto& r = *range;
  QualType et = elementOf(r).getCanonicalType().getUnqualifiedType();
  if (!rangeElement(et, true, false)) return Text(fail(n + " with non-scalar elements"));
  const std::string k = std::to_string(++loops_);
  const std::string i = "pork_gi" + k;
  std::string head;
  if (counted) {
    QualType t = last->getType();
    if (!t->isIntegerType() || ctx_.getTypeSize(t) > 64) return Text(fail(n + " with this count type"));
    const std::string count = "pork_gn" + k, m = "pork_gm" + k;
    TRY(once, valueOnce(last, count));
    head = once + "unsigned long " + r.f + " = " + r.first.index + "; unsigned long long " + m + " = " +
           (t->isSignedIntegerType() ? count + " <= 0 ? 0ull : " : "") + "(unsigned long long)" + count + "; " +
           "__CPROVER_assert(" + r.f + " <= " + sizeOf(r) + " && " + m + " <= " + sizeOf(r) + " - " + r.f +
           ", " + quoted("precondition of '" + n + "': [first, first + n) is a valid range") + "); " +
           "unsigned long " + r.l + " = " + r.f + " + " + m + "; ";
  } else {
    head = rangeHead(r, n);
  }

  const Expr* gen = c.getArg(c.getNumArgs() - 1);
  std::string step, invoke;
  QualType result;
  if (auto fc = functionCallable(gen)) {
    const auto& target = *fc->targets.front();
    if (target.getNumParams() || target.isVariadic()) return Text(fail(n + " with this generator signature"));
    result = target.getReturnType();
    TRY(call, targetsCall(fc->targets, fc->sel, "", c.getBeginLoc()));
    invoke = call;
  } else {
    const Expr* p = callableArg(gen);
    const auto* le = dyn_cast_or_null<LambdaExpr>(p);
    const VarDecl* var = nullptr;
    if (!le) {
      const auto* dr = dyn_cast_or_null<DeclRefExpr>(p);
      var = dr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
      if (!var || !lambdaVars_.contains(var)) return Text(fail(n + " without a lambda or function"));
      le = lambdaVars_.at(var);
    }
    const auto* op = le->getCallOperator();
    if (!op || op->getNumParams() || op->isVariadic()) return Text(fail(n + " with this lambda signature"));
    result = op->getReturnType();
    if (var) {
      if (mutableLambda(*le)) return Text(fail(n + " with a stored mutable generator"));
      TRY(call, lambdaCall(*op, *le, var, {}));
      invoke = call;
    } else {
      const bool state = mutableLambda(*le);
      if (state && ranges) return Text(fail(n + " with a mutable generator"));
      std::string args;
      const std::string next = "pork_gs" + k, previous = "pork_gp" + k;
      if (state) {
        // [algorithms.requirements]: the implementation can copy the
        // generator. Start each invocation from any state seen so far.
        // Select a single snapshot for all captures, then update a copy.
        step = "unsigned long " + next + " = " + i + " - " + r.f + " + 1ul; unsigned long " +
               previous + " = " + freeOrder("unsigned long") + " % " + next + "; ";
      }
      auto init = le->capture_init_begin();
      unsigned j = 0;
      for (const auto& cap : le->captures()) {
        const auto* v = cap.capturesVariable() ? dyn_cast<VarDecl>(cap.getCapturedVar()) : nullptr;
        const Expr* e = *init++;
        if (!v || !e || cap.getCaptureKind() != LCK_ByCopy || !v->getType().getNonReferenceType()->isArithmeticType())
          return Text(fail(n + " with captures other than arithmetic values copied into the lambda"));
        const std::string slot = "pork_gc" + k + "_" + std::to_string(j++);
        TRY(ct, cType(v->getType().getNonReferenceType().getUnqualifiedType()));
        TRY(value, expr(e));
        if (!args.empty()) args += ", ";
        if (state) {
          const std::string capacity = r.size.empty() ? arrayCap() : r.size;
          head += ct + " " + slot + "[" + capacity + " + 1ul]; " + slot + "[0] = " + value + "; ";
          step += slot + "[" + next + "] = " + slot + "[" + previous + "]; ";
          args += "&" + slot + "[" + next + "]";
        } else {
          head += ct + " " + slot + " = " + value + "; ";
          args += slot;
        }
      }
      TRY(name, lambdaFunction(*op, le, state));
      invoke = name + "(" + args + ")";
    }
  }
  if (!result->isArithmeticType() && !result->isEnumeralType()) return Text(fail(n + " with this generator result"));
  TRY(rt, cType(result.getUnqualifiedType()));
  const std::string value = "pork_gv" + k;
  TRY(converted, convertedValue(result, et, value));
  return Text("({ " + head + "for (unsigned long " + i + " = " + r.f + "; " + inRange(r, i) +
              "; ++" + i + ") { " + step + rt + " " + value + " = " + invoke + "; " + r.o + r.data +
              "[" + i + "] = " + converted + "; } (void)0; })");
}

// SLV-157: std::for_each(first, last, f) and std::for_each_n(first, n, f)
// ([alg.foreach]): f(*i) for every i of [first, last) or [first, first +
// n), in order, with n >= 0 and first + n in the container. f is a lambda
// (an expression or a local one) over scalar elements, and the result (f,
// or first + n) is not used. With an execution policy first (STN-204) as
// for std::transform: the calls share nothing written, so the order of the
// elements gives what any order gives.
std::optional<Text> Translator::forEachCall(const CallExpr& c) {
  const FunctionDecl* fd = c.getDirectCallee();
  if (fd == nullptr) return std::nullopt;
  std::string n = fd->getQualifiedNameAsString();
  bool ranges = isa<CXXOperatorCallExpr>(c);
  if (ranges) {
    if (!library::systemDeclaration(*fd)) return std::nullopt;
    if (n == "std::ranges::__for_each_fn::operator()") n = "std::ranges::for_each";
    else if (n == "std::ranges::__for_each_n_fn::operator()") n = "std::ranges::for_each_n";
    else return std::nullopt;
  } else if (n != "std::for_each" && n != "std::for_each_n") return std::nullopt;
  const unsigned a0 = ranges || policyFirst(c) ? 1 : 0;
  const bool counted = n.ends_with("_n");
  const bool whole = ranges && !counted && c.getNumArgs() == 4;
  const unsigned fun = a0 + (whole ? 1 : 2);
  if (c.getNumArgs() != fun + (ranges ? 2 : 1) || (ranges && !isa<CXXDefaultArgExpr>(c.getArg(fun + 1))))
    return Text(fail(n + " with these arguments (not translated yet)"));
  if (!resultUnused(c)) return Text(fail(n + " whose result is used (not translated yet)"));
  AlgoRange r;
  std::string pre;
  if (!counted) {
    auto ar = inputRange(n, c.getArg(a0), whole ? nullptr : c.getArg(a0 + 1));
    if (!ar) return Text(std::unexpected(ar.error()));
    r = *ar;
  } else {
    auto it = iterOf(c.getArg(a0));
    if (!it) return Text(std::unexpected(n + ": " + it.error()));
    const auto* spec = sequenceSpec(it->container->getType());
    if (spec == nullptr) return Text(fail(n + " over this container (not translated yet)"));
    QualType et = optionalValue(*spec).getCanonicalType();
    if (!et->isScalarType()) return Text(fail(n + " with a non-scalar element type (not translated yet)"));
    TRY(o, expr(it->container));
    TRY(ct, cType(et));
    TRY(count, expr(c.getArg(a0 + 1)));
    std::string k = std::to_string(++loops_);
    std::string cnt = "pork_an" + k;
    pre = "long " + cnt + " = (long)(" + count + "); ";
    if (!ranges)
      pre += "__CPROVER_assert(" + cnt + " >= 0, " + quoted("precondition of '" + n + "': n >= 0") + "); ";
    r = AlgoRange{*it, {c.getArg(a0 + 1), ""}, o, "pork_af" + k, "pork_al" + k, ct, spec};
    // [first, first + n) is a valid range: rangeHead asserts it.
    r.last.index = "(" + it->index + ") + (unsigned long)(" + cnt + " >= 0 ? " + cnt + " : 0)";
  }
  const Expr* p = c.getArg(fun);
  for (;;) {
    p = p->IgnoreImplicit();
    if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(p)) p = m->getSubExpr();
    else if (const auto* ce = dyn_cast<CXXConstructExpr>(p); ce != nullptr && ce->getNumArgs() == 1) p = ce->getArg(0);
    else break;
  }
  // SLV-172: the name of a function or a local function pointer (SLV-160)
  // whose parameter is a value: the element is only read.
  const std::string ei = "pork_ai" + std::to_string(loops_);
  if (auto sf = stdFunctionElementCall(c.getArg(fun), r.o + r.data + "[" + ei + "]", elementOf(r), true,
                                       c.getBeginLoc(), nullptr)) {
    if (!*sf) return Text(std::unexpected(sf->error()));  // SLV-174
    const std::string& i = ei;
    return Text("({ " + pre + rangeHead(r, n) + "for (unsigned long " + i + " = " + r.f + "; " + inRange(r, i) +
                "; ++" + i + ") { (void)(" + **sf + "); } (void)0; })");
  }
  if (auto fc = functionCallable(c.getArg(fun))) {
    const FunctionDecl& f0 = *fc->targets.front();
    if (f0.getNumParams() != 1 || f0.getParamDecl(0)->getType()->isReferenceType())
      return Text(fail(n + " with a function whose parameter is not a value (not translated yet)"));
    std::string i = "pork_ai" + std::to_string(loops_);
    TRY(call, targetsCall(fc->targets, fc->sel, r.o + r.data + "[" + i + "]", c.getBeginLoc()));
    return Text("({ " + pre + rangeHead(r, n) + "for (unsigned long " + i + " = " + r.f + "; " + inRange(r, i) +
                "; ++" + i + ") { (void)(" + call + "); } (void)0; })");
  }
  const LambdaExpr* le = dyn_cast<LambdaExpr>(p);
  const VarDecl* var = nullptr;
  if (le == nullptr) {
    const auto* dr = dyn_cast<DeclRefExpr>(p->IgnoreParenImpCasts());
    var = dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
    if (var == nullptr || !lambdaVars_.contains(var))
      return Text(fail(n + " without a lambda or a function (not translated yet)"));
    le = lambdaVars_.at(var);
  }
  QualType et = elementOf(r);
  const CXXMethodDecl* op = callOperatorFor(*le, et);
  if (op == nullptr || op->getNumParams() != 1) return Text(fail("no lambda call operator for " + et.getAsString()));
  std::string i = "pork_ai" + std::to_string(loops_);
  std::string elem = r.o + r.data + "[" + i + "]";
  std::string arg = viaPointer(op->getParamDecl(0)->getType(), op) ? "&" + elem : elem;
  TRY(call, lambdaCall(*op, *le, var, {arg}));
  return Text("({ " + pre + rangeHead(r, n) + "for (unsigned long " + i + " = " + r.f + "; " + inRange(r, i) +
              "; ++" + i + ") { (void)(" + call + "); } (void)0; })");
}

}  // namespace pork::ctranslate
