#include "CbmcProver.hpp"

#include <gtest/gtest.h>

#include <memory>
#include <llvm/ADT/SmallString.h>
#include <llvm/Support/FileSystem.h>
#include <llvm/Support/MemoryBuffer.h>
#include <llvm/Support/Program.h>
#include <llvm/Support/raw_ostream.h>

using pork::CbmcProver;

TEST(CbmcProver, MinisatIsBuiltInAndNeedsNoFlags) {
  EXPECT_TRUE(CbmcProver::solverFlags("minisat").empty());
  EXPECT_TRUE(CbmcProver::solverFlags("minisat-raw").empty());
  EXPECT_TRUE(CbmcProver::solverFlags("").empty());
}

TEST(CbmcProver, KnownSmtSolversUseTheirOwnFlag) {
  EXPECT_EQ(CbmcProver::solverFlags("z3"), std::vector<std::string>{"--z3"});
  EXPECT_EQ(CbmcProver::solverFlags("cvc5"), std::vector<std::string>{"--cvc5"});
  EXPECT_EQ(CbmcProver::solverFlags("bitwuzla"), std::vector<std::string>{"--bitwuzla"});
}

// SLV-89: cbmc's SMT output for a float read out of a union clashes with
// the solver's sorts (cvc5's and z3's own words); the reason names it.
TEST(CbmcProver, SmtSortClashBetweenBitsAndFloatIsNamed) {
  const std::string cvc5 = CbmcProver::smtSolverError(
      "cvc5", "child type:  (_ BitVec 32) | not type: (_ FloatingPoint 8 24) | in term : (let ((_let_1 ...");
  EXPECT_TRUE(cvc5.starts_with("cvc5 rejected cbmc's SMT output: a bit-vector where a floating-point value")) << cvc5;
  const std::string z3 = CbmcProver::smtSolverError(
      "z3", "(error \"line 309 column 298: Sorts (_ FloatingPoint 8 24) and (_ BitVec 32) are incompatible\")");
  EXPECT_TRUE(z3.starts_with("z3 rejected cbmc's SMT output")) << z3;
}

// The same clash as cbmc's own ERROR message, when the solver's parse
// error stops the run.
TEST(CbmcProver, SmtParseErrorWithTheSortClashIsNamed) {
  CbmcProver::Options o;
  o.solver = "cvc5";
  const std::string json = R"js([{"program": "CBMC"}, {"messageText": "SMT2 solver returned error message:\n\t'Parse Error: x.smt2:2777.348: bad type for constructor argument:\nchild type:  (_ BitVec 32)\nnot type: (_ FloatingPoint 8 24)", "messageType": "ERROR"}])js";
  auto r = CbmcProver::interpret(json, 6, o, false);
  ASSERT_FALSE(r);
  EXPECT_TRUE(r.error().message.starts_with("cbmc: SMT2 solver returned an error: cvc5 rejected cbmc's SMT output"))
      << r.error().message;
  o.solver = "minisat";
  auto plain = CbmcProver::interpret(json, 6, o, false);
  ASSERT_FALSE(plain);
  EXPECT_TRUE(plain.error().message.starts_with("cbmc: SMT2 solver returned error message:")) << plain.error().message;
}

// SLV-99: at the memory limit cbmc may write an ERROR without text before
// its "Out of memory". The limit is still found, and an ERROR without text
// is never reported as an empty message.
TEST(CbmcProver, OutOfMemoryAfterAnErrorWithoutTextIsTheMemoryLimit) {
  CbmcProver::Options o;
  o.memoryLimitMB = 3072;
  const std::string json = R"js([{"program": "CBMC"}, {"messageText": "converting SSA", "messageType": "STATUS-MESSAGE"}, {"messageType": "ERROR"}, {"messageText": "Out of memory", "messageType": "ERROR"}])js";
  auto r = CbmcProver::interpret(json, 6, o, false);
  ASSERT_FALSE(r);
  EXPECT_EQ(r.error().message, "cbmc ran out of memory at 3072 MB (raise --silver-memory)");
  EXPECT_EQ(r.error().outOfMemoryAt, 3072u);
  const std::string silent = R"js([{"program": "CBMC"}, {"messageType": "ERROR"}])js";
  auto e = CbmcProver::interpret(silent, 6, o, false);
  ASSERT_FALSE(e);
  EXPECT_EQ(e.error().message, "cbmc reported an error without a message (exit 6)");
  EXPECT_EQ(e.error().outOfMemoryAt, 0u);
}

TEST(CbmcProver, SmtSolverErrorWithoutAReasonNamesTheSolver) {
  EXPECT_EQ(CbmcProver::smtSolverError("bitwuzla", ""), "bitwuzla gave no answer and printed no reason");
  EXPECT_EQ(CbmcProver::smtSolverError("z3", "line 1: unknown"), "z3 failed (stderr: line 1: unknown)");
}

TEST(CbmcProver, SatSolversKeepTheGenericReason) {
  EXPECT_EQ(CbmcProver::smtSolverError("minisat", "BitVec FloatingPoint"), "");
  EXPECT_EQ(CbmcProver::smtSolverError("cadical", "BitVec FloatingPoint"), "");
  EXPECT_EQ(CbmcProver::smtSolverError("", ""), "");
}

TEST(CbmcProver, AnythingElseIsAnExternalSatSolver) {
  EXPECT_EQ(CbmcProver::solverFlags("cadical"), (std::vector<std::string>{"--external-sat-solver", "cadical"}));
  EXPECT_EQ(CbmcProver::solverFlags("/opt/kissat"), (std::vector<std::string>{"--external-sat-solver", "/opt/kissat"}));
}

TEST(CbmcProver, SolverIsPartOfTheConfiguration) {
  CbmcProver::Options a, b;
  b.solver = "cadical";
  EXPECT_NE(CbmcProver(a).configuration(), CbmcProver(b).configuration());
}

TEST(CbmcProver, RawMiniSatHasItsOwnCacheConfiguration) {
  CbmcProver::Options raw;
  raw.solver = "minisat-raw";
  const auto config = CbmcProver(raw).configuration();
  EXPECT_NE(config, CbmcProver(CbmcProver::Options{}).configuration());
  EXPECT_NE(config.find("--no-sat-preprocessor"), std::string::npos);
  EXPECT_EQ(config.find("--external-sat-solver"), std::string::npos);
}

TEST(CbmcProver, TimeoutIsNotPartOfTheConfiguration) {
  CbmcProver::Options a, b;
  b.timeoutSeconds = 600;
  EXPECT_EQ(CbmcProver(a).configuration(), CbmcProver(b).configuration());
  EXPECT_EQ(CbmcProver(b).timeoutSeconds(), 600u);
}

