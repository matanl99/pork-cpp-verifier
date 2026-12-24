#pragma once

#include "Analyse.hpp"
#include "CachingProver.hpp"
#include "CbmcProver.hpp"

namespace pork {

// The last link in the common checks. Reaching it means the solver must run.
class PendingProof final : public IProver {
 public:
  explicit PendingProof(std::unique_ptr<IProver> config) : config_(std::move(config)) {}
  ProofResult prove(const std::string&) override {
    ProverError pending{"portfolio pending"};
    pending.notRun = true;
    return std::unexpected(pending);
  }
  std::string configuration() const override { return "portfolio prechecks v1\n" + config_->configuration(); }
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

SilverPortfolio silverRace(RaceOptions options, IProver& prechecks);

}  // namespace pork
