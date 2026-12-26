#include "Diamond.hpp"

namespace pork {
namespace {

struct Pair {
  Bodies bodies;
  bool bounded = false;
};

// Only executable bodies can supply evidence. In particular, following
// calls must cross modular boundaries, even when Silver used a contract.
std::expected<Pair, std::string> independent(const FactsMap& facts, const Evidence& verdicts,
                                             const FunctionFacts& impl, DiamondResult& report) {
  const auto& b = report.binding;
  if (!b.error.empty()) return std::unexpected(b.error);
  // Report an ineligible reference before checking the replacement body.
  if (auto ref = verdicts.find(b.reference);
      ref != verdicts.end() && ref->second.kind == Verdict::Kind::notStone) {
    if (auto f = facts.find(b.reference); f != facts.end())
      return std::unexpected("reference " + f->second.name + " is not Stone: " + ref->second.reason);
  }
  Pair pair;
  const bool sameBuffer = b.bufferReferenceSignature.empty() && impl.c && *impl.c &&
                          !(**impl.c).comparison.sharedInputs.empty();
  std::set<std::string> left, right, active;
  auto visit = [&](this auto&& self, const std::string& id, std::set<std::string>& seen,
                   const std::string& forbidden) -> std::string {
    if (id == forbidden) return "delegation between the two functions";
    if (active.contains(id)) return "recursive dependency";
    if (!seen.insert(id).second) return {};
    auto it = facts.find(id);
    if (it == facts.end()) return "missing executable body for " + id;
    const auto& f = it->second;
    if (f.replacement && id != impl.usr) return "nested or cyclic replacement contract";
    if (!f.c || !*f.c || !verdicts.contains(id) || verdicts.at(id).kind != Verdict::Kind::silver)
      return "requires independent Silver evidence for " + f.name;
    if (id != impl.usr && !verdicts.at(id).provedFor.empty())
      return "requires unrestricted Silver evidence for " + f.name;
    const auto& c = **f.c;
    if (!c.comparison.unsupported.empty()) return f.name + ": " + c.comparison.unsupported;
    const bool buffer = !b.bufferReferenceSignature.empty();
    const auto role = sameBuffer && (id == impl.usr || id == b.reference) ? (**impl.c).comparison.buffer
                    : buffer && id == impl.usr ? Comparison::Buffer::span
                    : buffer && id == b.reference ? Comparison::Buffer::pointer
                    : Comparison::Buffer::none;
    if (c.comparison.buffer != role || (sameBuffer && role != Comparison::Buffer::none && c.comparison.sharedInputs.empty()))
      return f.name + ": unsupported buffer signature";
    if (id == impl.usr && c.comparison.signature != b.signature) return "definition signature mismatch";
    if (id == b.reference && c.comparison.signature != (buffer ? b.bufferReferenceSignature : b.signature))
      return "definition signature mismatch";
    if (&seen == &right && left.contains(id)) report.shared.insert(f.name);
    else pair.bodies.push_back(&c);
    // The span's model-A input bound is proved by coverage below. Only
    // waive that harness limit when Silver also proved the unbounded
    // model. Keep every body, dependency and reported size restriction.
    const bool spanInput = role == Comparison::Buffer::span && c.vectorB && !c.boundedB;
    pair.bounded |= verdicts.at(id).sizeBound != 0 || c.bodyBounded ||
                    (!spanInput && (c.bounded || c.harnessBounded));
    active.insert(id);
    for (const auto& [target, callee] : f.callees) {
      // The C body already contains the operation and its index check.
      if (sameBuffer && !callee.inProject && !facts.contains(target) && c.comparison.arrayAccesses.contains(target))
        continue;
      if (auto why = self(target, seen, forbidden); !why.empty()) return why;
    }
    active.erase(id);
    return {};
  };
  if (auto why = visit(impl.usr, left, b.reference); !why.empty()) return std::unexpected(why);
  if (auto why = visit(b.reference, right, impl.usr); !why.empty()) return std::unexpected(why);
  // DIA-7: a pointer one function requires non-null and the other does not
  // leaves null out of the comparison (a narrower domain).
  if ((**facts.at(impl.usr).c).comparison.nonNullPlaces != (**facts.at(b.reference).c).comparison.nonNullPlaces)
    return std::unexpected("the two functions require different pointer parameters non-null");
  return pair;
}

enum class Stage { witness, coverage, equality };
constexpr auto gap = "reference input excluded by implementation";
constexpr auto difference = "different observable results";

struct Query {
  std::string id, setup, covered, compare;
  bool bounded, alternative;
  unsigned spanBound;
  std::string scope, domain;

