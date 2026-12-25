#include "Levels.hpp"

#include <gtest/gtest.h>

#include <set>
#include <string>

using namespace pork;

TEST(Levels, EachWordNamesItsLevel) {
  std::set<std::string_view> words;
  for (const LevelRow& row : kLevels) {
    EXPECT_TRUE(words.insert(row.word).second) << row.word;
    EXPECT_EQ(levelNamed(row.word), row.level);
    EXPECT_EQ(levelWord(row.level), row.word);
  }
  EXPECT_EQ(levelNamed("Silver"), std::nullopt);
  EXPECT_EQ(levelNamed("not stone"), std::nullopt);
  EXPECT_EQ(levelWord(LevelName::notStone), "not-stone");
  EXPECT_EQ(levelTitle(LevelName::silver), "Silver");
}

TEST(Levels, ProofsOrderTheProvedLevels) {
  int last = -1;
  for (LevelName level : {LevelName::stone, LevelName::bronze, LevelName::silver, LevelName::gold, LevelName::diamond}) {
    ASSERT_TRUE(levelRow(level).rank);
    EXPECT_GT(*levelRow(level).rank, last);
    last = *levelRow(level).rank;
  }
  EXPECT_FALSE(levelRow(LevelName::trusted).rank);
  EXPECT_FALSE(levelRow(LevelName::notStone).rank);
}

// A receipt's function line says stone, bronze, silver, gold, diamond,
// trusted or not-stone; its Shield line, like a Shield verdict, stone to
// diamond.
TEST(Levels, WhereAReceiptMaySayALevel) {
  std::set<std::string_view> function, shield;
  for (const LevelRow& row : kLevels) {
    if (row.receiptFunction) function.insert(row.word);
    if (row.shieldLevel) shield.insert(row.word);
  }
  EXPECT_EQ(function,
            (std::set<std::string_view>{"stone", "bronze", "silver", "gold", "diamond", "trusted", "not-stone"}));
  EXPECT_EQ(shield, (std::set<std::string_view>{"stone", "bronze", "silver", "gold", "diamond"}));
  EXPECT_TRUE(atLeast(LevelName::diamond, LevelName::silver));
  EXPECT_FALSE(atLeast(LevelName::bronze, LevelName::silver));
  EXPECT_FALSE(atLeast(LevelName::trusted, LevelName::stone));
}