// Spåren tas bort ur cbmc:s JSON (ett motexempel kan vara över 100 MB), och
// bara de: andra fält, strängar som innehåller ordet och hakparenteser, och
// spår som innehåller strängar med hakparenteser hanteras.
TEST(CbmcProver, WithoutTracesDropsOnlyTheTraceArrays) {
  const std::string in =
      R"([{"result": [{"description": "a \"trace\": [x", "status": "FAILURE", "trace": [{"stepType": "input",)"
      R"( "values": [{"data": "]\"}"}]}, {"x": [1, [2]]}]}, {"status": "SUCCESS", "trace" : [ ]}]}])";
  const std::string want =
      R"([{"result": [{"description": "a \"trace\": [x", "status": "FAILURE", "trace": []}, {"status": "SUCCESS", "trace": []}]}])";
  EXPECT_EQ(CbmcProver::withoutTraces(in), want);
  EXPECT_EQ(CbmcProver::withoutTraces(R"({"traces": [1], "t": "trace"})"), R"({"traces": [1], "t": "trace"})");
}

// SLV-90: cbmc:s svar när cadical stannat vid konfliktgränsen (slutkod 6,
// "external SAT solver has provided an unexpected response").
namespace {

std::string cbmcJson(const std::string& statuses) {
  return R"([{"program": "CBMC"},
  {"messageText": "external SAT solver has provided an unexpected response", "messageType": "ERROR"},
  {"result": [)" + statuses + "]}]";
}

std::string prop(const std::string& description, const std::string& status) {
  return R"({"description": ")" + description + R"(", "property": "p", "status": ")" + status +
         R"(", "sourceLocation": {"file": "x.cpp", "line": "3"}})";
}

CbmcProver::Options limited(unsigned conflicts) {
  CbmcProver::Options o;
  o.solver = "cadical";
  o.conflicts = conflicts;
  return o;
}

}  // namespace

TEST(CbmcProver, ConflictLimitWithoutFindingsGivesNoAnswer) {
  auto r = CbmcProver::interpret(cbmcJson(prop("a", "SUCCESS") + "," + prop("b", "ERROR")), 6, limited(1000), false);
  ASSERT_FALSE(r.has_value());
  EXPECT_EQ(r.error().gaveUpAt, 1000u);
  EXPECT_FALSE(r.error().timedOut);
  EXPECT_NE(r.error().message.find("gave up after 1000 conflicts (raise --silver-conflicts)"), std::string::npos);
}

TEST(CbmcProver, FindingsBeforeTheConflictLimitAreReported) {
  auto r = CbmcProver::interpret(
      cbmcJson(prop("overflow", "FAILURE") + "," + prop("a", "SUCCESS") + "," + prop("b", "ERROR")), 6,
      limited(1000), false);
  ASSERT_TRUE(r.has_value());
  ASSERT_EQ(r->size(), 1u);
  EXPECT_EQ((*r)[0].description, "overflow");
  EXPECT_EQ((*r)[0].line, 3u);
}

TEST(CbmcProver, ReachabilityAtTheConflictLimitGivesNoAnswer) {
  auto r = CbmcProver::interpret(cbmcJson(prop("pork: reached f 1", "FAILURE") + "," + prop("pork: reached f 2", "ERROR")),
                                 6, limited(1000), true);
  ASSERT_FALSE(r.has_value());
  EXPECT_EQ(r.error().gaveUpAt, 1000u);
}

TEST(CbmcProver, SolverErrorWithoutAConflictLimitIsAnError) {
  auto r = CbmcProver::interpret(cbmcJson(prop("a", "ERROR")), 6, limited(0), false);
  ASSERT_FALSE(r.has_value());
  EXPECT_EQ(r.error().gaveUpAt, 0u);
  EXPECT_NE(r.error().message.find("external SAT solver"), std::string::npos);
}

// SLV-99: minnesgränsen avgör bara om ett svar hinner komma.
TEST(CbmcProver, MemoryLimitIsNotPartOfTheConfiguration) {
  CbmcProver::Options a, b;
  b.memoryLimitMB = 16384;
  EXPECT_EQ(CbmcProver(a).configuration(), CbmcProver(b).configuration());
  EXPECT_EQ(CbmcProver(b).memoryLimitMB(), 16384u);
}

TEST(CbmcProver, OutOfMemoryCarriesTheLimit) {
  CbmcProver::Options o;
  o.memoryLimitMB = 300;
  auto r = CbmcProver::interpret(R"([{"program": "CBMC"}, {"messageText": "Out of memory", "messageType": "ERROR"}])",
                                 6, o, false);
  ASSERT_FALSE(r.has_value());
  EXPECT_EQ(r.error().outOfMemoryAt, 300u);
  EXPECT_FALSE(r.error().timedOut);
  EXPECT_NE(r.error().message.find("ran out of memory at 300 MB (raise --silver-memory)"), std::string::npos);
  // Utan utdata (processen dödades), med en minnesgräns: troligen minnet.
  auto dead = CbmcProver::interpret("", 137, o, false);
  ASSERT_FALSE(dead.has_value());
  EXPECT_EQ(dead.error().outOfMemoryAt, 300u);
}

TEST(CbmcProver, OtherCbmcErrorsAreNotOutOfMemory) {
  CbmcProver::Options o;
  o.memoryLimitMB = 300;
  auto r = CbmcProver::interpret(
      R"([{"program": "CBMC"}, {"messageText": "conversion error", "messageType": "ERROR"}])", 6, o, false);
  ASSERT_FALSE(r.has_value());
  EXPECT_EQ(r.error().outOfMemoryAt, 0u);
}

TEST(CbmcProver, ConflictLimitIsNotPartOfTheConfiguration) {
  EXPECT_EQ(CbmcProver(limited(0)).configuration(), CbmcProver(limited(1000)).configuration());
  EXPECT_EQ(CbmcProver(limited(1000)).conflictLimit(), 1000u);
}

// PR4 (granskning 2026-12-04): en oavgjord pork-markör är inget svar, också
// när en annan egenskap är FAILURE och utan konfliktgräns.
TEST(CbmcProver, UndecidedMarkerBesideAFailureGivesNoAnswer) {
  std::string json = R"([{"program": "CBMC"}, {"result": [)" + prop("pork: reached f 1", "FAILURE") + "," +
                     prop("pork: reached f 2", "ERROR") + "]}]";
  auto r = CbmcProver::interpret(json, 10, CbmcProver::Options{}, false);
  ASSERT_FALSE(r.has_value());
  EXPECT_NE(r.error().message.find("could not decide 'pork: reached f 2'"), std::string::npos);
}

