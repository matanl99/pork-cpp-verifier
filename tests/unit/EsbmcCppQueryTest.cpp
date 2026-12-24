#include "CppQuery.hpp"

#include "ProofBudget.hpp"

#include <gtest/gtest.h>

#include <llvm/ADT/SmallString.h>
#include <llvm/Support/FileSystem.h>
#include <llvm/Support/Path.h>
#include <llvm/Support/Program.h>
#include <llvm/Support/raw_ostream.h>

#include <atomic>
#include <chrono>
#include <thread>

using namespace pork::esbmc_cpp;
namespace process = pork::process;

namespace {

// ---- classify(): simulated answers -----------------------------------

constexpr const char* kPath = "/t/q.cpp";
constexpr const char* kEntry = "pork_cpp_query_00000000000000ab";
constexpr const char* kVersion = "ESBMC version 8.6.0 64-bit x86_64 linux\n";

Expectation expect(QueryKind kind, unsigned index = 0) {
  Expectation e;
  e.kind = kind;
  e.index = index;
  e.sourcePath = kPath;
  e.function = kEntry;
  e.marker = kind == QueryKind::safety         ? "pork_cpp_safety_00000000000000ab"
             : kind == QueryKind::inputWitness ? "pork_cpp_input_00000000000000ab"
                                               : "pork_cpp_return_00000000000000ab_" + std::to_string(index);
  return e;
}

process::Outcome exited(int code) { return {process::Ending::exited, code, {}}; }

std::string head() { return std::string("Parsing ") + kPath + "\nConverting\nStarting Bounded Model Checking\n"; }
std::string row(const char* status, const std::string& id, unsigned line, const std::string& text) {
  return std::string("  ") + status + "  [" + id + "]  line " + std::to_string(line) + "  " + text + "\n";
}
std::string inEntry() { return std::string(kPath) + ", function " + kEntry + "\n"; }
std::string markerRow(const char* status, const Expectation& e) {
  return inEntry() + row(status, std::string(kEntry) + ".assertion.1", 4, e.marker);
}
std::string violated(const std::string& function, const std::string& text) {
  return std::string("[Counterexample]\n\nState 1 file ") + kPath + " line 4 column 3 function " + function +
         " thread 0\n----------------------------------------------------\nViolated property:\n  file " + kPath +
         " line 4 column 3 function " + function + "\n  " + text + "\n  0\n\n";
}

// A complete safety answer as ESBMC 8.6 prints it.
std::string safeAnswer(const Expectation& e) {
  return head() + "\n** Results:\n" + std::string(kPath) + ", function checked\n" +
         row("PASSED", "checked.division-by-zero.1", 5, "division by zero") + markerRow("PASSED", e) +
         "\n** 0 of 2 properties failed, 2 passed\n\nVERIFICATION SUCCESSFUL\n" + kVersion;
}

std::string witnessAnswer(const Expectation& e) {
  return head() + violated(kEntry, e.marker) + "\n** Results:\n" + markerRow("FAILED", e) +
         "\n** 1 of 1 properties failed\n\nVERIFICATION FAILED\n" + kVersion;
}

std::string replaced(std::string text, const std::string& from, const std::string& to) {
  auto at = text.find(from);
  EXPECT_NE(at, std::string::npos) << from;
  if (at != std::string::npos) text.replace(at, from.size(), to);
  return text;
}

}  // namespace

TEST(EsbmcCppClassify, ACompleteSafetyAnswerIsASafetyProof) {
  auto e = expect(QueryKind::safety);
  Answer a = classify(e, safeAnswer(e), exited(0));
  EXPECT_EQ(a.cls, AnswerClass::safetyProof) << a.detail;
  EXPECT_EQ(a.passed, 2u);
  EXPECT_EQ(a.toolVersion, "ESBMC version 8.6.0 64-bit x86_64 linux");
}

TEST(EsbmcCppClassify, TheTextSuccessfulAloneIsNoProof) {
  auto e = expect(QueryKind::safety);
  EXPECT_EQ(classify(e, "VERIFICATION SUCCESSFUL\n", exited(0)).cls, AnswerClass::toolError);
  // With the right file but no list of properties.
  EXPECT_EQ(classify(e, head() + "VERIFICATION SUCCESSFUL\n" + kVersion, exited(0)).cls, AnswerClass::toolError);
  // An exit code of 0 with no final status.
  EXPECT_EQ(classify(e, head(), exited(0)).cls, AnswerClass::toolError);
}

TEST(EsbmcCppClassify, ASafetyAnswerWithoutTheMarkerIsNoProof) {
  auto e = expect(QueryKind::safety);
  std::string text = head() + "\n** Results:\n" + kPath + ", function checked\n" +
                     row("PASSED", "checked.division-by-zero.1", 5, "division by zero") +
                     "\n** 0 of 1 properties failed, 1 passed\n\nVERIFICATION SUCCESSFUL\n" + kVersion;
  Answer a = classify(e, text, exited(0));
  EXPECT_EQ(a.cls, AnswerClass::toolError);
  EXPECT_EQ(a.detail, "the list of properties lacks the marker of the question");
}

