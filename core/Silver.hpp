#pragma once

#include "Facts.hpp"
#include "Flow.hpp"
#include "HeapSummary.hpp"
#include "Ports.hpp"
#include "ProofBatch.hpp"

#include <functional>
#include <map>
#include <string>
#include <vector>

namespace pork {

// Silver: frånvaro av körtidsfel. För varje Stone-funktion sätts ett C-program
// ihop av dess översättning och översättningarna av allt den anropar
// (transitivt; betrodda anrop går till kontrakt), och bevisaren prövar det.
// Bevisat => kind = silver. Annars förblir den stone med orsaken i `reason`.
// Upp till `jobs` program prövas samtidigt; resultatet beror inte på jobs.
// A function's first safety proof has its answer (silver(), `proofDone`).
using ProofFinished = std::function<void(const FunctionFacts& root, const ProofResult& answer)>;

// Med `wanted` prövas bara de funktioner den godtar (anropade funktioner följer
// ändå med i beviset); övriga förblir stone utan orsak (ej prövade).
// SLV-100: med `chosen` (--silver-function) körs bevisaren bara för de valda
// funktionerna och det deras bevis bygger på (eftervillkor, implementationer);
// övriga får ett sparat svar (IProver::saved) eller "not proved in this run".
// `roots` (DIA-8, a second pass): only these functions start a proof.
// `proofDone` (--verdicts-out): each function's first safety proof, as it
// finishes, from the worker that ran it; not its verdict.
// Returns the requested contract probes of the final Silver functions.
std::vector<ContractProbe> silver(
    const FactsMap& facts, std::map<std::string, Verdict>& verdicts, IProver& prover,
    unsigned jobs = 1, const std::function<bool(const FunctionFacts&)>& wanted = {},
    const std::function<bool(const FunctionFacts&)>& chosen = {},
    const std::function<void(std::size_t done, std::size_t total)>& progress = {},
    const std::map<std::string, bool>& receiptCharUnsigned = {}, unsigned budgetSeconds = 0,
    bool safetyFirst = false, std::set<std::string>* attempted = nullptr,
    const std::set<std::string>* roots = nullptr, const ProofFinished& proofDone = {});

// SLV-150: the items of an `unchecked:` line from the checks of a proof
// program, those of the C function `function` (the one proved, named `name`
// in C++, whose own precondition is left out): one per kind, with its
// lines, in the order of their first line (`index (line 4)`, `overflow
// (lines 5, 9)`, `precondition of 'std::span::operator[]' (line 4)`).
std::vector<std::string> uncheckedItems(const std::vector<ProgramCheck>& checks, const std::string& function,
                                        const std::string& name);

// --flow-oracle (docs/bronze.md, steg 3): försöker motbevisa det härledda
// flödet för Silver-funktioner. För varje del av en utdata körs funktionen två
// gånger i samma C-program, med lika värden i det flödet säger att delen beror
// på och godtyckliga värden i resten; bevisaren visar att delen blir lika.
// Ett motexempel är ett hål i --flow. Resultaten hamnar i Verdict::flowOracle.
// selfTest: varje utdata tappar ett beroende innan provet (då ska hål synas).
void flowOracle(const FactsMap& facts, std::map<std::string, Verdict>& verdicts,
                const std::map<std::string, FlowSummary>& flows, IProver& prover, unsigned jobs, bool selfTest = false,
                const std::function<void(std::size_t done, std::size_t total)>& progress = {});

// SLV-258 to SLV-260 (--heap): the heap bound of each verdict that shows a
// heap line and has neither a bound nor a reason yet (heapShown, after
// STN-270 gave its answers). Each such function is translated with the
// counters of SLV-259 (CFunction::heapEntry), and heap queries look for
// the bound; otherwise heapUnknown says why there is none.
void heapBounds(const FactsMap& facts, std::map<std::string, Verdict>& verdicts, const HeapSummary& summary,
                IProver& prover, unsigned jobs,
                const std::function<void(std::size_t done, std::size_t total)>& progress = {});

}  // namespace pork
