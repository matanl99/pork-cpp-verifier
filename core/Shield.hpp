// Coverage is relative to an independently established delivery inventory.
#pragma once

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

enum class Role { unknown, product, specification, external };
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
  std::set<Gap> gaps;
  bool complete() const { return !artifact.empty() && !product.empty() && gaps.empty(); }
};

// Extra observations never expand the delivery or fill another object's gap.
Coverage checkCoverage(const Inventory& inventory, const std::vector<Function>& analyzed);

}  // namespace pork::shield
