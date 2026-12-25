// Coverage is relative to an independently established delivery inventory.
#pragma once

#include "Facts.hpp"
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

enum class Level { stone, bronze, silver, gold };

struct Evidence {
  Function function;
  Verdict verdict;
  std::vector<std::string> preconditions;
};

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
};

std::optional<Level> levelOf(const Verdict& verdict);
Assessment assess(const Inventory& inventory, const std::vector<Evidence>& results);

}  // namespace pork::shield
