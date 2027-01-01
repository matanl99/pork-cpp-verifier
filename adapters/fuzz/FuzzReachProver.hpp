#pragma once

#include "Ports.hpp"

#include <llvm/ADT/StringRef.h>

#include <atomic>
#include <mutex>
#include <set>
#include <string>
#include <vector>

namespace pork {

// Reachability by random runs (SLV-52, SLV-88).
//
// A reach program (`#define PORK_REACH_<root> 1` first, then one line per
// called function whose body is inlined) asks which of those functions' markers
// ("pork: reached <name> k") can be reached. One input is enough to show that a
// marker is reached, so the program is compiled with cc and run on random
// inputs (contracts/pork_fuzz.h, pork_fuzz_rt.c): an assume that does not hold
// discards the input, a marker that is reached is noted.
//
//  - When the runs reach every marker, that is the answer (one FAILURE per
//    marker, as cbmc gives). An input that breaks an assume never reaches a
//    marker: the assume is checked where it stands, before what follows.
//  - Otherwise (a marker not reached, compiling or linking fails, e.g. a
//    function without a body, or the run fails) the program goes to `other`,
//    whose answer holds. The random runs can never say that a statement is
//    unreachable, and the verdict only changes when `other` gives no answer.
//  - Programs other than reach programs go straight to `other`.
//
// Fixed seed and fixed number of runs: the same answer every time (the cache).
class FuzzReachProver : public IProver {
 public:
  struct Options {
    std::string cc = "cc";
    std::string runtimeDir;                // contracts/: pork_fuzz.h, pork_fuzz_rt.c
    std::vector<std::string> contracts;    // contracts/std.c m.fl.
    std::vector<std::string> includeDirs;  // -I
    unsigned long runs = 100000;
    unsigned long seed = 1;
    unsigned seconds = 10;  // tidsgräns för körningen (utöver körningarna)
    unsigned hangs = 20;    // ge upp efter så många körningar som hänger sig
    unsigned memoryLimitMB = 4096;
    std::string keepDir;
  };

  FuzzReachProver(Options options, IProver& other) : options_(std::move(options)), other_(other) {}

  ProofResult prove(const std::string& program) override;
  std::string configuration() const override;
  unsigned timeoutSeconds() const override { return other_.timeoutSeconds(); }
  unsigned proofRounds(const std::string& program) const override { return other_.proofRounds(program); }
  unsigned conflictLimit() const override { return other_.conflictLimit(); }
  unsigned memoryLimitMB() const override { return other_.memoryLimitMB(); }
  std::string noteFor(const std::string& program) const override { return other_.noteFor(program); }
  std::optional<std::vector<ProgramCheck>> checks(const std::string& program) override {
    return other_.checks(program);
  }

  // Rotfunktionen i ett nåbarhetsprogram, eller "" om det inte är ett.
  static std::string reachRoot(llvm::StringRef program);
  // The functions in the program's leading #define PORK_REACH_ lines, root first.
  static std::vector<std::string> reachNames(llvm::StringRef program);
  // The marker texts of all those functions (the root and the called ones).
  static std::set<std::string> reachMarkers(llvm::StringRef program);
  // Definitioner av programmets nondet-funktioner (slumpvärden från körmiljön).
  static std::string nondetDefinitions(llvm::StringRef program);
  // Markörtexter som körmiljön skrev ("reached <körning> <text>").
  static std::set<std::string> parseReached(llvm::StringRef output);

  unsigned tried() const { return tried_; }
  unsigned allReached() const { return allReached_; }

 private:
  Options options_;
  IProver& other_;
  std::atomic<unsigned> count_ = 0;
  std::atomic<unsigned> tried_ = 0;
  std::atomic<unsigned> allReached_ = 0;
  mutable std::once_flag configured_;
  mutable std::string configuration_;
};

}  // namespace pork
