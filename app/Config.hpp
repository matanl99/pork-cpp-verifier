#pragma once

#include <expected>
#include <optional>
#include <string>

namespace pork {

// Missing values leave CLI defaults and automatic tool detection intact.
struct AnalysisConfig {
  std::optional<std::string> level;
  std::optional<unsigned> jobs;
  struct Output {
    std::optional<bool> aiOutput;
    std::optional<std::string> progress, color, hints, silverFindings, summary, assumptions;
  } output;
  struct Silver {
    std::optional<std::string> prover, effort;
    std::optional<unsigned> jobs, memory, timeout, budget, hunt;
    std::optional<bool> eva, fuzzReach, strict, counterexample;
  } silver;
};

// An explicit path replaces both implicitly discovered files.
std::expected<AnalysisConfig, std::string> loadConfig(const std::optional<std::string>& path);

}  // namespace pork
