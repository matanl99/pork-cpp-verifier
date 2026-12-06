#include "TextReport.hpp"

namespace pork {

namespace {

// Färg (--color): ANSI SGR runt domordet och nyckelorden, återställt direkt
// efter. Av: texten är byte för byte som utan färg.
constexpr const char* kGreen = "\033[32m";
constexpr const char* kRed = "\033[31m";
constexpr const char* kYellow = "\033[33m";
constexpr const char* kBoldRed = "\033[1;31m";
constexpr const char* kBoldMagenta = "\033[1;35m";
constexpr const char* kReset = "\033[0m";

std::string paint(bool color, const char* sgr, const std::string& text) {
  return color ? sgr + text + kReset : text;
}

// Tecknet före domordet när färgen är på (✓ godkänd, ✗ underkänd, ? betrodd).
// Ett försök: ta bort funktionen (och anropen) om tecknen är överflödiga.
std::string sign(bool color, const char* symbol) { return color ? std::string(symbol) + " " : std::string(); }

std::string verdictWord(bool color, const char* sgr, const char* symbol, const std::string& word) {
  return paint(color, sgr, sign(color, symbol) + word);
}

void where(std::ostream& os, const FunctionFacts& f) {
  os << f.file << ':' << f.line << ':' << f.column << ": ";
}

void verdictText(std::ostream& os, const Verdict& v, const std::vector<std::string>& requirements, bool color) {
  switch (v.kind) {
    case Verdict::Kind::silver:
    case Verdict::Kind::stone: {
      bool silver = v.kind == Verdict::Kind::silver;
      bool notBronze = v.bronze && !v.bronze->empty();
      // BRZ-4: bronze = Stone med flödeskrav som håller.
      os << verdictWord(color, kGreen, "\u2713", silver ? "silver" : v.bronze && !notBronze ? "bronze" : "stone");
      if (silver && !v.proverNote.empty()) os << " (" << v.proverNote << ")";  // P-54
      bool said = false;
      if (notBronze) {
        os << ": " << paint(color, kYellow, "not bronze") << ": " << *v.bronze;
        said = true;
      }
      if (!silver && !v.reason.empty()) {
        os << (said ? "; " : ": ") << paint(color, kYellow, "not silver") << ": " << v.reason;
        said = true;
      }
      const char* sep = !said || silver ? ": assuming " : "; assuming ";
      for (const auto& a : v.assumptions) {
        os << sep << a;
        sep = ", ";
        said = true;
      }
      // STN-89/STN-112: vad funktionen förutsätter vid ingången.
      sep = said ? "; requires " : ": requires ";
      for (const auto& r : requirements) {
        os << sep << r;
        sep = ", ";
      }
      break;
    }
    case Verdict::Kind::trusted:
      os << verdictWord(color, kYellow, "?", "trusted");
      break;
    case Verdict::Kind::notStone:
      os << verdictWord(color, kRed, "\u2717", "not-stone") << ": " << v.reason;
      break;
  }
}

}  // namespace

void TextReport::function(const FunctionFacts& f, const Verdict& v) {
  where(out_, f);
  out_ << f.name << ": ";
  verdictText(out_, v, f.requirements, colorOut_);
  out_ << '\n';
  if (f.loans) {
    out_ << "  loans: ";
    if (*f.loans) out_ << "rejected: " << **f.loans;
    else out_ << "ok";
    out_ << (f.rulesRejected ? "; local: rejected\n" : "; local: ok\n");
  }
  for (const std::string& line : v.flow) out_ << "  flow: " << line << '\n';
  for (const std::string& line : v.flowOracle) out_ << "  flow oracle: " << line << '\n';
  if (!v.modelInputs.empty()) out_ << "  counterexample (scalar inputs in Silver's model):\n" << v.modelInputs;
}

void TextReport::strayRequirement(const StrayRequirement& s) {
  err_ << s.file << ':' << s.line << ':' << s.column << ": " << paint(colorErr_, kBoldRed, "error:") << " PORK_DEPENDS in " << s.where << ' '
       << s.problem << '\n';
}

void TextReport::violation(const FunctionFacts& f, const Verdict& v) {
  if (v.bronze && !v.bronze->empty()) {  // BRZ-6
    where(err_, f);
    err_ << paint(colorErr_, kBoldRed, "error:") << " '" << f.name << "' does not meet PORK_DEPENDS: " << *v.bronze << '\n';
  }
  if (!f.required || v.isStone()) return;  // annars bara PORK_DEPENDS-kravet
  where(err_, f);
  err_ << paint(colorErr_, kBoldRed, "error:") << " '" << f.name << "' is marked pork::stone but is ";
  verdictText(err_, v, f.requirements, colorErr_);
  if (v.kind == Verdict::Kind::trusted) err_ << " (body not analysed)";
  err_ << '\n';
}

void TextReport::warning(const Warning& w) {
  err_ << w.file << ':' << w.line << ':' << w.column << ": " << paint(colorErr_, kBoldMagenta, "warning:") << " " << w.message << '\n';
}

void TextReport::error(const std::string& message) { err_ << "pork: " << message << '\n'; }

}  // namespace pork
