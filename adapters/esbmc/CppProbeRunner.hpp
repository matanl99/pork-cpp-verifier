#pragma once
#include <string>
#include <vector>

namespace pork {
// Diagnostic only. A native run has no ProofResult or cache key.
std::string runCppProbe(const std::string& code, const std::vector<std::string>& flags,
                        unsigned unwind, unsigned seconds, unsigned memory, bool* witnessed = nullptr, unsigned paths = 1, unsigned vectorBound = 0);
}
