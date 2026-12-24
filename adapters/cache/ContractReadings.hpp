// SLV-21: the readings of the contract files, saved on disk.
#pragma once
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace pork {

// The names a tool's reading of a contract file gives (its definitions),
// saved below <dir>/contracts by a key that holds all the reading depends
// on: the reading (tool, flags), the identity of the tool (path, size, time
// of change) and the text the tool's own preprocessor makes of the file,
// which holds every file it includes, under any condition the tool sees.
// A changed file or tool is a new key, never a stale answer.
class ContractReadings {
 public:
  // readNothing: --no-silver-cache, which saves but reads nothing.
  ContractReadings(std::string dir, bool readNothing) : dir_(std::move(dir)), readNothing_(readNothing) {}

  // The key, or none when a program cannot be found (no saving).
  // `preprocessed`: the line markers (`# 12 "file"`) are left out, since a
  // receipt's contracts are read from a temporary file of a new name each
  // run and the names do not depend on them.
  static std::optional<std::string> key(const std::string& reading, const std::vector<std::string>& programs,
                                        std::string_view preprocessed);
  std::optional<std::set<std::string>> saved(const std::string& key) const;
  void save(const std::string& key, const std::set<std::string>& names) const;

 private:
  std::string path(const std::string& key) const;
  std::string dir_;
  bool readNothing_;
};

}  // namespace pork
