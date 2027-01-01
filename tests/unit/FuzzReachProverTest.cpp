#include "FuzzReachProver.hpp"

#include <gtest/gtest.h>

#include <atomic>

namespace {

using pork::FuzzReachProver;
using pork::ProofFailure;
using pork::ProofResult;
using pork::ProverError;

class Fake : public pork::IProver {
 public:
  explicit Fake(ProofResult a) : answer(std::move(a)) {}
  ProofResult answer;
  std::atomic<int> calls = 0;
  ProofResult prove(const std::string&) override {
    ++calls;
    return answer;
  }
  std::string configuration() const override { return "fake"; }
  unsigned timeoutSeconds() const override { return 7; }
};

const ProofResult kNoneReached = std::vector<ProofFailure>{};

FuzzReachProver::Options options() {
  FuzzReachProver::Options o;
  o.runtimeDir = PORK_CONTRACTS_DIR;
  o.includeDirs = {PORK_CONTRACTS_DIR};
  o.runs = 10000;
  o.seconds = 5;
  return o;
}

TEST(FuzzReachProver, RootAndMarkers) {
  std::string p =
      "#define PORK_REACH_f_a 1\n"
      "#ifdef PORK_REACH_f_a\n__CPROVER_assert(0, \"pork: reached f_a 0\");\n#endif\n"
      "#ifdef PORK_REACH_f_b\n__CPROVER_assert(0, \"pork: reached f_b 0\");\n#endif\n"
      "__CPROVER_assert(0, \"pork: reached f_a 1\"); __CPROVER_assert(0, \"pork: reached f_a 1\");\n";
  EXPECT_EQ(FuzzReachProver::reachRoot(p), "f_a");
  EXPECT_EQ(FuzzReachProver::reachRoot("int x;"), "");
  // Only the defined functions' markers (f_b's sit under an #ifdef that does
  // not hold and are not compiled).
  EXPECT_EQ(FuzzReachProver::reachMarkers(p),
            (std::set<std::string>{"pork: reached f_a 0", "pork: reached f_a 1"}));
  // A called function whose body is inlined has its own line after the root (SLV-52).
  std::string q = "#define PORK_REACH_f_a 1\n#define PORK_REACH_f_b 1\n" + p.substr(p.find('\n') + 1);
  EXPECT_EQ(FuzzReachProver::reachNames(q), (std::vector<std::string>{"f_a", "f_b"}));
  EXPECT_EQ(FuzzReachProver::reachMarkers(q),
            (std::set<std::string>{"pork: reached f_a 0", "pork: reached f_a 1", "pork: reached f_b 0"}));
}

TEST(FuzzReachProver, NondetDefinitions) {
  std::string d = FuzzReachProver::nondetDefinitions(
      "int __VERIFIER_nondet_pork_int(void);\n_Bool __VERIFIER_nondet_pork_bool(void);\n"
      "struct s_X __VERIFIER_nondet_pork_struct_s_X(void);\ndouble __VERIFIER_nondet_pork_double(void);\n"
      "int __VERIFIER_nondet_pork_int(void);\n  int k = __VERIFIER_nondet_pork_int(void);\n");
  EXPECT_NE(d.find("int __VERIFIER_nondet_pork_int(void) { int r; pork_fz_fill(&r, sizeof r); return r; }"),
            std::string::npos);
  EXPECT_NE(d.find("return b & 1;"), std::string::npos);
  EXPECT_NE(d.find("struct s_X __VERIFIER_nondet_pork_struct_s_X(void) { struct s_X r;"), std::string::npos);
  EXPECT_NE(d.find("(double)pork_fz_double()"), std::string::npos);
  EXPECT_EQ(d.find("int __VERIFIER_nondet_pork_int(void) {"), d.rfind("int __VERIFIER_nondet_pork_int(void) {"));
}

TEST(FuzzReachProver, ParseReached) {
  EXPECT_EQ(FuzzReachProver::parseReached("runs 3 rejected 0 crashed 0 hung 0\nreached 2 pork: reached f 0\n"),
            (std::set<std::string>{"pork: reached f 0"}));
}

TEST(FuzzReachProver, OtherProgramsGoToOther) {
  Fake cbmc(kNoneReached);
  FuzzReachProver p(options(), cbmc);
  EXPECT_EQ(p.prove("void pork_harness(void) {}"), kNoneReached);
  EXPECT_EQ(cbmc.calls, 1);
  EXPECT_EQ(p.tried(), 0u);
}

// Riktig körning: k == 1234 och k < 10 nås, k > 100 && k < 50 aldrig.
const char* kProgram =
    "#define PORK_REACH_f_g 1\n"
    "int __VERIFIER_nondet_pork_int(void);\n"
    "void f_g(int k) {\n"
    "  if (k < 10) {\n#ifdef PORK_REACH_f_g\n__CPROVER_assert(0, \"pork: reached f_g 0\");\n#endif\n }\n"
    "  if (k >= 0 && k < 3) {\n#ifdef PORK_REACH_f_g\n__CPROVER_assert(0, \"pork: reached f_g 1\");\n#endif\n }\n"
    "%DEAD%"
    "}\n"
    "void pork_harness(void) {\n  int k = __VERIFIER_nondet_pork_int();\n  __CPROVER_assume(k > -5);\n  f_g(k);\n}\n";

std::string program(bool dead) {
  std::string p = kProgram;
  std::string d = dead ? "  if (k > 100 && k < 50) {\n#ifdef PORK_REACH_f_g\n__CPROVER_assert(0, \"pork: reached "
                         "f_g 2\");\n#endif\n }\n"
                       : "";
  return p.replace(p.find("%DEAD%"), 6, d);
}

TEST(FuzzReachProver, AdjacentSignedIntsWithASmallSize) {
  Fake other(kNoneReached);
  auto o = options();
  o.runs = 100000;
  FuzzReachProver p(o, other);
  const char* program = R"(#define PORK_REACH_f_pair 1
struct pair { int data[2]; unsigned long size; };
struct pair __VERIFIER_nondet_pair(void);
void pork_harness(void) {
  struct pair a = __VERIFIER_nondet_pair();
  __CPROVER_assume(a.size == 2 && a.data[0] == -1 && a.data[1] == 2);
  __CPROVER_assert(0, "pork: reached f_pair 0");
}
)";
  auto r = p.prove(program);
  ASSERT_TRUE(r);
  ASSERT_EQ(r->size(), 1u);
  EXPECT_EQ(r->front().description, "pork: reached f_pair 0");
  EXPECT_EQ(other.calls, 0);
}

