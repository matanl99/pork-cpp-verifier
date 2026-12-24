// SLV-21: the functions a contract file defines, as CBMC reads it.
#pragma once
#include <expected>
#include <set>
#include <string>
#include <vector>

namespace pork {

// The names of the functions with a body that are not local to the file,
// from CBMC's symbol table of the file alone, read with the include
// directories of a proof. Empty when cbmc is not installed (no proof
// reads the file with it); an error when cbmc runs but does not read the
// file (its exit, its time limit, output it cannot parse). unsignedChar:
// read with --unsigned-char, as the proof of a unit with plain char
// unsigned (SLV-2).
std::expected<std::set<std::string>, std::string> cbmcContractDefinitions(const std::string& cbmc,
                                                                          const std::string& file,
                                                                          const std::vector<std::string>& includeDirs,
                                                                          bool unsignedChar = false);

// The file as CBMC's preprocessor makes it, with the same include
// directories and plain char: what its reading parses, for a key of
// that reading (ContractReadings). An error when cbmc cannot run.
std::expected<std::string, std::string> cbmcPreprocessed(const std::string& cbmc, const std::string& file,
                                                         const std::vector<std::string>& includeDirs,
                                                         bool unsignedChar);

}  // namespace pork
