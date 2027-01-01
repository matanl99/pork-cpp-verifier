#pragma once

#include "Ports.hpp"
#include "HeapSummary.hpp"

#include <string>
#include <functional>
#include <vector>

namespace pork {

using SilverSelection = std::function<bool(const FunctionFacts&)>;
// The last argument is called once per function the portfolio decides,
// with its answer, as a proof event (IReport::proofFinished).
using SilverPortfolio = std::function<void(const FactsMap&, std::map<std::string, Verdict>&,
                                           const SilverSelection&, const SilverSelection&,
                                           const std::map<std::string, bool>&,
                                           const std::function<void(const FunctionFacts&, const ProofResult&)>&)>;
// Optional second proof. It can only restrict an existing Silver verdict.
using AdditionalProof = std::function<std::expected<std::string, std::string>(const FunctionFacts&)>;
// Only a complete independent proof of a closed function may promote Stone.
struct StandaloneEvidence {
  std::string proverNote;
};
using StandaloneProof = std::function<std::expected<StandaloneEvidence, std::string>(const FunctionFacts&)>;
// A function that neither depends on nor promises anything outside its own
// body: no assumptions, contracts, callees or trusted parts. Only such a
// function may get Silver from a standalone proof, in any mode.
bool closedForStandaloneProof(const Verdict& verdict, const FunctionFacts& f);
struct ReceiptOut;  // Receipt.hpp

// Exit-koder, som grep/diff: 0 = inga fynd, 1 = fynd, 2 = verktyget kunde inte köra.
enum ExitCode : int {
  ok = 0,
  requirementViolated = 1,  // minst en funktion märkt pork::stone blev inte Stone
  analysisFailed = 2,       // t.ex. kompileringsfel; felet går till report.error
};

// Användningsfallet: hämta fakta, klassa, pröva Stone-funktioner för Silver
// (om en bevisare ges), rapportera i deterministisk ordning och sist
// rapportera brutna pork::stone-krav.
//
// `only`: kataloger (absoluta). Om den inte är tom rapporteras, prövas för
// Silver och kontrolleras (pork::stone) bara funktioner i filer under någon av
// dem. Klassningen sker ändå över alla funktioner: Stone beror på anropade
// funktioner, även i headers utanför.
// --flow-oracle (testorakel för --flow, kräver en bevisare).
enum class OracleMode { off, on, selfTest };

// SLV-250 to SLV-253 (--stack-usage): the frames of one build, the stack
// summary data and the target. An empty dir is off.
struct StackOptions {
  std::string dir;
  StackFrames frames;
  StackSummary summary;
  std::string summaryFile{};  // --stack-summary, whose unused lines are noticed
  StackTarget target;
  std::optional<std::uint64_t> limit{};             // SLV-256: --stack-limit
  std::uint64_t threadStack = 8 * 1024 * 1024;     // SLV-257: --thread-stack
  bool heap = false;                               // SLV-258 to SLV-261: --heap
  HeapSummary heapSummary{};                       // SLV-259: summaries/heap.txt
};

// `silverFunctions` (--silver-function, SLV-100): bevisaren körs bara för
// funktionerna med de namnen (kvalificerat namn som i rapporten; alla
// överlagringar och mallinstanser). Ett namn som ingen funktion har är ett fel.
int analyse(IFactsSource& source, const TrustList& trust, IReport& report,
            IProver* prover = nullptr, unsigned jobs = 1, const std::vector<std::string>& only = {},
            OracleMode oracle = OracleMode::off, bool showFlow = false, bool warnings = true,
            const std::vector<std::string>& silverFunctions = {}, std::string* reasonsJson = nullptr,
            ReceiptOut* receipt = nullptr, unsigned silverBudget = 0,
            const SilverPortfolio& portfolio = {},
            const std::function<void(const FunctionFacts&)>& observe = {},
            const AdditionalProof& additional = {},
            const StandaloneProof& standalone = {}, bool silverViaEquivalent = false,
            const StackOptions& stack = {});

// Namnet utan mallargument: "Box<int>::get" -> "Box::get". Operatorerna <,
// <<, <= och <=> står kvar.
std::string withoutTemplateArguments(const std::string& name);

// Ligger `file` under någon av katalogerna (lexikalt, efter normalisering)?
bool underAny(const std::string& file, const std::vector<std::string>& dirs);

}  // namespace pork