TEST(CbmcProver, UndecidedOrdinaryPropertyBesideAFailureIsStillAFinding) {
  std::string json = R"([{"program": "CBMC"}, {"result": [)" + prop("overflow", "FAILURE") + "," +
                     prop("other", "UNKNOWN") + "]}]";
  auto r = CbmcProver::interpret(json, 10, CbmcProver::Options{}, false);
  ASSERT_TRUE(r.has_value());
  EXPECT_EQ(r->size(), 1u);
}

// Provers fynd 9: en felrad i utdatan säger mer än en gissning om minnet.
TEST(CbmcProverInterpret, UsageErrorIsNotBlamedOnMemory) {
  CbmcProver::Options o;
  o.memoryLimitMB = 4096;
  auto r = CbmcProver::interpret("Usage error!\n\n* *   CBMC 6.11.0 ...", 1, o, false);
  ASSERT_FALSE(r);
  EXPECT_NE(r.error().message.find("Usage error!"), std::string::npos);
  EXPECT_EQ(r.error().message.find("memory"), std::string::npos);
}

// Provers fynd 6: ett tomt svar kräver slutkod 0 och cProverStatus "success".
TEST(CbmcProverInterpret, ProvedNeedsExitZeroAndSuccess) {
  CbmcProver::Options o;
  std::string ok = R"([{"result": [{"status": "SUCCESS", "description": "x"}]}, {"cProverStatus": "success"}])";
  EXPECT_TRUE(CbmcProver::interpret(ok, 0, o, false));
  EXPECT_FALSE(CbmcProver::interpret(ok, 6, o, false));
  std::string bad = R"([{"result": [{"status": "SUCCESS", "description": "x"}]}, {"cProverStatus": "failure"}])";
  EXPECT_FALSE(CbmcProver::interpret(bad, 0, o, false));
}

// En lösare eller cbmc som kraschar ger inget svar som gäller. Skripten
// kraschar med en slutkod eller SIGTERM, aldrig med en signal som ger en
// kärndump (systemd-coredump visar då en kraschnotis för varje testkörning). Med en
// annan lösare än minisat prövas programmet om med cbmc:s inbyggda minisat,
// och svaret bär en anmärkning. Kräver cbmc; skripten står i stället för
// lösaren och för cbmc.
namespace {

constexpr const char* kProvable = "int __VERIFIER_nondet_int(void);\nvoid pork_harness(void) { int a = __VERIFIER_nondet_int() % 100; (void)(a + 1); }\n";
constexpr const char* kOverflow = "int __VERIFIER_nondet_int(void);\nvoid pork_harness(void) { int a = __VERIFIER_nondet_int(); (void)(a + 1); }\n";

struct Script {
  llvm::SmallString<128> path;
  explicit Script(const std::string& body) {
    int fd = -1;
    if (llvm::sys::fs::createTemporaryFile("pork-fake", "sh", fd, path)) return;
    llvm::raw_fd_ostream os(fd, true);
    os << "#!/bin/sh\n" << body;
    os.close();
    llvm::sys::fs::setPermissions(path, llvm::sys::fs::owner_all);
  }
  ~Script() { llvm::sys::fs::remove(path); }
  std::string str() const { return path.str().str(); }
};

bool haveCbmc() { return static_cast<bool>(llvm::sys::findProgramByName("cbmc")); }

// Svarar "obevisbart" (UNSAT = bevisat) och kraschar sedan, som cadical 3.0.1.
const char* kCrashingSolver =
    "echo 's UNSATISFIABLE'\necho \"Assertion '__n < this->size()' failed.\" >&2\nexit 134\n";

}  // namespace

TEST(CbmcProverCrash, CrashedSolverIsNotAProofAndMinisatAnswers) {
  if (!haveCbmc()) GTEST_SKIP() << "cbmc saknas";
  Script solver(kCrashingSolver);
  CbmcProver::Options o;
  o.solver = solver.str();
  CbmcProver p(o);
  // Lösaren sa UNSAT (bevisat) för ett program med overflow: minisat hittar det.
  auto bad = p.prove(kOverflow);
  ASSERT_TRUE(bad.has_value()) << bad.error().message;
  EXPECT_EQ(bad->size(), 1u);
  EXPECT_NE(p.noteFor(kOverflow).find("crashed (SIGABRT), checked with minisat"), std::string::npos)
      << p.noteFor(kOverflow);
  auto good = p.prove(kProvable);
  ASSERT_TRUE(good.has_value()) << good.error().message;
  EXPECT_TRUE(good->empty());
  EXPECT_NE(p.noteFor(kProvable).find("crashed (SIGABRT), proved with minisat"), std::string::npos)
      << p.noteFor(kProvable);
}

// Reproduce both statuses without relying on the race between the solver
// writing its marker and the process group being stopped.
TEST(CbmcProverCrash, TimeoutTakesPriorityOverSolverPipeMarker) {
  Script solver("exit 141\n");
  Script tool(R"(while [ "$#" -gt 0 ]; do
  if [ "$1" = --external-sat-solver ]; then
    "$2"
    exec sleep 10
  fi
  if [ "$1" = --no-sat-preprocessor ]; then
    echo '[{"messageType":"ERROR","messageText":"Out of memory"}]'
    exit 6
  fi
  shift
done
exit 1
)");
  for (bool automatic : {false, true}) {
    CbmcProver::Options o;
    o.solver = solver.str();
    o.cbmc = tool.str();
    o.timeoutSeconds = 1;
    o.portfolio = automatic;
    o.counterexample = true;
    CbmcProver p(o);
    auto r = p.prove(kProvable);
    ASSERT_FALSE(r);
    EXPECT_EQ(r.error().timedOut, !automatic);
    EXPECT_EQ(r.error().outOfMemoryAt, automatic ? o.memoryLimitMB : 0u);
    EXPECT_NE(r.error().message.find("timed out"), std::string::npos);
    EXPECT_EQ(r.error().message.find("crashed"), std::string::npos);
    EXPECT_EQ(p.retries(), automatic ? 1u : 0u);
    EXPECT_EQ(p.retryAnswers(), 0u);
    EXPECT_TRUE(p.noteFor(kProvable).empty());
  }
}

