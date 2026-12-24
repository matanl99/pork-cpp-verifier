#include "ContractFiles.hpp"

#include <clang/AST/ASTContext.h>
#include <clang/AST/Attr.h>
#include <clang/AST/Decl.h>
#include <clang/Basic/Diagnostic.h>
#include <clang/Frontend/ASTUnit.h>
#include <clang/Tooling/Tooling.h>
#include <llvm/ADT/SmallString.h>
#include <llvm/Support/MemoryBuffer.h>
#include <llvm/Support/Path.h>

namespace pork {

std::set<std::string> contractDefinitions(const std::string& file, const std::vector<std::string>& includeDirs) {
  std::set<std::string> names;
  auto text = llvm::MemoryBuffer::getFile(file);
  if (!text) return names;
  for (const bool asProver : {false, true})
  for (const bool unsignedChar : {false, true}) {
    // The model's builtins (__CPROVER_assume) are not declared here, and
    // the errors about them do not stop the definitions from being seen.
    std::vector<std::string> args{"-xc", "-std=gnu17", "-w"};
    if (asProver) {
      args.push_back("-D__CPROVER__");
      args.push_back("-U__clang__");
    }
    // SLV-2: a proof of a unit with plain char unsigned reads the file so
    // (__CHAR_UNSIGNED__, CHAR_MIN).
    if (unsignedChar) args.push_back("-funsigned-char");
    llvm::SmallString<256> dir(file);
    llvm::sys::path::remove_filename(dir);
    if (!dir.empty()) args.push_back(("-I" + dir).str());
    for (const std::string& d : includeDirs) args.push_back("-I" + d);
    clang::IgnoringDiagConsumer ignore;
    auto ast = clang::tooling::buildASTFromCodeWithArgs(
        (*text)->getBuffer(), args, file, "pork", std::make_shared<clang::PCHContainerOperations>(),
        clang::tooling::getClangStripDependencyFileAdjuster(), clang::tooling::FileContentMappings(), &ignore);
    if (!ast) continue;
    for (const clang::Decl* d : ast->getASTContext().getTranslationUnitDecl()->decls()) {
      const auto* f = llvm::dyn_cast<clang::FunctionDecl>(d);
      if (f == nullptr || !f->isThisDeclarationADefinition() || f->getStorageClass() == clang::SC_Static) continue;
      names.insert(f->getNameAsString());
      // The label may sit on another declaration of the function.
      for (const clang::FunctionDecl* r : f->redecls())
        if (const auto* label = r->getAttr<clang::AsmLabelAttr>()) names.insert(label->getLabel().str());
    }
  }
  return names;
}

}  // namespace pork