TEST(EsbmcCppClassify, AnotherQuestionsMarkerIsNoProof) {
  auto e = expect(QueryKind::safety);
  auto other = e;
  other.marker = "pork_cpp_safety_00000000000000cd";
  EXPECT_EQ(classify(e, safeAnswer(other), exited(0)).cls, AnswerClass::toolError);
  // The right marker under another entry.
  std::string moved = replaced(safeAnswer(e), std::string(", function ") + kEntry, ", function pork_cpp_query_ffff");
  EXPECT_EQ(classify(e, moved, exited(0)).cls, AnswerClass::toolError);
  // The answer names another file.
  std::string file = replaced(safeAnswer(e), std::string("Parsing ") + kPath, "Parsing /t/other.cpp");
  EXPECT_EQ(classify(e, file, exited(0)).detail, "the answer is not about the submitted program");
}

TEST(EsbmcCppClassify, NotCheckedIsNeverAProof) {
  auto e = expect(QueryKind::safety);
  std::string text = replaced(safeAnswer(e), "  PASSED  [checked.division-by-zero.1]",
                              "  NOT CHECKED  [checked.division-by-zero.1]");
  text = replaced(text, "** 0 of 2 properties failed, 2 passed", "** 0 of 2 properties failed, 1 passed, 1 not checked");
  Answer a = classify(e, text, exited(0));
  EXPECT_EQ(a.cls, AnswerClass::toolError);
  EXPECT_EQ(a.detail, "1 properties not checked");
  // A status this adapter does not know.
  std::string unknown = replaced(safeAnswer(e), "  PASSED  [checked.division-by-zero.1]",
                                 "  SKIPPED  [checked.division-by-zero.1]");
  EXPECT_EQ(classify(e, unknown, exited(0)).cls, AnswerClass::toolError);
}

TEST(EsbmcCppClassify, ContradictionsAreToolErrors) {
  auto e = expect(QueryKind::safety);
  const std::string good = safeAnswer(e);
  // Final status against exit code.
  EXPECT_EQ(classify(e, good, exited(1)).cls, AnswerClass::toolError);
  // Both final statuses.
  EXPECT_EQ(classify(e, good + "VERIFICATION FAILED\n", exited(0)).cls, AnswerClass::toolError);
  // A final status this adapter does not know.
  EXPECT_EQ(classify(e, replaced(good, "VERIFICATION SUCCESSFUL", "VERIFICATION UNKNOWN"), exited(0)).cls,
            AnswerClass::toolError);
  // A summary that does not match the rows.
  EXPECT_EQ(classify(e, replaced(good, "** 0 of 2 properties failed, 2 passed", "** 0 of 3 properties failed, 3 passed"),
                     exited(0)).cls,
            AnswerClass::toolError);
  // A failed row under a successful status.
  std::string failedRow = replaced(good, "  PASSED  [checked.division-by-zero.1]", "  FAILED  [checked.division-by-zero.1]");
  failedRow = replaced(failedRow, "** 0 of 2 properties failed, 2 passed", "** 1 of 2 properties failed, 1 passed");
  EXPECT_EQ(classify(e, failedRow, exited(0)).cls, AnswerClass::toolError);
  // An error line beside a successful status.
  EXPECT_EQ(classify(e, "ERROR: something\n" + good, exited(0)).cls, AnswerClass::toolError);
  // A warning this adapter does not know.
  EXPECT_EQ(classify(e, "WARNING: something new\n" + good, exited(0)).cls, AnswerClass::toolError);
  // An exit code that is neither 0 nor 1.
  EXPECT_EQ(classify(e, good, exited(3)).cls, AnswerClass::toolError);
}

TEST(EsbmcCppClassify, AViolatedPropertyIsASuspectedFinding) {
  auto e = expect(QueryKind::safety);
  std::string text = head() + violated("checked", "division by zero") + "\n** Results:\n" + kPath + ", function checked\n" +
                     row("NOT CHECKED", "checked.arithmetic-overflow.1", 5, "arithmetic overflow on div") +
                     row("FAILED", "checked.division-by-zero.1", 5, "division by zero [a1::1 != 0]") +
                     markerRow("PASSED", e) +
                     "\n** 1 of 3 properties failed, 1 passed, 1 not checked\n   (this mode stops at the first violation)\n\n"
                     "VERIFICATION FAILED\n" + kVersion;
  Answer a = classify(e, text, exited(1));
  ASSERT_EQ(a.cls, AnswerClass::suspectedFinding) << a.detail;
  ASSERT_EQ(a.findings.size(), 1u);
  EXPECT_EQ(a.findings[0].description, "division by zero");
  EXPECT_EQ(a.findings[0].function, "checked");
  EXPECT_EQ(a.findings[0].line, 5u);
  EXPECT_EQ(a.findings[0].id, "checked.division-by-zero.1");
}