// SLV-99: the solver stops with std::bad_alloc under the memory limit, and
// the retry with minisat runs out of memory too, with cbmc's ERROR without
// text before "Out of memory". The answer is the memory limit, not a tool
// error, and the crash is in the note.
TEST(CbmcProverCrash, SolverAndMinisatOutOfMemoryIsTheMemoryLimit) {
  Script solver("echo \"terminate called after throwing an instance of 'std::bad_alloc'\" >&2\nexit 134\n");
  Script tool(R"(previous=
for arg in "$@"; do
  if [ "$previous" = --external-sat-solver ]; then
    "$arg"
    exit 6
  fi
  previous=$arg
done
echo '[{"program":"CBMC"},{"messageType":"ERROR"},{"messageType":"ERROR","messageText":"Out of memory"}]'
exit 6
)");
  CbmcProver::Options o;
  o.cbmc = tool.str();
  o.solver = solver.str();
  o.memoryLimitMB = 3072;
  o.counterexample = true;
  CbmcProver p(o);
  auto r = p.prove(kProvable);
  ASSERT_FALSE(r);
  EXPECT_EQ(r.error().message, "cbmc ran out of memory at 3072 MB (raise --silver-memory)");
  EXPECT_EQ(r.error().outOfMemoryAt, 3072u);
  EXPECT_FALSE(r.error().timedOut);
  EXPECT_NE(p.noteFor(kProvable).find("crashed (SIGABRT), out of memory with minisat"), std::string::npos)
      << p.noteFor(kProvable);
}

TEST(CbmcProverCrash, IndependentPipeFailureStillRequiresMinisat) {
  if (!haveCbmc()) GTEST_SKIP();
  Script solver("exit 141\n");
  Script tool(R"(previous=
for arg in "$@"; do
  if [ "$previous" = --external-sat-solver ]; then
    "$arg"
    exit 6
  fi
  previous=$arg
done
exec cbmc "$@"
)");
  CbmcProver::Options o;
  o.cbmc = tool.str();
  o.solver = solver.str();
  o.portfolio = true;
  CbmcProver p(o);
  auto r = p.prove(kOverflow);
  ASSERT_TRUE(r.has_value()) << r.error().message;
  ASSERT_EQ(r->size(), 1u);
  EXPECT_NE(p.noteFor(kOverflow).find("crashed (SIGPIPE), checked with minisat"), std::string::npos);
  EXPECT_EQ(p.retries(), 0u);
}

TEST(CbmcProverCrash, SolverTextOnStderrDoesNotDisturbTheAnswer) {
  if (!haveCbmc()) GTEST_SKIP() << "cbmc saknas";
  auto cadical = llvm::sys::findProgramByName("cadical");
  if (!cadical) GTEST_SKIP() << "cadical saknas";
  Script solver("echo 'chatter {\"x\": [' >&2\nexec '" + *cadical + "' \"$@\"\n");
  CbmcProver::Options o;
  o.solver = solver.str();
  CbmcProver p(o);
  auto good = p.prove(kProvable);
  ASSERT_TRUE(good.has_value()) << good.error().message;
  EXPECT_TRUE(good->empty());
  EXPECT_EQ(p.noteFor(kProvable), "");
}

TEST(CbmcProverCrash, CrashedCbmcWithASolverIsProvedAgainWithMinisat) {
  if (!haveCbmc()) GTEST_SKIP() << "cbmc saknas";
  Script solver(kCrashingSolver);
  Script cbmc("for a in \"$@\"; do [ \"$a\" = --external-sat-solver ] && kill -TERM $$; done\nexec cbmc \"$@\"\n");
  CbmcProver::Options o;
  o.cbmc = cbmc.str();
  o.solver = solver.str();
  CbmcProver p(o);
  auto bad = p.prove(kOverflow);
  ASSERT_TRUE(bad.has_value()) << bad.error().message;
  EXPECT_EQ(bad->size(), 1u);
  EXPECT_NE(p.noteFor(kOverflow).find("cbmc crashed"), std::string::npos) << p.noteFor(kOverflow);
}

TEST(CbmcProverCrash, CrashedCbmcWithMinisatIsAnError) {
  if (!haveCbmc()) GTEST_SKIP() << "cbmc saknas";
  Script cbmc("for a in \"$@\"; do [ \"$a\" = --json-ui ] && { echo 'build_goto_trace.cpp:327 invariant' >&2; kill -TERM $$; }; done\nexec cbmc \"$@\"\n");
  CbmcProver::Options o;
  o.cbmc = cbmc.str();
  CbmcProver p(o);
  auto r = p.prove(kProvable);
  ASSERT_FALSE(r.has_value());
  EXPECT_NE(r.error().message.find("cbmc crashed"), std::string::npos) << r.error().message;
  EXPECT_NE(r.error().message.find("build_goto_trace"), std::string::npos) << r.error().message;
  EXPECT_FALSE(r.error().timedOut);
}

// SLV-59: a program whose harness has an input of at least 64 KiB (marked
// by the translation) is proved with --arrays-uf-always and cbmc's built-in
// solver, not the external one; not with a conflict limit (SLV-90). The
// script stands in for cbmc and writes its arguments to a log.
namespace {

struct ArgLog {
  llvm::SmallString<128> log;
  std::unique_ptr<Script> cbmc;
  ArgLog() {
    int fd = -1;
    if (llvm::sys::fs::createTemporaryFile("pork-args", "log", fd, log)) return;
    llvm::raw_fd_ostream(fd, true).close();
    cbmc = std::make_unique<Script>("echo \"$*\" >> '" + log.str().str() + "'\nexec cbmc \"$@\"\n");
  }
  ~ArgLog() { llvm::sys::fs::remove(log); }
  std::string text() const {
    auto b = llvm::MemoryBuffer::getFile(log);
    return b ? (*b)->getBuffer().str() : std::string();
  }
};

const std::string kLarge = std::string("int __VERIFIER_nondet_int(void);\nvoid pork_harness(void) {\n") +
                           "  /* PORK_LARGE_INPUT */\n  int a = __VERIFIER_nondet_int() % 100; (void)(a + 1);\n}\n";

}  // namespace

TEST(CbmcProverLargeInput, MarkedProgramUsesArraysAsFunctionsAndTheBuiltInSolver) {
  if (!haveCbmc()) GTEST_SKIP() << "cbmc saknas";
  ArgLog l;
  Script solver(kCrashingSolver);  // a crash would show in the note
  CbmcProver::Options o;
  o.cbmc = l.cbmc->str();
  o.solver = solver.str();
  CbmcProver p(o);
  auto r = p.prove(kLarge);
  ASSERT_TRUE(r.has_value()) << r.error().message;
  EXPECT_TRUE(r->empty());
  EXPECT_EQ(p.noteFor(kLarge), "");
  EXPECT_NE(l.text().find("--arrays-uf-always"), std::string::npos) << l.text();
  EXPECT_EQ(l.text().find("--external-sat-solver"), std::string::npos) << l.text();
}

TEST(CbmcProverLargeInput, UnmarkedProgramKeepsTheExternalSolver) {
  if (!haveCbmc()) GTEST_SKIP() << "cbmc saknas";
  auto cadical = llvm::sys::findProgramByName("cadical");
  if (!cadical) GTEST_SKIP() << "cadical saknas";
  ArgLog l;
  CbmcProver::Options o;
  o.cbmc = l.cbmc->str();
  o.solver = *cadical;
  CbmcProver p(o);
  auto r = p.prove(kProvable);
  ASSERT_TRUE(r.has_value()) << r.error().message;
  EXPECT_EQ(l.text().find("--arrays-uf-always"), std::string::npos) << l.text();
  EXPECT_NE(l.text().find("--external-sat-solver"), std::string::npos) << l.text();
}

