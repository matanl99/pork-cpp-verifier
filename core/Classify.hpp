#pragma once

#include "Facts.hpp"

#include <map>
#include <string>
#include <vector>

namespace pork {

// usr -> slutligt besked.
//
// En funktion märkt pork::trusted får beskedet trusted; dess kropp och anrop
// spelar ingen roll. Övriga är Stone om de lokalt följer delmängden och varje
// anropad funktion antingen
//   - är definierad bland de analyserade källorna och själv Stone eller trusted, eller
//   - saknar definition men är betrodd (pork::trusted på deklarationen, eller
//     namnet står i trust-listan).
// Trust-listan gäller alltså bara funktioner utan definition: analys går före lista.
//
// Beräknas som största fixpunkt: börja med alla lokalt godkända som Stone och
// degradera tills inget ändras. Ömsesidig rekursion mellan godkända
// funktioner förblir alltså Stone (terminering ingår inte i Stone).
//
// Därefter samlas antaganden: för varje Stone-funktion de betrodda typer och
// funktioner den vilar på, direkt eller via andra Stone-funktioner. En
// betrodd funktion utan definition redovisas med sitt trust-namn (utan
// templateargument), en betrodd definition med sitt fulla namn.
// the C string parameters a function needs through the parameters it
// hands on (FunctionFacts::cStringForwards), to a fixpoint; each one needed
// becomes a requirement ("C string 'label'") of a function without reasons.
void propagateCStringParams(FactsMap& facts);

std::map<std::string, Verdict> classify(const FactsMap& facts, const TrustList& trust,
                                         const std::vector<std::string>& hiddenCode = {});

// --reasons-out: what is wrong with each call of each function (its callees,
// and the calls the rules saw after the preprocessor had rejected it), with
// the verdicts `v` from classify(), each in the order classify tries it.
// `usr` names a function in `facts` whose own verdict is the cause ("calls
// non-stone", "dispatches to non-stone"); empty when the text is the whole
// reason (a missing definition, threads, STN-128, STN-174).
struct CalleeProblem {
  std::string text;
  std::string usr;
};
std::map<std::string, std::vector<CalleeProblem>> calleeProblems(const FactsMap& facts, const TrustList& trust,
                                                                const std::vector<std::string>& hiddenCode,
                                                                const std::map<std::string, Verdict>& v);

}  // namespace pork
