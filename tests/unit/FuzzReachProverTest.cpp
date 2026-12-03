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
  // Bara rotens markörer (f_b:s står under en annan #ifdef och kompileras inte).
  EXPECT_EQ(FuzzReachProver::rootMarkers(p, "f_a"),
            (std::set<std::string>{"pork: reached f_a 0", "pork: reached f_a 1"}));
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

}  // namespace