TEST(CbmcProverLargeInput, ConflictLimitKeepsTheExternalSolver) {
  if (!haveCbmc()) GTEST_SKIP() << "cbmc saknas";
  auto cadical = llvm::sys::findProgramByName("cadical");
  if (!cadical) GTEST_SKIP() << "cadical saknas";
  ArgLog l;
  CbmcProver::Options o;
  o.cbmc = l.cbmc->str();
  o.solver = *cadical;
  o.conflicts = 100000;
  CbmcProver p(o);
  (void)p.prove(kLarge);
  EXPECT_EQ(l.text().find("--arrays-uf-always"), std::string::npos) << l.text();
  EXPECT_NE(l.text().find("--external-sat-solver"), std::string::npos) << l.text();
}

// cbmc 6.11 stops on an invariant with arrays as functions for an array in a
// member of a member (arrays.cpp collect_arrays), whatever the solver. That
// attempt gives no answer: the usual way follows with the same solver, and
// the verdict carries no note of a crashed solver.
namespace {
const std::string kArraysUfAborts =
    "for a in \"$@\"; do [ \"$a\" = --arrays-uf-always ] && { echo 'arrays.cpp:211 unexpected array expression' >&2; "
    "kill -ABRT $$; }; done\n";
}  // namespace

TEST(CbmcProverLargeInput, CrashWithArraysAsFunctionsIsProvedTheUsualWay) {
  if (!haveCbmc()) GTEST_SKIP() << "cbmc saknas";
  Script cbmc(kArraysUfAborts + "exec cbmc \"$@\"\n");
  CbmcProver::Options o;
  o.cbmc = cbmc.str();
  CbmcProver p(o);
  auto r = p.prove(kLarge);
  ASSERT_TRUE(r.has_value()) << r.error().message;
  EXPECT_TRUE(r->empty());
  EXPECT_EQ(p.noteFor(kLarge), "");
}

TEST(CbmcProverLargeInput, CrashWithArraysAsFunctionsKeepsTheExternalSolver) {
  if (!haveCbmc()) GTEST_SKIP() << "cbmc saknas";
  auto cadical = llvm::sys::findProgramByName("cadical");
  if (!cadical) GTEST_SKIP() << "cadical saknas";
  ArgLog l;
  Script cbmc(kArraysUfAborts + "exec '" + l.cbmc->str() + "' \"$@\"\n");
  CbmcProver::Options o;
  o.cbmc = cbmc.str();
  o.solver = *cadical;
  CbmcProver p(o);
  auto r = p.prove(kLarge);
  ASSERT_TRUE(r.has_value()) << r.error().message;
  EXPECT_TRUE(r->empty());
  EXPECT_EQ(p.noteFor(kLarge), "");
  EXPECT_NE(l.text().find("--external-sat-solver"), std::string::npos) << l.text();
}

// SLV-81: a proof program with a loop from the source (a pork_ln counter)
// is first proved with PORK_CAP + 1 rounds. The script stands in for cbmc
// and writes each --unwind it is given to a log.
namespace {

std::string loopProgram(unsigned most, const char* body) {
  return "#define PORK_CAP 4ul\nunsigned __VERIFIER_nondet_unsigned(void);\nint __VERIFIER_nondet_int(void);\n"
         "void pork_harness(void) {\n  unsigned n = __VERIFIER_nondet_unsigned();\n  __CPROVER_assume(n <= " +
         std::to_string(most) +
         "u);\n  int x = __VERIFIER_nondet_int();\n  unsigned long pork_ln1 = 0;\n  for (unsigned i = 0; i < n; ++i) {\n"
         "    __CPROVER_assert(pork_ln1 < 63ul, \"loop proof reached the unrolling limit of 64 steps (raise --unwind)\");\n"
         "    pork_ln1 = pork_ln1 + 1;\n    " +
         body + "\n  }\n}\n";
}

struct UnwindLog {
  llvm::SmallString<128> log;
  std::unique_ptr<Script> cbmc;
  UnwindLog() {
    int fd = -1;
    if (llvm::sys::fs::createTemporaryFile("pork-unwind", "log", fd, log)) return;
    llvm::raw_fd_ostream(fd, true).close();
    cbmc = std::make_unique<Script>("prev=\nfor a in \"$@\"; do [ \"$prev\" = --unwind ] && echo \"$a\" >> '" +
                                    log.str().str() + "'; prev=$a; done\nexec cbmc \"$@\"\n");
  }
  ~UnwindLog() { llvm::sys::fs::remove(log); }
  std::string rounds() const {
    auto b = llvm::MemoryBuffer::getFile(log);
    return b ? (*b)->getBuffer().str() : std::string();
  }
};

}  // namespace

TEST(CbmcProverShortPass, LoopWithinTheModelIsProvedInTheShortPass) {
  if (!haveCbmc()) GTEST_SKIP() << "cbmc saknas";
  UnwindLog u;
  CbmcProver::Options o;
  o.cbmc = u.cbmc->str();
  auto r = CbmcProver(o).prove(loopProgram(4, "(void)x;"));
  ASSERT_TRUE(r.has_value()) << r.error().message;
  EXPECT_TRUE(r->empty());
  EXPECT_EQ(u.rounds(), "5\n");
}

TEST(CbmcProverShortPass, LoopThatNeedsMoreRoundsGetsTheFullRun) {
  if (!haveCbmc()) GTEST_SKIP() << "cbmc saknas";
  UnwindLog u;
  CbmcProver::Options o;
  o.cbmc = u.cbmc->str();
  auto r = CbmcProver(o).prove(loopProgram(10, "(void)x;"));
  ASSERT_TRUE(r.has_value()) << r.error().message;
  EXPECT_TRUE(r->empty());
  EXPECT_EQ(u.rounds(), "5\n64\n");
}

TEST(CbmcProverShortPass, FindingIsReportedByTheFullRun) {
  if (!haveCbmc()) GTEST_SKIP() << "cbmc saknas";
  UnwindLog u;
  CbmcProver::Options o;
  o.cbmc = u.cbmc->str();
  auto r = CbmcProver(o).prove(loopProgram(4, "(void)(x + 1);"));
  ASSERT_TRUE(r.has_value()) << r.error().message;
  EXPECT_EQ(r->size(), 1u);
  EXPECT_EQ(u.rounds(), "5\n64\n");
}

