// The translation to C: list edits, iterators, std algorithms, scans, valid inputs.
#include "Translator.hpp"
#include "TranslatorAlgorithmDetail.hpp"
#include "Comparators.hpp"
#include "CObservingArray.hpp"
#include "MutableLambda.hpp"
#include "TranslationHarness.hpp"
#include "LibraryOrigin.hpp"

using namespace clang;

namespace pork::ctranslate {

// `a.begin(), a.end()` (or cbegin, cend) on the same std::array
// variable: the array, otherwise nullptr.
const Expr* Translator::wholeArray(const Expr* first, const Expr* last) const {
  auto call = [&](const Expr* e, bool begin) -> const Expr* {
    for (;;) {
      e = strip(e);
      if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(e)) e = m->getSubExpr();
      else if (const auto* ic = dyn_cast<ImplicitCastExpr>(e); ic != nullptr && ic->getCastKind() == CK_NoOp) e = ic->getSubExpr();
      else break;
    }
    const auto* mc = dyn_cast<CXXMemberCallExpr>(e);
    if (mc == nullptr || mc->getNumArgs() != 0 || mc->getMethodDecl() == nullptr) return nullptr;
    std::string name = memberName(*mc->getMethodDecl());
    if (begin ? (name != "begin" && name != "cbegin") : (name != "end" && name != "cend")) return nullptr;
    const Expr* object = mc->getImplicitObjectArgument();
    QualType t = object->getType().getNonReferenceType();
    if (stdArraySpec(t) == nullptr || ownedArray(t) == nullptr || !stablePath(object)) return nullptr;
    return object;
  };
  const Expr* a = call(first, true);
  const Expr* b = call(last, false);
  if (a == nullptr || b == nullptr) return nullptr;
  const auto* da = dyn_cast<DeclRefExpr>(strip(a));
  const auto* db = dyn_cast<DeclRefExpr>(strip(b));
  if (da == nullptr || db == nullptr || da->getDecl() != db->getDecl()) return nullptr;
  return a;
}

bool Translator::rangeElement(QualType et, bool scalar, bool records) {
  if (records && et->isRecordType()) return true;
  return et->isScalarType() && (!scalar || et->isIntegralOrEnumerationType() || et->isRealFloatingType());
}

std::expected<Translator::AlgoRange, std::string> Translator::algoRange(const std::string& n, const Expr* x, const Expr* y,
                                                                        bool scalar, bool records) {
  auto p = iterPair(x, y);
  if (!p) return std::unexpected(n + ": " + p.error());
  const auto* spec = sequenceSpec(p->first.container->getType());
  if (spec == nullptr) return fail(n + " over this container (not translated yet)");
  QualType et = optionalValue(*spec).getCanonicalType();
  if (!rangeElement(et, scalar, records)) return fail(n + " with a non-scalar element type (not translated yet)");
  TRY(o, expr(p->first.container));
  TRY(ct, cType(et));
  std::string k = std::to_string(++loops_);
  return AlgoRange{p->first, p->second, o, "pork_af" + k, "pork_al" + k, ct, spec};
}

// STN-191: two positions of the same array or data() as Stone permits them:
// `std::sort(a, a + 4)`, `std::fill(v.data(), v.data() + v.size(), 0)`.
std::optional<std::expected<Translator::AlgoRange, std::string>> Translator::positionRange(const std::string& n, const Expr* x, const Expr* y,
                                                                    bool scalar, bool records) {
  auto first = array_positions::position(x, ctx_);
  auto last = array_positions::position(y, ctx_);
  if (!first || !last || first->key != last->key || first->place() > last->place())
    return arrayIterRange(n, x, y, scalar, records);
  QualType et = first->element;
  if (!rangeElement(et.getCanonicalType(), scalar, records))
    return std::expected<AlgoRange, std::string>(fail(n + " with a non-scalar element type (not translated yet)"));
  auto o = expr(first->array);
  if (!o) return std::expected<AlgoRange, std::string>(std::unexpected(o.error()));
  auto ct = cType(et);
  if (!ct) return std::expected<AlgoRange, std::string>(std::unexpected(ct.error()));
  std::string k = std::to_string(++loops_);
  AlgoRange r{{x, ""}, {y, ""}, *o, "pork_af" + k, "pork_al" + k, *ct, nullptr};
  r.element = et;
  if (first->runTimeLength()) {
    const std::string end = "(" + *o + ").size";
    r.first.index = first->atEnd() ? end : "0ul";
    r.last.index = last->atEnd() ? end : "0ul";
  } else {
    r.data = ".v";
    r.size = std::to_string(*first->length) + "ul";
    r.first.index = std::to_string(first->at) + "ul";
    r.last.index = std::to_string(last->at) + "ul";
  }
  return r;
}

std::string Translator::rangeHead(const AlgoRange& r, const std::string& n) const {
  return "unsigned long " + r.f + " = " + r.first.index + "; unsigned long " + r.l + " = " + r.last.index +
         "; __CPROVER_assert(" + r.f + " <= " + r.l + " && " + r.l + " <= " + sizeOf(r) + ", " +
         quoted("precondition of '" + n + "': [first, last) is a valid range") + "); ";
}

// Loopvillkoret: inom intervallet och modellens storlek.
// SLV-130: PORK_LIM limits a loop over a sequence of the model, whose size
// is at most PORK_CAP in model A. A std::array or C array has its true size
// (r.size, a constant): a loop over it runs to that size, else model A would
// stop it at PORK_CAP without a finding and leave the rest unwritten
// (std::for_each over std::array<int, 64>).
std::string Translator::rangeLimit(const AlgoRange& r, const std::string& i) const {
  return r.size.empty() ? " && " + i + " < " + bound() : std::string();
}

std::string Translator::inRange(const AlgoRange& r, const std::string& i) const {
  return i + " < " + r.l + " && " + i + " < " + sizeOf(r) + rangeLimit(r, i);
}

// SLV-95: the whole of a std::span, `s.begin(), s.end()` on one span
// variable (wholeSpan): its model has the elements in `.data` and the size
// in `.size`, as a sequence's.
std::expected<Translator::AlgoRange, std::string> Translator::spanRange(const std::string& n, const Expr* span,
                                                                      bool scalar, bool records) {
  const auto* spec = silverSpanSpec(span->getType().getNonReferenceType());
  if (spec == nullptr) return fail(n + " over this span (not translated yet)");
  QualType et = spanElement(*spec).getCanonicalType();
  if (!rangeElement(et, scalar, records))
    return fail(n + " with a non-scalar element type (not translated yet)");
  TRY(o, expr(span));
  TRY(ct, cType(et));
  std::string k = std::to_string(++loops_);
  AlgoRange r{{span, "0ul"}, {span, "(" + o + ").size"}, o, "pork_af" + k, "pork_al" + k, ct, nullptr};
  r.element = et;
  return r;
}

// The range of std::ranges::copy(r, out): a std::span or a sequence that is
// a variable or field, all of it.
std::expected<Translator::AlgoRange, std::string> Translator::wholeRange(const std::string& n, const Expr* whole) {
  const Expr* w = strip(whole);
  if (silverSpanSpec(w->getType().getNonReferenceType()) != nullptr && stablePath(w)) return spanRange(n, w, false);
  const auto* spec = sequenceSpec(w->getType());
  if (spec == nullptr || !stablePath(w)) return fail(n + " over this range (not translated yet)");
  QualType et = optionalValue(*spec).getCanonicalType();
  if (!et->isScalarType()) return fail(n + " with a non-scalar element type (not translated yet)");
  TRY(o, expr(w));
  TRY(ct, cType(et));
  std::string k = std::to_string(++loops_);
  return AlgoRange{{w, "0ul"}, {w, "(" + o + ").size"}, o, "pork_af" + k, "pork_al" + k, ct, spec};
}

// `s.begin()` on a std::span<T> (writable) that is a variable or field: the
// span, otherwise nullptr.
const Expr* Translator::spanBegin(const Expr* e) const {
  for (;;) {
    e = strip(e);
    if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(e)) e = m->getSubExpr();
    else if (const auto* b = dyn_cast<CXXBindTemporaryExpr>(e)) e = b->getSubExpr();
    else if (const auto* ce = dyn_cast<CXXConstructExpr>(e); ce != nullptr && ce->getNumArgs() == 1) e = ce->getArg(0);
    else if (const auto* ic = dyn_cast<ImplicitCastExpr>(e); ic != nullptr && ic->getCastKind() == CK_NoOp) e = ic->getSubExpr();
    else break;
  }
  const auto* mc = dyn_cast<CXXMemberCallExpr>(e);
  if (mc == nullptr || mc->getNumArgs() != 0 || mc->getMethodDecl() == nullptr ||
      memberName(*mc->getMethodDecl()) != "begin")
    return nullptr;
  const Expr* object = mc->getImplicitObjectArgument();
  const auto* spec = silverSpanSpec(object->getType().getNonReferenceType());
  if (spec == nullptr || !writableSpan(*spec) || !stablePath(object)) return nullptr;
  return object;
}

// libstdc++'s iterator of a std::span: __normal_iterator<T*, span::__iter_tag>.
bool Translator::spanIterator(QualType t) const {
  const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(
      t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl());
  if (spec == nullptr || spec->getSpecializedTemplate()->getQualifiedNameAsString() != "__gnu_cxx::__normal_iterator" ||
      spec->getTemplateArgs().size() != 2 || spec->getTemplateArgs()[1].getKind() != TemplateArgument::Type)
    return false;
  const CXXRecordDecl* tag = spec->getTemplateArgs()[1].getAsType()->getAsCXXRecordDecl();
  const auto* parent = tag != nullptr ? dyn_cast<ClassTemplateSpecializationDecl>(tag->getParent()) : nullptr;
  return parent != nullptr && silverSpanSpec(ctx_.getCanonicalTagType(parent)) != nullptr;
}

// A call whose value is not used: an expression statement in a block.
bool Translator::discarded(const Expr& e) {
  DynTypedNodeList ps = ctx_.getParents(e);
  if (ps.size() == 1)
    if (const auto* w = ps[0].get<ExprWithCleanups>()) ps = ctx_.getParents(*w);
  return ps.size() == 1 && ps[0].get<CompoundStmt>() != nullptr;
}

// SLV-157: the first argument is an execution policy (std::execution::par).
bool Translator::policyFirst(const CallExpr& c) {
  const FunctionDecl* fd = c.getDirectCallee();
  if (fd == nullptr || fd->getNumParams() == 0) return false;
  const CXXRecordDecl* rd = fd->getParamDecl(0)->getType().getNonReferenceType()->getAsCXXRecordDecl();
  return rd != nullptr && rd->getQualifiedNameAsString().find("execution::") != std::string::npos &&
         rd->getName().ends_with("_policy");
}

// The value of e is not used: a statement of its own, or cast to void.
bool Translator::resultUnused(const Expr& e) {
  DynTypedNode node = DynTypedNode::create(static_cast<const Stmt&>(e));
  for (;;) {
    DynTypedNodeList ps = ctx_.getParents(node);
    if (ps.size() != 1) return false;
    if (ps[0].get<CompoundStmt>() != nullptr) return true;
    const auto* p = ps[0].get<Expr>();
    if (p == nullptr) return false;
    if (const auto* ce = dyn_cast<CastExpr>(p); ce != nullptr && ce->getType()->isVoidType()) return true;
    if (!isa<ExprWithCleanups, CXXBindTemporaryExpr, MaterializeTemporaryExpr, ImplicitCastExpr, ParenExpr>(p))
      return false;
    node = ps[0];
  }
}

