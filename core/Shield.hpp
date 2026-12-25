// Coverage is relative to an independently established delivery inventory.
#pragma once

#include "Facts.hpp"
#include "Levels.hpp"
#include <optional>
#include <compare>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace pork::shield {

struct Function {
  std::string object;
  std::string build;
  std::string usr;
  auto operator<=>(const Function&) const = default;
};

// runtime: pork's own C library functions (app/shield_runtime.c), proved by
// the builder for every length against the C standard's meaning, not
// analysed as product code.
enum class Role { unknown, product, specification, external, runtime };
struct Item {
  Function function;
  Role role = Role::unknown;
};

struct Inventory {
  std::string artifact;
  bool complete = false;
  std::vector<Item> items;
};

struct Gap {
  Function function;
  std::string reason;
  auto operator<=>(const Gap&) const = default;
};

struct Coverage {
  std::string artifact;
  std::set<Function> product;
  std::set<Function> specification;
  std::set<Function> external;
  std::set<Function> runtime;
  std::set<Gap> gaps;
  bool complete() const { return !artifact.empty() && !product.empty() && gaps.empty(); }
};

// Extra observations never expand the delivery or fill another object's gap.
Coverage checkCoverage(const Inventory& inventory, const std::vector<Function>& analyzed);

// The levels a product can have (a subset of LevelName, ordered: the
// product's is the lowest of its functions').
enum class Level { stone, bronze, silver, gold, diamond };

constexpr LevelName levelName(Level level) {
  switch (level) {
    case Level::stone: return LevelName::stone;
    case Level::bronze: return LevelName::bronze;
    case Level::silver: return LevelName::silver;
    case Level::gold: return LevelName::gold;
    case Level::diamond: return LevelName::diamond;
  }
  return LevelName::notStone;
}

// SHD-15: references is what the function's code refers to outside the
// product (its library calls, by linker name), analysedCalls what the
// analysis saw it call. Empty references: a product without a library.
// unlisted is the code of the project outside the inventory that the
// function's code reaches, also through std code (an inline function, a
// template instance of the project): class 6.
struct Evidence {
  Function function;
  Verdict verdict;
  std::vector<std::string> preconditions;
  std::vector<std::string> references{};
  std::set<std::string> analysedCalls{};
  std::vector<std::string> unlisted{};
};

// SHD-15, class 4: what the compiler emits for the language itself, which
// no source names: operator new and delete, the exception runtime, the
// copies and zeroing of objects (memcpy, memmove, memset) and libgcc's
// 128-bit integer division. Any other call the analysis did not see is
// not covered.
bool languageSupport(const std::string& symbol);

// SHD-6: a product function marked PORK_TRUSTED is part of the product
// without a level: whoever delivers the product vouches for it. It neither
// raises nor lowers the level and is listed in `trusted`; a product whose
// functions are all trusted has no level (nothing in it was checked).
struct Assessment {
  Coverage coverage;
  std::optional<Level> level;
  std::map<Function, Evidence> evidence;
  std::set<Function> limiting;
  std::set<Function> unverified;
  std::set<Function> trusted;
  // SHD-15: per function the library references that are not covered: the
  // analysis did not see the call. Such a function gives no level.
  std::map<Function, std::vector<std::string>> uncovered;
  // SHD-15, class 6: per function the project code outside the inventory
  // it reaches. Such a function gives no level, also when it is trusted:
  // that code is part of the product and nobody looked at it.
  std::map<Function, std::vector<std::string>> unlisted;
};

std::optional<Level> levelOf(const Verdict& verdict);
Assessment assess(const Inventory& inventory, const std::vector<Evidence>& results);

}  // namespace pork::shield
