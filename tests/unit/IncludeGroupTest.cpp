// STN-131: a compiler group whose branches only include headers that the
// file includes again right after it.
#include "../../adapters/clang/IncludeGroup.hpp"  // plain text, no clang
#include <gtest/gtest.h>

namespace ig = pork::include_group;

TEST(IncludeGroup, RepeatedRightAfter) {
  auto b = ig::repeated("#ifndef _MSC_VER\n#include <string>  // note\n#endif", "// again\n\n#include <string>\nint x;");
  ASSERT_TRUE(b.has_value());
  EXPECT_EQ(*b, (std::vector<std::vector<std::string>>{{"<string>"}}));
  // Branches whose lists are prefixes of the includes after the group.
  b = ig::repeated("#if __GNUC__\n#include <a>\n#include \"b.hpp\"\n#elif _MSC_VER\n#include <a>\n#else\n#endif",
                   "#include <a>\n#include \"b.hpp\"\n#include <c>");
  ASSERT_TRUE(b.has_value());
  EXPECT_EQ(b->size(), 3u);
}

TEST(IncludeGroup, AnythingElseIsNot) {
  // Not repeated, or something before the repeat.
  EXPECT_FALSE(ig::repeated("#ifndef _MSC_VER\n#include <string>\n#endif", "int x;\n#include <string>"));
  EXPECT_FALSE(ig::repeated("#ifndef _MSC_VER\n#include <string>\n#endif", ""));
  // Another order, or another header in a branch.
  EXPECT_FALSE(ig::repeated("#ifdef __clang__\n#include <a>\n#include <b>\n#endif", "#include <b>\n#include <a>"));
  EXPECT_FALSE(ig::repeated("#ifdef __clang__\n#include <a>\n#else\n#include <b>\n#endif", "#include <a>"));
  // Other lines in the group: code, other directives, nested groups.
  EXPECT_FALSE(ig::repeated("#ifdef __clang__\n#include <a>\nint y;\n#endif", "#include <a>"));
  EXPECT_FALSE(ig::repeated("#ifdef __clang__\n#define A 1\n#include <a>\n#endif", "#include <a>"));
  EXPECT_FALSE(ig::repeated("#ifdef __clang__\n#if 1\n#include <a>\n#endif\n#endif", "#include <a>"));
  EXPECT_FALSE(ig::repeated("#ifdef __clang__\n#include_next <a>\n#endif", "#include_next <a>"));
  EXPECT_FALSE(ig::repeated("#ifdef __clang__\n#include HEADER\n#endif", "#include HEADER"));
  // A block comment or a continuation is not read.
  EXPECT_FALSE(ig::repeated("#ifdef __clang__\n#include <a> /* x */\n#endif", "#include <a>"));
  // Nothing included.
  EXPECT_FALSE(ig::repeated("#ifdef __clang__\n#endif", "#include <a>"));
}