TEST(EsbmcCppClassify, UnwindingAndMissingBodiesAreModelLimits) {
  auto e = expect(QueryKind::safety);
  std::string loop = head() + violated("checked", "unwinding assertion loop 3") + "\n** Results:\n" + kPath +
                     ", function checked\n" + row("FAILED", "checked.assertion.1", 3, "unwinding assertion loop 3") +
                     "\n** 1 of 1 properties failed\n\nVERIFICATION FAILED\n" + kVersion;
  EXPECT_EQ(classify(e, loop, exited(1)).cls, AnswerClass::modelLimit);
  // A callee without a body: every other row passed.
  Answer body = classify(e, "WARNING: no body for function ext#I#\n" + safeAnswer(e), exited(0));
  EXPECT_EQ(body.cls, AnswerClass::modelLimit);
  EXPECT_EQ(body.detail, "no body for ext#I#");
}

TEST(EsbmcCppClassify, InterruptionsAreTyped) {
  auto e = expect(QueryKind::safety);
  e.memoryLimitMB = 64;
  Answer t = classify(e, "", {process::Ending::timedOut, 0, "esbmc-cpp timed out"});
  EXPECT_EQ(t.cls, AnswerClass::interrupted);
  EXPECT_EQ(t.interruption, Interruption::timeout);
  EXPECT_EQ(classify(e, "", {process::Ending::budgetExhausted, 0, "budget"}).interruption, Interruption::budget);
  EXPECT_EQ(classify(e, "", {process::Ending::cancelled, 0, "cancelled"}).interruption, Interruption::cancelled);
  EXPECT_EQ(classify(e, "", {process::Ending::crashed, -2, "crashed"}).cls, AnswerClass::toolError);
  EXPECT_EQ(classify(e, "", {process::Ending::notStarted, 0, "cannot run"}).cls, AnswerClass::toolError);
  Answer m = classify(e, head() + "ERROR: Out of memory\n" + kVersion, exited(6));
  EXPECT_EQ(m.cls, AnswerClass::interrupted);
  EXPECT_EQ(m.interruption, Interruption::memory);
  // Killed at the limit without a word.
  EXPECT_EQ(classify(e, head(), exited(134)).interruption, Interruption::memory);
  // An interrupted run that had already printed a success is still interrupted.
  EXPECT_EQ(classify(e, safeAnswer(e), {process::Ending::timedOut, 0, "timed out"}).cls, AnswerClass::interrupted);
}

TEST(EsbmcCppClassify, AWitnessIsTheMarkerViolatedAtTheEntry) {
  auto e = expect(QueryKind::returnWitness, 2);
  Answer a = classify(e, witnessAnswer(e), exited(1));
  EXPECT_EQ(a.cls, AnswerClass::verifiedWitness) << a.detail;
  EXPECT_EQ(a.index, 2u);
  EXPECT_TRUE(a.findings.empty());
}

TEST(EsbmcCppClassify, AWrongMarkerIsNoWitness) {
  auto e = expect(QueryKind::returnWitness, 2);
  // The witness of another return path of the same question.
  EXPECT_EQ(classify(e, witnessAnswer(expect(QueryKind::returnWitness, 1)), exited(1)).cls, AnswerClass::toolError);
  // A marker without the identity of the question.
  auto old = e;
  old.marker = "pork_cpp_return";
  EXPECT_EQ(classify(e, witnessAnswer(old), exited(1)).cls, AnswerClass::toolError);
  // The marker in the list, the counterexample for something else.
  std::string trace = replaced(witnessAnswer(e), "  " + e.marker + "\n  0", "  division by zero\n  0");
  EXPECT_EQ(classify(e, trace, exited(1)).cls, AnswerClass::toolError);
  // The marker violated in another function than the entry of the question.
  std::string place = replaced(witnessAnswer(e), std::string("function ") + kEntry + "\n  " + e.marker,
                               "function checked\n  " + e.marker);
  EXPECT_EQ(classify(e, place, exited(1)).cls, AnswerClass::toolError);
  // Another property violated beside the marker.
  std::string two = replaced(witnessAnswer(e), "\n** 1 of 1 properties failed",
                             std::string(kPath) + ", function checked\n" +
                                 row("FAILED", "checked.division-by-zero.1", 5, "division by zero") +
                                 "\n** 2 of 2 properties failed");
  EXPECT_EQ(classify(e, two, exited(1)).cls, AnswerClass::toolError);
}

TEST(EsbmcCppClassify, NoWitnessIsAMissingWitness) {
  auto e = expect(QueryKind::returnWitness, 1);
  // The marker holds: no execution reaches the return.
  std::string holds = head() + "\n** Results:\n" + markerRow("PASSED", e) +
                      "\n** 0 of 1 properties failed, 1 passed\n\nVERIFICATION SUCCESSFUL\n" + kVersion;
  Answer a = classify(e, holds, exited(0));
  EXPECT_EQ(a.cls, AnswerClass::missingWitness);
  EXPECT_EQ(a.detail, "the marker cannot be violated");
  // The marker is not even listed: the model never got past the call.
  std::string absent = head() + "\n** Results:\n/esbmc-vfs/cpp/vector, function assign\n" +
                       row("PASSED", "assign.object-out-of-bounds.1", 468, "dereference failure: Access to object out of bounds") +
                       "/esbmc-vfs/cpp/string\n" + row("PASSED", "global.arithmetic-overflow.1", 38, "arithmetic overflow on neg") +
                       "\n** 0 of 2 properties failed, 2 passed\n\nVERIFICATION SUCCESSFUL\n" + kVersion;
  Answer b = classify(e, absent, exited(0));
  EXPECT_EQ(b.cls, AnswerClass::missingWitness);
  EXPECT_EQ(b.detail, "no execution reached the marker");
  // A success-only tool is not even that.
  EXPECT_EQ(classify(e, "VERIFICATION SUCCESSFUL\n", exited(0)).cls, AnswerClass::toolError);
}

