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
  const auto* spec = vectorSpec(container->getType().getNonReferenceType()->getAsCXXRecordDecl());
  if (!spec || !ctx_.hasSameType(type, optionalValue(*spec).getCanonicalType()))
    return fail(n + " needs a vector destination of the same element type (not translated yet)");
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
    const CallExpr& c, const std::string& n, bool indexOnly) {
  const bool unique = n == "std::unique_copy";
  if (c.getNumArgs() != (unique ? 3u : 4u) || policyFirst(c))
    return fail(n + " with these arguments (not translated yet)");
  auto input = algoRange(n, c.getArg(0), c.getArg(1), true);
  if (!input) return std::unexpected(input.error());
  const auto& r = *input;
  QualType type = elementOf(r).getCanonicalType();
  if (!vectorSpec(r.spec) || !type->isIntegerType() || type->isBooleanType())
    return fail(n + " needs an integer vector (not translated yet)");
  auto out = vectorOutput(c, n, 2, type, indexOnly);
  if (!out) return std::unexpected(out.error());
  if (out->object == r.o) return fail(n + " into its input (not translated yet)");
  std::string i = "pork_ai" + std::to_string(++loops_);
  std::string x = r.o + ".data[" + i + "]", keep;
  if (unique) {
    keep = i + " == " + r.f + " || " + x + " != " + r.o + ".data[" + i + " - 1]";
  } else {
    TRY(remove, integerPredicate(c.getArg(3), type, x));
    keep = "!(" + remove + ")";
  }
  return Iter{out->container, "({ " + rangeHead(r, n) + out->setup + "for (unsigned long " + i + " = " +
              r.f + "; " + inRange(r, i) + "; ++" + i + ") { if (" + keep + ") { " +
              writeElement(*out, x, n) + "} } " + out->cursor + "; })"};
}

}  // namespace pork::ctranslate
