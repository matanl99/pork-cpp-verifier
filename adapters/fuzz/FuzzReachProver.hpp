#pragma once

#include "Ports.hpp"

#include <llvm/ADT/StringRef.h>

#include <atomic>
#include <mutex>
#include <set>
#include <string>
#include <vector>

namespace pork {

// Nåbarhet genom slumpkörning (SLV-52, SLV-88).
//
// Ett nåbarhetsprogram (`#define PORK_REACH_<rot> 1` först) frågar vilka av
// rotfunktionens markörer ("pork: reached <rot> k") som kan nås. Att en markör
// nås visas med ett enda indata, så programmet kompileras med cc och körs med
// slumpindata (contracts/pork_fuzz.h, pork_fuzz_rt.c): ett assume som inte
// håller kastar indatat, en markör som nås noteras.
//
//  - Når körningen alla rotmarkörer är det svaret (en FAILURE per markör, som
//    cbmc ger). Ett indata som bryter mot ett assume når aldrig en markör:
//    assume kontrolleras där det står, före det som följer.
//  - Annars (någon markör inte nådd, kompilering/länkning misslyckas, t.ex.
//    en funktion utan kropp, eller fel i körningen) går programmet till
//    `other`, vars svar gäller. Slumpkörningen kan alltså aldrig säga att en
//    sats inte nås, och domen kan bara ändras när `other` inte ger svar.
//  - Andra program än nåbarhetsprogram går direkt till `other`.
//
// Fast frö och fast antal körningar: samma svar varje gång (cachen).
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
  unsigned conflictLimit() const override { return other_.conflictLimit(); }
  unsigned memoryLimitMB() const override { return other_.memoryLimitMB(); }
  std::string noteFor(const std::string& program) const override { return other_.noteFor(program); }

  // Rotfunktionen i ett nåbarhetsprogram, eller "" om det inte är ett.
  static std::string reachRoot(llvm::StringRef program);
  // Rotfunktionens markörtexter i programmet.
  static std::set<std::string> rootMarkers(llvm::StringRef program, llvm::StringRef root);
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
