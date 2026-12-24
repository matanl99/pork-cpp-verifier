#include "ContractFiles.hpp"

#include <clang/AST/ASTContext.h>
#include <clang/AST/Decl.h>
#include <clang/Basic/Diagnostic.h>
#include <clang/Frontend/ASTUnit.h>
#include <clang/Tooling/Tooling.h>
#include <llvm/ADT/SmallString.h>
#include <llvm/Support/MemoryBuffer.h>
#include <llvm/Support/Path.h>

#include <map>
#include <set>

namespace pork {

std::optional<ContractClash> contractDefinedTwice(const std::vector<std::string>& files,
                                                  const std::vector<std::string>& includeDirs) {
  std::map<std::string, std::string> definedIn;
  for (const std::string& file : files) {
    auto text = llvm::MemoryBuffer::getFile(file);
    if (!text) continue;
    // The model's builtins (__CPROVER_assume) are not declared here, and
    // the errors about them do not stop the definitions from being seen.
    std::vector<std::string> args{"-xc", "-std=gnu17", "-w"};
    llvm::SmallString<256> dir(file);
    llvm::sys::path::remove_filename(dir);
    if (!dir.empty()) args.push_back(("-I" + dir).str());
    for (const std::string& d : includeDirs) args.push_back("-I" + d);
    clang::IgnoringDiagConsumer ignore;
    auto ast = clang::tooling::buildASTFromCodeWithArgs(
        (*text)->getBuffer(), args, file, "pork", std::make_shared<clang::PCHContainerOperations>(),
        clang::tooling::getClangStripDependencyFileAdjuster(), clang::tooling::FileContentMappings(), &ignore);
    if (!ast) continue;
    std::set<std::string> here;
    for (const clang::Decl* d : ast->getASTContext().getTranslationUnitDecl()->decls()) {
      const auto* f = llvm::dyn_cast<clang::FunctionDecl>(d);
      if (f == nullptr || !f->isThisDeclarationADefinition() || !f->isExternallyVisible() || f->isInlined()) continue;
      const std::string name = f->getNameAsString();
      if (!here.insert(name).second) continue;
      auto [known, fresh] = definedIn.try_emplace(name, file);
      if (!fresh && known->second != file) return ContractClash{name, known->second, file};
    }
  }
  return std::nullopt;
}

}  // namespace pork
