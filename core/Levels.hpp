#pragma once

#include <array>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

namespace pork {

// The levels a function or a product can have, in one table: the word the
// report, the JSON output, the receipt and Shield print, the name a
// sentence starts with, the order of the proved levels, and where a
// receipt may carry the level. Renaming a level is a change here (and in
// the corpus expectations); the command-line flags (--silver, --gold) and
// the configuration's [silver] section are spellings of their own.
enum class LevelName { stone, bronze, silver, gold, diamond, trusted, notStone };

struct LevelRow {
  LevelName level;
  std::string_view word;   // "silver": the report, JSON, receipt and Shield
  std::string_view title;  // "Silver": the start of a sentence
  // The order of the proved levels (stone 0 < bronze < silver < gold <
  // diamond); none for trusted and not-stone, which no proof orders.
  std::optional<int> rank;
  bool receiptFunction;  // a receipt's function line may say it
  bool shieldLevel;      // a Shield verdict (and a receipt's Shield line) may say it
};

inline constexpr std::array<LevelRow, 7> kLevels{{
    {LevelName::stone, "stone", "Stone", 0, true, true},
    {LevelName::bronze, "bronze", "Bronze", 1, true, true},
    {LevelName::silver, "silver", "Silver", 2, true, true},
    {LevelName::gold, "gold", "Gold", 3, true, true},
    {LevelName::diamond, "diamond", "Diamond", 4, true, true},
    {LevelName::trusted, "trusted", "Trusted", std::nullopt, true, false},
    {LevelName::notStone, "not-stone", "Not Stone", std::nullopt, true, false},
}};

static_assert(
    [] {
      for (std::size_t i = 0; i < kLevels.size(); ++i)
        if (static_cast<std::size_t>(kLevels[i].level) != i) return false;
      return true;
    }(),
    "kLevels is in the order of LevelName");

constexpr const LevelRow& levelRow(LevelName level) { return kLevels[static_cast<std::size_t>(level)]; }
constexpr std::string_view levelWord(LevelName level) { return levelRow(level).word; }
constexpr std::string_view levelTitle(LevelName level) { return levelRow(level).title; }

// The level a word names ("silver"), none for another word.
constexpr std::optional<LevelName> levelNamed(std::string_view word) {
  for (const LevelRow& row : kLevels)
    if (row.word == word) return row.level;
  return std::nullopt;
}

// Whether a proof ordered `level` at `floor` or above (gold is at least
// silver); trusted and not-stone are at no floor.
constexpr bool atLeast(LevelName level, LevelName floor) {
  return levelRow(level).rank && levelRow(floor).rank && *levelRow(level).rank >= *levelRow(floor).rank;
}

// Whether `word` is the word of `level`: a receipt keeps its levels as read.
constexpr bool isLevel(std::string_view word, LevelName level) { return word == levelWord(level); }

// The Shield lines (spec/5_shield.txt): the verdict (`Shield: stone`, or
// `Shield: unavailable` for a delivery without a level) and the reason a
// directory cannot be verified (`Shield unavailable: <reason>`). The
// builder (app/shield_build.py) prints the bare reason; pork adds the
// prefix.
inline constexpr std::string_view kShieldPrefix = "Shield: ";
inline constexpr std::string_view kShieldNoLevel = "unavailable";
inline constexpr std::string_view kShieldUnavailablePrefix = "Shield unavailable: ";

}  // namespace pork
