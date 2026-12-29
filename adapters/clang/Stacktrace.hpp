#pragma once

#include "LibraryOrigin.hpp"

#include <clang/AST/DeclTemplate.h>

namespace pork::library {

// [stacktrace.basic] Only the standard specialization with the stateless
// allocator of stacktrace_entry. A custom allocator could retain a loan.
inline const clang::CXXRecordDecl* stacktraceEntry(const clang::CXXRecordDecl* rd) {
  using namespace clang;
  auto element = [](const CXXRecordDecl* type, const char* name) -> const CXXRecordDecl* {
    const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(type);
    if (!spec || !systemDeclaration(*spec) || spec->getSpecializedTemplate()->getQualifiedNameAsString() != name)
      return nullptr;
    const auto args = spec->getTemplateArgs().asArray();
    if (args.size() != 1 || args[0].getKind() != TemplateArgument::Type ||
        args[0].getAsType().getCanonicalType().hasQualifiers())
      return nullptr;
    return args[0].getAsType()->getAsCXXRecordDecl();
  };
  const auto* entry = element(element(rd, "std::basic_stacktrace"), "std::allocator");
  return entry && systemDeclaration(*entry) && entry->getQualifiedNameAsString() == "std::stacktrace_entry"
             ? entry
             : nullptr;
}

inline bool stacktraceCapture(const clang::CallExpr& call) {
  using namespace clang;
  const auto* md = dyn_cast_or_null<CXXMethodDecl>(call.getDirectCallee());
  return md && md->isStatic() && md->getIdentifier() && md->getName() == "current" &&
         systemDeclaration(*md) && isa<DeclRefExpr>(call.getCallee()->IgnoreParenImpCasts()) &&
         call.getNumArgs() == 1 && isa<CXXDefaultArgExpr>(call.getArg(0)) && stacktraceEntry(md->getParent());
}

}  // namespace pork::library