TEST(CbmcProverShortPass, ProgramWithoutSourceLoopsHasNoShortPass) {
  if (!haveCbmc()) GTEST_SKIP() << "cbmc saknas";
  UnwindLog u;
  CbmcProver::Options o;
  o.cbmc = u.cbmc->str();
  auto r = CbmcProver(o).prove(std::string("#define PORK_CAP 4ul\n") + kProvable);
  ASSERT_TRUE(r.has_value()) << r.error().message;
  EXPECT_EQ(u.rounds(), "64\n");
}

// SLV-52: the self-tests run without --json-ui (no trace per failed
// property); cbmc's plain output becomes the JSON that interpret reads.
namespace {

const char* kPlainReach = R"(CBMC version 6.11.0 (cbmc-6.11.0) 64-bit x86_64 linux
Generating VCCs for target
** Results:
/src/a b.cpp function f_equal
[f_equal.assertion.1] line 82 pork: reached f_equal 2: FAILURE
[f_equal.assertion.2] line 82 loop invariant: the postcondition of 'same_at' keeps its precondition: SUCCESS
[f_equal.assertion.3] line 83 pork: reached f_equal 0: FAILURE

/src/a b.cpp function f_same_at
[f_same_at.assertion.1] line 77 precondition of 'same_at': SUCCESS
[f_same_at.overflow.1] no location here: UNKNOWN

** 2 of 5 failed (3 iterations)
VERIFICATION FAILED
)";

}  // namespace

TEST(CbmcProverPlain, PropertiesKeepTheirDescriptionFileAndLine) {
  auto r = CbmcProver::interpret(CbmcProver::plainToJson(kPlainReach, ""), 10, CbmcProver::Options{}, true);
  ASSERT_TRUE(r) << r.error().message;
  ASSERT_EQ(r->size(), 2u);
  EXPECT_EQ((*r)[0].description, "pork: reached f_equal 2");
  EXPECT_EQ((*r)[0].file, "/src/a b.cpp");
  EXPECT_EQ((*r)[0].line, 82u);
  EXPECT_EQ((*r)[1].description, "pork: reached f_equal 0");
  EXPECT_EQ((*r)[1].line, 83u);
}

TEST(CbmcProverPlain, AColonInTheDescriptionIsKept) {
  std::string json = CbmcProver::plainToJson(kPlainReach, "");
  EXPECT_NE(json.find("loop invariant: the postcondition of 'same_at' keeps its precondition"), std::string::npos);
  EXPECT_NE(json.find(R"("status":"UNKNOWN")"), std::string::npos);
}

TEST(CbmcProverPlain, ProvedNeedsTheSuccessLine) {
  const char* ok = "** Results:\n/x.c function f\n[f.assertion.1] line 3 a: SUCCESS\n\n** 0 of 1 failed (1 iterations)\n"
                   "VERIFICATION SUCCESSFUL\n";
  auto r = CbmcProver::interpret(CbmcProver::plainToJson(ok, ""), 0, CbmcProver::Options{}, false);
  ASSERT_TRUE(r);
  EXPECT_TRUE(r->empty());
  const char* error = "** Results:\n/x.c function f\n[f.assertion.1] line 3 a: SUCCESS\n\nVERIFICATION ERROR\n";
  EXPECT_FALSE(CbmcProver::interpret(CbmcProver::plainToJson(error, ""), 0, CbmcProver::Options{}, false));
}

TEST(CbmcProverPlain, ConflictLimitOnStderrGivesNoAnswerForAReachProgram) {
  const char* out = "** Results:\n/x.c function f\n[f.assertion.1] line 3 pork: reached f 1: FAILURE\n"
                    "[f.assertion.2] line 4 pork: reached f 2: ERROR\n\nVERIFICATION ERROR\n";
  auto r = CbmcProver::interpret(
      CbmcProver::plainToJson(out, "external SAT solver has provided an unexpected response\n"), 6, limited(1000), true);
  ASSERT_FALSE(r);
  EXPECT_EQ(r.error().gaveUpAt, 1000u);
}

TEST(CbmcProverPlain, OutOfMemoryOnStderrCarriesTheLimit) {
  CbmcProver::Options o;
  o.memoryLimitMB = 4096;
  auto r = CbmcProver::interpret(CbmcProver::plainToJson("Generating VCCs\n", "Out of memory\n"), 6, o, true);
  ASSERT_FALSE(r);
  EXPECT_EQ(r.error().outOfMemoryAt, 4096u);
}

TEST(CbmcProverPlain, NoResultsIsNoAnswer) {
  CbmcProver::Options o;
  o.memoryLimitMB = 4096;
  auto killed = CbmcProver::interpret(CbmcProver::plainToJson("", ""), 137, o, true);
  ASSERT_FALSE(killed);
  EXPECT_EQ(killed.error().outOfMemoryAt, 4096u);
  auto usage = CbmcProver::interpret(CbmcProver::plainToJson("", "error: no such file\n"), 1, CbmcProver::Options{}, true);
  ASSERT_FALSE(usage);
  EXPECT_NE(usage.error().message.find("no such file"), std::string::npos);
}

// SLV-150: cbmc's --show-properties --json-ui in the report's words, with
// the line in the C++ source and the C function; an unwinding assertion
// (about the model) is left out.
TEST(CbmcProver, ChecksFromTheListOfProperties) {
  const char* json = R"([{"program": "CBMC 6.11.0"},
    {"properties": [
      {"name": "f.array_bounds.1", "class": "array bounds", "description": "array 'a' upper bound",
       "sourceLocation": {"file": "a.cpp", "line": "4", "function": "f"}},
      {"name": "f.overflow.1", "class": "overflow", "description": "arithmetic overflow on signed + in x + 1",
       "sourceLocation": {"file": "a.cpp", "line": "5", "function": "f"}},
      {"name": "f.overflow.2", "class": "overflow", "description": "arithmetic overflow on signed type conversion",
       "sourceLocation": {"file": "a.cpp", "line": "6", "function": "f__entry"}},
      {"name": "f.division-by-zero.1", "class": "division-by-zero", "description": "division by zero in a / b",
       "sourceLocation": {"file": "a.cpp", "line": "7", "function": "f"}},
      {"name": "f.pointer_dereference.1", "class": "pointer dereference", "description": "dereference failure",
       "sourceLocation": {"file": "a.cpp", "line": "8", "function": "f"}},
      {"name": "f.assertion.1", "class": "assertion", "description": "precondition of 'g'",
       "sourceLocation": {"file": "a.cpp", "line": "9", "function": "f"}},
      {"name": "f.unwind.0", "class": "unwind", "description": "unwinding assertion loop 0",
       "sourceLocation": {"file": "a.cpp", "line": "10", "function": "f"}}]}])";
  EXPECT_EQ(pork::CbmcProver::parseChecks(json),
            (std::vector<pork::ProgramCheck>{{"index", "array 'a' upper bound", 4, "f"},
                                             {"overflow", "arithmetic overflow on signed + in x + 1", 5, "f"},
                                             {"conversion", "arithmetic overflow on signed type conversion", 6, "f__entry"},
                                             {"division by zero", "division by zero in a / b", 7, "f"},
                                             {"pointer", "dereference failure", 8, "f"},
                                             {"assertion", "precondition of 'g'", 9, "f"}}));
  EXPECT_TRUE(pork::CbmcProver::parseChecks("not json").empty());
}

