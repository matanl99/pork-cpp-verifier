#include "Analyse.hpp"

#include "Allocation.hpp"
#include "Bronze.hpp"
#include "Gold.hpp"
#include "Levels.hpp"
#include "Diamond.hpp"
#include "Receipt.hpp"
#include "Silver.hpp"
#include "Stone.hpp"

#include <algorithm>
#include <filesystem>
#include <functional>
#include <iterator>
#include <set>
#include <string_view>
#include <tuple>
#include <vector>

namespace pork {

bool underAny(const std::string& file, const std::vector<std::string>& dirs) {
  const std::filesystem::path f = std::filesystem::path(file).lexically_normal();
  return std::ranges::any_of(dirs, [&](const std::string& d) {
    const std::filesystem::path rel = f.lexically_relative(std::filesystem::path(d).lexically_normal());
    return !rel.empty() && *rel.begin() != "..";
  });
}

// Det --only jämförs med: den absoluta sökvägen om adaptern gav en.
bool underAny(const std::string& file, const std::string& path, const std::vector<std::string>& dirs) {
  return underAny(path.empty() ? file : path, dirs);
}

bool closedForStandaloneProof(const Verdict& v, const FunctionFacts& f) {
  return v.assumptions.empty() && !f.trusted && !f.isConsteval && !f.replacement && !f.declContract &&
         f.contractFor.empty() && !f.declaresPost && !f.declaresExit && !f.declaresDepends && !f.misplacedDepends &&
         f.requirements.empty() && f.callees.empty() && f.laterCallees.empty() && f.otherSites.empty() &&
         f.assumedTypes.empty() && f.ownershipContract.empty() && !f.requiresLock;
}

int analyse(IFactsSource& source, const TrustList& trust, IReport& report, IProver* prover,
            unsigned jobs, const std::vector<std::string>& only, OracleMode oracle, bool showFlow, bool warnings,
            const std::vector<std::string>& silverFunctions, std::string* reasonsJson, ReceiptOut* receipt, unsigned silverBudget,
            const SilverPortfolio& portfolio, const std::function<void(const FunctionFacts&)>& observe,
            const AdditionalProof& additional, const StandaloneProof& standalone, bool silverViaEquivalent,
            const StackOptions& stack) {
  auto facts = source.collect();
  if (!facts) {
    report.error(facts.error());
    return analysisFailed;
  }
  // SLV-100: --silver-function väljer funktioner med namnet, också instanser.
  std::set<std::string> chosenNames(silverFunctions.begin(), silverFunctions.end());
  auto chosen = [&](const FunctionFacts& f) {
    return chosenNames.contains(f.name) || chosenNames.contains(withoutTemplateArguments(f.name));
  };
  for (const std::string& n : chosenNames)
    if (std::ranges::none_of(*facts, [&](const auto& kv) {
          return kv.second.name == n || withoutTemplateArguments(kv.second.name) == n;
        })) {
      report.error("--silver-function=" + n + ": no function with that name in the analysed sources");
      return analysisFailed;
    }

  // En funktion som visas på flera ställen (#line i olika TU:er) är inom
  // --only om något visningsläge är det, och skrivs ut där. Varningarnas rader
  // hör till den TU som gav fakta: de skrivs ut med dess fil.
  std::map<std::string, std::string> notesFile;
  if (!only.empty())
    for (auto& [usr, f] : *facts) {
      if (underAny(f.file, f.path, only)) continue;
      auto in = std::ranges::find_if(f.otherSites,
                                     [&](const FunctionFacts::Site& s) { return underAny(s.file, s.path, only); });
      if (in == f.otherSites.end()) continue;
      notesFile.emplace(usr, f.file);
      std::swap(f.file, in->file);
      std::swap(f.line, in->line);
      std::swap(f.column, in->column);
      std::swap(f.path, in->path);
    }

  auto verdict = stone(*facts, trust, source.hiddenCode(), reasonsJson);
  auto inScope = [&](const FunctionFacts& f) { return only.empty() || underAny(f.file, f.path, only); };

  // BRZ-4: Silver needs the Bronze verdicts before resolving contract dependencies.
  const auto received = trust.receipts ? trust.receipts->flows() : std::map<std::string, FlowSummary>{};
  const auto flows = bronze(*facts, verdict, received, showFlow || warnings || receipt != nullptr);
  if (showFlow)
    for (const auto& [usr, s] : flows)
      if (verdict.at(usr).isStone())
        verdict.at(usr).flow = s.known ? flowLines(s) : std::vector<std::string>{"not computed: " + s.why};

  if (standalone) {
    if (prover || portfolio || additional || receipt || observe || oracle != OracleMode::off) {
      report.error("standalone proof requires an isolated analysis");
      return analysisFailed;
    }
    for (const auto& [id, f] : *facts) {
      auto& v = verdict.at(id);
      if (!inScope(f) || v.kind != Verdict::Kind::stone) continue;
      if (!chosenNames.empty() && !chosen(f)) {
        v.reason = "not proved in this run (not chosen by --silver-function)";
        continue;
      }
      if (!closedForStandaloneProof(v, f)) {
        v.reason = "cannot translate: native proof excludes dependencies and contracts";
        continue;
      }
      auto proof = standalone(f);
      if (!proof) {
        v.reason = proof.error();
        continue;
      }
      v.kind = Verdict::Kind::silver;
      v.reason.clear();
      v.proverNote = proof->proverNote;
    }
  }

  using Choice = std::function<bool(const FunctionFacts&)>;
  if (prover != nullptr) {
    std::set<std::string> required;
    auto require = [&](this auto&& self, const std::string& id) -> void {
      if (!required.insert(id).second || !facts->contains(id)) return;
      const auto& f = facts->at(id);
      if (f.replacement) self(f.replacement->reference);
      for (const auto& [target, callee] : f.callees) self(target);
    };
    const bool replacements = std::ranges::any_of(*facts, [](const auto& item) { return item.second.replacement.has_value(); });
    // Diamond must invalidate an unsuccessful replacement and its callers as
    // a unit. Independent per-root verdicts cannot perform that final step.
    if (additional && (portfolio || replacements || receipt)) {
      report.error("additional proof cannot be combined with portfolios, replacements or receipts");
      return analysisFailed;
    }
    if (portfolio && replacements)
      report.notice("PORK_EQUIVALENT requires a joint proof. Using the first configured solver for this analysis");
    if (replacements)
      for (const auto& [id, f] : *facts)
        if (inScope(f) && (chosenNames.empty() || chosen(f))) require(id);
    auto wanted = [&](const FunctionFacts& f) { return inScope(f) || required.contains(f.usr); };
    auto selected = [&](const FunctionFacts& f) { return chosen(f) || required.contains(f.usr); };
    const auto chars = trust.receipts ? trust.receipts->contractCharUnsigned() : std::map<std::string, bool>{};
    const Choice targets = chosenNames.empty() ? Choice{} : Choice(selected);
    auto proofDone = [&](const FunctionFacts& f, const ProofResult& answer) { report.proofFinished(f, answer); };
    if (portfolio && !replacements) {
      portfolio(*facts, verdict, wanted, targets, chars, proofDone);
    } else {
      auto progress = [&](std::size_t done, std::size_t total) {
        report.progress(std::string(levelTitle(LevelName::silver)) + " proofs done (a function can need several)",
                        done, total);
      };
      // DIA-8 (--silver-via-equivalent): a replacement in the loop forms
      // that nothing else calls waits: the round comparison may make it
      // Silver without its own proof, which then runs only for the rest.
      std::set<std::string> deferred;
      if (silverViaEquivalent && !additional)
        for (const auto& [id, f] : *facts) {
          if (!f.replacement || !f.c || !*f.c || !(**f.c).comparison.rounds || !(**f.c).goldEntry.empty() ||
              !wanted(f) || (targets && !targets(f)))
            continue;
          const bool called = std::ranges::any_of(*facts, [&](const auto& other) {
            return other.second.callees.contains(id) ||
                   (other.second.replacement && other.second.replacement->reference == id);
          });
          if (!called) deferred.insert(id);
        }
      auto first = [&](const FunctionFacts& f) { return !deferred.contains(f.usr) && wanted(f); };
      auto probes =
          silver(*facts, verdict, *prover, jobs, first, targets, progress, chars, silverBudget, false, nullptr, nullptr,
                 proofDone);
      if (!deferred.empty()) {
        const auto named = silverViaFirst(*facts, verdict, *prover, jobs, deferred);
        std::set<std::string> rest;
        std::ranges::set_difference(deferred, named, std::inserter(rest, rest.end()));
        if (!rest.empty()) {
          auto more = silver(*facts, verdict, *prover, jobs, wanted, targets, progress, chars, silverBudget, false,
                             nullptr, &rest, proofDone);
          std::ranges::move(more, std::back_inserter(probes));
        }
      }
      if (additional) {
        for (const auto& [id, f] : *facts) {
          auto& v = verdict.at(id);
          if (v.kind != Verdict::Kind::silver) continue;
          if (targets && !targets(f)) {
            v.kind = Verdict::Kind::stone;
            v.reason = "not proved in this run (not chosen by --silver-function)";
            v.proverNote.clear();
            v.sizeBound = 0;
            continue;
          }
          auto proof = additional(f);
          if (proof) {
            if (!v.proverNote.empty()) v.proverNote += ", ";
            v.proverNote += *proof;
          } else {
            v.kind = Verdict::Kind::stone;
            v.reason = proof.error();
            v.proverNote.clear();
            v.sizeBound = 0;
          }
        }
      } else if (!probes.empty())
        gold(std::move(probes), verdict, *prover, jobs,
           [&](std::size_t done, std::size_t total) {
             report.progress(std::string(levelTitle(LevelName::gold)) + " queries done", done, total);
           });
      if (!additional) diamond(*facts, verdict, *prover, jobs, silverViaEquivalent);
    }
    for (const auto& [id, f] : *facts) {
      auto& v = verdict.at(id);
      if (v.kind != Verdict::Kind::silver) v.provedFor.clear();
      else if (f.c && *f.c && !(*f.c)->proofDomain.empty() && v.provedFor.empty() && !v.sizeBound &&
               v.gold.status != GoldResult::Status::unknown && v.uniqueness != Verdict::Uniqueness::unknown)
        v.notes.push_back({f.line, f.column, "PORK_PROVED_FOR is not needed: proved for every allowed input"});
    }
  }

  // SLV-21: a proved verdict that rests on the contract of a trusted
  // function from a --contracts file says so (`the contract of half`), not
  // only `half` as for trust in a body: the postcondition was assumed and
  // nobody proved it. The trusted functions whose contract the proofs call
  // are read from the translations' contract names.
  if (prover != nullptr && !trust.contractFiles.empty()) {
    std::set<std::string> contracted;
    for (const auto& [usr, f] : *facts)
      for (const auto* c : {f.c ? &*f.c : nullptr, f.retryC ? f.retryC.get() : nullptr})
        if (c != nullptr && *c)
          for (const auto& [cname, name] : (*c)->contracts)
            if (trust.contractFiles.contains(cname)) contracted.insert(name);
    for (auto& [usr, v] : verdict) {
      if (v.kind != Verdict::Kind::silver) continue;
      Assumptions renamed;
      for (const Assumption& a : v.assumptions)
        if (contracted.contains(a.text) && a.claim.empty()) renamed.insert(Assumption::contractOf(a.text));
        else renamed.insert(a);
      v.assumptions = std::move(renamed);
    }
  }

  // STN-228/SLV-21: a function of a receipt with no contract there, and why.
  if (prover != nullptr && trust.receipts != nullptr)
    for (auto& [usr, v] : verdict) {
      v.reason = explainReceiptContracts(v.reason, *trust.receipts, v.contractUsrs);
      for (std::string& f : v.findings) f = explainReceiptContracts(f, *trust.receipts, v.contractUsrs);
      for (auto& f : v.findingParts) f.text = explainReceiptContracts(f.text, *trust.receipts, v.contractUsrs);
    }

  // Oraklet prövar flödet: också en funktion vars krav inte håller har ett
  // flöde att pröva (den är Stone, och dess C finns).
  if (oracle != OracleMode::off && prover != nullptr && !flows.empty()) {
    std::map<std::string, FlowSummary> tested;
    for (const auto& [usr, s] : flows)
      if (verdict.at(usr).isStone() && inScope(facts->at(usr))) tested.emplace(usr, s);
    flowOracle(*facts, verdict, tested, *prover, jobs, oracle == OracleMode::selfTest,
               [&](std::size_t done, std::size_t total) { report.progress("flow oracle programs done", done, total); });
    // Ett krav som håller är inte starkare än flödet: säg när oraklet
    // kördes men inte kunde pröva det.
    for (const auto& [usr, s] : tested) {
      Verdict& v = verdict.at(usr);
      if (v.bronze && v.bronze->empty() &&
          std::ranges::none_of(v.flowOracle, [](const std::string& o) { return o.starts_with("ok"); }))
        v.flowOracle.push_back("the flow requirements rest on a flow the oracle did not check");
    }
  }

  // SLV-250 to SLV-253, SLV-257: the stack bound of each Silver verdict in
  // scope and of the threads it starts, all computed from the verdicts
  // before SLV-256 changes any level.
  std::map<std::string, StackBound> bounds;
  std::set<std::string> stackShown;
  if (!stack.dir.empty()) {
    std::map<std::string, unsigned> rounds;
    std::vector<std::string> roots;
    for (const auto& [usr, v] : verdict) {
      if (v.kind != Verdict::Kind::silver) continue;
      // SLV-252: only the function's own proof gives a depth, not an
      // equivalence (DIA-8).
      if (v.silverVia.empty() && v.proofRounds != 0) rounds[usr] = v.proofRounds;
      if (auto f = facts->find(usr); f != facts->end() && inScope(f->second)) roots.push_back(usr);
    }
    const StackGraph* graph = source.stackGraph();
    if (graph != nullptr) {
      bounds = stackBounds(*graph, stack.frames, rounds, stack.summary, stack.target, roots, stack.dir);
      // SLV-251: a line of the user's file that names no callee is unused.
      if (!stack.summaryFile.empty())
        for (const std::string& n : unusedStackSummaryLines(*graph, stack.summary, stack.summaryFile)) report.notice(n);
    }
    for (const std::string& usr : roots) {
      stackShown.insert(usr);
      if (!bounds.contains(usr)) bounds[usr] = StackBound{std::nullopt, "no call graph", {}};
    }
    // SLV-256: a bound over the limit, or unknown, makes the verdict not
    // silver; each function by its own bound, its own failure first, then
    // its threads' in source order.
    if (stack.limit) {
      const std::string limit = std::to_string(*stack.limit);
      const std::string threadStack = std::to_string(stack.threadStack);
      for (const std::string& usr : roots) {
        StackBound& b = bounds.at(usr);
        std::vector<std::string> failures;
        if (!b.bytes) failures.push_back("no stack bound with --stack-limit " + limit + ": " + b.unknown);
        else if (*b.bytes > *stack.limit)
          failures.push_back("stack bound " + std::to_string(*b.bytes) + " bytes exceeds --stack-limit " + limit);
        for (const ThreadStack& t : b.threads) {
          if (!t.bytes) failures.push_back("thread at " + threadPlace(t) + ": no stack bound for the thread: " + t.unknown);
          else if (*t.bytes > stack.threadStack)
            failures.push_back("thread at " + threadPlace(t) + ": stack bound " + std::to_string(*t.bytes) +
                               " bytes exceeds the thread stack " + threadStack);
        }
        if (!b.threads.empty()) b.assumptions.insert("thread stacks of " + threadStack + " bytes");
        if (failures.empty()) continue;
        std::string reason;
        for (const std::string& f : failures) reason += (reason.empty() ? "" : "; ") + f;
        Verdict& v = verdict.at(usr);
        v.kind = Verdict::Kind::stone;
        v.reason = std::move(reason);
        v.gold = {};
        v.uniqueness = Verdict::Uniqueness::notRun;
        v.uniquenessWitness.clear();
        v.exitGuard = Verdict::ExitGuard::notAsked;
        v.diamond.reset();
      }
    }
  }

  // STN-270: whether a function of Stone or above allocates (before the
  // receipt, which records it).
  {
    const auto answers = allocationAnswers(*facts, trust.receipts);
    for (auto& [usr, v] : verdict)
      if (v.isStone())
        if (auto a = answers.find(usr); a != answers.end()) {
          v.allocationAnswered = true;
          v.allocation = a->second.first;
          v.allocationAssumed = a->second.assumed;
        }
  }

  // STN-228: the receipt, with the final verdicts (after Bronze and Silver).
  if (receipt != nullptr) {
    static const Receipts none;
    receipt->leftOut.clear();
    auto inLibrary = [&](const FunctionFacts& f) {
      if (!inScope(f)) return false;
      if (!receipt->symbols || !f.exported) return true;
      if (std::ranges::any_of(f.symbols, [&](const std::string& s) { return receipt->symbols->contains(s); }))
        return true;
      receipt->leftOut.push_back(f.name);
      return false;
    };
    receipt->text = writeReceipt(*facts, verdict, flows, trust.receipts != nullptr ? *trust.receipts : none,
                                 receipt->porkVersion, receipt->library, receipt->sha256, receipt->headers,
                                 inLibrary, receipt->headerBodies, receipt->top);
    receipt->viaNotExported.clear();
    auto nameOf = [&](const std::string& usr) {
      auto it = facts->find(usr);
      return it != facts->end() ? it->second.name : usr;
    };
    for (const auto& [usr, via] : receiptViaNotExported(receipt->text))
      receipt->viaNotExported.emplace_back(nameOf(usr), nameOf(via));
  }

  // The bounds after the receipt, which records neither them nor their
  // assumptions: they rest on the frames of one build (SLV-253, SLV-256).
  if (!stack.dir.empty()) {
    for (auto& [usr, v] : verdict) {
      auto f = facts->find(usr);
      if (f == facts->end() || !inScope(f->second)) continue;
      v.stackFrom = stack.dir;
      if (!stackShown.contains(usr)) continue;
      const StackBound& b = bounds.at(usr);
      v.stackBound = b.bytes;
      v.stackUnknown = b.unknown;
      v.threads = b.threads;
      v.assumptions.insert(b.assumptions.begin(), b.assumptions.end());
    }
  }

  // SLV-258, SLV-261: the heap bound of each verdict of Silver or above.
  // A function that allocates nothing (STN-270) has 0 with the answer's
  // assumptions, without a proof; the others are looked for with heap
  // queries (SLV-259, SLV-260).
  if (stack.heap) {
    for (auto& [usr, v] : verdict) {
      auto f = facts->find(usr);
      if (f == facts->end() || !inScope(f->second) || v.kind != Verdict::Kind::silver) continue;
      v.heapShown = true;
      if (v.allocationAnswered && !v.allocation) {
        v.heapBound = 0;
        for (const std::string& a : v.allocationAssumed) v.assumptions.insert(Assumption(a));
      } else if (!v.allocationAnswered) {
        v.heapUnknown = "its allocations are not known";
      }
    }
    if (prover != nullptr) {
      auto progress = [&](std::size_t done, std::size_t total) { report.progress("heap queries done", done, total); };
      heapBounds(*facts, verdict, stack.heapSummary, *prover, jobs, progress);
    }
  }

  std::vector<const FunctionFacts*> order;
  order.reserve(facts->size());
  for (const auto& [usr, f] : *facts)
    if (inScope(f)) order.push_back(&f);
  std::ranges::sort(order, {}, [](const FunctionFacts* f) {
    return std::tie(f->file, f->line, f->column, f->name);
  });

  int rc = ok;
  for (const FunctionFacts* f : order) {
    if (observe && (chosenNames.empty() || chosen(*f))) observe(*f);
    report.function(*f, verdict.at(f->usr));
  }

  // BRZ-7: satser utan verkan i varje Stone-funktion, också utan krav. En mall
  // ger samma plats en gång per instans: en gång räcker.
  if (warnings) {
    std::set<Warning> found;
    for (const FunctionFacts* f : order) {
      auto s = flows.find(f->usr);
      if (s == flows.end() || !s->second.known || !verdict.at(f->usr).isStone()) continue;
      for (const FlowNote& n : s->second.noEffect) {
        if (n.visibleOnThrow) continue;
        found.insert({notesFile.contains(f->usr) ? notesFile.at(f->usr) : f->file, n.line, n.column,
                      n.what + " has no effect"});
      }
    }
    // SLV-70: död kod som inte kan ge ett körtidsfel (en Silver-funktion).
    for (const FunctionFacts* f : order)
      for (const ReachPoint& r : verdict.at(f->usr).deadCode)
        found.insert({notesFile.contains(f->usr) ? notesFile.at(f->usr) : f->file, r.line, r.column,
                      "this statement is never reached (dead code)"});  // samma fil som raderna
    for (const FunctionFacts* f : order) found.insert(f->warnings.begin(), f->warnings.end());
    for (const Warning& w : found) report.warning(w);
  }
  {
    std::set<Warning> notes;
    for (const FunctionFacts* f : order)
      for (const LineNote& n : verdict.at(f->usr).notes)
        notes.insert({notesFile.contains(f->usr) ? notesFile.at(f->usr) : f->file, n.line, n.column, n.text});
    // STN-39: what Stone leaves to Silver in a Stone function that is not
    // Silver (a Silver verdict has proved it).
    for (const FunctionFacts* f : order)
      if (verdict.at(f->usr).kind == Verdict::Kind::stone)
        for (const LineNote& n : f->notes)
          notes.insert({notesFile.contains(f->usr) ? notesFile.at(f->usr) : f->file, n.line, n.column, n.text});
    for (const Warning& n : notes) report.note(n);
  }
  for (const std::string& w : source.trustWarnings()) report.notice(w);  // STN-4

  for (const FunctionFacts* f : order) {
    const Verdict& v = verdict.at(f->usr);
    bool notBronze = v.bronze && !v.bronze->empty();  // BRZ-6
    // STN-272: PORK_NO_ALLOC on a function that is not Stone or that
    // allocates; a trusted function's mark is believed.
    bool allocates = f->noAlloc && v.kind != Verdict::Kind::trusted && (!v.allocationAnswered || v.allocation);
    if ((f->required && !v.isStone()) || notBronze || allocates) {
      report.violation(*f, v);
      rc = requirementViolated;
    }
  }
  // Ett mallmönsters placeringsfel står redan på en instans som rapporterar
  // samma förekomst; bara instanser vars fel faktiskt skrevs ut räknas.
  std::set<std::string> reported;
  for (const FunctionFacts* f : order) {
    const Verdict& v = verdict.at(f->usr);
    if (v.bronze && !v.bronze->empty()) reported.insert(f->misplacedAt.begin(), f->misplacedAt.end());
  }
  // En förekomst en gång, bland dem som är kvar efter --only (i sortering-
  // sordning: mönstret "Tmpl::v" före instanserna "Tmpl<int>::v").
  std::set<std::string> printed;
  for (const StrayRequirement& s : source.strayRequirements())
    if ((only.empty() || underAny(s.file, s.path, only)) && !(s.inTemplate && reported.contains(s.occurrence)) &&
        printed.insert(s.occurrence).second) {
      report.strayRequirement(s);
      rc = requirementViolated;
    }
  // SLV-89: sist, funktionerna utan svar inom gränserna (ett namn en gång).
  std::vector<std::string> noAnswer;
  std::set<std::string> named;
  for (const FunctionFacts* f : order) {
    const Verdict& v = verdict.at(f->usr);
    if (v.limitHit && v.kind != Verdict::Kind::silver && named.insert(withoutTemplateArguments(f->name)).second)
      noAnswer.push_back(withoutTemplateArguments(f->name));
  }
  if (!noAnswer.empty()) report.noAnswer(noAnswer);
  return rc;
}

std::string withoutTemplateArguments(const std::string& name) {
  std::string out;
  int depth = 0;
  for (char c : name) {
    if (depth == 0 && c == '<') {
      if (std::string_view(out).ends_with("operator") || std::string_view(out).ends_with("operator<")) {
        out += c;
        continue;
      }
      depth = 1;
      continue;
    }
    if (depth > 0) {
      if (c == '<') ++depth;
      if (c == '>') --depth;
      continue;
    }
    out += c;
  }
  return out;
}

}  // namespace pork
