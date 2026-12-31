#pragma once

// SLV-43: a throw in a called function that a handler around the call
// catches. The translation ends the path at such a throw ("throw T is
// reachable"); in the caller that is a form Silver does not handle yet, not
// an error.

#include <clang/AST/Decl.h>

#include <map>
#include <string>
#include <tuple>
#include <utility>

namespace pork {

// The throws that fd's calls reach, at any depth, where every call that
// reaches one is inside a try block with a handler that catches its class
// (catch (...), the class or a base of it), and no function on the way out
// has a non-throwing exception specification or is a destructor
// (std::terminate would be called). By where the translation puts
// them (the file as the preprocessor presents it, and the line), with the
// name of the function the throw is in.
struct CaughtThrowSites {
  std::map<std::pair<std::string, unsigned>, std::string> thrown;
  // A modeled throw of a standard-library call (std::vector::at,
  // std::array::at, std::optional::value), by (file, line, the start of
  // the check's message): the call's line and its statement's line.
  std::map<std::tuple<std::string, unsigned, std::string>, std::string> modeled;
};
CaughtThrowSites caughtThrows(const clang::FunctionDecl& fd);

}  // namespace pork
