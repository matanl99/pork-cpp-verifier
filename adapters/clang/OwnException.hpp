#pragma once

// STN-83, STN-175: an exception class of the program's own. It derives,
// publicly and singly, step by step, from std::exception or a <stdexcept>
// type, and is not abstract. Its fields are judged by the caller (value types
// for Stone, no loans for the loan model); its constructor, destructor and
// what() are calls of the thrower.

#include <clang/AST/ASTContext.h>
#include <clang/AST/DeclCXX.h>
#include <clang/Basic/SourceManager.h>

#include <set>
#include <string>

namespace pork {

// The <stdexcept> types, std::exception and std::bad_alloc, from a system header.
inline bool stdExceptionType(const clang::CXXRecordDecl& rd) {
  static const std::set<std::string> names = {
      "std::exception",    "std::bad_alloc",     "std::logic_error",      "std::domain_error",
      "std::invalid_argument", "std::length_error", "std::out_of_range", "std::runtime_error",
      "std::range_error",  "std::overflow_error", "std::underflow_error"};
  return rd.getASTContext().getSourceManager().isInSystemHeader(rd.getLocation()) &&
         names.contains(rd.getQualifiedNameAsString());
}

inline bool ownException(const clang::CXXRecordDecl* rd) {
  for (int depth = 0; rd != nullptr && depth < 32; ++depth) {
    if (!rd->hasDefinition()) return false;
    rd = rd->getDefinition();
    if (rd->getASTContext().getSourceManager().isInSystemHeader(rd->getLocation())) return false;
    if (rd->isAbstract() || rd->isUnion() || rd->getNumBases() != 1 || rd->getNumVBases() != 0) return false;
    const clang::CXXBaseSpecifier& b = *rd->bases_begin();
    if (b.isVirtual() || b.getAccessSpecifier() != clang::AS_public) return false;
    const clang::CXXRecordDecl* base = b.getType()->getAsCXXRecordDecl();
    if (base == nullptr) return false;
    if (stdExceptionType(*base)) return true;
    rd = base;
  }
  return false;
}

// The own classes from rd up to (not including) the std base.
template <class F>
void forOwnClasses(const clang::CXXRecordDecl* rd, F f) {
  while (rd != nullptr && rd->hasDefinition() && !stdExceptionType(*rd->getDefinition())) {
    rd = rd->getDefinition();
    f(*rd);
    rd = rd->getNumBases() == 1 ? rd->bases_begin()->getType()->getAsCXXRecordDecl() : nullptr;
  }
}

}  // namespace pork