// [alg.fold] and [alg.foreach] share the same source range. Keep fixed
// extents even when the sequence model uses a smaller dynamic bound.
std::expected<Translator::AlgoRange, std::string> Translator::inputRange(const std::string& n, const Expr* x,
                                                                       const Expr* y) {
  if (y != nullptr) {
    if (auto pr = positionRange(n, x, y, false)) return *pr;
    if (const Expr* span = wholeSpan(x, y)) return spanRange(n, span, false);
    return algoRange(n, x, y, false);
  }
  x = strip(x);
  const auto length = fixedArrayLength(x->getType());
  if (!length) return wholeRange(n, x);
  if (!stablePath(x)) return fail(n + " on a temporary array");
  QualType t = x->getType().getNonReferenceType();
  QualType et = t->isArrayType() ? QualType(t->getArrayElementTypeNoTypeQual(), 0) : stdArrayElement(t);
  if (!et->isScalarType()) return fail(n + " with non-scalar elements");
  TRY(o, expr(x));
  TRY(ct, cType(et));
  std::string k = std::to_string(++loops_);
  std::string size = std::to_string(*length) + "ul";
  return AlgoRange{{x, "0ul"}, {x, size}, o, "pork_af" + k, "pork_al" + k, ct, nullptr, ".v", size, et};
}