TEST(EsbmcCppClassify, AnExpectedAssertionMustBeListed) {
  auto e = expect(QueryKind::safety);
  e.expectedAssertions = {"receiver invariant"};
  EXPECT_EQ(classify(e, safeAnswer(e), exited(0)).detail, "expected property not listed: 'receiver invariant'");
  std::string with = replaced(safeAnswer(e), row("PASSED", "checked.division-by-zero.1", 5, "division by zero"),
                              row("PASSED", "checked.assertion.1", 5, "receiver invariant"));
  EXPECT_EQ(classify(e, with, exited(0)).cls, AnswerClass::safetyProof);
}

// ---- prepare() -----------------------------------------------------------

namespace {

Query query(std::string program) {
  Query q;
  q.program = std::move(program);
  return q;
}

}  // namespace

TEST(EsbmcCppPrepare, TheIdentityCoversEveryPartOfTheQuestion) {
  Query q = query("int f();\n");
  const std::string id = q.identity();
  EXPECT_EQ(id.size(), 16u);
  auto differs = [&](auto change) {
    Query other = q;
    change(other);
    return other.identity() != id;
  };
  EXPECT_TRUE(differs([](Query& o) { o.program += " "; }));
  EXPECT_TRUE(differs([](Query& o) { o.entry = "other"; }));
  EXPECT_TRUE(differs([](Query& o) { o.flags = {"--unsigned-overflow-check"}; }));
  EXPECT_TRUE(differs([](Query& o) { o.unwind = 2; }));
  EXPECT_TRUE(differs([](Query& o) { o.returns = 2; }));
  EXPECT_TRUE(differs([](Query& o) { o.pathVariable = "path"; }));
  EXPECT_TRUE(differs([](Query& o) { o.witnessBound = 0; }));
  EXPECT_TRUE(differs([](Query& o) { o.expectedAssertions = {"x"}; }));
  // Moving text between neighbouring fields is a change too.
  Query a = q, b = q;
  a.flags = {"-D", "AB"};
  b.flags = {"-DA", "B"};
  EXPECT_NE(a.identity(), b.identity());
}

TEST(EsbmcCppPrepare, EachRunHasItsOwnEntryAndMarker) {
  Query q = query("static int path;\nextern \"C\" int pork_cpp_probe() { path = 1; return 0; }\n");
  q.returns = 2;
  q.pathVariable = "path";
  q.witnessBound = 16;
  Options options;
  options.memoryLimitMB = 512;
  auto safety = prepare(q, options, QueryKind::safety, 0, "/t/q.cpp");
  auto second = prepare(q, options, QueryKind::returnWitness, 2, "/t/q.cpp");
  ASSERT_TRUE(safety && second);
  const std::string id = q.identity();
  EXPECT_EQ(safety->expectation.function, "pork_cpp_query_" + id);
  EXPECT_EQ(safety->expectation.marker, "pork_cpp_safety_" + id);
  EXPECT_EQ(second->expectation.marker, "pork_cpp_return_" + id + "_2");
  EXPECT_NE(safety->unit.find("__ESBMC_assert(true, \"pork_cpp_safety_" + id + "\")"), std::string::npos);
  EXPECT_NE(second->unit.find("__ESBMC_assert(path != 2, \"pork_cpp_return_" + id + "_2\")"), std::string::npos);
  // The bound of the sizes is for witnesses only.
  EXPECT_EQ(safety->unit.find("PORK_WITNESS_BOUND"), std::string::npos);
  EXPECT_NE(second->unit.find("#define PORK_WITNESS_BOUND 16UL"), std::string::npos);
  const std::vector<std::string> arguments{"/t/q.cpp", "--std", "c++23", "--function", "pork_cpp_query_" + id,
                                           "--bitwuzla", "--unwind", "1", "--overflow-check", "--nan-check",
                                           "--ub-shift-check", "--memlimit", "512m"};
  EXPECT_EQ(safety->arguments, arguments);
  EXPECT_EQ(second->arguments, arguments);
}