TEST(FuzzReachProver, AllReachedIsTheAnswer) {
  Fake cbmc(std::unexpected(ProverError{"cbmc timed out", true}));
  FuzzReachProver p(options(), cbmc);
  auto r = p.prove(program(false));
  ASSERT_TRUE(r);
  ASSERT_EQ(r->size(), 2u);
  EXPECT_EQ((*r)[0].description, "pork: reached f_g 0");
  EXPECT_EQ(cbmc.calls, 0);
  EXPECT_EQ(p.allReached(), 1u);
}

// En markör som inte nås: aldrig "död" härifrån, programmet går till cbmc.
TEST(FuzzReachProver, MissingMarkerGoesToOther) {
  Fake cbmc(kNoneReached);
  FuzzReachProver p(options(), cbmc);
  EXPECT_EQ(p.prove(program(true)), kNoneReached);
  EXPECT_EQ(cbmc.calls, 1);
  EXPECT_EQ(p.allReached(), 0u);
}

// Går inte att länka (funktion utan kropp): till cbmc.
TEST(FuzzReachProver, LinkErrorGoesToOther) {
  Fake cbmc(kNoneReached);
  FuzzReachProver p(options(), cbmc);
  std::string q = program(false);
  q.replace(q.find("  f_g(k);"), 9, "  f_g(k); missing_fn();");
  q.insert(q.find("void f_g"), "void missing_fn(void);\n");
  EXPECT_EQ(p.prove(q), kNoneReached);
  EXPECT_EQ(cbmc.calls, 1);
}

