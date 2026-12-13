// STN-194: defined(_MSC_VER) beside defined(_WIN32) in a disjunction.
#include "../../adapters/clang/WindowsCondition.hpp"  // plain text, no clang
#include <gtest/gtest.h>

namespace wc = pork::windows_condition;

TEST(WindowsCondition, DropsMsvcBesideWin32) {
  EXPECT_EQ(wc::platformPart(" defined(_MSC_VER)||defined(_WIN32)"), "defined(_WIN32)");
  EXPECT_EQ(wc::platformPart("defined _WIN32 || defined ( _MSC_VER ) || defined(__CYGWIN__)"),
            "defined _WIN32 || defined(__CYGWIN__)");
  EXPECT_EQ(wc::platformPart("(defined(_MSC_VER) || (defined(_WIN32))) // windows"),
            "(defined(_WIN32))");
  EXPECT_EQ(wc::platformPart("defined(_MSC_VER) /* cl */ || defined(_WIN32)"), "defined(_WIN32)");
}

TEST(WindowsCondition, KeepsOtherConditions) {
  // no _WIN32 term: _MSC_VER decides.
  EXPECT_EQ(wc::platformPart("defined(_MSC_VER) || defined(_WIN64)"), "defined(_MSC_VER) || defined(_WIN64)");
  // a conjunction, a version test, a negation.
  EXPECT_EQ(wc::platformPart("defined(_MSC_VER) && defined(_WIN32)"), "defined(_MSC_VER) && defined(_WIN32)");
  EXPECT_EQ(wc::platformPart("_MSC_VER >= 1900 || defined(_WIN32)"), "_MSC_VER >= 1900 || defined(_WIN32)");
  EXPECT_EQ(wc::platformPart("!defined(_MSC_VER) || defined(_WIN32)"), "!defined(_MSC_VER) || defined(_WIN32)");
  EXPECT_EQ(wc::platformPart("(defined(_MSC_VER) || defined(_WIN32)) && X"),
            "(defined(_MSC_VER) || defined(_WIN32)) && X");
  // other compiler terms stay for the caller to see.
  EXPECT_EQ(wc::platformPart("defined(_MSC_VER) || defined(_WIN32) || defined(__GNUC__)"),
            "defined(_WIN32) || defined(__GNUC__)");
  EXPECT_EQ(wc::platformPart("defined(_MSC_VER) || definedX(_WIN32)"), "defined(_MSC_VER) || definedX(_WIN32)");
  EXPECT_EQ(wc::platformPart("defined(_MSC_VER) /* open || defined(_WIN32)"),
            "defined(_MSC_VER) /* open || defined(_WIN32)");
}
