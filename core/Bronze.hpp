#pragma once

#include "Facts.hpp"
#include "Flow.hpp"

#include <map>
#include <string>

namespace pork {

// Run after Stone and before Silver. Always check declared PORK_DEPENDS.
// Other consumers (warnings, --flow, receipts) can request summaries even
// when no function declares a requirement.
std::map<std::string, FlowSummary> bronze(
    const FactsMap& facts, std::map<std::string, Verdict>& verdicts,
    const std::map<std::string, FlowSummary>& received, bool needSummaries);

}  // namespace pork
