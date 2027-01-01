#pragma once

#include "Ports.hpp"

#include <atomic>
#include <string>

namespace pork {

// Bevisare som sparar svaren från en annan bevisare på disk.
//
// Nyckeln är SHA-256 av inner.configuration() och programmet. Programmet
// innehåller funktionen, allt den anropar, typerna och kontrakten, så en
// ändring i något av dem ger en ny nyckel; konfigurationen täcker
// bevisarens version, flaggor, gränser och kontraktsfilernas innehåll.
//
// Sparas: bevisat, fynd, timeouts och slut på minne. Tids- och minnesgränsen
// ingår inte i nyckeln: ett svar (bevisat eller fynd) gäller oavsett gräns.
// En timeout (eller slut på minne, SLV-99) sparas med sin gräns och
// återanvänds bara när den nya gränsen inte är större. Ett snabbt pass (kort
// --silver-timeout) följt av ett långsamt (lång) kör alltså bara om det som
// inte hann klart; likaså en högre --silver-memory. Övriga fel (bevisaren
// saknas, kraschade) sparas inte.
//
// An answer replaces a saved timeout; a timeout never replaces an answer.
//
// En fil per svar, skriven till en temporärfil och flyttad på plats
// (rename), så parallella prove() och samtidiga pork-körningar går bra.
class CachingProver : public IProver {
 public:
  struct Options {
    std::string dir;           // katalogen för svaren (skapas vid behov)
    bool retryTimeouts = false;  // --silver-slow: pröva sparade timeouts igen
    // --no-silver-cache (SLV-191): read nothing, prove everything again. An
    // answer (a proof or findings) is still saved, since it holds whatever
    // the limits and the load; a timeout, an out-of-memory result and a
    // solver that gave up are not, so such a run never makes the saved
    // results worse.
    bool proveAgain = false;
  };

  CachingProver(IProver& inner, Options options) : inner_(inner), options_(std::move(options)) {}

  ProofResult prove(const std::string& program) override;
  std::optional<ProofResult> saved(const std::string& program) override;
  std::string configuration() const override { return inner_.configuration(); }
  unsigned timeoutSeconds() const override { return inner_.timeoutSeconds(); }
  unsigned conflictLimit() const override { return inner_.conflictLimit(); }
  unsigned memoryLimitMB() const override { return inner_.memoryLimitMB(); }
  std::string noteFor(const std::string& program) const override { return inner_.noteFor(program); }
  unsigned proofRounds(const std::string& program) const override { return inner_.proofRounds(program); }
  std::optional<std::vector<ProgramCheck>> checks(const std::string& program) override {
    return inner_.checks(program);
  }

  unsigned hits() const { return hits_; }
  unsigned misses() const { return misses_; }
  // Answers (proofs or findings) this run wrote to the directory.
  unsigned stored() const { return stored_; }
  // Svar som är timeouts (nya eller sparade) i den här körningen.
  unsigned timeouts() const { return timeouts_; }
  // Svar som är slut på minne (nya eller sparade), SLV-99.
  unsigned outOfMemory() const { return outOfMemory_; }

  // Nyckeln för ett program (64 hex-tecken). Exponerad för tester.
  std::string key(const std::string& program) const;

 private:
  IProver& inner_;
  Options options_;
  std::atomic<unsigned> hits_ = 0;
  std::atomic<unsigned> misses_ = 0;
  std::atomic<unsigned> stored_ = 0;
  std::atomic<unsigned> timeouts_ = 0;
  std::atomic<unsigned> outOfMemory_ = 0;
};

}  // namespace pork
