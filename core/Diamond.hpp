#pragma once

#include "ProofBatch.hpp"

namespace pork {

using Evidence = std::map<std::string, Verdict>;
using Bodies = std::vector<const CFunction*>;

std::string hintLocation(std::string text, const FunctionFacts& root, const FunctionFacts& source);
std::expected<std::string, std::string> comparisonProgram(const Bodies& parts);
void diamond(const FactsMap& facts, Evidence& verdicts, IProver& prover, unsigned jobs, bool viaEquivalent = false);
// DIA-8 (--silver-via-equivalent), before the own proofs of `deferred`
// replacements: those that get `silver (via PORK_EQUIVALENT(ref))` from the
// round comparison and the queries S0, S1, S2, L1 and L2 alone. The others
// need their own proof.
std::set<std::string> silverViaFirst(const FactsMap& facts, Evidence& verdicts, IProver& prover, unsigned jobs,
                                     const std::set<std::string>& deferred);

}  // namespace pork
