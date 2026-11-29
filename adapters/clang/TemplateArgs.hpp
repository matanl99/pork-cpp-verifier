#pragma once

// Typargumenten i en mallspecialisering, med pack uppackade
// (std::variant<A, B> har ett enda argument: packet {A, B}). En loop över
// getTemplateArgs() som bara tittar på TemplateArgument::Type missar annars
// alla typer i ett pack.

#include <clang/AST/DeclTemplate.h>
#include <clang/AST/TemplateBase.h>

#include <vector>

namespace pork {

inline void appendTypeArguments(llvm::ArrayRef<clang::TemplateArgument> args, std::vector<clang::QualType>& out) {
  for (const clang::TemplateArgument& a : args) {
    if (a.getKind() == clang::TemplateArgument::Type) out.push_back(a.getAsType());
    else if (a.getKind() == clang::TemplateArgument::Pack) appendTypeArguments(a.pack_elements(), out);
  }
}

inline std::vector<clang::QualType> typeArguments(const clang::ClassTemplateSpecializationDecl& spec) {
  std::vector<clang::QualType> out;
  appendTypeArguments(spec.getTemplateArgs().asArray(), out);
  return out;
}

}  // namespace pork
