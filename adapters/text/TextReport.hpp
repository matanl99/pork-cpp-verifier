#pragma once

#include "Ports.hpp"

#include <ostream>
#include <string>
#include <vector>

namespace pork {

// Utgående adapter, kompilatorlikt format.
//
// out, en rad per funktion:
//   fil:rad:kolumn: namn: stone
//   fil:rad:kolumn: namn: stone: assuming a, b
//   fil:rad:kolumn: namn: trusted
//   fil:rad:kolumn: namn: not-stone: orsak
// err, varningar och brutna krav:
//   fil:rad:kolumn: warning: the condition has no effect
//   fil:rad:kolumn: error: 'namn' is marked pork::stone but is not-stone: orsak
//
// Med färg (--color) får domordet färg och en emoji före namnet
// (`fil:rad:kolumn: 🏰 namn: stone`), och nyckelorden på err en emoji före
// (`🔶 warning:`). --verdict väljer emoji, ord eller båda; utan färg är raden
// alltid som ovan.
enum class VerdictStyle { both, emoji, word };

class TextReport : public IReport {
 public:
  // colorOut/colorErr: färg per ström (--color, NO_COLOR, isatty). Av: samma
  // text som utan färg, vad style än säger.
  TextReport(std::ostream& out, std::ostream& err, bool colorOut = false, bool colorErr = false,
             VerdictStyle style = VerdictStyle::both)
      : out_(out), err_(err), colorOut_(colorOut), colorErr_(colorErr), style_(style) {}
  // Början på ett meddelande från pork själv som avbryter körningen
  // (`pork: `, med färg `💥 pork: `).
  static std::string porkPrefix(bool color, VerdictStyle style);
  void function(const FunctionFacts& f, const Verdict& v) override;
  void violation(const FunctionFacts& f, const Verdict& v) override;
  void strayRequirement(const StrayRequirement& s) override;
  void warning(const Warning& w) override;
  void notice(const std::string& message) override;
  void noAnswer(const std::vector<std::string>& names) override;
  // Skriver det som ska stå sist (noAnswer); main anropar den efter sina egna
  // rader. Utan anrop skrivs inget av det.
  void finish();
  void error(const std::string& message) override;

 private:
  std::ostream& out_;
  std::ostream& err_;
  std::vector<std::string> noAnswer_;
  bool colorOut_;
  bool colorErr_;
  VerdictStyle style_;
};

}  // namespace pork
