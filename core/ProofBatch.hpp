#pragma once

#include "Ports.hpp"

#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace pork {

using ProofProgress = std::function<void(std::size_t done, std::size_t total)>;

// Up to jobs workers, with answers in input order. For an unselected
// program, return a cached answer or notRun without starting the prover.
std::vector<ProofResult> runPrograms(const std::vector<std::string>& programs, IProver& prover, unsigned jobs,
                                     const std::vector<bool>& selected, const ProofProgress& progress);

}  // namespace pork
