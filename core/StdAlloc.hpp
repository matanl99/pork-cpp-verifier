#pragma once

#include <map>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace pork {

// STN-271: the library functions known to allocate nothing, as data
// (summaries/std-alloc.txt). Every library function without a line is
// taken to allocate. Names are as Stone's trust names give them:
// "std::vector::size", "std::vector::vector" for a constructor,
// "std::memcpy" or "memcpy" for a C function.
struct StdAllocLine {
  std::string section;
  bool destroys = false;       // the operation destroys elements
  bool scalars = false;        // only when every parameter is scalar
  bool elements = false;       // the element operations are followed
  std::set<std::string> on{};  // only on scalars and these classes
  bool operator==(const StdAllocLine&) const = default;
};

struct StdAllocList {
  std::map<std::string, StdAllocLine> classes;    // "std::basic_string_view"
  std::map<std::string, StdAllocLine> members;    // "std::vector::size", "std::vector::vector(0)"
  std::map<std::string, StdAllocLine> functions;  // "move", "memcpy", "operator==": the name without std::
  std::set<std::string> erased;                   // "std::function"
  std::vector<std::string> problems;              // lines that do not parse

  // The line for a free function (`function`) by its qualified name:
  // "std::f" and "f" both match the line `function f`.
  std::vector<const StdAllocLine*> function(std::string_view qualified) const;
  // The line for a member or constructor `cls::name` with `params`
  // parameters (a constructor: name == the class's own last name). For a
  // move constructor or move assignment (`move`), the line
  // `member C::m(move)` comes first.
  const StdAllocLine* member(const std::string& cls, const std::string& name, unsigned params,
                             bool constructor, bool move = false) const;
};

// The name a line gives in full: "vector" -> "std::vector",
// "__gnu_cxx::__normal_iterator" stays.
std::string stdAllocName(std::string_view name);

StdAllocList parseStdAlloc(std::string_view text);
const StdAllocList& stdAllocList();  // the built-in summaries/std-alloc.txt
std::string_view stdAllocText();     // generated from summaries/std-alloc.txt

}  // namespace pork
