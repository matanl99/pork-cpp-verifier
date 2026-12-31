#include "ShieldReport.hpp"

#include <llvm/ADT/StringExtras.h>
#include <llvm/Support/JSON.h>

#include <array>

namespace pork::shield {
using namespace llvm::json;

std::string label(Level level) { return std::string(levelWord(levelName(level))); }

std::string leading(bool color, TextReport::Badge badge) {
  return TextReport::leadingMark(color, VerdictStyle::both, badge);
}

namespace {
// A row's status is a level's word; the badges are in the order of LevelName.
TextReport::Badge badgeOf(const std::string& status) {
  return static_cast<TextReport::Badge>(levelNamed(status).value_or(LevelName::notStone));
}

std::string counted(std::size_t n, const char* what) {
  return ", " + std::to_string(n) + " " + what + (n == 1 ? "" : "s");
}

// The Shield verdict of the executable: `🛡️ Shield: gold`, or with trust
// `🛡️ Shield: stone, 1 trusted function, 1 declared effect`.
void verdictLine(std::ostream& os, bool color, const ShieldResult& r) {
  os << leading(color, TextReport::Badge::shield) << kShieldPrefix << (r.level ? label(*r.level) : std::string(kShieldNoLevel))
     << (r.level ? trustCounts(r) : "") << '\n';
}

Array strings(const auto& range) { return Array(std::vector<std::string>(range.begin(), range.end())); }
}  // namespace

std::string trustCounts(const ShieldResult& r) {
  std::string trust;
  if (!r.trustedFunctions.empty()) trust += counted(r.trustedFunctions.size(), "trusted function");
  if (!r.trustedFields.empty()) trust += counted(r.trustedFields.size(), "trusted field");
  if (!r.declaredEffects.empty()) trust += counted(r.declaredEffects.size(), "declared effect");
  if (!r.contracts.empty()) trust += counted(r.contracts.size(), "trusted contract");
  if (r.std) {
    if (!r.libraryCalls.empty()) trust += counted(r.libraryCalls.size(), "library function");
    trust += ", assuming " + llvm::join(r.std->versions, ", ");
  }
  return trust;
}

void writeText(std::ostream& os, const ShieldResult& r, bool color) {
  // The verdict stands first, where it has always been, and again last,
  // after the summary, where the reader of a long report looks.
  verdictLine(os, color, r);
  os << "  artifact: " << r.artifact << '\n';
  if (r.library)
    os << "  library: " << r.archive << ", " << r.interfaceFunctions << " interface function"
       << (r.interfaceFunctions == 1 ? "" : "s") << ", linked by its clients\n";
  for (const auto& name : r.trustedFunctions) os << "  trusted function: " << name << '\n';
  for (const auto& name : r.trustedFields) os << "  trusted field: " << name << '\n';
  for (const auto& [name, effect] : r.declaredEffects) os << "  declared effect: " << name << ": " << effect << '\n';
  for (const auto& [name, file] : r.contracts)
    os << "  trusted contract: " << name << " ("
       << (file ? file->file + " sha256 " + file->sha256 : std::string("unknown file")) << ")\n";
  if (r.std)
    os << "  standard library: " << llvm::join(r.std->versions, ", ") << " ("
       << (r.library ? std::string("linked by the client")
                     : std::to_string(r.std->members.size()) + " archive members and startup objects")
       << (!r.std->implementation.empty()
               ? ", " + std::to_string(r.std->implementation.size()) + " functions reached from the library functions"
               : "")
       << ")\n";
  for (const auto& [name, callers] : r.libraryCalls)
    os << "  library function: " << name << " (called by " << llvm::join(callers, ", ") << ")\n";
  for (const auto& [file, sha256] : r.trustFiles) os << "  trust file: " << file << " sha256 " << sha256 << '\n';
  for (const auto& item : r.external) os << "  external: " << item << '\n';
  for (const auto& item : r.specification) os << "  specification: " << item << '\n';
  for (const auto& item : r.unused) os << "  unused: " << item << '\n';
  for (const auto& gap : r.gaps) os << "  " << gap << '\n';
  // The summary as in an ordinary run: per level the product functions that
  // reached it or a higher one, then trusted and not-stone.
  std::array<TextReport::SummaryCount, 7> levels;
  unsigned bounded[2] = {0, 0}, scoped[2] = {0, 0}, contracted[2] = {0, 0};
  for (const auto& row : r.rows) {
    using B = TextReport::Badge;
    const B badge = badgeOf(row.status);
    if (badge == B::trusted || badge == B::notStone) {
      ++levels[static_cast<int>(badge)].reached;
    } else {
      for (B b : {B::stone, B::bronze, B::silver, B::gold, B::diamond})
        if (static_cast<int>(b) <= static_cast<int>(badge)) ++levels[static_cast<int>(b)].reached;
      if (badge == B::silver || badge == B::gold) {
        const int k = badge == B::gold ? 1 : 0;
        if (row.sizeBound) ++bounded[k];
        if (!row.provedFor.empty()) ++scoped[k];
        if (row.assumesContract) ++contracted[k];
      }
    }
    os << "  " << leading(color, badge) << row.object << " " << row.name << ": " << row.status
       << (row.exitType.empty() ? "" : " (throws " + row.exitType + " if " + row.exitGuard + ")")
       << (row.limiting ? " (limiting)" : "") << (row.interface ? " (interface)" : "") << '\n';
    if (!row.provedFor.empty()) os << "    proved for " << row.provedFor << '\n';
    if (row.sizeBound) os << "    up to " << row.sizeBound << " elements\n";
    if (!row.reason.empty()) os << "    " << row.reason << '\n';
    if (!row.goldDetail.empty()) os << "    " << row.goldDetail << '\n';
    if (row.flow && !row.flow->empty()) os << "    " << *row.flow << '\n';
    if (row.trusted && row.definitionText) os << "    definition sha256 " << *row.definitionText << '\n';
    if (row.trusted && row.declaredEffect) os << "    declares " << *row.declaredEffect << '\n';
    if (row.uncovered)
      for (const auto& s : *row.uncovered)
        os << "    calls " << s << ", which the analysis of " << row.name << " did not see (SHD-15)\n";
    if (row.unlisted)
      for (const auto& s : *row.unlisted)
        os << "    reaches " << s << ", code of the project that is no product function (SHD-15)\n";
    for (const auto& p : row.preconditions) os << "    requires " << p << '\n';
    for (const auto& a : row.assumptions) os << "    assumes " << a << '\n';
  }
  for (const auto& f : r.runtime)
    os << "  " << leading(color, TextReport::Badge::silver) << f.object << " " << f.usr << ": silver"
       << (f.limiting ? " (limiting)" : "") << "\n    pork runtime, proved for every length: " << f.proved
       << "\n    not Stone: " << f.notStone << '\n';
  // Counted: the product's functions; pork's runtime is not product code.
  unsigned total = 0;
  for (int i : {0, 5, 6}) total += levels[i].reached;
  for (int k = 0; k < 2; ++k) {
    std::string& note = levels[2 + k].note;
    if (bounded[k]) note += " (" + std::to_string(bounded[k]) + " of them only up to a size bound)";
    if (scoped[k]) note += " (" + std::to_string(scoped[k]) + " of them only under PORK_PROVED_FOR)";
    if (contracted[k]) note += " (" + std::to_string(contracted[k]) + " of them assuming a trusted contract)";
  }
  for (int i = 0; i < 7; ++i)
    levels[i].shown = levels[i].reached != 0 || i == 6 || (i == 3 && atLeast(r.top, LevelName::gold)) ||
                      (i == 4 && r.top == LevelName::diamond);
  TextReport::summary(os, color, VerdictStyle::both, total, levels);
  // SHD-18: the product functions whose rows carry a proved declared exit.
  bool exitsShown = false;
  for (const auto& row : r.rows) {
    if (row.exitType.empty()) continue;
    if (!exitsShown) os << "declared exits:\n";
    exitsShown = true;
    os << "  " << row.name << ": throws " << row.exitType << " if " << row.exitGuard << '\n';
    if (row.interface)
      os << "    interface: the client's call must handle or propagate it unless it proves the guard false "
            "(SLV-246)\n";
  }
  verdictLine(os, color, r);
}

void writeJson(llvm::raw_ostream& os, const ShieldResult& r) {
  Object out{{"artifact", r.artifact}, {"complete", r.complete},
             {"level", r.level ? Value(label(*r.level)) : Value(nullptr)}};
  if (r.library) {
    out["product"] = "library";
    out["archive"] = r.archive;
  }
  if (r.std) {
    Array calls;
    for (const auto& [name, callers] : r.libraryCalls) calls.push_back(Object{{"name", name}, {"callers", strings(callers)}});
    out["std"] = Object{{"library", r.std->library},          {"versions", strings(r.std->versions)},
                        {"members", strings(r.std->members)}, {"functions", std::move(calls)},
                        {"implementation", strings(r.std->implementation)}};
  }
  Array trustFiles;
  for (const auto& [file, sha256] : r.trustFiles) trustFiles.push_back(Object{{"file", file}, {"sha256", sha256}});
  out["trust_files"] = std::move(trustFiles);
  Array effects, contracts;
  for (const auto& [name, effect] : r.declaredEffects) effects.push_back(Object{{"name", name}, {"effect", effect}});
  for (const auto& [name, file] : r.contracts)
    contracts.push_back(Object{{"name", name}, {"file", file ? file->file : ""},
                               {"sha256", file ? Value(file->sha256) : Value(nullptr)}});
  out["trusted"] = Object{{"functions", strings(r.trustedFunctions)}, {"fields", strings(r.trustedFields)},
                          {"effects", std::move(effects)}, {"contracts", std::move(contracts)}};
  out["external"] = strings(r.external);
  out["specification"] = strings(r.specification);
  out["unused"] = strings(r.unused);
  out["gaps"] = strings(r.gaps);
  Array functions;
  for (const auto& row : r.rows) {
    Object o{{"name", row.name}, {"usr", row.usr}, {"object", row.object}, {"build", row.build},
             {"level", row.status}, {"limiting", row.limiting}, {"size_bound", row.sizeBound},
             {"proved_for", row.provedFor}, {"preconditions", strings(row.preconditions)},
             {"assumptions", strings(row.assumptions)}, {"reason", row.reason}, {"gold_detail", row.goldDetail},
             {"flow_declared", row.flow.has_value()}, {"flow_error", row.flow.value_or("")}};
    if (r.library) o["interface"] = row.interface;
    if (!row.exitType.empty()) o["exit"] = Object{{"type", row.exitType}, {"guard", row.exitGuard}};
    if (row.uncovered) o["uncovered"] = strings(*row.uncovered);
    if (row.unlisted) o["unlisted"] = strings(*row.unlisted);
    if (row.trusted) {
      o["body_sha256"] = row.definitionText ? Value(*row.definitionText) : Value(nullptr);
      o["declared_effect"] = row.declaredEffect ? Value(*row.declaredEffect) : Value(nullptr);
    }
    functions.push_back(std::move(o));
  }
  for (const auto& f : r.runtime)
    functions.push_back(Object{{"name", f.usr}, {"usr", f.usr}, {"object", f.object}, {"build", f.build},
                               {"level", std::string(levelWord(LevelName::silver))}, {"limiting", f.limiting},
                               {"runtime", true},
                               {"proved", f.proved}, {"not_stone", f.notStone}});
  out["functions"] = std::move(functions);
  // SHD-18: the list of proved declared exits.
  Array exits;
  for (const auto& row : r.rows) {
    if (row.exitType.empty()) continue;
    Object e{{"name", row.name}, {"usr", row.usr}, {"type", row.exitType}, {"guard", row.exitGuard}};
    if (r.library) e["interface"] = row.interface;
    exits.push_back(std::move(e));
  }
  out["declared_exits"] = std::move(exits);
  os << Value(std::move(out)) << '\n';
}

ReceiptShield receiptShield(const ShieldResult& r) {
  ReceiptShield s;
  if (r.level) s.level = label(*r.level);
  s.trustedFunctions.assign(r.trustedFunctions.begin(), r.trustedFunctions.end());
  s.trustedFields.assign(r.trustedFields.begin(), r.trustedFields.end());
  s.effects.assign(r.declaredEffects.begin(), r.declaredEffects.end());
  for (const auto& [name, file] : r.contracts) s.trustedContracts.push_back(name);
  for (const auto& [name, callers] : r.libraryCalls) s.libraryFunctions.push_back(name);
  if (r.std) s.standardLibrary = llvm::join(r.std->versions, ", ");
  s.compilerSupport = r.support;
  return s;
}
}  // namespace pork::shield
