#pragma once

#include "Facts.hpp"

#include <map>
#include <string>
#include <vector>

namespace pork {

// Complete the parameter requirements across translation units, then
// classify the whole call graph. Capture reasons before later levels run.
std::map<std::string, Verdict> stone(FactsMap& facts, const TrustList& trust,
                                     const std::vector<std::string>& hiddenCode = {},
                                     std::string* reasonsOut = nullptr);

}  // namespace pork
