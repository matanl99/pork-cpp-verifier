#include "ShieldRun.hpp"

#include "Assumptions.hpp"
#include <llvm/Support/FileSystem.h>
#include <llvm/Support/FileUtilities.h>
#include <llvm/Support/JSON.h>
#include <llvm/Support/MemoryBuffer.h>
#include <llvm/Support/Program.h>
#include <llvm/Support/raw_ostream.h>
#include <iostream>
#include <optional>

namespace pork::shield {
void Run::match(const ClangFactsSource& source) {
  matched = true;
  std::set<std::string> seen;
  for (const auto& entry : entries) {
    auto unit = source.symbols.find(entry.source);
    if (unit != source.symbols.end()) {
      auto symbol = unit->second.find(entry.symbol);
      if (symbol != unit->second.end() && symbol->second.size() == 1) {
        const auto& usr = *symbol->second.begin();
        if (seen.insert(usr).second) {
          inventory.items.push_back({{entry.object, entry.build, usr}, Role::product});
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

int unavailable(bool json, const std::string& reason, int code) {
  if (json)
    llvm::outs() << Value(Object{{"level", nullptr}, {"complete", false}, {"reason", reason}}) << '\n';
  else
    std::cout << "Pork Shield unavailable: " << reason << '\n';
  return code;
}

int summarize(const Run& run, const Object& data, bool json) {
  std::vector<Evidence> results;
  for (const auto& item : run.inventory.items) {
    auto it = run.results.find(item.function.usr);
    if (it != run.results.end() && item.role == Role::product)
      results.push_back({item.function, it->second.first, it->second.second});
  }
  const auto report = assess(run.inventory, results);
  Object out{{"artifact", run.inventory.artifact}, {"complete", report.coverage.complete()},
             {"level", report.level ? Value(label(*report.level)) : Value(nullptr)}};
  if (!json)
    std::cout << "Pork Shield: " << (report.level ? label(*report.level) : "unavailable")
              << "\n  artifact: " << run.inventory.artifact << '\n';
  for (const char* key : {"external", "specification", "unused"}) {
    out[key] = *data.get(key);
    if (!json)
      for (const auto& item : *data.getArray(key))
        std::cout << "  " << key << ": " << item.getAsString()->str() << '\n';
  }
  Array gaps, functions;
  for (const auto& gap : report.coverage.gaps) {
    auto reason = gap.function.object + " " + gap.function.usr + ": " + gap.reason;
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
    functions.push_back(Object{{"name", name}, {"usr", key.usr}, {"object", key.object}, {"build", key.build},
                               {"level", status}, {"limiting", limiting}, {"size_bound", v.sizeBound}, {"proved_for", v.provedFor},
                               {"preconditions", Array(ev.preconditions)}, {"assumptions", Array(assumptions)},
                               {"reason", v.reason}, {"gold_detail", v.gold.detail},
                               {"flow_declared", v.bronze.has_value()}, {"flow_error", v.bronze.value_or("")}});
    if (!json) {
      std::cout << "  " << key.object << " " << name << ": " << status << (limiting ? " (limiting)" : "") << '\n';
      if (!v.provedFor.empty()) std::cout << "    proved for " << v.provedFor << '\n';
      if (v.sizeBound) std::cout << "    up to " << v.sizeBound << " elements\n";
      if (!v.reason.empty()) std::cout << "    " << v.reason << '\n';
      if (!v.gold.detail.empty()) std::cout << "    " << v.gold.detail << '\n';
      if (v.bronze && !v.bronze->empty()) std::cout << "    " << *v.bronze << '\n';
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
        std::cout << "  " << f.object << " " << f.usr << ": silver" << (limiting ? " (limiting)" : "")
                  << "\n    pork runtime, proved for every length: " << meaning << "\n    not Stone: " << why
                  << '\n';
      }
    }
  out["gaps"] = std::move(gaps);
  out["functions"] = std::move(functions);
  if (json) llvm::outs() << Value(std::move(out)) << '\n';
  return report.level ? 0 : 1;
}
}  // namespace

int runShield(int argc, const char** argv, int (*analyze)(int, const char**, Run*)) {
  bool json = false;
  for (int i = 2; i < argc; ++i)
    if (std::string_view(argv[i]) == "--shield-json") json = true;
  std::vector<std::string> args{argv[0], "--color=never", "--progress=no"};
  for (int i = 2; i < argc; ++i) {
    std::string option(argv[i]);
    if (option == "--shield-json") continue;
    else if (option == "--silver" || option == "--gold" || option == "--no-silver-cache" ||
             option.starts_with("--jobs=") || option.starts_with("--silver-jobs=") ||
             option.starts_with("--vector-bound=")) args.push_back(option);
    else return unavailable(json, "unsupported Shield option " + option, 2);
  }
  std::string directory = std::string(argv[1]).substr(9);
  if (directory.empty()) return unavailable(json, "missing delivery directory", 2);
  auto python = llvm::sys::findProgramByName("python3");
  llvm::SmallString<128> tmp;
  if (!python || llvm::sys::fs::createTemporaryFile("pork-shield", "json", tmp))
    return unavailable(json, "cannot prepare verification", 2);
  llvm::FileRemover cleanup(tmp);
  llvm::SmallString<128> log;
  if (llvm::sys::fs::createTemporaryFile("pork-shield", "log", log))
    return unavailable(json, "cannot capture verification diagnostics", 2);
  llvm::FileRemover removeLog(log);
  const auto pork = llvm::sys::fs::getMainExecutable(argv[0], nullptr);
  int rc = llvm::sys::ExecuteAndWait(*python, {*python, "-I", PORK_SHIELD_BUILDER, "--pork", pork, "--", directory},
                                    std::nullopt, {std::nullopt, tmp.str(), log.str()});
  if (rc) {
    auto error = llvm::MemoryBuffer::getFile(log);
    std::string reason = error ? (*error)->getBuffer().trim().str() : "";
    if (reason.empty()) reason = "delivery verification failed";
    return unavailable(json, reason, rc == 1 ? 1 : 2);
  }
  auto buffer = llvm::MemoryBuffer::getFile(tmp);
  if (!buffer) return unavailable(json, "cannot read verification result", 2);
  auto parsed = llvm::json::parse((*buffer)->getBuffer());
  if (!parsed) return unavailable(json, llvm::toString(parsed.takeError()), 2);
  // This is the output of the verifier, never the unverified inventory.
  const auto& data = *parsed->getAsObject();
  Run run;
  run.inventory.artifact = data.getObject("files")->getString("product")->str();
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
      return unavailable(json, "cannot prepare the runtime trust", 2);
    removeTrust.emplace(trust);
    llvm::raw_fd_ostream file(fd, /*shouldClose=*/true);
    file << names;
    file.close();
    if (file.has_error()) return unavailable(json, "cannot write the runtime trust", 2);
    args.push_back("--trust=" + trust.str().str());
  }
  for (const auto& [obj, value] : *data.getObject("units")) {
    const auto& unit = *value.getAsObject();
    auto source = unit.getString("source")->str();
    sources.insert(source);
    for (const auto& symbol : *unit.getArray("symbols"))
      run.entries.push_back({source, obj.str(), unit.getString("build")->str(), symbol.getAsString()->str()});
  }
  args.insert(args.end(), sources.begin(), sources.end());
  args.push_back("--");
  for (const auto& flag : *data.getArray("flags")) args.push_back(flag.getAsString()->str());
  std::vector<const char*> raw;
  for (auto& arg : args) raw.push_back(arg.c_str());
  raw.push_back(nullptr);
  rc = analyze(static_cast<int>(args.size()), raw.data(), &run);
  if (rc != 0) return unavailable(json, "analysis failed or a required check failed", rc);
  if (!run.matched) return unavailable(json, "no analyzed functions", 1);
  return summarize(run, data, json);
}
}  // namespace pork::shield
