#pragma once

#include "Ports.hpp"
#include <atomic>
#include <mutex>
#include <vector>

namespace pork {
// Search only. HuntFirstProver supplies the normal prover on every miss.
// The helper returns untrusted numbers, never verdicts or program text.
class GpuHuntProver final : public IProver {
public:
  GpuHuntProver(std::string helper, IProver& cbmc) : helper_(std::move(helper)), cbmc_(cbmc) {}
  ~GpuHuntProver() override;
  ProofResult prove(const std::string& program) override;
  std::string configuration() const override { return cbmc_.configuration(); }
  static std::string restrictInputs(const std::string& program, std::string_view reply);
  // The bodies of the contract functions, for the helper only: the text of
  // pork_contracts.h and the contract files without their include lines.
  static std::string library(const std::vector<std::string>& contracts, const std::vector<std::string>& includeDirs);
  void setLibrary(std::string text) { library_ = std::move(text); }
  std::atomic<unsigned> candidates{}, misses{}, unavailable{}, unsupported{}, reused{}, nothing{};

private:
  std::string helper_, library_;
  IProver& cbmc_;
  std::mutex device_;
  bool disabled_ = false;
#ifdef __linux__
  bool startWorker();
  void stopWorker();
  std::string exchange(const std::string&);
  int socket_ = -1, pid_ = -1;
#else
  std::atomic<unsigned> serial_{};
#endif
};
} // namespace pork