std::optional<Text> Translator::algoCall(const CallExpr& c) {
  const FunctionDecl* fd = c.getDirectCallee();
  if (fd == nullptr) return std::nullopt;
  std::string n = fd->getQualifiedNameAsString();
  const Expr* first = nullptr;
  const Expr* last = nullptr;
  const Expr* whole = nullptr;  // ranges::sort(c)
  std::optional<bool> greater;  // sort's comparator: std::greater (true) or std::less
  const LambdaExpr* projection = nullptr;
  const Expr* stdOrder = nullptr;
  const FieldDecl* key = nullptr;  // ranges::sort's projection &P::k
  const Expr* comp = nullptr;      // SLV-203: sort's comparator, a lambda or function of the program
  const Expr* middle = nullptr;    // SLV-205: inplace_merge's middle
  unsigned a0 = 0;              // 1 after an execution policy
  std::string base;             // SLV-227: the classic algorithm whose translation it takes
  const auto* niebloid = dyn_cast<CXXOperatorCallExpr>(&c);
  if (niebloid != nullptr && niebloid->getOperator() != OO_Call) return std::nullopt;
  if (niebloid != nullptr &&
      (n == "std::ranges::__fill_fn::operator()" || n == "std::ranges::__reverse_fn::operator()")) {
    // SLV-227: std::ranges::fill(r, value), fill(first, last, value),
    // reverse(r) and reverse(first, last) are std::fill's and
    // std::reverse's over [ranges::begin(r), ranges::end(r)) or [first,
    // last) ([alg.fill], [alg.reverse]), as statements.
    const bool fill = n == "std::ranges::__fill_fn::operator()";
    n = fill ? "std::ranges::fill" : "std::ranges::reverse";
    base = fill ? "std::fill" : "std::reverse";
    if (!resultUnused(c)) return Text(fail(n + " whose result is used (not translated yet)"));
    QualType t1 = c.getNumArgs() >= 2 ? c.getArg(1)->getType().getCanonicalType().getNonReferenceType() : QualType();
    const bool pair = c.getNumArgs() >= 3 && (t1->isPointerType() || iterSpec(t1) != nullptr) &&
                      ctx_.hasSameUnqualifiedType(t1, c.getArg(2)->getType().getNonReferenceType());
    if (c.getNumArgs() != 1u + (pair ? 2u : 1u) + (fill ? 1u : 0u))
      return Text(fail(n + " with these arguments (not translated yet)"));
    if (pair) {
      first = c.getArg(1);
      last = c.getArg(2);
      a0 = 1;  // fill's value is argument 3
    } else {
      QualType wt = c.getArg(1)->getType();
      if (!stablePath(c.getArg(1)) || (sequenceSpec(wt) == nullptr && !fixedArrayLength(wt) &&
                                       silverSpanSpec(wt.getNonReferenceType()) == nullptr))
        return Text(fail(n + " with these arguments (not translated yet)"));
      whole = c.getArg(1);
    }
  } else if (niebloid != nullptr) {
    // std::stable_sort and std::ranges::stable_sort share std::sort's
    // insertion sort; where the two differ is said at the insertion below.
    if (n != "std::ranges::__sort_fn::operator()" && n != "std::ranges::__stable_sort_fn::operator()")
      return std::nullopt;
    n = n == "std::ranges::__sort_fn::operator()" ? "std::ranges::sort" : "std::ranges::stable_sort";
    // SLV-204: the iterator form (first, last, comp, proj): arguments 1
    // and 2 are iterators or pointers of one type (the sentinel is the
    // iterator). Else the range form (r, comp, proj).
    auto iterator = [&](const Expr* e) {
      QualType t = e->getType().getCanonicalType().getNonReferenceType();
      return t->isPointerType() || iterSpec(t) != nullptr;
    };
    const bool pair = c.getNumArgs() >= 3 && !isa<CXXDefaultArgExpr>(c.getArg(2)) && iterator(c.getArg(1)) &&
                      ctx_.hasSameUnqualifiedType(c.getArg(1)->getType().getNonReferenceType(),
                                                  c.getArg(2)->getType().getNonReferenceType());
    const unsigned ci = pair ? 3 : 2;
    // The comparator: the default std::ranges::less, ranges::less or
    // ranges::greater given (SLV-167), or one of the program (SLV-203).
    bool defaults = c.getNumArgs() >= 2;
    if (c.getNumArgs() > ci && !isa<CXXDefaultArgExpr>(c.getArg(ci))) {
      greater = orderObject(c.getArg(ci));
      if (greater) stdOrder = c.getArg(ci);
      if (!greater) comp = c.getArg(ci);
    }
    // SLV-202: the projection `&P::k` (STN-261), a field of the elements.
    if (c.getNumArgs() > ci + 1 && !isa<CXXDefaultArgExpr>(c.getArg(ci + 1))) {
      key = projectedField(c.getArg(ci + 1));
      if (!key) projection = dyn_cast<LambdaExpr>(operationArgument(c.getArg(ci + 1)));
      defaults = defaults && (key != nullptr || projection != nullptr);
    }
    for (unsigned i = ci + 2; i < c.getNumArgs(); ++i) defaults = defaults && isa<CXXDefaultArgExpr>(c.getArg(i));
    if (!defaults) return Text(fail(n + " with these arguments (not translated yet)"));
    if (pair) {
      first = c.getArg(1);
      last = c.getArg(2);
    } else {
      // A std::span (SLV-204) as well as a sequence or an array.
      QualType wt = c.getArg(1)->getType();
      if (!stablePath(c.getArg(1)) ||
          (sequenceSpec(wt) == nullptr && !fixedArrayLength(wt) &&
           silverSpanSpec(wt.getNonReferenceType()) == nullptr))
        return Text(fail(n + " with these arguments (not translated yet)"));
      whole = c.getArg(1);
    }
  } else if (n == "std::fill" || n == "std::reverse" || n == "std::sort" || n == "std::stable_sort" ||
             n == "std::accumulate" || n == "std::iota" || n == "std::binary_search") {
    // SLV-157: std::fill with an execution policy writes every element once,
    // each in its own call (STN-204 checked the elements): as without it.
    if (policyFirst(c)) {
      if (n != "std::fill") return std::nullopt;
      a0 = 1;
    }
    bool sort = n == "std::sort" || n == "std::stable_sort";
    unsigned want = a0 + (n == "std::reverse" || sort ? 2 : 3);
    // SLV-112: std::accumulate(first, last, init, op).
    if (n == "std::accumulate" && c.getNumArgs() == 4) want = 4;
    // SLV-167: sort with std::less or std::greater as its comparator.
    // SLV-203: another comparator is called as the program's function.
    if (sort && c.getNumArgs() == 3) {
      greater = orderObject(c.getArg(2));
      if (greater) stdOrder = c.getArg(2);
      if (!greater) comp = c.getArg(2);
      want = 3;
    }
    if (c.getNumArgs() != want) return Text(fail(n + " with these arguments (not translated yet)"));
    first = c.getArg(a0);
    last = c.getArg(a0 + 1);
  } else if (n == "std::make_heap" || n == "std::push_heap" || n == "std::pop_heap" || n == "std::sort_heap" ||
             n == "std::is_heap" || n == "std::is_sorted" || n == "std::partial_sort" || n == "std::nth_element") {
    // SLV-206: the heap operations over scalars, with operator<, std::less
    // or std::greater (SLV-167); SLV-208: is_sorted, partial_sort and
    // nth_element the same way (the last two with a middle).
    if (policyFirst(c)) return std::nullopt;
    const unsigned base = n == "std::partial_sort" || n == "std::nth_element" ? 3 : 2;
    if (c.getNumArgs() == base + 1) {
      greater = orderObject(c.getArg(base));
      if (!greater) return Text(fail(n + " with a comparator of the program (not translated yet)"));
    } else if (c.getNumArgs() != base) {
      return Text(fail(n + " with these arguments (not translated yet)"));
    }
    first = c.getArg(0);
    if (base == 3) middle = c.getArg(1);
    last = c.getArg(base - 1);
  } else if (n == "std::inplace_merge") {
    // SLV-205: inplace_merge(first, middle, last[, comp]) is the stable
    // sort of [first, last) once both halves are sorted: the merge keeps
    // the order of equivalent elements, those of the first half first
    // ([alg.merge]), as a stable sort of the two halves one after the
    // other does. The halves are checked, then sorted as std::stable_sort.
    if (policyFirst(c)) return std::nullopt;
    if (c.getNumArgs() == 4) {
      greater = orderObject(c.getArg(3));
      if (!greater) comp = c.getArg(3);
    } else if (c.getNumArgs() != 3) {
      return Text(fail(n + " with these arguments (not translated yet)"));
    }
    first = c.getArg(0);
    middle = c.getArg(1);
    last = c.getArg(2);
  } else {
    return std::nullopt;
  }
  if (base.empty()) base = n;
  const bool sorting = n == "std::sort" || n == "std::stable_sort" ||
                       n == "std::ranges::sort" || n == "std::ranges::stable_sort";
  const bool records = sorting || comp != nullptr || key != nullptr;
  AlgoRange r;
  if (const auto length = whole != nullptr ? fixedArrayLength(whole->getType()) : std::nullopt) {
    // SLV-131: all of a std::array or a C array, as std::sort over its two
    // ends: the elements in `.v`, the size N from the type.
    QualType et = whole->getType().getNonReferenceType()->isArrayType()
                      ? QualType(whole->getType().getNonReferenceType()->getArrayElementTypeNoTypeQual(), 0)
                      : stdArrayElement(whole->getType());
    et = et.getCanonicalType();
    if (!projectable(et, key) && ((!sorting && comp == nullptr) || key != nullptr || !et->isRecordType()))
      return Text(fail(n + " with a non-scalar element type (not translated yet)"));
    TRY(o, expr(whole));
    TRY(ct, cType(et));
    std::string k = std::to_string(++loops_);
    r = AlgoRange{{whole, "0ul"}, {whole, std::to_string(*length) + "ul"}, o, "pork_af" + k, "pork_al" + k, ct, nullptr};
    r.element = et;
    r.data = ".v";
    r.size = std::to_string(*length) + "ul";
  } else if (whole != nullptr && silverSpanSpec(whole->getType().getNonReferenceType()) != nullptr) {
    auto sr = spanRange(n, whole, true, records);  // SLV-204: all of a std::span
    if (!sr) return Text(std::unexpected(sr.error()));
    r = *sr;
  } else if (whole != nullptr) {
    const auto* spec = sequenceSpec(whole->getType());
    QualType et = optionalValue(*spec).getCanonicalType();
    if (!projectable(et, key) && ((!sorting && comp == nullptr) || key != nullptr || !et->isRecordType()))
      return Text(fail(n + " with a non-scalar element type (not translated yet)"));
    TRY(o, expr(whole));
    TRY(ct, cType(et));
    std::string k = std::to_string(++loops_);
    r = AlgoRange{{whole, "0ul"}, {whole, "(" + o + ").size"}, o, "pork_af" + k, "pork_al" + k, ct, spec};
  } else if (const Expr* s = wholeSpan(first, last)) {  // SLV-95: all of a std::span
    auto sr = spanRange(n, s, base != "std::fill", records);
    if (!sr) return Text(std::unexpected(sr.error()));
    r = *sr;
  } else if (auto pr = positionRange(n, first, last, base != "std::fill", records)) {  // STN-191
    if (!*pr) return Text(std::unexpected(pr->error()));
    r = **pr;
  } else {
    auto ar = algoRange(n, first, last, base != "std::fill", records);
    if (!ar) return Text(std::unexpected(ar.error()));
    r = *ar;
  }
  // SLV-202: the projection's field is one of the elements' class.
  if (key != nullptr && !projectable(elementOf(r).getCanonicalType(), key))
    return Text(fail(n + " with a non-scalar element type (not translated yet)"));
  std::string k = std::to_string(loops_);
  std::string i = "pork_ai" + k, j = "pork_aj" + k, t = "pork_at" + k;
  std::string head = rangeHead(r, n);
  if (n == "std::make_heap" || n == "std::push_heap" || n == "std::pop_heap" || n == "std::sort_heap" ||
      n == "std::is_heap" || n == "std::is_sorted" || n == "std::partial_sort" || n == "std::nth_element") {
    QualType et = elementOf(r).getCanonicalType();
    if (!et->isIntegralOrEnumerationType() && !et->isRealFloatingType())
      return Text(fail(n + " with a non-scalar element type (not translated yet)"));
    std::string m;  // SLV-208: the middle (nth), checked in [first, last]
    if (middle != nullptr) {
      auto mi = middleIndex(r, n, first, middle);
      if (!mi) return Text(std::unexpected(mi.error()));
      m = "pork_am" + k;
      const char* parts = n == "std::nth_element" ? "[first, nth) and [nth, last) are valid ranges"
                                                  : "[first, middle) and [middle, last) are valid ranges";
      head += "unsigned long " + m + " = " + *mi + "; __CPROVER_assert(" + r.f + " <= " + m + " && " + m +
              " <= " + r.l + ", " + quoted("precondition of '" + n + "': " + parts) + "); ";
    }
    return heapAlgorithm(r, n, greater.value_or(false), head, m);
  }
  // SLV-71: fill konverterar värdet till elementtypen vid varje
  // tilldelning (`*first = value`), accumulate summan till startvärdets typ
  // (`init = init + *first`). Kontrollen ligger i loopen: ett tomt
  // intervall konverterar inget.
  if (base == "std::fill") {
    const Expr* value = c.getArg(a0 + 2);
    QualType vt = value->getType().getNonReferenceType().getUnqualifiedType().getCanonicalType();
    TRY(vct, cType(vt));
    TRY(v, expr(value));
    TRY(conv, convertedValue(vt, elementOf(r), t));
    return Text("({ " + head + vct + " " + t + " = " + v + "; for (unsigned long " + i + " = " + r.f + "; " +
                inRange(r, i) + "; ++" + i + ") " + r.o + r.data + "[" + i + "] = " + conv + "; })");
  }
  if (n == "std::accumulate") {
    QualType rt = c.getType().getCanonicalType();
    if (!rt->isIntegralOrEnumerationType() && !rt->isRealFloatingType())
      return Text(fail(n + " with a non-scalar result (not translated yet)"));
    QualType et = elementOf(r).getCanonicalType();
    if (!et->isIntegralOrEnumerationType() && !et->isRealFloatingType())
      return Text(fail(n + " over non-scalar elements (not translated yet)"));
    TRY(rct, cType(rt));
    TRY(init, expr(c.getArg(2)));
    if (c.getNumArgs() == 4) {
      // [accumulate]: acc = op(std::move(acc), *i) for each i in order;
      // op's result is converted to the type of init as by an assignment.
      auto step = accumulateStep(n, c.getArg(3), rt, et, t, r.o + r.data + "[" + i + "]");
      if (!step) return Text(std::unexpected(step.error()));
      return Text("({ " + head + rct + " " + t + " = " + init + "; for (unsigned long " + i + " = " + r.f + "; " +
                  inRange(r, i) + "; ++" + i + ") { " + *step + " } " + t + "; })");
    }
    TRY(sct, cType(arithmeticCommon(rt, et)));
    TRY(sum, convertedValue(arithmeticCommon(rt, et), rt,
                            "((" + sct + ")" + t + " + (" + sct + ")" + r.o + r.data + "[" + i + "])", nullptr, true));
    return Text("({ " + head + rct + " " + t + " = " + init + "; for (unsigned long " + i + " = " + r.f + "; " +
                inRange(r, i) + "; ++" + i + ") " + t + " = " + sum + "; " + t + "; })");
  }
  // SLV-167: iota assigns value and then increments it, for each element
  // ([numeric.iota]): the last increment happens too.
  if (n == "std::iota") {
    const Expr* value = c.getArg(2);
    QualType vt = value->getType().getNonReferenceType().getUnqualifiedType().getCanonicalType();
    bool wide = vt->isRealFloatingType() ||
                (vt->isIntegerType() && !vt->isBooleanType() && !vt->isEnumeralType() &&
                 ctx_.getTypeSize(vt) >= ctx_.getTypeSize(ctx_.IntTy) && !vt->isAnyCharacterType());
    if (!wide) return Text(fail(n + " with a value of this type (not translated yet)"));
    TRY(vct, cType(vt));
    TRY(v, expr(value));
    TRY(conv, convertedValue(vt, elementOf(r), t));
    return Text("({ " + head + vct + " " + t + " = " + v + "; for (unsigned long " + i + " = " + r.f + "; " +
                inRange(r, i) + "; ++" + i + ") { " + r.o + r.data + "[" + i + "] = " + conv + "; " + t + " = " + t +
                " + 1; } })");
  }
  // SLV-167: binary_search checks that the range is partitioned with
  // respect to `e < value` and `!(value < e)` ([alg.binary.search]) and
  // then tells whether an element is equivalent to value.
  if (n == "std::binary_search") {
    const Expr* value = c.getArg(2);
    QualType vt = value->getType().getNonReferenceType().getUnqualifiedType().getCanonicalType();
    QualType et = elementOf(r).getCanonicalType();
    if (!vt->isArithmeticType() || !et->isArithmeticType() || vt->isEnumeralType() || et->isEnumeralType())
      return Text(fail(n + " over non-arithmetic elements or value (not translated yet)"));
    TRY(vct, cType(vt));
    TRY(v, expr(value));
    std::string e = r.o + r.data + "[" + i + "]";
    auto order = searchOrder(n, et, e, vt, t);
    std::string below = "pork_ab" + k, above = "pork_aa" + k, found = "pork_ar" + k;
    return Text("({ " + head + vct + " " + t + " = " + v + "; _Bool " + below + " = 1, " + above + " = 0, " + found +
                " = 0; " + order.setup + "for (unsigned long " + i + " = " + r.f + "; " + inRange(r, i) + "; ++" + i +
                ") { " + order.update + "__CPROVER_assert(!(" + e + " < " + t + ") || " + below + ", " +
                quoted("precondition of '" + n + "': [first, last) is partitioned with respect to value") +
                "); __CPROVER_assert((" + t + " < " + e + ") || !" + above + ", " +
                quoted("precondition of '" + n + "': [first, last) is partitioned with respect to value") +
                "); if (!(" + e + " < " + t + ")) " + below + " = 0; if (" + t + " < " + e + ") " + above +
                " = 1; if (!(" + e + " < " + t + ") && !(" + t + " < " + e + ")) " + found + " = 1; } " + order.limit + found +
                "; })");
  }
  if (base == "std::reverse")
    return Text("({ " + head + "for (unsigned long " + i + " = 0; " + i + " < (" + r.l + " - " + r.f + ") / 2 && " +
                r.l + " <= " + sizeOf(r) + rangeLimit(r, i) + "; ++" + i + ") { " + r.et + " " + t +
                " = " + r.o + r.data + "[" + r.f + " + " + i + "]; " + r.o + r.data + "[" + r.f + " + " + i + "] = " + r.o +
                r.data + "[" + r.l + " - 1 - " + i + "]; " + r.o + r.data + "[" + r.l + " - 1 - " + i + "] = " + t + "; } })");
  // sort: insättningssortering. För flyttal är < en strikt svag ordning
  // bara utan NaN ([alg.sorting]).
  // SLV-202: with a projection the elements compare by that field, and
  // elements with equivalent keys may end in any order (std::ranges::sort
  // is not stable, [sort]): an insertion may pass an equivalent element or
  // not.
  auto at = [&](const std::string& x) { return key != nullptr ? "(" + x + ")." + key->getNameAsString() : x; };
  std::string nan;
  if ((key != nullptr ? key->getType() : elementOf(r))->isRealFloatingType())
    nan = "for (unsigned long " + i + " = " + r.f + "; " + inRange(r, i) + "; ++" + i + ") __CPROVER_assert(" +
          at(r.o + r.data + "[" + i + "]") + " == " + at(r.o + r.data + "[" + i + "]") + ", " +
          quoted("precondition of '" + n + "': operator< is a strict weak ordering (no NaN)") + "); ";
  // std::sort is not stable ([sort]): equivalent elements may come out in
  // any order. For integers and enumerations equivalent elements are equal,
  // so the stable insertion sort is exact; -0.0 and 0.0 are equivalent and
  // still tell apart (signbit, 1 / x), and with a projection (SLV-202)
  // elements with equivalent keys differ in their other fields, so there an
  // element may also move past an equivalent one, by a free choice: every
  // order of the equivalent elements is a result. std::stable_sort keeps
  // the stable model, with or without a projection.
  bool stable = n == "std::stable_sort" || n == "std::ranges::stable_sort" || n == "std::inplace_merge";
  std::string m;  // SLV-205: the middle's index, its checks in head
  if (middle != nullptr) {
    auto mi = middleIndex(r, n, first, middle);
    if (!mi) return Text(std::unexpected(mi.error()));
    m = "pork_am" + k;
    head += "unsigned long " + m + " = " + *mi + "; __CPROVER_assert(" + r.f + " <= " + m + " && " + m + " <= " + r.l +
            ", " + quoted("precondition of '" + n + "': [first, middle) and [middle, last) are valid ranges") + "); ";
  }
  // A typed standard comparator can convert the key before comparing.
  // Never substitute a comparison of the original values in that case.
  if (stdOrder && (projection || (!key && elementOf(r)->isRecordType()))) {
    const auto* cls = dyn_cast_or_null<ClassTemplateSpecializationDecl>(stdOrder->getType()->getAsCXXRecordDecl());
    if (cls && cls->getTemplateArgs().size() == 1) {
      QualType arg = cls->getTemplateArgs()[0].getAsType();
      QualType value = elementOf(r).getCanonicalType().getUnqualifiedType();
      if (projection) {
        const auto* op = callOperatorFor(*projection, value);
        if (!op) return Text(fail(n + " with this projection"));
        value = op->getReturnType();
      }
      if (!arg->isVoidType() && !ctx_.hasSameUnqualifiedType(arg, value))
        return Text(fail(n + " with a converting comparator"));
    }
  }
  if (comp != nullptr || projection != nullptr || (key == nullptr && elementOf(r)->isRecordType()))
    return comparatorSort(r, n, comp, key, stable, head, m, projection, greater.value_or(false));
  if (!m.empty()) {
    // both halves sorted with respect to operator< (or std::greater)
    std::string cur = at(r.o + r.data + "[" + i + "]"), pre = at(r.o + r.data + "[" + i + " - 1]");
    head += "for (unsigned long " + i + " = " + r.f + " + 1; " + inRange(r, i) + "; ++" + i + ") if (" + i +
            " != " + m + ") __CPROVER_assert(!(" + (greater.value_or(false) ? pre + " < " + cur : cur + " < " + pre) +
            "), " + quoted("precondition of '" + n + "': [first, middle) and [middle, last) are sorted") + "); ";
  }
  std::string prev = at(r.o + r.data + "[" + j + " - 1]");
  std::string before = greater.value_or(false) ? prev + " < " + at(t) : at(t) + " < " + prev;
  if (!stable && (key != nullptr || elementOf(r)->isRealFloatingType()))
    before = "(" + before + " || (!(" + prev + " < " + at(t) + ") && !(" + at(t) + " < " + prev + ") && " +
             freeOrder() + "))";
  return Text("({ " + head + nan + "for (unsigned long " + i + " = " + r.f + " + 1; " + inRange(r, i) + "; ++" + i +
              ") { " + r.et + " " + t + " = " + r.o + r.data + "[" + i + "]; unsigned long " + j + " = " + i +
              "; while (" + j + " > " + r.f + " && " + before + ") { " + r.o +
              r.data + "[" + j + "] = " + r.o + r.data + "[" + j + " - 1]; " + j + " = " + j + " - 1; } " + r.o + r.data + "[" +
              j + "] = " + t + "; } })");
}

