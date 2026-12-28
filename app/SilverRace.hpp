#pragma once

#include "Analyse.hpp"
#include "CachingProver.hpp"
#include "CbmcProver.hpp"

namespace pork {

// The last link in the common checks. Reaching it means the solver must run.
class PendingProof final : public IProver {
 public:
  explicit PendingProof(std::unique_ptr<IProver> config) : config_(std::move(config)) {}
  // Until the race starts the complete chain is available for joint
  // replacement proofs. The mode is fixed before worker threads start.
  bool racing = false;
  ProofResult prove(const std::string& p) override {
    if (!racing) return config_->prove(p);
    ProverError pending{"portfolio pending"};
    pending.notRun = true;
    return std::unexpected(pending);
  }
  std::string configuration() const override {
    return (racing ? "portfolio prechecks v1\n" : "") + config_->configuration();
  }
  unsigned timeoutSeconds() const override { return racing ? 0 : config_->timeoutSeconds(); }
  std::string noteFor(const std::string& p) const override { return racing ? "" : config_->noteFor(p); }
  std::optional<std::vector<ProgramCheck>> checks(const std::string& p) override {
    return racing ? std::nullopt : config_->checks(p);
  }
  unsigned memoryLimitMB() const override { return config_->memoryLimitMB(); }

 private:
  std::unique_ptr<IProver> config_;
};

// One attempt by a participant that proves the C++ source itself, without
// the C model. Only `proved` can decide a function. `stopped` (a time limit
// or a cancellation) allows another attempt in the next round. Everything
// else, including an unconfirmed violation, a diagnostic and a missing
// witness, is `inconclusive` and final for this function.
struct StandaloneAttempt {
  enum class Outcome { proved, stopped, inconclusive };
  Outcome outcome = Outcome::inconclusive;
  std::string detail;  // proved: the note of the verdict; otherwise one line for a person
};

struct StandaloneRacer {
  std::string name;
  // The function is inside the participant's approved domain.
  std::function<bool(const FunctionFacts&)> admits;
  // Honours the ProofBudget and the CancelScope of the calling thread.
  std::function<StandaloneAttempt(const FunctionFacts&, unsigned seconds)> attempt;
  // The participant gave the last recorded proof of the function. Only
  // the starting order follows from it.
  std::function<bool(const FunctionFacts&)> preferred;
  // Records the participant that actually decided Silver: this one's
  // name, or "cbmc:<solver>". False when it could not be saved.
  std::function<bool(const FunctionFacts&, const std::string& winner)> record;
};

struct RaceOptions {
  std::vector<std::string> solvers;
  unsigned firstSeconds, retrySeconds, bound, growth, retryGrowth, budget;
  CbmcProver::Options cbmc;
  CachingProver::Options cache;
  std::function<std::string(const FunctionFacts&, unsigned, unsigned)> observe = {};
  // Competes for Silver on functions it admits. Its proofs and its
  // preference are kept apart from the saved answers and the solver
  // preference of the CBMC participants.
  std::optional<StandaloneRacer> standalone = {};
  bool quiet = false;
};

SilverPortfolio silverRace(RaceOptions options, IProver& prechecks, PendingProof& gate);

}  // namespace pork