TEST(EsbmcCppPrepare, AQuestionThatCannotBeAskedIsRefused) {
  Options options;
  auto refused = [&](auto change, QueryKind kind = QueryKind::safety, unsigned index = 0) {
    Query q = query("extern \"C\" int pork_cpp_probe() { return 0; }\n");
    Options o = options;
    change(q, o);
    std::string why;
    return !prepare(q, o, kind, index, "/t/q.cpp", &why) && !why.empty();
  };
  EXPECT_FALSE(refused([](Query&, Options&) {}));
  for (const char* flag : {"--no-unwinding-assertions", "--no-assertions", "--partial-loops", "--no-div-by-zero-check",
                           "--function", "--claim", "--result-only", "-I"})
    EXPECT_TRUE(refused([&](Query& q, Options&) { q.flags = {flag}; })) << flag;
  EXPECT_FALSE(refused([](Query& q, Options&) {
    q.flags = {"-I", "/x", "-D", "A=1", "--include-file", "/m.hpp", "--unsigned-overflow-check"};
  }));
  EXPECT_TRUE(refused([](Query& q, Options&) { q.returns = 0; }));
  EXPECT_TRUE(refused([](Query& q, Options&) { q.returns = 9; q.pathVariable = "path"; }));
  EXPECT_TRUE(refused([](Query& q, Options&) { q.returns = 2; }));
  EXPECT_TRUE(refused([](Query& q, Options&) { q.unwind = 0; }));
  EXPECT_TRUE(refused([](Query& q, Options&) { q.entry = "a b"; }));
  EXPECT_TRUE(refused([](Query& q, Options&) { q.pathVariable = "p); x("; }));
  EXPECT_TRUE(refused([](Query&, Options& o) { o.solver = "no-such"; }));
  EXPECT_TRUE(refused([](Query& q, Options&) { q.expectedAssertions = {"pork_cpp_safety_x"}; }));
  EXPECT_TRUE(refused([](Query&, Options&) {}, QueryKind::returnWitness, 2));
  EXPECT_TRUE(refused([](Query&, Options&) {}, QueryKind::inputWitness));
}

// ---- ask(): a scripted tool ---------------------------------------------

namespace {

// A directory with a shell script that answers as the tool. The script
// sees: $src (the program), $fn (the entry), $marker (the assertion text
// of the run, empty in an input-witness run handled by $hook) and $kind
// (safety, input or return).
class Scripted : public ::testing::Test {
 protected:
  llvm::SmallString<128> dir_;
  void SetUp() override { ASSERT_FALSE(llvm::sys::fs::createUniqueDirectory("pork-cppquery", dir_)); }
  void TearDown() override { llvm::sys::fs::remove_directories(dir_); }

  Options tool(const std::string& body) {
    llvm::SmallString<128> path(dir_);
    llvm::sys::path::append(path, "esbmc");
    std::error_code ec;
    {
      llvm::raw_fd_ostream os(path, ec);
      os << "#!/bin/sh\nsrc=\"$1\"\nfn=\"$5\"\n"
            "marker=$(grep -o '\"pork_cpp_[a-z]*_[0-9a-f_]*\"' \"$src\" | tr -d '\"' | tail -n 1)\n"
            "case \"$marker\" in pork_cpp_safety_*) kind=safety;; pork_cpp_input_*) kind=input;; *) kind=return;; esac\n"
            "ok() { echo \"Parsing $src\"; echo; echo '** Results:'; echo \"$src, function $fn\";\n"
            "  echo \"  PASSED  [$fn.assertion.1]  line 4  $marker\"; echo; echo '** 0 of 1 properties failed, 1 passed';\n"
            "  echo; echo 'VERIFICATION SUCCESSFUL'; echo 'ESBMC version 0.0.0 scripted'; exit 0; }\n"
            "reached() { echo \"Parsing $src\"; echo 'Violated property:'; echo \"  file $src line 4 column 3 function $fn\";\n"
            "  echo \"  ${1:-$marker}\"; echo '  0'; echo; echo '** Results:'; echo \"$src, function $fn\";\n"
            "  echo \"  FAILED  [$fn.assertion.1]  line 4  ${1:-$marker}\"; echo; echo '** 1 of 1 properties failed';\n"
            "  echo; echo 'VERIFICATION FAILED'; echo 'ESBMC version 0.0.0 scripted'; exit 1; }\n"
            "honest() { if [ $kind = safety ]; then ok; else reached; fi; }\n"
         << body << "\n";
    }
    EXPECT_FALSE(ec);
    EXPECT_FALSE(llvm::sys::fs::setPermissions(path, llvm::sys::fs::all_all));
    Options options;
    options.esbmc = path.str().str();
    options.timeoutSeconds = 20;
    return options;
  }

  static Query twoReturns() {
    Query q = query("static int path;\nextern \"C\" int pork_cpp_probe() { path = 1; return 0; }\n");
    q.returns = 2;
    q.pathVariable = "path";
    return q;
  }
};

}  // namespace

TEST_F(Scripted, AnHonestToolProves) {
  Result r = ask(twoReturns(), tool("honest"));
  EXPECT_EQ(r.status, Status::proved) << r.detail;
  ASSERT_EQ(r.answers.size(), 3u);
  EXPECT_EQ(r.answers[0].cls, AnswerClass::safetyProof);
  EXPECT_EQ(r.answers[2].cls, AnswerClass::verifiedWitness);
  EXPECT_EQ(r.answers[2].index, 2u);
  EXPECT_EQ(r.toolVersion, "ESBMC version 0.0.0 scripted");
  EXPECT_EQ(r.identity, twoReturns().identity());
}

