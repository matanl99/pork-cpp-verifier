#include "LibraryOrigin.hpp"

#include <clang/Frontend/ASTUnit.h>
#include <clang/Tooling/Tooling.h>
#include <gtest/gtest.h>

#include <map>
#include <string>

namespace pork::library {
namespace {

TEST(LibraryOrigin, NamespaceDeclarationAndDefinitionAreIndependent) {
  using namespace clang;
  constexpr auto header = R"(
    #pragma clang system_header
    extern "C++" {
      namespace std {
        template<class T> struct hash;
        template<class T> struct less { bool operator()(T, T) const; };
        void ordinary();
      }
    }
    namespace __gnu_cxx { void extension(); }
    void platform();
    struct System { System(); };
  )";
  constexpr auto source = R"(
    #include "origin.h"
    struct Key {};
    template<> struct std::hash<Key> { int operator()(Key) const { return 1; } };
    template<> bool std::less<Key>::operator()(Key, Key) const { return false; }
    void local() {}
  )";
  // The AST keeps pointers into the mapped content, so it must outlive the
  // AST (the buffers are not copied).
  const tooling::FileContentMappings files{{"origin.h", header}};
  auto ast = tooling::buildASTFromCodeWithArgs(source, {"-std=c++23"}, "input.cpp", "clang-tool",
      std::make_shared<PCHContainerOperations>(), tooling::getClangStripDependencyFileAdjuster(), files);
  ASSERT_TRUE(ast);
  ASSERT_FALSE(ast->getDiagnostics().hasErrorOccurred());
  unsigned checked = 0;
  auto check = [&](const FunctionDecl& f, bool loan, bool flow, bool tables, bool body) {
    SCOPED_TRACE(f.getQualifiedNameAsString());
    EXPECT_EQ(usesLibraryLoanRules(f), loan);
    EXPECT_EQ(flowLibraryCall(f), flow);
    EXPECT_EQ(usesThrowTables(f), tables);
    EXPECT_EQ(programDefinition(f) != nullptr, body);
    ++checked;
  };
  for (const auto* d : ast->getASTContext().getTranslationUnitDecl()->decls()) {
    if (const auto* linkage = dyn_cast<LinkageSpecDecl>(d)) {
      for (const auto* sub : linkage->decls())
        if (const auto* ns = dyn_cast<NamespaceDecl>(sub))
          for (const auto* member : ns->decls())
            if (const auto* f = dyn_cast<FunctionDecl>(member))
              check(*f, true, true, true, false);
    } else if (const auto* ns = dyn_cast<NamespaceDecl>(d)) {
      for (const auto* member : ns->decls())
        if (const auto* f = dyn_cast<FunctionDecl>(member)) {
          EXPECT_TRUE(loanNamespace(*f));
          check(*f, true, false, true, false);
        }
    } else if (const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(d)) {
      for (const auto* m : spec->methods())
        if (m->isOverloadedOperator()) check(*m, true, true, false, true);
    } else if (const auto* m = dyn_cast<CXXMethodDecl>(d)) {
      check(*m, true, true, true, true);
    } else if (const auto* f = dyn_cast<FunctionDecl>(d)) {
      EXPECT_FALSE(loanNamespace(*f));
      if (f->getName() == "platform") check(*f, true, false, true, false);
      if (f->getName() == "local") check(*f, false, false, false, true);
    } else if (const auto* rd = dyn_cast<CXXRecordDecl>(d)) {
      for (const auto* ctor : rd->ctors())
        EXPECT_EQ(checkConstructorThrows(*ctor), rd->getName() == "System");
    }
  }
  EXPECT_EQ(checked, 6u);
}

// One classifier: each declaration's origin, with what decided it. A
// program's specialization of a std template is in namespace std and
// still the project's.
TEST(LibraryOrigin, EachDeclarationHasOneOrigin) {
  using namespace clang;
  constexpr auto header = R"(
    #pragma clang system_header
    namespace std { template<class T> struct hash; void ordinary(); }
    namespace __gnu_cxx { void extension(); }
    namespace other { void outside(); }
    void platform();
  )";
  constexpr auto source = R"(
    #include "origin.h"
    struct Key {};
    template<> struct std::hash<Key> { int operator()(Key) const { return 1; } };
    void local() {}
  )";
  // The AST keeps pointers into the mapped content, so it must outlive the
  // AST (the buffers are not copied).
  const tooling::FileContentMappings files{{"origin.h", header}};
  auto ast = tooling::buildASTFromCodeWithArgs(source, {"-std=c++23"}, "input.cpp", "clang-tool",
      std::make_shared<PCHContainerOperations>(), tooling::getClangStripDependencyFileAdjuster(), files);
  ASSERT_TRUE(ast);
  ASSERT_FALSE(ast->getDiagnostics().hasErrorOccurred());
  std::map<std::string, Origin> seen;
  auto record = [&](const NamedDecl& d) {
    const OriginOf o = origin(d);
    EXPECT_NE(std::string(o.reason), "");
    EXPECT_EQ(projectDeclaration(d), o.origin == Origin::project || o.origin == Origin::projectSpecialization)
        << d.getQualifiedNameAsString();
    seen[d.getQualifiedNameAsString()] = o.origin;
  };
  for (const auto* d : ast->getASTContext().getTranslationUnitDecl()->decls()) {
    if (const auto* ns = dyn_cast<NamespaceDecl>(d)) {
      for (const auto* member : ns->decls())
        if (const auto* f = dyn_cast<FunctionDecl>(member)) record(*f);
    } else if (const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(d)) {
      record(*spec);
    } else if (const auto* nd = dyn_cast<NamedDecl>(d); nd != nullptr && !isa<NamespaceDecl>(d)) {
      record(*nd);
    }
  }
  EXPECT_EQ(seen.at("std::ordinary"), Origin::std);
  EXPECT_EQ(seen.at("__gnu_cxx::extension"), Origin::std);
  EXPECT_EQ(seen.at("other::outside"), Origin::outside);
  EXPECT_EQ(seen.at("platform"), Origin::libc);
  EXPECT_EQ(seen.at("Key"), Origin::project);
  EXPECT_EQ(seen.at("local"), Origin::project);
  EXPECT_EQ(seen.at("std::hash"), Origin::projectSpecialization);
}

}  // namespace
}  // namespace pork::library
