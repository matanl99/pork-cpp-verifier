#include "FlowBuild.hpp"
#include "Initialization.hpp"

#include <clang/Frontend/ASTUnit.h>
#include <clang/Tooling/Tooling.h>
#include <gtest/gtest.h>

#include <memory>
#include <set>
#include <string>
#include <vector>

namespace pork {
namespace {

using Deps = std::set<std::string>;

class ClangFlow : public testing::Test {
 protected:
  // Keep the AST alive for checks on declarations returned by localInitialization.
  std::unique_ptr<clang::ASTUnit> ast;
  const clang::FunctionDecl* function = nullptr;

  void parse(const std::string& code) {
    ast = clang::tooling::buildASTFromCodeWithArgs("struct P { int x, y; };\n" + code, {"-std=c++23"});
    ASSERT_NE(ast, nullptr);
    ASSERT_FALSE(ast->getDiagnostics().hasErrorOccurred());
    function = nullptr;
    for (const auto* d : ast->getASTContext().getTranslationUnitDecl()->decls())
      if (const auto* f = llvm::dyn_cast<clang::FunctionDecl>(d); f && f->getNameAsString() == "test")
        function = f;
    ASSERT_NE(function, nullptr);
  }

  void checkInit(const std::string& body, bool initialized) {
    ASSERT_NO_FATAL_FAILURE(parse("int test(P p, bool c) { P q; " + body + " return q.x; }"));
    const auto init = localcheck::localInitialization(*function, nullptr);
    ASSERT_TRUE(init.cfg);
    ASSERT_EQ(init.structs.size() + init.why.size(), 1u);
    EXPECT_EQ(init.structs.size(), initialized ? 1u : 0u);
    if (!init.why.empty()) {
      EXPECT_EQ(init.why.begin()->first->getNameAsString(), "q");
      EXPECT_NE(init.why.begin()->second.find("before writing"), std::string::npos);
    }
  }
};

TEST_F(ClangFlow, ReadBeforeAssignment) { checkInit("", false); }
TEST_F(ClangFlow, SelfCopy) { checkInit("q = q;", false); }
TEST_F(ClangFlow, MissingBranch) { checkInit("if (c) q = p;", false); }
TEST_F(ClangFlow, WholeAssignment) { checkInit("q = p;", true); }

TEST_F(ClangFlow, NestedCopy) {
  ASSERT_NO_FATAL_FAILURE(parse(R"(
    struct Box { P left, right; };
    int test(Box b) { Box q = b; return q.right.x; }
  )"));
  const auto graph = buildFlowGraph(*function);
  ASSERT_TRUE(graph.unsupported.empty()) << graph.unsupported;
  std::vector<std::string> paths;
  for (const auto& block : graph.blocks)
    for (const auto& stmt : block.stmts)
      if (stmt.part) {
        EXPECT_EQ(stmt.kind, FlowStmt::Kind::assign);
        ASSERT_EQ(stmt.values.size(), 1u);
        EXPECT_EQ(stmt.values.front().kind, FlowValue::Kind::place);
        paths.push_back(stmt.values.front().place);
      }
  EXPECT_EQ(paths, (std::vector<std::string>{"b.left@Box.x@P", "b.left@Box.y@P", "b.right@Box.x@P", "b.right@Box.y@P"}));
  const auto summary = summarize(graph, {});
  ASSERT_TRUE(summary.known) << summary.why;
  EXPECT_EQ(summary.deps.at("return"), Deps{"b.right@Box.x@P"});
}

TEST_F(ClangFlow, ConditionalCopy) {
  ASSERT_NO_FATAL_FAILURE(parse("int test(P a, P b, bool c) { P q = c ? a : b; return q.x; }"));
  const auto graph = buildFlowGraph(*function);
  ASSERT_TRUE(graph.unsupported.empty()) << graph.unsupported;
  const Deps expected{"a.x@P", "b.x@P", "c"};
  unsigned found = 0;
  for (const auto& block : graph.blocks)
    for (const auto& stmt : block.stmts)
      if (stmt.part && stmt.target.ends_with(".x@P")) {
        ++found;
        Deps actual;
        for (const auto& v : stmt.values) {
          EXPECT_EQ(v.kind, FlowValue::Kind::place);
          actual.insert(v.place);
        }
        EXPECT_EQ(actual, expected);
      }
  EXPECT_EQ(found, 1u);
  const auto summary = summarize(graph, {});
  ASSERT_TRUE(summary.known) << summary.why;
  EXPECT_EQ(summary.deps.at("return"), expected);
  EXPECT_TRUE(checkRequirement(summary, {"return", {"a.x@P", "b.x@P", "c"}}).empty());
  for (const auto& missing : expected) {
    FlowRequirement requirement;
    requirement.output = "return";
    for (const auto& place : expected)
      if (place != missing) requirement.allowed.push_back(place);
    EXPECT_FALSE(checkRequirement(summary, requirement).empty()) << missing;
  }
}

TEST_F(ClangFlow, SureAndConditionalWrites) {
  ASSERT_NO_FATAL_FAILURE(parse("void test(int v, bool c, int& x, int& y) { x = v; if (c) y = v; }"));
  const auto summary = summarize(buildFlowGraph(*function), {});
  ASSERT_TRUE(summary.known) << summary.why;
  EXPECT_TRUE(summary.always.contains("x"));
  EXPECT_FALSE(summary.always.contains("y"));
  EXPECT_EQ(summary.deps.at("x"), Deps{"v"});
  EXPECT_EQ(summary.deps.at("y"), (Deps{"c", "v", "y"}));
}

TEST_F(ClangFlow, NestedLeafLimitDoesNotRestrictFlatRecords) {
  for (int n : {64, 65}) {
    std::string fields;
    for (int i = 0; i < n; ++i) fields += "int f" + std::to_string(i) + ";";
    const auto record = "struct Wide {" + fields + "};";
    for (bool nested : {false, true}) {
      SCOPED_TRACE(testing::Message() << n << " nested=" << nested);
      ASSERT_NO_FATAL_FAILURE(parse(record + (nested
          ? "struct Box { Wide w; }; int test(Box b){ Box q=b; return q.w.f0; }"
          : "int test(Wide b){ Wide q=b; return q.f0; }")));
      const auto graph = buildFlowGraph(*function);
      ASSERT_TRUE(graph.unsupported.empty()) << graph.unsupported;
      int parts = 0;
      for (const auto& block : graph.blocks)
        for (const auto& stmt : block.stmts)
          if (stmt.part) ++parts;
      EXPECT_EQ(parts, nested && n == 65 ? 0 : n);
    }
  }
}

TEST_F(ClangFlow, CopyDepthAndRejectedSubtree) {
  const std::string records = R"(
    struct B { P p; };
    struct C { B b; };
    struct D { C c; };
    struct E { D d; };
    struct Mixed { P p; volatile int v; };
  )";
  auto check = [&](const std::string& code, const std::string& expected) {
    SCOPED_TRACE(code);
    ASSERT_NO_FATAL_FAILURE(parse(records + code));
    const auto summary = summarize(buildFlowGraph(*function), {});
    ASSERT_TRUE(summary.known) << summary.why;
    EXPECT_EQ(summary.deps.at("return"), Deps{expected});
  };
  check("int test(D a){ D q=a; return q.c.b.p.x; }", "a.c@D.b@C.p@B.x@P");
  check("int test(E a){ E q=a; return q.d.c.b.p.x; }", "a");
  check("int test(Mixed a){ Mixed q=a; return q.p.x; }", "a");
}

TEST_F(ClangFlow, OverlapReusesEvaluatedCall) {
  ASSERT_NO_FATAL_FAILURE(parse("int id(int); int test(P p) { p = P{id(p.y), p.x}; return p.x; }"));
  const auto graph = buildFlowGraph(*function);
  ASSERT_TRUE(graph.unsupported.empty()) << graph.unsupported;
  unsigned calls = 0, assignments = 0;
  for (const auto& block : graph.blocks)
    for (const auto& stmt : block.stmts) {
      if (stmt.kind == FlowStmt::Kind::call) ++calls;
      if (stmt.kind == FlowStmt::Kind::assign && stmt.target == "p") {
        ++assignments;
        EXPECT_FALSE(stmt.part);
        ASSERT_EQ(stmt.values.size(), 2u);
        EXPECT_EQ(stmt.values.front().kind, FlowValue::Kind::call);
        EXPECT_EQ(stmt.values.back(), FlowValue::read("p.x@P"));
      }
    }
  EXPECT_EQ(calls, 1u);
  EXPECT_EQ(assignments, 1u);
}

TEST_F(ClangFlow, ArrayLimitCountsExplicitElements) {
  for (int n : {32, 33}) {
    std::string elements = "a";
    for (int i = 1; i < n; ++i) elements += ",b";
    ASSERT_NO_FATAL_FAILURE(parse("int test(int a,int b){int q[1000000]{" + elements + "}; return q[0];}"));
    const auto summary = summarize(buildFlowGraph(*function), {});
    ASSERT_TRUE(summary.known) << summary.why;
    EXPECT_EQ(summary.deps.at("return"), (n == 32 ? Deps{"a"} : Deps{"a", "b"}));
  }
}

}  // namespace
}  // namespace pork
