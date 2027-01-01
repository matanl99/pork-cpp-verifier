#include "CbmcProver.hpp"
#include "ProofBudget.hpp"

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

std::string modelInputs(const llvm::json::Object& property, bool bits) {
  const auto* trace = property.getArray("trace");
  if (trace == nullptr) return {};
  std::string inputs;
  for (const auto& entry : *trace) {
    const auto* step = entry.getAsObject();
    if (step == nullptr || str(*step, "stepType") != "input") continue;
    const auto* location = step->getObject("sourceLocation");
    if (location == nullptr || str(*location, "function") != "pork_harness") continue;
    const auto* values = step->getArray("values");
    if (values == nullptr || values->empty()) continue;
    std::string name = str(*step, "inputID");
    if (name.starts_with("(inputs not shown: ")) {
      inputs += "    " + name + "\n";
      continue;
    }
    if ((name == "input span" || name == "input array") && values->size() == 2) {
      const auto* index = values->front().getAsObject();
      if (!index) continue;
      // CBMC prints the unsigned long index with a suffix, e.g. 2ul.
      auto digits = str(*index, "data");
      digits = digits.substr(0, digits.find_first_not_of("0123456789"));
      if (digits.empty()) continue;
      name += "[" + digits + "]";
    } else if (values->size() != 1) continue;
    const auto* value = values->back().getAsObject();
    if (value == nullptr) continue;
    std::string data = inputValue(*value);
    // A size is an unsigned long, which CBMC writes with a suffix (16ul).
    if (name.ends_with(".size()")) data = data.substr(0, data.find_first_not_of("0123456789"));
    if (bits && str(*value, "name") == "float") data += " [" + str(*value, "binary") + "]";
    if (!name.empty() && !data.empty()) inputs += "    " + name + " = " + data + "\n";
  }
  return inputs;
}

// cbmc reads the file name of a line marker up to the first quote, also
// an escaped one, and stops with an invariant violation on a name such as
// `a "b".cpp`. A name with a quote or a backslash is therefore given to
// cbmc under an alias, and the answer gets the name back.
struct Aliased {
  std::string text;
  std::vector<std::pair<std::string, std::string>> names;  // alias, the file's name
};

Aliased sourceAliases(const std::string& program) {
  Aliased out;
  if (!program.contains('\\')) {
    out.text = program;
    return out;
  }
  unsigned serial = 0;
  std::size_t at = 0;
  while (at < program.size()) {
    std::size_t end = program.find('\n', at);
    if (end == std::string::npos) end = program.size();
    std::string_view line(program.data() + at, end - at);
    std::size_t open = line.starts_with("#line ") ? line.find('"') : std::string_view::npos;
    std::size_t close = open;
    std::string name;
    bool escaped = false;
    if (open != std::string_view::npos) {
      for (close = open + 1; close < line.size() && line[close] != '"'; ++close) {
        if (line[close] == '\\' && close + 1 < line.size()) {
          escaped = true;
          ++close;
        }
        name += line[close];
      }
    }
    if (escaped && close < line.size()) {
      auto known = std::ranges::find(out.names, name, &std::pair<std::string, std::string>::second);
      if (known == out.names.end()) {
        // a name no line of the program has, so that it stands for one file only
        std::string alias;
        do alias = "pork-source-" + std::to_string(++serial) + ".cpp";
        while (program.contains(alias));
        known = out.names.insert(out.names.end(), {alias, name});
      }
      out.text.append(line.substr(0, open + 1)).append(known->first).append(line.substr(close));
    } else {
      out.text.append(line);
    }
    if (end < program.size()) out.text += '\n';
    at = end + 1;
  }
  return out;
}

}  // namespace

std::vector<std::string> CbmcProver::solverFlags(const std::string& solver) {
  static const char* smt[] = {"z3", "cvc4", "cvc5", "bitwuzla", "boolector", "yices", "mathsat"};
  if (solver.empty() || solver == "minisat" || solver == "minisat-raw") return {};
  for (const char* s : smt)
    if (solver == s) return {"--" + solver};
  return {"--external-sat-solver", solver};
}

