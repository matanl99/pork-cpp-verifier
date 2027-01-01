#include "Intrinsics.hpp"

#include <clang/AST/ASTContext.h>
#include <clang/AST/Decl.h>
#include <clang/Frontend/ASTUnit.h>
#include <clang/Tooling/Tooling.h>
#include <gtest/gtest.h>

#include <cstdint>
#include <map>
#include <sstream>
#include <string>

namespace pork {
namespace {

// STN-273: every line of summaries/intrinsic-memory.txt names a function of
// clang's x86 headers whose pointer argument is a pointer (to const for a
// load), a load returning a vector of at least its bytes and a store
// returning void; an aligned form and its unaligned one are functions too.
TEST(IntrinsicMemory, ListMatchesTheHeaders) {
  auto ast = clang::tooling::buildASTFromCodeWithArgs(
      "#include <immintrin.h>\n", {"-std=c++23", "-mavx512f", "-mavx2", "-msse4.2", "-resource-dir", PORK_CLANG_RESOURCE_DIR},
      "input.cpp");
  ASSERT_TRUE(ast);
  ASSERT_FALSE(ast->getDiagnostics().hasErrorOccurred());
  std::map<std::string, const clang::FunctionDecl*> functions;
  for (const clang::Decl* d : ast->getASTContext().getTranslationUnitDecl()->decls()) {
    if (const auto* fd = llvm::dyn_cast<clang::FunctionDecl>(d); fd != nullptr && fd->getIdentifier() != nullptr)
      functions.emplace(fd->getName().str(), fd);
    if (const auto* ls = llvm::dyn_cast<clang::LinkageSpecDecl>(d))
      for (const clang::Decl* inner : ls->decls())
        if (const auto* fd = llvm::dyn_cast<clang::FunctionDecl>(inner); fd != nullptr && fd->getIdentifier() != nullptr)
          functions.emplace(fd->getName().str(), fd);
  }
  const clang::ASTContext& ctx = ast->getASTContext();
  std::istringstream lines{std::string(intrinsicMemoryText())};
  unsigned loads = 0, stores = 0, aligned = 0;
  for (std::string line; std::getline(lines, line);) {
    if (line.empty() || line.starts_with('#')) continue;
    std::istringstream words(line);
    std::string kind, a, b, c, name;
    words >> kind >> a >> b;
    if (kind == "aligned") {
      EXPECT_TRUE(functions.contains(a)) << a;
      if (b != "-") {
        EXPECT_TRUE(functions.contains(b)) << b;
        EXPECT_TRUE(memoryIntrinsic(b)) << b << " is the unaligned form of " << a << " but not listed";
      }
      EXPECT_TRUE(alignedIntrinsic(a)) << a;
      ++aligned;
      continue;
    }
    words >> c >> name;
    ASSERT_TRUE(kind == "load" || kind == "store") << line;
    auto m = memoryIntrinsic(name);
    ASSERT_TRUE(m) << line << " does not parse";
    auto it = functions.find(name);
    ASSERT_NE(it, functions.end()) << name;
    const clang::FunctionDecl& fd = *it->second;
    ASSERT_LT(m->pointer, fd.getNumParams()) << name;
    clang::QualType p = fd.getParamDecl(m->pointer)->getType();
    EXPECT_TRUE(p->isPointerType()) << name;
    if (m->store) {
      EXPECT_TRUE(fd.getReturnType()->isVoidType()) << name;
      ++stores;
    } else {
      EXPECT_TRUE(p->isPointerType() && p->getPointeeType().isConstQualified()) << name;
      EXPECT_TRUE(fd.getReturnType()->isVectorType()) << name;
      EXPECT_GE(static_cast<std::uint64_t>(ctx.getTypeSizeInChars(fd.getReturnType()).getQuantity()), m->bytes) << name;
      ++loads;
    }
  }
  EXPECT_GT(loads, 20U);
  EXPECT_GT(stores, 15U);
  EXPECT_GT(aligned, 20U);
}

}  // namespace
}  // namespace pork
