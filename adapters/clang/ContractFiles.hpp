// The C contract files of a Silver run (contracts/std.c and --contracts).
#pragma once
#include <set>
#include <string>
#include <vector>

namespace pork {

// SLV-21: the names under which a contract file defines functions that
// other files can see, as clang reads the file: once as it stands and once
// with __CPROVER__ defined and __clang__ not, since a prover reads it with
// a preprocessor of its own, each with plain char signed and unsigned
// (SLV-2: the proof of a unit takes it as the unit does). An inline definition counts (a prover uses
// it), a name given by an asm label counts as well as the name in the
// text, and a static function does not. The file is a translation unit of
// its own, with its directory and includeDirs searched for what it
// includes. Empty for a file that cannot be read: the prover reports it.
std::set<std::string> contractDefinitions(const std::string& file, const std::vector<std::string>& includeDirs);

}  // namespace pork
