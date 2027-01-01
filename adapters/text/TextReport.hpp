#pragma once

#include "Ports.hpp"

#include <array>
#include <map>
#include <mutex>
#include <ostream>
#include <set>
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
// With --summary=units, before that line, the classes and the files in
// which every function reached Stone (or higher), with what they assume:
//   pork: classes: 1 of 2 wholly stone
//   pork:  stone 3/3  ns::Ring; assuming std::array
//   pork:        1/2  ns::Parser; all but ns::Parser::feed
//   pork: files: 0 of 1 wholly stone
//   pork:        4/5  a.cpp
//   pork: reasons: 1 own not-stone reason
//   pork:  1  global (STN-22): uses variable '…' with static storage
// (the three most common kinds of the functions' own not-stone reasons; a
// callee's passed on, "calls non-stone 'f'", is not counted).
// With emojis 🐷 stands for `pork:` and 🗿 for `stone`, as in the verdicts.
// err, varningar och brutna krav:
//   fil:rad:kolumn: warning: the condition has no effect
//   fil:rad:kolumn: error: 'namn' is marked pork::stone but is not-stone: orsak
//
// With colour (--color) the verdict word is coloured and the line starts
// with an emoji, so that the marks stand in one column (`🗿 fil:rad:kolumn:
// namn: stone`, `🔶 fil:rad:kolumn: warning: …`). --verdict väljer emoji,
// ord eller båda; utan färg är raden alltid som ovan.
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

  // The levels of the summary, in its order, and the Shield verdict of a
  // built executable (the last; not a level of a function).
  enum class Badge { stone, bronze, silver, gold, diamond, trusted, notStone, shield };
  // The mark of `badge` and a space when the emojis are on (colour and not
  // --verdict=word), otherwise empty: the start of a line.
  static std::string leadingMark(bool color, VerdictStyle style, Badge badge);
  // One level of the summary: the functions that reached it, text after the
  // count (` (2 of them only up to a size bound)`), and whether it is shown.
  struct SummaryCount {
    unsigned reached = 0;
    std::string note;
    bool shown = false;
  };
  // The summary of `total` functions (`🐷 3 functions:` and one level a
  // line with its mark; without emojis `pork: 3 functions: 1 stone, ...` on
  // one line), for the levels stone to notStone of Badge.
  static void summary(std::ostream& out, bool color, VerdictStyle style, unsigned total,
                      const std::array<SummaryCount, 7>& levels, const std::string& suffix = {});
  // Sökvägen i början av raderna som den gavs (som clang och gcc): `given`
  // = absolut sökväg -> stavningen på kommandoraden; annan fil under `cwd`
  // relativt den, annars absolut. Utan anrop: sökvägen som den kom.
  void setPaths(std::string cwd, std::map<std::string, std::string> given) {
    cwd_ = std::move(cwd);
    given_ = std::move(given);
  }
  std::string displayPath(const std::string& file) const;
  std::string shownPaths(std::string text) const;
  std::string allocationLine(const Verdict& v) const;  // STN-270
  // "file:line:column" with the file as displayPath shows it.
  std::string displayLocation(const std::string& location) const;
  // Antagandena namn för namn som i trust-filerna (--assumptions=full), i
  // stället för den korta formen per klass (core/Assumptions.hpp).
  void setFullAssumptions(bool on) { fullAssumptions_ = on; }
  // --hints: the help entry for a reason last on its line (` [HLP-SPAN-1]`).
  void setHints(bool on) { hints_ = on; }
  // --silver-findings=all (SLV-145): every finding of a function that is not
  // silver on a line of its own under the verdict (`  finding: a.cpp:4: …`).
  void setAllFindings(bool on) { allFindings_ = on; }
  // --verdicts-out (docs/verdicts.md): one JSON object per function on
  // `json`, the verdict with every assumption and its kind.
  void setVerdictsOut(std::ostream* json) { json_ = json; }
  // --verdicts-out: an event line per first safety proof as it finishes
  // (`{"event": "proof", ...}`, docs/verdicts.md), before the verdict lines.
  void proofFinished(const FunctionFacts& f, const ProofResult& answer) override;
  // SLV-188: the prover that Silver runs (--silver-prover), named as the tool
  // of a limit when the reason does not name one.
  void setProver(std::string prover) { prover_ = std::move(prover); }
  void setAiOutput(bool on) { aiOutput_ = on; }
  // Sammanfattningen sist på out (--summary, standard på).
  void setSummary(bool on) { summary_ = on; }
  // The classes and files that are wholly Stone, before the last line
  // (--summary=units).
  void setUnits(bool on) { units_ = on; }
  // STN-198: a Silver run (--silver). Without it, the summary says once what
  // Stone does not check.
  void setSilver(bool on) { silver_ = on; }
  void setInductionStats(bool on) { inductionStats_ = on; }
  void setAllocation(bool on) { allocation_ = on; }  // STN-270
  void setHeap(bool on) { heap_ = on; }              // SLV-261
  void setDiamond(bool on) { diamond_ = on; }
  void setGold(bool on) { gold_ = on; }
  // --progress: one line on err that says how far the run has come, written
  // over in place and erased before anything else is written. Only for a
  // terminal (main decides); the other lines are the same with it.
  void setProgress(bool on) { progress_ = on; }
  void progress(const std::string& what, std::size_t done, std::size_t total) override;
  // Text from the compiler (clang's warnings for a unit), written to err
  // after the progress line is erased; the next progress() writes it again.
  void compilerOutput(const std::string& text);
  void function(const FunctionFacts& f, const Verdict& v) override;
  void violation(const FunctionFacts& f, const Verdict& v) override;
  void strayRequirement(const StrayRequirement& s) override;
  void warning(const Warning& w) override;
  void note(const Warning& n) override;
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
  std::string prover_ = "cbmc";
  bool colorOut_;
  bool colorErr_;
  VerdictStyle style_;
  bool aiOutput_ = false;
  struct AiRow {
    std::string locations, verdict;
    unsigned count = 0;
  };
  std::vector<AiRow> aiRows_;
  std::map<std::string, std::size_t> aiReasons_;
  std::map<AssumptionKind, unsigned> assumptionCounts_;
  void aiVerdict(const FunctionFacts& f, const Verdict& v, bool reached, std::string text);
  void writeAiRows();
  bool summary_ = true;
  bool units_ = false;
  bool silver_ = false;
  bool diamond_ = false;
  unsigned diamondCount_ = 0;
  bool inductionStats_ = false;
  bool allocation_ = false;
  bool heap_ = false;
  unsigned loopsSeen_ = 0, loopsMatched_ = 0, loopsInSilver_ = 0, loopsRetried_ = 0;
  bool gold_ = false;
  unsigned goldCount_ = 0;
  std::vector<std::string> scopedFunctions_;
  unsigned scopedGold_ = 0;
  unsigned boundedGold_ = 0;
  unsigned notAtMostOneGold_ = 0;  // Gold, Diamond included, without `at-most-one` (GLD-7)
  bool progress_ = false;
  bool progressShown_ = false;
  std::mutex progressMutex_;
  std::mutex jsonMutex_;  // event lines come from the prover's workers
  void clearProgress();
  // A class or a file in the summary per unit: how many of its functions
  // reached Stone, what those rest on, and the names of the others.
  struct Unit {
    unsigned stone = 0;
    unsigned total = 0;
    Assumptions assumptions;
    std::vector<std::string> others;
    std::map<std::string, unsigned> fields;
  };
  std::map<std::string, Unit> classes_;
  std::map<std::string, Unit> files_;
  void units(const char* what, const std::map<std::string, Unit>& units);
  // The not-stone reasons of the functions themselves (not passed on from
  // a callee), by kind (core/Reasons.hpp), with the shapes of their texts.
  struct ReasonCount {
    unsigned count = 0;
    std::string rule;
    std::map<std::string, unsigned> shapes;
  };
  std::map<std::string, ReasonCount> reasons_;
  unsigned ownReasons_ = 0;
  void commonReasons();
  bool fullAssumptions_ = false;
  std::ostream* json_ = nullptr;
  bool hints_ = true;
  bool allFindings_ = false;
  std::string cwd_;
  std::map<std::string, std::string> given_;
  void where(std::ostream& os, const std::string& file, unsigned line, unsigned column) const;
  // Antal funktioner per högsta nivå: silver, bronze, stone, trusted, not-stone.
  unsigned counts_[5] = {0, 0, 0, 0, 0};
  // STN-257: the trusted fields the verdicts rest on, counted on the
  // trusted line.
  std::set<std::string> trustedFields_;
  unsigned boundedSilver_ = 0;  // silver up to --vector-bound
  unsigned viaSilver_ = 0;      // silver via PORK_EQUIVALENT (DIA-8)
  // SLV-21: silver and gold verdicts that assume a trusted contract.
  unsigned contractedSilver_ = 0;
  unsigned contractedGold_ = 0;
  std::map<std::string, unsigned> notSilverKinds_;  // SLV-149: not silver per kind
};

}  // namespace pork