TEST(CbmcProver, GoldRequiresACompleteQueryEvenWhenItsAssertionFails) {
  auto answer = [](const std::string& other, int rc) {
    std::string json = R"([{"result":[)" + prop(pork::kGoldMarker, "FAILURE") + "," + prop("overflow", other) +
                       R"(]},{"cProverStatus":"failure"}])";
    return CbmcProver::interpret(json, rc, CbmcProver::Options{}, false);
  };
  EXPECT_TRUE(answer("SUCCESS", 10));
  EXPECT_FALSE(answer("UNKNOWN", 10));
  EXPECT_FALSE(answer("SUCCESS", 6));
}

TEST(CbmcPortfolio, KeepsDecisionsAndSeparatesCacheEntries) {
  if (!haveCbmc()) GTEST_SKIP();
  CbmcProver::Options o;
  const auto ordinary = CbmcProver(o).configuration();
  o.portfolio = true;
  CbmcProver p(o);
  EXPECT_NE(p.configuration(), ordinary);
  o.portfolio = false;
  o.solver = "minisat-raw";
  EXPECT_NE(p.configuration(), CbmcProver(o).configuration());
  auto ok = p.prove(kProvable);
  ASSERT_TRUE(ok && ok->empty());
  auto bad = p.prove(kOverflow);
  ASSERT_TRUE(bad && !bad->empty());
  EXPECT_EQ(p.retries(), 0u);
}

TEST(CbmcPortfolio, TimeoutRetriesWithRealMiniSatAndRetainsFindings) {
  if (!haveCbmc()) GTEST_SKIP();
  Script tool(R"(case " $* " in
  *" --no-sat-preprocessor "*) exec cbmc "$@" ;;
  *) exec sleep 10 ;;
esac
)");
  CbmcProver::Options o;
  o.cbmc = tool.str();
  o.portfolio = true;
  o.timeoutSeconds = 1;
  CbmcProver p(o);
  auto bad = p.prove(kOverflow);
  ASSERT_TRUE(bad.has_value()) << bad.error().message;
  ASSERT_EQ(bad->size(), 1u);
  auto good = p.prove(kProvable);
  ASSERT_TRUE(good && good->empty());
  EXPECT_EQ(p.retries(), 2u);
  EXPECT_EQ(p.retryAnswers(), 2u);
}

TEST(CbmcPortfolio, TwoTimeoutsStayUnknown) {
  Script tool("exec sleep 10\n");
  CbmcProver::Options o;
  o.cbmc = tool.str();
  o.portfolio = true;
  o.timeoutSeconds = 1;
  CbmcProver p(o);
  auto r = p.prove(kProvable);
  ASSERT_FALSE(r);
  EXPECT_TRUE(r.error().timedOut);
  EXPECT_NE(r.error().message.find("minisat-raw"), std::string::npos);
  EXPECT_EQ(p.retries(), 1u);
  EXPECT_EQ(p.retryAnswers(), 0u);
}

// SLV-193: a size is written as a number, without the suffix CBMC gives an
// unsigned long, and the line that names the inputs without a value is kept.
TEST(CbmcProver, CounterexampleShowsASizeAsANumberAndKeepsTheOmittedLine) {
  if (!haveCbmc()) GTEST_SKIP();
  CbmcProver::Options o;
  o.counterexample = true;
  CbmcProver p(o);
  auto r = p.prove("int __VERIFIER_nondet_int(void);\nunsigned long __VERIFIER_nondet_ulong(void);\n"
                   "void pork_harness(void) {\n"
                   "  unsigned long n = __VERIFIER_nondet_ulong();\n  __CPROVER_assume(n == 16);\n"
                   "  int d = __VERIFIER_nondet_int();\n  __CPROVER_assume(d == 0);\n"
                   "  __CPROVER_input(\"a.size()\", n);\n  __CPROVER_input(\"d\", d);\n"
                   "  __CPROVER_input(\"(inputs not shown: this)\", 0);\n"
                   "  (void)(5 / d);\n}\n");
  ASSERT_TRUE(r && !r->empty());
  EXPECT_EQ(r->front().modelInputs, "    a.size() = 16\n    d = 0\n    (inputs not shown: this)\n");
}

// A file name with a quote or a backslash, which cbmc cannot read in a
// line marker: the finding has the name of the file, and the checks are
// listed.
TEST(CbmcProver, AFileNameWithAQuoteOrABackslashGetsAnAnswer) {
  if (!haveCbmc()) GTEST_SKIP();
  const std::string program = "int __VERIFIER_nondet_int(void);\nvoid pork_harness(void) {\n"
                              "  int a = __VERIFIER_nondet_int();\n"
                              "#line 5 \"/src/a \\\"b\\\".cpp\"\n  (void)(a + 1);\n"
                              "#line 7 \"/src/c\\\\d.cpp\"\n  (void)(a - 1);\n"
                              "#line 9 \"/src/plain.cpp\"\n  (void)(a * 2);\n}\n";
  CbmcProver p{CbmcProver::Options{}};
  auto r = p.prove(program);
  ASSERT_TRUE(r) << r.error().message;
  ASSERT_EQ(r->size(), 3u);
  EXPECT_EQ((*r)[0].file, "/src/a \"b\".cpp");
  EXPECT_EQ((*r)[0].line, 5u);
  EXPECT_EQ((*r)[1].file, "/src/c\\d.cpp");
  EXPECT_EQ((*r)[1].line, 7u);
  EXPECT_EQ((*r)[2].file, "/src/plain.cpp");
  auto checks = p.checks(program);
  ASSERT_TRUE(checks);
  EXPECT_EQ(checks->size(), 3u);
}

TEST(CbmcPortfolio, MalformedOutputIsNotATimeout) {
  Script tool("echo invalid\n");
  CbmcProver::Options o;
  o.cbmc = tool.str();
  o.portfolio = true;
  o.counterexample = true;
  CbmcProver p(o);
  EXPECT_FALSE(p.prove(kProvable));
  EXPECT_EQ(p.retries(), 0u);
}

