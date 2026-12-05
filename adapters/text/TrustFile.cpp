#include "TrustFile.hpp"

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
  std::ifstream in(path);
  if (!in) return std::unexpected("cannot read trust file '" + path + "'");
  return parseTrustList(in);
}

void mergeTrustList(TrustList& into, const TrustList& more) {
  into.names.insert(more.names.begin(), more.names.end());
  into.types.insert(more.types.begin(), more.types.end());
  into.argumentsOnly.insert(more.argumentsOnly.begin(), more.argumentsOnly.end());
}

TrustList builtinStdTrust() {
  std::istringstream in{std::string(builtinStdTrustText())};
  return parseTrustList(in);
}

}  // namespace pork