// SLV-209: std::lower_bound and std::upper_bound(first, last, value) over
// a sequence of numbers, without a comparator. [alg.binary.search] asks
// only that [first, last) be partitioned with respect to e < value (lower)
// or !(value < e) (upper), not sorted: checked on every element. The
// result is the first position where e < value fails (lower) or value < e
// holds (upper), last if there is none.
std::optional<std::expected<Translator::Iter, std::string>> Translator::boundLoop(const CallExpr& c) {
  const FunctionDecl* fd = c.getDirectCallee();
  if (fd == nullptr || isa<CXXOperatorCallExpr>(c)) return std::nullopt;
  std::string n = fd->getQualifiedNameAsString();
  if (n != "std::lower_bound" && n != "std::upper_bound") return std::nullopt;
  if (c.getNumArgs() != 3) return fail(n + " with a comparator (not translated yet)");
  auto p = iterPair(c.getArg(0), c.getArg(1));
  if (!p) return std::unexpected(n + ": " + p.error());
  const auto* spec = sequenceSpec(p->first.container->getType());
  if (spec == nullptr) return fail(n + " over this container (not translated yet)");
  QualType et = optionalValue(*spec).getCanonicalType();
  QualType vt = c.getArg(2)->getType().getNonReferenceType().getUnqualifiedType().getCanonicalType();
  if (!et->isArithmeticType() || !vt->isArithmeticType() || et->isEnumeralType() || vt->isEnumeralType())
    return fail(n + " over non-arithmetic elements or value (not translated yet)");
  TRY(o, expr(p->first.container));
  TRY(vct, cType(vt));
  TRY(v, expr(c.getArg(2)));
  std::string k = std::to_string(++loops_);
  std::string f = "pork_bf" + k, l = "pork_bl" + k, i = "pork_bi" + k, t = "pork_bt" + k, r = "pork_br" + k,
              seen = "pork_bs" + k, h = "pork_bh" + k;
  const bool lower = n == "std::lower_bound";
  std::string e = o + ".data[" + i + "]";
  std::string hit = lower ? "!(" + e + " < " + t + ")" : "(" + t + " < " + e + ")";
  auto order = searchOrder(n, et, e, vt, t);
  std::string what = lower ? "e < value" : "!(value < e)";
  return Iter{p->first.container,
              "({ unsigned long " + f + " = " + p->first.index + "; unsigned long " + l + " = " + p->second.index +
                  "; __CPROVER_assert(" + f + " <= " + l + " && " + l + " <= " + o + ".size, " +
                  quoted("precondition of '" + n + "': [first, last) is a valid range") + "); " + vct + " " + t +
                  " = " + v + "; unsigned long " + r + " = " + l + "; _Bool " + seen + " = 0; " + order.setup + "for (unsigned long " +
                  i + " = " + f + "; " + i + " < " + l + " && " + i + " < " + o + ".size; ++" + i + ") { " +
                  order.update + "_Bool " + h + " = " + hit + "; __CPROVER_assert(" + h + " || !" + seen + ", " +
                  quoted("precondition of '" + n + "': [first, last) is partitioned with respect to " + what) +
                  "); if (" + h + " && !" + seen + ") " + r + " = " + i + "; if (" + h + ") " + seen + " = 1; } " + order.limit + r +
                  "; })"};
}

namespace {
// SLV-48: a copy of t holds values only, nothing that refers to other
// objects: arithmetic and enum types, std::vector, std::basic_string,
// std::array and std::optional of such, and classes of the program whose
// bases and fields are such. A pointer, a reference, a view (std::span,
// std::string_view) or any other class may reach state outside the copy.
bool valuesOnly(QualType t, int depth = 0) {
  t = t.getCanonicalType().getNonReferenceType();
  if (depth > 8) return false;
  if (t->isArithmeticType() || t->isEnumeralType()) return true;
  if (const auto* at = dyn_cast<ConstantArrayType>(t.getTypePtr())) return valuesOnly(at->getElementType(), depth + 1);
  const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
  if (rd == nullptr || !rd->hasDefinition()) return false;
  if (const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(rd); spec != nullptr && library::inStdNamespace(*spec)) {
    const std::string name = spec->getName().str();
    if (name != "vector" && name != "basic_string" && name != "array" && name != "optional") return false;
    const TemplateArgumentList& args = spec->getTemplateArgs();
    return args.size() >= 1 && args[0].getKind() == TemplateArgument::Type && valuesOnly(args[0].getAsType(), depth + 1);
  }
  if (library::systemDeclaration(*rd)) return false;
  for (const CXXBaseSpecifier& b : rd->getDefinition()->bases())
    if (!valuesOnly(b.getType(), depth + 1)) return false;
  for (const FieldDecl* f : rd->getDefinition()->fields())
    if (f->isMutable() || !valuesOnly(f->getType(), depth + 1)) return false;
  return true;
}
}  // namespace

