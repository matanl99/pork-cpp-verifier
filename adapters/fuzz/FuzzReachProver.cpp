#include "FuzzReachProver.hpp"

#include "Facts.hpp"
#include "ProverProcess.hpp"

#include <llvm/ADT/StringExtras.h>
#include <llvm/Support/MemoryBuffer.h>
#include <llvm/Support/Program.h>
#include <llvm/Support/raw_ostream.h>

namespace pork {

namespace {
using process::TempFile;
}  // namespace

std::string FuzzReachProver::reachRoot(llvm::StringRef program) {
  llvm::StringRef prefix = "#define PORK_REACH_";
  if (!program.starts_with(prefix)) return {};
  llvm::StringRef rest = program.drop_front(prefix.size());
  return rest.take_until([](char c) { return c == ' ' || c == '\n'; }).str();
}

std::vector<std::string> FuzzReachProver::reachNames(llvm::StringRef program) {
  // The program starts with one #define per function whose statements must be
  // reached: the root first, then each called function whose body is inlined (SLV-52).
  std::vector<std::string> out;
  llvm::StringRef prefix = "#define PORK_REACH_";
  while (program.consume_front(prefix)) {
    out.push_back(program.take_until([](char c) { return c == ' ' || c == '\n'; }).str());
    program = program.drop_until([](char c) { return c == '\n'; }).drop_front();
  }
  return out;
}

std::set<std::string> FuzzReachProver::reachMarkers(llvm::StringRef program) {
  std::set<std::string> out;
  for (const auto& name : reachNames(program)) {
    std::string prefix = "\"" + std::string(kReachMarker) + " " + name + " ";
    for (size_t at = program.find(prefix); at != llvm::StringRef::npos; at = program.find(prefix, at + 1)) {
      size_t end = program.find('"', at + 1);
      if (end == llvm::StringRef::npos) break;
      out.insert(program.slice(at + 1, end).str());
    }
  }
  return out;
}

std::string FuzzReachProver::nondetDefinitions(llvm::StringRef program) {
  std::set<std::string> seen;
  std::string out;
  llvm::SmallVector<llvm::StringRef> lines;
  program.split(lines, '\n');
  for (llvm::StringRef line : lines) {
    line = line.trim();
    size_t at = line.find("__VERIFIER_nondet_");
    if (at == llvm::StringRef::npos || at == 0 || !line.ends_with("(void);") || line.contains('=')) continue;
    llvm::StringRef type = line.take_front(at).trim();
    llvm::StringRef name = line.drop_front(at).take_until([](char c) { return c == '(' || c == ' '; });
    if (type.empty() || !seen.insert(name.str()).second) continue;
    std::string t = type.str(), n = name.str();
    if (t == "_Bool" || t == "bool")
      out += t + " " + n + "(void) { unsigned char b; pork_fz_fill(&b, 1); return b & 1; }\n";
    else if (t == "float" || t == "double" || t == "long double")
      out += t + " " + n + "(void) { return (" + t + ")pork_fz_double(); }\n";
    else
      out += t + " " + n + "(void) { " + t + " r; pork_fz_fill(&r, sizeof r); return r; }\n";
  }
  return out;
}

std::set<std::string> FuzzReachProver::parseReached(llvm::StringRef output) {
  std::set<std::string> out;
  llvm::SmallVector<llvm::StringRef> lines;
  output.split(lines, '\n');
  for (llvm::StringRef line : lines) {
    if (!line.consume_front("reached ")) continue;
    auto [run, text] = line.split(' ');
    if (!text.empty()) out.insert(text.str());
  }
  return out;
}

ProofResult FuzzReachProver::prove(const std::string& program) {
  std::string root = reachRoot(program);
  if (root.empty()) return other_.prove(program);
  std::set<std::string> markers = reachMarkers(program);
  if (markers.empty()) return other_.prove(program);
  ++tried_;

  auto cc = llvm::sys::findProgramByName(options_.cc);
  if (!cc) return other_.prove(program);
  TempFile source, exe, ccLog, output, errors;
  if (!process::writeProgram(source, program + "\n" + nondetDefinitions(program), options_.keepDir, count_) ||
      !process::makeTemp(exe, "bin") || !process::makeTemp(ccLog, "txt") || !process::makeTemp(output, "txt") ||
      !process::makeTemp(errors, "stderr"))
    return other_.prove(program);

  std::string header = options_.runtimeDir + "/pork_fuzz.h", runtime = options_.runtimeDir + "/pork_fuzz_rt.c";
  std::vector<std::string> store = {*cc, "-std=gnu11", "-O1", "-fwrapv", "-fno-strict-aliasing", "-w", "-include",
                                    header};
  for (const auto& d : options_.includeDirs) store.insert(store.end(), {"-I", d});
  if (charUnsigned(program)) store.push_back("-funsigned-char");  // SLV-2
  store.push_back(source.path.str().str());
  for (const auto& c : options_.contracts) store.push_back(c);
  store.insert(store.end(), {runtime, "-lm", "-o", exe.path.str().str()});
  std::vector<llvm::StringRef> args(store.begin(), store.end());
  std::optional<llvm::StringRef> quiet[] = {std::nullopt, llvm::StringRef(ccLog.path), llvm::StringRef(ccLog.path)};
  auto built = process::run("cc", *cc, args, quiet, {60, options_.memoryLimitMB});
  if (!built || *built != 0) return other_.prove(program);  // t.ex. en funktion utan kropp

  std::vector<std::string> runStore = {exe.path.str().str(),          std::to_string(options_.runs),
                                       std::to_string(options_.seed), std::to_string(markers.size()),
                                       std::to_string(options_.seconds), std::to_string(options_.hangs)};
  std::vector<llvm::StringRef> runArgs(runStore.begin(), runStore.end());
  std::optional<llvm::StringRef> redirects[] = {std::nullopt, llvm::StringRef(output.path), llvm::StringRef(errors.path)};
  auto ran = process::run("pork-fuzz", exe.path, runArgs, redirects, {options_.seconds + 10, options_.memoryLimitMB});
  if (!ran || *ran != 0) return other_.prove(program);
  auto text = process::readOutputs(output, errors);
  if (!text) return other_.prove(program);
  std::set<std::string> reached = parseReached(*text);
  for (const auto& m : markers)
    if (!reached.contains(m)) return other_.prove(program);

  ++allReached_;
  std::vector<ProofFailure> failures;
  for (const auto& m : markers) failures.push_back(ProofFailure{m, "", 0, ""});
  return failures;
}

std::string FuzzReachProver::configuration() const {
  std::call_once(configured_, [&] {
    // Tidsbudget och antal hängningar ingår inte: ett svar härifrån (alla
    // markörer nådda) är ett riktigt svar oavsett budget, annars är svaret
    // den andra bevisarens. Så delar --silver-effort-nivåerna cache.
    std::string out = "fuzz-reach " + process::versionOf(options_.cc) + " runs " + std::to_string(options_.runs) +
                      " seed " + std::to_string(options_.seed) + "\n";
    for (const char* f : {"/pork_fuzz.h", "/pork_fuzz_rt.c"}) {
      out += std::string("runtime ") + f + "\n";
      if (auto buf = llvm::MemoryBuffer::getFile(options_.runtimeDir + f)) out += (*buf)->getBuffer().str();
    }
    for (const auto& c : options_.contracts) {
      out += "contract " + c + "\n";
      if (auto buf = llvm::MemoryBuffer::getFile(c)) out += (*buf)->getBuffer().str();
    }
    out += "\nother\n" + other_.configuration();
    configuration_ = out;
  });
  return configuration_;
}

}  // namespace pork
