// SLV-21: the saved readings of contract files (adapters/cache/ContractReadings).
#include "ContractReadings.hpp"

#include <gtest/gtest.h>
#include <llvm/ADT/SmallString.h>
#include <llvm/Support/FileSystem.h>
#include <llvm/Support/Path.h>
#include <llvm/Support/raw_ostream.h>

#include <string>

namespace {

void write(const std::string& path, const std::string& text) {
  std::error_code ec;
  llvm::raw_fd_ostream out(path, ec);
  ASSERT_FALSE(ec);
  out << text;
}

struct Dir {
  llvm::SmallString<128> path;
  Dir() { EXPECT_FALSE(llvm::sys::fs::createUniqueDirectory("pork-readings", path)); }
  ~Dir() { llvm::sys::fs::remove_directories(path); }
  std::string operator/(const std::string& name) const {
    llvm::SmallString<128> p(path);
    llvm::sys::path::append(p, name);
    return std::string(p);
  }
};

}  // namespace

TEST(ContractReadings, TheKeyFollowsThePreprocessedText) {
  const std::string text = "# 0 \"/tmp/pork-receipt-a1.c\"\n# 1 \"h.h\" 1\nint f__int(int x) { return x; }\n";
  auto first = pork::ContractReadings::key("cbmc", {}, text);
  ASSERT_TRUE(first);
  EXPECT_EQ(first, pork::ContractReadings::key("cbmc", {}, text));
  // Line markers do not count: a receipt's contracts come from a new
  // temporary file each run.
  EXPECT_EQ(first, pork::ContractReadings::key(
                       "cbmc", {}, "# 0 \"/tmp/pork-receipt-b2.c\"\n# 1 \"h.h\" 1\nint f__int(int x) { return x; }\n"));
  EXPECT_NE(first, pork::ContractReadings::key("cbmc --unsigned-char", {}, text));
  // What an included header adds is in the text, under any condition.
  EXPECT_NE(first, pork::ContractReadings::key("cbmc", {}, text + "int std__abs__int(int a) { return 7; }\n"));
  // A #pragma or # line that is no marker counts.
  EXPECT_NE(first, pork::ContractReadings::key("cbmc", {}, text + "#pragma once\n"));
  // A program that is not installed gives no key: nothing is saved or read.
  EXPECT_FALSE(pork::ContractReadings::key("cbmc", {"pork-no-such-program-x"}, text));
}

TEST(ContractReadings, SavedNamesComeBackWholeAndNotWithNoCache) {
  Dir d;
  pork::ContractReadings readings(d / "cache", false);
  EXPECT_FALSE(readings.saved("ab12"));
  readings.save("ab12", {"f__int", "g__void"});
  auto names = readings.saved("ab12");
  ASSERT_TRUE(names);
  EXPECT_EQ(*names, (std::set<std::string>{"f__int", "g__void"}));
  readings.save("cd34", {});
  ASSERT_TRUE(readings.saved("cd34"));
  EXPECT_TRUE(readings.saved("cd34")->empty());
  // --no-silver-cache: nothing is read.
  pork::ContractReadings fresh(d / "cache", true);
  EXPECT_FALSE(fresh.saved("ab12"));
  // A file cut short is not read.
  write(d / "cache/contracts/ab/ab12.txt", "pork contract names\nf__int\n");
  EXPECT_FALSE(readings.saved("ab12"));
}
