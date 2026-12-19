#include "TrustFile.hpp"

#include "ReadFile.hpp"

#include <fstream>
#include <sstream>

namespace pork {

TrustList parseTrustList(std::istream& in) {
  TrustList list;
  std::string line;
  while (std::getline(in, line)) {
    if (auto hash = line.find('#'); hash != std::string::npos) line.erase(hash);
    auto first = line.find_first_not_of(" \t\r");
    if (first == std::string::npos) continue;
    auto last = line.find_last_not_of(" \t\r");
    std::string entry = line.substr(first, last - first + 1);
    if (entry.starts_with("type ")) {
      auto name = entry.find_first_not_of(" \t", 5);
      if (name != std::string::npos) list.types.insert(entry.substr(name));
    } else if (entry.starts_with("view ")) {  // STN-173
      std::istringstream words(entry.substr(5));
      std::string u, v, extra;
      words >> u >> v >> extra;
      if (u.empty() || v.empty() || !extra.empty())
        list.problems.push_back("'" + entry + "': expected 'view U S'");
      else if (v != "std::basic_string_view" && v != "std::span")
        list.problems.push_back("'" + entry + "': S must be std::basic_string_view or std::span");
      else
        list.views[u] = v;
    } else if (entry.starts_with("fields ")) {  // STN-180
      std::istringstream words(entry.substr(7));
      std::string c, extra;
      words >> c >> extra;
      if (c.empty() || !extra.empty())
        list.problems.push_back("'" + entry + "': expected 'fields C'");
      else
        list.fields.insert(c);
    } else if (entry.starts_with("queue ")) {  // STN-207
      std::istringstream words(entry.substr(6));
      std::string c, extra;
      words >> c >> extra;
      if (c.empty() || !extra.empty())
        list.problems.push_back("'" + entry + "': expected 'queue C'");
      else
        list.queues.insert(c);
    } else if (entry.starts_with("arguments ")) {
      auto name = entry.find_first_not_of(" \t", 10);
      if (name != std::string::npos) {
        list.names.insert(entry.substr(name));
        list.argumentsOnly.insert(entry.substr(name));
      }
    } else {
      list.names.insert(entry);
    }
  }
  return list;
}

std::expected<TrustList, std::string> loadTrustList(const std::string& path) {
  auto text = readTextFile(path);
  if (!text) return std::unexpected("cannot read trust file '" + path + "': " + text.error());
  std::istringstream in(*text);
  TrustList list = parseTrustList(in);
  if (!list.problems.empty()) return std::unexpected("trust file '" + path + "': " + list.problems.front());
  return list;
}

void mergeTrustList(TrustList& into, const TrustList& more) {
  into.names.insert(more.names.begin(), more.names.end());
  into.types.insert(more.types.begin(), more.types.end());
  into.userTypes.insert(more.types.begin(), more.types.end());
  into.argumentsOnly.insert(more.argumentsOnly.begin(), more.argumentsOnly.end());
  into.views.insert(more.views.begin(), more.views.end());
  into.fields.insert(more.fields.begin(), more.fields.end());
  into.queues.insert(more.queues.begin(), more.queues.end());
  into.allFields = into.allFields || more.allFields;
}

TrustList builtinStdTrust() {
  std::istringstream in{std::string(builtinStdTrustText())};
  return parseTrustList(in);
}

}  // namespace pork
