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

struct RaceOptions {
  std::vector<std::string> solvers;
  unsigned firstSeconds, retrySeconds, bound, growth, retryGrowth, budget;
  CbmcProver::Options cbmc;
  CachingProver::Options cache;
};

SilverPortfolio silverRace(RaceOptions options, IProver& prechecks, PendingProof& gate);

}  // namespace pork
