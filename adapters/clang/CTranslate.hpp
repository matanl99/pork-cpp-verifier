#pragma once

#include "Facts.hpp"

#include <clang/AST/Decl.h>

#include <expected>
#include <set>
#include <string>

namespace pork {

class OwnershipFacts;

// Översätter en (lokalt Stone-godkänd) funktion till C för CBMC.
//
// Delmängden är Stones: skalärer, enums (som heltal), värdestructar, metoder
// (this som värde eller pekare), `const T&` (som värde: Stone garanterar att
// inget ändras under anropet), `T&` (som pekare), lokala referenser bundna
// till en väg (som pekare) eller en temporär (som värde).
//
//  - Varje sats får `#line` så att CBMC:s fynd pekar in i C++-källan.
//  - PORK_PRE blir __CPROVER_assert i `definition` och __CPROVER_assume i `entry`.
//  - Anrop till betrodda funktioner (pork::trusted, systemheaders, utan
//    definition) går till ett kontrakt: std::hypot(float, float) ->
//    std__hypot__float__float.
//  - `entry` innehåller också pork_harness(): godtyckliga argument (flyttal
//    ändliga, enums uppräknade värden) och ett anrop.
//
// `std::vector<T>` blir { size, data[vectorBound + vectorGrowth] }: indata har
// högst vectorBound element, vilket redovisas som ett antagande, och funktionen
// får växa vektorer med vectorGrowth till (SLV-85).
//
// Det som inte stöds ger ett fel med orsak, aldrig en tyst approximation.
struct TranslateOptions {
  unsigned vectorBound = 16;
  // --vector-growth (SLV-85): plats för så många element till än indata.
  unsigned vectorGrowth = 8;
  // --silver-strict: heltalskonverteringar där värdet inte ryms blir en assert.
  bool strict = false;
  bool counterexample = false;
  // --unwind: varvräknaren i varje loop (SLV-81) tillåter samma antal varv som cbmc.
  unsigned unwind = 64;
  // SLV-81: en loop med konstant antal varv K får gränsen K, upp till detta.
  unsigned maxArrayUnwind = 1024;
  // SLV-59: a const T& to an object of at least 1024 bytes is a pointer in C.
  // cbmc proves it much faster than a copy; esbmc keeps the copy, which it
  // proves faster than the pointer.
  bool largeByPointer = true;
  // SLV-125: steps of induction loops defined in other units (USR ->
  // their contract as a step), from a first translation of those units.
  const std::map<std::string, StepContract>* steps = nullptr;
  // STN-228 (--receipt-out): also the contract version of a function
  // without a postcondition (CFunction::outside), for a receipt.
  bool outsideContracts = false;
  bool gold = false;
  bool accumulatorInduction = false;
  std::string loopGenerator = "off";
  bool sliceInduction = false;
  bool findBound = false;
  bool smallWitness = false;
  bool stringInduction = false;
  unsigned retryGrowth = 0;
  const std::map<std::string, StepContract>* retrySteps = nullptr;
  // SLV-31: a `?:` whose branch computes is an `if` into a temporary, for
  // esbmc, which checks a branch's operations outside the condition's
  // guard. The other provers and the prepasses read the plain `?:`.
  bool choiceAsIf = false;
  // SLV-242: what Stone proved about the function's local owner (STN-244):
  // the new- and delete-expressions it accepted. Null: none.
  const OwnershipFacts* localOwnership = nullptr;
  // SLV-249: functions with a proved declared exit that this unit does not
  // define (USR -> the exception type's qualified name), from a receipt or
  // from a first translation of the unit that defines them.
  const std::map<std::string, std::string>* externalExits = nullptr;
  // SLV-259 (--heap): the requests and releases with ghost counters, and
  // CFunction::heapEntry. Without it the C is unchanged.
  bool heap = false;
};

// nonNullParams: pekarparametrar (index) som funktionen kräver inte är null
// (STN-112, ur lånemodellen); de andra får vara null i beviset (SLV-50).
std::expected<CFunction, std::string> translateToC(const clang::FunctionDecl& fd,
                                                   const TranslateOptions& options = {},
                                                   const std::set<unsigned>& nonNullParams = {});

}  // namespace pork
