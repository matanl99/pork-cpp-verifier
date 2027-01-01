#pragma once

#include <map>
#include <set>
#include <string>

#include "Facts.hpp"

namespace pork {

// STN-270: for each function of `facts`, "" when it and everything it
// calls allocate nothing, otherwise the first allocation, followed into
// callees in the order the function makes its calls:
// "std::vector::push_back at a.cpp:12 (in fill)". A trusted function
// allocates unless it is marked PORK_NO_ALLOC (STN-272); a call of a
// function without facts (no body in the run) allocates (item 7).
struct AllocAnswer {
  std::string first;
  // STN-272: "no allocation in f" for each trusted function marked
  // PORK_NO_ALLOC that the answer believes (only when `first` is "").
  std::set<std::string> assumed{};
  bool operator==(const AllocAnswer&) const = default;
};
std::map<std::string, AllocAnswer> allocationAnswers(const FactsMap& facts);

}  // namespace pork
