// Algorithms with a variable output length. Stone checks disjointness
// (STN-77). Silver checks the actual writes, including model limits.
#include "Translator.hpp"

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
  if (c.getNumArgs() != 5 || policyFirst(c)) return fail(n + " with these arguments (not translated yet)");
  auto left = algoRange(n, c.getArg(0), c.getArg(1), true);
  if (!left) return std::unexpected(left.error());
  auto right = algoRange(n, c.getArg(2), c.getArg(3), true);
  if (!right) return std::unexpected(right.error());
  const auto& a = *left;
  const auto& b = *right;
  QualType type = elementOf(a).getCanonicalType();
  if (!vectorSpec(a.spec) || !vectorSpec(b.spec) || !type->isIntegerType() || type->isBooleanType() ||
      !ctx_.hasSameType(type, elementOf(b).getCanonicalType()))
    return fail(n + " needs vectors of the same integer type (not translated yet)");
  auto out = vectorOutput(c, n, 4, type, indexOnly);
  if (!out) return std::unexpected(out.error());
  if (out->object == a.o || out->object == b.o) return fail(n + " into its input (not translated yet)");

  const bool intersection = n == "std::set_intersection", unite = n == "std::set_union";
  std::string i = a.f + "_pos", j = b.f + "_pos";
  std::string x = a.o + a.data + "[" + i + "]", y = b.o + b.data + "[" + j + "]";
  std::string emitX = writeElement(*out, x, n), emitY = writeElement(*out, y, n);
  std::string code = "({ " + rangeHead(a, n) + rangeHead(b, n) + out->setup +
                     checkSorted(a, n, "first") + checkSorted(b, n, "second") +
                     "unsigned long " + i + " = " + a.f + ", " + j + " = " + b.f + "; ";
  code += "while (" + inRange(a, i) + " && " + inRange(b, j) + ") { "
          "if (" + x + " < " + y + ") { " + (intersection ? "" : emitX) + "++" + i + "; } "
          "else if (" + y + " < " + x + ") { " + (unite ? emitY : "") + "++" + j + "; } "
          "else { " + (unite || intersection ? emitX : "") + "++" + i + "; ++" + j + "; } } ";
  if (!intersection) code += "while (" + inRange(a, i) + ") { " + emitX + "++" + i + "; } ";
  if (unite) code += "while (" + inRange(b, j) + ") { " + emitY + "++" + j + "; } ";
  return Iter{out->container, code + out->cursor + "; })"};
}

// First form the stable partition. Move a matching element to the end of
// the matching prefix, shifting only the intervening non-matches.
std::expected<Translator::Iter, std::string> Translator::partitionRange(const CallExpr& c, const std::string& n) {
  if (c.getNumArgs() != 3 || policyFirst(c)) return fail(n + " with these arguments (not translated yet)");
  auto input = algoRange(n, c.getArg(0), c.getArg(1), true);
  if (!input) return std::unexpected(input.error());
  const auto& r = *input;
  QualType type = elementOf(r).getCanonicalType();
  if (!vectorSpec(r.spec) || !type->isIntegerType() || type->isBooleanType())
    return fail(n + " needs an integer vector (not translated yet)");
  const auto* le = dyn_cast<LambdaExpr>(c.getArg(2)->IgnoreImplicit()->IgnoreParens());
  const auto* body = le ? dyn_cast<CompoundStmt>(le->getBody()) : nullptr;
  const auto* ret = body && body->size() == 1 ? dyn_cast<ReturnStmt>(*body->body_begin()) : nullptr;
  if (!ret || !ret->getRetValue() || ret->getRetValue()->HasSideEffects(ctx_))
    return fail(n + " needs a single side-effect-free return expression");
  std::string i = r.f + "_i", j = r.f + "_j", mid = r.f + "_mid", tmp = r.f + "_tmp";
  auto at = [&](const std::string& pos) { return r.o + r.data + "[" + pos + "]"; };
  TRY(match, integerPredicate(c.getArg(2), type, at(i)));
  std::string loop = "for (unsigned long " + i + " = " + r.f + "; " + inRange(r, i) + "; ++" + i + ") ";
  std::string code = "({ " + rangeHead(r, n) + "unsigned long " + mid + " = " + r.f + "; " +
                     loop + "{ if (" + match + ") { " + r.et + " " + tmp + " = " + at(i) +
                     "; for (unsigned long " + j + " = " + i + "; " + j + " > " + mid + "; --" + j +
                     ") " + at(j) + " = " + at(j + " - 1") + "; " + at(mid) + " = " + tmp + "; ++" + mid + "; } } ";
  if (n == "std::partition") {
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
