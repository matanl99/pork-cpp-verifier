// process::run ger bevisaren en egen TMPDIR och tar bort den efteråt, också
// när processen dödas vid tidsgränsen (cbmc lämnar annars lösarfiler i /tmp).
#include <gtest/gtest.h>

#include "ProverProcess.hpp"

#include <llvm/Support/FileSystem.h>
#include <llvm/Support/MemoryBuffer.h>
#include <llvm/Support/Program.h>
#include <llvm/Support/raw_ostream.h>
#include <llvm/ADT/SmallString.h>

#include <chrono>
#include <string>
#include <utility>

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

namespace {

// sh -c script with the given limit; the error message on a timeout, and
// the seconds it took on the clock.
std::pair<std::string, double> timedShell(const std::string& script, unsigned timeout) {
  auto sh = llvm::sys::findProgramByName("sh");
  EXPECT_TRUE(static_cast<bool>(sh));
  if (!sh) return {"", 0};
  llvm::StringRef args[] = {*sh, "-c", script};
  std::optional<llvm::StringRef> redirects[] = {std::nullopt, std::nullopt, std::nullopt};
  const auto start = std::chrono::steady_clock::now();
  auto r = pork::process::run("test-sh", *sh, args, redirects, {timeout, 0});
  const double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
  EXPECT_FALSE(r.has_value());
  if (r.has_value()) return {"", took};
  EXPECT_TRUE(r.error().timedOut);
  return {r.error().message, took};
}

}  // namespace

// SLV-240: the limit is the CPU time of the program and of the processes it
// starts (a solver). Two busy processes use 2 s of CPU time in about 1 s on
// two cores; on one core in about 2 s. Either way the CPU limit, not the
// clock backstop at 8 s, ends the run.
TEST(ProverProcess, TimeLimitIsTheCpuTimeOfTheGroup) {
  if (!llvm::sys::fs::exists("/proc/self/stat")) GTEST_SKIP() << "no /proc";
  auto [message, took] = timedShell("(while :; do :; done) & while :; do :; done", 2);
  EXPECT_NE(message.find("timed out after 2 s"), std::string::npos) << message;
  EXPECT_LT(took, 6.0);
}

// A run that waits a little longer than the limit, using no CPU time,
// ends by itself: the first samples of a new group (before setsid has run
// in the child) do not switch the limit to the clock.
TEST(ProverProcess, WaitingJustOverTheLimitFinishes) {
  if (!llvm::sys::fs::exists("/proc/self/stat")) GTEST_SKIP() << "no /proc";
  auto sh = llvm::sys::findProgramByName("sh");
  ASSERT_TRUE(static_cast<bool>(sh));
  llvm::StringRef args[] = {*sh, "-c", "exec sleep 1.6"};
  std::optional<llvm::StringRef> redirects[] = {std::nullopt, std::nullopt, std::nullopt};
  auto r = pork::process::run("test-sh", *sh, args, redirects, {1, 0});
  ASSERT_TRUE(r.has_value()) << r.error().message;
  EXPECT_EQ(*r, 0);
}

// A parent that only waits while its child computes: the child's CPU time
// is the group's, so the CPU limit ends the run, not the clock.
TEST(ProverProcess, ChildAloneUsesTheLimit) {
  if (!llvm::sys::fs::exists("/proc/self/stat")) GTEST_SKIP() << "no /proc";
  auto [message, took] = timedShell("(while :; do :; done) & wait", 1);
  EXPECT_NE(message.find("timed out after 1 s"), std::string::npos) << message;
  EXPECT_EQ(message.find("wall time"), std::string::npos) << message;
  EXPECT_LT(took, 3.5);
}

// A run that waits instead of computing is stopped after four times the
// limit on the clock, with its own message.
TEST(ProverProcess, WaitingRunStopsAtFourTimesTheLimit) {
  if (!llvm::sys::fs::exists("/proc/self/stat")) GTEST_SKIP() << "no /proc";
  auto [message, took] = timedShell("sleep 30", 1);
  EXPECT_NE(message.find("timed out after 4 s of wall time without using its 1 s of CPU time"), std::string::npos)
      << message;
  EXPECT_GE(took, 3.9);
  EXPECT_LT(took, 10.0);
}