// cbmc 6.11 writes a float read out of a union (also an element of an
// array of them) as the bits it extracts, where the solver expects a
// floating-point term: cvc5 "child type: (_ BitVec 32) | not type: (_
// FloatingPoint 8 24)", z3 "Sorts (_ FloatingPoint 8 24) and (_ BitVec 32)
// are incompatible". Bitwuzla prints nothing through cbmc.
static bool floatSortClash(std::string_view text) {
  return text.find("FloatingPoint") != std::string_view::npos && text.find("BitVec") != std::string_view::npos;
}

static bool smtSolver(const std::string& solver) {
  std::vector<std::string> flags = CbmcProver::solverFlags(solver);
  return !flags.empty() && flags.front() != "--external-sat-solver";
}

static std::string sortClashReason(const std::string& solver) {
  return solver + " rejected cbmc's SMT output: a bit-vector where a floating-point value is expected (cbmc writes "
                  "a float read out of a union as bits; the SAT solvers take the program)";
}

std::string CbmcProver::smtSolverError(const std::string& solver, std::string_view stderrTail) {
  if (!smtSolver(solver)) return {};
  if (floatSortClash(stderrTail)) return sortClashReason(solver);
  if (stderrTail.empty()) return solver + " gave no answer and printed no reason";
  return solver + " failed (stderr: " + std::string(stderrTail) + ")";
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

std::string CbmcProver::plainToJson(std::string_view out, std::string_view err) {
  llvm::json::Array messages;
  messages.push_back(llvm::json::Object{{"program", "CBMC"}});
  // cbmc's errors, as the JSON gives them, from either stream. Only the
  // errors interpret tells apart; another failure has no result and says so.
  for (std::string_view stream : {out, err}) {
    llvm::SmallVector<llvm::StringRef> lines;
    llvm::StringRef(stream).split(lines, '\n');
    for (llvm::StringRef l : lines) {
      l = l.trim();
      if (l.contains("external SAT solver has provided an unexpected response") || l.contains_insensitive("out of memory"))
        messages.push_back(llvm::json::Object{{"messageText", l.str()}, {"messageType", "ERROR"}});
    }
  }
  llvm::SmallVector<llvm::StringRef> lines;
  llvm::StringRef(out).split(lines, '\n');
  llvm::json::Array result;
  bool inResults = false;
  std::string file;
  std::string status;
  for (llvm::StringRef l : lines) {
    l = l.rtrim();
    if (l == "** Results:") {
      inResults = true;
      continue;
    }
    if (l == "VERIFICATION SUCCESSFUL") status = "success";
    else if (l == "VERIFICATION FAILED") status = "failure";
    else if (l == "VERIFICATION ERROR") status = "error";
    if (!inResults || l.empty()) continue;
    if (l.starts_with("** ")) {
      inResults = false;
      continue;
    }
    // "<file> function <name>" heads the properties of one function.
    if (!l.starts_with("[")) {
      if (auto at = l.rfind(" function "); at != llvm::StringRef::npos) file = l.take_front(at).str();
      continue;
    }
    // "[<property>] line <n> <description>: <STATUS>"; the description may
    // hold ": " itself, the status is after the last one.
    auto close = l.find("] ");
    auto colon = l.rfind(": ");
    if (close == llvm::StringRef::npos || colon == llvm::StringRef::npos || colon < close) continue;
    llvm::StringRef property = l.slice(1, close);
    llvm::StringRef rest = l.slice(close + 2, colon);
    llvm::StringRef propStatus = l.drop_front(colon + 2);
    llvm::json::Object prop{{"property", property.str()}, {"status", propStatus.str()}};
    if (rest.consume_front("line ")) {
      auto space = rest.find(' ');
      llvm::StringRef line = rest.take_front(space);
      rest = space == llvm::StringRef::npos ? llvm::StringRef() : rest.drop_front(space + 1);
      prop["sourceLocation"] = llvm::json::Object{{"file", file}, {"line", line.str()}};
    }
    prop["description"] = rest.str();
    result.push_back(std::move(prop));
  }
  // No results (cbmc stopped, or was killed at the memory limit): the plain
  // text itself, which interpret reads as it reads output that is not JSON.
  if (result.empty() && status.empty() && messages.size() == 1) return std::string(out) + "\n" + std::string(err);
  messages.push_back(llvm::json::Object{{"result", std::move(result)}});
  if (!status.empty()) messages.push_back(llvm::json::Object{{"cProverStatus", status}});
  std::string text;
  llvm::raw_string_ostream os(text);
  os << llvm::json::Value(std::move(messages));
  return text;
}

std::string CbmcProver::configuration() const {
  std::call_once(configured_, [&] {
    std::string out = "cbmc " + versionOf(options_.cbmc);
    for (const char* f : kFlags) out += std::string(" ") + f;
    out += " " + std::to_string(options_.proverUnwind());
    if (options_.hunt != 0) out += " hunt " + std::to_string(options_.hunt);
    else out += " (loops first with PORK_CAP + 1 rounds)";  // SLV-81: the short pass
    if (options_.proverUnwind() != options_.unwind) out += " (pork " + std::to_string(options_.unwind) + ")";
    if (options_.diamondBitwuzla)
      out += "\ndiamond constant division: bitwuzla " + versionOf("bitwuzla");
    if (options_.diamondEquality) out += " diamond-equality-v1";
    if (options_.portfolio) {
      out += " portfolio-v1 timeout -> minisat-raw";
      if (options_.diamondBitwuzla) out += " diamond-variable-arithmetic-v1";
    }
    if (options_.vectorBZ3)
      out += "\nmodel B first: z3 " + versionOf("z3") + " for " + std::to_string(kVectorBZ3Seconds) + " s (v1)";
    if (options_.strict) out += " --unsigned-overflow-check";
    if (options_.solver == "minisat-raw") out += " --no-sat-preprocessor";
    if (options_.counterexample) out += " --trace";
    for (const std::string& f : solverFlags_) out += " " + f;
    // A cached timeout can carry the old, misleading crash diagnostic.
    if (externalSolver()) out += " external-status-v2";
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

// Only a timeout qualifies. A nonempty result can be a counterexample or
// a reachability witness. Both must be preserved. Retry the same source
// with full unwinding, even if the primary timed out on the short pass.
ProofResult CbmcProver::finish(const std::string& program, const std::string& path, ProofResult result) {
  if (ProofBudget::expired() || !options_.portfolio || result || !result.error().timedOut || options_.hunt || options_.conflicts)
    return result;
  ++retries_;
  Options raw = options_;
  raw.portfolio = false;
  raw.solver = "minisat-raw";
  Attempt retry = CbmcProver(std::move(raw)).attemptAll(program, path, false);
  if (!retry.crash.empty())
    return std::unexpected(ProverError{result.error().message + "; minisat-raw: " + retry.crash +
                                       (retry.detail.empty() ? "" : ": " + retry.detail)});
  if (retry.result) {
    ++retryAnswers_;
  } else {
    retry.result.error().message = result.error().message + "; minisat-raw: " + retry.result.error().message;
  }
  return std::move(retry.result);
}

ProofResult CbmcProver::prove(const std::string& program) {
  const Aliased written = sourceAliases(program);
  ProofResult result = proveWritten(program, written.text);
  if (result)
    for (ProofFailure& f : *result)
      for (const auto& [alias, name] : written.names)
        if (f.file == alias) f.file = name;
  return result;
}

ProofResult CbmcProver::proveWritten(const std::string& program, const std::string& text) {
  if (!llvm::sys::findProgramByName(options_.cbmc))
    return std::unexpected(ProverError{"cbmc not found (" + options_.cbmc + ")"});
  TempFile source;
  if (auto r = process::writeProgram(source, text, options_.keepDir, count_); !r) return std::unexpected(r.error());
  {
    std::lock_guard lock(notesMutex_);
    notes_.erase(program);
  }
  if (program.contains("#define PORK_SINGLE_INPUT 1\n")) {
    Options probe = options_;
    probe.portfolio = false;
    if (!probe.timeoutSeconds || probe.timeoutSeconds > 2) probe.timeoutSeconds = 2;
    auto answer = CbmcProver(std::move(probe)).attemptAll(program, source.path.str().str(), !solverFlags_.empty());
    if (!answer.crash.empty()) return std::unexpected(ProverError{answer.crash});
    return std::move(answer.result);
  }
  // SLV-221: an SMT solver that pork chose itself (bitwuzla for a diamond
  // query, z3 for model B) and that ended with an error, not a time or
  // memory limit: the usual way answers, and the verdict says so.
  std::string smtError;
  auto smtFailed = [&](const std::string& smtSolver, const Attempt& a) {
    if (!a.crash.empty()) {
      smtError = smtSolver + " gave ERROR (" + a.crash + ")";
    } else if (!a.result) {
      const ProverError& e = a.result.error();
      if (!e.timedOut && e.outOfMemoryAt == 0 && e.gaveUpAt == 0 && !e.notRun)
        smtError = smtSolver + " gave ERROR (" + e.message + ")";
    }
  };
  auto noted = [&](ProofResult r) {
    if (r && !smtError.empty()) {
      std::lock_guard lock(notesMutex_);
      const std::string usual = options_.solver.empty() ? std::string("minisat") : options_.solver;
      notes_[program] = smtError + "; " + (r->empty() ? "proved" : "checked") + " with " +
                        (smtSolver(usual) ? usual : "SAT (" + usual + ")");
    }
    return r;
  };
  const bool arithmetic = options_.portfolio && program.contains(kDiamondArithmetic);
  const bool equality = options_.diamondEquality && program.contains(kDiamondEquality);
  if (options_.diamondBitwuzla && (arithmetic || equality || program.contains(kDiamondDivision))) {
    if (arithmetic) ++arithmeticQueries_;
    if (equality) ++equalityQueries_;
    Options smt = options_;
    smt.solver = "bitwuzla";
    Attempt first = CbmcProver(std::move(smt)).attemptAll(program, source.path.str().str(), true);
    if (first.crash.empty() && first.result) {
      if (equality) ++equalityAnswers_;
      return std::move(first.result);
    }
    if (first.crash.empty() && first.result.error().timedOut && !equality)
      return finish(program, source.path.str().str(), std::move(first.result));
    // An incompatible SMT backend must not prevent the regular CBMC run.
    smtFailed("bitwuzla", first);
  }
  if (options_.vectorBZ3 && program.contains("#define PORK_VECTOR_B\n")) {
    ++vectorBQueries_;
    Options smt = options_;
    smt.solver = "z3";
    smt.portfolio = false;
    smt.vectorBZ3 = false;
    if (smt.timeoutSeconds == 0 || smt.timeoutSeconds > kVectorBZ3Seconds) smt.timeoutSeconds = kVectorBZ3Seconds;
    Attempt first = CbmcProver(std::move(smt)).attemptAll(program, source.path.str().str(), true);
    if (first.crash.empty() && first.result) {
      ++vectorBAnswers_;
      return std::move(first.result);
    }
    // A timeout, a crash or a construct the SMT backend does not take: the
    // usual way follows.
    smtFailed("z3", first);
  }
  bool solver = !solverFlags_.empty();
  // SLV-59: a huge input first with arrays as functions; no answer there
  // (time or memory) is no verdict yet, the usual way follows.
  const bool huge = hugeInput(program);
  auto noAnswer = [](const Attempt& a) {
    return a.crash.empty() && !a.result && (a.result.error().timedOut || a.result.error().outOfMemoryAt != 0);
  };
  if (unsigned rounds = shortRounds(program); rounds != 0) {
    Attempt quick = attemptAll(program, source.path.str().str(), solver, rounds, huge);
    if (quick.crash.empty() && quick.result && quick.result->empty()) return noted(std::move(quick.result));
    if (quick.crash.empty() && !quick.result && quick.result.error().timedOut && !huge)
      return noted(finish(program, source.path.str().str(), std::move(quick.result)));
  }
  Attempt first = attemptAll(program, source.path.str().str(), solver, 0, huge);
  // cbmc 6.11 can stop on an invariant with arrays as functions (an array
  // in a member of a member: arrays.cpp collect_arrays, "unexpected array
  // expression"), whatever the solver. That is no answer either: the usual
  // way follows with the same solver, not the retry for a crashed solver.
  if (huge && (noAnswer(first) || !first.crash.empty())) first = attemptAll(program, source.path.str().str(), solver);
  if (first.crash.empty()) return noted(finish(program, source.path.str().str(), std::move(first.result)));
  // Lösaren (eller cbmc) kraschade. Svaret gäller inte; med en annan
  // lösare än minisat prövas samma program med cbmc:s inbyggda minisat.
  // SLV-221: an SMT solver the user chose with --silver-solver is not
  // replaced: its error is the answer.
  if (!solver || smtSolver(options_.solver))
    return std::unexpected(ProverError{first.crash + (first.detail.empty() ? "" : ": " + first.detail)});
  Attempt second = attemptAll(program, source.path.str().str(), false);
  // SLV-99: minisat ran out of memory too (the solver usually crashed at the
  // same limit). That is the memory limit, with its value, not a tool error;
  // the crash stays in the note.
  if (second.crash.empty() && !second.result && second.result.error().outOfMemoryAt != 0) {
    {
      std::lock_guard lock(notesMutex_);
      notes_[program] = (smtError.empty() ? "" : smtError + "; ") + first.crash + ", out of memory with minisat";
    }
    return std::move(second.result);
  }
  if (!second.crash.empty() || !second.result)
    return std::unexpected(ProverError{first.crash + (first.detail.empty() ? "" : ": " + first.detail) +
                                           "; with minisat: " +
                                           (second.crash.empty() ? second.result.error().message
                                                                 : second.crash + (second.detail.empty() ? "" : ": " + second.detail)),
                                       second.crash.empty() && second.result.error().timedOut});
  std::string note = (smtError.empty() ? "" : smtError + "; ") + first.crash + ", " +
                     (second.result->empty() ? "proved" : "checked") + " with minisat";
  {
    std::lock_guard lock(notesMutex_);
    notes_[program] = note;
  }
  return std::move(second.result);
}

// SLV-150: cbmc's classes of checks, in the words of the report. A class not
// named here (an unwinding assertion, which is about the model) is left out.
std::vector<ProgramCheck> CbmcProver::parseChecks(std::string_view json) {
  std::vector<ProgramCheck> out;
  auto parsed = llvm::json::parse(json);
  if (!parsed) {
    llvm::consumeError(parsed.takeError());
    return out;
  }
  const auto* messages = parsed->getAsArray();
  if (messages == nullptr) return out;
  for (const auto& m : *messages) {
    const auto* message = m.getAsObject();
    const auto* properties = message != nullptr ? message->getArray("properties") : nullptr;
    if (properties == nullptr) continue;
    for (const auto& entry : *properties) {
      const auto* property = entry.getAsObject();
      if (property == nullptr) continue;
      std::string cls = str(*property, "class");
      std::string description = str(*property, "description");
      std::string kind;
      if (cls == "array bounds") kind = "index";
      else if (cls == "pointer dereference" || cls == "pointer" || cls == "pointer arithmetic") kind = "pointer";
      else if (cls == "overflow") kind = description.find("type conversion") != std::string::npos ? "conversion" : "overflow";
      else if (cls == "division-by-zero") kind = "division by zero";
      else if (cls == "undefined-shift") kind = "shift";
      else if (cls == "NaN") kind = "NaN";
      else if (cls == "assertion") kind = "assertion";
      else continue;
      ProgramCheck c{kind, description, 0, {}};
      if (const auto* location = property->getObject("sourceLocation")) {
        const std::string line = str(*location, "line");  // kept: a StringRef of the temporary would dangle
        if (llvm::StringRef(line).getAsInteger(10, c.line)) c.line = 0;
        c.function = str(*location, "function");
      }
      out.push_back(std::move(c));
    }
  }
  return out;
}

std::optional<std::vector<ProgramCheck>> CbmcProver::checks(const std::string& program) {
  auto cbmc = llvm::sys::findProgramByName(options_.cbmc);
  if (!cbmc) return std::nullopt;
  TempFile source, output;
  if (!process::writeProgram(source, sourceAliases(program).text, "", count_)) return std::nullopt;
  if (!process::makeTemp(output, "json")) return std::nullopt;
  std::string sourcePath = source.path.str().str();
  std::vector<llvm::StringRef> args{*cbmc, sourcePath};
  for (const auto& c : options_.contracts) args.push_back(c);
  for (const auto& d : options_.includeDirs) {
    args.push_back("-I");
    args.push_back(d);
  }
  for (const char* a : kFlags) {
    std::string_view flag(a);
    if (flag == "--unwinding-assertions" || flag == "--unwind") continue;
    args.push_back(a);
  }
  if (options_.strict) args.push_back("--unsigned-overflow-check");
  if (charUnsigned(program)) args.push_back("--unsigned-char");  // SLV-2
  args.push_back("--show-properties");
  std::optional<llvm::StringRef> redirects[] = {std::nullopt, llvm::StringRef(output.path), std::nullopt};
  // Listing the checks proves nothing: it takes as long as reading the
  // program, far within the proof's limits.
  auto run = process::run("cbmc", *cbmc, args, redirects, {options_.timeoutSeconds, options_.memoryLimitMB, process::proofLabel(program)});
  if (!run || *run != 0) return std::nullopt;
  auto buf = llvm::MemoryBuffer::getFile(output.path);
  if (!buf) return std::nullopt;
  return parseChecks((*buf)->getBuffer());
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
                                           unsigned rounds, bool arraysUf) {
  Attempt a = attempt(program, sourcePath, solver, 0, rounds, arraysUf);
  if (a.crash.empty() && !a.result && a.result.error().message.find(kTooManyObjects) != std::string::npos)
    return attempt(program, sourcePath, solver, kMoreObjectBits, rounds, arraysUf);
  return a;
}

// SLV-81: the short pass (shortPassRounds), not for the search pass.
unsigned CbmcProver::shortRounds(const std::string& program) const {
  if (options_.hunt != 0) return 0;
  return shortPassRounds(program, options_.unwind, options_.proverUnwind());
}

// SLV-59: a harness input of at least 64 KiB (a static, marked by the
// translation). cbmc with --arrays-uf-always keeps such an array as a
// function and makes few clauses but one variable per bit; its built-in
// minisat ignores the unused ones, an external solver reads them all from
// DIMACS (1 MiB: 2.6 s and 1.9 GB with minisat, out of memory at 10 GB with
// cadical). Not with an SMT solver or a conflict limit. A loop unrolled
// over the array (a write in every round) is the other way round; prove()
// then tries the usual way.
bool CbmcProver::hugeInput(const std::string& program) const {
  return options_.conflicts == 0 && (solverFlags_.empty() || externalSolver()) &&
         program.find("/* PORK_LARGE_INPUT */") != std::string::npos;
}

CbmcProver::Attempt CbmcProver::attempt(const std::string& program, const std::string& sourcePath, bool solver,
                                        unsigned objectBits, unsigned shortPass, bool arraysUf) {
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
  const bool large = arraysUf;
  TempFile script, failedMarker;
  std::string solverPath;
  bool wrapped = solver && externalSolver() && !large;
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
  // SLV-52: a self-test's answer is which properties fail, not their traces.
  auto queryOptions = options_;
  // SLV-260: a heap query's counterexample gives the peak it reached.
  if (program.starts_with("#define PORK_DIAMOND_QUERY ") || program.starts_with("#define PORK_HEAP_BOUND ") ||
      program.contains(kUniqueMarker))
    queryOptions.counterexample = true;
  bool plain = !queryOptions.counterexample && !isProofProgram(program) && !program.contains(kGoldMarker);
  for (const char* a : kFlags) {
    if (plain && std::string_view(a) == "--json-ui") continue;
    args.push_back(a);
  }
  args.push_back(rounds);
  if (charUnsigned(program)) args.push_back("--unsigned-char");  // SLV-2
  std::string bits = std::to_string(objectBits);
  if (objectBits != 0) {
    args.push_back("--object-bits");
    args.push_back(bits);
  }
  if (options_.strict) args.push_back("--unsigned-overflow-check");
  if (options_.solver == "minisat-raw") args.push_back("--no-sat-preprocessor");
  if (queryOptions.counterexample) args.push_back("--trace");
  if (large) {
    args.push_back("--arrays-uf-always");
  } else if (wrapped) {
    args.push_back("--external-sat-solver");
    args.push_back(solverPath);
  } else if (solver) {
    for (const std::string& f : solverFlags_) args.push_back(f);
  }

  // JSON läses bara från stdout. Lösaren ärver cbmc:s stderr, och det
  // den skriver där hamnade annars mitt i JSON-strömmen.
  std::optional<llvm::StringRef> redirects[] = {std::nullopt, llvm::StringRef(output.path),
                                                llvm::StringRef(errors.path)};
  auto label = process::proofLabel(program);
  if (program.contains("#define PORK_SINGLE_INPUT 1\n")) label = "single " + label;
  if (options_.solver == "minisat-raw") label = "minisat-raw " + label;
  auto run = process::run("cbmc", *cbmc, args, redirects, {options_.timeoutSeconds, options_.memoryLimitMB, label});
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
  // Killing CBMC closes the solver pipe. A marker written during cleanup
  // (often SIGPIPE) must not override the process failure or trigger a crash retry.
  if (!failedMarker.path.empty())
    if (auto m = llvm::MemoryBuffer::getFile(failedMarker.path)) {
      std::string tail = stderrTail(errors.path);
      return {std::unexpected(ProverError{"the SAT solver crashed"}),
              solverName + " crashed (" + exitText((*m)->getBuffer()) + ")", tail};
    }
  int rc = *run;

  auto buf = llvm::MemoryBuffer::getFile(output.path);
  if (!buf) return {std::unexpected(ProverError{"cannot read cbmc output"}), ""};
  std::string text;
  if (plain) {
    auto err = llvm::MemoryBuffer::getFile(errors.path);
    text = plainToJson((*buf)->getBuffer(), err ? (*err)->getBuffer() : llvm::StringRef());
  } else {
    text = queryOptions.counterexample ? (*buf)->getBuffer().str() : withoutTraces((*buf)->getBuffer());
  }
  buf->reset();
  ProofResult r = interpret(text, rc, queryOptions, llvm::StringRef(program).starts_with("#define PORK_REACH_"));
  if (!r && !r.error().timedOut && r.error().gaveUpAt == 0) {
    std::string tail = stderrTail(errors.path);
    // SLV-99: the SAT solver runs under the same memory limit; at the limit
    // it stops with std::bad_alloc, and cbmc then has no answer.
    if (options_.memoryLimitMB != 0 && r.error().outOfMemoryAt == 0 && llvm::StringRef(tail).contains("std::bad_alloc"))
      return {std::unexpected(ProverError{"the SAT solver ran out of memory at " +
                                              std::to_string(options_.memoryLimitMB) + " MB (raise --silver-memory)",
                                          false, 0, options_.memoryLimitMB}),
              ""};
    std::string& m = r.error().message;
    static constexpr std::string_view kGeneric = "; solver error?";
    // SLV-89: an SMT solver that left a property undecided is named, with
    // its reason, in place of the generic question.
    if (std::string named = solver ? smtSolverError(options_.solver, tail) : std::string();
        !named.empty() && m.ends_with(kGeneric)) {
      m.resize(m.size() - kGeneric.size());
      m += "; " + named;
    } else if (!tail.empty()) {
      m += " (stderr: " + tail + ")";
    }
  }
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
  // SLV-99: cbmc's own "Out of memory" (the memory limit, RLIMIT_DATA), in
  // any of its errors: cbmc may write an error without text before it.
  if (options.memoryLimitMB != 0)
    for (const llvm::json::Value& m : *messages)
      if (const llvm::json::Object* o = m.getAsObject();
          o != nullptr && str(*o, "messageType") == "ERROR" &&
          llvm::StringRef(str(*o, "messageText")).contains_insensitive("out of memory"))
        return std::unexpected(ProverError{"cbmc ran out of memory at " + std::to_string(options.memoryLimitMB) +
                                               " MB (raise --silver-memory)",
                                           false, 0, options.memoryLimitMB});

  std::vector<ProofFailure> failures;
  bool haveResult = false;
  bool gaveUp = false;    // SLV-90: cadical stannade vid konfliktgränsen
  std::string undecided;  // första egenskap som varken är SUCCESS eller FAILURE
  std::string undecidedMarker;  // samma, för en pork-markör (PR4)
  std::string cproverStatus;    // om cbmc skrev den
  bool silentError = false;     // an ERROR message without text
  for (const llvm::json::Value& m : *messages) {
    const llvm::json::Object* o = m.getAsObject();
    if (o == nullptr) continue;
    if (str(*o, "messageType") == "ERROR") {
      std::string text = str(*o, "messageText");
      if (options.conflicts != 0 && llvm::StringRef(text).contains("external SAT solver has provided an unexpected response")) {
        gaveUp = true;
        continue;
      }
      if (text.empty()) {
        silentError = true;
        continue;
      }
      // SLV-89: the solver's parse error, which cbmc passes on whole.
      if (smtSolver(options.solver) && floatSortClash(text))
        return std::unexpected(ProverError{"cbmc: SMT2 solver returned an error: " + sortClashReason(options.solver)});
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
        f.proverUnwind = true;
        f.description = std::string(kLoopBoundFailure) + unwind + " steps (raise --unwind)";
      } else if (options.counterexample) {
        f.modelInputs = modelInputs(*prop, f.description == "different observable results" || f.description == kUniqueMarker);
      }
      failures.push_back(std::move(f));
    }
  }
  if (silentError)
    return std::unexpected(ProverError{"cbmc reported an error without a message (exit " + std::to_string(rc) + ")"});
  if (!haveResult) return std::unexpected(ProverError{"cbmc gave no result (exit " + std::to_string(rc) + ")"});
  // A Gold witness must be the only failed check in a completed query.
  // An ordinary counterexample can still be useful with undecided checks.
  if (std::ranges::any_of(failures, [](const auto& f) { return f.description == kGoldMarker || f.description == kUniqueMarker; }) &&
      (!undecided.empty() || gaveUp || rc != 10 || cproverStatus != "failure"))
    return std::unexpected(ProverError{"incomplete CBMC result for the Gold query"});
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
