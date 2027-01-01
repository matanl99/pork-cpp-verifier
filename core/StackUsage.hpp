#pragma once

#include "Assumptions.hpp"

#include <compare>
#include <cstdint>
#include <map>
#include <set>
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

// SLV-251: calls before inlining in every function the analysed units
// define, including lambdas' call operators, the library's inline
// functions and template instances, and the implicit special members the
// compiler defined. Keyed by usr, merged over units.
struct StackCall {
  std::string usr;        // the callee; empty for an indirect or virtual call
  std::string file;       // where the call is, as clang writes it
  unsigned line = 0;
  unsigned column = 0;
  // SLV-257: a call whose stack is unknown for a reason of its own (std::async
  // or a future's get() or wait(): a deferred task may run there); usr empty.
  std::string unknown{};
  // SLV-257: on the calling thread, the library's part of a std::async with
  // the policy std::launch::async, or of the get(), wait() or destruction
  // of its future: the `async-caller` line of the summary data; usr empty.
  bool asyncCaller = false;
  // SLV-251: a throw expression: the inserted runtime up to the unwinder,
  // then the unwinder (`unwind`); usr empty.
  bool throwSite = false;
  auto operator<=>(const StackCall&) const = default;
};
// SLV-257: a place that starts a thread: the entry G (usr of the function
// or of the lambda's call operator; empty when not known) and where.
struct StackThread {
  std::string entry;
  std::string file;
  unsigned line = 0;
  unsigned column = 0;
  bool async = false;  // std::async(std::launch::async, ...): the `async` line, not `thread`
  auto operator<=>(const StackThread&) const = default;
};
struct StackNode {
  std::string name;                    // qualified, for messages
  std::vector<std::string> linkNames;  // as FunctionFacts::linkNames
  bool defined = false;                // some unit has its body
  std::vector<StackCall> calls;        // in source order; only when defined
  std::vector<StackThread> threads{};  // SLV-257, in source order; only when defined
  bool standardLibrary = false;        // origin of the definition, even for a name in std
};
using StackGraph = std::map<std::string, StackNode>;

// Adds one unit's graph: a body from any unit makes the node defined (the
// same inline body in two units has the same calls); a declaration alone
// adds a node that is not defined.
void mergeStackGraph(StackGraph& into, StackGraph&& unit);

// SLV-251: the stack summary data: `stack <name> <bytes>` for a function
// without a definition (by a linker name, or the plain name of a C
// function, in `sizes`; or by the qualified name Pork prints, which may
// have spaces, for every overload, in `names`), `inserted <bytes>` for the
// routines the compiler inserts. A
// # starts a comment to the end of the line; a line with only spaces or a
// comment is skipped. SLV-257: `thread <bytes>` for the thread start
// routine; `async <bytes>` for an async task's start on its thread and
// `async-caller <bytes>` for the library's part of it on the caller's.
struct StackSummary {
  std::map<std::string, std::uint64_t, std::less<>> sizes;
  std::map<std::string, std::uint64_t, std::less<>> names{};
  // `<file>:<line>` of the line that gave each name (in sizes or names).
  std::map<std::string, std::string, std::less<>> origins{};
  std::optional<std::uint64_t> inserted;
  std::optional<std::uint64_t> thread{};
  std::optional<std::uint64_t> async{};
  std::optional<std::uint64_t> asyncCaller{};
  // SLV-251: names whose line was computed without the fatal-error path
  // (`stack-nonfatal`), or without operator new's call of the new handler
  // (`stack-nohandler`); both for `stack-nonfatal-nohandler`.
  std::set<std::string, std::less<>> nonfatal{};
  std::set<std::string, std::less<>> nohandler{};
  bool insertedNonfatal = false;
  // SLV-251: `depth <routine> <n>`: the call cycles through routine are at
  // most n deep; names whose line relies on such lines (`-depth`).
  std::map<std::string, std::uint64_t, std::less<>> depths{};
  std::set<std::string, std::less<>> depthBound{};
  bool insertedDepth = false;
  // SLV-251: lines whose walk called through glibc's allocator hooks in
  // the loader (__rtld_malloc, __rtld_calloc, __rtld_realloc,
  // __rtld_free), bounded by the values rtld itself stores there
  // (`-rtldmalloc`).
  std::set<std::string, std::less<>> rtldMalloc{};
  bool insertedRtldMalloc = false;
  // SLV-251: lines whose walk called through glibc's __rtld_mutex_lock or
  // __rtld_mutex_unlock, bounded by the values rtld stores there (`-rtldmutex`).
  std::set<std::string, std::less<>> rtldMutex{};
  bool insertedRtldMutex = false;
  // SLV-251: `unwind <bytes>`, the stack the unwinder uses from a throw
  // (_Unwind_RaiseException and the personality routines it calls), and
  // `throws <name>`: a function without a body that may throw, whose
  // stack line counts up to its call of the unwinder.
  std::optional<std::uint64_t> unwind{};
  std::set<std::string, std::less<>> throws{};
};
// SLV-251: the assumption a `-nonfatal` line adds to the verdict.
inline constexpr std::string_view kFatalPathNotTaken = "the fatal-error path is not taken";
// SLV-251: the assumption of a `-rtldmalloc` line.
inline constexpr std::string_view kRtldMalloc = "rtld's allocator hooks hold only what rtld stores into them by name: its minimal allocator or libc's malloc, calloc, realloc and free";
inline constexpr std::string_view kRtldMutex =
    "rtld's mutex hooks hold only what rtld stores into them by name: its no-op stub or libc's "
    "pthread_mutex_lock and pthread_mutex_unlock";
