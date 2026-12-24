// The C contract files of a Silver run (contracts/std.c and --contracts).
#pragma once
#include <optional>
#include <string>
#include <vector>

namespace pork {

struct ContractClash {
  std::string function;  // the C name
  std::string first, second;  // the two files that define it
};

// SLV-21: the first function that two of the files both define with
// external linkage. Each file is read as a translation unit of its own,
// with its directory and includeDirs searched for what it includes, so a
// static helper of the same name in two files is no clash. A file that
// cannot be read is skipped: the prover reports it.
std::optional<ContractClash> contractDefinedTwice(const std::vector<std::string>& files,
                                                  const std::vector<std::string>& includeDirs);

}  // namespace pork
