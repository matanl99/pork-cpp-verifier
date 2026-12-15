#include "CbmcProver.hpp"

#include "ProverProcess.hpp"

#include <llvm/ADT/APFloat.h>
#include <llvm/ADT/SmallString.h>
#include <llvm/Support/FileSystem.h>
#include <llvm/Support/JSON.h>
#include <llvm/Support/MemoryBuffer.h>
#include <llvm/Support/Path.h>
#include <llvm/Support/Program.h>
#include <llvm/Support/raw_ostream.h>

#include <algorithm>
#include <cctype>
#include <cstring>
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
    if (options_.hunt != 0) out += " hunt " + std::to_string(options_.hunt) + " --no-unwinding-assertions";
    if (options_.proverUnwind() != options_.unwind) out += " (pork " + std::to_string(options_.unwind) + ")";
    if (options_.strict) out += " --unsigned-overflow-check";
    if (options_.counterexample) out += " --trace";
    for (const std::string& f : solverFlags_) out += " " + f;
    if (!solverFlags_.empty()) out += "\nsolver " + versionOf(options_.solver);
    out += "\n";  // tids- och minnesgränsen ingår inte (SLV-99)
    out += process::contractSources(options_.contracts, options_.includeDirs);  // PR1
    configuration_ = out;
  });
  return configuration_;
}

namespace {

// De sista raderna på stderr, för ett felmeddelande.
std::string stderrTail(const llvm::Twine& path) {
  auto buf = llvm::MemoryBuffer::getFile(path);
  if (!buf) return {};
  llvm::SmallVector<llvm::StringRef> lines;
  (*buf)->getBuffer().split(lines, '\n', -1, false);
  std::string out;
  std::size_t from = lines.size() > 3 ? lines.size() - 3 : 0;
  for (std::size_t i = from; i < lines.size(); ++i) {
    llvm::StringRef l = lines[i].trim();
    if (l.empty()) continue;
    if (!out.empty()) out += " | ";
    out += l.take_front(200).str();
  }
  return out;
}

// En slutkod från skalet: 128 + signal blir signalens namn.
std::string exitText(llvm::StringRef code) {
  int rc = 0;
  if (code.trim().getAsInteger(10, rc)) return "exit " + code.trim().str();
  if (rc > 128 && rc < 128 + 65)
    if (const char* n = sigabbrev_np(rc - 128)) return std::string("SIG") + n;
  return "exit " + std::to_string(rc);
}

}  // namespace

bool CbmcProver::externalSolver() const {
  return options_.conflicts != 0 || (!solverFlags_.empty() && solverFlags_.front() == "--external-sat-solver");
}

std::string CbmcProver::noteFor(const std::string& program) const {
  std::lock_guard lock(notesMutex_);
  auto it = notes_.find(program);
  return it != notes_.end() ? it->second : std::string();
}

ProofResult CbmcProver::prove(const std::string& program) {
  if (!llvm::sys::findProgramByName(options_.cbmc))
    return std::unexpected(ProverError{"cbmc not found (" + options_.cbmc + ")"});
  TempFile source;
  if (auto r = process::writeProgram(source, program, options_.keepDir, count_); !r) return std::unexpected(r.error());
  {
    std::lock_guard lock(notesMutex_);
    notes_.erase(program);
  }
  bool solver = options_.solver != "minisat" && !options_.solver.empty();
  if (unsigned rounds = shortRounds(program); rounds != 0) {
    Attempt quick = attemptAll(program, source.path.str().str(), solver, rounds);
    if (quick.crash.empty() && quick.result && quick.result->empty()) return std::move(quick.result);
    if (quick.crash.empty() && !quick.result && quick.result.error().timedOut) return std::move(quick.result);
  }
  Attempt first = attemptAll(program, source.path.str().str(), solver);
  if (first.crash.empty()) return std::move(first.result);
  // Lösaren (eller cbmc) kraschade. Svaret gäller inte; med en annan
  // lösare än minisat prövas samma program med cbmc:s inbyggda minisat.
  if (!solver) return std::unexpected(ProverError{first.crash + (first.detail.empty() ? "" : ": " + first.detail)});
  Attempt second = attemptAll(program, source.path.str().str(), false);
  if (!second.crash.empty() || !second.result)
    return std::unexpected(ProverError{first.crash + (first.detail.empty() ? "" : ": " + first.detail) +
                                           "; with minisat: " +
                                           (second.crash.empty() ? second.result.error().message
                                                                 : second.crash + (second.detail.empty() ? "" : ": " + second.detail)),
                                       second.crash.empty() && second.result.error().timedOut});
  std::string note = first.crash + ", " + (second.result->empty() ? "proved" : "checked") + " with minisat";
  {
    std::lock_guard lock(notesMutex_);
    notes_[program] = note;
  }
  return std::move(second.result);
}

