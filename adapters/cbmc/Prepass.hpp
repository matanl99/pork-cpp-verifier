#pragma once

#include "Ports.hpp"

#include <atomic>
#include <mutex>
#include <set>
#include <string>

namespace pork {

// A probe restricts inputs only. Never return its answer, even on failure.
// Reachability, domain witnesses, and retries still belong to ProofBatch.
class Prepass : public IProver {
 public:
  Prepass(std::string mode, IProver* probe, IProver& rest)
      : mode_(std::move(mode)), probe_(probe), rest_(rest) {}
  ProofResult prove(const std::string& program) override;
  std::string configuration() const override {
    return "prepass-v4 " + mode_ + "\n" + (probe_ ? probe_->configuration() : "") + "\n" + rest_.configuration();
  }
  unsigned timeoutSeconds() const override { return rest_.timeoutSeconds(); }
  unsigned conflictLimit() const override { return rest_.conflictLimit(); }
  unsigned memoryLimitMB() const override { return rest_.memoryLimitMB(); }
  std::optional<ProofResult> saved(const std::string& p) override { return rest_.saved(p); }
  std::string noteFor(const std::string& p) const override { return rest_.noteFor(p); }
  // A program the interval pass proved has no unrolled depth.
  unsigned proofRounds(const std::string& p) const override {
    std::lock_guard lock(intervalMutex_);
    return byIntervals_.contains(p) ? 0 : rest_.proofRounds(p);
  }
  std::optional<std::vector<ProgramCheck>> checks(const std::string& p) override { return rest_.checks(p); }

  std::atomic<unsigned> confirmed{}, proved{}, forwarded{}, probes{};

 private:
  std::string mode_;
  IProver* probe_;
  IProver& rest_;
  mutable std::mutex intervalMutex_;
  std::set<std::string> byIntervals_;  // programs the interval pass proved
};
}  // namespace pork
