#pragma once

#include <optional>
#include <string_view>
#include <vector>

namespace pork {

// The help entries (docs/help/HLP-*.md), built into the binary by CMake:
// `pork --explain HLP-SPAN-1` writes one of them.
struct HelpEntry {
  std::string_view id;    // "HLP-SPAN-1"
  std::string_view text;  // the file as it is
};
const std::vector<HelpEntry>& helpEntries();
std::optional<std::string_view> helpEntry(std::string_view id);

}  // namespace pork
