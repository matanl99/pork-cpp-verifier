#include "CachingProver.hpp"

#include <gtest/gtest.h>
#include <llvm/Support/FileSystem.h>

using pork::CachingProver;
using pork::ProofFailure;
using pork::ProofResult;
using pork::ProverError;

namespace {

class CountingProver : public pork::IProver {
 public:
  ProofResult answer = std::vector<ProofFailure>{};
  std::string config = "v1";
  unsigned timeout = 30;
  unsigned conflicts = 0;
  unsigned memory = 4096;
  int calls = 0;
  ProofResult prove(const std::string&) override {
    ++calls;
    return answer;
  }
  std::string configuration() const override { return config; }
  unsigned timeoutSeconds() const override { return timeout; }
  unsigned conflictLimit() const override { return conflicts; }
  unsigned memoryLimitMB() const override { return memory; }
  std::string note;
  std::string noteFor(const std::string&) const override { return note; }
};

// En tom katalog per test, borttagen efteråt.
class CachingProverTest : public ::testing::Test {
 protected:
  void SetUp() override {
    llvm::SmallString<128> d;
    ASSERT_FALSE(llvm::sys::fs::createUniqueDirectory("pork-cache-test", d));
    dir = std::string(d);
  }
  void TearDown() override { (void)llvm::sys::fs::remove_directories(dir); }

  CachingProver make(bool retryTimeouts = false) { return CachingProver(inner, {dir, retryTimeouts}); }
  CachingProver proveAgain() { return CachingProver(inner, {dir, false, true}); }

  std::string dir;
  CountingProver inner;
};

}  // namespace

TEST_F(CachingProverTest, SecondProveOfSameProgramComesFromCache) {
  inner.answer = std::vector<ProofFailure>{{"overflow in a + b", "/src/x.cpp", 7, "", "    a = 2147483647\n    b = 1\n"},
                                           {pork::loopBoundFailure(4), "x.cpp", 9, "", "", true},
                                           {"no body", "", 0, "std__hypot__float__float"}};
  auto first = make().prove("int f(void);");
  auto again = make();
  auto second = again.prove("int f(void);");
  EXPECT_EQ(inner.calls, 1);
  EXPECT_EQ(again.hits(), 1u);
  ASSERT_TRUE(second.has_value());
  EXPECT_EQ(*second, *first);
}

TEST_F(CachingProverTest, ChangedProgramIsProvedAgain) {
  (void)make().prove("int f(void);");
  (void)make().prove("int f(int);");
  EXPECT_EQ(inner.calls, 2);
}

TEST_F(CachingProverTest, ChangedConfigurationIsProvedAgain) {
  (void)make().prove("int f(void);");
  inner.config = "v2";
  (void)make().prove("int f(void);");
  EXPECT_EQ(inner.calls, 2);
}

TEST_F(CachingProverTest, TimeoutIsSavedAndReportedAsCached) {
  inner.answer = std::unexpected(ProverError{"cbmc timed out after 30 s", true});
  (void)make().prove("slow");
  auto r = make().prove("slow");
  EXPECT_EQ(inner.calls, 1);
  ASSERT_FALSE(r.has_value());
  EXPECT_TRUE(r.error().timedOut);
  EXPECT_EQ(r.error().message, "cbmc timed out after 30 s (cached)");
}

TEST_F(CachingProverTest, RetryTimeoutsProvesSavedTimeoutAgainAndSavesNewAnswer) {
  inner.answer = std::unexpected(ProverError{"cbmc timed out after 30 s", true});
  (void)make().prove("slow");
  inner.answer = std::vector<ProofFailure>{};
  auto r = make(/*retryTimeouts=*/true).prove("slow");
  EXPECT_EQ(inner.calls, 2);
  EXPECT_TRUE(r.has_value());
  (void)make().prove("slow");  // det nya svaret (bevisat) är sparat
  EXPECT_EQ(inner.calls, 2);
}

TEST_F(CachingProverTest, OtherErrorsAreNotSaved) {
  inner.answer = std::unexpected(ProverError{"cbmc not found"});
  (void)make().prove("p");
  (void)make().prove("p");
  EXPECT_EQ(inner.calls, 2);
}

TEST_F(CachingProverTest, KeyDependsOnBothConfigurationAndProgram) {
  auto a = make().key("p");
  inner.config = "v2";
  auto b = make().key("p");
  EXPECT_NE(a, b);
  EXPECT_EQ(a.size(), 64u);
  // Gränsen mellan konfiguration och program är otvetydig.
  inner.config = "ab";
  auto c = make().key("c");
  inner.config = "a";
  EXPECT_NE(c, make().key("bc"));
}

