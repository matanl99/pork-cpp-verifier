#pragma once

#include "Ports.hpp"

#include <map>
#include <ostream>
#include <string>
#include <vector>

namespace pork {

// Utgående adapter, kompilatorlikt format.
//
// out, en rad per funktion:
//   fil:rad:kolumn: namn: stone
//   fil:rad:kolumn: namn: stone: assuming a, b    (kort form: std::string, inte
//                                                 std::basic_string::size; --assumptions=full)
//   fil:rad:kolumn: namn: trusted
//   fil:rad:kolumn: namn: not-stone: orsak
//   pork: 4 functions: 1 silver, 1 stone, 2 not-stone   (sist, utan --summary=no)
// err, varningar och brutna krav:
//   fil:rad:kolumn: warning: the condition has no effect
//   fil:rad:kolumn: error: 'namn' is marked pork::stone but is not-stone: orsak
//
// Med färg (--color) får domordet färg och en emoji före namnet
// (`fil:rad:kolumn: 🗿 namn: stone`), och nyckelorden på err en emoji före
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
  // Porks eget märke (🐷) när emojierna är på (färg och inte --verdict=word),
  // annars tomt: `--version`, `--help` och sammanfattningen.
  static std::string mark(bool color, VerdictStyle style);
  // Sökvägen i början av raderna som den gavs (som clang och gcc): `given`
  // = absolut sökväg -> stavningen på kommandoraden; annan fil under `cwd`
  // relativt den, annars absolut. Utan anrop: sökvägen som den kom.
  void setPaths(std::string cwd, std::map<std::string, std::string> given) {
    cwd_ = std::move(cwd);
    given_ = std::move(given);
  }
  std::string displayPath(const std::string& file) const;
  // Antagandena namn för namn som i trust-filerna (--assumptions=full), i
  // stället för den korta formen per klass (core/Assumptions.hpp).
  void setFullAssumptions(bool on) { fullAssumptions_ = on; }
  // Sammanfattningen sist på out (--summary, standard på).
  void setSummary(bool on) { summary_ = on; }
  void function(const FunctionFacts& f, const Verdict& v) override;
  void violation(const FunctionFacts& f, const Verdict& v) override;
  void strayRequirement(const StrayRequirement& s) override;
  void warning(const Warning& w) override;
  void notice(const std::string& message) override;
  void noAnswer(const std::vector<std::string>& names) override;
  // Skriver det som ska stå sist (sammanfattningen på out, noAnswer på err);
  // main anropar den efter sina egna rader. Utan anrop skrivs inget av det.
  void finish();
  void error(const std::string& message) override;

 private:
  std::ostream& out_;
  std::ostream& err_;
  std::vector<std::string> noAnswer_;
  bool colorOut_;
  bool colorErr_;
  VerdictStyle style_;
  bool summary_ = true;
  bool fullAssumptions_ = false;
  std::string cwd_;
  std::map<std::string, std::string> given_;
  void where(std::ostream& os, const std::string& file, unsigned line, unsigned column) const;
  // Antal funktioner per högsta nivå: silver, bronze, stone, trusted, not-stone.
  unsigned counts_[5] = {0, 0, 0, 0, 0};
};

}  // namespace pork
