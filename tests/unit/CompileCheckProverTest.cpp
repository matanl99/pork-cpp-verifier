#include "CompileCheckProver.hpp"

#include <gtest/gtest.h>

#include <atomic>

namespace {

using pork::CompileCheckProver;
using pork::ProofFailure;
using pork::ProofResult;

class Fake : public pork::IProver {
 public:
  std::atomic<int> calls = 0;
  ProofResult prove(const std::string&) override {
    ++calls;
    return std::vector<ProofFailure>{};
  }
  std::string configuration() const override { return "fake"; }
};

CompileCheckProver::Options options() {
  CompileCheckProver::Options o;
  o.header = PORK_CONTRACTS_DIR "/pork_fuzz.h";
  o.includeDirs = {PORK_CONTRACTS_DIR};
  return o;
}

// A program that compiles goes on to the prover.
TEST(CompileCheckProver, PassesCompilingProgram) {
  Fake fake;
  CompileCheckProver p(options(), fake);
  auto r = p.prove("struct D { int n; };\nstatic void grow(struct D *self) { self->n++; }\n"
                   "void pork_harness(void) { struct D d = {0}; grow(&d); __CPROVER_assert(d.n == 1, \"n\"); }\n");
  ASSERT_TRUE(r.has_value()) << r.error().message;
  EXPECT_EQ(fake.calls, 1);
  EXPECT_EQ(p.rejected(), 0u);
}

// SLV-170: a T ** passed for a T * (cbmc only warns) is an error of pork's
// translation; the prover is not asked.
TEST(CompileCheckProver, RejectsIncompatiblePointer) {
  Fake fake;
  CompileCheckProver p(options(), fake);
  auto r = p.prove("struct D { int n; };\nstatic void grow(struct D *self) { self->n++; }\n"
                   "void f(struct D *self) { grow(&self); }\n");
  ASSERT_FALSE(r.has_value());
  EXPECT_NE(r.error().message.find("the generated C does not compile"), std::string::npos) << r.error().message;
  EXPECT_NE(r.error().message.find("incompatible pointer type"), std::string::npos) << r.error().message;
  EXPECT_FALSE(r.error().timedOut);
  EXPECT_EQ(fake.calls, 0);
  EXPECT_EQ(p.rejected(), 1u);
}

TEST(CompileCheckProver, FirstError) {
  EXPECT_EQ(CompileCheckProver::firstError("/tmp/x.c: In function 'f':\n/tmp/x.c:3:31: error: bad thing\nmore\n"),
            "error: bad thing");
  EXPECT_EQ(CompileCheckProver::firstError("\nsomething else\n"), "something else");
}

}  // namespace
