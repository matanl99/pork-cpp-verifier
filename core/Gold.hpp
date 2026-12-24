#pragma once

#include "ProofBatch.hpp"

namespace pork {

// Only adds evidence to Silver verdicts. The contract is already proved.
void gold(std::vector<ContractProbe> probes, std::map<std::string, Verdict>& verdicts, IProver& prover,
          unsigned jobs = 1, const ProofProgress& progress = {});

// A counterexample is evidence only for the dedicated assertion in the
// contract query. Every other failure makes the result inconclusive.
GoldResult checkGold(const ProofResult& result);

}  // namespace pork