TEST(CbmcPortfolio, DiamondDivisionOnlyRoutesMarkedProgramsAndFallsBackOnToolError) {
  if (!haveCbmc()) GTEST_SKIP();
  // Let the mock fail on SMT. The ordinary run must still find the overflow.
  Script log("");
  Script tool("log='" + log.str() + "'\n" + R"(case " $* " in
  *" --bitwuzla "*) echo smt >> "$log"; exit 6 ;;
  *) exec cbmc "$@" ;;
esac
)");
  CbmcProver::Options o;
  o.cbmc = tool.str();
  const auto ordinary = CbmcProver(o).configuration();
  o.diamondBitwuzla = true;
  CbmcProver p(o);
  EXPECT_NE(ordinary, p.configuration());
  const std::string marked = std::string(pork::kDiamondDivision) + "\n" + kOverflow;
  auto bad = p.prove(marked);
  ASSERT_TRUE(bad && !bad->empty());
  // Exit 6 reads as out of memory: a limit, not an error to report.
  EXPECT_EQ(p.noteFor(marked), "");
  auto good = p.prove(kProvable);
  EXPECT_EQ(p.noteFor(kProvable), "");
  ASSERT_TRUE(good && good->empty());
  auto calls = llvm::MemoryBuffer::getFile(log.path);
  ASSERT_TRUE(calls);
  EXPECT_EQ((*calls)->getBuffer().str(), "#!/bin/sh\nsmt\n");
}

TEST(CbmcPortfolio, ModelBTriesZ3FirstAndFallsBackOnToolError) {
  if (!haveCbmc()) GTEST_SKIP();
  // The mock fails on z3: the usual run must still answer, and a program
  // that is not in model B never goes to z3.
  Script log("");
  Script tool("log='" + log.str() + "'\n" + R"(case " $* " in
  *" --z3 "*) echo z3 >> "$log"; exit 6 ;;
  *) exec cbmc "$@" ;;
esac
)");
  CbmcProver::Options o;
  o.cbmc = tool.str();
  const auto ordinary = CbmcProver(o).configuration();
  o.vectorBZ3 = true;
  CbmcProver p(o);
  EXPECT_NE(ordinary, p.configuration());
  auto bad = p.prove(std::string("#define PORK_VECTOR_B\n") + kOverflow);
  ASSERT_TRUE(bad && !bad->empty());
  EXPECT_EQ(p.noteFor(std::string("#define PORK_VECTOR_B\n") + kOverflow), "");
  auto good = p.prove(kProvable);
  ASSERT_TRUE(good && good->empty());
  EXPECT_EQ(p.vectorBQueries(), 1u);
  EXPECT_EQ(p.vectorBAnswers(), 0u);
  auto calls = llvm::MemoryBuffer::getFile(log.path);
  ASSERT_TRUE(calls);
  EXPECT_EQ((*calls)->getBuffer().str(), "#!/bin/sh\nz3\n");
}

TEST(CbmcPortfolio, ModelBProvedWithSatAfterZ3ErrorSaysSo) {
  if (!haveCbmc()) GTEST_SKIP();
  Script tool(R"(case " $* " in
  *" --z3 "*) echo "SMT2 solver returned error message" >&2; exit 0 ;;
  *) exec cbmc "$@" ;;
esac
)");
  CbmcProver::Options o;
  o.cbmc = tool.str();
  o.vectorBZ3 = true;
  CbmcProver p(o);
  const std::string program = std::string("#define PORK_VECTOR_B\n") + kProvable;
  auto good = p.prove(program);
  ASSERT_TRUE(good && good->empty());
  // The error is visible in the verdict, with what answered in its place.
  const std::string note = p.noteFor(program);
  EXPECT_TRUE(note.starts_with("z3 gave ERROR (")) << note;
  EXPECT_NE(note.find("SMT2 solver returned error message"), std::string::npos) << note;
  EXPECT_TRUE(note.ends_with("); proved with SAT (minisat)")) << note;
}

// SLV-221: an SMT solver chosen by the user is not replaced when cbmc
// crashes with it; a SAT solver still is (the crash retry).
TEST(CbmcProverCrash, ChosenSmtSolverIsNotRetriedWithMinisat) {
  if (!haveCbmc()) GTEST_SKIP();
  Script tool(R"(case " $* " in
  *" --z3 "*) kill -ABRT $$ ;;
  *) exec cbmc "$@" ;;
esac
)");
  CbmcProver::Options o;
  o.cbmc = tool.str();
  o.solver = "z3";
  CbmcProver p(o);
  auto r = p.prove(kProvable);
  ASSERT_FALSE(r);
  EXPECT_NE(r.error().message.find("crashed"), std::string::npos) << r.error().message;
  EXPECT_EQ(r.error().message.find("with minisat"), std::string::npos) << r.error().message;
  EXPECT_EQ(p.noteFor(kProvable), "");
}

TEST(CbmcPortfolio, ModelBAnswerFromZ3IsTheVerdict) {
  if (!haveCbmc() || !llvm::sys::findProgramByName("z3")) GTEST_SKIP();
  CbmcProver::Options o;
  o.vectorBZ3 = true;
  CbmcProver p(o);
  auto bad = p.prove(std::string("#define PORK_VECTOR_B\n") + kOverflow);
  ASSERT_TRUE(bad && !bad->empty());
  auto good = p.prove(std::string("#define PORK_VECTOR_B\n") + kProvable);
  ASSERT_TRUE(good && good->empty());
  EXPECT_EQ(p.vectorBQueries(), 2u);
  EXPECT_EQ(p.vectorBAnswers(), 2u);
}

TEST(CbmcPortfolio, VariableArithmeticRequiresAutoAndAvailableBitwuzla) {
  if (!haveCbmc()) GTEST_SKIP();
  Script tool(R"(case " $* " in
  *" --bitwuzla "*) exec sleep 10 ;;
  *) exec cbmc "$@" ;;
esac
)");
  CbmcProver::Options o;
  o.cbmc = tool.str();
  o.timeoutSeconds = 1;
  const auto query = std::string(pork::kDiamondArithmetic) + "\n" + kOverflow;
  for (bool installed : {false, true}) {
    for (bool automatic : {false, true}) {
      o.portfolio = automatic;
      o.diamondBitwuzla = installed;
      CbmcProver p(o);
      const auto bad = p.prove(query);
      ASSERT_TRUE(bad && !bad->empty());
      // A time limit is no error: nothing to report.
      EXPECT_EQ(p.noteFor(query).find("gave ERROR"), std::string::npos) << p.noteFor(query);
      unsigned expected = installed && automatic ? 1u : 0u;
      EXPECT_EQ(p.arithmeticQueries(), expected);
      EXPECT_EQ(p.retries(), expected);
      EXPECT_EQ(p.retryAnswers(), expected);
    }
  }
}
