#pragma once

#include "Levels.hpp"
#include "Ports.hpp"

#include <algorithm>
#include <chrono>
#include <mutex>

namespace pork {

// One clock per Silver root. Overlapping workers use the same deadline.
// Pause when no worker is proving this function (including between batches).
class ProofBudget {
  using Clock = std::chrono::steady_clock;
  const unsigned seconds_;
  Clock::duration remaining_;
  Clock::time_point deadline_;
  std::mutex mutex_;
  unsigned active_ = 0;
  static inline thread_local ProofBudget* current_ = nullptr;

 public:
  explicit ProofBudget(unsigned seconds) : seconds_(seconds), remaining_(std::chrono::seconds(seconds)) {}

  class Scope {
    ProofBudget* previous_ = current_;

   public:
    explicit Scope(ProofBudget* budget) {
      current_ = budget;
      if (!budget) return;
      std::lock_guard lock(budget->mutex_);
      if (budget->active_++ == 0) budget->deadline_ = Clock::now() + budget->remaining_;
    }
    Scope(const Scope&) = delete;
    Scope& operator=(const Scope&) = delete;
    ~Scope() {
      auto* budget = current_;
      current_ = previous_;
      if (!budget) return;
      std::lock_guard lock(budget->mutex_);
      if (--budget->active_ == 0)
        budget->remaining_ = std::max(Clock::duration::zero(), budget->deadline_ - Clock::now());
    }
  };

  static ProofBudget* current() { return current_; }
  // The deadline is immutable while a scope is active.
  static bool expired() { return current_ && Clock::now() >= current_->deadline_; }
  // The start of the message of an exhausted budget, which the report reads.
  static std::string exhaustedText() {
    return std::string(levelTitle(LevelName::silver)) + " function budget exhausted after ";
  }
  static ProverError exhausted() {
    ProverError e{exhaustedText() + std::to_string(current_->seconds_) +
                  " s (raise --silver-budget)", true};
    e.budgetSeconds = current_->seconds_;
    return e;
  }
};

}  // namespace pork