// SLV-251: the qualified name whose use in the program makes `-nohandler`
// lines unusable.
inline constexpr std::string_view kSetNewHandler = "std::set_new_handler";
// SLV-251: the assumption of a `depth <routine> <n>` line.
std::string callCycleAssumption(std::string_view routine, std::uint64_t depth);
std::optional<StackUsageError> addStackSummary(StackSummary& summary, std::string_view text, const std::string& file);
// SLV-251: the `<file>:<line>: ...` notice for each `stack` line of file
// whose name no function without a body in graph has (as a linker name or
// its qualified name): the line is harmless and unused.
std::vector<std::string> unusedStackSummaryLines(const StackGraph& graph, const StackSummary& summary,
                                                 std::string_view file);
// summaries/stack.txt, built into the binary.
std::string_view builtinStackSummaryText();

// R and Z of SLV-251 (x86-64 System V).
struct StackTarget {
  std::uint64_t returnAddress = 8;
  std::uint64_t redZone = 128;
};

// SLV-253: a bound in bytes, or why there is none; the assumptions it rests
// on (without `assuming `).
// SLV-257: the bound of one place that starts a thread, at file:line.
struct ThreadStack {
  std::string location;
  std::optional<std::uint64_t> bytes;
  std::string unknown;
  std::string function{};  // the function whose body has the place, when not the root's
  bool operator==(const ThreadStack&) const = default;
};
// `<file>:<line>`, and ` (in F)` for a place in another function.
inline std::string threadPlace(const ThreadStack& t) {
  return t.function.empty() ? t.location : t.location + " (in " + t.function + ")";
}
struct StackBound {
  std::optional<std::uint64_t> bytes;
  std::string unknown;
  Assumptions assumptions;
  // SLV-257: the places that start a thread when the root runs, its own
  // first; their assumptions are in `assumptions`.
  std::vector<ThreadStack> threads{};
  bool operator==(const StackBound&) const = default;
};

// SLV-251, SLV-252: the bound of each root (usr). rounds: the proved rounds
// of each Silver function (Verdict::proofRounds); absent or 0 is no proved
// depth. dir names the frames in the assumption about missing ones.
std::map<std::string, StackBound> stackBounds(const StackGraph& graph, const StackFrames& frames,
                                              const std::map<std::string, unsigned>& rounds,
                                              const StackSummary& summary, StackTarget target,
                                              const std::vector<std::string>& roots, const std::string& dir);

}  // namespace pork