std::optional<std::expected<Translator::Scan, std::string>> Translator::scan(const CallExpr& c) {
  static const std::set<std::string> algos{"find", "find_if", "find_if_not", "any_of",
                                           "all_of", "none_of", "count", "count_if"};
  const FunctionDecl* f = c.getDirectCallee();
  if (f == nullptr) return std::nullopt;
  Scan out;
  const Expr* projection = nullptr;
  const Expr* what = nullptr;
  if (const auto* oc = dyn_cast<CXXOperatorCallExpr>(&c); oc != nullptr && oc->getOperator() == OO_Call) {
    const auto* md = dyn_cast<CXXMethodDecl>(f);
    std::string n = md != nullptr ? md->getParent()->getQualifiedNameAsString() : "";
    if (!n.starts_with("std::ranges::__") || !n.ends_with("_fn")) return std::nullopt;
    out.algo = n.substr(15, n.size() - 18);
    if (!algos.contains(out.algo) && out.algo != "contains" && out.algo != "find_last" &&
        out.algo != "find_last_if" && out.algo != "find_last_if_not") return std::nullopt;
    std::string full = "std::ranges::" + out.algo;
    const bool pair = c.getNumArgs() == 5;
    if (!pair && c.getNumArgs() != 4) return fail(full + " with these arguments");
    const Expr* range = c.getArg(1);
    what = c.getArg(pair ? 3 : 2);
    if (!isa<CXXDefaultArgExpr>(c.getArg(c.getNumArgs() - 1)))
      projection = operationArgument(c.getArg(c.getNumArgs() - 1));
    out.container = range;
    if (pair) {
      auto read = [&]() -> std::expected<AlgoRange, std::string> {
        const Expr* last = c.getArg(2);
        if (auto pos = positionRange(full, range, last, true, true)) return *pos;
        if (const Expr* span = wholeSpan(range, last)) return spanRange(full, span, true, true);
        return algoRange(full, range, last, true, true);
      };
      auto r = read();
      if (!r) return std::unexpected(r.error());
      out.container = r->first.container;
      out.element = elementOf(*r);
      out.o = r->o + r->data;
      out.size = sizeOf(*r);
      out.start = r->first.index;
      out.end = r->last.index;
      out.pre = "__CPROVER_assert(pork_fs <= pork_fe && pork_fe <= " + out.size + ", " +
                quoted("precondition of '" + full + "': [first, last) is a valid range") + "); ";
    } else {
      if (!stablePath(range)) return fail(full + " over an unstable range");
      TRY(o, expr(range));
      out.start = "0ul";
      QualType t = range->getType().getNonReferenceType();
      if (auto length = fixedArrayLength(t)) {
        out.element = t->isArrayType() ? QualType(t->getArrayElementTypeNoTypeQual(), 0) : stdArrayElement(t);
        out.o = o + ".v";
        out.size = out.end = std::to_string(*length) + "ul";
      } else {
        out.end = "(" + o + ").size";
        if (const auto* span = silverSpanSpec(t)) {
          out.element = spanElement(*span);
          out.o = o + ".data";
        } else if (!sequenceSpec(t)) return fail(full + " over a non-sequence");
      }
    }
  } else if (const auto* mc = dyn_cast<CXXMemberCallExpr>(&c); mc && mc->getMethodDecl() &&
             memberName(*mc->getMethodDecl()) == "remove_if" && c.getNumArgs() == 1 &&
             listSpec(ctx_.getCanonicalTagType(mc->getMethodDecl()->getParent()))) {
    out.container = mc->getImplicitObjectArgument();
    if (!stablePath(out.container)) return fail("list::remove_if on an unstable path");
    if (auto why = listMoves(out.container, &c, "std::list", "remove_if")) return fail(*why);
    out.algo = "erase_if";
    what = c.getArg(0);
    TRY(o, expr(out.container));
    out.start = "0ul";
    out.end = "(" + o + ").size";
  } else if (auto er = eraseRemove(c)) {
    // SLV-55, STN-85: `v.erase(std::remove(v.begin(), v.end(), x), v.end());`
    // as a statement is std::erase(v, x), and with std::remove_if
    // std::erase_if(v, pred) ([vector.erasure], [string.erasure] define those
    // as this form).
    if (!*er) return std::unexpected(er->error());
    out.algo = (*er)->second;
    out.container = (*er)->first;
    what = cast<CallExpr>(throughIterConversions(cast<CXXMemberCallExpr>(c).getArg(0)))->getArg(2);
    auto o = expr(out.container);
    if (!o) return std::unexpected(o.error());
    out.start = "0ul";
    out.end = "(" + *o + ").size";
  } else if (std::string en = f->getQualifiedNameAsString();
             (en == "std::erase" || en == "std::erase_if") && c.getNumArgs() == 2 &&
             sequenceSpec(c.getArg(0)->getType()) != nullptr) {
    // SLV-55: std::erase(c, x), std::erase_if(c, pred) ([vector.erasure],
    // [string.erasure]) över hela behållaren.
    out.algo = en.substr(5);
    if (!stablePath(c.getArg(0))) return fail(en + " on a container that is not a variable or field");
    out.container = c.getArg(0);
    what = c.getArg(1);
    auto o = expr(out.container);
    if (!o) return std::unexpected(o.error());
    out.start = "0ul";
    out.end = "(" + *o + ").size";
  } else {
    std::string n = f->getQualifiedNameAsString();
    if (!n.starts_with("std::") || !algos.contains(n.substr(5))) return std::nullopt;
    out.algo = n.substr(5);
    // SLV-157: count and count_if with an execution policy (STN-204) read
    // each element once, in its own call: proved as without it.
    const unsigned a0 = policyFirst(c) ? 1 : 0;
    if (a0 == 1 && out.algo != "count" && out.algo != "count_if")
      return fail(n + " with an execution policy (not translated yet)");
    if (c.getNumArgs() != a0 + 3) return fail(n + " with these arguments (not translated yet)");
    what = c.getArg(a0 + 2);
    // STN-191: positions in an array or a std::array (`a.begin()` on a
    // std::array is a pointer): count and count_if, which give a number, and
    // all_of, any_of and none_of, which give a bool. Not the find
    // algorithms, whose result is a position.
    if (out.algo == "count" || out.algo == "count_if" || out.algo == "all_of" || out.algo == "any_of" ||
        out.algo == "none_of")
      if (auto pr = positionRange(n, c.getArg(a0), c.getArg(a0 + 1), false)) {
        if (!*pr) return std::unexpected(pr->error());
        const AlgoRange& r = **pr;
        out.container = nullptr;
        out.element = elementOf(r);
        out.o = r.o + r.data;
        out.size = sizeOf(r);
        out.start = r.first.index;
        out.end = r.last.index;
        out.pre = "__CPROVER_assert(pork_fs <= pork_fe && pork_fe <= " + out.size + ", " +
                  quoted("precondition of '" + n + "': [first, last) is a valid range") + "); ";
      }
    if (out.element.isNull()) {
    auto p = iterPair(c.getArg(a0), c.getArg(a0 + 1));
    if (!p) return std::unexpected(n + ": " + p.error());
    out.container = p->first.container;
    out.start = p->first.index;
    out.end = p->second.index;
    out.pre = "__CPROVER_assert(pork_fs <= pork_fe, " +
              quoted("precondition of '" + n + "': [first, last) is a valid range") + "); ";
    }
  }
  QualType et = out.element;
  std::string elem = out.o + "[pork_fs]";
  if (et.isNull()) {
    const ClassTemplateSpecializationDecl* spec = sequenceSpec(out.container->getType());
    if (spec == nullptr) return fail("std::" + out.algo + " over this container (not translated yet)");
    et = optionalValue(*spec);
    auto o = expr(out.container);
    if (!o) return std::unexpected(o.error());
    elem = *o + ".data[pork_fs]";
  }
  if (projection) {
    if (const FieldDecl* key = projectedField(projection); key && projectable(et, key)) {
      elem = "(" + elem + ")." + key->getNameAsString();
      et = key->getType();
    } else if (const auto* le = dyn_cast<LambdaExpr>(projection)) {
      const auto* op = callOperatorFor(*le, et.getCanonicalType().getUnqualifiedType());
      if (!op || le->capture_size() || op->getNumParams() != 1 || !op->isConst() ||
          !readsKey(op->getParamDecl(0)->getType(), et) || !op->getReturnType()->isIntegralOrEnumerationType())
        return fail("unsupported search projection");
      TRY(value, lambdaCall(*op, *le, nullptr, {viaPointer(op->getParamDecl(0)->getType(), op) ? "&" + elem : elem}));
      et = op->getReturnType();
      TRY(ct, cType(et));
      // A compound literal is an lvalue even for a const-reference predicate.
      elem = "((" + ct + "){ " + value + " })";
    } else return fail("unsupported search projection");
  }
  if (out.algo != "find" && out.algo != "find_last" && out.algo != "contains" &&
      out.algo != "count" && out.algo != "erase") {
    const Expr* target = operationArgument(what);
    const auto* d = dyn_cast<DeclRefExpr>(target->IgnoreParenImpCasts());
    const auto* fn = d ? dyn_cast<FunctionDecl>(d->getDecl()) : nullptr;
    auto functor = functionObjectOperator(target->getType(), out.algo, false);
    if (fn || functor) {
      if (functor && !*functor) return std::unexpected(functor->error());
      std::string self;
      if (functor) {
        fn = **functor;
        TRY(ct, cType(target->getType().getUnqualifiedType()));
        TRY(init, expr(target));
        self = "pork_pred" + std::to_string(++loops_);
        out.pre += ct + " " + self + " = " + init + "; ";
      }
      if (!fn || fn->getNumParams() != 1 || !readsKey(fn->getParamDecl(0)->getType(), et) ||
          !fn->getReturnType()->isBooleanType()) return fail("unsupported search predicate");
      TRY(value, keyMethodCall(*fn, self, {elem}));
      out.match = "(" + value + ")";
      return out;
    }
    const Expr* p = what;
    for (;;) {
      p = p->IgnoreImplicit();
      if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(p)) p = m->getSubExpr();
      else if (const auto* ce = dyn_cast<CXXConstructExpr>(p); ce != nullptr && ce->getNumArgs() == 1)
        p = ce->getArg(0);
      else break;
    }
    const LambdaExpr* le = dyn_cast<LambdaExpr>(p);
    const VarDecl* var = nullptr;
    if (le == nullptr) {
      const auto* dr = dyn_cast<DeclRefExpr>(p->IgnoreParenImpCasts());
      var = dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
      if (var == nullptr || !lambdaVars_.contains(var)) return fail("std::" + out.algo + " without a lambda");
      le = lambdaVars_.at(var);
    }
    const CXXMethodDecl* op = callOperatorFor(*le, et);
    if (op == nullptr || op->getNumParams() != 1) return fail("no lambda call operator for " + et.getAsString());
    out.stateful = le->isMutable();
    for (const LambdaCapture& cap : le->captures())
      if (cap.capturesThis() || cap.getCaptureKind() != LCK_ByCopy || !cap.capturesVariable() ||
          !valuesOnly(cap.getCapturedVar()->getType()))
        out.stateful = true;
    // Som parametern i lambdaFunction (SLV-59: också const T& med en sträng).
    std::string arg = viaPointer(op->getParamDecl(0)->getType(), op) ? "&" + elem : elem;
    auto call = lambdaCall(*op, *le, var, {arg});
    if (!call) return std::unexpected(call.error());
    out.match = "(" + *call + ")";
  } else if (QualType rt = et.getCanonicalType().getUnqualifiedType();
             rt->isRecordType() && keyEqualOperator(rt) != nullptr &&
             ctx_.hasSameUnqualifiedType(rt, what->getType().getCanonicalType())) {
    // SLV-211: class elements compared with the program's operator== (the
    // `*i == value` of [alg.find] and [alg.count]), as a key of SLV-139.
    auto x = expr(what);
    if (!x) return std::unexpected(x.error());
    auto t = cType(rt);
    if (!t) return std::unexpected(t.error());
    auto eq = keyEq(rt, elem, "pork_fx");
    if (!eq) return std::unexpected(eq.error());
    out.pre += *t + " pork_fx = " + *x + "; ";
    out.match = "(" + *eq + ")";
  } else {
    QualType ct = et.getCanonicalType();
    if (!(ct->isIntegralOrEnumerationType() || ct->isRealFloatingType()) ||
        !(what->getType()->isIntegralOrEnumerationType() || what->getType()->isRealFloatingType()))
      return fail("std::" + out.algo + " with a non-scalar element type (not translated yet)");
    auto x = expr(what);
    if (!x) return std::unexpected(x.error());
    auto t = cType(what->getType());
    if (!t) return std::unexpected(t.error());
    out.pre += *t + " pork_fx = " + *x + "; ";
    out.match = "(" + elem + " == pork_fx)";
  }
  return out;
}

// Unika namn per genomsökning (en kan stå i en annan).
std::string Translator::scanText(const Scan& sc, const std::string& body) {
  std::string k = std::to_string(++loops_);
  std::string text = "({ unsigned long pork_fs = " + sc.start + "; unsigned long pork_fe = " + sc.end + "; " + sc.pre +
                     body + " })";
  for (const char* v : {"pork_fs", "pork_fe", "pork_fx", "pork_fn", "pork_fw", "pork_fb", "pork_fl", "pork_fo",
                        "pork_ft", "pork_fj"})
    for (std::string::size_type at = 0; (at = text.find(v, at)) != std::string::npos;) {
      text.insert(at + std::string(v).size(), k);
      at += std::string(v).size() + k.size();
    }
  return text;
}

