// process::run ger bevisaren en egen TMPDIR och tar bort den efteråt, också
// när processen dödas vid tidsgränsen (cbmc lämnar annars lösarfiler i /tmp).
#include <gtest/gtest.h>

#include "ProverProcess.hpp"

#include <llvm/Support/FileSystem.h>
#include <llvm/Support/MemoryBuffer.h>
#include <llvm/Support/Program.h>

#include <string>

namespace {

// Kör sh, som skriver en fil i $TMPDIR, skriver ut katalogen och sover
// `seconds`. Returnerar run:s resultat och katalogen som processen fick.
struct Outcome {
  std::expected<int, pork::ProverError> result;
  std::string dir;
};

Outcome runShell(const std::string& seconds, unsigned timeout) {
  auto sh = llvm::sys::findProgramByName("sh");
  EXPECT_TRUE(static_cast<bool>(sh));
  if (!sh) return {0, ""};
  llvm::SmallString<128> out;
  EXPECT_FALSE(llvm::sys::fs::createTemporaryFile("pork-test", "txt", out));
  std::string script = "echo \"$TMPDIR\" && touch \"$TMPDIR/solver.cnf\" && sleep " + seconds;
  llvm::StringRef args[] = {*sh, "-c", script};
  std::optional<llvm::StringRef> redirects[] = {std::nullopt, llvm::StringRef(out), std::nullopt};
  auto r = pork::process::run("test-sh", *sh, args, redirects, {timeout, 0});
  std::string dir;
  if (auto buf = llvm::MemoryBuffer::getFile(out)) dir = (*buf)->getBuffer().trim().str();
  llvm::sys::fs::remove(out);
  return {r, dir};
}

}  // namespace

TEST(ProverProcess, TempDirIsRemovedAfterNormalExit) {
  auto [r, dir] = runShell("0", 10);
  ASSERT_TRUE(r.has_value());
  EXPECT_EQ(*r, 0);
  ASSERT_TRUE(llvm::StringRef(dir).contains("pork-test-sh-")) << dir;
  EXPECT_FALSE(llvm::sys::fs::exists(dir)) << dir;
}

TEST(ProverProcess, TempDirIsRemovedAfterTimeout) {
  auto [r, dir] = runShell("30", 1);
  ASSERT_FALSE(r.has_value());
  EXPECT_TRUE(r.error().timedOut);
  ASSERT_TRUE(llvm::StringRef(dir).contains("pork-test-sh-")) << dir;
  EXPECT_FALSE(llvm::sys::fs::exists(dir)) << dir;
}
