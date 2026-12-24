#pragma once

#include "Ports.hpp"

#include <llvm/ADT/StringRef.h>

#include <atomic>
#include <mutex>
#include <string>
#include <vector>

namespace pork {

// Bevisare: abstrakt tolkning med Frama-C/Eva på samma C-program som
// CbmcProver (plus kontraktsfilerna). Används bara genom EvaFirstProver: Eva
// kan visa att en kontroll alltid håller (för alla vägar och alla varv i
// looparna), men ett larm kan vara falskt och har inget motexempel, och Eva
// kan aldrig visa att en sats nås. Svaret är därför bara användbart när det
// är tomt (allt bevisat).
//
// Programmet går genom contracts/pork_eva.h (-include): __CPROVER_assert blir
// ett förvillkor på en funktion utan kropp, __CPROVER_assume avbryter på falsk
// gren. Nondet-funktionerna i programmet får en ACSL-spec "godtyckligt värde"
// (läggs sist i programmet).
//
// Kontroller: Evas standardlarm (arraygränser och pekare, division med noll,
// signed overflow, skift, flyttal som blir oändliga eller NaN, ogiltiga
// bool-värden, oinitierade läsningar) plus unsigned overflow och omvandlingar
// som tappar värdet med `strict`, som för cbmc. Evas flyttalslarm gäller även NaN/inf som läses från en
// indata; cbmc larmar bara när en operation skapar dem. Eva kontrollerar
// alltså mer, aldrig mindre.
//
// Bevisat = analysen gick klart och varje egenskap i rapporten är Valid,
// Dead, eller (för specar på funktioner utan kod) Considered valid. Allt
// annat ger ProofFailure med "eva: " först i beskrivningen; en funktion
// utan kropp och utan spec ger missingFunction.
class EvaProver : public IProver {
 public:
  struct Options {
    std::string framac = "frama-c";       // programnamn eller sökväg
    std::vector<std::string> contracts;   // C-filer med kontrakt för betrodda funktioner
    std::vector<std::string> includeDirs;  // -I för kontrakten
    std::string header;                   // contracts/pork_eva.h
    unsigned precision = 1;               // -eva-precision
    bool strict = false;                  // --silver-strict: unsigned overflow, omvandlingar
    unsigned timeoutSeconds = 120;
    unsigned memoryLimitMB = 4096;
    std::string keepDir;                  // spara programmet här (felsökning), "" = nej
  };

  explicit EvaProver(Options options);

  // Testramens antagande om ändliga flyttal (SLV-22) som ACSL-admit. Rent, för enhetstest.
  static std::string finiteAsAdmit(const std::string& program);

  // Lägger till "godtyckligt värde"-specar för programmets nondet-funktioner.
  static std::string withNondetSpecs(const std::string& program);

  // Tolkar frama-c:s utdata, slutkod och rapporten från -report-csv. Rent, för enhetstest.
  static ProofResult parseOutput(llvm::StringRef output, int exitCode, llvm::StringRef reportCsv,
                                 unsigned memoryLimitMB);

  ProofResult prove(const std::string& program) override;
  std::string configuration() const override;
  unsigned timeoutSeconds() const override { return options_.timeoutSeconds; }

 private:
  Options options_;
  std::atomic<unsigned> count_ = 0;
  mutable std::once_flag configured_;
  mutable std::string configuration_;
};

// SLV-21: a contract file as Frama-C reads it for Eva (its own
// preprocessor, __FRAMAC__ defined, the header included), printed as C to
// `out`. false when frama-c is missing or cannot read the file.
bool framacPrintedContract(const std::string& framac, const std::string& file, const std::string& header,
                           const std::vector<std::string>& includeDirs, const std::string& out);

}  // namespace pork
