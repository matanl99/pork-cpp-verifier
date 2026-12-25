#include "CppQuery.hpp"

#include "ProofBudget.hpp"

#include <llvm/ADT/SmallVector.h>
#include <llvm/ADT/StringExtras.h>
#include <llvm/Support/FileSystem.h>
#include <llvm/Support/Format.h>
#include <llvm/Support/Program.h>
#include <llvm/Support/raw_ostream.h>
#include <llvm/Support/xxhash.h>

#include <algorithm>

namespace pork::esbmc_cpp {

namespace {

constexpr const char* kHook = "PORK_CPP_INPUT_WITNESS";
constexpr const char* kSolvers[] = {"bitwuzla", "z3", "boolector", "cvc5", "yices", "mathsat"};
// The checks of every run. A witness run keeps them: it is the same model.
constexpr const char* kChecks[] = {"--overflow-check", "--nan-check", "--ub-shift-check"};

bool identifier(llvm::StringRef s) {
  if (s.empty() || llvm::isDigit(s.front())) return false;
  return llvm::all_of(s, [](char c) { return llvm::isAlnum(c) || c == '_'; });
}

// The flags a question may add, with the number of arguments each takes.
// Anything else could switch a check off or change what a status means.
std::optional<std::string> rejectedFlag(const std::vector<std::string>& flags) {
  for (std::size_t i = 0; i < flags.size(); ++i) {
    const std::string& f = flags[i];
    if (f == "--unsigned-overflow-check") continue;
    if (f == "-I" || f == "-D" || f == "--include-file") {
      if (++i == flags.size()) return f;
      continue;
    }
    return f;
  }
  return std::nullopt;
}

std::string markerOf(const Query& query, QueryKind kind, unsigned index) {
  std::string id = query.identity();
  switch (kind) {
    case QueryKind::safety: return "pork_cpp_safety_" + id;
    case QueryKind::inputWitness: return "pork_cpp_input_" + id;
    case QueryKind::returnWitness: return "pork_cpp_return_" + id + "_" + std::to_string(index);
  }
  return {};
}

struct Violation {
  std::string file, function, description;
};

// What the output says, before any judgement.
struct Parsed {
  unsigned successful = 0, failed = 0;  // final status lines
  std::string otherStatus;              // a VERIFICATION line that is neither
  std::string errorLine;                // first line of an error
  bool outOfMemory = false;
  std::vector<std::string> missingBodies;
  std::string otherWarning;
  bool notUnwound = false;
  std::vector<std::string> parsedFiles;
  unsigned tables = 0;
  std::vector<Property> rows;
  bool summary = false;
  unsigned summaryTotal = 0, summaryFailed = 0, summaryPassed = 0, summaryNotChecked = 0;
  std::string malformed;  // a line of the table or summary that does not parse
  std::vector<Violation> violations;
  std::string version;
};

bool number(llvm::StringRef text, unsigned& out) { return !text.trim().getAsInteger(10, out); }

// "** 1 of 6 properties failed, 1 passed, 4 not checked"
bool parseSummary(llvm::StringRef line, Parsed& p) {
  if (!line.consume_front("** ")) return false;
  auto [failed, afterFailed] = line.split(" of ");
  auto [total, rest] = afterFailed.split(' ');
  if (!number(failed, p.summaryFailed) || !number(total, p.summaryTotal)) return false;
  if (!rest.consume_front("properties failed") && !rest.consume_front("property failed")) return false;
  while (!rest.empty()) {
    if (!rest.consume_front(", ")) return false;
    auto [count, afterCount] = rest.split(' ');
    unsigned n = 0;
    if (!number(count, n)) return false;
    rest = afterCount;
    if (rest.consume_front("passed")) {
      p.summaryPassed = n;
    } else if (rest.consume_front("not checked")) {
      p.summaryNotChecked = n;
    } else {
      return false;
    }
  }
  return true;
}

// "  FAILED       [checked.division-by-zero.1]     line  6  division by zero"
bool parseRow(llvm::StringRef line, const std::string& file, const std::string& function, Parsed& p) {
  llvm::StringRef body = line.trim();
  std::size_t open = body.find(" [");
  if (open == llvm::StringRef::npos) return false;
  llvm::StringRef status = body.take_front(open).trim();
  llvm::StringRef rest = body.drop_front(open + 2);
  std::size_t close = rest.find(']');
  if (close == llvm::StringRef::npos) return false;
  Property row;
  row.id = rest.take_front(close).str();
  rest = rest.drop_front(close + 1).ltrim();
  row.state = status == "PASSED"        ? Property::State::passed
              : status == "FAILED"      ? Property::State::failed
              : status == "NOT CHECKED" ? Property::State::notChecked
                                        : Property::State::unknown;
  if (rest.consume_front("line")) {
    rest = rest.ltrim();
    auto [num, description] = rest.split(' ');
    if (!number(num, row.line)) return false;
    rest = description.trim();
  }
  // The tool's own checks may be followed by their condition in brackets.
  // An assertion's text is the program's and is kept whole.
  if (!llvm::StringRef(row.id).contains(".assertion.") && rest.ends_with("]"))
    if (std::size_t at = rest.find(" ["); at != llvm::StringRef::npos) rest = rest.take_front(at);
  row.description = rest.str();
  row.file = file;
  row.function = function;
  p.rows.push_back(std::move(row));
  return true;
}

Parsed parse(llvm::StringRef output) {
  Parsed p;
  llvm::SmallVector<llvm::StringRef> lines;
  output.split(lines, '\n');
  bool inTable = false;
  std::string file, function;
  for (std::size_t i = 0; i < lines.size(); ++i) {
    llvm::StringRef line = lines[i].rtrim();
    if (line == "VERIFICATION SUCCESSFUL") {
      ++p.successful;
    } else if (line == "VERIFICATION FAILED") {
      ++p.failed;
    } else if (line.contains("VERIFICATION ") && p.otherStatus.empty()) {
      p.otherStatus = line.str();
    }
    if (line.starts_with("ERROR:") || line.contains(" error: ") || line.contains("error:")) {
      if (p.errorLine.empty()) p.errorLine = line.str();
      if (line.contains_insensitive("out of memory")) p.outOfMemory = true;
    }
    if (line.contains("std::bad_alloc")) p.outOfMemory = true;
    if (llvm::StringRef w = line; w.consume_front("WARNING: ")) {
      if (w.consume_front("no body for function ")) {
        p.missingBodies.push_back(w.trim().str());
      } else if (p.otherWarning.empty()) {
        p.otherWarning = line.str();
      }
    }
    if (line.starts_with("Not unwinding")) p.notUnwound = true;
    if (llvm::StringRef f = line; f.consume_front("Parsing ")) p.parsedFiles.push_back(f.str());
    if (line.starts_with("ESBMC version ")) p.version = line.str();
    if (line == "Violated property:") {
      // "  file F line N column C function G", then the description.
      Violation v;
      if (i + 2 < lines.size()) {
        llvm::StringRef where = lines[i + 1].trim();
        if (where.consume_front("file ")) {
          auto [before, fn] = where.rsplit(" function ");
          v.function = fn.str();
          v.file = before.rsplit(" line ").first.str();
        }
        v.description = lines[i + 2].trim().str();
      }
      p.violations.push_back(std::move(v));
    }
    if (line == "** Results:") {
      ++p.tables;
      inTable = true;
      file.clear();
      function.clear();
      continue;
    }
    if (line.starts_with("** ") && line.contains(" of ") && line.contains("failed")) {
      if (p.summary || !parseSummary(line, p)) {
        if (p.malformed.empty()) p.malformed = line.str();
      }
      p.summary = true;
      inTable = false;
      continue;
    }
    if (!inTable || line.empty()) continue;
    if (!line.starts_with(" ")) {  // "<file>, function <name>" or "<file>"
      auto [f, fn] = line.rsplit(", function ");
      if (fn.empty() && !line.contains(", function ")) {
        file = line.str();
        function.clear();
      } else {
        file = f.str();
        function = fn.str();
      }
      continue;
    }
    if (!parseRow(line, file, function, p) && p.malformed.empty()) p.malformed = line.str();
  }
  return p;
}

unsigned count(const Parsed& p, Property::State state) {
  return static_cast<unsigned>(llvm::count_if(p.rows, [&](const Property& r) { return r.state == state; }));
}

bool unwinding(const Property& row) {
  llvm::StringRef d(row.description);
  return d.starts_with("unwinding assertion") || d.starts_with("recursion unwinding assertion");
}

std::string describe(const Property& row) {
  std::string out = "'" + row.description + "'";
  if (!row.file.empty()) out += " at " + row.file + (row.line != 0 ? ":" + std::to_string(row.line) : "");
  if (!row.function.empty()) out += " in " + row.function;
  return out;
}

}  // namespace

const char* name(QueryKind kind) {
  switch (kind) {
    case QueryKind::safety: return "safety";
    case QueryKind::inputWitness: return "input witness";
    case QueryKind::returnWitness: return "return witness";
  }
  return "?";
}

const char* name(AnswerClass cls) {
  switch (cls) {
    case AnswerClass::safetyProof: return "safety proof";
    case AnswerClass::verifiedWitness: return "verified witness";
    case AnswerClass::suspectedFinding: return "suspected finding";
    case AnswerClass::modelLimit: return "model limit";
    case AnswerClass::missingWitness: return "missing witness";
    case AnswerClass::toolError: return "tool error";
    case AnswerClass::interrupted: return "interrupted";
  }
  return "?";
}

const char* name(Status status) {
  switch (status) {
    case Status::proved: return "proved";
    case Status::suspectedFinding: return "suspected finding";
    case Status::modelLimit: return "model limit";
    case Status::missingWitness: return "missing witness";
    case Status::toolError: return "tool error";
    case Status::interrupted: return "interrupted";
  }
  return "?";
}

const char* name(Interruption interruption) {
  switch (interruption) {
    case Interruption::none: return "none";
    case Interruption::timeout: return "timeout";
    case Interruption::budget: return "budget";
    case Interruption::memory: return "memory";
    case Interruption::cancelled: return "cancelled";
  }
  return "?";
}

std::string Query::identity() const {
  std::string text;
  auto field = [&](llvm::StringRef value) {
    text += std::to_string(value.size());
    text += ':';
    text += value;
  };
  field(program);
  field(entry);
  field(std::to_string(flags.size()));
  for (const auto& f : flags) field(f);
  field(std::to_string(unwind));
  field(std::to_string(returns));
  field(pathVariable);
  field(witnessBound ? std::to_string(*witnessBound) : "-");
  field(std::to_string(expectedAssertions.size()));
  for (const auto& e : expectedAssertions) field(e);
  std::string out;
  llvm::raw_string_ostream(out) << llvm::format_hex_no_prefix(llvm::xxh3_64bits(text), 16);
  return out;
}

bool Query::hasInputHook() const { return llvm::StringRef(program).contains(kHook); }

std::optional<Prepared> prepare(const Query& query, const Options& options, QueryKind kind, unsigned index,
                                const std::string& sourcePath, std::string* problem) {
  auto refuse = [&](std::string why) -> std::optional<Prepared> {
    if (problem) *problem = std::move(why);
    return std::nullopt;
  };
  if (!identifier(query.entry)) return refuse("the entry is not an identifier");
  if (!query.pathVariable.empty() && !identifier(query.pathVariable))
    return refuse("the path variable is not an identifier");
  if (query.returns == 0 || query.returns > 8) return refuse("the number of return paths is not 1 to 8");
  if (query.returns > 1 && query.pathVariable.empty()) return refuse("several return paths need a path variable");
  if (query.unwind == 0) return refuse("the unwinding bound is zero");
  if (auto flag = rejectedFlag(query.flags)) return refuse("flag not accepted for a proof: " + *flag);
  if (llvm::none_of(kSolvers, [&](const char* s) { return options.solver == s; }))
    return refuse("unknown solver: " + options.solver);
  if (kind == QueryKind::returnWitness && (index == 0 || index > query.returns))
    return refuse("no such return path");
  if (kind == QueryKind::inputWitness && !query.hasInputHook()) return refuse("the program has no input hook");
  if (sourcePath.find_first_of("\"\\\n") != std::string::npos) return refuse("unusable path for the program");
  for (const auto& text : query.expectedAssertions)
    if (text.empty() || llvm::StringRef(text).starts_with("pork_cpp_"))
      return refuse("an expected assertion is empty or has the adapter's prefix");

  Prepared out;
  const std::string id = query.identity();
  const std::string line = "#line 1 \"" + sourcePath + "\"\n";
  Expectation& e = out.expectation;
  e.kind = kind;
  e.index = kind == QueryKind::returnWitness ? index : 0;
  e.sourcePath = sourcePath;
  e.function = "pork_cpp_query_" + id;
  e.marker = markerOf(query, kind, index);
  e.memoryLimitMB = options.memoryLimitMB;
  if (kind == QueryKind::safety) e.expectedAssertions = query.expectedAssertions;

  // The hook is an assertion in the input-witness run and nothing in the
  // others. The definitions come first and the line count starts again
  // after them, so that the lines of the program are the same in each run.
  std::string& unit = out.unit;
  unit += "extern \"C\" void __ESBMC_assert(bool, const char*);\n";
  unit += std::string("#define ") + kHook +
          (kind == QueryKind::inputWitness ? " __ESBMC_assert(false, \"" + e.marker + "\")" : " ((void)0)") + "\n";
  if (kind != QueryKind::safety && query.witnessBound)
    unit += "#define PORK_WITNESS_BOUND " + std::to_string(*query.witnessBound) + "UL\n";
  unit += line;
  unit += query.program;
  if (!unit.ends_with("\n")) unit += "\n";
  // The entry of this question, in the submitted file whatever #line
  // directives the program carries. Its name and its assertion hold the
  // identity: the tool's answer has to repeat both.
  std::string condition = "true";
  if (kind == QueryKind::returnWitness)
    condition = query.pathVariable.empty() ? "false" : query.pathVariable + " != " + std::to_string(index);
  unit += line;
  unit += "extern \"C\" int " + query.entry + "();\n";
  unit += "extern \"C\" int " + e.function + "() {\n  (void)" + query.entry + "();\n";
  if (kind != QueryKind::inputWitness) unit += "  __ESBMC_assert(" + condition + ", \"" + e.marker + "\");\n";
  unit += "  return 0;\n}\n";

  auto& a = out.arguments;
  a = {sourcePath, "--std", "c++23", "--function", e.function, "--" + options.solver, "--unwind",
       std::to_string(query.unwind)};
  for (const char* check : kChecks) a.emplace_back(check);
  if (options.memoryLimitMB != 0) {
    a.emplace_back("--memlimit");
    a.push_back(std::to_string(options.memoryLimitMB) + "m");
  }
  a.insert(a.end(), query.flags.begin(), query.flags.end());
  return out;
}

Answer classify(const Expectation& expectation, llvm::StringRef output, const process::Outcome& outcome) {
  Answer answer;
  answer.kind = expectation.kind;
  answer.index = expectation.index;
  auto is = [&](AnswerClass cls, std::string detail) {
    answer.cls = cls;
    answer.detail = std::move(detail);
    return answer;
  };
  auto stopped = [&](Interruption why, std::string detail) {
    answer.interruption = why;
    return is(AnswerClass::interrupted, std::move(detail));
  };
  switch (outcome.ending) {
    case process::Ending::exited: break;
    case process::Ending::timedOut: return stopped(Interruption::timeout, outcome.message);
    case process::Ending::budgetExhausted: return stopped(Interruption::budget, outcome.message);
    case process::Ending::cancelled: return stopped(Interruption::cancelled, outcome.message);
    case process::Ending::crashed:
    case process::Ending::notStarted: return is(AnswerClass::toolError, outcome.message);
  }

  const Parsed p = parse(output);
  answer.toolVersion = p.version;
  answer.passed = count(p, Property::State::passed);
  const int rc = outcome.exitCode;
  const std::string exit = "exit " + std::to_string(rc);

  if (p.outOfMemory)
    return stopped(Interruption::memory, "out of memory" + (expectation.memoryLimitMB != 0
                                             ? " at " + std::to_string(expectation.memoryLimitMB) + " MB"
                                             : std::string()));
  if (!p.errorLine.empty()) return is(AnswerClass::toolError, p.errorLine.substr(0, 250));
  if (rc != 0 && rc != 1) {
    // Killed by the kernel at the address-space limit, without a message.
    if (expectation.memoryLimitMB != 0 && p.successful + p.failed == 0 && p.tables == 0)
      return stopped(Interruption::memory, exit + ", probably out of memory at " +
                                               std::to_string(expectation.memoryLimitMB) + " MB");
    return is(AnswerClass::toolError, "unexpected " + exit);
  }
  if (!p.otherStatus.empty()) return is(AnswerClass::toolError, "unknown final status: " + p.otherStatus);
  if (p.successful + p.failed == 0) return is(AnswerClass::toolError, "no final status (" + exit + ")");
  if (p.successful + p.failed != 1) return is(AnswerClass::toolError, "more than one final status");
  const bool successful = p.successful == 1;
  if (successful != (rc == 0))
    return is(AnswerClass::toolError, std::string("final status ") + (successful ? "SUCCESSFUL" : "FAILED") +
                                          " contradicts " + exit);
  if (p.parsedFiles.size() != 1 || p.parsedFiles.front() != expectation.sourcePath)
    return is(AnswerClass::toolError, "the answer is not about the submitted program");
  if (!p.otherWarning.empty()) return is(AnswerClass::toolError, "unrecognised " + p.otherWarning.substr(0, 250));
  if (!p.malformed.empty())
    return is(AnswerClass::toolError, "unreadable line in the list of properties: " + p.malformed.substr(0, 250));
  if (p.tables != 1 || !p.summary) return is(AnswerClass::toolError, "no complete list of properties");
  const unsigned failed = count(p, Property::State::failed);
  const unsigned notChecked = count(p, Property::State::notChecked);
  if (auto row = llvm::find_if(p.rows, [](const Property& r) { return r.state == Property::State::unknown; });
      row != p.rows.end())
    return is(AnswerClass::toolError, "property with an unknown status: " + describe(*row));
  if (p.summaryTotal != p.rows.size() || p.summaryFailed != failed || p.summaryPassed != answer.passed ||
      p.summaryNotChecked != notChecked)
    return is(AnswerClass::toolError, "the list of properties does not match its summary");
  if (successful != (failed == 0) || successful != p.violations.empty())
    return is(AnswerClass::toolError, "the final status contradicts the list of properties");

  for (const Property& row : p.rows)
    if (row.state == Property::State::failed) answer.findings.push_back(row);

  // A function without a body returns anything: neither a proof nor a
  // finding nor a witness of this program.
  if (!p.missingBodies.empty()) return is(AnswerClass::modelLimit, "no body for " + p.missingBodies.front());
  // std::ranges::find_if, not llvm::find_if: the latter is libstdc++'s
  // __find_if, whose `#pragma GCC unroll 4` Clang could not follow for this
  // loop (-Wpass-failed).
  if (auto row = std::ranges::find_if(answer.findings, unwinding); row != answer.findings.end())
    return is(AnswerClass::modelLimit, "unwinding bound reached: " + describe(*row));
  if (p.notUnwound) return is(AnswerClass::modelLimit, "a loop was not unwound to its end");

  auto mine = [&](const Property& row) { return row.description == expectation.marker; };
  auto here = [&](const Property& row) {
    return row.file == expectation.sourcePath && row.function == expectation.function;
  };
  const auto markers = llvm::count_if(p.rows, mine);
  // Another question's marker: an answer to something else.
  for (const Property& row : p.rows)
    if (llvm::StringRef(row.description).starts_with("pork_cpp_") && !mine(row))
      return is(AnswerClass::toolError, "the answer carries another question's marker");
  if (markers > 1) return is(AnswerClass::toolError, "the marker is listed more than once");
  const auto marker = llvm::find_if(p.rows, mine);
  // The input hook stands in the program, anywhere; the others in the entry.
  if (marker != p.rows.end() && expectation.kind != QueryKind::inputWitness && !here(*marker))
    return is(AnswerClass::toolError, "the marker is listed at another place than the entry of the question");

  if (expectation.kind == QueryKind::safety) {
    if (!successful) {
      if (marker != p.rows.end() && marker->state == Property::State::failed)
        return is(AnswerClass::toolError, "the marker of the safety run is reported as violated");
      std::string detail = describe(answer.findings.front());
      if (answer.findings.size() > 1) detail += " and " + std::to_string(answer.findings.size() - 1) + " more";
      if (notChecked != 0) detail += " (" + std::to_string(notChecked) + " not checked)";
      return is(AnswerClass::suspectedFinding, std::move(detail));
    }
    if (notChecked != 0) return is(AnswerClass::toolError, std::to_string(notChecked) + " properties not checked");
    if (marker == p.rows.end())
      return is(AnswerClass::toolError, "the list of properties lacks the marker of the question");
    for (const auto& text : expectation.expectedAssertions)
      if (llvm::none_of(p.rows, [&](const Property& r) { return r.description == text; }))
        return is(AnswerClass::toolError, "expected property not listed: '" + text + "'");
    return is(AnswerClass::safetyProof, std::to_string(answer.passed) + " properties passed");
  }

  // A witness run.
  if (successful) {
    if (notChecked != 0) return is(AnswerClass::toolError, std::to_string(notChecked) + " properties not checked");
    return is(AnswerClass::missingWitness,
              marker == p.rows.end() ? "no execution reached the marker" : "the marker cannot be violated");
  }
  if (marker == p.rows.end() || marker->state != Property::State::failed || failed != 1)
    return is(AnswerClass::toolError, "a property other than the marker is violated: " + describe(answer.findings.front()));
  if (p.violations.size() != 1 || p.violations.front().description != expectation.marker ||
      (expectation.kind != QueryKind::inputWitness &&
       (p.violations.front().function != expectation.function || p.violations.front().file != expectation.sourcePath)))
    return is(AnswerClass::toolError, "the counterexample is not the one for the marker");
  answer.findings.clear();
  return is(AnswerClass::verifiedWitness, "the marker was reached");
}

namespace {

Status statusOf(AnswerClass cls) {
  switch (cls) {
    case AnswerClass::safetyProof:
    case AnswerClass::verifiedWitness: return Status::proved;
    case AnswerClass::suspectedFinding: return Status::suspectedFinding;
    case AnswerClass::modelLimit: return Status::modelLimit;
    case AnswerClass::missingWitness: return Status::missingWitness;
    case AnswerClass::toolError: return Status::toolError;
    case AnswerClass::interrupted: return Status::interrupted;
  }
  return Status::toolError;
}

Answer runOnce(const Query& query, const Options& options, const std::string& tool, QueryKind kind, unsigned index) {
  Answer failure;
  failure.kind = kind;
  failure.index = kind == QueryKind::returnWitness ? index : 0;
  auto fail = [&](std::string why) {
    failure.cls = AnswerClass::toolError;
    failure.detail = std::move(why);
    return failure;
  };
  process::TempFile source, out, err;
  if (!process::makeTemp(source, "cpp") || !process::makeTemp(out, "out") || !process::makeTemp(err, "err"))
    return fail("cannot create temporary files");
  std::string problem;
  auto prepared = prepare(query, options, kind, index, source.path.str().str(), &problem);
  if (!prepared) return fail(problem);
  {
    std::error_code ec;
    llvm::raw_fd_ostream stream(source.path, ec);
    if (ec) return fail("cannot write the program: " + ec.message());
    stream << prepared->unit;
    stream.close();
    if (stream.has_error()) {
      stream.clear_error();
      return fail("cannot write the program");
    }
  }
  std::vector<llvm::StringRef> args{tool};
  args.insert(args.end(), prepared->arguments.begin(), prepared->arguments.end());
  std::optional<llvm::StringRef> redirects[] = {llvm::StringRef(""), out.path.str(), err.path.str()};
  auto outcome = process::runProcess("esbmc-cpp", tool, args, redirects,
                                     {options.timeoutSeconds, options.memoryLimitMB, {}});
  std::string text;
  if (outcome.ending == process::Ending::exited) {
    auto log = process::readOutputs(out, err);
    if (!log) return fail("cannot read the output of the tool");
    text = std::move(*log);
  }
  return classify(prepared->expectation, text, outcome);
}

}  // namespace

Result ask(const Query& query, const Options& options) {
  Result result;
  result.identity = query.identity();
  auto tool = llvm::sys::findProgramByName(options.esbmc);
  if (!tool || !llvm::sys::fs::can_execute(*tool)) {
    result.detail = "esbmc not found (" + options.esbmc + ")";
    return result;
  }
  // One budget for the whole question.
  ProofBudget local(options.timeoutSeconds);
  ProofBudget* outer = ProofBudget::current();
  ProofBudget::Scope scope(outer || options.timeoutSeconds == 0 ? outer : &local);

  std::vector<std::pair<QueryKind, unsigned>> runs{{QueryKind::safety, 0}};
  if (query.hasInputHook()) runs.emplace_back(QueryKind::inputWitness, 0);
  for (unsigned i = 1; i <= std::clamp(query.returns, 1u, 8u); ++i) runs.emplace_back(QueryKind::returnWitness, i);
  for (auto [kind, index] : runs) {
    result.answers.push_back(runOnce(query, options, *tool, kind, index));
    const Answer& answer = result.answers.back();
    if (!answer.toolVersion.empty()) {
      if (!result.toolVersion.empty() && result.toolVersion != answer.toolVersion) {
        result.status = Status::toolError;
        result.decidedBy = kind;
        result.decidedIndex = answer.index;
        result.detail = "the tool changed version between the runs";
        return result;
      }
      result.toolVersion = answer.toolVersion;
    }
    const bool wanted = answer.cls == (kind == QueryKind::safety ? AnswerClass::safetyProof
                                                                 : AnswerClass::verifiedWitness);
    if (wanted && !answer.toolVersion.empty()) continue;
    result.status = wanted ? Status::toolError : statusOf(answer.cls);
    result.decidedBy = kind;
    result.decidedIndex = answer.index;
    result.interruption = answer.interruption;
    result.detail = wanted ? "the tool did not state its version" : answer.detail;
    result.findings = answer.findings;
    return result;
  }
  result.status = Status::proved;
  result.detail = "safety and " + std::to_string(runs.size() - 1) + " witnesses";
  return result;
}

}  // namespace pork::esbmc_cpp
