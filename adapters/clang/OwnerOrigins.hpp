// STN-186: where the std::unique_ptr<T> of the program get their objects
// (OwnerOrigins.cpp).
#pragma once

#include <clang/AST/ASTContext.h>
#include <clang/AST/Decl.h>
#include <clang/AST/Type.h>

#include <set>
#include <string>
#include <vector>

namespace pork::localcheck {

// Every std::unique_ptr<T> element type inside t (OwnerOrigins.cpp).
void collectOwnerTypes(clang::QualType t, const clang::ASTContext& ctx, std::set<std::string>& out,
                       std::set<const clang::CXXRecordDecl*>& seen, bool intoProgram = true);
std::string ownerTypeName(clang::QualType t, const clang::ASTContext& ctx);
struct OwnedPointee {
  clang::QualType to;   // the owner's element type the pointer may become
  bool direct;   // the argument itself is the pointer (not one inside a pair, tuple, aggregate)
};
std::vector<OwnedPointee> ownedPointees(clang::QualType t, const clang::ASTContext& ctx, const std::set<std::string>& owned);

// Defined in LocalCheck.cpp: std functions that make no owner from a pointer.
bool variantConversion(const clang::FunctionDecl& fd);
bool keptAsPointer(const clang::FunctionDecl& fd, unsigned param);

}  // namespace pork::localcheck
