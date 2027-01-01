#pragma once

#include "Ports.hpp"

#include <atomic>
#include <string>

namespace pork {

// I vilken ordning Eva och den andra bevisaren (cbmc/esbmc) körs.
enum class EvaOrder {
  First,  // Eva först; det Eva inte bevisar går till den andra
  After,  // den andra först; Eva bara när den inte gav något svar (timeout, minne, fel)
  Race,   // båda samtidigt; ett Eva-bevis avbryter den andra, ett svar från den andra avbryter Eva
};

// Bevisare som låter Frama-C/Eva bevisa det cbmc/esbmc inte hinner med
// (SLV-87).
//
//  - Nåbarhetsprogram (#define PORK_REACH_...) går bara till `other`: där
//    betyder FAILURE på en markör att satsen nås, och Eva kan inte visa att
//    något nås.
//  - Eva kan bara säga ja. Svarar Eva "inga fel" är programmet bevisat; annars
//    gäller den andras svar. Evas larm blir aldrig fynd.
//  - Har den andra gett ett svar (bevisat eller fynd) gäller det. Med First
//    körs den andra inte när Eva bevisar; med After och Race gäller den
//    andras svar även om Eva också bevisade. Är Eva sund blir domen densamma
//    i alla ordningar: Eva ändrar bara utfallet när den andra inte gav något
//    svar (timeout, slut på minne).
//  - Terminering (SLV-16): Eva visar inte att något slutar. Varje loop från
//    källkoden har en varvräknare med en kontroll (SLV-81), så "slutar inom
//    --unwind" är en vanlig kontroll som Eva ser. Porks egna loopar
//    (testramen, pork_string.h) har gränsen i villkoret. Rekursion utan
//    specifikation får Eva att avbryta (assigns:missing).
class WithEvaProver : public IProver {
 public:
  WithEvaProver(IProver& eva, IProver& other, EvaOrder order) : eva_(eva), other_(other), order_(order) {}

  ProofResult prove(const std::string& program) override;
  std::string configuration() const override;
  // Provers fynd 3 (granskning 2026-12-04): en sparad timeout gäller bara om
  // ingen av gränserna har höjts. Cachen jämför ett tal; summan växer när
  // någon av dem höjs (sänks den ena och höjs den andra lika mycket körs inget
  // om: färre bevis, aldrig fler).
  unsigned timeoutSeconds() const override {
    unsigned a = other_.timeoutSeconds(), b = eva_.timeoutSeconds();
    return a == 0 || b == 0 ? 0 : a + b;
  }
  unsigned conflictLimit() const override { return other_.conflictLimit(); }
  unsigned memoryLimitMB() const override { return other_.memoryLimitMB(); }
  std::string noteFor(const std::string& program) const override { return other_.noteFor(program); }
  // Eva gives up on a recursion without a specification, so a program with
  // one is never Eva's proof: its rounds are the other prover's.
  unsigned proofRounds(const std::string& program) const override { return other_.proofRounds(program); }
  std::optional<std::vector<ProgramCheck>> checks(const std::string& program) override {
    return other_.checks(program);
  }

  unsigned evaRuns() const { return evaRuns_; }          // program som Eva fick
  unsigned provedByEva() const { return provedByEva_; }  // där Evas bevis blev svaret
  unsigned programs() const { return programs_; }        // bevisprogram (inte nåbarhet)

 private:
  ProofResult first(const std::string& program);
  ProofResult after(const std::string& program);
  ProofResult race(const std::string& program);
  ProofResult runEva(const std::string& program);

  IProver& eva_;
  IProver& other_;
  EvaOrder order_;
  std::atomic<unsigned> evaRuns_ = 0;
  std::atomic<unsigned> provedByEva_ = 0;
  std::atomic<unsigned> programs_ = 0;
};

}  // namespace pork
