// Exercise a single root proof before any caller can consume it.
#include "Translator.hpp"

#include <clang/Frontend/ASTUnit.h>
#include <clang/Tooling/Tooling.h>
#include <llvm/Support/JSON.h>
#include <llvm/Support/raw_ostream.h>

#include <fstream>
#include <iterator>

int main(int argc, char** argv) {
  if (argc != 3) return 2;
  std::ifstream source(argv[1]);
  std::string code{std::istreambuf_iterator<char>(source), {}};
  auto ast = clang::tooling::buildASTFromCodeWithArgs(code,
      {"-std=c++23", "-DPORK_ANALYSIS=1", "-I" + std::string(argv[2]), "-resource-dir", PORK_CLANG_RESOURCE_DIR});
  if (!ast || ast->getDiagnostics().hasErrorOccurred()) return 2;
  auto& ctx = ast->getASTContext();
  pork::TranslateOptions options;
  for (const auto* d : ctx.getTranslationUnitDecl()->decls()) {
    const auto* fd = llvm::dyn_cast<clang::FunctionDecl>(d);
    if (!fd || !fd->doesThisDeclarationHaveABody() || !ctx.getSourceManager().isWrittenInMainFile(fd->getLocation()))
      continue;
    auto c = pork::ctranslate::Translator(*fd, options, {}).run();
    if (!c) {
      llvm::errs() << fd->getNameAsString() << ": " << c.error() << "\n";
      return 1;
    }
    if (!c->definition.empty() || !c->contract.empty() || !c->outside.empty()) return 1;
    std::string text = "#include \"pork_contracts.h\"\n";
    for (const auto& decl : c->decls) text += decl.second;
    llvm::outs() << llvm::json::Value(llvm::json::Object{{"name", fd->getNameAsString()},
                                                       {"program", text + c->entry}}) << "\n";
  }
}
