// Exercise each root obligation independently, with direct call
// contracts. The full planner is responsible for proving dependencies.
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
  std::map<std::string, pork::CFunction> translations;
  for (const auto* d : ctx.getTranslationUnitDecl()->decls()) {
    const auto* fd = llvm::dyn_cast<clang::FunctionDecl>(d);
    if (!fd || !fd->doesThisDeclarationHaveABody() || !ctx.getSourceManager().isWrittenInMainFile(fd->getLocation()))
      continue;
    auto c = pork::ctranslate::Translator(*fd, options, {}).run();
    if (!c) {
      llvm::outs() << llvm::json::Value(llvm::json::Object{{"name", fd->getNameAsString()},
                                                         {"unsupported", c.error()}}) << "\n";
      continue;
    }
    if (!c->exitType.empty() && (!c->definition.empty() || c->contract.empty() || !c->outside.empty())) return 1;
    translations.emplace(fd->getNameAsString(), std::move(*c));
  }
  for (const auto& [name, root] : translations) {
    std::string text = "#include \"pork_contracts.h\"\n";
    for (const auto& decl : root.decls) text += decl.second;
    for (const auto& [other, callee] : translations)
      if (other != name && !callee.exitType.empty()) text += callee.contract;
    llvm::outs() << llvm::json::Value(llvm::json::Object{{"name", name}, {"program", text + root.entry}}) << "\n";
  }
}