// The index of the first element where `hit` holds, else last.
// SLV-48: with a predicate (`calls`: find_if, find_if_not, all_of, any_of,
// none_of) the standard promises the result and at most last - first
// applications ([alg.find], [alg.all.of], [alg.any.of], [alg.none.of]),
// neither which elements are tested nor in what order.
// - A predicate without state gives each element one answer, so only
//   which elements it is applied to can be seen: the scan in order, then
//   a nondet number of further calls, each on a nondet element, up to
//   last - first in all.
// - A predicate with state (Scan::stateful) can see the order too: a
//   nondet number of calls up to last - first, each on a nondet element,
//   and a result r that those calls justify: every element before r was
//   seen to give false, and r gave true (or r is the end). The scan in
//   order is one such run. What the calls saw is kept in two sets of
//   positions: bits of a 64-bit mask when the bound of the proof
//   (PORK_LIM, which the C tests, as each proof fixes it) or the array's
//   size is at most 64 (the same sets, which a prover handles more cheaply
//   than arrays read and written at chosen indexes), else arrays.
std::string Translator::scanFirst(const Scan& sc, const std::string& hit, bool calls) {
  // SLV-130: an array runs to its true size, not PORK_CAP.
  const std::string cap = sc.size.empty() ? bound() : sc.size;
  if (calls && sc.stateful) {
    // The calls, on element pork_fs each; `seen(v)` records that it gave v.
    auto callLoop = [&](const std::string& onTrue, const std::string& onFalse) {
      return "unsigned long pork_fn = 0; while (pork_fn < pork_fl - pork_fb && " + nondet("_Bool") +
             ") { pork_fs = " + nondet("unsigned long") +
             "; __CPROVER_assume(pork_fb <= pork_fs && pork_fs < pork_fl); if (" + hit + ") " + onTrue + "; else " +
             onFalse + "; pork_fn = pork_fn + 1; } pork_fs = " + nondet("unsigned long") +
             "; __CPROVER_assume(pork_fb <= pork_fs && pork_fs <= pork_fl); ";
    };
    // Up to 64 elements (cap is PORK_LIM, which each proof fixes, or an
    // array's size): bit j of pork_fo (pork_ft) is element pork_fb + j.
    const std::string bit = "(1ull << (pork_fs - pork_fb))";
    const std::string masks =
        "unsigned long long pork_fo = 0; unsigned long long pork_ft = 0; " +
        callLoop("pork_ft = pork_ft | " + bit, "pork_fo = pork_fo | " + bit) +
        "{ unsigned long long pork_fw = pork_fs - pork_fb == 64 ? ~0ull : (1ull << (pork_fs - pork_fb)) - 1ull; "
        "__CPROVER_assume((pork_fo & pork_fw) == pork_fw); } __CPROVER_assume(pork_fs == pork_fl || ((pork_ft >> "
        "(pork_fs - pork_fb)) & 1ull) != 0); ";
    const std::string arrays =
        "_Bool pork_fo[" + cap + "]; _Bool pork_ft[" + cap +
        "]; for (unsigned long pork_fj = pork_fb; pork_fj < pork_fl; pork_fj = pork_fj + 1) { pork_fo[pork_fj] = 0; "
        "pork_ft[pork_fj] = 0; } " +
        callLoop("pork_ft[pork_fs] = 1", "pork_fo[pork_fs] = 1") +
        "for (unsigned long pork_fj = pork_fb; pork_fj < pork_fs; pork_fj = pork_fj + 1) "
        "__CPROVER_assume(pork_fo[pork_fj]); __CPROVER_assume(pork_fs == pork_fl || pork_ft[pork_fs]); ";
    const std::string body = "unsigned long pork_fb = pork_fs; unsigned long pork_fl = pork_fe < " + cap +
                             " ? pork_fe : " + cap + "; if (pork_fl < pork_fb) pork_fl = pork_fb; if (" + cap +
                             " <= 64) { " + masks + "} else { " + arrays + "} ";
    return scanText(sc, body + "pork_fs;");
  }
  std::string body = "unsigned long pork_fb = pork_fs; while (pork_fs < pork_fe && pork_fs < " + cap + " && !" + hit +
                     ") pork_fs = pork_fs + 1; ";
  if (calls)
    body += "{ unsigned long pork_fw = pork_fs; unsigned long pork_fn = pork_fs - pork_fb + (pork_fs < pork_fe && "
            "pork_fs < " + cap + " ? 1ul : 0ul); while (pork_fn < pork_fe - pork_fb && " + nondet("_Bool") +
            ") { pork_fs = " + nondet("unsigned long") + "; __CPROVER_assume(pork_fb <= pork_fs && pork_fs < pork_fe "
            "&& pork_fs < " + cap + "); (void)" + hit + "; pork_fn = pork_fn + 1; } pork_fs = pork_fw; } ";
  return scanText(sc, body + "pork_fs;");
}

// SLV-213: std::adjacent_find(first, last[, pred]) over iterators of a
// sequence: the first i with *i == *(i + 1) (pred(*i, *(i + 1))), last if
// there is none ([alg.adjacent.find]).
std::optional<std::expected<Translator::Iter, std::string>> Translator::adjacentLoop(const CallExpr& c) {
  const FunctionDecl* fd = c.getDirectCallee();
  if (fd == nullptr || isa<CXXOperatorCallExpr>(c)) return std::nullopt;
  std::string n = fd->getQualifiedNameAsString();
  if (n != "std::adjacent_find") return std::nullopt;
  if (c.getNumArgs() != 2 && c.getNumArgs() != 3) return fail(n + " with these arguments (not translated yet)");
  auto range = algoRange(n, c.getArg(0), c.getArg(1), false, c.getNumArgs() == 3);
  if (!range) return std::unexpected(range.error());
  const AlgoRange& r = *range;
  std::string k = std::to_string(loops_);
  std::string b = "pork_jb" + k, i = "pork_ji" + k, h = "pork_jh" + k;
  auto el = [&](const std::string& index) { return r.o + r.data + "[" + index + "]"; };
  std::string test;
  if (c.getNumArgs() == 3) {
    auto bc = binaryCall(n, c.getArg(2), elementOf(r), el(i), elementOf(r), el(i + " + 1"));
    if (!bc) return std::unexpected(bc.error());
    test = bc->bind + "_Bool " + h + " = (" + bc->call + ") != 0; ";
  } else {
    QualType et = elementOf(r).getCanonicalType();
    if (!et->isIntegralOrEnumerationType() && !et->isRealFloatingType())
      return fail(n + " with a non-scalar element type (not translated yet)");
    test = "_Bool " + h + " = " + el(i) + " == " + el(i + " + 1") + "; ";
  }
  return Iter{r.first.container, "({ " + rangeHead(r, n) + "unsigned long " + b + " = " + r.l +
                                     "; for (unsigned long " + i + " = " + r.f + "; " + inRange(r, i + " + 1") +
                                     "; ++" + i + ") { " + test + "if (" + h + ") { " + b + " = " + i +
                                     "; break; } } " + b + "; })"};
}

// SLV-213: std::equal(first1, last1, first2[, last2][, pred]) over
// iterators of sequences: equal lengths (the 3-iterator form reads
// last1 - first1 elements of the second range, which must have them) and
// *i == *j (pred(*i, *j)) for every pair ([alg.equal]). Over arrays of
// fixed size SLV-219 answers first.
std::optional<Text> Translator::equalCall(const CallExpr& c) {
  const FunctionDecl* fd = c.getDirectCallee();
  if (fd == nullptr || isa<CXXOperatorCallExpr>(c)) return std::nullopt;
  std::string n = fd->getQualifiedNameAsString();
  if (n != "std::equal") return std::nullopt;
  if (auto a = arrayPairCall(c, n)) return *a;
  const unsigned na = c.getNumArgs();
  if (na < 3 || na > 5 || policyFirst(c)) return Text(fail(n + " with these arguments (not translated yet)"));
  // 3: f1 l1 f2; 4: f1 l1 f2 l2, or f1 l1 f2 pred; 5: f1 l1 f2 l2 pred.
  const bool fourIters = na == 5 || (na == 4 && iterSpec(c.getArg(3)->getType()) != nullptr);
  const Expr* pred = na == 5 || (na == 4 && !fourIters) ? c.getArg(na - 1) : nullptr;
  auto left = algoRange(n, c.getArg(0), c.getArg(1), false, pred != nullptr);
  if (!left) return Text(std::unexpected(left.error()));
  const AlgoRange& r = *left;
  std::string k = std::to_string(loops_);
  std::string f2 = "pork_ef" + k, l2 = "pork_el" + k, i = "pork_ei" + k, ok = "pork_eo" + k, h = "pork_eh" + k;
  std::string o2, second, et2;
  QualType t2;
  if (fourIters) {
    auto right = algoRange(n, c.getArg(2), c.getArg(3), false, pred != nullptr);
    if (!right) return Text(std::unexpected(right.error()));
    o2 = right->o;
    t2 = elementOf(*right);
    second = "unsigned long " + f2 + " = " + right->first.index + "; unsigned long " + l2 + " = " +
             right->last.index + "; __CPROVER_assert(" + f2 + " <= " + l2 + " && " + l2 + " <= " + o2 + ".size, " +
             quoted("precondition of '" + n + "': [first2, last2) is a valid range") + "); ";
  } else {
    auto it = iterOf(c.getArg(2));
    if (!it) return Text(std::unexpected(n + ": " + it.error()));
    const auto* spec = sequenceSpec(it->container->getType());
    if (spec == nullptr) return Text(fail(n + " over this container (not translated yet)"));
    TRY(o, expr(it->container));
    o2 = o;
    t2 = optionalValue(*spec);
    second = "unsigned long " + f2 + " = " + it->index + "; unsigned long " + l2 + " = " + f2 + " + (" + r.l + " - " +
             r.f + "); __CPROVER_assert(" + f2 + " <= " + o2 + ".size && " + r.l + " - " + r.f + " <= " + o2 +
             ".size - " + f2 + ", " +
             quoted("precondition of '" + n + "': [first2, first2 + (last1 - first1)) is a valid range") + "); ";
  }
  std::string x = r.o + r.data + "[" + r.f + " + " + i + "]", y = o2 + ".data[" + f2 + " + " + i + "]";
  std::string test;
  if (pred != nullptr) {
    auto bc = binaryCall(n, pred, elementOf(r), x, t2, y);
    if (!bc) return Text(std::unexpected(bc.error()));
    test = bc->bind + "_Bool " + h + " = (" + bc->call + ") != 0; ";
  } else {
    QualType a = elementOf(r).getCanonicalType(), b = t2.getCanonicalType();
    if (!(a->isIntegralOrEnumerationType() || a->isRealFloatingType()) ||
        !(b->isIntegralOrEnumerationType() || b->isRealFloatingType()))
      return Text(fail(n + " with a non-scalar element type (not translated yet)"));
    test = "_Bool " + h + " = " + x + " == " + y + "; ";
  }
  return Text("({ " + rangeHead(r, n) + second + "_Bool " + ok + " = " + r.l + " - " + r.f + " == " + l2 + " - " +
              f2 + "; if (" + ok + ") for (unsigned long " + i + " = 0; " + i + " < " + r.l + " - " + r.f + " && " +
              r.f + " + " + i + " < " + sizeOf(r) + "; ++" + i + ") { " + test + "if (!" + h + ") { " + ok +
              " = 0; break; } } " + ok + "; })");
}

std::optional<std::expected<Translator::Iter, std::string>> Translator::findLoop(const CallExpr& c) {
  auto sc = scan(c);
  if (!sc) return std::nullopt;
  if (!*sc) return std::unexpected((*sc).error());
  const std::string& a = (*sc)->algo;
  if (a != "find" && a != "find_if" && a != "find_if_not") return std::nullopt;
  return Iter{(*sc)->container,
              scanFirst(**sc, a == "find_if_not" ? "(!" + (*sc)->match + ")" : (*sc)->match, a != "find")};
}

// any_of, all_of, none_of (bool) och count, count_if (antal).
std::optional<Text> Translator::scanCall(const CallExpr& c) {
  auto sc = scan(c);
  if (!sc) return std::nullopt;
  if (!*sc) return Text(std::unexpected((*sc).error()));
  const Scan& s = **sc;
  if (s.algo == "erase" || s.algo == "erase_if") {
    // De som inte matchar flyttas fram i ordning; resultatet är antalet borttagna.
    TRY(o, expr(s.container));
    return Text(scanText(s, "unsigned long pork_fw = 0; for (; pork_fs < pork_fe && pork_fs < " + bound() +
                                "; pork_fs = pork_fs + 1) if (!" + s.match + ") { " + o + ".data[pork_fw] = " + o +
                                ".data[pork_fs]; pork_fw = pork_fw + 1; } unsigned long pork_fn = " + o +
                                ".size - pork_fw; " + o + ".size = pork_fw; pork_fn;"));
  }
  if (s.algo == "count" || s.algo == "count_if")
    return Text(scanText(s, "long pork_fn = 0; for (; pork_fs < pork_fe && pork_fs < " +
                                (s.size.empty() ? bound() : s.size) + "; pork_fs = pork_fs + 1) if " + s.match +
                                " pork_fn = pork_fn + 1; pork_fn;"));
  if (s.algo.starts_with("find_last")) return Text(fail("find_last without a local subrange"));
  std::string first = scanFirst(s, s.algo == "all_of" ? "(!" + s.match + ")" : s.match, true);
  std::string end = "pork_fe" + std::to_string(loops_);  // samma nummer som scanText gav
  // first slutar med `pork_fsK; })`: jämför i stället med slutet.
  std::string k = std::to_string(loops_);
  std::string tail = "pork_fs" + k + "; })";
  if (!first.ends_with(tail)) return Text(fail("internal: scan text"));
  first.resize(first.size() - tail.size());
  std::string cmp = s.algo == "any_of" || s.algo == "contains" ? " < " : " >= ";
  return Text(first + "pork_fs" + k + cmp + end + "; })");
}

