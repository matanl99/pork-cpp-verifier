#include "ProofBatch.hpp"

#include <algorithm>
#include <atomic>
#include <thread>

namespace pork {

void describeBoundRetry(ProofResult& answer, const std::string& domain) {
  if (answer || answer.error().notRun) return;
  auto& error = answer.error();
  auto& message = error.message;
  // A portfolio can repeat the advice once per solver.
  constexpr std::string_view advice = " (raise --silver-timeout)";
  for (auto at = message.find(advice); at != std::string::npos; at = message.find(advice, at))
    message.erase(at, advice.size());
  message += " within PORK_PROVED_FOR(" + domain + ")";
  if (hitLimit(error)) message += ". Consider a narrower bound if it still covers the inputs you need";
}

std::vector<ProofResult> runPrograms(const std::vector<std::string>& programs, IProver& prover, unsigned jobs,
                                     const std::vector<bool>& run, const ProofProgress& progress,
                                     const std::vector<ProofBudget*>& budgets, const ProofDone& finished) {
  std::vector<ProofResult> results(programs.size());
  std::atomic<std::size_t> next{0};
  std::atomic<std::size_t> done{0};
  const std::size_t total = run.empty() ? programs.size() : static_cast<std::size_t>(std::ranges::count(run, true));
  auto worker = [&] {
    for (std::size_t i = next++; i < programs.size(); i = next++) {
      if (run.empty() || run[i]) {
        {
          ProofBudget::Scope scope(budgets.empty() ? nullptr : budgets.at(i));
          if (ProofBudget::expired()) results[i] = std::unexpected(ProofBudget::exhausted());
          else results[i] = prover.prove(programs[i]);
        }
        if (finished) finished(i, results[i]);
        if (progress) progress(++done, total);
        continue;
      }
      ProverError none{"not proved in this run"};
      none.notRun = true;
      results[i] = prover.saved(programs[i]).value_or(std::unexpected(none));
    }
  };
  std::size_t n = std::min<std::size_t>(std::max(jobs, 1u), programs.size());
  {
    // Egen scope: trådarna är inväntade innan results flyttas ut. Vid return
    // initieras returvärdet (en flytt, om den inte elideras) innan lokala
    // variabler förstörs, så jthread i samma scope väntade in för sent.
    std::vector<std::jthread> threads;
    for (std::size_t t = 1; t < n; ++t) threads.emplace_back(worker);
    worker();
  }
  return results;
}

}  // namespace pork