// SLV-144: cbmc splits a pointer into an object number and an offset, with
// 8 bits for the object number unless told otherwise. A loop unrolled many
// rounds that takes the address of a local in every round (a memcpy into a
// local array) gets more than 256 objects, and cbmc stops without an answer.
// The same program is then proved once more with 12 bits (4096 objects, 52
// bits of offset): the same checks, only room for more objects.
namespace {
constexpr std::string_view kTooManyObjects = "too many addressed objects";
constexpr unsigned kMoreObjectBits = 12;
}  // namespace

CbmcProver::Attempt CbmcProver::attemptAll(const std::string& program, const std::string& sourcePath, bool solver,
                                           unsigned rounds) {
  Attempt a = attempt(program, sourcePath, solver, 0, rounds);
  if (a.crash.empty() && !a.result && a.result.error().message.find(kTooManyObjects) != std::string::npos)
    return attempt(program, sourcePath, solver, kMoreObjectBits, rounds);
  return a;
}

// SLV-81: a loop from the source whose bound pork cannot see (`while
// (take(' ') || take('\t'))` over a string) is unrolled to --unwind, though
// it ends within the model's sizes. A proof program with such a loop is
// first proved with PORK_CAP + 1 rounds (the largest size of the model, one
// more than pork's own loops need) and --unwinding-assertions: when every
// check holds, no loop runs longer and nothing was left out, so that is the
// proof. A timeout stands, since the full unrolling contains the short one.
// Anything else (a finding, a loop that needs more rounds) is answered by
// the full run, so findings read the same. Not for the search pass, a
// reachability program, or a program whose loops of known length need more.
unsigned CbmcProver::shortRounds(const std::string& program) const {
  if (options_.hunt != 0 || llvm::StringRef(program).starts_with("#define PORK_REACH_")) return 0;
  if (program.find("unsigned long pork_ln") == std::string::npos) return 0;
  constexpr std::string_view cap = "#define PORK_CAP ";
  std::size_t at = program.find(cap);
  if (at == std::string::npos) return 0;
  unsigned n = 0;
  for (std::size_t i = at + cap.size(); i < program.size() && program[i] >= '0' && program[i] <= '9'; ++i)
    n = n * 10 + static_cast<unsigned>(program[i] - '0');
  unsigned rounds = n + 1;
  unsigned full = std::max(options_.proverUnwind(), programRounds(program));
  if (n == 0 || rounds >= full || programRounds(program) > std::max(rounds, options_.unwind + 1)) return 0;
  return rounds;
}

