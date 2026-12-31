#pragma once

#include "Ports.hpp"
#include "ProofBudget.hpp"

#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace pork {

// Silver supplies the input model after resolving contract dependencies.
// No program means the contract depends on a helper available only as a stub.
struct ContractProbe {
  std::string usr;
  std::optional<std::string> program;
  bool selected;
  std::optional<std::string> uniqueness{};
  std::string proofDomain{};
  unsigned line = 0, column = 0;
  // GLD-8: the exit guard question, and a [[noreturn]] declared exit.
  std::optional<std::string> exitGuard{};
  bool noNormalExit = false;
};

// Only decorate actual restricted attempts, never the unrestricted query
// or the separate check for a legal input.
void describeBoundRetry(ProofResult& answer, const std::string& domain);

using ProofProgress = std::function<void(std::size_t done, std::size_t total)>;
// A program the prover ran has its answer: the program's index and the
// answer, from the worker that ran it, so several threads may call it.
using ProofDone = std::function<void(std::size_t index, const ProofResult& answer)>;

// Up to jobs workers, with answers in input order. For an unselected
// program, return a cached answer or notRun without starting the prover.
std::vector<ProofResult> runPrograms(const std::vector<std::string>& programs, IProver& prover, unsigned jobs,
                                     const std::vector<bool>& selected, const ProofProgress& progress,
                                     const std::vector<ProofBudget*>& budgets = {}, const ProofDone& finished = {});

}  // namespace pork