// std::visit(f, v) -> (v.index == 0 ? f0(..., v.u.a0) : f1(..., v.u.a1)).
// With more variants, a call per combination of their indexes.
Text Translator::visit(const CallExpr& c) {
  if (c.getNumArgs() < 2) return fail("std::visit without a variant");
  const Expr* visitor = c.getArg(0)->IgnoreImplicit();
  if (const auto* m = dyn_cast<MaterializeTemporaryExpr>(visitor)) visitor = m->getSubExpr()->IgnoreImplicit();
  const LambdaExpr* le = dyn_cast<LambdaExpr>(visitor);
  const VarDecl* var = nullptr;
  // An overload set of lambdas (STN-40) is Stone: which lambda an alternative
  // calls is overload resolution, which the translation does not redo.
  if (le == nullptr && overloadSetOfLambdas(c.getArg(0))) return fail("std::visit with an overload set of lambdas");
  // The call of the visitor for one alternative (or combination). SLV-52:
  // the statements of an instance translated for this dispatch alone are
  // an arm (an instance translated before is called from elsewhere too).
  auto armCall = [&](const CXXMethodDecl& op, const std::vector<std::string>& args) -> Text {
    const std::size_t firstReach = out_.reach.size();
    TRY(call, lambdaCall(op, *le, var, args));
    if (out_.reach.size() > firstReach) {
      std::set<std::size_t> arm;
      for (std::size_t r = firstReach; r < out_.reach.size(); ++r) arm.insert(r);
      out_.dispatchArms.push_back(std::move(arm));
    }
    return call;
  };
  if (c.getNumArgs() > 2) {
    if (le == nullptr) {
      const auto* dr = dyn_cast<DeclRefExpr>(visitor->IgnoreParenImpCasts());
      var = dr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
      if (var == nullptr || !lambdaVars_.contains(var)) return fail("std::visit without a lambda");
      le = lambdaVars_.at(var);
    }
    std::vector<std::string> vs;
    std::vector<std::vector<QualType>> alts;
    std::vector<std::size_t> counts;
    for (unsigned i = 1; i < c.getNumArgs(); ++i) {
      const auto* spec = variantSpec(c.getArg(i)->getType());
      if (spec == nullptr) return fail("std::visit over a non-variant");
      if (!isPath(c.getArg(i))) return fail("std::visit over a temporary");
      TRY(v, expr(c.getArg(i)));
      vs.push_back(v);
      alts.push_back(variantAlternatives(*spec));
      counts.push_back(alts.back().size());
    }
    std::vector<std::vector<std::size_t>> combos = visitCombinations(counts, 64);
    if (combos.empty()) return fail("std::visit over more than 64 combinations of alternatives");
    std::string out;
    for (std::size_t n = combos.size(); n-- > 0;) {
      std::vector<QualType> types;
      for (std::size_t i = 0; i < combos[n].size(); ++i) types.push_back(alts[i][combos[n][i]]);
      const CXXMethodDecl* op = callOperatorForAll(*le, types);
      if (op == nullptr) return fail("no lambda call operator for these alternatives");
      std::vector<std::string> args;
      std::string test;
      for (std::size_t i = 0; i < combos[n].size(); ++i) {
        std::string k = std::to_string(combos[n][i]);
        std::string slot = vs[i] + ".u.a" + k;
        args.push_back(viaPointer(op->getParamDecl(unsigned(i))->getType(), op) ? "&" + slot : slot);
        test += (test.empty() ? "" : " && ") + vs[i] + ".index == " + k + "ul";
      }
      TRY(call, armCall(*op, args));
      out = out.empty() ? call : "(" + test + " ? " + call + " : " + out + ")";
    }
    return out;
  }
  if (le == nullptr) {
    const auto* dr = dyn_cast<DeclRefExpr>(visitor->IgnoreParenImpCasts());
    var = dr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
    if (var == nullptr || !lambdaVars_.contains(var)) return fail("std::visit without a lambda");
    le = lambdaVars_.at(var);
  }
  const Expr* object = c.getArg(1);
  const auto* spec = variantSpec(object->getType());
  if (spec == nullptr) return fail("std::visit over a non-variant");
  if (!isPath(object)) return fail("std::visit over a temporary");
  TRY(v, expr(object));
  std::vector<QualType> alts = variantAlternatives(*spec);
  std::string out;
  for (std::size_t k = alts.size(); k-- > 0;) {
    const CXXMethodDecl* op = callOperatorFor(*le, alts[k]);
    if (op == nullptr) return fail("no lambda call operator for " + alts[k].getAsString());
    std::string slot = v + ".u.a" + std::to_string(k);
    // Som parametern i lambdaFunction (SLV-59: också const T& med en sträng).
    std::string arg = viaPointer(op->getParamDecl(0)->getType(), op) ? "&" + slot : slot;
    TRY(call, armCall(*op, {arg}));
    out = out.empty() ? call : "(" + v + ".index == " + std::to_string(k) + "ul ? " + call + " : " + out + ")";
  }
  return out;
}

Text Translator::zero(QualType t) {
  TRY(ct, cType(t));
  bool compound = t.getCanonicalType()->getAsCXXRecordDecl() != nullptr || t->isArrayType();
  return compound ? "(" + ct + "){0}" : "((" + ct + ")0)";
}

// SLV-45: a std::string_view or a std::span of const elements inside an
// input (an element of a vector, a member of a pair, a field) has data of
// its own, as a view that is a parameter has (SLV-45, SLV-67): an object
// of the model's capacity, which outlives the call (it may be the value of
// a contract), with size at most the bound or the span's extent. Views
// that read the same characters in the program are separate here, which
// changes nothing as nothing is written through them. The fuzzer runs the
// program and makes such a view empty. A span of elements that may be
// written is left as it was. Nothing for another type.
std::optional<std::string> Translator::viewInInput(QualType t, const std::string& path) {
  const auto* spanSpec = silverSpanSpec(t);
  const auto* view = viewSpec(t);
  if (spanSpec == nullptr && view == nullptr) return std::nullopt;
  QualType et = spanSpec != nullptr ? spanElement(*spanSpec) : ctx_.CharTy;
  if (spanSpec != nullptr && !spanSpec->getTemplateArgs()[0].getAsType().isConstQualified()) return std::string();
  auto ect = cType(et.getUnqualifiedType());
  if (!ect) return std::string();  // the error is in out_ already (fail)
  std::optional<uint64_t> extent = spanSpec != nullptr ? spanExtent(*spanSpec) : std::nullopt;
  std::string room = extent ? std::to_string(*extent) + "ul" : arrayCap();
  std::string size = extent ? "== " + std::to_string(*extent) + "ul" : "<= " + inputBound();
  if (!extent) {
    out_.assumptions.insert(std::string(view != nullptr ? "std::string_view" : "std::span") + " size <= " +
                            std::to_string(options_.vectorBound));
    out_.bounded = true;
    otherBound_ = true;
  }
  out_.decls.emplace_back("proto:malloc", "void *malloc(unsigned long);\n");
  std::string out = "#ifdef PORK_FUZZ_H\n  " + path + ".size = 0;\n  " + path + ".data = 0;\n#else\n  __CPROVER_assume(" +
                    path + ".size " + size + ");\n  " + path + ".data = (" + *ect + " *)malloc(" + room + " * sizeof(" +
                    *ect + "));\n  __CPROVER_assume(" + path + ".data != 0);\n";
  std::string k = "pork_k" + std::to_string(++loops_);
  std::string inner = assumeValid(et, "((" + *ect + " *)" + path + ".data)[" + k + "]");
  if (!inner.empty())
    out += "  for (unsigned long " + k + " = 0; " + k + " < " + room + "; ++" + k + ") {\n" + inner + "  }\n";
  return out + "#endif\n";
}

// SLV-19: the invariants of the objects inside an object of type t (not
// its own): in its fields, the elements of a std::array or std::vector, the
// value of an engaged std::optional, at any depth. A C condition ("" when
// there are none); `types` gets the names of the types whose invariants it
// calls. The elements of a vector are those below its size.
std::string Translator::nestedInvariants(QualType t, const std::string& value, std::set<std::string>& types,
                                         unsigned depth, bool viaReferences) {
  if (depth > 8) return "";
  t = t.getNonReferenceType().getCanonicalType().getUnqualifiedType();
  // the object itself, at a deeper level
  auto whole = [&](QualType et, const std::string& v) {
    std::string out;
    if (const CXXMethodDecl* inv = invariantOf(et); inv != nullptr && !invariantHelper(*inv, fd_)) {
      out_.contractCallees.insert(usrOf(*inv));
      types.insert(inv->getParent()->getQualifiedNameAsString());
      out = cFunctionName(*inv) + "(" + (constSelfPointer(*inv) ? "&(" + v + ")" : v) + ")";
    }
    // The objects inside first: the invariant assumes theirs on entry.
    std::string inner = nestedInvariants(et, v, types, depth + 1, viaReferences);
    if (inner.empty()) return out;
    return out.empty() ? inner : inner + " && " + out;
  };
  auto each = [&](QualType et, const std::string& data, const std::string& n, const std::string& limit = "") {
    std::string k = "pork_i" + std::to_string(++loops_);
    std::string inner = whole(et, data + "[" + k + "]");
    if (inner.empty()) return std::string();
    // A symbolic size alone makes CBMC expand the invariant up to --unwind.
    // Keep the model limit visible in the loop and reject oversized sequences
    // so checking a prefix can never establish the whole invariant.
    std::string cap = limit.empty() ? "" : k + " < " + limit + " && ";
    std::string complete = limit.empty() ? "" : " && " + n + " <= " + limit;
    return "({ _Bool pork_ok = 1; for (unsigned long " + k + " = 0; " + cap + "pork_ok && " + k + " < " + n +
           "; ++" + k + ") pork_ok = " + inner + "; pork_ok" + complete + "; })";
  };
  if (const auto* at = ownedArray(t))
    return each(at->getElementType(), "(" + value + ").v", llvm::toString(at->getSize(), 10, false) + "ul");
  const auto* rd = t->getAsCXXRecordDecl();
  if (rd == nullptr || !rd->hasDefinition()) return "";
  if (const auto* spec = optionalSpec(rd)) {
    std::string inner = whole(optionalValue(*spec), "(" + value + ").v");
    return inner.empty() ? "" : "(!(" + value + ").has || " + inner + ")";
  }
  if (const auto* spec = sequenceSpec(rd)) {
    auto et = cType(optionalValue(*spec));
    if (!et) return "";
    return each(optionalValue(*spec), "((" + *et + " *)(" + value + ").data)", "(" + value + ").size",
                seqLimit(*spec));
  }
  if (pork::library::systemDeclaration(*rd)) return "";
  std::string out;
  for (const FieldDecl* f : allFields(*rd->getDefinition())) {
    if (owning_.owning(f)) continue;
    std::string inner;
    if (const auto* ref = f->getType()->getAs<LValueReferenceType>()) {
      // SLV-19: the object a context reference reaches (as havocInto: not a
      // port, which has no fields of its own here).
      if (!viaReferences) continue;
      QualType pt = ref->getPointeeType();
      const CXXRecordDecl* prd = pt->getAsCXXRecordDecl();
      if (prd == nullptr || !prd->hasDefinition() || prd->getDefinition()->isPolymorphic()) continue;
      inner = whole(pt, "(*(" + value + ")." + f->getNameAsString() + ")");
    } else {
      inner = whole(f->getType(), "(" + value + ")." + f->getNameAsString());
    }
    if (!inner.empty()) out += (out.empty() ? "" : " && ") + inner;
  }
  return out;
}