// En bevisare (och dess lösare) får ingen core-fil: cadical avbryter med
// SIGABRT när den når minnesgränsen, och en core blir hundratals MB.
TEST(ProverProcess, NoCoreFiles) {
  auto sh = llvm::sys::findProgramByName("sh");
  ASSERT_TRUE(static_cast<bool>(sh));
  if (!llvm::sys::findProgramByName("prlimit")) GTEST_SKIP() << "prlimit saknas";
  llvm::SmallString<128> out;
  ASSERT_FALSE(llvm::sys::fs::createTemporaryFile("pork-test", "txt", out));
  llvm::StringRef args[] = {*sh, "-c", "ulimit -c"};
  std::optional<llvm::StringRef> redirects[] = {std::nullopt, llvm::StringRef(out), std::nullopt};
  auto r = pork::process::run("test-sh", *sh, args, redirects, {10, 0});
  ASSERT_TRUE(r.has_value());
  auto buf = llvm::MemoryBuffer::getFile(out);
  llvm::sys::fs::remove(out);
  ASSERT_TRUE(static_cast<bool>(buf));
  EXPECT_EQ((*buf)->getBuffer().trim(), "0");
}

// The memory limit is the started program's soft data limit. With prlimit it
// is set there, not in the forked copy of pork before execve, where a
// sanitizer build's next mapping would fail.
TEST(ProverProcess, MemoryLimitIsTheProgramsDataLimit) {
  auto sh = llvm::sys::findProgramByName("sh");
  ASSERT_TRUE(static_cast<bool>(sh));
  if (!llvm::sys::findProgramByName("prlimit")) GTEST_SKIP() << "no prlimit";
  llvm::SmallString<128> out;
  ASSERT_FALSE(llvm::sys::fs::createTemporaryFile("pork-test", "txt", out));
  llvm::StringRef args[] = {*sh, "-c", "ulimit -S -d"};
  std::optional<llvm::StringRef> redirects[] = {std::nullopt, llvm::StringRef(out), std::nullopt};
  auto r = pork::process::run("test-sh", *sh, args, redirects, {10, 300});
  ASSERT_TRUE(r.has_value());
  auto buf = llvm::MemoryBuffer::getFile(out);
  llvm::sys::fs::remove(out);
  ASSERT_TRUE(static_cast<bool>(buf));
  EXPECT_EQ((*buf)->getBuffer().trim(), std::to_string(300 * 1024));  // ulimit -d counts KiB
}

// PR1 (granskning 2026-12-04): en header som kontraktet inkluderar ingår i
// konfigurationen, så att cachen inte återanvänder ett svar efter en ändring.
TEST(ProverProcess, ContractSourcesFollowIncludes) {
  llvm::SmallString<128> dir;
  ASSERT_FALSE(llvm::sys::fs::createUniqueDirectory("pork-contracts", dir));
  std::string d(dir.str());
  auto write = [&](const std::string& name, const std::string& text) {
    std::error_code ec;
    llvm::raw_fd_ostream os(d + "/" + name, ec);
    ASSERT_FALSE(ec);
    os << text;
  };
  write("s.contracts.c", "#include \"bound.h\"\nint f(void) { return LIMIT; }\n");
  write("bound.h", "#define LIMIT 1000\n");
  std::string before = pork::process::contractSources({d + "/s.contracts.c"}, {});
  write("bound.h", "#define LIMIT 100000000\n");
  std::string after = pork::process::contractSources({d + "/s.contracts.c"}, {});
  EXPECT_NE(before, after);
  EXPECT_NE(after.find("100000000"), std::string::npos);
  llvm::sys::fs::remove(d + "/s.contracts.c");
  llvm::sys::fs::remove(d + "/bound.h");
  llvm::sys::fs::remove(d);
}

