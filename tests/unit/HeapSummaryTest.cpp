#include "HeapSummary.hpp"

#include <gtest/gtest.h>

using pork::parseHeapSummary;

// SLV-259: member and constant lines, with or without a section, and
// comments.
TEST(HeapSummary, ReadsMembersAndConstants) {
  auto s = parseHeapSummary(
      "# a comment\n"
      "member std::vector::push_back grow [vector.modifiers]\n"
      "member std::vector::reserve exact\n"
      "constant cookie 8 [expr.new]  # trailing comment\n"
      "\n");
  ASSERT_TRUE(s) << s.error();
  EXPECT_EQ(s->members.at("std::vector::push_back"), "grow");
  EXPECT_EQ(s->members.at("std::vector::reserve"), "exact");
  EXPECT_EQ(s->constants.at("cookie"), 8);
  EXPECT_EQ(s->members.size(), 2u);
  EXPECT_EQ(s->constants.size(), 1u);
}

// SLV-259: a line of another form is an error that names it.
TEST(HeapSummary, RejectsOtherLines) {
  for (const char* text : {"member std::vector::push_back grows\n", "member push_back grow\n",
                           "constant cookie eight\n", "constant cookie -8\n", "constant cookie 8 expr.new\n",
                           "function std::move none\n", "member std::vector::push_back grow [a] extra\n",
                           "constant cookie 8\nconstant cookie 16\n"}) {
    auto s = parseHeapSummary(text);
    EXPECT_FALSE(s) << text;
  }
  auto s = parseHeapSummary("constant cookie 8\nmember std::vector::push_back sometimes\n");
  ASSERT_FALSE(s);
  EXPECT_EQ(s.error().rfind("line 2: ", 0), 0u) << s.error();
}

// The built-in data parses, with the constants the counters use.
TEST(HeapSummary, BuiltinDataParses) {
  auto s = parseHeapSummary(pork::builtinHeapSummaryText());
  ASSERT_TRUE(s) << s.error();
  EXPECT_EQ(s->constants.at("cookie"), 8);
  EXPECT_EQ(s->constants.at("small_string"), 15);
}