TEST_F(Scripted, ASuccessOnlyToolProvesNothing) {
  Result r = ask(twoReturns(), tool("echo 'VERIFICATION SUCCESSFUL'"));
  EXPECT_EQ(r.status, Status::toolError);
  EXPECT_EQ(r.decidedBy, QueryKind::safety);
  EXPECT_EQ(r.answers.size(), 1u);
}

TEST_F(Scripted, ASilentSuccessfulProcessProvesNothing) {
  EXPECT_EQ(ask(twoReturns(), tool("exit 0")).status, Status::toolError);
}

TEST_F(Scripted, EveryReturnNeedsItsOwnWitness) {
  // The second return has no witness: the run holds its marker.
  Result r = ask(twoReturns(), tool("case \"$marker\" in *_2) ok;; esac\nhonest"));
  EXPECT_EQ(r.status, Status::missingWitness) << r.detail;
  EXPECT_EQ(r.decidedBy, QueryKind::returnWitness);
  EXPECT_EQ(r.decidedIndex, 2u);
  EXPECT_EQ(r.answers.size(), 3u);
}

TEST_F(Scripted, AWitnessForAnotherReturnIsRefused) {
  // The tool answers the second witness with the marker of the first.
  Result r = ask(twoReturns(), tool("case \"$marker\" in *_2) reached \"${marker%_2}_1\";; esac\nhonest"));
  EXPECT_EQ(r.status, Status::toolError) << r.detail;
  EXPECT_EQ(r.decidedIndex, 2u);
}

TEST_F(Scripted, NotCheckedInTheSafetyRunIsRefused) {
  Result r = ask(twoReturns(), tool(
      "if [ $kind = safety ]; then echo \"Parsing $src\"; echo '** Results:'; echo \"$src, function $fn\";\n"
      "echo \"  PASSED  [$fn.assertion.1]  line 4  $marker\"; echo \"  NOT CHECKED  [$fn.overflow.1]  line 3  arithmetic overflow on add\";\n"
      "echo; echo '** 0 of 2 properties failed, 1 passed, 1 not checked'; echo; echo 'VERIFICATION SUCCESSFUL';\n"
      "echo 'ESBMC version 0.0.0 scripted'; exit 0; fi\nhonest"));
  EXPECT_EQ(r.status, Status::toolError);
  EXPECT_EQ(r.detail, "1 properties not checked");
}

TEST_F(Scripted, AnAnswerWithoutAVersionIsRefused) {
  Result r = ask(twoReturns(), tool("honest | grep -v '^ESBMC version'\nexit 0"));
  EXPECT_NE(r.status, Status::proved);
}

TEST_F(Scripted, ACrashIsAToolError) {
  Result r = ask(twoReturns(), tool("kill -SEGV $$"));
  EXPECT_EQ(r.status, Status::toolError) << r.detail;
}

TEST_F(Scripted, TheTimeLimitInterrupts) {
  Options options = tool("exec sleep 30");
  options.timeoutSeconds = 1;
  auto start = std::chrono::steady_clock::now();
  Result r = ask(twoReturns(), options);
  EXPECT_EQ(r.status, Status::interrupted) << r.detail;
  EXPECT_NE(r.interruption, Interruption::none);
  EXPECT_NE(r.interruption, Interruption::cancelled);
  EXPECT_LT(std::chrono::steady_clock::now() - start, std::chrono::seconds(10));
}

TEST_F(Scripted, SafetyAndWitnessesShareOneBudget) {
  // The safety run uses most of the time; the witness may not start a
  // limit of its own.
  Options options = tool("if [ $kind = safety ]; then sleep 2; ok; fi\nexec sleep 30");
  options.timeoutSeconds = 3;
  auto start = std::chrono::steady_clock::now();
  Result r = ask(twoReturns(), options);
  auto took = std::chrono::steady_clock::now() - start;
  EXPECT_EQ(r.status, Status::interrupted) << r.detail;
  EXPECT_EQ(r.decidedBy, QueryKind::returnWitness);
  EXPECT_EQ(r.interruption, Interruption::budget);
  EXPECT_LT(took, std::chrono::milliseconds(4500));
  ASSERT_EQ(r.answers.size(), 2u);
  EXPECT_EQ(r.answers[0].cls, AnswerClass::safetyProof);
}

TEST_F(Scripted, TheCallersBudgetIsUsed) {
  Options options = tool("exec sleep 30");
  options.timeoutSeconds = 0;
  pork::ProofBudget budget(1);
  pork::ProofBudget::Scope scope(&budget);
  auto start = std::chrono::steady_clock::now();
  Result r = ask(twoReturns(), options);
  EXPECT_EQ(r.status, Status::interrupted);
  EXPECT_EQ(r.interruption, Interruption::budget);
  EXPECT_LT(std::chrono::steady_clock::now() - start, std::chrono::seconds(10));
}

