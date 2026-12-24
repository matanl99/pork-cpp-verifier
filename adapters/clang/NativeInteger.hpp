#pragma once

#include <expected>
#include <set>
#include <string>
#include <vector>

namespace clang {
class FunctionDecl;
}

namespace pork {

// A plan describes obligations, never their outcome. Only the closed
// fragment in NativeInteger.cpp can create a plan for standalone Silver.
struct NativeMarker {
  std::string label;
  unsigned line;
  std::string condition;
};
struct NativeQuery {
  std::string program;
  std::vector<NativeMarker> markers;
};
struct NativeIntegerPlan {
  std::string identity;
  // What the plan depends on besides the programs, for a proof cache.
  std::string domain;                     // the fragment and its version
  std::string generator;                  // version of the program text below
  std::string target;                     // triple
  std::vector<std::string> buildChoices;  // language mode, overflow semantics
  unsigned arity;
  NativeQuery safety;
  NativeQuery reach;
};
using NativeDecision = std::expected<NativeIntegerPlan, std::string>;

NativeDecision nativeInteger(const clang::FunctionDecl&, const std::set<unsigned>& macroOffsets);

}  // namespace pork
