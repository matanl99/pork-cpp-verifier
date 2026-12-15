#include "HuntFirstProver.hpp"

#include <algorithm>

namespace pork {

ProofResult HuntFirstProver::prove(const std::string& program) {
  if (!isProofProgram(program)) return rest_.prove(program);
  ++programs_;
  ProofResult h = hunt_.prove(program);
  if (h) {
    // A finding of the model is no answer: the pass cuts executions off,
    // so an error past the model's limit is not looked for (SLV-104).
    std::erase_if(*h, [](const ProofFailure& f) { return modelFinding(f.description); });
    if (!h->empty()) {
      ++found_;
      std::lock_guard lock(mutex_);
      answered_.insert(program);
      return h;
    }
  }
  {
    std::lock_guard lock(mutex_);
    answered_.erase(program);
  }
  return rest_.prove(program);
}

std::string HuntFirstProver::noteFor(const std::string& program) const {
  {
    std::lock_guard lock(mutex_);
    if (answered_.contains(program)) return hunt_.noteFor(program);
  }
  return rest_.noteFor(program);
}

}  // namespace pork
