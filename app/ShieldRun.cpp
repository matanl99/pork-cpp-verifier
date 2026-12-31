#include "ShieldRun.hpp"
#include "ShieldInventory.hpp"
#include "ShieldReport.hpp"

#include "Assumptions.hpp"
#include "Receipt.hpp"
#include <llvm/Support/FileSystem.h>
#include <llvm/Support/FileUtilities.h>
#include <llvm/Demangle/Demangle.h>
#include <llvm/Support/JSON.h>
#include <llvm/Support/SHA256.h>
#include <llvm/Support/MemoryBuffer.h>
#include <llvm/Support/Program.h>
#include <llvm/Support/raw_ostream.h>
#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <optional>

#include <unistd.h>

namespace pork::shield {
namespace {
// Two linker names of one constructor or destructor that differ only in its
// kind, complete-object (C1, D1) against base-object (C2, D2).
bool structorPair(const std::string& a, const std::string& b) {
  if (a.size() != b.size()) return false;
  std::size_t i = 0;
  while (i < a.size() && a[i] == b[i]) ++i;
  if (i == 0 || i == a.size() || a.compare(i + 1, std::string::npos, b, i + 1) != 0) return false;
  const char kind = a[i - 1];
  return (kind == 'C' || kind == 'D') && ((a[i] == '1' && b[i] == '2') || (a[i] == '2' && b[i] == '1'));
}

// The deleting destructor (D0) runs the destructor and frees the object
// with operator delete, which is language support. It joins the
// destructor's row when its own code reaches nothing else (below); then
// the destructor's verdict covers it. A name that merely contains the
// letters is held to the same test, which costs a level and nothing else.
bool deletingDestructor(const std::string& name) { return name.find("D0E") != std::string::npos; }
}  // namespace

void Run::match(const ClangFactsSource& source) {
  matched = true;
  std::set<std::string> seen;
  // The usr of a method, an inline function or a template instance of the
  // project, by its linker name: one, or none (ambiguous or not the
  // project's).
  auto member = [&](const std::string& name) -> const std::string* {
    auto it = source.delivery.memberSymbols.find(name);
    if (it == source.delivery.memberSymbols.end() || it->second.size() != 1 ||
        !source.delivery.projectCode.contains(name))
      return nullptr;
    return &*it->second.begin();
  };
  // SHD-15: the function whose body writes a lambda, by the linker name of
  // the lambda's call operator: one, or none.
  auto writer = [&](const std::string& name) -> const std::string* {
    auto it = source.delivery.lambdaWriters.find(name);
    return it == source.delivery.lambdaWriters.end() || it->second.size() != 1 ? nullptr : &*it->second.begin();
  };
  // The lambdas whose code joins their writer's row (below).
  std::set<std::string> joinedLambdas;
  auto usrOf = [&](const Entry& entry) -> const std::string* {
    auto unit = source.symbols.find(entry.source);
    if (unit != source.symbols.end()) {
      auto symbol = unit->second.find(entry.symbol);
      if (symbol != unit->second.end()) return symbol->second.size() == 1 ? &*symbol->second.begin() : nullptr;
    }
    if (const auto* m = member(entry.symbol)) return m;
    return joinedLambdas.contains(entry.symbol) ? writer(entry.symbol) : nullptr;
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
  std::vector<const Entry*> deleting;
  for (const auto* e : reached)
    if (const auto* usr = member(e->symbol); usr != nullptr && deletingDestructor(e->symbol))
      deleting.push_back(e);  // its row is the destructor's, below
    else if (usr != nullptr && !listed.contains(*usr)) {
      listed.insert(*usr);
      all.push_back(e);
    }
  // A lambda's call operator joins the row of the function that writes it
  // when that row is from the same object (its first copy, as above): the
  // analysis read its body as part of that function. Else it is a gap.
  std::map<std::string, const Entry*> firstOf;
  for (const auto* e : all)
    if (const auto* usr = usrOf(*e); usr != nullptr && !deletingDestructor(e->symbol)) firstOf.try_emplace(*usr, e);
  // The builder lists one as a symbol of its object, or as code reached.
  auto joins = [&](const Entry* e) {
    const auto* w = writer(e->symbol);
    return w != nullptr && member(e->symbol) == nullptr && !joinedLambdas.contains(e->symbol) &&
           firstOf.contains(*w) && firstOf.at(*w)->object == e->object;
  };
  for (const auto& e : entries)
    if (joins(&e)) joinedLambdas.insert(e.symbol);
  for (const auto* e : reached)
    if (joins(e)) {
      joinedLambdas.insert(e->symbol);
      all.push_back(e);
    }
  // Each row is from its function's own code, the lambdas' after it.
  std::ranges::stable_partition(all, [&](const Entry* e) { return !joinedLambdas.contains(e->symbol); });
  // A thunk the builder found to only forward to a function joins that
  // function's row in the same object, as the deleting destructor does.
  // Only code the compiler wrote is one: a symbol the analysis has a
  // function for (one given a thunk's name with an asm label) keeps its own
  // row and verdict, whatever its code looks like. Its target is a method
  // of the project.
  auto isThunk = [&](const Entry& e) {
    auto it = thunks.find(e.object);
    return it != thunks.end() && it->second.contains(e.symbol) && usrOf(e) == nullptr &&
           member(it->second.at(e.symbol)) != nullptr;
  };
  std::vector<const Entry*> forwarding;
  std::set<std::string> inventoried;
  for (const auto* e : all)
    if (usrOf(*e) != nullptr && !deletingDestructor(e->symbol)) inventoried.insert(e->symbol);
  for (const auto& [name, usrs] : source.delivery.memberSymbols)
    if (usrs.size() == 1 && listed.contains(*usrs.begin())) inventoried.insert(name);
  // The entry each usr's row is from.
  std::map<std::string, const Entry*> rowObject;
  for (const auto* e : all) {
    const auto& entry = *e;
    if (isThunk(entry)) {
      forwarding.push_back(&entry);
      continue;
    }
    if (const auto* found = usrOf(entry)) {
      const auto& usr = *found;
      if (deletingDestructor(entry.symbol)) {
        deleting.push_back(&entry);
        continue;
      }
      if (seen.insert(usr).second) {
        inventory.items.push_back({{entry.object, entry.build, usr}, Role::product});
        rowObject.emplace(usr, &entry);
      } else {
        // SHD-2: the complete-object and the base-object constructor (C1,
        // C2), or destructor (D1, D2), are two functions of one object with
        // one definition, both among the linker names the analysis gives
        // it: one row, whose references are those of both.
        const auto* same = member(entry.symbol);
        if (!joinedLambdas.contains(entry.symbol) &&
            (same == nullptr || *same != usr || rowObject.at(usr)->object != entry.object ||
             !structorPair(rowObject.at(usr)->symbol, entry.symbol))) {
          inventory.items.push_back({{entry.object, entry.build, entry.symbol}, Role::unknown});
          continue;
        }
      }
      // SHD-15: a name in std's namespaces whose definition the analysis
      // found in the project's sources is the project's code, outside the
      // inventory (class 6), as the same code written as a member of the
      // project's type is.
      auto calls = entry.calls;
      auto outside = entry.unlisted;
      for (const auto& name : entry.stdCode)
        if (source.delivery.projectCode.contains(name)) {
          projectStd.insert(name);
          std::erase(calls, name);
          if (std::ranges::find(outside, name) == outside.end()) outside.push_back(name);
        }
      std::erase_if(calls, [&](const std::string& n) { return inventoried.contains(n); });
      std::erase_if(outside, [&](const std::string& n) { return inventoried.contains(n); });
      auto add = [](std::vector<std::string>& to, const std::vector<std::string>& names) {
        for (const auto& n : names)
          if (std::ranges::find(to, n) == to.end()) to.push_back(n);
      };
      add(functions[usr].references, calls);
      add(functions[usr].unlisted, outside);
      // SHD-15: Stone at most, unless every lambda its writer writes stays there.
      if (joinedLambdas.contains(entry.symbol)) {
        auto stays = source.delivery.lambdaStays.find(entry.symbol);
        if (stays == source.delivery.lambdaStays.end() || !stays->second) functions[usr].lambdaCode = true;
      }
      if (entry.exported) interface.insert(usr);
      continue;
    }
    inventory.items.push_back({{entry.object, entry.build, entry.symbol}, Role::unknown});
  }
  // A deleting destructor joins its destructor's row in the same object
  // when what its code reaches is that destructor's linker names alone
  // (operator delete is language support, not listed); else it is a gap.
  for (const auto* e : deleting) {
    const auto* usr = usrOf(*e);
    auto own = [&](const std::string& n) {
      const auto* other = member(n);
      return other != nullptr && *other == *usr && !deletingDestructor(n);
    };
    const bool joins = rowObject.contains(*usr) && rowObject.at(*usr)->object == e->object &&
                       std::ranges::all_of(e->calls, own) && std::ranges::all_of(e->unlisted, own) &&
                       e->stdCode.empty();
    if (!joins) inventory.items.push_back({{e->object, e->build, e->symbol}, Role::unknown});
  }
  for (const auto* e : forwarding) {
    Entry target = *e;
    target.symbol = thunks.at(e->object).at(e->symbol);
    const auto* usr = usrOf(target);
    const bool joins = usr != nullptr && rowObject.contains(*usr) && rowObject.at(*usr)->object == e->object;
    if (!joins) inventory.items.push_back({{e->object, e->build, e->symbol}, Role::unknown});
  }
  // SHD-15: reached code of the project that no product function names as
  // outside the inventory (a virtual table's entry, an implicit virtual
  // destructor) and that has no row of its own is a gap too.
  std::set<std::string> named;
  for (const auto& [usr, f] : functions) named.insert(f.unlisted.begin(), f.unlisted.end());
  // What named code reaches in turn is named with it (the base-object
  // variant an implicit complete-object constructor calls).
  std::map<std::string, const Entry*> bySymbol;
  for (const auto* e : reached) bySymbol.emplace(e->symbol, e);
  for (std::vector<std::string> todo(named.begin(), named.end()); !todo.empty();) {
    auto it = bySymbol.find(todo.back());
    todo.pop_back();
    if (it != bySymbol.end())
      for (const auto& n : it->second->unlisted)
        if (named.insert(n).second) todo.push_back(n);
  }
  std::set<std::string> gapped;
  for (const auto* e : reached)
    if (!inventoried.contains(e->symbol) && !named.contains(e->symbol) && !deletingDestructor(e->symbol) &&
        !isThunk(*e) &&
        (!e->stdName || source.delivery.projectCode.contains(e->symbol)) && gapped.insert(e->symbol).second)
      inventory.items.push_back({{e->object, e->build, e->symbol}, Role::unknown});
}

void Report::function(const FunctionFacts& f, const Verdict& v) {
  if (!delivery) return TextReport::function(f, v);
  if (!delivery->matched) delivery->match(*source);
  for (const auto* c : {f.c ? &*f.c : nullptr, f.retryC ? f.retryC.get() : nullptr})
    if (c != nullptr && *c)
      for (const auto& [cname, callee] : (*c)->contracts)
        if (auto it = delivery->contractFiles.find(cname); it != delivery->contractFiles.end())
          delivery->contractOf.emplace(callee, it->second);
  // The first report of a function stands.
  Run::Function& run = delivery->functions[f.usr];
  if (run.result) return;
  auto pre = f.requirements;
  run.name = f.name;
  if (auto it = source->delivery.functions.find(f.usr); it != source->delivery.functions.end()) {
    const DeliveredFunction& d = it->second;
    pre.insert(pre.end(), d.preconditions.begin(), d.preconditions.end());
    run.text = d.definitionText;
    run.effect = d.declaredEffect;
    run.analysedCalls = d.calledSymbols;
    run.parameters = d.parameters;
  }
  run.result = std::make_pair(v, std::move(pre));
}

namespace {
using namespace llvm::json;

int unavailable(bool json, bool color, const std::string& reason, int code) {
  if (json)
    llvm::outs() << Value(Object{{"level", nullptr}, {"complete", false}, {"reason", reason}}) << '\n';
  else
    std::cout << leading(color, TextReport::Badge::shield) << kShieldUnavailablePrefix << reason << '\n';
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

// The result of the run, from the inventory the verifier gave (data) and
// what the analysis reported.
ShieldResult result(const Run& run, const InventoryFile& data, LevelName top,
                    const std::vector<std::string>& trustFiles) {
  std::vector<Evidence> evidence;
  for (const auto& item : run.inventory.items) {
    auto it = run.functions.find(item.function.usr);
    if (it != run.functions.end() && it->second.result && item.role == Role::product) {
      const Run::Function& f = it->second;
      Verdict verdict = f.result->first;
      // A level the run did not ask for is not the function's, as in the
      // report: an equivalence (PORK_EQUIVALENT) is checked under --silver
      // too, and its witness can prove the postcondition.
      if (!atLeast(top, LevelName::gold)) verdict.gold = {};
      if (top != LevelName::diamond) verdict.diamond.reset();
      if (f.lambdaCode && levelOf(verdict) && *levelOf(verdict) != Level::stone) {
        verdict.kind = Verdict::Kind::stone;
        verdict.bronze.reset();
        verdict.gold = {};
        verdict.reason = "a lambda it writes is code of the product, which may run it with other values than the "
                         "function's own calls do: its proof does not cover them (SHD-15)";
      }
      // SLV-249: the assessment does not carry a declared exit's clause yet,
      // so it does not rest on the proof.
      if (!verdict.provedExitType.empty() && levelOf(verdict) && *levelOf(verdict) != Level::stone) {
        verdict.kind = Verdict::Kind::stone;
        verdict.bronze.reset();
        verdict.gold = {};
        verdict.reason = "it declares an exceptional exit (throws " + verdict.provedExitType + " if " +
                         verdict.provedExitGuard + "), which the assessment does not carry yet (SLV-249)";
      }
      evidence.push_back({item.function, verdict, f.result->second, f.references, f.analysedCalls, f.unlisted});
    }
  }
  const auto report = assess(run.inventory, evidence);
  ShieldResult r;
  r.artifact = run.inventory.artifact;
  r.complete = report.coverage.complete();
  r.level = report.level;
  r.top = top;
  // SHD-17: a library product, its archive and its interface.
  r.library = data.library();
  if (r.library) r.archive = data.archive;
  r.interfaceFunctions = run.interface.size();
  // SHD-6, SHD-10: the product's trusted functions (with the hash of each
  // definition's text), the trusted fields its functions rest on, and the
  // declared effects, listed apart from the trusted functions.
  for (const auto& f : report.trusted) {
    const Run::Function& function = run.functions.at(f.usr);
    r.trustedFunctions.insert(function.name);
    if (function.effect) r.declaredEffects.emplace(function.name, *function.effect);
  }
  for (const auto& [key, ev] : report.evidence)
    for (const auto& a : ev.verdict.assumptions)
      if (trustedField(a)) r.trustedFields.insert(a.text.substr(std::string_view("trusted field ").size()));
  // SHD-13: the contracts of trusted functions the product's proofs assumed
  // (`the contract of half`), each with its --contracts file and its hash.
  for (const auto& [key, ev] : report.evidence)
    for (const auto& a : ev.verdict.assumptions)
      if (a.kind == AssumptionKind::contract) {
        std::string name = a.text.substr(kContractOf.size());
        auto file = run.contractOf.find(name);
        r.contracts.emplace(name, file != run.contractOf.end()
                                      ? std::optional(ShieldResult::Contract{file->second.file, file->second.sha256})
                                      : std::nullopt);
      }
  // SHD-15: the library functions the product's analysed functions call,
  // with their callers, and the library itself with its version.
  for (const auto& [key, ev] : report.evidence)
    if (!report.trusted.contains(key) && !report.uncovered.contains(key))
      for (const auto& ref : ev.references)
        if (!languageSupport(ref)) r.libraryCalls[llvm::demangle(ref)].insert(run.functions.at(key.usr).name);
  if (data.std) {
    ShieldResult::Std s;
    s.library = data.std->library;
    s.versions = data.std->versions;
    s.members = data.std->members;
    // SHD-15, classes 3 and 5: the std code covered std code reaches.
    for (const auto& name : run.implementation)
      if (!run.projectStd.contains(name)) s.implementation.push_back(llvm::demangle(name));
    r.std = std::move(s);
  }
  for (const auto& file : trustFiles) r.trustFiles.emplace_back(file, fileDigest(file));
  r.external = data.external;
  r.support = data.support;
  for (const auto& [source, build] : data.specification) r.specification.push_back(source);
  r.unused = data.unused;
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
                : deletingDestructor(gap.function.usr)
                    ? " (the deleting destructor reaches more than the destructor and operator delete)"
                    : "") +
               " (SHD-15)";
    }
    r.gaps.push_back(std::move(reason));
  }
  auto demangled = [](const std::vector<std::string>& names) {
    std::vector<std::string> out;
    for (const auto& s : names) out.push_back(llvm::demangle(s));
    return out;
  };
  for (const auto& [key, ev] : report.evidence) {
    const auto& v = ev.verdict;
    const Run::Function& function = run.functions.at(key.usr);
    ShieldResult::Row row;
    row.name = function.name;
    row.usr = key.usr;
    row.object = key.object;
    row.build = key.build;
    auto level = levelOf(v);
    const LevelName other = v.kind == Verdict::Kind::trusted ? LevelName::trusted : LevelName::notStone;
    row.status = level ? label(*level) : std::string(levelWord(other));
    row.limiting = report.limiting.contains(key) || report.unverified.contains(key);
    row.sizeBound = v.sizeBound;
    row.provedFor = v.provedFor;
    row.reason = v.reason;
    row.goldDetail = v.gold.detail;
    row.flow = v.bronze;
    row.preconditions = ev.preconditions;
    row.assumptions = fullAssumptions(v.assumptions);
    row.assumesContract = std::ranges::any_of(
        v.assumptions, [](const Assumption& a) { return a.kind == AssumptionKind::contract; });
    row.interface = run.interface.contains(key.usr);
    if (auto it = report.uncovered.find(key); it != report.uncovered.end()) row.uncovered = demangled(it->second);
    if (auto it = report.unlisted.find(key); it != report.unlisted.end()) row.unlisted = demangled(it->second);
    row.trusted = report.trusted.contains(key);
    row.definitionText = function.text;
    row.declaredEffect = function.effect;
    r.rows.push_back(std::move(row));
  }
  // Rows that would read the same (overloads, a copy constructor beside
  // another constructor) show their parameter types: Row::Row(int).
  std::map<std::string, unsigned> named;
  for (const auto& row : r.rows) ++named[row.name];
  for (auto& row : r.rows)
    if (named[row.name] > 1) row.name += run.functions.at(row.usr).parameters;
  if (data.runtime)
    for (const auto& f : report.coverage.runtime)
      r.runtime.push_back({f.usr, f.object, f.build, data.runtime->functions.at(f.usr), data.runtime->notStone,
                           report.limiting.contains(f)});
  return r;
}

int summarize(const Run& run, const InventoryFile& data, bool json, bool color, LevelName top,
              const std::vector<std::string>& trustFiles, ReceiptShield* receipt) {
  const ShieldResult r = result(run, data, top, trustFiles);
  if (json)
    writeJson(llvm::outs(), r);
  else
    writeText(std::cout, r, color);
  // SHD-11: what the receipt of the product says about it.
  if (receipt != nullptr && r.level) *receipt = receiptShield(r);
  return r.level ? 0 : 1;
}
}  // namespace