// Assume håller inte för något indata: inget nås, till cbmc.
TEST(FuzzReachProver, AssumeIsRespected) {
  Fake cbmc(kNoneReached);
  FuzzReachProver p(options(), cbmc);
  std::string q = program(false);
  q.replace(q.find("k > -5"), 6, "k > 2147483646 && k < 0");
  EXPECT_EQ(p.prove(q), kNoneReached);
  EXPECT_EQ(cbmc.calls, 1);
}

// SLV-88: a failed model limit ends the run, as the provers assume the limit after
// checking it: a marker after a limit that never holds is not reached
// within the model, and the program goes to cbmc.
TEST(FuzzReachProver, FailedLimitEndsTheRun) {
  Fake cbmc(kNoneReached);
  FuzzReachProver p(options(), cbmc);
  std::string q = program(false);
  q.replace(q.find("  if (k >= 0 && k < 3)"), 0, "  PORK_LIMIT(k < -10, \"test model limit\");\n");
  EXPECT_EQ(p.prove(q), kNoneReached);
  EXPECT_EQ(cbmc.calls, 1);
  EXPECT_EQ(p.allReached(), 0u);
}

// A limit that holds for some inputs keeps those runs, and the markers
// reached before a failed limit stay reached.
TEST(FuzzReachProver, LimitThatHoldsKeepsTheRun) {
  Fake cbmc(std::unexpected(ProverError{"cbmc timed out", true}));
  FuzzReachProver p(options(), cbmc);
  std::string q = program(false);
  q.replace(q.find("  if (k >= 0 && k < 3)"), 0, "  PORK_LIMIT(k < 2, \"test model limit\");\n");
  auto r = p.prove(q);
  ASSERT_TRUE(r);
  EXPECT_EQ(r->size(), 2u);
  EXPECT_EQ(cbmc.calls, 0);
  EXPECT_EQ(p.allReached(), 1u);
}

// A called function's markers count too (SLV-52, SLV-88): the runs used to
// answer with the root's only, and the caller failed on the callee's statements.
const char* kCallee =
    "#define PORK_REACH_f_s 1\n"
    "#define PORK_REACH_f_h 1\n"
    "unsigned long __VERIFIER_nondet_pork_ulong(void);\n"
    "_Bool f_h(unsigned long n) {\n"
    "#ifdef PORK_REACH_f_h\n__CPROVER_assert(0, \"pork: reached f_h 0\");\n#endif\n"
    "%CALLEE%"
    "  return n == 3;\n}\n"
    "_Bool f_s(unsigned long n) {\n"
    "#ifdef PORK_REACH_f_s\n__CPROVER_assert(0, \"pork: reached f_s 0\");\n#endif\n"
    "  return f_h(n);\n}\n"
    "void pork_harness(void) {\n  unsigned long n = __VERIFIER_nondet_pork_ulong();\n  __CPROVER_assume(n <= 16);\n"
    "  f_s(n);\n}\n";

std::string callee(const std::string& extra) {
  std::string p = kCallee;
  return p.replace(p.find("%CALLEE%"), 8, extra);
}

TEST(FuzzReachProver, CalleeMarkersAreAnswered) {
  Fake cbmc(std::unexpected(ProverError{"cbmc timed out", true}));
  FuzzReachProver p(options(), cbmc);
  auto r = p.prove(callee(""));
  ASSERT_TRUE(r);
  std::set<std::string> got;
  for (const auto& f : *r) got.insert(f.description);
  EXPECT_EQ(got, (std::set<std::string>{"pork: reached f_h 0", "pork: reached f_s 0"}));
  EXPECT_EQ(cbmc.calls, 0);
}

// A marker in the callee that is not reached: to cbmc, as for the root.
TEST(FuzzReachProver, MissingCalleeMarkerGoesToOther) {
  Fake cbmc(kNoneReached);
  FuzzReachProver p(options(), cbmc);
  EXPECT_EQ(p.prove(callee("  if (n > 20) {\n#ifdef PORK_REACH_f_h\n__CPROVER_assert(0, \"pork: reached f_h 1\");\n"
                           "#endif\n  }\n")),
            kNoneReached);
  EXPECT_EQ(cbmc.calls, 1);
  EXPECT_EQ(p.allReached(), 0u);
}

}  // namespace
