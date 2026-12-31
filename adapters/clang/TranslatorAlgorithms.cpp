// The translation to C: algorithm dispatch and input ranges.
#include "Translator.hpp"
#include "TranslatorAlgorithmDetail.hpp"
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
  } else if (n == "std::shuffle") {
    // SLV-243: std::shuffle(first, last, g) with an engine of <random>
    // (SLV-238).
    if (c.getNumArgs() != 3) return Text(fail(n + " with these arguments (not translated yet)"));
    if (randomEngineSpec(c.getArg(2)->getType()) == nullptr)
      return Text(fail(n + " with a generator that is not an engine of <random> (not translated yet)"));
    first = c.getArg(0);
    last = c.getArg(1);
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
  // SLV-243: shuffle exchanges elements as std::sort moves them.
  const bool records = sorting || comp != nullptr || key != nullptr || n == "std::shuffle";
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
  // SLV-243: [alg.random.shuffle] leaves the permutation to the engine,
  // whose state the model does not hold: any permutation of the range,
  // after the engine is evaluated once. It may be a temporary
  // (`std::minstd_rand{17}`), so its value is evaluated, not its address.
  if (n == "std::shuffle") {
    TRY(g, expr(c.getArg(2)));
    return Text("({ " + head + "(void)(" + g + "); " + arbitraryPermutation(r, r.l, "pork_pq" + k, "pork_ps" + k,
                                                                         "pork_pt" + k) + "})");
  }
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

}  // namespace pork::ctranslate