std::string Translator::invariantCondition(QualType t, const std::string& value) {
  std::set<std::string> types;
  std::string out;
  if (const CXXMethodDecl* inv = invariantOf(t); inv != nullptr && !invariantHelper(*inv, fd_)) {
    out_.contractCallees.insert(usrOf(*inv));
    out = cFunctionName(*inv) + "(" + (constSelfPointer(*inv) ? "&(" + value + ")" : value) + ")";
  }
  std::string nested = nestedInvariants(t, value, types, 0, true);
  if (nested.empty()) return out;
  return out.empty() ? nested : nested + " && " + out;  // the objects inside first, as in nestedInvariants
}

// Antaganden om godtyckliga indata: flyttal ändliga, enums inom sitt intervall.
std::string Translator::assumeValid(QualType t, const std::string& path) {
  t = t.getCanonicalType();
  if (QualType c = adaptedContainer(t); !c.isNull()) return assumeValid(c, path);  // SLV-168
  if (isOrdering(t)) return "  __CPROVER_assume(" + path + " >= -1 && " + path + " <= 1);\n";
  if (std::optional<std::string> view = viewInInput(t, path)) return *view;
  if (const auto* at = ownedArray(t)) {
    std::string k = "pork_k" + std::to_string(++loops_);
    std::string inner = assumeValid(at->getElementType(), path + ".v[" + k + "]");
    if (inner.empty()) return "";
    std::string n = llvm::toString(at->getSize(), 10, false) + "ul";
    return "  for (unsigned long " + k + " = 0; " + k + " < " + n + "; ++" + k + ") {\n" + inner + "  }\n";
  }
  if (const auto* bt = t->getAs<BuiltinType>()) {
    // SLV-64: en bool i indata är 0 eller 1 (en annan representation är UB
    // att skapa); testramens godtyckliga struct ger annars fältet andra bitar.
    if (bt->getKind() == BuiltinType::Bool) return "  __CPROVER_assume(" + path + " == 0 || " + path + " == 1);\n";
    const char* sfx = bt->getKind() == BuiltinType::Float    ? "f"
                      : bt->getKind() == BuiltinType::Double ? "d"
                      : bt->getKind() == BuiltinType::LongDouble ? "ld"
                                                                  : nullptr;
    if (sfx == nullptr) return "";
    return std::string("  __CPROVER_assume(!__CPROVER_isnan") + sfx + "(" + path +
           ") && !__CPROVER_isinf" + sfx + "(" + path + "));\n";
  }
  const TagDecl* tag = t->getAsTagDecl();
  // En enum kan ha andra värden än de uppräknade (`static_cast<E>(7)`), också
  // från Silver-funktioner: med fast typ alla värden av den underliggande
  // typen, annars intervallet ([dcl.enum]/8).
  if (const auto* ed = dyn_cast_or_null<EnumDecl>(tag)) {
    const EnumDecl* def = ed->getDefinition();
    if (def == nullptr || def->isFixed()) return "";
    auto range = enumRange(*def);
    if (!range) return "";
    return "  __CPROVER_assume((long long)" + path + " >= " + std::to_string(range->first) + "LL && (long long)" +
           path + " < " + std::to_string(range->second) + "LL);\n";
  }
  if (const auto* spec = optionalSpec(dyn_cast_or_null<CXXRecordDecl>(tag)))
    return assumeValid(optionalValue(*spec), path + ".v");
  if (const auto* spec = complexSpec(t)) {  // SLV-236: finite parts, as a floating-point input
    QualType et = spec->getTemplateArgs()[0].getAsType();
    return assumeValid(et, path + ".re") + assumeValid(et, path + ".im");
  }
  if (const auto* spec = assocSpec(t)) return assocValid(*spec, path);
  if (const auto* spec = uniqueSpec(t); spec != nullptr && uniqueArrayElement(*spec) != nullptr) {
    // SLV-146: an array of at most the bound elements, like a std::vector.
    QualType et(uniqueArrayElement(*spec), 0);
    std::string k = "pork_k" + std::to_string(++loops_);
    std::string inner = assumeValid(et, path + ".data[" + k + "]");
    std::string out = "  __CPROVER_assume(" + path + ".size <= " + inputBound() + ");\n";
    if (!inner.empty())
      out += "  for (unsigned long " + k + " = 0; " + k + " < " + bound() + "; ++" + k + ") {\n" + inner + "  }\n";
    return out;
  }
  if (const auto* spec = indirectSpec(t)) {  // SLV-148: as std::unique_ptr
    std::string inner = assumeValid(spec->getTemplateArgs()[0].getAsType(), path + ".v");
    if (inner.empty()) return "";
    return "  if (" + path + ".has) {\n" + inner + "  }\n";
  }
  if (const auto* spec = uniqueSpec(t)) {
    if (polymorphicPointee(t) != nullptr) return "";  // SLV-190: only has
    std::string inner = assumeValid(spec->getTemplateArgs()[0].getAsType(), path + ".v");
    if (inner.empty()) return "";
    return "  if (" + path + ".has) {\n" + inner + "  }\n";
  }
  if (const auto* spec = tupleSpec(dyn_cast_or_null<CXXRecordDecl>(tag))) {
    std::string out;
    std::vector<QualType> els = tupleElements(*spec);
    for (std::size_t i = 0; i < els.size(); ++i) out += assumeValid(els[i], path + "." + tupleField(*spec, i));
    return out;
  }
  if (const auto* spec = variantSpec(dyn_cast_or_null<CXXRecordDecl>(tag))) {
    std::vector<QualType> alts = variantAlternatives(*spec);
    std::string out = "  __CPROVER_assume(" + path + ".index < " + std::to_string(alts.size()) + "ul);\n";
    for (std::size_t k = 0; k < alts.size(); ++k) {
      std::string inner = assumeValid(alts[k], path + ".u.a" + std::to_string(k));
      if (!inner.empty()) out += "  if (" + path + ".index == " + std::to_string(k) + "ul) {\n" + inner + "  }\n";
    }
    return out;
  }
  if (pathDecl(t) != nullptr) return "  __CPROVER_assume(" + path + ".size <= " + inputBound() + ");\n";
  if (const auto* spec = sequenceSpec(dyn_cast_or_null<CXXRecordDecl>(tag)); spec != nullptr && modelBVector(*spec)) {
    // SLV-130: size <= the bound in model A; in model B any size, the data
    // an object of its own. The elements need no assumption.
    auto et = cType(optionalValue(*spec));
    if (!et) return "";  // the error is in out_ already (fail)
    needModelB();
    inputBound(true);
    return "  PORK_VB_INPUT(" + path + ", " + *et + ");\n";
  }
  if (const auto* spec = sequenceSpec(dyn_cast_or_null<CXXRecordDecl>(tag))) {
    std::string k = "pork_k" + std::to_string(++loops_);
    std::string inner = assumeValid(optionalValue(*spec), path + ".data[" + k + "]");
    // SLV-147: an inplace_vector<T, N> has at most N elements; with N <=
    // --vector-bound that is no bound of the model.
    std::string most;
    if (auto n = inplaceCapacity(*spec); n && *n <= options_.vectorBound) {
      most = std::to_string(*n) + "ul";
    } else {
      most = inputBound();
      if (n) most = "(" + most + " < " + std::to_string(*n) + "ul ? " + most + " : " + std::to_string(*n) + "ul)";
    }
    std::string out;
    // Keep the original bound and backing storage. The extra assumption
    // is active only in a separate existential query for a record vector.
    if (options_.smallWitness && options_.vectorBound > 1 && vectorSpec(spec) &&
        optionalValue(*spec)->isRecordType() && !path.contains('[') &&
        TranslationHarness::witnessPath(path))
      out = "#ifdef PORK_SINGLE_INPUT\n  __CPROVER_assume(" + path + ".size == 1ul);\n#endif\n";
    out += "  __CPROVER_assume(" + path + ".size <= " + most + ");\n";
    if (!inner.empty())
      out += "  for (unsigned long " + k + " = 0; " + k + " < " + seqLimit(*spec) + "; ++" + k + ") {\n" + inner + "  }\n";
    return out;
  }
  std::string out;
  // SLV-201: a struct of C: its observing pointer fields, also in a struct
  // or an array field (its other fields need no assumption in C).
  if (const auto* rd = dyn_cast_or_null<RecordDecl>(tag);
      rd != nullptr && !isa<CXXRecordDecl>(rd) && !rd->isUnion() && rd->getDefinition() != nullptr)
    for (const FieldDecl* f : rd->getDefinition()->fields()) {
      std::string field = path + "." + f->getNameAsString();
      if (observedPointer(f)) out += observedPointerInput(f->getType(), field);
      else if (cObservingArray(*f)) {  // STN-260: each element of `const T *p[N]`
        const auto* at = ctx_.getAsConstantArrayType(f->getType());
        if (observedPointee(at->getElementType()))
          for (std::uint64_t k = 0; k < at->getSize().getZExtValue(); ++k)
            out += observedPointerInput(at->getElementType(), field + ".v[" + std::to_string(k) + "]");
      } else if (f->getType()->isRecordType() || (f->getType()->isArrayType() &&
                                                 f->getType()->getBaseElementTypeUnsafe()->isRecordType()))
        out += assumeValid(f->getType(), field);
    }
  if (const auto* rd = dyn_cast_or_null<CXXRecordDecl>(tag); rd != nullptr && rd->getDefinition())
    for (const FieldDecl* f : allFields(*rd->getDefinition())) {
      std::string field = path + "." + f->getNameAsString();
      // SLV-201: also when this function does not read it: a callee may.
      if (observedPointer(f)) {
        out += observedPointerInput(f->getType(), field);
        continue;
      }
      if (reads_ != nullptr && !reads_->contains(f)) continue;  // läses inte
      if (const auto* ref = f->getType()->getAs<LValueReferenceType>()) {
        // Kontextreferens: ett eget objekt med godtyckligt innehåll. Stone
        // garanterar att det inte är samma som något annat argument.
        const CXXRecordDecl* target = ref->getPointeeType()->getAsCXXRecordDecl();
        if (target != nullptr && target->hasDefinition() && target->getDefinition()->isPolymorphic()) continue;
        QualType pt = ref->getPointeeType().getUnqualifiedType();
        auto ct = cType(pt);
        if (!ct) continue;  // felet står redan i out_ via fail
        std::string obj = "pork_r" + std::to_string(++loops_);
        out += "  " + *ct + " " + obj + " = " + nondet(*ct) + ";\n" + assumeValid(pt, obj) + "  " + field + " = &" + obj +
               ";\n";
        continue;
      }
      if (owning_.owning(f)) {
        if (const auto* length = arrayLength(*f)) {
          std::string n = path + "." + length->getNameAsString();
          out += "  __CPROVER_assume(" + n + " <= " + inputBound() + " && " + field +
                 ".size == " + n + " && (" + field + ".has || !" + n + "));\n";
          continue;
        }
        std::string inner = assumeValid(f->getType()->getPointeeType(), field + ".v");
        if (!inner.empty()) out += "  if (" + field + ".has) {\n" + inner + "  }\n";
        continue;
      }
      out += assumeValid(f->getType(), field);
    }
  return out;
}

}  // namespace pork::ctranslate