// A header named by a macro (`#include MODEL`) or found by `#include_next`
// is not known without the preprocessor: the configuration is then this
// run's own, so no answer of an earlier run is used (a change of the
// header would not change it otherwise). A literal include is followed, and
// the configuration stays the same from run to run.
TEST(ProverProcess, ContractSourcesWithAnIncludeByMacroAreThisRunsOwn) {
  llvm::SmallString<128> dir;
  ASSERT_FALSE(llvm::sys::fs::createUniqueDirectory("pork-contracts", dir));
  std::string d(dir.str());
  auto write = [&](const std::string& name, const std::string& text) {
    std::error_code ec;
    llvm::raw_fd_ostream os(d + "/" + name, ec);
    ASSERT_FALSE(ec);
    os << text;
  };
  write("m.contracts.c", "#define MODEL \"value.h\"\n#include MODEL\nint f(void) { return VALUE; }\n");
  write("n.contracts.c", "#include_next <value.h>\nint g(void) { return VALUE; }\n");
  write("l.contracts.c", "#  include \"value.h\"\nint h(void) { return VALUE; }\n");
  write("value.h", "#define VALUE 2\n");
  std::string byMacro = pork::process::contractSources({d + "/m.contracts.c"}, {});
  EXPECT_NE(byMacro.find("unknown include " + d + "/m.contracts.c: include MODEL (run "), std::string::npos) << byMacro;
  std::string next = pork::process::contractSources({d + "/n.contracts.c"}, {});
  EXPECT_NE(next.find("unknown include " + d + "/n.contracts.c: include_next <value.h> (run "), std::string::npos)
      << next;
  std::string literal = pork::process::contractSources({d + "/l.contracts.c"}, {});
  EXPECT_EQ(literal.find("unknown include"), std::string::npos) << literal;
  EXPECT_NE(literal.find("#define VALUE 2"), std::string::npos) << literal;
  for (const char* f : {"m.contracts.c", "n.contracts.c", "l.contracts.c", "value.h"})
    llvm::sys::fs::remove(d + "/" + f);
  llvm::sys::fs::remove(d);
}

// The directives are read as the preprocessor reads them: a comment
// between `#` and `include`, a line splice, the digraph %: and the trigraph
// ??= do not hide an include by macro, and a literal include written so is
// still followed. An include inside a comment or a string is none.
TEST(ProverProcess, ContractSourcesReadDirectivesAsThePreprocessor) {
  llvm::SmallString<128> dir;
  ASSERT_FALSE(llvm::sys::fs::createUniqueDirectory("pork-contracts", dir));
  std::string d(dir.str());
  auto write = [&](const std::string& name, const std::string& text) {
    std::error_code ec;
    llvm::raw_fd_ostream os(d + "/" + name, ec);
    ASSERT_FALSE(ec);
    os << text;
  };
  write("value.h", "#define VALUE 2\n");
  const std::vector<std::pair<std::string, std::string>> hidden = {
      {"comment.c", "#define MODEL \"value.h\"\n#/**/include MODEL\n"},
      {"splice.c", "#define MODEL \"value.h\"\n#inc\\\nlude MODEL\n"},
      {"digraph.c", "#define MODEL \"value.h\"\n%:include MODEL\n"},
      {"trigraph.c", "#define MODEL \"value.h\"\n?\?=include MODEL\n"},
  };
  for (const auto& [name, text] : hidden) {
    write(name, text);
    std::string key = pork::process::contractSources({d + "/" + name}, {});
    EXPECT_NE(key.find("unknown include " + d + "/" + name), std::string::npos) << name << ": " << key;
  }
  write("literal.c", "# /* x */ include /* y */ \"value.h\"\n");
  std::string literal = pork::process::contractSources({d + "/literal.c"}, {});
  EXPECT_EQ(literal.find("unknown include"), std::string::npos) << literal;
  EXPECT_NE(literal.find("#define VALUE 2"), std::string::npos) << literal;
  write("none.c", "/*\n#include MODEL\n*/\nconst char* s = \"#include MODEL\";\n// #include MODEL\n");
  std::string none = pork::process::contractSources({d + "/none.c"}, {});
  EXPECT_EQ(none.find("unknown include"), std::string::npos) << none;
  for (const char* f : {"value.h", "comment.c", "splice.c", "digraph.c", "trigraph.c", "literal.c", "none.c"})
    llvm::sys::fs::remove(d + "/" + f);
  llvm::sys::fs::remove(d);
}