TEST_F(Scripted, ACancellationInterruptsSafetyAndWitnesses) {
  for (const char* body : {"exec sleep 30", "if [ $kind = safety ]; then ok; fi\nexec sleep 30"}) {
    Options options = tool(body);
    std::atomic<bool> cancel = false;
    std::thread other([&] {
      std::this_thread::sleep_for(std::chrono::milliseconds(700));
      cancel = true;
    });
    process::CancelScope scope(cancel);
    auto start = std::chrono::steady_clock::now();
    Result r = ask(twoReturns(), options);
    other.join();
    EXPECT_EQ(r.status, Status::interrupted) << r.detail;
    EXPECT_EQ(r.interruption, Interruption::cancelled);
    EXPECT_LT(std::chrono::steady_clock::now() - start, std::chrono::seconds(10));
  }
}

TEST(EsbmcCppAsk, AMissingToolIsAToolError) {
  Options options;
  options.esbmc = "/nonexistent/esbmc";
  Result r = ask(query("extern \"C\" int pork_cpp_probe() { return 0; }\n"), options);
  EXPECT_EQ(r.status, Status::toolError);
  EXPECT_TRUE(r.answers.empty());
}

// ---- ask(): the real tool -----------------------------------------------

namespace {

class Real : public ::testing::Test {
 protected:
  void SetUp() override {
    if (!llvm::sys::findProgramByName("esbmc")) GTEST_SKIP() << "esbmc not on PATH";
  }
  static Options options() {
    Options o;
    o.timeoutSeconds = 60;
    o.memoryLimitMB = 4096;
    return o;
  }
  // The shape of the integer programs: `checked` with one numbered return per path.
  static Query integers(const std::string& parameters, const std::string& body, unsigned returns,
                        const std::string& arguments) {
    Query q;
    q.program = "extern \"C\" int nondet_pork_int_0();\nextern \"C\" int nondet_pork_int_1();\n"
                "extern \"C\" void __ESBMC_assume(bool);\nextern \"C\" void __ESBMC_assert(bool, const char*);\n"
                "int external(int);\nstatic int path;\n"
                "int checked(" + parameters + ") { " + body + " }\n"
                "extern \"C\" int pork_cpp_probe() {\n  volatile int result = checked(" + arguments + ");\n"
                "  (void)result;\n  return 0;\n}\n";
    q.returns = returns;
    q.pathVariable = "path";
    return q;
  }
  static Query two(const std::string& body, unsigned returns) {
    return integers("int a0, int a1", body, returns, "nondet_pork_int_0(), nondet_pork_int_1()");
  }
};

}  // namespace

TEST_F(Real, AGuardedDivisionIsProvedWithBothReturns) {
  Result r = ask(two("if (a1 <= 0) { path = 1; return 0; } int answer = a0 / a1; path = 2; return answer;", 2), options());
  EXPECT_EQ(r.status, Status::proved) << r.detail;
  ASSERT_EQ(r.answers.size(), 3u);
  EXPECT_GE(r.answers[0].passed, 3u);  // division by zero, overflow on div, the marker
  EXPECT_TRUE(llvm::StringRef(r.toolVersion).starts_with("ESBMC version "));
}

TEST_F(Real, AnUnguardedDivisionIsASuspectedFinding) {
  Result r = ask(two("int answer = a0 / a1; path = 1; return answer;", 1), options());
  ASSERT_EQ(r.status, Status::suspectedFinding) << r.detail;
  EXPECT_EQ(r.decidedBy, QueryKind::safety);
  ASSERT_FALSE(r.findings.empty());
  EXPECT_EQ(r.findings[0].function, "checked");
  EXPECT_EQ(r.findings[0].line, 7u);  // the line of the submitted program
  EXPECT_EQ(r.answers.size(), 1u);
}

TEST_F(Real, AnOverflowIsASuspectedFinding) {
  Result r = ask(two("int answer = a0 + a1; path = 1; return answer;", 1), options());
  ASSERT_EQ(r.status, Status::suspectedFinding) << r.detail;
  EXPECT_EQ(r.findings[0].description, "arithmetic overflow on add");
}

TEST_F(Real, ALoopBeyondTheBoundIsAModelLimit) {
  Result r = ask(two("while (a1 > 0) --a1; path = 1; return a0;", 1), options());
  EXPECT_EQ(r.status, Status::modelLimit) << r.detail;
}

TEST_F(Real, ACalleeWithoutABodyIsAModelLimit) {
  Result r = ask(two("int answer = external(a0) & a1; path = 1; return answer;", 1), options());
  EXPECT_EQ(r.status, Status::modelLimit) << r.detail;
}

TEST_F(Real, AnUnreachableReturnIsAMissingWitness) {
  Result r = ask(two("if (a0 == a0) { path = 1; return 1; } path = 2; return 0;", 2), options());
  EXPECT_EQ(r.status, Status::missingWitness) << r.detail;
  EXPECT_EQ(r.decidedBy, QueryKind::returnWitness);
  EXPECT_EQ(r.decidedIndex, 2u);
}

