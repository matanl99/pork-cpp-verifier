// SLV-21: the functions a contract file defines, as CBMC reads it.
#pragma once
#include <set>
#include <string>
#include <vector>

namespace pork {

// The names of the functions with a body that are not local to the file,
// from CBMC's symbol table of the file alone, read with the include
// directories of a proof. Empty when cbmc is not installed or does not
// read the file: the proof reports that.
std::set<std::string> cbmcContractDefinitions(const std::string& cbmc, const std::string& file,
                                              const std::vector<std::string>& includeDirs);

}  // namespace pork