// Snabbt pass + långsamt pass: tidsgränsen ingår inte i nyckeln.

TEST_F(CachingProverTest, KeyDoesNotDependOnTimeout) {
  auto a = make().key("p");
  inner.timeout = 600;
  EXPECT_EQ(a, make().key("p"));
}

TEST_F(CachingProverTest, AnswerIsReusedWithAnotherTimeout) {
  inner.timeout = 10;
  (void)make().prove("p");
  inner.timeout = 600;
  auto r = make().prove("p");
  EXPECT_EQ(inner.calls, 1);
  EXPECT_TRUE(r.has_value());
}

TEST_F(CachingProverTest, TimeoutIsReusedWhenTheNewLimitIsNotHigher) {
  inner.answer = std::unexpected(ProverError{"cbmc timed out after 30 s", true});
  (void)make().prove("slow");
  (void)make().prove("slow");  // samma gräns
  inner.timeout = 10;
  auto c = make();
  auto r = c.prove("slow");  // lägre gräns
  EXPECT_EQ(inner.calls, 1);
  ASSERT_FALSE(r.has_value());
  EXPECT_TRUE(r.error().timedOut);
  EXPECT_EQ(c.timeouts(), 1u);
}

TEST_F(CachingProverTest, TimeoutIsProvedAgainWithAHigherLimitAndTheAnswerIsKept) {
  inner.timeout = 10;
  inner.answer = std::unexpected(ProverError{"cbmc timed out after 10 s", true});
  (void)make().prove("slow");
  inner.timeout = 600;
  inner.answer = std::vector<ProofFailure>{};
  auto r = make().prove("slow");
  EXPECT_EQ(inner.calls, 2);
  EXPECT_TRUE(r.has_value());
  inner.timeout = 10;  // nästa snabba pass: svaret är sparat
  auto again = make();
  EXPECT_TRUE(again.prove("slow").has_value());
  EXPECT_EQ(inner.calls, 2);
  EXPECT_EQ(again.timeouts(), 0u);
}

TEST_F(CachingProverTest, TimeoutIsProvedAgainWithoutALimit) {
  inner.answer = std::unexpected(ProverError{"cbmc timed out after 30 s", true});
  (void)make().prove("slow");
  inner.timeout = 0;
  (void)make().prove("slow");
  EXPECT_EQ(inner.calls, 2);
}

TEST_F(CachingProverTest, NewTimeoutsAreCounted) {
  inner.answer = std::unexpected(ProverError{"cbmc timed out after 30 s", true});
  auto c = make();
  (void)c.prove("a");
  (void)c.prove("b");
  EXPECT_EQ(c.timeouts(), 2u);
}

// SLV-90: "gav upp vid konfliktgränsen" sparas med gränsen, som en timeout.
TEST_F(CachingProverTest, GaveUpIsReusedWhenTheNewConflictLimitIsNotHigher) {
  inner.conflicts = 1000;
  inner.answer = std::unexpected(ProverError{"solver gave up after 1000 conflicts", false, 1000});
  (void)make().prove("hard");
  inner.conflicts = 500;
  auto c = make();
  auto r = c.prove("hard");
  EXPECT_EQ(inner.calls, 1);
  ASSERT_FALSE(r.has_value());
  EXPECT_EQ(r.error().gaveUpAt, 1000u);
  EXPECT_FALSE(r.error().timedOut);
  EXPECT_EQ(c.timeouts(), 0u);
}

TEST_F(CachingProverTest, GaveUpIsProvedAgainWithAHigherOrNoConflictLimit) {
  inner.conflicts = 1000;
  inner.answer = std::unexpected(ProverError{"solver gave up after 1000 conflicts", false, 1000});
  (void)make().prove("hard");
  inner.conflicts = 5000;
  (void)make().prove("hard");
  EXPECT_EQ(inner.calls, 2);
  inner.conflicts = 0;
  inner.answer = std::vector<ProofFailure>{};
  EXPECT_TRUE(make().prove("hard").has_value());
  EXPECT_EQ(inner.calls, 3);
  inner.conflicts = 1000;  // svaret är sparat och gäller för alla gränser
  EXPECT_TRUE(make().prove("hard").has_value());
  EXPECT_EQ(inner.calls, 3);
}

