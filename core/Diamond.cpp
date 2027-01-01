#include "Diamond.hpp"

namespace pork {
namespace {

struct Pair {
  Bodies bodies;
  bool bounded = false;
};

// The verdict of a function whose proof holds except that a line of its
// own is never reached (dead, or beyond the model's bounds). Its body ran
// without a failed check on every input the proof covers, so a difference
// the comparison finds is a real one; an equal answer proves nothing.
bool unreachedOnly(const Verdict& v) {
  return v.kind == Verdict::Kind::stone && v.reason.starts_with("line ") &&
         v.reason.contains(" is never reached in the proof: ") && !v.reason.contains(" of this caller");
}

// DIA-9: whether usr names a constructor or the destructor of the
// standard exception type (`std::invalid_argument` ->
// `c:@N@std@S@invalid_argument@F@invalid_argument#...`, `...@F@~invalid_argument#`).
bool exitConstructor(const std::string& usr, const std::string& type) {
  constexpr std::string_view std = "std::";
  if (!type.starts_with(std)) return false;
  const std::string name = type.substr(std.size());
  if (name.find(':') != std::string::npos) return false;
  const std::string member = "c:@N@std@S@" + name + "@F@";
  return usr.starts_with(member + name + "#") || usr.starts_with(member + "~" + name + "#");
}

// Only executable bodies can supply evidence. In particular, following
// calls must cross modular boundaries, even when Silver used a contract.
std::expected<Pair, std::string> independent(const FactsMap& facts, const Evidence& verdicts,
                                             const FunctionFacts& impl, DiamondResult& report, bool deferred = false) {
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
    // DIA-8 (--silver-via-equivalent): an implementation whose own proof
    // waits for the round comparison is Stone so far.
    const bool waiting = deferred && id == impl.usr && f.c && *f.c && verdicts.contains(id) &&
                         verdicts.at(id).kind == Verdict::Kind::stone && verdicts.at(id).reason.empty();
    if (f.c && *f.c && verdicts.contains(id) && id == impl.usr && unreachedOnly(verdicts.at(id)))
      report.unreached = true;
    else if (!waiting && (!f.c || !*f.c || !verdicts.contains(id) || verdicts.at(id).kind != Verdict::Kind::silver))
      return "requires independent Silver evidence for " + f.name;
    if (id != impl.usr && !verdicts.at(id).provedFor.empty())
      return "requires unrestricted Silver evidence for " + f.name;
    const auto& c = **f.c;
    // DIA-1: the pair's own signatures are compared; a function they only
    // call contributes its body, so its parameters may be of any form Silver
    // translates (a step taking std::span<const T, C>).
    const bool called = id != impl.usr && id != b.reference;
    if (const auto& why = called ? c.comparison.bodyUnsupported : c.comparison.unsupported; !why.empty())
      return f.name + ": " + why;
    const bool buffer = !b.bufferReferenceSignature.empty();
    const auto role = sameBuffer && (id == impl.usr || id == b.reference) ? (**impl.c).comparison.buffer
                    : buffer && id == impl.usr ? Comparison::Buffer::span
                    : buffer && id == b.reference ? Comparison::Buffer::pointer
                    : Comparison::Buffer::none;
    if (!called && (c.comparison.buffer != role ||
                    (sameBuffer && role != Comparison::Buffer::none && c.comparison.sharedInputs.empty())))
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
      // DIA-2: the C body already contains the library operation, as the
      // same model the Silver proof used (with its checks). A library call
      // translated as a contract is not in libraryModels and needs a body.
      if (!callee.inProject && !facts.contains(target) && c.comparison.libraryModels.contains(target)) continue;
      // DIA-9: the declared exception's constructor; the throw is not
      // translated as a call (its argument is a literal, SLV-245).
      if (!callee.inProject && !facts.contains(target) && !c.exitType.empty() && exitConstructor(target, c.exitType))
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
  // DIA-8: the loop-free obligations O2 and O3, and how the rounds compare
  // ("4 against 1"); empty when the pair does not have the forms.
  std::vector<std::string> rounds{};
  // With an explicit POST these are supplementary checks only. Their
  // answers cannot replace the bounded comparison or award Diamond.
  std::vector<std::string> goldRounds{};
  std::string roundsWords{};
  // DIA-8 (--silver-via-equivalent): the loop-free safety queries S1, S2,
  // L1 and L2 of the implementation, and whether its start is a constant
  // expression (S0). Empty when the pair does not have the forms.
  std::vector<std::string> safety{};
  bool startConstant = false;
  // DIA-9: the two functions' names and declared exit types (empty for
  // none), to name the two outcomes of a difference.
  std::string implName{}, refName{}, implExit{}, refExit{};

  std::string program(Stage stage) const {
    if (stage == Stage::witness)
      return setup + "__CPROVER_assert(0, \"" + kGoldMarker + "\");\n}\n";
    if (stage == Stage::coverage)
      return setup + "__CPROVER_assert(" + covered + ", \"" + gap + "\");\n}\n";
    return setup + compare + "}\n";
  }
};

// DIA-9: `I throws std::invalid_argument, R returns 3`, from the values a
// difference's counterexample gives the two outcomes.
std::string outcomes(const Query& q, const std::string& inputs) {
  auto value = [&](const std::string& label) -> std::optional<std::string> {
    const std::string key = label + " = ";
    for (std::size_t at = 0; at < inputs.size();) {
      auto end = inputs.find('\n', at);
      if (end == std::string::npos) end = inputs.size();
      std::string_view line(inputs.data() + at, end - at);
      while (line.starts_with(' ')) line.remove_prefix(1);
      if (line.starts_with(key)) return std::string(line.substr(key.size()));
      at = end + 1;
    }
    return std::nullopt;
  };
  auto side = [&](const std::string& name, const std::string& role, const std::string& exit) -> std::string {
    const auto thrown = value(role + " throws");
    if (!thrown) return {};
    if (*thrown == "TRUE" || *thrown == "1") return name + " throws " + exit;
    const auto result = value(role);
    return name + " returns" + (result ? " " + *result : std::string());
  };
  const auto i = side(q.implName, "implementation", q.implExit), r = side(q.refName, "reference", q.refExit);
  if (i.empty() || r.empty()) return {};
  return i + ", " + r;
}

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

// DIA-8: both functions have the loop forms, the steps they call are
// proved Silver on every value without a precondition, and the starts
// agree (O1). The programs of O2 and O3 then decide; none when the forms
// do not hold.
std::vector<std::string> roundObligations(const FactsMap& facts, const Evidence& verdicts, const CFunction& impl,
                                          const CFunction& ref, const std::string& program, std::string& words,
                                          std::vector<std::string>& safety) {
  const auto& i = impl.comparison.rounds;
  const auto& r = ref.comparison.rounds;
  // I is either C elements a round then the rest, or (C = 1) one element
  // a round as R: then only O3 holds, with I's round as its rest.
  const bool plain = i && i->chunk == 0;
  if (!i || !r || (i->chunk < 2 && !plain) || r->chunk != 0 || i->acc != r->acc || i->elem != r->elem ||
      i->start != r->start || (!plain && i->rest.empty())) {
      return {};
  }
  auto unbounded = [&](const std::string& usr) {
    auto f = facts.find(usr);
    auto v = verdicts.find(usr);
    return f != facts.end() && v != verdicts.end() && f->second.c && *f->second.c &&
           v->second.kind == Verdict::Kind::silver && v->second.provedFor.empty() && v->second.sizeBound == 0 &&
           (**f->second.c).satisfiable.empty() && !(**f->second.c).bodyBounded;
  };
  for (const auto* rounds : {&*i, &*r})
    for (const auto& usr : rounds->steps)
      if (!unbounded(usr)) return {};
  for (const auto* c : {&impl, &ref})
    if (!c->satisfiable.empty() || !c->proofDomain.empty()) return {};
  // A harness gives each round its accumulator and elements and reads the
  // accumulator it leaves.
  const std::string& acc = i->acc;
  const std::string& elem = i->elem;
  auto harness = [&](unsigned count, const std::string& body, bool equality = true) {
    std::string h = program + (equality ? std::string(kDiamondEquality) + "\n" : std::string()) + acc + " __VERIFIER_nondet_pork_rounds_acc(void);\n" + elem +
                    " __VERIFIER_nondet_pork_rounds_elem(void);\nvoid pork_harness(void) {\n" + acc +
                    " pork_ra = __VERIFIER_nondet_pork_rounds_acc();\n__CPROVER_input(\"input acc\", pork_ra);\n" + elem + " pork_rx[" +
                    std::to_string(count) + "];\n";
    for (unsigned j = 0; j < count; ++j) {
      const auto at = "pork_rx[" + std::to_string(j) + "]";
      h += at + " = __VERIFIER_nondet_pork_rounds_elem();\n__CPROVER_input(\"input x" + std::to_string(j) + "\", " + at + ");\n";
    }
    return h + acc + " pork_in_acc;\nconst " + elem + " *pork_in_x;\n" + acc + " pork_out;\n" + body +
           "}\n";
  };
  auto run = [&](const std::string& block, const std::string& from, const std::string& at, const std::string& into) {
    return "pork_in_acc = " + from + ";\npork_in_x = " + at + ";\n" + block + acc + " " + into + " = pork_out;\n";
  };
  // S1, S2 (--silver-via-equivalent): each round of I on any accumulator
  // and elements, with no assertion of its own: only the run-time checks
  // every Silver program gets (overflow, shifts, division, indices).
  // L1, L2: the loop control of I's form, for any size n a span of T may
  // have and any k <= n (k starts at 0 <= n, and each loop keeps k <= n):
  // the indices a round reads are below n, subspan(k).first<C>() has its
  // preconditions, k + C does not wrap, and n - k decreases.
  if (!i->size.empty() && !i->sizeLimit.empty()) {
    if (!plain) safety.push_back(harness(i->chunk, run(i->round, "pork_ra", "pork_rx", "pork_rq"), false));
    safety.push_back(harness(1, run(plain ? i->round : i->rest, "pork_ra", "pork_rx", "pork_rs"), false));
    const std::string& z = i->size;
    auto control = [&](unsigned step, const std::string& test, std::string checks) {
      const std::string by = std::to_string(step);
      return z + " __VERIFIER_nondet_pork_rounds_size(void);\nvoid pork_harness(void) {\n" + z +
             " pork_n = __VERIFIER_nondet_pork_rounds_size();\n" + z +
             " pork_k = __VERIFIER_nondet_pork_rounds_size();\n__CPROVER_assume(pork_n <= (" + z + ")" + i->sizeLimit +
             "ull);\n__CPROVER_assume(pork_k <= pork_n);\n__CPROVER_assert(pork_k <= (" + z + ")-1 - " + by +
             "u, \"pork: k + C wraps\");\nif (" + test + ") {\n" + checks + z + " pork_next = pork_k + " + by +
             "u;\n__CPROVER_assert(pork_next <= pork_n, \"pork: k passes n\");\n"
             "__CPROVER_assert(pork_n - pork_next < pork_n - pork_k, \"pork: n - k does not decrease\");\n}\n}\n";
    };
    if (!plain) {
      std::string reads;
      for (unsigned j = 0; j < i->chunk; ++j)
        reads += "__CPROVER_assert(pork_k + " + std::to_string(j) + "u < pork_n, \"pork: index of v[k + j]\");\n";
      reads += "__CPROVER_assert(pork_k <= pork_n && " + std::to_string(i->chunk) +
               "u <= pork_n - pork_k, \"pork: subspan(k).first<C>()\");\n";
      safety.push_back(control(i->chunk, "pork_k + " + std::to_string(i->chunk) + "u <= pork_n", reads));
    }
    safety.push_back(control(1, "pork_k < pork_n", "__CPROVER_assert(pork_k < pork_n, \"pork: index of v[k]\");\n"));
  }
  // A plain I: its round against R's round (O3), always proved, so that
  // the rounds decide even when both call one step.
  if (plain) {
    words = "1 against 1";
    return {harness(1, run(i->round, "pork_ra", "pork_rx", "pork_rs") + run(r->round, "pork_ra", "pork_rx", "pork_rt") +
                           "__CPROVER_assert(pork_rs == pork_rt, \"" + std::string(kDiamondRounds) + "\");\n")};
  }
  // O2: one round of I is chunk rounds of I's rest.
  std::string o2 = run(i->round, "pork_ra", "pork_rx", "pork_rq") + acc + " pork_rr0 = pork_ra;\n";
  for (unsigned j = 0; j < i->chunk; ++j)
    o2 += run(i->rest, "pork_rr" + std::to_string(j), "&pork_rx[" + std::to_string(j) + "]",
              "pork_rr" + std::to_string(j + 1));
  o2 += "__CPROVER_assert(pork_rq == pork_rr" + std::to_string(i->chunk) + ", \"" + std::string(kDiamondRounds) +
        "\");\n";
  std::vector<std::string> programs{harness(i->chunk, o2)};
  // O3: I's rest is R's round; nothing to prove when both call one step.
  if (i->restStep.empty() || i->restStep != r->roundStep)
    programs.push_back(harness(1, run(i->rest, "pork_ra", "pork_rx", "pork_rs") +
                                      run(r->round, "pork_ra", "pork_rx", "pork_rt") +
                                      "__CPROVER_assert(pork_rs == pork_rt, \"" + std::string(kDiamondRounds) +
                                      "\");\n"));
  words = std::to_string(i->chunk) + " against 1";
  return programs;
}

// DIA-8 (--silver-via-equivalent): the note when a round of the
// implementation has a run-time error for some accumulator or elements.
void roundsUnsafe(const FactsMap& facts, const Query& q, Verdict& v, const std::string& error) {
  const auto& f = facts.at(q.id);
  const auto r = facts.find(v.diamond->binding.reference);
  const std::string ref = r != facts.end() ? r->second.name : v.diamond->binding.name;
  v.notes.push_back({f.line, f.column,
                     "PORK_EQUIVALENT(" + ref + "): the round comparison does not hold for every accumulator (" +
                         error + "); Silver is the function's own proof (DIA-8)"});
}

// DIA-8 (--silver-via-equivalent): an implementation whose own Silver
// proof is bounded is Silver for every length when the pair is equal by
// induction over rounds (byRounds), its reference is Silver for every
// length, its start is a constant expression (S0), and S1, S2, L1 and L2
// hold with an answer. A Gold verdict its own bounded proof gave keeps the
// bound. Only the Silver proof is named in that case. An unsuccessful
// attempt to supply this extra information leaves the report unchanged.
void silverVia(const FactsMap& facts, const Evidence& verdicts, const Query& q, Verdict& v, IProver& prover,
               bool keepGold) {
  if (v.kind != Verdict::Kind::silver || v.sizeBound == 0 || !v.provedFor.empty() || q.safety.empty()) return;
  const auto& ref = v.diamond->binding.reference;
  auto r = facts.find(ref);
  if (r == facts.end()) return;
  auto rv = verdicts.find(ref);
  if (rv == verdicts.end() || rv->second.kind != Verdict::Kind::silver || rv->second.sizeBound != 0 ||
      !rv->second.provedFor.empty() || !q.startConstant)
    return;
  // The round queries (S1 and S2, or S2 alone for a plain I) come first,
  // then as many loop-control queries (L1 and L2, or L2).
  const std::size_t rounds = q.safety.size() / 2;
  for (std::size_t k = 0; k < q.safety.size(); ++k) {
    auto o = prover.prove(q.safety[k]);
    if (o && o->empty()) continue;
    if (!keepGold && o && k < rounds) roundsUnsafe(facts, q, v, o->front().description);
    return;
  }
  if (keepGold) {
    // A separate Silver result for the report. Keep Gold's assumptions
    // and bound, and do not make its receipt depend on the reference.
    v.silverVia = r->second.name;
    return;
  }
  // The own proof's bound on the span (`std::span size <= 16`) no longer
  // limits the verdict; the reference's assumptions, joined at the start of
  // diamond(), name the span's real limit.
  const std::string bound = " size <= " + std::to_string(v.sizeBound);
  std::erase_if(v.assumptions, [&](const Assumption& a) { return a.text.ends_with(bound); });
  v.sizeBound = 0;
  v.limitHit = false;
  v.silverVia = r->second.name;
  v.silverViaUsr = ref;
}

std::expected<Query, std::string> prepare(const FactsMap& facts, const Evidence& verdicts,
                                          const FunctionFacts& f, DiamondResult& d, bool deferred = false) {
  auto pair = independent(facts, verdicts, f, d, deferred);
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
  // DIA-9: a declared exit is an outcome. Both leave by it (of one exact
  // type), or both return normally with equal observations; the outputs
  // are compared only on normal returns.
  const auto& refExit = r.comparison.exitType;
  if (!a.exitType.empty() || !refExit.empty()) {
    auto callOf = [](const std::string& name, bool exit, const std::string& flag, const std::string& args) {
      if (!exit) return name + "(" + args + ")";
      return name + "__exit(&" + flag + (args.empty() ? "" : ", " + args) + ")";
    };
    const bool sameType = !a.exitType.empty() && a.exitType == refExit;
    compare = "_Bool pork_xa = 0, pork_xb = 0;\n" + (value ? a.result + " pork_ra = " : "") +
              callOf(i.name, !a.exitType.empty(), "pork_xa", a.arguments) + ";\n" +
              (value ? a.result + " pork_rb = " : "") + callOf(r.name, !refExit.empty(), "pork_xb", refArgs) + ";\n" +
              "__CPROVER_input(\"implementation throws\", pork_xa);\n"
              "__CPROVER_input(\"reference throws\", pork_xb);\n" + a.copies +
              "__CPROVER_assert((pork_xa && pork_xb && " + (sameType ? "1" : "0") + ") || (!pork_xa && !pork_xb" +
              a.observations + "), \"" + difference + "\");\n";
  }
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
  Query q{f.usr, setup, covered, compare, pair->bounded || spanBound.has_value(), a.alternative,
          spanBound.value_or(0), scope, i.proofDomain};
  q.rounds = roundObligations(facts, verdicts, i, r, *program, q.roundsWords, q.safety);
  if (!i.goldEntry.empty()) q.goldRounds.swap(q.rounds);
  q.startConstant = i.comparison.rounds && i.comparison.rounds->startConstant;
  q.implName = f.name;
  q.refName = facts.at(d.binding.reference).name;
  q.implExit = a.exitType;
  q.refExit = refExit;
  return q;
}

}  // namespace

std::set<std::string> silverViaFirst(const FactsMap& facts, Evidence& verdicts, IProver& prover, unsigned jobs,
                                     const std::set<std::string>& deferred) {
  struct Try {
    std::string id;
    Query q;
    std::size_t first, count;
  };
  std::vector<Try> tries;
  std::vector<std::string> programs;
  for (const auto& id : deferred) {
    const auto& f = facts.at(id);
    const auto& v = verdicts.at(id);
    if (!f.replacement || v.kind != Verdict::Kind::stone || !v.reason.empty()) continue;
    DiamondResult d;
    d.binding = *f.replacement;
    auto q = prepare(facts, verdicts, f, d, true);
    if (!q || q->rounds.empty() || q->safety.empty() || !q->startConstant) continue;
    auto rv = verdicts.find(d.binding.reference);
    if (rv == verdicts.end() || rv->second.kind != Verdict::Kind::silver || rv->second.sizeBound != 0 ||
        !rv->second.provedFor.empty())
      continue;
    // O2 and O3 (the induction, O1 is part of the forms), then S1, S2,
    // L1 and L2: each its own program, each with an answer and no failure.
    Try t{id, std::move(*q), programs.size(), 0};
    for (const auto* list : {&t.q.rounds, &t.q.safety})
      for (const auto& p : *list) programs.push_back(p);
    t.count = programs.size() - t.first;
    tries.push_back(std::move(t));
  }
  std::set<std::string> named;
  if (tries.empty()) return named;
  auto answers = runPrograms(programs, prover, jobs, {}, {});
  for (const auto& t : tries) {
    bool all = true;
    for (std::size_t k = t.first; k < t.first + t.count; ++k) all = all && answers[k] && answers[k]->empty();
    if (!all) continue;
    const auto& f = facts.at(t.id);
    const auto& c = **f.c;
    auto& v = verdicts.at(t.id);
    v.kind = Verdict::Kind::silver;
    // The assumptions of the function's translation and of what it calls,
    // without the bound of its own (unrun) proof; the reference's are
    // joined by diamond().
    v.assumptions.insert(c.assumptions.begin(), c.assumptions.end());
    for (const auto& [target, callee] : f.callees)
      if (auto cv = verdicts.find(target); cv != verdicts.end())
        v.assumptions.insert(cv->second.assumptions.begin(), cv->second.assumptions.end());
    if (c.sizeBound != 0) {
      const std::string bound = " size <= " + std::to_string(c.sizeBound);
      std::erase_if(v.assumptions, [&](const Assumption& a) { return a.text.ends_with(bound); });
    }
    const auto& ref = f.replacement->reference;
    v.silverVia = facts.at(ref).name;
    v.silverViaUsr = ref;
    named.insert(t.id);
  }
  return named;
}

void diamond(const FactsMap& facts, Evidence& verdicts, IProver& prover, unsigned jobs, bool viaEquivalent) {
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
      // DIA-8: the rounds decide for every length when O2 and O3 hold. A
      // difference the bounded comparison found stands; a refuted round is
      // a note, and the bounded comparison gives the verdict.
      bool byRounds = false;
      std::string roundsNote;
      if (stage == Stage::equality && !q.rounds.empty() &&
          !(answers[k] && !answers[k]->empty())) {
        byRounds = true;
        for (const auto& program : q.rounds) {
          auto o = prover.prove(program);
                  if (o && o->empty()) continue;
          byRounds = false;
          // Only the property of the rounds refutes them; any other
          // failure in the harness leaves them without an answer.
          if (o && o->size() == 1 && o->front().description == kDiamondRounds) {
            const auto& failure = o->front();
            roundsNote = "the rounds differ (" + q.roundsWords + ")";
            if (auto inputs = failure.modelInputs; !inputs.empty()) {
              while (inputs.ends_with('\n')) inputs.pop_back();
              roundsNote += " at\n" + inputs;
            }
          }
          break;
        }
        if (byRounds) answers[k] = std::vector<ProofFailure>{};
      }
      // A failed stage keeps whether the prover stopped at a limit, so the
      // report names the limit and not a tool error.
      if (!answers[k] && !answers[k].error().notRun) v.limitHit = hitLimit(answers[k].error());
      if (!accept(stage, answers[k], d)) {
        if (d.status == "different" && (!q.implExit.empty() || !q.refExit.empty()) && answers[k] && !answers[k]->empty())
          if (auto words = outcomes(q, answers[k]->front().modelInputs); !words.empty())
            d.detail = std::string(difference) + ": " + words + "\n" + answers[k]->front().modelInputs;
        continue;
      }
      if (byRounds) {
        v.limitHit = false;
        q.bounded = false;
        q.spanBound = 0;
      }
      if (stage != Stage::equality) next.push_back(std::move(q));
      else if (d.unreached) {
        // No difference: the unreached line keeps the verdict.
        d.status = "unknown";
        d.detail = "the implementation has a line its proof never reaches";
      } else {
        d.status = "equal";
        // For a bounded explicit POST the extra queries only support
        // a Silver note. They cannot change the comparison or Gold.
        const bool ownGold = v.gold.status == GoldResult::Status::proved;
        if (viaEquivalent && v.sizeBound && ownGold && !q.goldRounds.empty() &&
            std::ranges::all_of(q.goldRounds, [&](const std::string& program) {
              auto answer = prover.prove(program);
              return answer && answer->empty();
            }))
          silverVia(facts, verdicts, q, v, prover, true);
        // A nonempty domain and two legal scalar outputs give a
        // restricting postcondition. Choose another scalar value.
        if (q.alternative) v.gold = {GoldResult::Status::proved};
        d.proved = !q.bounded && v.provedFor.empty() && v.gold.status == GoldResult::Status::proved;
        if (!v.provedFor.empty()) d.detail = "proved for " + v.provedFor;
        if (q.bounded) d.detail = "size bound limits coverage";
        if (byRounds) d.detail = "by induction over rounds (" + q.roundsWords + ")";
        else if (!roundsNote.empty() && q.bounded) d.detail = "size bound limits coverage; " + roundsNote;
        if (q.spanBound && (!v.sizeBound || q.spanBound < v.sizeBound)) v.sizeBound = q.spanBound;
        if (byRounds && viaEquivalent) silverVia(facts, verdicts, q, v, prover, ownGold && !q.alternative);
        // DIA-8: the forms hold and the rounds were not refuted, but O2 or
        // O3 gave no answer. A round with a run-time error for some
        // accumulator (S1, S2) is one cause: then the function's own
        // bounded proof decided, and the verdict says why.
        if (!byRounds && viaEquivalent && roundsNote.empty() && !q.rounds.empty() && v.kind == Verdict::Kind::silver &&
            v.sizeBound != 0 && v.provedFor.empty())
          for (std::size_t s = 0; s < q.safety.size() / 2; ++s)
            if (auto o = prover.prove(q.safety[s]); o && !o->empty()) {
              roundsUnsafe(facts, q, v, o->front().description);
              break;
            }
      }
    }
    pending = std::move(next);
  }
  std::set<std::string> failed;
  for (auto& [id, v] : verdicts) {
    if (!v.diamond || v.diamond->status == "equal") continue;
    if (v.diamond->status == "timeout") v.diamond->detail = "timeout: " + v.diamond->detail;
    failed.insert(id);
    // A difference outweighs the unreached line: the pair is unequal.
    if (v.diamond->unreached && v.diamond->status == "different") {
      v.reason = "PORK_EQUIVALENT: " + v.diamond->detail;
      v.limitHit = false;
    }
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