CbmcProver::Attempt CbmcProver::attempt(const std::string& program, const std::string& sourcePath, bool solver,
                                        unsigned objectBits, unsigned shortPass) {
  auto cbmc = llvm::sys::findProgramByName(options_.cbmc);
  if (!cbmc) return {std::unexpected(ProverError{"cbmc not found (" + options_.cbmc + ")"}), ""};
  TempFile output, errors;
  if (auto r = process::makeTemp(output, "json"); !r) return {std::unexpected(ProverError{r.error()}), ""};
  if (auto r = process::makeTemp(errors, "stderr"); !r) return {std::unexpected(ProverError{r.error()}), ""};
  std::string solverName = llvm::sys::path::filename(options_.solver).str();

  // En extern lösare körs genom ett skal som lämnar en onormal slutkod i en
  // fil: cbmc läser bara svaret och ser inte en krasch efter det
  // (cadical 3.0.1 kraschar i sin statistik efter "s UNSATISFIABLE"). cadical
  // avslutar med 0 när den stannar vid konfliktgränsen (SLV-90, s UNKNOWN),
  // 10/20 med ett svar; allt annat är ett körfel, inte ett svar.
  TempFile script, failedMarker;
  std::string solverPath;
  bool wrapped = solver && externalSolver();
  if (wrapped) {
    auto path = llvm::sys::findProgramByName(options_.solver);
    if (!path) return {std::unexpected(ProverError{"solver not found (" + options_.solver + ")"}), ""};
    if (auto r = process::makeTemp(script, "sh"); !r) return {std::unexpected(ProverError{r.error()}), ""};
    {
      std::error_code ec;
      llvm::raw_fd_ostream os(script.path, ec);
      if (ec) return {std::unexpected(ProverError{"cannot write solver script: " + ec.message()}), ""};
      failedMarker.path = script.path;
      failedMarker.path += ".failed";
      os << "#!/bin/sh\n'" << *path << "'";
      if (options_.conflicts != 0) os << " -c " << options_.conflicts;
      os << " \"$@\"\nrc=$?\n"
         << "case $rc in 0|10|20) ;; *) echo $rc > '" << failedMarker.path << "' ;; esac\nexit $rc\n";
    }
    llvm::sys::fs::setPermissions(script.path, llvm::sys::fs::owner_all);
    solverPath = script.path.str().str();
  }

  std::string rounds = std::to_string(options_.hunt != 0 ? options_.hunt
                                     : shortPass != 0  ? shortPass
                                                       : std::max(options_.proverUnwind(), programRounds(program)));
  std::vector<llvm::StringRef> args{*cbmc, sourcePath};
  for (const auto& c : options_.contracts) args.push_back(c);
  for (const auto& d : options_.includeDirs) {
    args.push_back("-I");
    args.push_back(d);
  }
  for (const char* a : kFlags)
    args.push_back(options_.hunt != 0 && std::string_view(a) == "--unwinding-assertions" ? "--no-unwinding-assertions"
                                                                                       : a);
  args.push_back(rounds);
  std::string bits = std::to_string(objectBits);
  if (objectBits != 0) {
    args.push_back("--object-bits");
    args.push_back(bits);
  }
  if (options_.strict) args.push_back("--unsigned-overflow-check");
  if (options_.counterexample) args.push_back("--trace");
  if (wrapped) {
    args.push_back("--external-sat-solver");
    args.push_back(solverPath);
  } else if (solver) {
    for (const std::string& f : solverFlags_) args.push_back(f);
  }

  // JSON läses bara från stdout. Lösaren ärver cbmc:s stderr, och det
  // den skriver där hamnade annars mitt i JSON-strömmen.
  std::optional<llvm::StringRef> redirects[] = {std::nullopt, llvm::StringRef(output.path),
                                                llvm::StringRef(errors.path)};
  auto run = process::run("cbmc", *cbmc, args, redirects, {options_.timeoutSeconds, options_.memoryLimitMB});
  if (!failedMarker.path.empty())
    if (auto m = llvm::MemoryBuffer::getFile(failedMarker.path)) {
      std::string tail = stderrTail(errors.path);
      return {std::unexpected(ProverError{"the SAT solver crashed"}),
              solverName + " crashed (" + exitText((*m)->getBuffer()) + ")", tail};
    }
  if (!run) {
    // cbmc kraschade (inte tidsgräns, avbrott eller SIGKILL, som minnesgränsen
    // ger): inget svar som gäller.
    llvm::StringRef m(run.error().message);
    if (!run.error().timedOut && m.starts_with("cbmc crashed") && !m.contains("Killed")) {
      std::string tail = stderrTail(errors.path);
      return {std::unexpected(run.error()), run.error().message, tail};
    }
    return {std::unexpected(run.error()), ""};
  }
  int rc = *run;

  auto buf = llvm::MemoryBuffer::getFile(output.path);
  if (!buf) return {std::unexpected(ProverError{"cannot read cbmc output"}), ""};
  std::string text = options_.counterexample ? (*buf)->getBuffer().str() : withoutTraces((*buf)->getBuffer());
  buf->reset();
  ProofResult r = interpret(text, rc, options_, llvm::StringRef(program).starts_with("#define PORK_REACH_"));
  if (!r && !r.error().timedOut && r.error().gaveUpAt == 0)
    if (std::string tail = stderrTail(errors.path); !tail.empty()) r.error().message += " (stderr: " + tail + ")";
  return {std::move(r), ""};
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
      return std::unexpected(ProverError{"cbmc failed (exit " + std::to_string(rc) + "), probably out of memory at " +
                                             std::to_string(options.memoryLimitMB) + " MB (raise --silver-memory)",
                                         false, 0, options.memoryLimitMB});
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
      // SLV-99: cbmc:s eget "Out of memory" (minnesgränsen, RLIMIT_DATA).
      if (options.memoryLimitMB != 0 && llvm::StringRef(text).contains_insensitive("out of memory"))
        return std::unexpected(ProverError{"cbmc ran out of memory at " + std::to_string(options.memoryLimitMB) +
                                               " MB (raise --silver-memory)",
                                           false, 0, options.memoryLimitMB});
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