TEST_F(CachingProverTest, RetryTimeoutsDoesNotRetryGaveUp) {
  inner.conflicts = 1000;
  inner.answer = std::unexpected(ProverError{"solver gave up after 1000 conflicts", false, 1000});
  (void)make().prove("hard");
  (void)make(/*retryTimeouts=*/true).prove("hard");
  EXPECT_EQ(inner.calls, 1);
}

TEST_F(CachingProverTest, ConflictLimitIsNotPartOfTheKey) {
  auto c = make();
  std::string a = c.key("p");
  inner.conflicts = 77;
  EXPECT_EQ(c.key("p"), a);
}

// SLV-99: slut på minne sparas med minnesgränsen, som en timeout.
TEST_F(CachingProverTest, OutOfMemoryIsReusedWhenTheNewMemoryLimitIsNotHigher) {
  inner.answer = std::unexpected(ProverError{"cbmc ran out of memory at 4096 MB", false, 0, 4096});
  auto first = make();
  (void)first.prove("big");
  EXPECT_EQ(first.outOfMemory(), 1u);
  inner.memory = 2048;
  auto c = make();
  auto r = c.prove("big");
  EXPECT_EQ(inner.calls, 1);
  ASSERT_FALSE(r.has_value());
  EXPECT_EQ(r.error().outOfMemoryAt, 4096u);
  EXPECT_FALSE(r.error().timedOut);
  EXPECT_EQ(c.outOfMemory(), 1u);
  EXPECT_EQ(c.timeouts(), 0u);
}

TEST_F(CachingProverTest, OutOfMemoryIsProvedAgainWithAHigherOrNoMemoryLimit) {
  inner.answer = std::unexpected(ProverError{"cbmc ran out of memory at 4096 MB", false, 0, 4096});
  (void)make().prove("big");
  inner.memory = 16384;
  (void)make().prove("big");
  EXPECT_EQ(inner.calls, 2);
  inner.memory = 0;
  inner.answer = std::vector<ProofFailure>{};
  EXPECT_TRUE(make().prove("big").has_value());
  EXPECT_EQ(inner.calls, 3);
  inner.memory = 4096;  // svaret är sparat och gäller för alla gränser
  EXPECT_TRUE(make().prove("big").has_value());
  EXPECT_EQ(inner.calls, 3);
}

TEST_F(CachingProverTest, RetryTimeoutsAlsoRetriesOutOfMemory) {
  inner.answer = std::unexpected(ProverError{"cbmc ran out of memory at 4096 MB", false, 0, 4096});
  (void)make().prove("big");
  (void)make(/*retryTimeouts=*/true).prove("big");
  EXPECT_EQ(inner.calls, 2);
}

TEST_F(CachingProverTest, MemoryLimitIsNotPartOfTheKey) {
  auto c = make();
  std::string a = c.key("p");
  inner.memory = 77;
  EXPECT_EQ(c.key("p"), a);
}

// Fynd 2 (granskning av cache/process 2026-12-04): fynd under en konfliktgräns
// kan vara en ofullständig lista (lösaren gav upp efter dem): sparas inte.
TEST_F(CachingProverTest, FindingsUnderAConflictLimitAreNotSaved) {
  inner.conflicts = 5;
  inner.answer = std::vector<ProofFailure>{{"overflow", "x.cpp", 3, ""}};
  (void)make().prove("p");
  inner.conflicts = 0;
  inner.answer = std::vector<ProofFailure>{{"overflow", "x.cpp", 3, ""}, {"division by zero", "x.cpp", 4, ""}};
  auto r = make().prove("p");
  EXPECT_EQ(inner.calls, 2);
  ASSERT_TRUE(r.has_value());
  EXPECT_EQ(r->size(), 2u);
}

// Fynd 4 (granskning av cache/process 2026-12-04): en timeout skriver inte
// över ett bevis som en samtidig körning sparade under tiden.
namespace {
class RacingProver : public CountingProver {
 public:
  std::string dir;
  ProofResult prove(const std::string& program) override {
    ++calls;
    CountingProver other;  // samma konfiguration, bevisar på en gång
    other.config = config;
    other.timeout = 30;
    (void)CachingProver(other, {dir, false}).prove(program);
    return std::unexpected(ProverError{"timed out after 3 s", true});
  }
};
}  // namespace

