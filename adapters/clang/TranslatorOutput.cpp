// Algorithms with a variable output length. Stone checks disjointness
// (STN-77). Silver checks the actual writes, including model limits.
#include "Translator.hpp"
#include "Comparators.hpp"

using namespace clang;

namespace pork::ctranslate {

std::expected<Translator::VectorOutput, std::string> Translator::vectorOutput(
    const CallExpr& c, const std::string& n, unsigned arg, QualType type, bool indexOnly) {
  const Expr* output = c.getArg(arg);
  const auto* call = dyn_cast<CallExpr>(output->IgnoreImplicit()->IgnoreParens());
  const auto* fd = call ? call->getDirectCallee() : nullptr;
  bool append = fd && fd->getQualifiedNameAsString() == "std::back_inserter" && call->getNumArgs() == 1;
  const Expr* container;
  std::string start;
  if (append) {
    if (!indexOnly || !discarded(c)) return fail(n + " with a used insert iterator (not translated yet)");
    container = call->getArg(0);
    if (!stablePath(container) || capacityFloorOf(container))
      return fail(n + " with this append destination (not translated yet)");
  } else {
    auto it = iterOf(output);
    if (!it) return std::unexpected(n + ": " + it.error());
    container = it->container;
    start = it->index;
  }
  // An insert iterator grows a vector; an iterator writes a vector's or a
  // std::deque's elements in place (SLV-230).
  const CXXRecordDecl* crd = container->getType().getNonReferenceType()->getAsCXXRecordDecl();
  const auto* spec = append ? vectorSpec(crd) : vectorSpec(crd) != nullptr ? vectorSpec(crd) : dequeSpec(crd);
  if (!spec || !ctx_.hasSameType(type, optionalValue(*spec).getCanonicalType()))
    return fail(n + " needs a vector or deque destination of the same element type (not translated yet)");
  TRY(object, expr(container));
  std::string cursor = "pork_ad" + std::to_string(++loops_);
  std::string setup = "unsigned long " + cursor + " = " + (append ? object + ".size" : start) + "; ";
  if (!append)
    setup += "__CPROVER_assert(" + cursor + " <= " + object + ".size, " +
             quoted("precondition of '" + n + "': valid output position") + "); ";
  return VectorOutput{container, object, cursor, setup, append};
}

std::string Translator::writeElement(const VectorOutput& out, const std::string& value, const std::string& n) const {
  std::string valid = out.cursor + " < " + (out.append ? bound() : out.object + ".size");
  std::string check = out.append ? "PORK_LIMIT(" + valid + ", " + quoted(vectorGrowMessage()) + "); "
                                 : "__CPROVER_assert(" + valid + ", " +
                                       quoted("precondition of '" + n + "': destination has room") + "); ";
  return check + "if (" + valid + ") { " + out.object + ".data[" + out.cursor + "] = " + value +
         "; ++" + out.cursor + "; " + (out.append ? out.object + ".size = " + out.cursor + "; " : "") + "} ";
}

Text Translator::integerPredicate(const Expr* predicate, QualType type, const std::string& value) {
  const auto* le = dyn_cast<LambdaExpr>(predicate->IgnoreImplicit()->IgnoreParens());
  if (!le || le->capture_size() != 0) return fail("expected a captureless predicate lambda");
  const auto* op = callOperatorFor(*le, type);
  if (!op || op->getNumParams() != 1 || !op->getReturnType()->isBooleanType() ||
      !ctx_.hasSameUnqualifiedType(op->getParamDecl(0)->getType(), type))
    return fail("expected a bool predicate taking the element type by value");
  return lambdaCall(*op, *le, nullptr, {value});
}

std::expected<Translator::Iter, std::string> Translator::filteredCopy(
    const CallExpr& c, const std::string& n, bool indexOnly, const AlgoRange* given, unsigned at) {
  const bool unique = n == "std::unique_copy";
  std::expected<AlgoRange, std::string> input = std::unexpected(std::string());
  if (given != nullptr) {
    input = *given;
  } else {
    if (c.getNumArgs() != (unique ? 3u : 4u) || policyFirst(c))
      return fail(n + " with these arguments (not translated yet)");
    if (const Expr* s = wholeSpan(c.getArg(0), c.getArg(1))) input = spanRange(n, s, true);  // SLV-230
    else input = algoRange(n, c.getArg(0), c.getArg(1), true);
  }
  if (!input) return std::unexpected(input.error());
  const auto& r = *input;
  QualType type = elementOf(r).getCanonicalType();
  // SLV-230: from a vector, a std::deque or a std::span (no spec, its
  // elements in `.data`).
  const bool source = vectorSpec(r.spec) != nullptr || dequeSpec(r.spec) != nullptr ||
                      (r.spec == nullptr && r.data == ".data" &&
                       silverSpanSpec(r.first.container->getType().getNonReferenceType()) != nullptr);
  if (!source || !type->isIntegerType() || type->isBooleanType())
    return fail(n + " needs an integer vector, deque or span (not translated yet)");
  auto out = vectorOutput(c, n, at, type, indexOnly);
  if (!out) return std::unexpected(out.error());
  if (out->object == r.o) return fail(n + " into its input (not translated yet)");
  std::string i = "pork_ai" + std::to_string(++loops_);
  std::string x = r.o + r.data + "[" + i + "]", keep;
  if (unique) {
    keep = i + " == " + r.f + " || " + x + " != " + r.o + r.data + "[" + i + " - 1]";
  } else {
    TRY(pred, integerPredicate(c.getArg(at + 1), type, x));
    keep = n == "std::copy_if" || n == "std::ranges::copy_if" ? pred : "!(" + pred + ")";
  }
  return Iter{out->container, "({ " + rangeHead(r, n) + out->setup + "for (unsigned long " + i + " = " +
              r.f + "; " + inRange(r, i) + "; ++" + i + ") { if (" + keep + ") { " +
              writeElement(*out, x, n) + "} } " + out->cursor + "; })"};
}

// Merge sorted integer ranges. Consume one occurrence from each side
// on equality. This preserves the specified multiplicities of duplicates.
std::expected<Translator::Iter, std::string> Translator::setOperation(
    const CallExpr& c, const std::string& n, bool indexOnly) {
  const bool ranges = n.starts_with("std::ranges::"), includes = n.ends_with("::includes");
  const unsigned first = ranges ? 1 : 0;
  unsigned end = c.getNumArgs();
  if (ranges) {
    if (end < 6 || !isa<CXXDefaultArgExpr>(c.getArg(end - 1)) || !isa<CXXDefaultArgExpr>(c.getArg(end - 2)))
      return fail(n + " with projections (not translated yet)");
    end -= 2;
    if (!includes && !discarded(c)) return fail(n + " with a used composite result");
  } else if (policyFirst(c)) {
    return fail(n + " with an execution policy");
  }
  const bool whole = ranges && end == first + (includes ? 3 : 4);
  const unsigned dest = first + (whole ? 2 : 4), ci = dest + (includes ? 0 : 1);
  if (end < ci || end > ci + 1) return fail(n + " with these arguments");
  auto input = [&](unsigned arg) -> std::expected<AlgoRange, std::string> {
    const Expr* x = c.getArg(arg);
    if (whole) return wholeRange(n, x);
    const Expr* y = c.getArg(arg + 1);
    if (auto pos = positionRange(n, x, y, true, true)) return *pos;
    if (const Expr* span = wholeSpan(x, y)) return spanRange(n, span, true, true);
    return algoRange(n, x, y, true, true);
  };
  auto left = input(first);
  if (!left) return std::unexpected(left.error());
  auto right = input(first + (whole ? 1 : 2));
  if (!right) return std::unexpected(right.error());
  const auto& a = *left;
  const auto& b = *right;
  QualType type = elementOf(a).getCanonicalType().getUnqualifiedType();
  const auto* rd = type->getAsCXXRecordDecl();
  if (!ctx_.hasSameUnqualifiedType(type, elementOf(b)) ||
      (!type->isIntegralOrEnumerationType() && (!rd || !rd->isTriviallyCopyable() || rd->getNumBases())))
    return fail(n + " with these element types");

  const Expr* comp = end > ci && !isa<CXXDefaultArgExpr>(c.getArg(ci)) ? c.getArg(ci) : nullptr;
  bool descending = false;
  if (comp) {
    if (auto order = orderObject(comp)) {
      descending = *order;
      const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(comp->getType()->getAsCXXRecordDecl());
      if (spec && spec->getTemplateArgs().size() == 1) {
        QualType arg = spec->getTemplateArgs()[0].getAsType();
        if (!arg->isVoidType() && !ctx_.hasSameUnqualifiedType(type, arg)) return fail(n + " with a converting order");
      }
      comp = nullptr;
    }
  }
  const FunctionDecl* own = nullptr;
  if (!comp && rd) {
    auto ops = userOrdering(rd, descending);
    if (ops.size() != 1) return fail(n + " with this class order");
    own = ops.front();
    for (const ParmVarDecl* p : own->parameters())
      if (!readsKey(p->getType(), type)) return fail(n + " with a converting comparison");
    if (own->getOverloadedOperator() == OO_Spaceship ? !isOrdering(own->getReturnType())
                                                     : !own->getReturnType()->isBooleanType())
      return fail(n + " with this comparison result");
    out_.orderChecked.insert(usrOf(*own));
  }
  auto less = [&](const std::string& x, const std::string& y) -> Text {
    if (comp) {
      auto call = binaryCall(n, comp, type, x, type, y);
      if (!call) return std::unexpected(call.error());
      if (!call->op->getReturnType()->isBooleanType()) return fail(n + " with a non-bool comparison");
      out_.orderChecked.insert(usrOf(*call->op));
      return "({ " + call->bind + call->call + "; })";
    }
    if (own) {
      TRY(cmp, isa<CXXMethodDecl>(own) ? keyMethodCall(*own, x, {y}) : keyMethodCall(*own, "", {x, y}));
      std::string test = own->getOverloadedOperator() == OO_Spaceship ? (descending ? " > 0" : " < 0") : "";
      return "(" + cmp + test + ")";
    }
    return "(" + x + (descending ? " > " : " < ") + y + ")";
  };
  auto at = [](const AlgoRange& r, const std::string& index) { return r.o + r.data + "[" + index + "]"; };
  std::string code = "({ " + rangeHead(a, n) + rangeHead(b, n);
  if (comp || own) {
    // Check strict weak ordering across both ranges, including comparisons
    // between keys which never meet during the merge.
    std::string na = "(" + a.l + " - " + a.f + ")", total = "(" + na + " + " + b.l + " - " + b.f + ")";
    std::string pre = quoted("precondition of '" + n + "': strict weak ordering");
    code += "if (" + total + " != 0) { ";
    for (auto v : {"x", "y", "z"}) {
      std::string p = a.f + "_pick" + v;
      code += "unsigned long " + p + " = " + nondet("unsigned long") + " % " + total + "; " + a.et + " pork_" + v +
              " = " + p + " < " + na + " ? " + at(a, a.f + " + " + p) + " : " + at(b, b.f + " + (" + p + " - " + na + ")") + "; ";
    }
    for (std::string pair : {"xx", "xy", "yx", "yz", "zy", "xz", "zx"}) {
      TRY(test, less("pork_" + pair.substr(0, 1), "pork_" + pair.substr(1)));
      code += "_Bool pork_" + pair + " = " + test + "; ";
    }
    code += "__CPROVER_assert(!pork_xx && (!(pork_xy && pork_yz) || pork_xz) && "
            "(pork_xy || pork_yx || pork_yz || pork_zy || (!pork_xz && !pork_zx)), " + pre + "); } ";
  }
  auto sorted = [&](const AlgoRange& r, const std::string& which) -> Text {
    if (!own && !comp && !descending) return checkSorted(r, n, which);
    std::string s = r.f + "_sorted";
    TRY(inversion, less(at(r, s), at(r, s + " - 1")));
    return "for (unsigned long " + s + " = " + r.f + "; " + inRange(r, s) + "; ++" + s +
           ") { if (" + s + " != " + r.f + ") __CPROVER_assert(!" + inversion + ", " +
           quoted("precondition of '" + n + "': " + which + " range is sorted") + "); } ";
  };
  TRY(sa, sorted(a, "first"));
  TRY(sb, sorted(b, "second"));
  std::string i = a.f + "_pos", j = b.f + "_pos";
  std::string x = at(a, i), y = at(b, j);
  TRY(xy, less(x, y));
  TRY(yx, less(y, x));
  code += sa + sb + "unsigned long " + i + " = " + a.f + ", " + j + " = " + b.f + "; ";
  std::string loop = "while (" + inRange(a, i) + " && " + inRange(b, j) + ") { ";
  if (includes)
    return Iter{a.first.container, code + loop + "if (" + yx + ") break; if (!" + xy + ") ++" + j +
                "; ++" + i + "; } " + j + " == " + b.l + "; })"};
  auto out = vectorOutput(c, n, dest, type, indexOnly);
  if (!out) return std::unexpected(out.error());
  if (out->object == a.o || out->object == b.o) return fail(n + " into its input (not translated yet)");
  const bool intersection = n.ends_with("::set_intersection"), unite = n.ends_with("::set_union");
  const bool bothTails = unite || n.ends_with("::set_symmetric_difference");
  std::string emitX = writeElement(*out, x, n), emitY = writeElement(*out, y, n);
  // Match equal keys from the front. Unmatched copies therefore come
  // from the tail of the longer run, even for distinguishable records.
  code += out->setup + loop + "if (" + xy + ") { " + (intersection ? "" : emitX) + "++" + i + "; } "
          "else if (" + yx + ") { " + (bothTails ? emitY : "") + "++" + j + "; } "
          "else { " + (intersection || unite ? emitX : "") + "++" + i + "; ++" + j + "; } } ";
  if (!intersection) code += "while (" + inRange(a, i) + ") { " + emitX + "++" + i + "; } ";
  if (bothTails) code += "while (" + inRange(b, j) + ") { " + emitY + "++" + j + "; } ";
  return Iter{out->container, code + out->cursor + "; })"};
}


// First form the stable partition. Move a matching element to the end of
// the matching prefix, shifting only the intervening non-matches.
std::expected<Translator::Iter, std::string> Translator::partitionRange(const CallExpr& c, const std::string& n) {
  const bool ranges = n.starts_with("std::ranges::");
  const bool copy = n.ends_with("partition_copy"), point = n.ends_with("partition_point");
  const bool query = n.ends_with("is_partitioned");
  const unsigned a = ranges ? 1 : 0;
  const unsigned count = (copy ? 5 : 3) + (ranges ? 2 : 0);
  const bool whole = ranges && c.getNumArgs() == count - 1;
  if ((!whole && c.getNumArgs() != count) || (!ranges && policyFirst(c)) ||
      (ranges && !isa<CXXDefaultArgExpr>(c.getArg(c.getNumArgs() - 1))))
    return fail(n + " with these arguments (not translated yet)");
  if ((copy || (ranges && !point && !query)) && !discarded(c))
    return fail(n + " with a used composite result (not translated yet)");
  const Expr* x = c.getArg(a);
  auto read = [&]() -> std::expected<AlgoRange, std::string> {
    if (whole) return wholeRange(n, x);
    const Expr* y = c.getArg(a + 1);
    if (auto p = positionRange(n, x, y, true, true)) return *p;
    if (const Expr* span = wholeSpan(x, y)) return spanRange(n, span, true, true);
    return algoRange(n, x, y, true, true);
  };
  auto input = read();
  if (!input) return std::unexpected(input.error());
  const auto& r = *input;
  QualType type = elementOf(r).getCanonicalType().getUnqualifiedType();
  if (const auto* rd = type->getAsCXXRecordDecl(); rd && !rd->isTriviallyCopyable())
    return fail(n + " with a nontrivial element");
  std::string i = r.f + "_i", j = r.f + "_j", mid = r.f + "_mid", tmp = r.f + "_tmp";
  auto at = [&](const std::string& pos) { return r.o + r.data + "[" + pos + "]"; };
  const unsigned dest = a + (whole ? 1 : 2);
  const Expr* pred = operationArgument(c.getArg(dest + (copy ? 2 : 0)));
  std::string setup = rangeHead(r, n);
  auto predicate = [&]() -> Text {
    auto valid = [&](const FunctionDecl* f) {
      return f && f->getNumParams() == 1 && f->getReturnType()->isBooleanType() &&
             readsKey(f->getParamDecl(0)->getType(), type);
    };
    if (const auto* le = dyn_cast<LambdaExpr>(pred)) {
      const auto* op = callOperatorFor(*le, type);
      if (!valid(op) || le->isMutable()) return fail(n + " with this predicate lambda");
      for (const auto& cap : le->captures())
        if (!cap.capturesVariable() || cap.getCaptureKind() != LCK_ByCopy ||
            !cap.getCapturedVar()->getType()->isIntegralOrEnumerationType())
          return fail(n + " with a stateful predicate");
      return lambdaCall(*op, *le, nullptr, {viaPointer(op->getParamDecl(0)->getType(), op) ? "&" + at(i) : at(i)});
    }
    if (const auto* d = dyn_cast<DeclRefExpr>(pred))
      if (const auto* f = dyn_cast<FunctionDecl>(d->getDecl()); valid(f))
        return keyMethodCall(*f, "", {at(i)});
    auto op = functionObjectOperator(pred->getType(), n, false);
    if (!op || !*op || !valid(**op)) return fail(n + " with this predicate");
    TRY(ct, cType(pred->getType().getUnqualifiedType()));
    TRY(init, expr(pred));
    setup += ct + " " + i + "_pred = " + init + "; ";
    return keyMethodCall(***op, i + "_pred", {at(i)});
  };
  TRY(match, predicate());
  std::string loop = "for (unsigned long " + i + " = " + r.f + "; " + inRange(r, i) + "; ++" + i + ") ";
  if (copy) {
    auto yes = vectorOutput(c, n, dest, type, true);
    if (!yes) return std::unexpected(yes.error());
    auto no = vectorOutput(c, n, dest + 1, type, true);
    if (!no) return std::unexpected(no.error());
    return Iter{r.first.container, "({ " + setup + yes->setup + no->setup + loop + "{ if (" + match + ") { " +
                writeElement(*yes, at(i), n) + "} else { " + writeElement(*no, at(i), n) + "} } (void)0; })"};
  }
  if (query || point) {
    std::string ok = mid + "_ok";
    std::string check = "({ " + setup + "unsigned long " + mid + " = " + r.f + "; _Bool " + ok + " = 1; " +
                        loop + "{ if (" + match + ") { " + ok + " &= " + i + " == " + mid + "; ++" + mid + "; } } ";
    if (point) check += "__CPROVER_assert(" + ok + ", " + quoted("precondition of '" + n + "': partitioned range") + "); ";
    return Iter{r.first.container, check + (point ? mid : ok) + "; })"};
  }
  std::string code = "({ " + setup + "unsigned long " + mid + " = " + r.f + "; " +
                     loop + "{ if (" + match + ") { " + r.et + " " + tmp + " = " + at(i) +
                     "; for (unsigned long " + j + " = " + i + "; " + j + " > " + mid + "; --" + j +
                     ") " + at(j) + " = " + at(j + " - 1") + "; " + at(mid) + " = " + tmp + "; ++" + mid + "; } } ";
  if (n.ends_with("::partition")) {
    // At each position any remaining element of the same group may
    // be selected. Skipping a swap is also possible. Thus every pair
    // of permutations is represented, with no change to the boundary.
    code += loop + "{ unsigned long " + j + " = " + nondet("unsigned long") + "; if (" + j + " > " +
            i + " && " + inRange(r, j) + " && ((" + i + " < " + mid + ") == (" + j + " < " + mid + "))) { " +
            r.et + " " + tmp + " = " + at(i) + "; " + at(i) + " = " + at(j) + "; " + at(j) + " = " + tmp + "; } } ";
  }
  return Iter{r.first.container, code + mid + "; })"};
}

}  // namespace pork::ctranslate
