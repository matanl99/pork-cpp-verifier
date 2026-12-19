#include "Analyse.hpp"

#include "Classify.hpp"
#include "Reasons.hpp"
#include "Receipt.hpp"
#include "Silver.hpp"

#include <algorithm>
#include <filesystem>
#include <functional>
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

int analyse(IFactsSource& source, const TrustList& trust, IReport& report, IProver* prover,
            unsigned jobs, const std::vector<std::string>& only, OracleMode oracle, bool showFlow, bool warnings,
            const std::vector<std::string>& silverFunctions, std::string* reasonsJson, ReceiptOut* receipt) {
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

  propagateCStringParams(*facts);
  auto verdict = classify(*facts, trust, source.hiddenCode());
  // --reasons-out: every reason, from the Stone verdicts (docs/reasons.md).
  if (reasonsJson != nullptr) *reasonsJson = pork::reasonsJson(*facts, verdict, trust, source.hiddenCode());
  auto inScope = [&](const FunctionFacts& f) { return only.empty() || underAny(f.file, f.path, only); };

  // --flow: flödet för Stone-funktioner (docs/bronze.md, steg 1). Bara Stone:
  // analysen bygger på att det inte finns dolda alias (G3) eller globaler.
  // Bronze (spec/3_bronze.txt): flödeskraven mot det härledda flödet. Bara
  // när någon funktion har krav, eller med --flow. Bronze avgörs före Silver
  // (BRZ-4): Silver sänker en funktion vars krav inte håller före sin
  // fixpunkt, så att anropare som bygger på dess eftervillkor också faller.
  std::map<std::string, FlowGraph> graphs;
  bool requirements = false;
  for (const auto& [usr, f] : *facts) {
    requirements = requirements || f.declaresDepends;
    if (f.flow) graphs.emplace(usr, *f.flow);
  }
  std::map<std::string, FlowSummary> flows;
  // STN-228: the flows of the library functions the receipts name.
  const std::map<std::string, FlowSummary> received =
      trust.receipts != nullptr ? trust.receipts->flows() : std::map<std::string, FlowSummary>{};
  if (!graphs.empty() && (showFlow || requirements || warnings || receipt != nullptr)) {
    flows = computeFlows(graphs, received);
    findNoEffect(graphs, flows, received);
  }
  if (showFlow)
    for (const auto& [usr, s] : flows)
      if (verdict.at(usr).isStone())
        verdict.at(usr).flow = s.known ? flowLines(s) : std::vector<std::string>{"not computed: " + s.why};
  for (const auto& [usr, f] : *facts) {
    Verdict& v = verdict.at(usr);
    if (!f.declaresDepends) continue;
    // BRZ-6: ett krav i en funktion som inte är Stone (också ett felplacerat
    // krav) eller vars kropp är betrodd håller inte.
    if (v.kind == Verdict::Kind::trusted) {
      v.bronze = "the body is trusted, not analysed";
      continue;
    }
    // Ett krav utanför inledningen (konstruktorinitierare, sizeof, lambda,
    // efter en vanlig sats) läses inte av flödet: det håller inte.
    if (f.misplacedDepends) {
      v.bronze = "PORK_DEPENDS must come before all other statements";
      continue;
    }
    if (!v.isStone()) {
      v.bronze = "the function is not Stone";
      continue;
    }
    auto s = flows.find(usr);
    auto g = graphs.find(usr);
    if (s == flows.end() || g == graphs.end() || g->second.requirements.empty()) {
      v.bronze = "PORK_DEPENDS was not read";  // ska inte hända: konservativt
      continue;
    }
    v.bronze = "";
    for (const FlowRequirement& r : g->second.requirements)
      if (std::string why = checkRequirement(s->second, r); !why.empty()) {
        v.bronze = why;
        break;
      }
    // BRZ-7: en sats eller ett villkor utan verkan.
    if (v.bronze->empty() && !s->second.noEffect.empty()) {
      const std::vector<FlowNote>& n = s->second.noEffect;
      v.bronze = describe(n.front()) + " has no effect" + (n.size() > 1 ? " (+" + std::to_string(n.size() - 1) + " more)" : "");
    }
  }

  using Choice = std::function<bool(const FunctionFacts&)>;
  if (prover != nullptr)
    silver(*facts, verdict, *prover, jobs, inScope, chosenNames.empty() ? Choice{} : Choice(chosen),
           [&](std::size_t done, std::size_t total) { report.progress("Silver proofs done (a function can need several)", done, total); },
           trust.receipts != nullptr ? trust.receipts->contractCharUnsigned() : std::map<std::string, bool>{});

  // STN-228/SLV-21: a function of a receipt with no contract there, and why.
  if (prover != nullptr && trust.receipts != nullptr)
    for (auto& [usr, v] : verdict) {
      v.reason = explainReceiptContracts(v.reason, *trust.receipts, v.contractUsrs);
      for (std::string& f : v.findings) f = explainReceiptContracts(f, *trust.receipts, v.contractUsrs);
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

  // STN-228: the receipt, with the final verdicts (after Bronze and Silver).
  if (receipt != nullptr) {
    static const Receipts none;
    receipt->text = writeReceipt(*facts, verdict, flows, trust.receipts != nullptr ? *trust.receipts : none,
                                 receipt->porkVersion, receipt->library, receipt->sha256, receipt->headers,
                                 inScope);
  }

  std::vector<const FunctionFacts*> order;
  order.reserve(facts->size());
  for (const auto& [usr, f] : *facts)
    if (inScope(f)) order.push_back(&f);
  std::ranges::sort(order, {}, [](const FunctionFacts* f) {
    return std::tie(f->file, f->line, f->column, f->name);
  });

  for (const FunctionFacts* f : order) report.function(*f, verdict.at(f->usr));

  // BRZ-7: satser utan verkan i varje Stone-funktion, också utan krav. En mall
  // ger samma plats en gång per instans: en gång räcker.
  if (warnings) {
    std::set<Warning> found;
    for (const FunctionFacts* f : order) {
      auto s = flows.find(f->usr);
      if (s == flows.end() || !s->second.known || !verdict.at(f->usr).isStone()) continue;
      for (const FlowNote& n : s->second.noEffect)
        found.insert({notesFile.contains(f->usr) ? notesFile.at(f->usr) : f->file, n.line, n.column,
                      n.what + " has no effect"});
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
    for (const Warning& n : notes) report.note(n);
  }
  for (const std::string& w : source.trustWarnings()) report.notice(w);  // STN-4

  int rc = ok;
  for (const FunctionFacts* f : order) {
    const Verdict& v = verdict.at(f->usr);
    bool notBronze = v.bronze && !v.bronze->empty();  // BRZ-6
    if ((f->required && !v.isStone()) || notBronze) {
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
