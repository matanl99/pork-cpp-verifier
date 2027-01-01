#pragma once

#include <cstdint>
#include <expected>
#include <map>
#include <string>
#include <string_view>

namespace pork {

// SLV-259: summaries/heap.txt, the library operations --heap counts
// ("std::vector::push_back" -> "grow") and the constants they use
// ("cookie" -> 8).
struct HeapSummary {
  std::map<std::string, std::string> members{};
  std::map<std::string, std::int64_t> constants{};
  bool operator==(const HeapSummary&) const = default;
};

// The data of `text`, or "<line>: <what is wrong>" for its first line of
// another form.
std::expected<HeapSummary, std::string> parseHeapSummary(std::string_view text);
std::string_view builtinHeapSummaryText();  // generated from summaries/heap.txt

}  // namespace pork
