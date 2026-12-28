#pragma once

#include "ProofBatch.hpp"

namespace pork {

using Evidence = std::map<std::string, Verdict>;
using Bodies = std::vector<const CFunction*>;

std::string hintLocation(std::string text, const FunctionFacts& root, const FunctionFacts& source);
std::expected<std::string, std::string> comparisonProgram(const Bodies& parts);
void diamond(const FactsMap& facts, Evidence& verdicts, IProver& prover, unsigned jobs, bool viaEquivalent = false);

}  // namespace pork