int runShield(int argc, const char** argv, int (*analyze)(int, const char**, Run*)) {
  bool json = false;
  // The highest level asked for: --diamond implies --gold, as for a run.
  LevelName top = LevelName::silver;
  std::string colorOpt = "auto";
  for (int i = 2; i < argc; ++i) {
    std::string_view option(argv[i]);
    if (option == "--shield-json") json = true;
    if (option == "--gold" && top != LevelName::diamond) top = LevelName::gold;
    if (option == "--diamond") top = LevelName::diamond;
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
    else if (option == "--silver" || option == "--gold" || option == "--diamond" || option == "--no-silver-cache" ||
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
  auto read = readInventory(*parsed);
  if (!read.inventory) return unavailable(json, color, read.error, 2);
  const InventoryFile& data = *read.inventory;
  if (!receiptOut.empty()) {
    if (!data.library())
      return unavailable(json, color, "--receipt-out: a receipt is written for a library product", 2);
    args.push_back("--receipt-library=" + directory + "/" + data.archive);
    args.push_back("--receipt-out=" + receiptOut);
  }
  Run run;
  // SHD-17: a library product is its archive.
  run.inventory.artifact = data.files.at(data.artifact());
  run.inventory.complete = true;
  std::set<std::string> sources;
  // pork's runtime (app/shield_runtime.c): proved by the builder, which the
  // replay above repeated; not analysed as product code.
  // Its functions are what the product's calls of them run, so the analysis
  // trusts exactly these names (a C product has no other trust here).
  llvm::SmallString<128> trust;
  std::optional<llvm::FileRemover> removeTrust;
  if (data.runtime) {
    std::string names;
    for (const auto& [name, meaning] : data.runtime->functions) {
      run.inventory.items.push_back({{data.runtime->object, data.runtime->build, name}, Role::runtime});
      names += name + "\n";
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
  // SHD-15: with a standard library, and for C++ without one, the classes
  // of the code each object's functions reach, from its code graph; a call
  // of another product function is no library call.
  std::set<std::string> own;
  for (const auto& [obj, unit] : data.units) own.insert(unit.symbols.begin(), unit.symbols.end());
  auto list = [](const std::set<std::string>& names) { return std::vector<std::string>(names.begin(), names.end()); };
  // Inline code a walk of one of the product's objects reached (the
  // units: the plan's sources and the archive members the link took).
  std::set<std::string> reachedInObjects;
  for (const auto& [obj, unit] : data.units) {
    sources.insert(unit.source);
    ObjectClasses classes;
    if (data.std || data.cxx()) {
      classes = classifyObject(unit.graph, unit.symbols, own);
      if (!classes.tablesWithLibraryCode.empty()) {
        const auto& [table, code] = *classes.tablesWithLibraryCode.begin();
        std::string names;
        for (const auto& name : code) names += (names.empty() ? "" : ", ") + name;
        return unavailable(json, color, "the virtual table " + table + " in " + obj + " names library code: " + names,
                           1);
      }
      if (!classes.unreached.empty()) {
        std::string names;
        for (const auto& name : classes.unreached) names += (names.empty() ? "" : ", ") + name;
        return unavailable(json, color, "code no product function reaches in " + obj + ": " + names, 1);
      }
      if (data.std) run.implementation.insert(classes.implementation.begin(), classes.implementation.end());
      for (const auto& [name, reach] : classes.reached) reachedInObjects.insert(name);
    }
    for (const auto& symbol : unit.symbols) {
      const Reach& reach = classes.product[symbol];
      run.entries.push_back({unit.source, obj, unit.build, symbol, list(reach.entries), list(reach.outside),
                             list(reach.stdCode),
                             std::ranges::find(unit.interface, symbol) != unit.interface.end()});
    }
    // The other code of the object its functions reach, with what that
    // code reaches in turn.
    for (const auto& [name, reach] : classes.reached)
      run.reachedCode.push_back({unit.source, obj, unit.build, name, list(reach.entries), list(reach.outside),
                                 list(reach.stdCode), false, stdName(name)});
    if (!unit.thunks.empty()) run.thunks[obj] = unit.thunks;
  }
  // A weak definition the link took is inline code the walk of one of the
  // product's objects reached.
  std::string weak;
  for (const auto& name : data.linkedWeak)
    if (!reachedInObjects.contains(name)) weak += (weak.empty() ? "" : ", ") + name;
  if (!weak.empty()) return unavailable(json, color, "linked inline code no walk reached: " + weak, 1);
  // SHD-3: a specification's sources are analysed with the product, so
  // that a PORK_EQUIVALENT reference has its body; their functions are no
  // product functions and count for no level.
  for (const auto& [source, build] : data.specification) sources.insert(source);
  args.insert(args.end(), sources.begin(), sources.end());
  args.push_back("--");
  args.insert(args.end(), data.flags.begin(), data.flags.end());
  std::vector<const char*> raw;
  for (auto& arg : args) raw.push_back(arg.c_str());
  raw.push_back(nullptr);
  rc = analyze(static_cast<int>(args.size()), raw.data(), &run);
  if (rc != 0) return unavailable(json, color, "analysis failed or a required check failed", rc);
  if (!run.matched) return unavailable(json, color, "no analyzed functions", 1);
  ReceiptShield shield;
  rc = summarize(run, data, json, color, top, trustFiles, receiptOut.empty() ? nullptr : &shield);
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