  std::string program(Stage stage) const {
    if (stage == Stage::witness)
      return setup + "__CPROVER_assert(0, \"" + kGoldMarker + "\");\n}\n";
    if (stage == Stage::coverage)
      return setup + "__CPROVER_assert(" + covered + ", \"" + gap + "\");\n}\n";
    return setup + compare + "}\n";
  }
};

bool accept(Stage stage, const ProofResult& result, DiamondResult& d) {
  if (!result) {
    d.status = result.error().timedOut ? "timeout" : "interrupted";
    d.detail = result.error().message;
    return false;
  }
  if (stage == Stage::witness && result->empty()) {
    d.domain = "empty";
    d.detail = "empty reference domain";
    return false;
  }
  for (const auto& failure : *result) {
    if (stage == Stage::witness && failure.description == kGoldMarker && failure.missingFunction.empty()) continue;
    if (stage == Stage::coverage && failure.description == gap) d.domain = "uncovered";
    if (stage == Stage::equality && failure.description == difference) d.status = "different";
    d.detail = failure.description;
    if (!failure.modelInputs.empty()) d.detail += "\n" + failure.modelInputs;
    return false;
  }
  if (stage == Stage::witness) d.domain = "nonempty";
  if (stage == Stage::coverage) d.domain = "covered";
  return true;
}

std::expected<Query, std::string> prepare(const FactsMap& facts, const Evidence& verdicts,
                                          const FunctionFacts& f, DiamondResult& d) {
  auto pair = independent(facts, verdicts, f, d);
  if (!pair) return std::unexpected(pair.error());
  auto program = comparisonProgram(pair->bodies);
  if (!program) return std::unexpected(program.error());
  const auto& i = **f.c;
  const auto& r = **facts.at(d.binding.reference).c;
  const auto& a = i.comparison;
  if (a.observations != r.comparison.observations || a.result != r.comparison.result)
    return std::unexpected("incompatible observable outputs");
  // Encode identities as numbers so paths cannot introduce C tokens.
  for (const auto& id : {f.usr, d.binding.reference}) {
    *program += "// binding";
    for (unsigned char ch : id) *program += " " + std::to_string(ch);
    *program += "\n";
  }
  for (const auto* body : pair->bodies) *program += "// model " + body->comparison.model + "\n";
  // Start with the reference's independent pointer and count. Building
  // inputs from the span harness would silently restrict reference sizes.
  const bool buffer = !d.binding.bufferReferenceSignature.empty();
  const bool shared = !buffer && !a.sharedInputs.empty();
  const auto& inputs = shared ? a.sharedInputs : a.inputs;
  const auto& refArgs = shared ? r.comparison.arguments : buffer ? r.comparison.copiedArguments : a.copiedArguments;
  auto setup = *program + a.predicate + r.comparison.predicate + "void pork_harness(void) {\n" +
               (buffer ? r.comparison.inputs : "") + inputs +
               "__CPROVER_assume(" + r.name + "__domain(" + refArgs + "));\n";
  auto covered = i.name + "__domain(" + a.arguments + ")";
  const bool value = a.result != "void";
  auto compare = (value ? a.result + " pork_ra = " : "") + i.name + "(" + a.arguments + ");\n" +
                 (value ? a.result + " pork_rb = " : "") + r.name + "(" + refArgs + ");\n" +
                 a.copies +
                 "__CPROVER_assert(1" + a.observations + ", \"" + difference + "\");\n";
  // Only the equality query executes the two bodies.
  if (a.constantDivision || r.comparison.constantDivision)
    compare = std::string(kDiamondDivision) + "\n" + compare;
  else if (a.variableArithmetic || r.comparison.variableArithmetic)
    compare = std::string(kDiamondArithmetic) + "\n" + compare;
  else
    compare = std::string(kDiamondEquality) + "\n" + compare;
  const auto spanBound = shared ? r.comparison.spanBound : std::nullopt;
  std::string scope;
  if (!i.proofDomain.empty())
    scope = "__CPROVER_assume(" + i.name + "__scope(" + a.arguments + "));\n";
  return Query{f.usr, setup, covered, compare, pair->bounded || spanBound.has_value(), a.alternative,
               spanBound.value_or(0), scope, i.proofDomain};
}

}  // namespace

void diamond(const FactsMap& facts, Evidence& verdicts, IProver& prover, unsigned jobs) {
  std::vector<Query> pending;
  for (const auto& [id, f] : facts) {
    if (!f.replacement) continue;
    auto& v = verdicts.at(id);
    auto& d = v.diamond.emplace();
    d.binding = *f.replacement;
    d.status = "unknown";
    if (auto ref = verdicts.find(d.binding.reference); ref != verdicts.end()) {
      const auto& r = ref->second;
      v.assumptions.insert(r.assumptions.begin(), r.assumptions.end());
      if (r.sizeBound && (!v.sizeBound || r.sizeBound < v.sizeBound)) v.sizeBound = r.sizeBound;
    }
    auto q = prepare(facts, verdicts, f, d);
    if (!q) d.detail = q.error();
    else pending.push_back(std::move(*q));
  }
  for (Stage stage : {Stage::witness, Stage::coverage, Stage::equality}) {
    if (pending.empty()) break;
    std::vector<std::string> programs;
    for (const auto& q : pending) programs.push_back(q.program(stage));
    auto answers = runPrograms(programs, prover, jobs, {}, {});
    std::vector<Query> next;
    for (std::size_t k = 0; k < pending.size(); ++k) {
      auto& q = pending[k];
      auto& v = verdicts.at(q.id);
      auto& d = *v.diamond;
      // Domain coverage must hold for all reference inputs. Narrow only
      // the comparison and require a witness in the intersection first.
      if (stage == Stage::equality && !q.scope.empty() && !answers[k] &&
          !answers[k].error().notRun && hitLimit(answers[k].error())) {
        q.setup += q.scope;
        auto witness = prover.prove(q.program(Stage::witness));
        if (witness && witness->size() == 1 && witness->front().description == kGoldMarker &&
            witness->front().missingFunction.empty()) {
          answers[k] = prover.prove(q.program(Stage::equality));
          describeBoundRetry(answers[k], q.domain);
          if (!answers[k]) v.limitHit = hitLimit(answers[k].error());
          if (answers[k] && answers[k]->empty()) v.provedFor = q.domain;
        }
      }
      // A failed stage keeps whether the prover stopped at a limit, so the
      // report names the limit and not a tool error.
      if (!answers[k] && !answers[k].error().notRun) v.limitHit = hitLimit(answers[k].error());
      if (!accept(stage, answers[k], d)) continue;
      if (stage != Stage::equality) next.push_back(std::move(q));
      else {
        d.status = "equal";
        // A nonempty domain and two legal scalar outputs give a
        // restricting postcondition. Choose another scalar value.
        if (q.alternative) v.gold = {GoldResult::Status::proved};
        d.proved = !q.bounded && v.provedFor.empty() && v.gold.status == GoldResult::Status::proved;
        if (!v.provedFor.empty()) d.detail = "proved for " + v.provedFor;
        if (q.bounded) d.detail = "size bound limits coverage";
        if (q.spanBound && (!v.sizeBound || q.spanBound < v.sizeBound)) v.sizeBound = q.spanBound;
      }
    }
    pending = std::move(next);
  }
  std::set<std::string> failed;
  for (auto& [id, v] : verdicts) {
    if (!v.diamond || v.diamond->status == "equal") continue;
    if (v.diamond->status == "timeout") v.diamond->detail = "timeout: " + v.diamond->detail;
    failed.insert(id);
    if (v.kind == Verdict::Kind::silver) {
      v.kind = Verdict::Kind::stone;
      v.reason = "PORK_EQUIVALENT: " + v.diamond->detail;
      if (v.diamond->status == "timeout" || v.diamond->status == "interrupted")
        v.reason = "prover failed: " + v.reason;
      // SLV-192: the products of the function and of its reference. Only
      // the equality question runs the two bodies; the questions about the
      // domain before it hold the preconditions alone.
      if (v.diamond->status == "timeout" && v.diamond->domain == "covered") {
        std::vector<std::string> products;
        for (const std::string& part : {id, v.diamond->binding.reference})
          if (auto f = facts.find(part); f != facts.end() && f->second.c && f->second.c->has_value())
            for (const std::string& p : f->second.c->value().openProducts) {
              auto named = hintLocation(p, facts.at(id), f->second);
              if (std::ranges::find(products, named) == products.end()) products.push_back(std::move(named));
            }
        if (!products.empty()) {
          std::string named = products[0];
          if (products.size() == 2) named += " and " + products[1];
          if (products.size() > 2)
            named += ", " + products[1] + " and " + std::to_string(products.size() - 2) + " more";
          v.reason += "; " + named + (products.size() == 1 ? " multiplies" : " multiply") +
                      " two values that the inputs choose: a precondition that bounds one of them makes the "
                      "proof smaller (SLV-192)";
        }
      }
      else if (v.diamond->status == "unknown" && v.diamond->domain == "unchecked")
        v.reason = std::string(kModelLimit) + v.reason;
      v.gold = {};
    }
  }
  if (failed.empty()) return;
  // A modular caller must lose its evidence even when its proof used
  // only the explicit POST of a failed replacement.
  bool changed = true;
  while (changed) {
    changed = false;
    for (const auto& [id, f] : facts) {
      if (failed.contains(id)) continue;
      for (const auto& [target, callee] : f.callees) {
        if (!failed.contains(target)) continue;
        changed = true;
        failed.insert(id);
        auto& v = verdicts.at(id);
        if (v.kind == Verdict::Kind::silver) {
          v.kind = Verdict::Kind::stone;
          v.reason = "depends on an unproved PORK_EQUIVALENT";
          v.gold = {};
        }
        break;
      }
    }
  }
}

}  // namespace pork
