#pragma once

#include "Ports.hpp"

#include <atomic>
#include <optional>
#include <string>
#include <vector>

namespace pork {

// SLV-170: every proof program is compiled by a C compiler before it is
// proved (`cc -std=gnu11 -fsyntax-only`, with contracts/pork_fuzz.h for the
// CBMC built-ins). cbmc accepts C whose types do not match, such as a
// `T **` passed for a `T *`, with only a warning, and proves the program it
// makes of it: an error in pork's translation would then be a proof of
// something else. Recent compilers reject such C (incompatible pointer
// types, int-conversion, implicit declarations), so a program that does not
// compile is an error in pork, not in the program checked: the answer is a
// ProverError with the compiler's first error, and `other` is not asked.
// The answer is not saved in the cache (an error of the run, not of the
// program). A check that ends for lack of memory (an out-of-memory line and
// no compiler error, or the compiler killed by a signal) is not an error in
// the translation: its ProverError says that memory ran out.
class CompileCheckProver : public IProver {
 public:
  struct Options {
    std::string cc = "cc";
    std::string header;                    // contracts/pork_fuzz.h
    std::vector<std::string> includeDirs;  // -I
    unsigned memoryLimitMB = 4096;
  };

  CompileCheckProver(Options options, IProver& other) : options_(std::move(options)), other_(other) {}

  ProofResult prove(const std::string& program) override;
  std::string configuration() const override { return other_.configuration(); }
  unsigned proofRounds(const std::string& program) const override { return other_.proofRounds(program); }
  unsigned timeoutSeconds() const override { return other_.timeoutSeconds(); }
  unsigned conflictLimit() const override { return other_.conflictLimit(); }
  unsigned memoryLimitMB() const override { return other_.memoryLimitMB(); }
  std::optional<ProofResult> saved(const std::string& program) override { return other_.saved(program); }
  std::string noteFor(const std::string& program) const override { return other_.noteFor(program); }
  std::optional<std::vector<ProgramCheck>> checks(const std::string& program) override {
    return other_.checks(program);
  }

  // The compiler's first error in its output ("file:line:col: error: ..."
  // without the file), or the first line when there is none.
  static std::string firstError(const std::string& output);

  // The line of the output that says memory ran out (a sanitizer's "out of
  // memory", std::bad_alloc, ENOMEM, "virtual memory exhausted"), when no
  // line is a compiler error; nullopt otherwise.
  static std::optional<std::string> outOfMemory(const std::string& output);

  unsigned rejected() const { return rejected_; }

 private:
  Options options_;
  IProver& other_;
  std::atomic<unsigned> count_ = 0;
  std::atomic<unsigned> rejected_ = 0;
};

}  // namespace pork
