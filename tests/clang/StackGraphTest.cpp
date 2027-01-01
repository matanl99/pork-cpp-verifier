#include "StackGraph.hpp"

#include <clang/Frontend/ASTUnit.h>
#include <clang/Tooling/Tooling.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

namespace pork {
namespace {

// A lambda's call operator is shown as `operator()`.
std::string shown(const std::string& name) { return name.ends_with("operator()") ? "operator()" : name; }

std::vector<std::string> calls(const StackGraph& g, const StackNode& node) {
  std::vector<std::string> out;
  for (const StackCall& c : node.calls) out.push_back(c.usr.empty() ? "<indirect>" : shown(g.at(c.usr).name));
  return out;
}

// The callees of the node with this name, in source order.
std::vector<std::string> callsOf(const StackGraph& g, const std::string& name) {
  for (const auto& [usr, node] : g)
    if (node.name == name) return calls(g, node);
  return {"<no node " + name + ">"};
}

// SLV-251: a capture's initializer runs in the function that builds the
// closure; the lambda's body is its call operator's.
TEST(StackGraph, CaptureInitializersRunWhereTheLambdaStands) {
  constexpr auto source = R"(
    int seed(int n) { return n + 1; }
    int initialized(int n) {
      auto calc = [x = seed(n)] { return x; };
      return calc();
    }
    int deferred(int n) {
      auto calc = [n] { return seed(n); };
      return calc();
    }
  )";
  auto ast = clang::tooling::buildASTFromCodeWithArgs(source, {"-std=c++23"}, "input.cpp");
  ASSERT_TRUE(ast);
  ASSERT_FALSE(ast->getDiagnostics().hasErrorOccurred());
  StackGraph g = collectStackGraph(ast->getASTContext());
  EXPECT_EQ(callsOf(g, "initialized"), (std::vector<std::string>{"seed", "operator()"}));
  EXPECT_EQ(callsOf(g, "deferred"), (std::vector<std::string>{"operator()"}));
  // Each lambda's operator: one calls nothing, the other seed.
  std::vector<std::vector<std::string>> operators;
  for (const auto& [usr, node] : g)
    if (shown(node.name) == "operator()" && node.defined) operators.push_back(calls(g, node));
  std::ranges::sort(operators);
  EXPECT_EQ(operators, (std::vector<std::vector<std::string>>{{}, {"seed"}}));
}

// SLV-251: pork's contract markers are calls only under PORK_ANALYSIS; the
// build that writes the frames has them, with their arguments, unevaluated.
TEST(StackGraph, ContractMarkersAreNoCalls) {
  std::ifstream in(PORK_INCLUDE_DIR "/pork/annotations.hpp");
  ASSERT_TRUE(in);
  std::stringstream header;
  header << in.rdbuf();
  constexpr auto source = R"(
    #include <pork/annotations.hpp>
    int check(int n) { return n; }
    int f(int n) {
      PORK_PRE(check(n) >= 0);
      PORK_POST(int r, r == check(n));
      return check(n);
    }
  )";
  // The AST refers to the mapped contents: they live as long as it does.
  const clang::tooling::FileContentMappings files{{"/virtual/pork/annotations.hpp", header.str()}};
  auto ast = clang::tooling::buildASTFromCodeWithArgs(
      source, {"-std=c++23", "-DPORK_ANALYSIS", "-I/virtual"}, "/virtual/input.cpp", "clang-tool",
      std::make_shared<clang::PCHContainerOperations>(), clang::tooling::getClangStripDependencyFileAdjuster(), files);
  ASSERT_TRUE(ast);
  ASSERT_FALSE(ast->getDiagnostics().hasErrorOccurred());
  StackGraph g = collectStackGraph(ast->getASTContext());
  EXPECT_EQ(callsOf(g, "f"), (std::vector<std::string>{"check"}));
}

// A clang builtin that is no library function is emitted in place (or as a
// call the compiler inserts); a library builtin such as memcpy is a call.
TEST(StackGraph, BuiltinsThatAreNoLibraryFunctions) {
  constexpr auto source = R"(
    extern "C" void* memcpy(void*, const void*, unsigned long);
    int f(int* p, int* q) {
      memcpy(q, p, sizeof(int));
      return __atomic_load_n(p, __ATOMIC_SEQ_CST) + (__atomic_always_lock_free(sizeof(int), 0) ? 1 : 0);
    }
  )";
  auto ast = clang::tooling::buildASTFromCodeWithArgs(source, {"-std=c++23"}, "input.cpp");
  ASSERT_TRUE(ast);
  ASSERT_FALSE(ast->getDiagnostics().hasErrorOccurred());
  StackGraph g = collectStackGraph(ast->getASTContext());
  EXPECT_EQ(callsOf(g, "f"), (std::vector<std::string>{"memcpy"}));
}

}  // namespace
}  // namespace pork
