#pragma once

#include <compare>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace pork {

// SLV-250: the frame of one emitted function, from the .su files of clang's
// -fstack-usage. A name in several files (an inline function or a template
// instance in several units) has the largest size; any line whose qualifier
// is not `static` makes it unknown, whatever the other lines say.
struct StackFrame {
  std::uint64_t bytes = 0;
  bool known = true;
  auto operator<=>(const StackFrame&) const = default;
};

// By the name in the line: the mangled name, the plain name of a C function.
using StackFrames = std::map<std::string, StackFrame, std::less<>>;

// A line that is not in clang's form: the file, its line (from 1) and why.
struct StackUsageError {
  std::string file;
  unsigned line = 0;
  std::string message;
};

// Adds the lines of one .su file (its text, read whole) to `frames`.
// An empty line is skipped. On the first line of another form, nothing more
// of the file is added and the error names it.
std::optional<StackUsageError> addStackUsage(StackFrames& frames, std::string_view text, const std::string& file);

// SLV-250, SLV-251 (b): the frame of a function with these linker names (a
// constructor or destructor has several). present: the largest size among
// the names found; unknown: one of them is unknown; missing: none found.
enum class FrameState { present, missing, unknown };
struct FunctionFrame {
  FrameState state = FrameState::missing;
  std::uint64_t bytes = 0;
  auto operator<=>(const FunctionFrame&) const = default;
};
FunctionFrame frameOf(const StackFrames& frames, const std::vector<std::string>& linkNames);

// SLV-251: the calls of every function the analysed units define, at the
// level of emitted code: also lambdas' call operators, the library's inline
// functions and template instances, and the implicit special members the
// compiler defined. Keyed by usr, merged over units.
struct StackCall {
  std::string usr;        // the callee; empty for an indirect or virtual call
  std::string file;       // where the call is, as clang writes it
  unsigned line = 0;
  unsigned column = 0;
  auto operator<=>(const StackCall&) const = default;
};
struct StackNode {
  std::string name;                    // qualified, for messages
  std::vector<std::string> linkNames;  // as FunctionFacts::linkNames
  bool defined = false;                // some unit has its body
  std::vector<StackCall> calls;        // in source order; only when defined
};
using StackGraph = std::map<std::string, StackNode>;

// Adds one unit's graph: a body from any unit makes the node defined (the
// same inline body in two units has the same calls); a declaration alone
// adds a node that is not defined.
void mergeStackGraph(StackGraph& into, StackGraph&& unit);

}  // namespace pork
