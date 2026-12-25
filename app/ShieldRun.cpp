#include "ShieldRun.hpp"

#include "Assumptions.hpp"
#include "Receipt.hpp"
#include <llvm/Support/FileSystem.h>
#include <llvm/Support/FileUtilities.h>
#include <llvm/Demangle/Demangle.h>
#include <llvm/ADT/StringExtras.h>
#include <llvm/Support/JSON.h>
#include <llvm/Support/SHA256.h>
#include <llvm/Support/MemoryBuffer.h>
#include <llvm/Support/Program.h>
#include <llvm/Support/raw_ostream.h>
#include <algorithm>
#include <array>
#include <cstdlib>
#include <iostream>
#include <optional>

#include <unistd.h>

namespace pork::shield {
void Run::match(const ClangFactsSource& source) {
  matched = true;
  std::set<std::string> seen;
  // The usr of a method, an inline function or a template instance of the
  // project, by its linker name: one, or none (ambiguous or not the
  // project's).
  auto member = [&](const std::string& name) -> const std::string* {
    auto it = source.memberSymbols.find(name);
    if (it == source.memberSymbols.end() || it->second.size() != 1 || !source.projectCode.contains(name)) return nullptr;
    return &*it->second.begin();
  };
  auto usrOf = [&](const Entry& entry) -> const std::string* {
    auto unit = source.symbols.find(entry.source);
    if (unit != source.symbols.end()) {
      auto symbol = unit->second.find(entry.symbol);
      if (symbol != unit->second.end()) return symbol->second.size() == 1 ? &*symbol->second.begin() : nullptr;
    }
    return member(entry.symbol);
  };
  // SHD-15: reached code the analysis gave a verdict as the project's is a
  // product function of its own; the functions that reach it no longer
  // count it as outside the inventory.
  std::set<std::string> listed;
  std::vector<const Entry*> all;
  for (const auto& entry : entries) all.push_back(&entry);
  // One copy per usr, the one in the object first by name, so that the
  // row does not depend on the order the units were read in.
  std::vector<const Entry*> reached;
  for (const auto& entry : reachedCode) reached.push_back(&entry);
  std::ranges::sort(reached, {}, [](const Entry* e) { return std::tie(e->object, e->symbol); });
  for (const auto* e : reached)
    if (const auto* usr = member(e->symbol); usr != nullptr && !listed.contains(*usr)) {
      listed.insert(*usr);
      all.push_back(e);
    }
  std::set<std::string> inventoried;
  for (const auto* e : all)
    if (usrOf(*e) != nullptr) inventoried.insert(e->symbol);
  for (const auto& [name, usrs] : source.memberSymbols)
    if (usrs.size() == 1 && listed.contains(*usrs.begin())) inventoried.insert(name);
  for (const auto* e : all) {
    const auto& entry = *e;
    if (const auto* found = usrOf(entry)) {
      {
        const auto& usr = *found;
        if (seen.insert(usr).second) {
          inventory.items.push_back({{entry.object, entry.build, usr}, Role::product});
          // SHD-15: a name in std's namespaces whose definition the
          // analysis found in the project's sources is the project's code,
          // outside the inventory (class 6), as the same code written as a
          // member of the project's type is.
          auto calls = entry.calls;
          auto outside = entry.unlisted;
          for (const auto& name : entry.stdCode)
            if (source.projectCode.contains(name)) {
              projectStd.insert(name);
              std::erase(calls, name);
              if (std::ranges::find(outside, name) == outside.end()) outside.push_back(name);
            }
          std::erase_if(calls, [&](const std::string& n) { return inventoried.contains(n); });
          std::erase_if(outside, [&](const std::string& n) { return inventoried.contains(n); });
          if (!calls.empty()) references[usr] = std::move(calls);
          if (!outside.empty()) unlisted[usr] = std::move(outside);
          if (entry.exported) interface.insert(usr);
          continue;
        }
      }
    }
    inventory.items.push_back({{entry.object, entry.build, entry.symbol}, Role::unknown});
  }
}

void Report::function(const FunctionFacts& f, const Verdict& v) {
  if (!delivery) return TextReport::function(f, v);
  if (!delivery->matched) delivery->match(*source);
  auto pre = f.requirements;
  if (auto it = source->preconditions.find(f.usr); it != source->preconditions.end())
    pre.insert(pre.end(), it->second.begin(), it->second.end());
  delivery->names.emplace(f.usr, f.name);
  if (auto it = source->definitionTexts.find(f.usr); it != source->definitionTexts.end())
    delivery->texts.emplace(f.usr, it->second);
  if (auto it = source->declaredEffects.find(f.usr); it != source->declaredEffects.end())
    delivery->effects.emplace(f.usr, it->second);
  for (const auto* c : {f.c ? &*f.c : nullptr, f.retryC ? f.retryC.get() : nullptr})
    if (c != nullptr && *c)
      for (const auto& [cname, callee] : (*c)->contracts)
        if (auto it = delivery->contractFiles.find(cname); it != delivery->contractFiles.end())
          delivery->contractOf.emplace(callee, it->second);
  if (auto it = source->calledSymbols.find(f.usr); it != source->calledSymbols.end())
    delivery->analysedCalls.emplace(f.usr, it->second);
  delivery->results.emplace(f.usr, std::make_pair(v, std::move(pre)));
}

namespace {
using namespace llvm::json;

std::string label(Level level) {
  switch (level) {
    case Level::stone: return "stone";
    case Level::bronze: return "bronze";
    case Level::silver: return "silver";
    case Level::gold: return "gold";
  }
  return "unknown";
}

// The marks of the text report: as in an ordinary run (--color, NO_COLOR,
// a terminal on stdout), with the verdict words always shown.
std::string leading(bool color, TextReport::Badge badge) {
  return TextReport::leadingMark(color, VerdictStyle::both, badge);
}

TextReport::Badge badgeOf(const std::string& status) {
  using B = TextReport::Badge;
  return status == "gold" ? B::gold : status == "silver" ? B::silver : status == "bronze" ? B::bronze
       : status == "stone" ? B::stone : status == "trusted" ? B::trusted : B::notStone;
}

// SHD-10: the trust a product with a level rests on, counted on the verdict
// line itself, so that it never reads like a product without trust.
std::string counted(std::size_t n, const char* what) {
  return ", " + std::to_string(n) + " " + what + (n == 1 ? "" : "s");
}

// The Shield verdict of the executable: `🛡️ Shield: gold`, or with trust
// `🛡️ Shield: stone, 1 trusted function, 1 declared effect`.
void verdictLine(bool color, const std::optional<Level>& level, const std::string& trust = "") {
  std::cout << leading(color, TextReport::Badge::shield) << "Shield: " << (level ? label(*level) : "unavailable")
            << (level ? trust : "") << '\n';
}

int unavailable(bool json, bool color, const std::string& reason, int code) {
  if (json)
    llvm::outs() << Value(Object{{"level", nullptr}, {"complete", false}, {"reason", reason}}) << '\n';
  else
    std::cout << leading(color, TextReport::Badge::shield) << "Shield unavailable: " << reason << '\n';
  return code;
}

// SHD-5: a trust file the analysis read, by its SHA-256.
std::string fileDigest(const std::string& path) {
  auto buffer = llvm::MemoryBuffer::getFile(path);
  if (!buffer) return "unreadable";
  llvm::SHA256 sha;
  sha.update((*buffer)->getBuffer());
  return llvm::toHex(sha.final(), /*LowerCase=*/true);
}

int summarize(const Run& run, const Object& data, bool json, bool color, bool gold,
              const std::vector<std::string>& trustFiles, ReceiptShield* receipt) {
  std::vector<Evidence> results;
  for (const auto& item : run.inventory.items) {
    auto it = run.results.find(item.function.usr);
    if (it != run.results.end() && item.role == Role::product)
      results.push_back({item.function, it->second.first, it->second.second,
                         run.references.contains(item.function.usr) ? run.references.at(item.function.usr)
                                                                    : std::vector<std::string>{},
                         run.analysedCalls.contains(item.function.usr) ? run.analysedCalls.at(item.function.usr)
                                                                       : std::set<std::string>{},
                         run.unlisted.contains(item.function.usr) ? run.unlisted.at(item.function.usr)
                                                                  : std::vector<std::string>{}});
  }
  const auto report = assess(run.inventory, results);
  // SHD-17: a library product, its archive and its interface.
  const bool library = data.getString("product") && *data.getString("product") == "library";
  Object out{{"artifact", run.inventory.artifact}, {"complete", report.coverage.complete()},
             {"level", report.level ? Value(label(*report.level)) : Value(nullptr)}};
  if (library) out["product"] = "library";
  // SHD-6, SHD-10: the product's trusted functions (with the hash of each
  // definition's text), the trusted fields its functions rest on, and the
  // declared effects, listed apart from the trusted functions.
  std::set<std::string> trustedFunctions, trustedFields;
  std::map<std::string, std::string> declared;
  for (const auto& f : report.trusted) {
    const auto& name = run.names.at(f.usr);
    trustedFunctions.insert(name);
    if (auto it = run.effects.find(f.usr); it != run.effects.end()) declared.emplace(name, it->second);
  }
  for (const auto& [key, ev] : report.evidence)
    for (const auto& a : ev.verdict.assumptions)
      if (trustedField(a)) trustedFields.insert(a.text.substr(std::string_view("trusted field ").size()));
  std::string trust;
  if (!trustedFunctions.empty()) trust += counted(trustedFunctions.size(), "trusted function");
  if (!trustedFields.empty()) trust += counted(trustedFields.size(), "trusted field");
  if (!declared.empty()) trust += counted(declared.size(), "declared effect");
  // SHD-13: the contracts of trusted functions the product's proofs assumed
  // (`the contract of half`), each with its --contracts file and its hash.
  std::map<std::string, std::string> contracted;
  for (const auto& [key, ev] : report.evidence)
    for (const auto& a : ev.verdict.assumptions)
      if (assumptionKind(a.text) == AssumptionKind::contract) {
        std::string name = a.text.substr(kContractOf.size());
        auto file = run.contractOf.find(name);
        contracted.emplace(name, file != run.contractOf.end() ? file->second : "");
      }
  if (!contracted.empty()) trust += counted(contracted.size(), "trusted contract");
  Array contracts;
  for (const auto& [name, file] : contracted) {
    auto hash = run.contractHashes.find(file);
    contracts.push_back(Object{{"name", name}, {"file", file},
                               {"sha256", hash != run.contractHashes.end() ? Value(hash->second) : Value(nullptr)}});
  }
  // SHD-15: the library functions the product's analysed functions call,
  // with their callers, and the library itself with its version.
  const auto* std = data.getObject("std");
  std::map<std::string, std::set<std::string>> libraryCalls;
  for (const auto& [key, ev] : report.evidence)
    if (!report.trusted.contains(key) && !report.uncovered.contains(key))
      for (const auto& r : ev.references)
        if (!languageSupport(r)) libraryCalls[llvm::demangle(r)].insert(run.names.at(key.usr));
  std::vector<std::string> versions;
  if (std) {
    for (const auto& v : *std->getArray("versions")) versions.push_back(v.getAsString()->str());
    if (!libraryCalls.empty()) trust += counted(libraryCalls.size(), "library function");
    trust += ", assuming " + llvm::join(versions, ", ");
    Array calls;
    for (const auto& [name, callers] : libraryCalls)
      calls.push_back(Object{{"name", name}, {"callers", Array(std::vector<std::string>(callers.begin(), callers.end()))}});
    out["std"] = Object{{"library", *std->get("library")}, {"versions", Array(versions)},
                        {"members", *std->get("members")}, {"functions", std::move(calls)}};
    // SHD-15, classes 3 and 5: the std code covered std code reaches.
    Array implementation;
    if (const auto* reached = std->getArray("implementation"))
      for (const auto& s : *reached)
        if (!run.projectStd.contains(s.getAsString()->str()))
          implementation.push_back(llvm::demangle(s.getAsString()->str()));
    (*out.getObject("std"))["implementation"] = std::move(implementation);
  }
  Array trustOut;
  for (const auto& file : trustFiles) trustOut.push_back(Object{{"file", file}, {"sha256", fileDigest(file)}});
  out["trust_files"] = std::move(trustOut);
  Array effects;
  for (const auto& [name, effect] : declared) effects.push_back(Object{{"name", name}, {"effect", effect}});
  out["trusted"] = Object{{"functions", Array(std::vector<std::string>(trustedFunctions.begin(), trustedFunctions.end()))},
                          {"fields", Array(std::vector<std::string>(trustedFields.begin(), trustedFields.end()))},
                          {"effects", std::move(effects)}, {"contracts", std::move(contracts)}};
  // The verdict stands first, where it has always been, and again last,
  // after the summary, where the reader of a long report looks.
  if (!json) {
    verdictLine(color, report.level, trust);
    std::cout << "  artifact: " << run.inventory.artifact << '\n';
    if (library)
      std::cout << "  library: product.a, " << run.interface.size() << " interface function"
                << (run.interface.size() == 1 ? "" : "s") << ", linked by its clients\n";
    for (const auto& name : trustedFunctions) std::cout << "  trusted function: " << name << '\n';
    for (const auto& name : trustedFields) std::cout << "  trusted field: " << name << '\n';
    for (const auto& [name, effect] : declared) std::cout << "  declared effect: " << name << ": " << effect << '\n';
    for (const auto& [name, file] : contracted) {
      auto hash = run.contractHashes.find(file);
      std::cout << "  trusted contract: " << name << " (" << (file.empty() ? "unknown file" : file)
                << (hash != run.contractHashes.end() ? " sha256 " + hash->second : "") << ")\n";
    }
    if (std)
      std::cout << "  standard library: " << llvm::join(versions, ", ") << " ("
                << (library ? std::string("linked by the client")
                            : std::to_string(std->getArray("members")->size()) + " archive members and startup objects")
                << (out.getObject("std")->getArray("implementation") &&
                            !out.getObject("std")->getArray("implementation")->empty()
                        ? ", " + std::to_string(out.getObject("std")->getArray("implementation")->size()) +
                              " functions reached from the library functions"
                        : "")
                << ")\n";
    for (const auto& [name, callers] : libraryCalls)
      std::cout << "  library function: " << name << " (called by " << llvm::join(callers, ", ") << ")\n";
    for (const auto& file : trustFiles) std::cout << "  trust file: " << file << " sha256 " << fileDigest(file) << '\n';
  }
  // The summary as in an ordinary run: per level the product functions that
  // reached it or a higher one, then trusted and not-stone.
  std::array<TextReport::SummaryCount, 7> levels;
  unsigned bounded[2] = {0, 0}, scoped[2] = {0, 0}, contractedCount[2] = {0, 0};
  for (const char* key : {"external", "specification", "unused"}) {
    out[key] = *data.get(key);
    if (!json)
      for (const auto& item : *data.getArray(key))
        std::cout << "  " << key << ": " << item.getAsString()->str() << '\n';
  }
  Array gaps, functions;
  for (const auto& gap : report.coverage.gaps) {
    auto reason = gap.function.object + " " + gap.function.usr + ": " + gap.reason;
    // SHD-15: code of the product the analysis has no verdict of its own
    // for, named; a lambda's call operator is analysed as part of the
    // function that writes it.
    if (gap.reason == "unknown delivery role" && gap.function.usr.starts_with("_Z")) {
      const auto name = llvm::demangle(gap.function.usr);
      reason = gap.function.object + " " + name + ": no verdict of its own" +
               (name.find("$_") != std::string::npos || name.find("{lambda") != std::string::npos
                    ? " (a lambda is analysed as part of the function that writes it)"
                    : "") +
               " (SHD-15)";
    }
    gaps.push_back(reason);
    if (!json) std::cout << "  " << reason << '\n';
  }
  for (const auto& [key, ev] : report.evidence) {
    const auto& v = ev.verdict;
    const auto& name = run.names.at(key.usr);
    auto assumptions = fullAssumptions(v.assumptions);
    auto level = levelOf(v);
    std::string status = level ? label(*level) : (v.kind == Verdict::Kind::trusted ? "trusted" : "not-stone");
    bool limiting = report.limiting.contains(key) || report.unverified.contains(key);
    using B = TextReport::Badge;
    const B badge = badgeOf(status);
    if (badge == B::trusted || badge == B::notStone) {
      ++levels[static_cast<int>(badge)].reached;
    } else {
      for (B b : {B::stone, B::bronze, B::silver, B::gold})
        if (static_cast<int>(b) <= static_cast<int>(badge)) ++levels[static_cast<int>(b)].reached;
      if (badge == B::silver || badge == B::gold) {
        const int k = badge == B::gold ? 1 : 0;
        if (v.sizeBound) ++bounded[k];
        if (!v.provedFor.empty()) ++scoped[k];
        if (std::ranges::any_of(v.assumptions, [](const Assumption& a) {
              return assumptionKind(a.text) == AssumptionKind::contract;
            }))
          ++contractedCount[k];
      }
    }
    functions.push_back(Object{{"name", name}, {"usr", key.usr}, {"object", key.object}, {"build", key.build},
                               {"level", status}, {"limiting", limiting}, {"size_bound", v.sizeBound}, {"proved_for", v.provedFor},
                               {"preconditions", Array(ev.preconditions)}, {"assumptions", Array(assumptions)},
                               {"reason", v.reason}, {"gold_detail", v.gold.detail},
                               {"flow_declared", v.bronze.has_value()}, {"flow_error", v.bronze.value_or("")}});
    const bool trusted = report.trusted.contains(key);
    const bool exported = run.interface.contains(key.usr);
    if (library) (*functions.back().getAsObject())["interface"] = exported;
    const auto outside = report.uncovered.find(key);
    if (outside != report.uncovered.end()) {
      Array names;
      for (const auto& s : outside->second) names.push_back(llvm::demangle(s));
      (*functions.back().getAsObject())["uncovered"] = std::move(names);
    }
    const auto unlisted = report.unlisted.find(key);
    if (unlisted != report.unlisted.end()) {
      Array names;
      for (const auto& s : unlisted->second) names.push_back(llvm::demangle(s));
      (*functions.back().getAsObject())["unlisted"] = std::move(names);
    }
    const auto text = run.texts.find(key.usr);
    const auto effect = run.effects.find(key.usr);
    if (trusted) {
      auto& row = *functions.back().getAsObject();
      row["body_sha256"] = text != run.texts.end() ? Value(text->second) : Value(nullptr);
      row["declared_effect"] = effect != run.effects.end() ? Value(effect->second) : Value(nullptr);
    }
    if (!json) {
      std::cout << "  " << leading(color, badgeOf(status)) << key.object << " " << name << ": " << status
                << (limiting ? " (limiting)" : "") << (exported ? " (interface)" : "") << '\n';
      if (!v.provedFor.empty()) std::cout << "    proved for " << v.provedFor << '\n';
      if (v.sizeBound) std::cout << "    up to " << v.sizeBound << " elements\n";
      if (!v.reason.empty()) std::cout << "    " << v.reason << '\n';
      if (!v.gold.detail.empty()) std::cout << "    " << v.gold.detail << '\n';
      if (v.bronze && !v.bronze->empty()) std::cout << "    " << *v.bronze << '\n';
      if (trusted && text != run.texts.end()) std::cout << "    definition sha256 " << text->second << '\n';
      if (trusted && effect != run.effects.end()) std::cout << "    declares " << effect->second << '\n';
      if (outside != report.uncovered.end())
        for (const auto& s : outside->second)
          std::cout << "    calls " << llvm::demangle(s) << ", which the analysis of " << name << " did not see (SHD-15)\n";
      if (unlisted != report.unlisted.end())
        for (const auto& s : unlisted->second)
          std::cout << "    reaches " << llvm::demangle(s) << ", code of the project that is no product function (SHD-15)\n";
      for (const auto& p : ev.preconditions) std::cout << "    requires " << p << '\n';
      for (const auto& a : assumptions) std::cout << "    assumes " << a << '\n';
    }
  }
  if (const auto* runtime = data.getObject("runtime"))
    for (const auto& f : report.coverage.runtime) {
      bool limiting = report.limiting.contains(f);
      auto meaning = runtime->getObject("functions")->getString(f.usr)->str();
      auto why = runtime->getString("not_stone")->str();
      functions.push_back(Object{{"name", f.usr}, {"usr", f.usr}, {"object", f.object}, {"build", f.build},
                                 {"level", "silver"}, {"limiting", limiting}, {"runtime", true},
                                 {"proved", meaning}, {"not_stone", why}});
      if (!json) {
        std::cout << "  " << leading(color, TextReport::Badge::silver) << f.object << " " << f.usr << ": silver"
                  << (limiting ? " (limiting)" : "") << "\n    pork runtime, proved for every length: " << meaning
                  << "\n    not Stone: " << why << '\n';
      }
    }
  out["gaps"] = std::move(gaps);
  out["functions"] = std::move(functions);
  if (json) {
    llvm::outs() << Value(std::move(out)) << '\n';
  } else {
    // Counted: the product's functions; pork's runtime is not product code.
    unsigned total = 0;
    for (int i : {0, 5, 6}) total += levels[i].reached;
    for (int k = 0; k < 2; ++k) {
      std::string& note = levels[2 + k].note;
      if (bounded[k]) note += " (" + std::to_string(bounded[k]) + " of them only up to a size bound)";
      if (scoped[k]) note += " (" + std::to_string(scoped[k]) + " of them only under PORK_PROVED_FOR)";
      if (contractedCount[k])
        note += " (" + std::to_string(contractedCount[k]) + " of them assuming a trusted contract)";
    }
    for (int i = 0; i < 7; ++i) levels[i].shown = levels[i].reached != 0 || i == 6 || (gold && i == 3);
    TextReport::summary(std::cout, color, VerdictStyle::both, total, levels);
    verdictLine(color, report.level, trust);
  }
  // SHD-11: what the receipt of the product says about it.
  if (receipt != nullptr && report.level) {
    receipt->level = label(*report.level);
    receipt->trustedFunctions.assign(trustedFunctions.begin(), trustedFunctions.end());
    receipt->trustedFields.assign(trustedFields.begin(), trustedFields.end());
    receipt->effects.assign(declared.begin(), declared.end());
    for (const auto& [name, file] : contracted) receipt->trustedContracts.push_back(name);
    for (const auto& [name, callers] : libraryCalls) receipt->libraryFunctions.push_back(name);
    receipt->standardLibrary = llvm::join(versions, ", ");
  }
  return report.level ? 0 : 1;
}
}  // namespace

int runShield(int argc, const char** argv, int (*analyze)(int, const char**, Run*)) {
  bool json = false, gold = false;
  std::string colorOpt = "auto";
  for (int i = 2; i < argc; ++i) {
    std::string_view option(argv[i]);
    if (option == "--shield-json") json = true;
    if (option == "--gold") gold = true;
    if (option.starts_with("--color=")) colorOpt = option.substr(8);
  }
  if (colorOpt != "auto" && colorOpt != "always" && colorOpt != "never")
    return unavailable(json, false, "--color=" + colorOpt + ": expected auto, always or never", 2);
  // As for an ordinary run: NO_COLOR set and not empty turns the marks off,
  // except with --color=always; auto shows them on a terminal.
  const char* noColor = std::getenv("NO_COLOR");
  const bool color = colorOpt == "always" ||
                     (colorOpt == "auto" && (noColor == nullptr || *noColor == '\0') && isatty(1) != 0);
  std::vector<std::string> args{argv[0], "--color=never", "--progress=no"};
  std::vector<std::string> trustFiles;
  std::string receiptOut;
  for (int i = 2; i < argc; ++i) {
    std::string option(argv[i]);
    if (option == "--shield-json" || option.starts_with("--color=")) continue;
    else if (option == "--silver" || option == "--gold" || option == "--no-silver-cache" ||
             option.starts_with("--jobs=") || option.starts_with("--silver-jobs=") ||
             option.starts_with("--vector-bound=") || option.starts_with("--contracts=")) args.push_back(option);
    // SHD-5: the trust file's lines count for a product, as the built-in
    // std trust list does; the file is named with its SHA-256 in the result.
    else if (option.starts_with("--trust=")) {
      args.push_back(option);
      trustFiles.push_back(option.substr(8));
    }
    // SHD-11: the receipt of a library product, with its Shield line.
    else if (option.starts_with("--receipt-out=") && option.size() > 14) receiptOut = option.substr(14);
    else return unavailable(json, color, "unsupported Shield option " + option, 2);
  }
  std::string directory = std::string(argv[1]).substr(9);
  if (directory.empty()) return unavailable(json, color, "missing delivery directory", 2);
  auto python = llvm::sys::findProgramByName("python3");
  llvm::SmallString<128> tmp;
  if (!python || llvm::sys::fs::createTemporaryFile("pork-shield", "json", tmp))
    return unavailable(json, color, "cannot prepare verification", 2);
  llvm::FileRemover cleanup(tmp);
  llvm::SmallString<128> log;
  if (llvm::sys::fs::createTemporaryFile("pork-shield", "log", log))
    return unavailable(json, color, "cannot capture verification diagnostics", 2);
  llvm::FileRemover removeLog(log);
  const auto pork = llvm::sys::fs::getMainExecutable(argv[0], nullptr);
  int rc = llvm::sys::ExecuteAndWait(*python, {*python, "-I", PORK_SHIELD_BUILDER, "--pork", pork, "--", directory},
                                    std::nullopt, {std::nullopt, tmp.str(), log.str()});
  if (rc) {
    auto error = llvm::MemoryBuffer::getFile(log);
    std::string reason = error ? (*error)->getBuffer().trim().str() : "";
    if (reason.empty()) reason = "delivery verification failed";
    return unavailable(json, color, reason, rc == 1 ? 1 : 2);
  }
  auto buffer = llvm::MemoryBuffer::getFile(tmp);
  if (!buffer) return unavailable(json, color, "cannot read verification result", 2);
  auto parsed = llvm::json::parse((*buffer)->getBuffer());
  if (!parsed) return unavailable(json, color, llvm::toString(parsed.takeError()), 2);
  // This is the output of the verifier, never the unverified inventory.
  const auto& data = *parsed->getAsObject();
  if (!receiptOut.empty()) {
    if (!data.getString("product") || *data.getString("product") != "library")
      return unavailable(json, color, "--receipt-out: a receipt is written for a library product", 2);
    args.push_back("--receipt-library=" + directory + "/product.a");
    args.push_back("--receipt-out=" + receiptOut);
  }
  Run run;
  // SHD-17: a library product is its archive.
  const bool library = data.getString("product") && *data.getString("product") == "library";
  run.inventory.artifact = data.getObject("files")->getString(library ? "product.a" : "product")->str();
  run.inventory.complete = true;
  std::set<std::string> sources;
  // pork's runtime (app/shield_runtime.c): proved by the builder, which the
  // replay above repeated; not analysed as product code.
  // Its functions are what the product's calls of them run, so the analysis
  // trusts exactly these names (a C product has no other trust here).
  llvm::SmallString<128> trust;
  std::optional<llvm::FileRemover> removeTrust;
  if (const auto* runtime = data.getObject("runtime")) {
    std::string names;
    for (const auto& [name, meaning] : *runtime->getObject("functions")) {
      run.inventory.items.push_back(
          {{runtime->getString("object")->str(), runtime->getString("build")->str(), name.str()}, Role::runtime});
      names += name.str() + "\n";
    }
    int fd = -1;
    if (llvm::sys::fs::createTemporaryFile("pork-shield-runtime", "trust", fd, trust))
      return unavailable(json, color, "cannot prepare the runtime trust", 2);
    removeTrust.emplace(trust);
    llvm::raw_fd_ostream file(fd, /*shouldClose=*/true);
    file << names;
    file.close();
    if (file.has_error()) return unavailable(json, color, "cannot write the runtime trust", 2);
    args.push_back("--trust=" + trust.str().str());
  }
  for (const auto& [obj, value] : *data.getObject("units")) {
    const auto& unit = *value.getAsObject();
    auto source = unit.getString("source")->str();
    sources.insert(source);
    for (const auto& symbol : *unit.getArray("symbols"))
    {
      auto listed = [&](const char* key) {
        std::vector<std::string> names;
        if (const auto* all = unit.getObject(key))
          if (const auto* list = all->getArray(*symbol.getAsString()))
            for (const auto& c : *list) names.push_back(c.getAsString()->str());
        return names;
      };
      bool exported = false;
      if (const auto* names = unit.getArray("interface"))
        for (const auto& n : *names) exported = exported || n.getAsString() == symbol.getAsString();
      run.entries.push_back({source, obj.str(), unit.getString("build")->str(), symbol.getAsString()->str(),
                             listed("calls"), listed("outside"), listed("std_code"), exported});
    }
    // SHD-15: the other code of the object its functions reach, with what
    // that code reaches in turn.
    if (const auto* reached = unit.getObject("inline"))
      for (const auto& [name, walk] : *reached) {
        auto field = [&](const char* key) {
          std::vector<std::string> names;
          if (const auto* list = walk.getAsObject()->getArray(key))
            for (const auto& c : *list) names.push_back(c.getAsString()->str());
          return names;
        };
        run.reachedCode.push_back({source, obj.str(), unit.getString("build")->str(), name.str(), field("calls"),
                                   field("outside"), field("std_code"), false});
      }
  }
  args.insert(args.end(), sources.begin(), sources.end());
  args.push_back("--");
  for (const auto& flag : *data.getArray("flags")) args.push_back(flag.getAsString()->str());
  std::vector<const char*> raw;
  for (auto& arg : args) raw.push_back(arg.c_str());
  raw.push_back(nullptr);
  rc = analyze(static_cast<int>(args.size()), raw.data(), &run);
  if (rc != 0) return unavailable(json, color, "analysis failed or a required check failed", rc);
  if (!run.matched) return unavailable(json, color, "no analyzed functions", 1);
  ReceiptShield shield;
  rc = summarize(run, data, json, color, gold, trustFiles, receiptOut.empty() ? nullptr : &shield);
  // The analysis wrote the receipt; with a level it gets the Shield lines
  // after its header lines, and without one it says nothing about Shield.
  if (!receiptOut.empty() && rc == 0) {
    auto buffer = llvm::MemoryBuffer::getFile(receiptOut);
    if (!buffer) return unavailable(json, color, "--receipt-out: cannot read the receipt the analysis wrote", 2);
    std::string text = (*buffer)->getBuffer().str();
    std::size_t at = text.find("\nfunction ");
    text.insert(at == std::string::npos ? text.size() : at + 1, receiptShieldLines(shield));
    if (auto checked = parseReceipt(text); !checked)
      return unavailable(json, color, "--receipt-out: " + checked.error(), 2);
    std::error_code ec;
    llvm::raw_fd_ostream file(receiptOut, ec);
    if (ec) return unavailable(json, color, "--receipt-out: cannot write " + receiptOut, 2);
    file << text;
  }
  return rc;
}
}  // namespace pork::shield
