#include "CompileCheckProver.hpp"

#include <gtest/gtest.h>

#include <llvm/ADT/SmallString.h>
#include <llvm/Support/FileSystem.h>
#include <llvm/Support/raw_ostream.h>

#include <atomic>
#include <string>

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

// A fake compiler: a shell script with `body`, made executable.
std::string fakeCc(const std::string& body) {
  llvm::SmallString<128> path;
  int fd = -1;
  if (llvm::sys::fs::createTemporaryFile("pork-fake-cc", "sh", fd, path)) return "";
  {
    llvm::raw_fd_ostream os(fd, /*shouldClose=*/true);
    os << "#!/bin/sh\n" << body << "\n";
  }
  llvm::sys::fs::setPermissions(path, llvm::sys::fs::owner_all);
  return path.str().str();
}

const char* kProgram = "void pork_harness(void) {}\n";

// A check that ran out of memory is not an error in pork's translation:
// the message says so, the prover is not asked, and nothing is counted as
// rejected. A plain error (no limit flags), so the cache does not keep it.
TEST(CompileCheckProver, OutOfMemoryIsNotATranslationError) {
  Fake fake;
  auto o = options();
  o.cc = fakeCc("echo '==7==ERROR: AddressSanitizer: out of memory: failed to allocate 0x1a0000 (1703936) bytes of "
                "InternalMmapVector (error code: 12)' >&2; exit 1");
  ASSERT_FALSE(o.cc.empty());
  CompileCheckProver p(o, fake);
  auto r = p.prove(kProgram);
  llvm::sys::fs::remove(o.cc);
  ASSERT_FALSE(r.has_value());
  EXPECT_EQ(r.error().message.find("does not compile"), std::string::npos) << r.error().message;
  EXPECT_NE(r.error().message.find("ran out of memory"), std::string::npos) << r.error().message;
  EXPECT_NE(r.error().message.find("not an error in pork's translation"), std::string::npos) << r.error().message;
  EXPECT_FALSE(pork::hitLimit(r.error()));
  EXPECT_EQ(fake.calls, 0);
  EXPECT_EQ(p.rejected(), 0u);
}

// A compiler killed by a signal (the kernel's out-of-memory killer).
TEST(CompileCheckProver, KilledCompilerIsNotATranslationError) {
  Fake fake;
  auto o = options();
  o.cc = fakeCc("kill -9 $$");
  ASSERT_FALSE(o.cc.empty());
  CompileCheckProver p(o, fake);
  auto r = p.prove(kProgram);
  llvm::sys::fs::remove(o.cc);
  ASSERT_FALSE(r.has_value());
  EXPECT_EQ(r.error().message.find("does not compile"), std::string::npos) << r.error().message;
  EXPECT_NE(r.error().message.find("probably out of memory"), std::string::npos) << r.error().message;
  EXPECT_FALSE(pork::hitLimit(r.error()));
  EXPECT_EQ(fake.calls, 0);
}

TEST(CompileCheckProver, OutOfMemoryLine) {
  EXPECT_EQ(CompileCheckProver::outOfMemory("cc1: out of memory allocating 65536 bytes\n"),
            "cc1: out of memory allocating 65536 bytes");
  EXPECT_EQ(CompileCheckProver::outOfMemory("terminate called after throwing an instance of 'std::bad_alloc'\n"),
            "terminate called after throwing an instance of 'std::bad_alloc'");
  EXPECT_EQ(CompileCheckProver::outOfMemory("virtual memory exhausted: Cannot allocate memory\n"),
            "virtual memory exhausted: Cannot allocate memory");
  // A compiler error comes first, even when an echoed source line names memory.
  EXPECT_EQ(CompileCheckProver::outOfMemory("/tmp/x.c:3:5: error: bad thing\n    3 | f(\"out of memory\");\n"),
            std::nullopt);
  EXPECT_EQ(CompileCheckProver::outOfMemory("/tmp/x.c:3:5: warning: something\n"), std::nullopt);
}

}  // namespace
