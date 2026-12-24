#pragma once

#include "CppQuery.hpp"

#include <atomic>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

// Saved standalone C++ proofs, and the preference for the participant that
// gave the last one. Both live in a directory tree of their own below the
// Silver cache directory:
//
//   <dir>/standalone-cpp/proofs/<2 hex>/<key>.proof
//   <dir>/standalone-cpp/winners/<key>.txt
//
// Nothing else is read as a standalone proof: not the saved answers of the
// ordinary prover, of the observer, of the C model or of an additional
// proof. Those are keyed and stored elsewhere and have another format.
//
// Only a complete proof is saved: a Result with status proved, for this
// question, from this tool, with every run of the question in it. Findings,
// limits, tool errors and interruptions are never saved, so a saved entry
// can only ever say "proved".
namespace pork::esbmc_cpp {

// What a proof depends on besides the question itself. The caller that
// builds the question owns these.
struct ProofContext {
  // The accepted fragment and its version: which programs may be asked.
  std::string domain;
  // The version of the generator that wrote Query::program.
  std::string modelVersion;
  // The target the function is compiled for (a triple).
  std::string target;
  // Build choices that decide what the function means: language mode,
  // overflow semantics and the like. Order matters.
  std::vector<std::string> buildChoices;
};

// The tool a proof came from. A wrapper script is identified as itself.
struct ToolIdentity {
  std::string path;     // resolved executable
  std::string version;  // its own answer to --version, first line
  std::uint64_t size = 0;
  std::int64_t modified = 0;  // nanoseconds

  bool operator==(const ToolIdentity&) const = default;
};
// Nothing when the tool is missing, cannot be run or does not state a
// version: such a tool is never served from the cache.
std::optional<ToolIdentity> identify(const std::string& esbmc);

// The complete description of one proof question. `text` holds, with
// lengths, every field of the context and the question, the solver, the
// tool, and for every run of the question the exact unit and arguments the
// adapter gives the tool. The time and memory limits are left out: a
// proof holds whatever the limits were.
struct Subject {
  std::string text;
  std::string key;       // SHA-256 of text, 64 hex digits
  std::string identity;  // Query::identity()
  std::string toolVersion;
  unsigned runs = 0;     // safety and witnesses
};
// Nothing when the question cannot be prepared (a flag outside the allowed
// ones, a return count out of range).
std::optional<Subject> describe(const Query& query, const Options& options, const ProofContext& context,
                                const ToolIdentity& tool);

class ProofCache {
 public:
  struct Options {
    std::string dir;  // the Silver cache directory
    // Read nothing and prove again. A complete proof is still saved.
    bool proveAgain = false;
  };

  explicit ProofCache(Options options) : options_(std::move(options)) {}

  // True when a complete proof of exactly this subject is saved. A file
  // that is cut off, belongs to another subject or has another format is
  // no proof.
  bool find(const Subject& subject);
  // Saves the proof. Refuses a result that is not a complete proof of this
  // subject. False also when the file could not be written; the result is
  // right all the same.
  bool save(const Subject& subject, const Result& result);

  // A question that had to be put to the tool.
  void countMiss() { ++misses_; }

  unsigned hits() const { return hits_; }
  unsigned misses() const { return misses_; }
  unsigned stored() const { return stored_; }
  const std::string& dir() const { return options_.dir; }
  bool proveAgain() const { return options_.proveAgain; }

  // Where the proof of a subject is kept. For tests.
  std::string pathOf(const Subject& subject) const;

 private:
  Options options_;
  std::atomic<unsigned> hits_ = 0;
  std::atomic<unsigned> misses_ = 0;
  std::atomic<unsigned> stored_ = 0;
};

struct CachedResult {
  Result result;
  bool fromCache = false;
};
// ask() with the cache: a saved complete proof answers without a run of
// the tool; anything else is asked, and saved when it is a complete proof.
// The tool has to be present either way, since it is part of the key.
CachedResult ask(const Query& query, const Options& options, const ProofContext& context, ProofCache& cache);

// Which participant gave the last proof of a function. It decides who is
// tried first in the next run. It is never a proof: reading it yields
// only the name of a participant the caller configured itself.
class WinnerPreference {
 public:
  // `file` and `function` name the function (source path and its unique
  // symbol name).
  WinnerPreference(const ProofCache::Options& options, const std::string& file, const std::string& function);

  // One of `participants`, or nothing: no file, another format, a name
  // that is not configured, or a run that reads nothing.
  std::optional<std::string> read(const std::vector<std::string>& participants) const;
  // Names are lower-case letters, digits, '-', '.' and ':'.
  bool save(const std::string& participant) const;

  const std::string& path() const { return path_; }

 private:
  bool proveAgain_;
  std::string path_;
};

}  // namespace pork::esbmc_cpp
