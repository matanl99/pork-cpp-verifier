#include "CppProbeRunner.hpp"

#include "CppQuery.hpp"

namespace pork {

// The text of the experimental lines and of the additional proof, from the
// typed answer. `witnessed` is true for a proved question only.
std::string runCppProbe(const std::string& code, const std::vector<std::string>& flags,
                        unsigned unwind, unsigned seconds, unsigned memory, bool* witnessed, unsigned paths, unsigned vectorBound) {
  using namespace esbmc_cpp;
  if (witnessed) *witnessed = false;
  if (!paths || paths > 8) return "invalid return count";
  Query query;
  query.program = code;
  query.flags = flags;
  query.unwind = unwind;
  if (witnessed) {
    query.returns = paths;
    if (paths > 1) query.pathVariable = "path";
    query.witnessBound = vectorBound;
  }
  Options options;
  options.timeoutSeconds = seconds;
  options.memoryLimitMB = memory;
  const Result result = ask(query, options);
  const std::string path = witnessed && result.decidedBy == QueryKind::returnWitness
                               ? " (return " + std::to_string(result.decidedIndex) + ")"
                               : "";
  switch (result.status) {
    case Status::proved:
      if (witnessed) *witnessed = true;
      return "bounded pass";
    case Status::suspectedFinding: {
      std::string out = "unconfirmed counterexample";
      if (!result.findings.empty()) {
        const Property& f = result.findings.front();
        out += " " + f.file + ":" + std::to_string(f.line) + " " + f.function + ": " + f.description;
      }
      return out + path;
    }
    case Status::modelLimit:
      if (!result.findings.empty()) return "unwind limit" + path;
      return "model limit (" + result.detail + ")" + path;
    case Status::missingWitness: return "inconclusive (no observed return)" + path;
    case Status::interrupted: return result.detail + path;
    case Status::toolError:
      if (result.answers.empty()) return "esbmc unavailable";
      return "inconclusive (" + result.detail + ")" + path;
  }
  return "inconclusive";
}

}  // namespace pork
