#include "HeapSummary.hpp"

#include <charconv>
#include <set>
#include <sstream>
#include <vector>

namespace pork {

std::expected<HeapSummary, std::string> parseHeapSummary(std::string_view text) {
  static const std::set<std::string> rules{"grow", "exact", "none", "shrink"};
  HeapSummary out;
  std::istringstream in{std::string(text)};
  std::string line;
  for (unsigned number = 1; std::getline(in, line); ++number) {
    if (auto hash = line.find('#'); hash != std::string::npos) line.erase(hash);
    std::istringstream words(line);
    std::vector<std::string> w;
    for (std::string word; words >> word;) w.push_back(word);
    if (w.empty()) continue;
    auto error = [&](const std::string& what) {
      return std::unexpected("line " + std::to_string(number) + ": " + what);
    };
    const bool section = w.size() == 4 && w[3].size() > 2 && w[3].front() == '[' && w[3].back() == ']';
    if (w.size() != 3 && !section) return error("expected `member C::m <rule> [section]` or `constant <name> <value> [section]`");
    if (w[0] == "member") {
      if (w[1].find("::") == std::string::npos) return error("'" + w[1] + "' is not a member C::m");
      if (!rules.contains(w[2])) return error("unknown rule '" + w[2] + "' (grow, exact, none or shrink)");
      if (!out.members.emplace(w[1], w[2]).second) return error("'" + w[1] + "' is given twice");
    } else if (w[0] == "constant") {
      std::int64_t value = 0;
      const char* end = w[2].data() + w[2].size();
      auto [ptr, ec] = std::from_chars(w[2].data(), end, value);
      if (ec != std::errc{} || ptr != end || value < 0) return error("'" + w[2] + "' is not a number of 0 or more");
      if (!out.constants.emplace(w[1], value).second) return error("'" + w[1] + "' is given twice");
    } else {
      return error("unknown kind of line '" + w[0] + "' (member or constant)");
    }
  }
  return out;
}

}  // namespace pork
