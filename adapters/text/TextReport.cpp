#include "TextReport.hpp"

#include "Assumptions.hpp"
#include "Levels.hpp"
#include "Reasons.hpp"

#include <algorithm>
#include <cstdint>
#include <sstream>
#include <string_view>

namespace pork {

namespace {

// Färg (--color): ANSI SGR runt domordet och nyckelorden, återställt direkt
// efter. Röd och gul bara runt domorden not-stone och trusted, och gul fetstil
// på raden om funktioner utan svar (SLV-89). Av: texten är
// byte för byte som utan färg.
constexpr const char* kGreen = "\033[32m";
constexpr const char* kRed = "\033[31m";
constexpr const char* kYellow = "\033[33m";
constexpr const char* kBold = "\033[1m";
constexpr const char* kReset = "\033[0m";

// Emojis med färgen på: bara kodpunkter, utan variant-väljare (två
// teckenrutor). En tabell, så att de är lätta att byta.
enum class Mark { stone, bronze, silver, diamond, gold, notStone, trusted, timeout, unanswered, error, warning, pork, pig, shield };

const char* emoji(Mark m) {
  switch (m) {
    case Mark::stone: return "\U0001F5FF";     // 🗿
    case Mark::bronze: return "\U0001F949";    // 🥉
    case Mark::silver: return "\U0001F948";    // 🥈
    case Mark::diamond: return "💎";
    case Mark::gold: return "🥇";
    case Mark::notStone: return "\U0001F47A";  // 👺
    case Mark::trusted: return "\U0001F4E6";   // 📦
    case Mark::timeout: return "⏳";       // ⏳
    case Mark::unanswered: return "\U0001F6A8";  // 🚨 the line that counts them
    case Mark::error: return "\U0001F6D1";     // 🛑
    case Mark::warning: return "\U0001F536";   // 🔶
    case Mark::pork: return "\U0001F4A5";      // 💥
    case Mark::pig: return "\U0001F437";       // 🐷 porks eget märke
    // 🛡️ the Shield verdict of a built executable. With the variation
    // selector: U+1F6E1 alone is shown as text in most terminals.
    case Mark::shield: return "\U0001F6E1\uFE0F";
  }
  return "";
}

// Hur en ström skrivs: färg, och med färg vad --verdict visar.
struct Look {
  bool color;
  VerdictStyle style;
  bool fullAssumptions = false;  // --assumptions=full
  bool emojis() const { return color && style != VerdictStyle::word; }
  bool words() const { return !color || style != VerdictStyle::emoji; }
};

std::string paint(bool color, const char* sgr, const std::string& text) {
  return color ? sgr + text + kReset : text;
}

// The emoji first on a line, before the place (`🗿 a.cpp:3:5: f: stone`,
// `🔶 a.cpp:7:9: warning: w`), so that the marks stand in one column.
std::string leading(Look look, Mark m) { return look.emojis() ? std::string(emoji(m)) + " " : ""; }

// Ett nyckelord på err (`error:`, `warning:`) och mellanrummet efter: fett,
// eller inget med --verdict=emoji (emojin står först på raden).
std::string keyword(Look look, const std::string& word) {
  return look.words() ? paint(look.color, kBold, word) + " " : "";
}

struct VerdictParts {
  Mark mark;
  std::string word;  // domordet, i färg
  std::string rest;  // det som följer, med ": " eller " (" först, eller tomt
  bool noAnswer = false;  // ⏳ after the verdict's emoji: the prover gave no answer
  bool unanswered = false;  // the same, with or without emojis
};

VerdictParts verdictParts(const Verdict& v, const std::vector<std::string>& requirements, Look look, bool gold = false, bool diamond = false) {
  VerdictParts p{Mark::stone, "", ""};
  std::string& os = p.rest;
  switch (v.kind) {
    case Verdict::Kind::silver:
    case Verdict::Kind::stone: {
      bool silver = v.kind == Verdict::Kind::silver;
      bool notBronze = v.bronze && !v.bronze->empty();
      // BRZ-4: bronze = Stone med flödeskrav som håller.
      bool bronze = v.bronze && !notBronze;
      p.mark = diamond ? Mark::diamond : gold ? Mark::gold : silver ? Mark::silver : bronze ? Mark::bronze : Mark::stone;
      const LevelName level = diamond  ? LevelName::diamond
                              : gold   ? LevelName::gold
                              : silver ? LevelName::silver
                              : bronze ? LevelName::bronze
                                       : LevelName::stone;
      p.word = paint(look.color, kGreen, std::string(levelWord(level)));
      // a proof within the model's bound says so in the verdict, before
      // the assumptions where `std::vector size <= N` is easy to miss.
      if (silver && (v.sizeBound != 0 || !v.proverNote.empty())) {
        std::string bound = v.sizeBound != 0 ? "up to " + std::to_string(v.sizeBound) + " elements" : "";
        os += " (" + bound + (!bound.empty() && !v.proverNote.empty() ? "; " : "") + v.proverNote + ")";
      }
      if (silver && !v.provedFor.empty()) os += " (proved for " + v.provedFor + ")";
      // SLV-249: the proved declared exit, before the assumptions.
      if (silver && !v.provedExitType.empty())
        os += " (throws " + v.provedExitType + " if " + v.provedExitGuard + ")";
      // DIA-8: Silver for every length through the reference's proof.
      if (silver && !v.sizeBound && !v.silverVia.empty()) os += " (via PORK_EQUIVALENT(" + v.silverVia + "))";
      bool said = false;
      std::string trace;  // the reason's lines after its first, at the end
      if (notBronze) {
        os += ": " + paint(look.color, kBold, "not bronze") + ": " + *v.bronze;
        said = true;
      }
      if (silver && !v.gold.detail.empty()) {
        os += ": " + paint(look.color, kBold, "not gold") + ": " + v.gold.detail;
        said = true;
      }
      if (!silver && !v.reason.empty()) {
        // ⏳: bevisaren gav inget svar (timeout, minnet, kraschad lösare).
        // It stands first on the line after the verdict's emoji (function()).
        p.unanswered = std::string_view(v.reason).starts_with("prover failed");
        p.noAnswer = look.emojis() && p.unanswered;
        // SLV-149: the kind of answer first (error, model limit, ...).
        // A reason may carry a counterexample on the lines after its
        // first (a Diamond difference): the assumptions and requirements
        // belong to the verdict line, the counterexample after them.
        const auto lineEnd = v.reason.find('\n');
        os += (said ? "; " : ": ") + paint(look.color, kBold, "not silver") + " (" + notSilverKind(v.reason) +
              "): " + v.reason.substr(0, lineEnd);
        if (lineEnd != std::string::npos) trace = v.reason.substr(lineEnd);
        said = true;
      }
      const char* sep = !said || silver ? ": assuming " : "; assuming ";
      for (const auto& a : look.fullAssumptions ? fullAssumptions(v.assumptions) : shortAssumptions(v.assumptions)) {
        os += sep + a;
        sep = ", ";
        said = true;
      }
      // STN-89/STN-112: vad funktionen förutsätter vid ingången.
      sep = said ? "; requires " : ": requires ";
      for (const auto& r : requirements) {
        os += sep + r;
        sep = ", ";
      }
      os += trace;
      break;
    }
    case Verdict::Kind::trusted:
      p.mark = Mark::trusted;
      p.word = paint(look.color, kYellow, std::string(levelWord(LevelName::trusted)));
      break;
    case Verdict::Kind::notStone:
      p.mark = Mark::notStone;
      p.word = paint(look.color, kRed, std::string(levelWord(LevelName::notStone)));
      os = ": " + v.reason;
      break;
  }
  return p;
}

// The help entries for the reasons on a verdict's line, last on it:
// ` [HLP-SPAN-1]`, or ` [HLP-DEPENDS-1, HLP-TIMEOUT-1]` for a line that is
// not bronze and not silver. Nothing for a reason that only passes on a
// callee's: the callee's own line has the entry.
std::vector<std::string> helpIds(const Verdict& v) {
  std::vector<std::string> reasons;
  if (v.kind == Verdict::Kind::notStone) {
    if (!demotedByCallee(v.reason)) reasons.push_back(v.reason);
  } else if (v.kind == Verdict::Kind::stone || v.kind == Verdict::Kind::silver) {
    if (v.bronze && !v.bronze->empty()) reasons.push_back(*v.bronze);
    if (v.kind != Verdict::Kind::silver && !v.reason.empty()) reasons.push_back(v.reason);
  }
  std::vector<std::string> ids;
  for (const std::string& r : reasons)
    if (std::string id = helpFor(r); !id.empty() && std::ranges::find(ids, id) == ids.end()) ids.push_back(id);
  return ids;
}

// SLV-253, SLV-256: whether the verdict shows its stack: a Silver one, and
// one that only the stack limit made not silver.
bool stackShown(const Verdict& v) {
  return !v.stackFrom.empty() && (v.kind == Verdict::Kind::silver ||
                                  (v.kind == Verdict::Kind::stone && notSilverKind(v.reason) == "stack limit"));
}

// SLV-253: the stack line of a Silver verdict with --stack-usage, else "";
// SLV-257: then a line per place that starts a thread.
std::string stackLine(const Verdict& v) {
  if (!stackShown(v)) return {};
  std::string line;
  if (!v.stackBound) {
    line = "stack unknown (" + v.stackUnknown + ")";
  } else {
    line = "stack <= " + std::to_string(*v.stackBound) + " bytes (frames from " + v.stackFrom;
    if (v.sizeBound != 0) line += ", up to " + std::to_string(v.sizeBound) + " elements";
    line += ")";
  }
  for (const ThreadStack& t : v.threads)
    line += "\n  thread at " + threadPlace(t) + ": " +
            (t.bytes ? "stack <= " + std::to_string(*t.bytes) + " bytes (frames from " + v.stackFrom + ")"
                     : "stack unknown (" + t.unknown + ")");
  return line;
}

// SLV-261: the heap line of a verdict of Silver or above with --heap,
// else "".
std::string heapLine(const Verdict& v) {
  if (!v.heapShown) return {};
  if (!v.heapBound) return "heap unknown (" + v.heapUnknown + ")";
  std::string line = "heap <= " + std::to_string(*v.heapBound) + " bytes (requested";
  if (v.heapUpToSize && v.sizeBound != 0) line += ", up to " + std::to_string(v.sizeBound) + " elements";
  return line + ")";
}

// SLV-257: the threads in JSON, empty unless the stack is shown.
template <typename Shown>
std::string threadsJson(const Verdict& v, const Shown& shown) {
  std::string out = "[";
  if (stackShown(v))
    for (const ThreadStack& t : v.threads)
      out += std::string(out.size() > 1 ? ", " : "") + "{\"location\": " + jsonString(shown(t.location)) +
             ", \"function\": " + (t.function.empty() ? std::string("null") : jsonString(t.function)) +
             ", \"stack_bound\": " + (t.bytes ? std::to_string(*t.bytes) : std::string("null")) +
             ", \"stack_unknown\": " + (t.bytes ? std::string("null") : jsonString(t.unknown)) + "}";
  return out + "]";
}

std::string helpSuffix(const Verdict& v) {
  const std::vector<std::string> ids = helpIds(v);
  if (ids.empty()) return "";
  std::string out = " [";
  for (std::size_t i = 0; i < ids.size(); ++i) out += (i == 0 ? "" : ", ") + ids[i];
  return out + "]";
}

// Domen inne i en mening (error: ... is marked pork::stone but is <dom>):
// alltid med ord, utan emoji.
std::string verdictText(const Verdict& v, const std::vector<std::string>& requirements, bool color, bool full) {
  VerdictParts p = verdictParts(v, requirements, {color, VerdictStyle::word, full});
  return p.word + p.rest;
}

}  // namespace

std::string TextReport::porkPrefix(bool color, VerdictStyle style) {
  Look look{color, style};
  std::string s;
  if (look.emojis()) s = std::string(emoji(Mark::pork)) + " ";
  if (look.words()) s += "pork: ";
  return s;
}

std::string TextReport::displayPath(const std::string& file) const {
  if (auto it = given_.find(file); it != given_.end()) return it->second;
  if (!cwd_.empty() && file.size() > cwd_.size() + 1 && file.starts_with(cwd_) && file[cwd_.size()] == '/')
    return file.substr(cwd_.size() + 1);
  return file;
}

// The files in text (a reason, a stack line) as displayPath shows them:
// each file given on the command line as given, one under the working
// directory relative to it.
std::string TextReport::shownPaths(std::string text) const {
  auto replaceAll = [&](const std::string& from, const std::string& to) {
    for (std::size_t at = text.find(from); at != std::string::npos; at = text.find(from, at + to.size()))
      text.replace(at, from.size(), to);
  };
  for (const auto& [file, shown] : given_)
    if (file != shown) replaceAll(file + ":", shown + ":");
  if (!cwd_.empty()) replaceAll(" " + cwd_ + "/", " ");
  return text;
}

// STN-270: the answer as the report shows it: "nothing" (with the believed
// marks, STN-272) or the first allocation, its file as the report shows files.
std::string TextReport::allocationLine(const Verdict& v) const {
  if (v.allocation) return allocationText(*v.allocation, [this](const std::string& p) { return displayPath(p); });
  std::string text = "nothing";
  const char* sep = " (assuming ";
  for (const std::string& a : v.allocationAssumed) {
    text += sep + a;
    sep = ", ";
  }
  return v.allocationAssumed.empty() ? text : text + ")";
}

std::string TextReport::displayLocation(const std::string& location) const {
  const auto column = location.rfind(':');
  if (column == std::string::npos || column == 0) return location;
  const auto line = location.rfind(':', column - 1);
  if (line == std::string::npos) return location;
  return displayPath(location.substr(0, line)) + location.substr(line);
}

void TextReport::where(std::ostream& os, const std::string& file, unsigned line, unsigned column) const {
  os << displayPath(file) << ':' << line << ':' << column << ": ";
}

std::string TextReport::mark(bool color, VerdictStyle style) {
  return Look{color, style}.emojis() ? emoji(Mark::pig) : "";
}

void TextReport::progress(const std::string& what, std::size_t done, std::size_t total) {
  if (!progress_) return;
  std::lock_guard lock(progressMutex_);
  // \r and erase to the end of the line: the line is written over in place.
  err_ << "\r\033[K" << "pork: [" << done << '/' << total << "] " << what << std::flush;
  progressShown_ = true;
}

void TextReport::compilerOutput(const std::string& text) {
  std::lock_guard lock(progressMutex_);
  if (progressShown_) err_ << "\r\033[K";
  progressShown_ = false;
  err_ << text << std::flush;
}

void TextReport::clearProgress() {
  if (!progress_) return;
  std::lock_guard lock(progressMutex_);
  if (progressShown_) err_ << "\r\033[K" << std::flush;
  progressShown_ = false;
}

namespace {
void loanDetails(std::ostream& out, const FunctionFacts& f) {
  if (f.loans) {
    out << "  loans: ";
    if (*f.loans) out << "rejected: " << **f.loans;
    else out << "ok";
    out << (f.rulesRejected ? "; local: rejected\n" : "; local: ok\n");
  }
}

void findingDetails(std::ostream& out, const Verdict& v, bool allFindings) {
  if (allFindings && v.kind == Verdict::Kind::stone)
    for (const std::string& line : v.findings) out << "  finding: " << line << '\n';
  for (const std::string& line : v.flow) out << "  flow: " << line << '\n';
  for (const std::string& line : v.flowOracle) out << "  flow oracle: " << line << '\n';
}
}  // namespace

// Count the same assumption entries as --verdicts-out, before shortening
// class names. A restricted proof must remain visible even at the target.
void TextReport::aiVerdict(const FunctionFacts& f, const Verdict& v, bool reached, std::string text) {
  std::string last;
  for (const auto& a : v.assumptions) {
    auto shown = a.shown();
    if (shown == last) continue;
    ++assumptionCounts_[a.kind];
    last = std::move(shown);
  }
  const bool failedBronze = v.bronze && !v.bronze->empty();
  if (reached && !failedBronze && !v.sizeBound && v.provedFor.empty() && v.assumptions.empty() && stackLine(v).empty() && heapLine(v).empty() &&
      f.requirements.empty() && v.unchecked.empty() && v.flow.empty() && v.flowOracle.empty() && !f.loans)
    return;

  // Keep the first line (a reason can be followed by a trace), including
  // its qualifications. Never fold across levels, bounds or assumptions.
  text = text.substr(0, text.find('\n'));
  if (v.diamond && !v.diamond->proved) {
    // The full detail can include a counterexample after the reason.
    const auto& detail = v.diamond->detail;
    const auto first = detail.substr(0, detail.find('\n'));
    if (!first.empty() && !text.contains(first)) text += ": " + first;
  }
  if (hints_) text += helpSuffix(v);
  std::ostringstream details;
  loanDetails(details, f);
  findingDetails(details, v, allFindings_);

  std::size_t index = aiRows_.size();
  if ((!v.reason.empty() || failedBronze || !v.gold.detail.empty()) && details.view().empty())
    index = aiReasons_.try_emplace(text, index).first->second;
  if (index == aiRows_.size()) {
    if (!details.view().empty()) {
      text += "\n" + details.str();
      text.pop_back();  // writeAiRows supplies the last newline
    }
    aiRows_.push_back({"", std::move(text)});
  }
  auto& row = aiRows_[index];
  if (++row.count <= 5) {
    if (row.count > 1) row.locations += ", ";
    row.locations += displayPath(f.file) + ":" + std::to_string(f.line) + ": " + f.name;
  }
}

void TextReport::writeAiRows() {
  for (const auto& row : aiRows_) {
    if (row.count == 1) out_ << row.locations << ": " << row.verdict;
    else {
      out_ << row.count << " functions: " << row.verdict << " (" << row.locations;
      if (row.count > 5) out_ << ", +" << row.count - 5 << " more";
      out_ << ')';
    }
    out_ << '\n';
  }
}

void TextReport::function(const FunctionFacts& f, const Verdict& v) {
  clearProgress();
  Look look{colorOut_, style_, fullAssumptions_};
  // Only promote the final verdict, after flow and callee checks.
  const bool gold = gold_ && v.kind == Verdict::Kind::silver && v.gold.status == GoldResult::Status::proved;
  const bool diamond = diamond_ && gold && v.diamond && v.diamond->proved;
  VerdictParts p = verdictParts(v, f.requirements, look, gold, diamond);
  if (stackShown(v)) p.rest = shownPaths(p.rest);  // SLV-256: `thread at <file>:<line>`
  if (inductionStats_) {
    loopsSeen_ += v.loopsSeen;
    loopsMatched_ += v.loopsMatched;
    if (v.retriedUnrolled) loopsRetried_ += v.loopsMatched;
    else if (v.kind == Verdict::Kind::silver) loopsInSilver_ += v.loopsMatched;
  }
  using U = Verdict::Uniqueness;
  const char* uniqueness = "not-run";
  switch (v.uniqueness) {
    case U::notRun: break;
    case U::unsupported: uniqueness = "unsupported"; break;
    case U::unique: uniqueness = "at-most-one"; break;
    case U::multiple: uniqueness = "multiple"; break;
    case U::unknown: uniqueness = "unknown"; break;
  }
  for (const Assumption& a : v.assumptions)
    if (trustedField(a)) trustedFields_.insert(a.text);
  // SLV-21: a proof that assumed the contract of a trusted function.
  const bool contracted = std::ranges::any_of(
      v.assumptions, [](const Assumption& a) { return a.kind == AssumptionKind::contract; });
  switch (p.mark) {  // sammanfattningen: högsta nivån
    case Mark::diamond:
      ++diamondCount_;
      [[fallthrough]];
    case Mark::gold:
      ++goldCount_;
      if (v.sizeBound != 0) ++boundedGold_;
      if (contracted) ++contractedGold_;
      if (!v.provedFor.empty()) ++scopedGold_;
      if (v.uniqueness != U::unique) ++notAtMostOneGold_;  // GLD-7
      [[fallthrough]];
    case Mark::silver:
      ++counts_[0];
      if (v.sizeBound != 0 && v.silverVia.empty()) ++boundedSilver_;
      if (contracted) ++contractedSilver_;
      if (!v.silverVia.empty()) ++viaSilver_;
      if (!v.provedFor.empty())
        scopedFunctions_.push_back(f.name + " (" + displayPath(f.file) + ":" + std::to_string(f.line) +
                                   ") proved for " + v.provedFor);
      break;
    case Mark::bronze: ++counts_[1]; break;
    case Mark::stone: ++counts_[2]; break;
    case Mark::trusted: ++counts_[3]; break;
    default: ++counts_[4]; break;
  }
  if (v.kind == Verdict::Kind::stone && !v.reason.empty()) ++notSilverKinds_[notSilverKind(v.reason)];
  if (units_) {
    // Stone or higher; trusted is not (its body is not analysed).
    bool stone = v.isStone();
    auto add = [&](Unit& u) {
      ++u.total;
      if (stone) {
        ++u.stone;
        u.assumptions.insert(v.assumptions.begin(), v.assumptions.end());
      } else {
        u.others.push_back(f.name);
      }
    };
    if (!f.record.empty()) add(classes_[f.record]);
    add(files_[displayPath(f.file)]);
    if (v.kind == Verdict::Kind::notStone && !demotedByCallee(v.reason)) {
      ReasonInfo info = describeReason(v.reason);
      if (!f.record.empty() && info.kind == "field-type" && !info.innerField.empty())
        ++classes_[f.record].fields[info.innerClass + "::" + info.innerField + " (" + info.rule + ")"];
      std::string shape = reasonShape(v.reason);
      // A reason of no known kind is counted with those of the same text.
      ReasonCount& r = reasons_[info.kind == "other" ? "other: " + shape : info.kind];
      ++r.count;
      r.rule = info.rule;
      ++r.shapes[shape];
      ++ownReasons_;
    }
  }
  // SLV-188: what stopped Silver, and how to prove the function past it.
  const std::optional<Limit> limit =
      v.kind == Verdict::Kind::stone && !v.reason.empty() ? limitOf(v.reason, f.name, prover_, v.sizeBound, v.limitHit, v.stop) : std::nullopt;
  if (aiOutput_) {
    if (std::string stack = shownPaths(stackLine(v)); !stack.empty()) {
      for (std::size_t at = stack.find("\n  "); at != std::string::npos; at = stack.find("\n  ", at))
        stack.replace(at, 3, "; ");
      p.rest += "; " + stack;
    }
    if (std::string heap = shownPaths(heapLine(v)); !heap.empty()) p.rest += "; " + heap;
    const bool reached = diamond_ ? diamond : gold_ ? gold : silver_ ? v.kind == Verdict::Kind::silver : v.isStone();
    std::string text = leading(look, p.mark);
    if (p.noAnswer) text += std::string(emoji(Mark::timeout)) + ' ';
    if (look.words()) text += p.word;
    text += !look.words() && p.rest.starts_with(": ") ? p.rest.substr(2) : p.rest;
    if (allocation_ && v.allocationAnswered) text += "; allocates " + allocationLine(v);
    aiVerdict(f, v, reached, std::move(text));
  } else {
    out_ << leading(look, p.mark);
    if (p.noAnswer) out_ << emoji(Mark::timeout) << ' ';  // `🗿 ⏳ a.cpp:3:5: f: stone: not silver: …`
    where(out_, f.file, f.line, f.column);
    out_ << f.name << ':';
    if (look.words()) out_ << ' ' << p.word << p.rest;
    else out_ << (p.rest.starts_with(": ") ? p.rest.substr(1) : p.rest);  // `🗿 parse: not bronze: …`
    if (hints_) out_ << helpSuffix(v);
    if (gold_ && v.kind == Verdict::Kind::silver && v.uniqueness != U::notRun && v.uniqueness != U::unsupported) {
      out_ << "\n  POST return values per input: " << uniqueness;
      if (!v.uniquenessWitness.empty()) {
        std::string_view witness = v.uniquenessWitness;
        if (witness.ends_with('\n')) witness.remove_suffix(1);
        out_ << '\n' << witness;
      }
    }
    if (std::string stack = shownPaths(stackLine(v)); !stack.empty()) out_ << "\n  " << stack;
    if (std::string heap = shownPaths(heapLine(v)); !heap.empty()) out_ << "\n  " << heap;
    // GLD-8: what the guard of a declared exit admits; no level.
    if (gold_ && v.kind == Verdict::Kind::silver) {
      using E = Verdict::ExitGuard;
      switch (v.exitGuard) {
        case E::notAsked: break;
        case E::excludes: out_ << "\n  exit guard: excludes some input"; break;
        case E::always: out_ << "\n  exit guard: holds for every input"; break;
        case E::never: out_ << "\n  exit guard: never holds (the exit is not taken for any allowed input)"; break;
        case E::unknown: out_ << "\n  exit guard: unknown"; break;
      }
    }
    out_ << '\n';
    if (allocation_ && v.allocationAnswered) out_ << "  allocates: " << allocationLine(v) << '\n';  // STN-270
    loanDetails(out_, f);
    if (!v.unchecked.empty()) {
      // SLV-150: what Silver did not check, beyond the model or at all.
      out_ << (notSilverKind(v.reason) == "model limit" ? "  unchecked beyond the model: " : "  unchecked: ");
      for (std::size_t i = 0; i < v.unchecked.size(); ++i) out_ << (i == 0 ? "" : ", ") << v.unchecked[i];
      out_ << '\n';
    }
    if (limit) out_ << "  limit: " << limitText(*limit) << '\n';
    if (hints_ && inductionStats_ && v.safetyTimedOut && p.unanswered) {
      unsigned missed = v.loopsSeen - v.loopsMatched;
      if (missed)
        out_ << "  induction: " << missed << (missed == 1 ? " loop did" : " loops did")
             << " not match an induction form in this function. Try isolating the loop in a helper with a contract.\n";
      else if (v.loopsMatched && v.retriedUnrolled)
        out_ << "  induction: the proof matched a loop form but needed an unrolled retry. "
                "Try isolating the loop in a helper with a contract.\n";
      else if (!v.unmatchedCallee.empty())
        out_ << "  induction: a loop in " << v.unmatchedCallee
             << " did not match an induction form. Try a contract on that function.\n";
    }
    findingDetails(out_, v, allFindings_);
    if (v.diamond) {
      const auto& d = *v.diamond;
      out_ << "  equivalent to " << d.binding.name << " [" << d.binding.reference << "] at "
           << displayLocation(d.binding.location) << ", domain " << d.domain << ", " << d.status << '\n';
      for (const auto& h : d.shared) out_ << "  shared helper " << h << '\n';
      if (!d.detail.empty() && !v.reason.contains(d.detail)) out_ << "  " << d.detail << '\n';
      if (gold && v.sizeBound && !v.silverVia.empty())
        out_ << "  note: Silver for every length via PORK_EQUIVALENT(" << v.silverVia << ") (DIA-8)\n";
    }
    if (!v.modelInputs.empty()) out_ << "  counterexample (scalar inputs in Silver's model):\n" << v.modelInputs;
  }
  if (json_ != nullptr) {
    VerdictParts plain = verdictParts(v, f.requirements, Look{false, style_, true}, gold, diamond);
    if (stackShown(v)) plain.rest = shownPaths(plain.rest);
    std::ostringstream loc;
    where(loc, f.file, f.line, f.column);
    std::string at = loc.str();
    at = at.substr(0, at.size() - 2);  // without the ": " after the column
    const std::string_view level = levelWord(diamond                         ? LevelName::diamond
                                             : plain.mark == Mark::gold    ? LevelName::gold
                                             : plain.mark == Mark::silver  ? LevelName::silver
                                             : plain.mark == Mark::bronze  ? LevelName::bronze
                                             : plain.mark == Mark::stone   ? LevelName::stone
                                             : plain.mark == Mark::trusted ? LevelName::trusted
                                                                           : LevelName::notStone);
    std::string rest = plain.rest.starts_with(": ") ? plain.rest.substr(2) : plain.rest;
    *json_ << "{\"name\": " << jsonString(f.name) << ", \"loc\": " << jsonString(at) << ", \"level\": \"" << level
           << "\", \"verdict\": " << jsonString(plain.word + plain.rest) << ", \"size_bound\": " << v.sizeBound
           << ", \"proved_for\": " << jsonString(v.provedFor) << ", \"silver_via\": " << jsonString(v.silverVia)
           << ", \"declared_proved_for\": " << jsonString(f.c && *f.c ? (*f.c)->proofDomain : "")
           << ", \"exit_type\": " << jsonString(v.provedExitType)
           << ", \"exit_guard\": " << jsonString(v.provedExitGuard)
           << (v.stackFrom.empty() ? std::string()
                                   : ", \"stack_bound\": " + (v.stackBound ? std::to_string(*v.stackBound) : std::string("null")) +
                                         ", \"stack_unknown\": " +
                                         (stackShown(v) && !v.stackBound ? jsonString(v.stackUnknown)
                                                                         : std::string("null")) +
                                         ", \"threads\": " + threadsJson(v, [&](const std::string& at) { return shownPaths(" " + at).substr(1); }))
           << (!heap_ ? std::string()
                      : ", \"heap_bound\": " + (v.heapShown && v.heapBound ? std::to_string(*v.heapBound) : std::string("null")) +
                            ", \"heap_unknown\": " +
                            (v.heapShown && !v.heapBound ? jsonString(shownPaths(" " + v.heapUnknown).substr(1))
                                                         : std::string("null")))
           << ", \"no_answer\": " << (plain.unanswered ? "true" : "false");
    if (allocation_ && v.allocationAnswered) {
      *json_ << ", \"allocates\": "
             << jsonString(v.allocation ? allocationText(*v.allocation, [this](const std::string& p) { return displayPath(p); })
                                        : "nothing")
             << ", \"allocates_assuming\": [";
      const char* sep = "";
      for (const std::string& a : v.allocationAssumed) {
        *json_ << sep << jsonString(a);
        sep = ", ";
      }
      *json_ << "]";
    }
    *json_ << ", \"assuming\": [";
    const char* sep = "";
    // Each text once, as the full form shows it; the kind from the text,
    // not from what a trusted function declares after it.
    std::string last;
    for (const Assumption& a : v.assumptions) {
      std::string shown = a.shown();
      if (shown == last) continue;
      *json_ << sep << "{\"text\": " << jsonString(shown) << ", \"kind\": \"" << kindName(a.kind)
             << "\", \"source\": \"" << sourceName(a.source) << "\"}";
      sep = ", ";
      last = std::move(shown);
    }
    *json_ << "], \"derived\": [";
    sep = "";
    for (const std::string& a : v.derived) {
      *json_ << sep << jsonString(a);
      sep = ", ";
    }
    *json_ << "]";
    if (v.diamond) {
      const auto& d = *v.diamond;
      *json_ << ", \"diamond\": {\"reference\": " << jsonString(d.binding.name)
             << ", \"usr\": " << jsonString(d.binding.reference) << ", \"location\": " << jsonString(displayLocation(d.binding.location))
             << ", \"domain\": " << jsonString(d.domain) << ", \"status\": " << jsonString(d.status)
             << ", \"proved\": " << (d.proved ? "true" : "false") << ", \"detail\": " << jsonString(d.detail)
             << ", \"shared\": [";
      sep = "";
      for (const auto& helper : d.shared) {
        *json_ << sep << jsonString(helper);
        sep = ", ";
      }
      *json_ << "]}";
    }
    // What is under the verdict line, and in its parentheses, as fields.
    if (v.kind == Verdict::Kind::stone && !v.reason.empty())
      *json_ << ", \"not_silver\": " << jsonString(notSilverKind(v.reason));
    *json_ << ", \"findings\": [";
    sep = "";
    if (v.kind == Verdict::Kind::stone)
      for (const Verdict::FindingPart& part : v.findingParts) {
        *json_ << sep << "{\"file\": " << jsonString(part.file.empty() ? "" : displayPath(part.file))
               << ", \"line\": " << part.line << ", \"text\": " << jsonString(part.text)
               << ", \"kind\": " << jsonString(notSilverKind(part.text));
        if (!part.advice.empty()) *json_ << ", \"advice\": " << jsonString(part.advice);
        if (std::string id = helpFor(part.text); !id.empty()) *json_ << ", \"help\": " << jsonString(id);
        *json_ << "}";
        sep = ", ";
      }
    *json_ << "], \"unchecked\": [";
    sep = "";
    for (const std::string& u : v.unchecked) {
      *json_ << sep << jsonString(u);
      sep = ", ";
    }
    *json_ << "], \"help\": [";
    sep = "";
    for (const std::string& id : helpIds(v)) {
      *json_ << sep << jsonString(id);
      sep = ", ";
    }
    *json_ << "]";
    if (!v.modelInputs.empty()) {
      *json_ << ", \"model_inputs\": [";
      sep = "";
      std::istringstream lines(v.modelInputs);
      for (std::string line; std::getline(lines, line);) {
        const auto from = line.find_first_not_of(' ');
        if (from == std::string::npos) continue;
        *json_ << sep << jsonString(line.substr(from));
        sep = ", ";
      }
      *json_ << "]";
    }
    if (limit) {
      *json_ << ", \"limit\": {\"phase\": " << jsonString(limit->phase) << ", \"tool\": " << jsonString(limit->tool)
             << ", \"kind\": " << jsonString(limit->kind) << ", \"value\": " << limit->value
             << ", \"unit\": " << jsonString(limit->unit) << ", \"option\": " << jsonString(limit->option)
             << ", \"rerun\": " << jsonString(limit->rerun) << "}";
    }
    if (gold_) {
      const char* status = "not-run";
      if (!f.declaresPost && !v.diamond) status = "no-post";
      else if (v.kind != Verdict::Kind::silver) status = "not-silver";
      else if (gold) status = "proved";
      else if (v.gold.status == GoldResult::Status::nonrestricting) status = "nonrestricting";
      else if (v.gold.status == GoldResult::Status::unknown) status = "unknown";
      *json_ << ", \"gold\": " << jsonString(status);
      *json_ << ", \"return_uniqueness\": " << jsonString(uniqueness);
      if (!v.uniquenessWitness.empty()) *json_ << ", \"return_witness\": " << jsonString(v.uniquenessWitness);
      // GLD-8: only with --gold, only for a proved declared exit.
      if (v.kind == Verdict::Kind::silver && v.exitGuard != Verdict::ExitGuard::notAsked) {
        using E = Verdict::ExitGuard;
        const char* restricts = v.exitGuard == E::always ? "no" : v.exitGuard == E::unknown ? "unknown" : "yes";
        *json_ << ", \"exit_guard_restricts\": " << jsonString(restricts);
        if (v.exitGuard == E::never) *json_ << ", \"exit_guard_never\": true";
      }
    }
    *json_ << "}\n";
  }
}

void TextReport::proofFinished(const FunctionFacts& f, const ProofResult& answer) {
  if (json_ == nullptr) return;
  std::ostringstream loc;
  where(loc, f.file, f.line, f.column);
  std::string at = loc.str();
  at = at.substr(0, at.size() - 2);  // without the ": " after the column
  const char* result = !answer ? "no answer" : answer->empty() ? "no error" : "error";
  std::lock_guard lock(jsonMutex_);
  *json_ << "{\"event\": \"proof\", \"name\": " << jsonString(f.name) << ", \"loc\": " << jsonString(at)
         << ", \"result\": \"" << result << "\"}" << std::endl;  // flushed: read while the run goes on
}

void TextReport::strayRequirement(const StrayRequirement& s) {
  clearProgress();
  Look look{colorErr_, style_};
  err_ << leading(look, Mark::error);
  where(err_, s.file, s.line, s.column);
  err_ << keyword(look, "error:") << "PORK_DEPENDS in " << s.where << ' ' << s.problem
       << '\n';
}

void TextReport::violation(const FunctionFacts& f, const Verdict& v) {
  clearProgress();
  Look look{colorErr_, style_};
  if (v.bronze && !v.bronze->empty()) {  // BRZ-6
    err_ << leading(look, Mark::error);
    where(err_, f.file, f.line, f.column);
    err_ << keyword(look, "error:") << "'" << f.name << "' does not meet PORK_DEPENDS: " << *v.bronze
         << '\n';
  }
  if (f.noAlloc && v.kind != Verdict::Kind::trusted && (!v.allocationAnswered || v.allocation)) {  // STN-272
    err_ << leading(look, Mark::error);
    where(err_, f.file, f.line, f.column);
    err_ << keyword(look, "error:") << "'" << f.name << "' is marked PORK_NO_ALLOC but "
         << (v.allocationAnswered ? "allocates: " + allocationLine(v) : std::string("is not Stone")) << '\n';
  }
  if (!f.required || v.isStone()) return;  // annars bara PORK_DEPENDS-kravet
  err_ << leading(look, Mark::error);
  where(err_, f.file, f.line, f.column);
  err_ << keyword(look, "error:") << "'" << f.name << "' is marked pork::stone but is "
       << verdictText(v, f.requirements, colorErr_, fullAssumptions_);
  if (v.kind == Verdict::Kind::trusted) err_ << " (body not analysed)";
  err_ << '\n';
}

void TextReport::warning(const Warning& w) {
  if (aiOutput_) return;
  clearProgress();
  Look look{colorErr_, style_};
  err_ << leading(look, Mark::warning);
  where(err_, w.file, w.line, w.column);
  err_ << keyword(look, "warning:") << w.message << '\n';
}

// A hint (`a.cpp:12:5: note: ... [HLP-FAST-BREAK-1]`); none with --hints=no.
void TextReport::note(const Warning& n) {
  if (aiOutput_ || !hints_) return;
  clearProgress();
  Look look{colorErr_, style_};
  where(err_, n.file, n.line, n.column);
  err_ << keyword(look, "note:") << n.message << '\n';
}

// En varning från pork själv, utan plats (en trust-post utan verkan).
void TextReport::notice(const std::string& message) {
  if (aiOutput_) return;
  clearProgress();
  Look look{colorErr_, style_};
  err_ << leading(look, Mark::warning) << "pork: " << keyword(look, "warning:") << message << '\n';
}

void TextReport::error(const std::string& message) {
  clearProgress();
  err_ << porkPrefix(colorErr_, style_) << message << '\n';
}

void TextReport::noAnswer(const std::vector<std::string>& names) { noAnswer_ = names; }

// --summary=units: one line per class or file, wholly Stone first, then by
// the share of functions that reached Stone, then by name. A wholly Stone
// unit shows what its functions assume, as a verdict line does; one that
// lacks a single function names it.
void TextReport::units(const char* what, const std::map<std::string, Unit>& units) {
  if (units.empty()) return;
  Look look{colorOut_, style_, fullAssumptions_};
  std::string pig = mark(colorOut_, style_);
  const std::string lead = pig.empty() ? "pork:" : pig;
  std::vector<const std::pair<const std::string, Unit>*> order;
  unsigned whole = 0;
  unsigned widest = 0;
  for (const auto& entry : units) {
    order.push_back(&entry);
    whole += entry.second.stone == entry.second.total ? 1 : 0;
    widest = std::max(widest, entry.second.total);
  }
  std::stable_sort(order.begin(), order.end(), [](const auto* a, const auto* b) {
    // a.stone / a.total > b.stone / b.total, without division.
    return std::uint64_t{a->second.stone} * b->second.total > std::uint64_t{b->second.stone} * a->second.total;
  });
  out_ << lead << ' ' << what << ": " << whole << " of " << units.size() << " wholly stone\n";
  // The mark of a wholly Stone unit, and as many spaces (in columns) for one
  // that is not: 🗿 is two columns wide.
  std::string tag;
  std::size_t tagWidth = 0;
  if (look.emojis()) {
    tag = emoji(Mark::stone);
    tagWidth = 2;
  }
  if (look.words()) {
    tag += std::string(tag.empty() ? "" : " ") + paint(look.color, kGreen, std::string(levelWord(LevelName::stone)));
    tagWidth += (tagWidth == 0 ? 0 : 1) + 5;
  }
  const std::size_t digits = std::to_string(widest).size();
  auto pad = [](std::string s, std::size_t width) { return std::string(width > s.size() ? width - s.size() : 0, ' ') + s; };
  for (const auto* entry : order) {
    const Unit& u = entry->second;
    bool all = u.stone == u.total;
    std::string count = pad(std::to_string(u.stone), digits) + "/" + std::to_string(u.total);
    out_ << lead << "  " << (all ? tag : std::string(tagWidth, ' ')) << ' ' << count
         << std::string(2 * digits + 1 - count.size() + 2, ' ') << entry->first;
    if (all) {
      const char* sep = "; assuming ";
      for (const auto& a : look.fullAssumptions ? fullAssumptions(u.assumptions) : shortAssumptions(u.assumptions)) {
        out_ << sep << a;
        sep = ", ";
      }
    } else if (auto field = std::find_if(u.fields.begin(), u.fields.end(),
                                         [&](const auto& f) { return f.second > u.total / 2; });
               field != u.fields.end()) {
      // Only a strict majority can be unique without breaking ties.
      out_ << "; " << (field->second == u.total ? "all" : std::to_string(field->second))
           << " blocked by field " << field->first;
    } else if (u.others.size() == 1) {
      out_ << "; all but " << u.others.front();
    }
    out_ << '\n';
  }
}

// --summary=units: the three most common kinds of not-stone reason among
// the functions' own (a callee's passed on is not counted), each with its
// rule and its most common text, names left out.
void TextReport::commonReasons() {
  if (ownReasons_ == 0) return;
  std::string pig = mark(colorOut_, style_);
  const std::string lead = pig.empty() ? "pork:" : pig;
  std::vector<const std::pair<const std::string, ReasonCount>*> order;
  for (const auto& entry : reasons_) order.push_back(&entry);
  std::stable_sort(order.begin(), order.end(),
                   [](const auto* a, const auto* b) { return a->second.count > b->second.count; });
  constexpr std::size_t kShown = 3;
  out_ << lead << " reasons: " << ownReasons_ << " own not-stone " << (ownReasons_ == 1 ? "reason" : "reasons");
  if (order.size() > kShown) {
    out_ << ", the " << kShown << " most common of " << order.size() << " kinds";
    order.resize(kShown);
  }
  out_ << '\n';
  const std::size_t digits = std::to_string(order.front()->second.count).size();
  for (const auto* entry : order) {
    const ReasonCount& r = entry->second;
    const std::string* shape = nullptr;
    unsigned most = 0;
    for (const auto& [text, n] : r.shapes)
      if (n > most) {
        most = n;
        shape = &text;
      }
    std::string count = std::to_string(r.count);
    // A kind is named with its rule; a text of no known kind stands alone.
    std::string kind = entry->first.starts_with("other: ") ? "" : entry->first;
    std::string rule = r.rule == "?" ? "" : r.rule;
    std::string label = kind.empty() ? rule : rule.empty() ? kind : kind + " (" + rule + ")";
    out_ << lead << "  " << std::string(digits - count.size(), ' ') << count << "  "
         << (label.empty() ? "" : label + ": ") << *shape << '\n';
  }
}

namespace {
// The summary's levels and the Shield verdict, in the order of Badge,
// which is that of LevelName (core/Levels.hpp) with the Shield mark last.
constexpr bool sameOrder(TextReport::Badge badge, LevelName level) {
  return static_cast<int>(badge) == static_cast<int>(level);
}
static_assert(sameOrder(TextReport::Badge::stone, LevelName::stone) &&
              sameOrder(TextReport::Badge::bronze, LevelName::bronze) &&
              sameOrder(TextReport::Badge::silver, LevelName::silver) &&
              sameOrder(TextReport::Badge::gold, LevelName::gold) &&
              sameOrder(TextReport::Badge::diamond, LevelName::diamond) &&
              sameOrder(TextReport::Badge::trusted, LevelName::trusted) &&
              sameOrder(TextReport::Badge::notStone, LevelName::notStone) &&
              static_cast<std::size_t>(TextReport::Badge::shield) == kLevels.size());
std::string word(int level) { return std::string(levelWord(static_cast<LevelName>(level))); }
constexpr const char* kColours[] = {kGreen, kGreen, kGreen, kGreen, kGreen, kYellow, kRed};
constexpr Mark kMarks[] = {Mark::stone,   Mark::bronze,  Mark::silver,   Mark::gold,
                           Mark::diamond, Mark::trusted, Mark::notStone, Mark::shield};
}  // namespace

std::string TextReport::leadingMark(bool color, VerdictStyle style, Badge badge) {
  return leading(Look{color, style}, kMarks[static_cast<int>(badge)]);
}

void TextReport::summary(std::ostream& out, bool color, VerdictStyle style, unsigned total,
                         const std::array<SummaryCount, 7>& levels, const std::string& suffix) {
  Look look{color, style};
  std::string pig = mark(color, style);
  out << (pig.empty() ? "pork:" : pig) << ' ' << total << (total == 1 ? " function" : " functions") << ':';
  if (look.emojis()) {
    // With emojis one level a line, under the pig, its emoji first
    // (`🥈 22 silver`); with --verdict=emoji without the word.
    out << '\n';
    for (int i = 0; i < 7; ++i) {
      if (!levels[i].shown) continue;
      out << emoji(kMarks[i]) << ' ' << levels[i].reached;
      if (look.words()) out << ' ' << paint(color, kColours[i], word(i));
      out << levels[i].note << (i == 6 ? suffix : "") << '\n';
    }
  } else {
    const char* sep = " ";
    for (int i = 0; i < 7; ++i) {
      if (!levels[i].shown) continue;
      out << sep << levels[i].reached << ' ' << paint(color, kColours[i], word(i)) << levels[i].note;
      sep = ", ";
    }
    out << suffix << '\n';
  }
}

// SLV-89: sist, vilka som inte fick något svar och hur de prövas var för sig.
void TextReport::finish() {
  clearProgress();
  if (aiOutput_) writeAiRows();
  // The summary: per level the functions that reached it or a higher one
  // (Gold also counts towards Silver, Bronze and Stone),
  // and Diamond, then trusted and not-stone. Always show not-stone and,
  // when requested, Gold and Diamond, even with zero functions. Never starts with
  // file:line:column.
  unsigned total = counts_[0] + counts_[1] + counts_[2] + counts_[3] + counts_[4];
  if (summary_ && units_ && total > 0) {
    units("classes", classes_);
    units("files", files_);
    commonReasons();
  }
  if (summary_ && total > 0) {
    // Gold is also counted in Silver, and Diamond in Gold.
    const unsigned reached[] = {counts_[0] + counts_[1] + counts_[2], counts_[0] + counts_[1],
                                counts_[0], goldCount_, diamondCount_, counts_[3], counts_[4]};
    // SLV-89: the silver line counts the proved functions only; those the
    // prover gave no answer for are counted and named on the 🚨 line.
    auto note = [&](int i) {
      const unsigned bounded = i == 2 ? boundedSilver_ : i == 3 ? boundedGold_ : 0;
      const unsigned scoped = i == 2 ? static_cast<unsigned>(scopedFunctions_.size()) : i == 3 ? scopedGold_ : 0;
      std::string text;
      if (bounded) text += " (" + std::to_string(bounded) + " of them only up to a size bound)";
      if (scoped) text += " (" + std::to_string(scoped) + " of them only under PORK_PROVED_FOR)";
      if (const unsigned c = i == 2 ? contractedSilver_ : i == 3 ? contractedGold_ : 0)
        text += " (" + std::to_string(c) + " of them assuming a trusted contract)";
      if (i == 2 && viaSilver_) text += " (" + std::to_string(viaSilver_) + " of them via PORK_EQUIVALENT)";
      // GLD-7: Gold says the postcondition excludes some result, not that it
      // fixes one; those not shown at-most-one (GLD-5) are counted.
      if (i == 3 && notAtMostOneGold_)
        text += " (" + std::to_string(notAtMostOneGold_) + " of them not shown at-most-one)";
      if (i == 5 && !trustedFields_.empty())  // STN-257
        text += " (and " + std::to_string(trustedFields_.size()) +
                (trustedFields_.size() == 1 ? " trusted field)" : " trusted fields)");
      return text;
    };
    auto shown = [&](int i) {
      return reached[i] != 0 || i == 6 || (gold_ && i == 3) || (diamond_ && i == 4) || (i == 5 && !trustedFields_.empty());
    };
    std::array<SummaryCount, 7> levels;
    for (int i = 0; i < 7; ++i) levels[i] = {reached[i], note(i), shown(i)};
    std::string tail;
    if (aiOutput_) {
      tail = "; assumptions:";
      for (auto kind : {AssumptionKind::trusted, AssumptionKind::io, AssumptionKind::bound, AssumptionKind::unknown,
                        AssumptionKind::contract, AssumptionKind::derived})
        tail += " " + std::string(kindName(kind)) + "=" + std::to_string(assumptionCounts_[kind]);
    }
    summary(out_, colorOut_, style_, total, levels, tail);
  }
  if (summary_ && inductionStats_)
    err_ << "pork: silver: induction: " << loopsMatched_ << " of " << loopsSeen_
         << (loopsSeen_ == 1 ? " loop" : " loops") << " matched a form, " << loopsInSilver_ << " in Silver functions without an unrolled retry, "
         << loopsRetried_ << " retried by unrolling\n";
  if (!aiOutput_ && summary_ && !scopedFunctions_.empty()) {
    out_ << "  Outside the following ranges the proof gives no guarantee.\n";
    for (const auto& entry : scopedFunctions_) out_ << "    " << entry << '\n';
  }
  // STN-198: without --silver, what Stone leaves to Silver, once. On err,
  // so --summary=no (which drops the line on out) leaves it.
  if (!silver_ && prover_ == "esbmc-cpp")
    err_ << "pork: experimental ESBMC C++ diagnostics only. No Silver verdicts are issued.\n";
  else if (!silver_ && counts_[0] + counts_[1] + counts_[2] > 0)
    err_ << "pork: stone checks lifetimes, loans and ownership, not values: index bounds, overflow, division by "
            "zero and other run-time errors are checked by --silver\n";
  if (aiOutput_) return;
  // SLV-149: the functions that are not silver, per kind of answer:
  // `pork: silver: 5 not silver: 2 errors, 1 model limit, 2 no answer`.
  if (summary_ && !notSilverKinds_.empty()) {
    unsigned all = 0;
    std::string parts;
    for (const std::string& k : notSilverKinds()) {
      auto it = notSilverKinds_.find(k);
      if (it == notSilverKinds_.end()) continue;
      all += it->second;
      bool plural = it->second != 1 && (k == "error" || k == "contradiction" || k == "model limit" || k == "callee");
      parts += (parts.empty() ? "" : ", ") + std::to_string(it->second) + " " + k + (plural ? "s" : "");
    }
    err_ << "pork: silver: " << all << " not silver: " << parts << '\n';
  }
  const std::vector<std::string>& names = noAnswer_;
  if (names.empty()) return;
  constexpr std::size_t kShown = 10;
  // 🚨: the line to look at. In bold yellow, not red: no answer is not a
  // finding (⏳ marks each verdict line).
  if (Look{colorErr_, style_}.emojis()) err_ << emoji(Mark::unanswered) << ' ';
  // `9 of the 164 functions`: of all the functions the report counts.
  std::string count = std::to_string(names.size()) +
                      (total >= names.size() && total > 0
                           ? (total == 1 ? std::string(" of 1 function") : " of the " + std::to_string(total) + " functions")
                           : (names.size() == 1 ? " function" : " functions")) +
                      " got no answer within the limits";
  err_ << "pork: silver: " << (colorErr_ ? std::string(kBold) + kYellow + count + kReset : count) << ": ";
  for (std::size_t i = 0; i < names.size() && i < kShown; ++i) err_ << (i == 0 ? "" : ", ") << names[i];
  if (names.size() > kShown) err_ << " (+" << names.size() - kShown << " more)";
  err_ << "\npork: silver: prove one alone with more time or memory: --silver-function=" << names.front()
       << " --silver-effort=thorough (or raise --silver-timeout, --silver-budget or --silver-memory)\n";
}

}  // namespace pork
