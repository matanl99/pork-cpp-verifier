#include "CbmcProver.hpp"

#include "ProverProcess.hpp"

#include <llvm/ADT/APFloat.h>
#include <llvm/ADT/SmallString.h>
#include <llvm/Support/FileSystem.h>
#include <llvm/Support/JSON.h>
#include <llvm/Support/MemoryBuffer.h>
#include <llvm/Support/Program.h>
#include <llvm/Support/raw_ostream.h>

#include <algorithm>
#include <cctype>
#include <optional>

namespace pork {

namespace {

using process::TempFile;
using process::versionOf;

// Flaggorna till cbmc (följt av antalet varv för --unwind).
constexpr const char* kFlags[] = {"--function",           "pork_harness",          "--signed-overflow-check",
                                  "--div-by-zero-check",  "--float-div-by-zero-check", "--undefined-shift-check",
                                  "--float-overflow-check", "--nan-check",          "--pointer-check",
                                  "--unwinding-assertions", "--json-ui",            "--unwind"};

std::string str(const llvm::json::Object& o, llvm::StringRef key) {
  if (auto s = o.getString(key)) return s->str();
  return {};
}

std::string inputValue(const llvm::json::Object& value) {
  if (str(value, "name") != "float") return str(value, "data");
  // CBMC:s decimaltext kan vara avrundad. Återskapa värdet från bitarna.
  std::string bits = str(value, "binary");
  const llvm::fltSemantics* semantics = nullptr;
  if (bits.size() == 32) semantics = &llvm::APFloat::IEEEsingle();
  if (bits.size() == 64) semantics = &llvm::APFloat::IEEEdouble();
  if (bits.size() == 80) semantics = &llvm::APFloat::x87DoubleExtended();
  if (bits.size() == 128) semantics = &llvm::APFloat::IEEEquad();
  if (semantics == nullptr || bits.find_first_not_of("01") != std::string::npos) return {};
  llvm::APFloat number(*semantics, llvm::APInt(bits.size(), bits, 2));
  llvm::SmallString<32> decimal;
  number.toString(decimal);
  return decimal.str().str();
}

std::string modelInputs(const llvm::json::Object& property) {
  const auto* trace = property.getArray("trace");
  if (trace == nullptr) return {};
  std::string inputs;
  for (const auto& entry : *trace) {
    const auto* step = entry.getAsObject();
    if (step == nullptr || str(*step, "stepType") != "input") continue;
    const auto* location = step->getObject("sourceLocation");
    if (location == nullptr || str(*location, "function") != "pork_harness") continue;
    const auto* values = step->getArray("values");
    if (values == nullptr || values->size() != 1) continue;
    const auto* value = values->front().getAsObject();
    if (value == nullptr) continue;
    std::string name = str(*step, "inputID");
    std::string data = inputValue(*value);
    if (!name.empty() && !data.empty()) inputs += "    " + name + " = " + data + "\n";
  }
  return inputs;
}

}  // namespace

std::vector<std::string> CbmcProver::solverFlags(const std::string& solver) {
  static const char* smt[] = {"z3", "cvc4", "cvc5", "bitwuzla", "boolector", "yices", "mathsat"};
  if (solver.empty() || solver == "minisat") return {};
  for (const char* s : smt)
    if (solver == s) return {"--" + solver};
  return {"--external-sat-solver", solver};
}

CbmcProver::CbmcProver(Options options)
    : options_(std::move(options)), solverFlags_(solverFlags(options_.solver)) {}

// cbmc-versionen, flaggorna, minnesgränsen och kontraktsfilernas innehåll (inte tidsgränsen).
std::string CbmcProver::withoutTraces(std::string_view json) {
  static constexpr std::string_view kKey = "\"trace\"";
  std::string out;
  out.reserve(json.size());
  std::size_t i = 0;
  while (i < json.size()) {
    char c = json[i];
    if (c == '"') {
      // En sträng: nyckeln "trace" följd av ':' och '[' hoppas över med sitt värde.
      std::size_t end = i + 1;
      while (end < json.size() && json[end] != '"') end += json[end] == '\\' ? 2 : 1;
      end = std::min(end + 1, json.size());
      std::size_t colon = end;
      while (colon < json.size() && std::isspace(static_cast<unsigned char>(json[colon]))) ++colon;
      std::size_t open = colon + 1;
      while (open < json.size() && std::isspace(static_cast<unsigned char>(json[open]))) ++open;
      if (json.substr(i, end - i) == kKey && colon < json.size() && json[colon] == ':' && open < json.size() &&
          json[open] == '[') {
        // Hoppa till hakparentesen som stänger arrayen (strängar inräknade).
        std::size_t depth = 0, j = open;
        for (; j < json.size(); ++j) {
          if (json[j] == '"') {
            for (++j; j < json.size() && json[j] != '"'; j += json[j] == '\\' ? 2 : 1) {
            }
          } else if (json[j] == '[' || json[j] == '{') {
            ++depth;
          } else if ((json[j] == ']' || json[j] == '}') && --depth == 0) {
            break;
          }
        }
        out += "\"trace\": []";
        i = std::min(j + 1, json.size());
        continue;
      }
      out.append(json.substr(i, end - i));
      i = end;
      continue;
    }
    out += c;
    ++i;
  }
  return out;
}

std::string CbmcProver::configuration() const {
  std::call_once(configured_, [&] {
    std::string out = "cbmc " + versionOf(options_.cbmc);
    for (const char* f : kFlags) out += std::string(" ") + f;
    out += " " + std::to_string(options_.proverUnwind());
    if (options_.proverUnwind() != options_.unwind) out += " (pork " + std::to_string(options_.unwind) + ")";
    if (options_.strict) out += " --unsigned-overflow-check";
    if (options_.counterexample) out += " --trace";
    for (const std::string& f : solverFlags_) out += " " + f;
    if (!solverFlags_.empty()) out += "\nsolver " + versionOf(options_.solver);
    out += "\nmemory " + std::to_string(options_.memoryLimitMB) + "\n";  // tidsgränsen ingår inte
    out += process::contractSources(options_.contracts, options_.includeDirs);  // PR1
    configuration_ = out;
  });
  return configuration_;
}

ProofResult CbmcProver::prove(const std::string& program) {
  auto cbmc = llvm::sys::findProgramByName(options_.cbmc);
  if (!cbmc) return std::unexpected(ProverError{"cbmc not found (" + options_.cbmc + ")"});

  TempFile source, output;
  if (auto r = process::writeProgram(source, program, options_.keepDir, count_); !r) return std::unexpected(r.error());
  if (auto r = process::makeTemp(output, "json"); !r) return std::unexpected(ProverError{r.error()});

  // SLV-90: cadical med -c N som extern lösare, via ett skript.
  TempFile script, failedMarker;
  std::string solverPath;
  if (options_.conflicts != 0) {
    auto cadical = llvm::sys::findProgramByName(options_.solver);
    if (!cadical) return std::unexpected(ProverError{"solver not found (" + options_.solver + ")"});
    if (auto r = process::makeTemp(script, "sh"); !r) return std::unexpected(ProverError{r.error()});
    {
      std::error_code ec;
      llvm::raw_fd_ostream os(script.path, ec);
      if (ec) return std::unexpected(ProverError{"cannot write solver script: " + ec.message()});
      // Provers fynd 5 (granskning 2026-12-04): cadical avslutar med 0 när den
      // stannar vid gränsen (s UNKNOWN), 10/20 med ett svar. Allt annat (dödad,
      // krasch) är ett körfel, inte "gav upp": skriptet lämnar slutkoden i en
      // fil, och felet sparas inte i cachen.
      failedMarker.path = script.path;
      failedMarker.path += ".failed";
      os << "#!/bin/sh\n'" << *cadical << "' -c " << options_.conflicts << " \"$@\"\nrc=$?\n"
         << "case $rc in 0|10|20) ;; *) echo $rc > '" << failedMarker.path << "' ;; esac\nexit $rc\n";
    }
    llvm::sys::fs::setPermissions(script.path, llvm::sys::fs::owner_all);
    solverPath = script.path.str().str();
  }

  std::string rounds = std::to_string(options_.proverUnwind());
  std::vector<llvm::StringRef> args{*cbmc, source.path};
  for (const auto& c : options_.contracts) args.push_back(c);
  for (const auto& d : options_.includeDirs) {
    args.push_back("-I");
    args.push_back(d);
  }
  for (const char* a : kFlags) args.push_back(a);
  args.push_back(rounds);
  if (options_.strict) args.push_back("--unsigned-overflow-check");
  if (options_.counterexample) args.push_back("--trace");
  if (options_.conflicts != 0) {
    args.push_back("--external-sat-solver");
    args.push_back(solverPath);
  } else {
    for (const std::string& f : solverFlags_) args.push_back(f);
  }

  std::optional<llvm::StringRef> redirects[] = {std::nullopt, llvm::StringRef(output.path),
                                                llvm::StringRef(output.path)};
  auto run = process::run("cbmc", *cbmc, args, redirects, {options_.timeoutSeconds, options_.memoryLimitMB});
  if (!run) return std::unexpected(run.error());
  int rc = *run;
  if (!failedMarker.path.empty())
    if (auto m = llvm::MemoryBuffer::getFile(failedMarker.path))
      return std::unexpected(ProverError{"the SAT solver failed (exit " + (*m)->getBuffer().trim().str() + ")"});

  auto buf = llvm::MemoryBuffer::getFile(output.path);
  if (!buf) return std::unexpected(ProverError{"cannot read cbmc output"});
  std::string text = options_.counterexample ? (*buf)->getBuffer().str() : withoutTraces((*buf)->getBuffer());
  buf->reset();
  return interpret(text, rc, options_, llvm::StringRef(program).starts_with("#define PORK_REACH_"));
}

ProofResult CbmcProver::interpret(const std::string& text, int rc, const Options& options, bool reach) {
  std::string unwind = std::to_string(options.unwind);
  auto json = llvm::json::parse(text);
  if (!json) {
    std::string e = llvm::toString(json.takeError());
    // Provers fynd 9 (granskning 2026-12-04): gissa minne bara när utdatan
    // inte säger något annat (en dödad process skriver inget).
    llvm::SmallVector<llvm::StringRef> lines;
    llvm::StringRef(text).split(lines, '\n');
    for (llvm::StringRef l : lines) {
      l = l.trim();
      if (rc != 0 && rc != 10 && !l.contains("\"") && (l.contains_insensitive("error") || l.contains_insensitive("unknown option")))
        return std::unexpected(ProverError{"cbmc failed (exit " + std::to_string(rc) + "): " + l.take_front(200).str()});
    }
    if (options.memoryLimitMB != 0 && rc != 0 && rc != 10)
      return std::unexpected(ProverError{"cbmc failed (exit " + std::to_string(rc) + "), probably out of memory (limit " +
                             std::to_string(options.memoryLimitMB) + " MB, raise --silver-memory)"});
    return std::unexpected(ProverError{"cannot parse cbmc output (exit " + std::to_string(rc) + "): " + e});
  }
  const llvm::json::Array* messages = json->getAsArray();
  if (messages == nullptr) return std::unexpected(ProverError{"unexpected cbmc output"});

  std::vector<ProofFailure> failures;
  bool haveResult = false;
  bool gaveUp = false;    // SLV-90: cadical stannade vid konfliktgränsen
  std::string undecided;  // första egenskap som varken är SUCCESS eller FAILURE
  std::string undecidedMarker;  // samma, för en pork-markör (PR4)
  std::string cproverStatus;    // om cbmc skrev den
  for (const llvm::json::Value& m : *messages) {
    const llvm::json::Object* o = m.getAsObject();
    if (o == nullptr) continue;
    if (str(*o, "messageType") == "ERROR") {
      std::string text = str(*o, "messageText");
      if (options.conflicts != 0 && llvm::StringRef(text).contains("external SAT solver has provided an unexpected response")) {
        gaveUp = true;
        continue;
      }
      return std::unexpected(ProverError{"cbmc: " + text});
    }
    if (auto st = o->getString("cProverStatus")) cproverStatus = st->str();
    const llvm::json::Array* result = o->getArray("result");
    if (result == nullptr) continue;
    haveResult = true;
    for (const llvm::json::Value& p : *result) {
      const llvm::json::Object* prop = p.getAsObject();
      if (prop == nullptr) return std::unexpected(ProverError{"unexpected cbmc output"});
      std::string status = str(*prop, "status");
      if (status == "SUCCESS") continue;
      // Bara SUCCESS är bevisat. ERROR (lösaren misslyckades), UNKNOWN m.fl.
      // får aldrig räknas som bevis. cbmc lämnar egenskaper UNKNOWN när den
      // redan hittat ett motexempel; det är bara ett fel om inget FAILURE finns.
      if (status != "FAILURE") {
        if (undecided.empty()) undecided = "'" + str(*prop, "description") + "' (status " + status + ")";
        // PR4 (granskning 2026-12-04): en pork-markör (nåbarhet, självtest,
        // orakel) läses som besked när den saknas: oavgjord = inget svar.
        if (std::string d = str(*prop, "description"); undecidedMarker.empty() && (d.starts_with("pork: ") || d.starts_with("pork flow oracle")))
          undecidedMarker = "'" + d + "' (status " + status + ")";
        continue;
      }
      ProofFailure f;
      f.description = str(*prop, "description");
      if (const llvm::json::Object* loc = prop->getObject("sourceLocation")) {
        f.file = str(*loc, "file");
        unsigned line = 0;
        llvm::StringRef(str(*loc, "line")).getAsInteger(10, line);
        f.line = line;
      }
      llvm::StringRef d(f.description);
      if (d.consume_front("no body for callee ")) {
        f.missingFunction = d.str();
      } else if (d.contains("unwinding assertion")) {
        f.description = std::string(kLoopBoundFailure) + unwind + " iterations (raise --unwind)";
      } else if (options.counterexample) {
        f.modelInputs = modelInputs(*prop);
      }
      failures.push_back(std::move(f));
    }
  }
  if (!haveResult) return std::unexpected(ProverError{"cbmc gave no result (exit " + std::to_string(rc) + ")"});
  // SLV-90: fynd före gränsen är riktiga fynd (med motexempel) och redovisas;
  // utan fynd, eller i ett nåbarhetsprogram, finns inget svar.
  if (gaveUp && (failures.empty() || reach))
    return std::unexpected(ProverError{"solver gave up after " + std::to_string(options.conflicts) +
                                           " conflicts (raise --silver-conflicts)",
                                       false, options.conflicts});
  if (!undecidedMarker.empty())
    return std::unexpected(ProverError{"cbmc could not decide " + undecidedMarker + "; solver error?"});
  if (failures.empty() && !undecided.empty())
    return std::unexpected(ProverError{"cbmc could not decide " + undecided + "; solver error?"});
  // Provers fynd 6 (granskning 2026-12-04): ett bevis kräver också att cbmc
  // själv säger det, med slutkod 0 och (om den finns) cProverStatus "success".
  if (failures.empty() && (rc != 0 || (!cproverStatus.empty() && cproverStatus != "success")))
    return std::unexpected(ProverError{"cbmc reported no failed property but exit " + std::to_string(rc) +
                                       (cproverStatus.empty() ? "" : " and status '" + cproverStatus + "'")});
  return failures;
}

}  // namespace pork
