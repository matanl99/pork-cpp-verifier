#pragma once

#include "Ports.hpp"

#include <atomic>
#include <mutex>
#include <set>
#include <string>

namespace pork {

// Sökpasset, första steget i --silver: ett bevisprogram körs först med få varv
// (`hunt`, en CbmcProver med Options::hunt) och kort tidsgräns. Ett fel som
// passet hittar är ett verkligt fel (banor som når gränsen tas bort) och blir
// svaret, som ett fel från beviset; `rest` (Eva, beviset) körs då inte.
// Annars, och när passet inte hinner, körs `rest` som om passet inte fanns.
//
//  - Bara bevisprogram (isProofProgram): i nåbarhetsprogram, självtestet av
//    förvillkoren och beroendeoraklet är en FAILURE ett svar, inte ett fel.
//  - En loopgräns från passet räknas inte som fel (den säger bara att passet
//    kapade); passets fynd utan dem är svaret.
//  - Konfigurationen är `rest`:s: ett fynd är ett fynd oavsett hur det
//    hittades, och cachen sparar det som ett vanligt fynd. Ett pass utan fynd
//    ger inget eget svar och sparas aldrig.
class HuntFirstProver : public IProver {
 public:
  HuntFirstProver(IProver& hunt, IProver& rest) : hunt_(hunt), rest_(rest) {}

  ProofResult prove(const std::string& program) override;
  std::string configuration() const override { return rest_.configuration(); }
  unsigned timeoutSeconds() const override { return rest_.timeoutSeconds(); }
  unsigned conflictLimit() const override { return rest_.conflictLimit(); }
  unsigned memoryLimitMB() const override { return rest_.memoryLimitMB(); }
  std::optional<ProofResult> saved(const std::string& program) override { return rest_.saved(program); }
  std::string noteFor(const std::string& program) const override;
  // A proof (no failure) always comes from the rest.
  unsigned proofRounds(const std::string& program) const override { return rest_.proofRounds(program); }
  std::optional<std::vector<ProgramCheck>> checks(const std::string& program) override {
    return rest_.checks(program);
  }

  unsigned programs() const { return programs_; }  // bevisprogram som passet fick
  unsigned found() const { return found_; }        // där passets fynd blev svaret

 private:
  IProver& hunt_;
  IProver& rest_;
  std::atomic<unsigned> programs_ = 0;
  std::atomic<unsigned> found_ = 0;
  mutable std::mutex mutex_;
  std::set<std::string> answered_;  // program där passet gav svaret (för noteFor)
};

}  // namespace pork