TEST_F(Real, AWrongCountOfReturnsIsNotProved) {
  // The program numbers one return; the question requires two.
  Result r = ask(two("path = 1; return a0 & a1;", 2), options());
  EXPECT_EQ(r.status, Status::missingWitness) << r.detail;
  EXPECT_EQ(r.decidedIndex, 2u);
}

TEST_F(Real, AnInputHookNeedsAnAdmittedInput) {
  const std::string tail = " PORK_CPP_INPUT_WITNESS; int answer = 100 / a1; path = 1; return answer + (a0 & 1);";
  Result some = ask(two("__ESBMC_assume(a1 > 3);" + tail, 1), options());
  EXPECT_EQ(some.status, Status::proved) << some.detail;
  ASSERT_EQ(some.answers.size(), 3u);
  EXPECT_EQ(some.answers[1].kind, QueryKind::inputWitness);
  EXPECT_EQ(some.answers[1].cls, AnswerClass::verifiedWitness);
  // No input is admitted: the safety run passes on nothing.
  Result none = ask(two("__ESBMC_assume(a1 > 3 && a1 < 2);" + tail, 1), options());
  EXPECT_EQ(none.status, Status::missingWitness) << none.detail;
  EXPECT_EQ(none.decidedBy, QueryKind::inputWitness);
  ASSERT_FALSE(none.answers.empty());
  EXPECT_EQ(none.answers[0].cls, AnswerClass::safetyProof);
}

TEST_F(Real, AnExpectedAssertionMustBeChecked) {
  Query q = two("int answer = a0 & 7; __ESBMC_assert(answer >= 0, \"receiver invariant\"); path = 1; return answer;", 1);
  q.expectedAssertions = {"receiver invariant"};
  EXPECT_EQ(ask(q, options()).status, Status::proved);
  q.expectedAssertions = {"receiver invariant", "another invariant"};
  Result r = ask(q, options());
  EXPECT_EQ(r.status, Status::toolError);
  EXPECT_EQ(r.detail, "expected property not listed: 'another invariant'");
}

TEST_F(Real, AProgramThatDoesNotCompileIsAToolError) {
  Result r = ask(two("return a0 +;", 1), options());
  EXPECT_EQ(r.status, Status::toolError) << r.detail;
}

TEST_F(Real, AnEntryWithoutABodyIsAModelLimit) {
  Query q = two("path = 1; return a0 & a1;", 1);
  q.entry = "pork_cpp_other";
  Result r = ask(q, options());
  EXPECT_EQ(r.status, Status::modelLimit) << r.detail;
  EXPECT_EQ(r.answers.size(), 1u);
}

TEST_F(Real, ARefusedFlagIsNotRun) {
  Query q = two("while (a1 > 0) --a1; path = 1; return a0;", 1);
  q.flags = {"--no-unwinding-assertions"};
  Result r = ask(q, options());
  EXPECT_EQ(r.status, Status::toolError);
  EXPECT_EQ(r.detail, "flag not accepted for a proof: --no-unwinding-assertions");
}

TEST_F(Real, UnsignedWrapIsCheckedOnRequest) {
  Query q = integers("unsigned a0", "unsigned answer = a0 + 1u; path = 1; return (int)(answer & 1u);", 1,
                     "(unsigned)nondet_pork_int_0()");
  EXPECT_EQ(ask(q, options()).status, Status::proved);
  q.flags = {"--unsigned-overflow-check"};
  EXPECT_EQ(ask(q, options()).status, Status::suspectedFinding);
}

TEST_F(Real, ALineDirectiveOfTheSourceDoesNotMoveTheMarker) {
  Query q = two("int answer = a0 & a1; path = 1; return answer;", 1);
  q.program = "#line 40 \"/src/user.cpp\"\n" + q.program;
  EXPECT_EQ(ask(q, options()).status, Status::proved);
}

TEST_F(Real, AnEmptyAssignDoesNotReturnInTheToolsModel) {
  // The tool's vector model loses the path after assign(0, value): the
  // safety run passes, and only the witness shows that nothing returned.
  Query q;
  q.program = "#include <vector>\nvoid empty_assign() { std::vector<bool> flags; flags.assign(0, false); }\n"
              "extern \"C\" int pork_cpp_probe() { empty_assign(); return 0; }\n";
  q.unwind = 20;
  Result r = ask(q, options());
  ASSERT_FALSE(r.answers.empty());
  if (r.answers[0].cls != AnswerClass::safetyProof) {
    EXPECT_NE(r.status, Status::proved);
    return;
  }
  ASSERT_EQ(r.answers.size(), 2u);
  // Proved only with a verified return; with ESBMC 8.6.0 there is none.
  EXPECT_EQ(r.proved(), r.answers[1].cls == AnswerClass::verifiedWitness);
  if (r.toolVersion == "ESBMC version 8.6.0 64-bit x86_64 linux") {
    EXPECT_EQ(r.status, Status::missingWitness) << r.detail;
    EXPECT_EQ(r.detail, "no execution reached the marker");
  }
}