TEST_F(CachingProverTest, TimeoutDoesNotOverwriteAnAnswerSavedMeanwhile) {
  RacingProver racing;
  racing.dir = dir;
  racing.timeout = 3;
  auto r = CachingProver(racing, {dir, false}).prove("p");
  EXPECT_FALSE(r.has_value());  // den egna körningen slog i gränsen
  inner.timeout = 3;
  auto again = make().prove("p");  // det sparade beviset står kvar
  EXPECT_TRUE(again.has_value());
  EXPECT_EQ(inner.calls, 0);
}

// Ett svar med en anmärkning (lösaren kraschade, minisat svarade)
// gäller körningen och sparas inte; anmärkningen går igenom cachen.
TEST_F(CachingProverTest, AnswerWithANoteIsNotSaved) {
  inner.note = "cadical crashed (SIGABRT), proved with minisat";
  auto cache = make();
  auto first = cache.prove("int f(void);");
  ASSERT_TRUE(first.has_value());
  EXPECT_EQ(cache.noteFor("int f(void);"), inner.note);
  inner.note.clear();
  (void)make().prove("int f(void);");
  EXPECT_EQ(inner.calls, 2);
}

// SLV-100: ett sparat svar utan att bevisaren körs, vilken gräns det än har.
TEST_F(CachingProverTest, SavedGivesAnyStoredAnswerWithoutProving) {
  auto c = make();
  EXPECT_FALSE(c.saved("p").has_value());
  (void)c.prove("p");
  inner.timeout = 10;
  inner.answer = std::unexpected(ProverError{"cbmc timed out after 10 s", true});
  (void)c.prove("slow");
  inner.timeout = 600;  // högre gräns: prove() skulle försöka igen, saved() inte
  auto again = make();
  auto p = again.saved("p");
  auto slow = again.saved("slow");
  EXPECT_EQ(inner.calls, 2);
  ASSERT_TRUE(p.has_value());
  EXPECT_TRUE(p->has_value());
  ASSERT_TRUE(slow.has_value());
  ASSERT_FALSE(slow->has_value());
  EXPECT_TRUE(slow->error().timedOut);
  EXPECT_EQ(again.timeouts(), 1u);
}

TEST_F(CachingProverTest, ProveAgainReadsNothingAndSavesAnAnswer) {
  (void)make().prove("int f(void);");
  auto again = proveAgain();
  auto r = again.prove("int f(void);");
  EXPECT_EQ(inner.calls, 2);
  EXPECT_EQ(again.hits(), 0u);
  EXPECT_EQ(again.stored(), 1u);
  ASSERT_TRUE(r.has_value());
  EXPECT_FALSE(again.saved("int f(void);").has_value());
  (void)proveAgain().prove("int g(void);");
  auto reader = make();
  EXPECT_TRUE(reader.prove("int g(void);").has_value());
  EXPECT_EQ(reader.hits(), 1u);
  EXPECT_EQ(inner.calls, 3);
}

TEST_F(CachingProverTest, ProveAgainReplacesASavedTimeoutWithAnAnswer) {
  inner.answer = std::unexpected(ProverError{"cbmc timed out after 30 s", true});
  (void)make().prove("int f(void);");
  inner.answer = std::vector<ProofFailure>{};
  EXPECT_TRUE(proveAgain().prove("int f(void);").has_value());
  auto reader = make();
  EXPECT_TRUE(reader.prove("int f(void);").has_value());
  EXPECT_EQ(reader.hits(), 1u);
  EXPECT_EQ(inner.calls, 2);
}

TEST_F(CachingProverTest, ProveAgainDoesNotSaveATimeout) {
  inner.answer = std::unexpected(ProverError{"cbmc timed out after 30 s", true});
  auto again = proveAgain();
  auto r = again.prove("int f(void);");
  ASSERT_FALSE(r.has_value());
  EXPECT_EQ(r.error().message, "cbmc timed out after 30 s");
  EXPECT_EQ(again.stored(), 0u);
  EXPECT_EQ(again.timeouts(), 1u);
  auto reader = make();
  (void)reader.prove("int f(void);");
  EXPECT_EQ(reader.hits(), 0u);
  EXPECT_EQ(inner.calls, 2);
}

TEST_F(CachingProverTest, ProveAgainKeepsASavedAnswerOnATimeout) {
  (void)make().prove("int f(void);");
  inner.answer = std::unexpected(ProverError{"cbmc timed out after 30 s", true});
  EXPECT_FALSE(proveAgain().prove("int f(void);").has_value());
  auto reader = make();
  EXPECT_TRUE(reader.prove("int f(void);").has_value());
  EXPECT_EQ(reader.hits(), 1u);
  EXPECT_EQ(inner.calls, 2);
}
