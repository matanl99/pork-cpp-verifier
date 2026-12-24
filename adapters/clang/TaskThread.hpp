#pragma once
// STN-206, STN-249: the thread types of the library that a local may start a
// task with: std::jthread, and std::thread joined by the next statement.
#include <clang/AST/ASTContext.h>
#include <clang/AST/DeclCXX.h>
#include <clang/Basic/SourceManager.h>

namespace pork {

inline bool stdThreadRecord(const clang::CXXRecordDecl* rd, const char* name) {
  return rd != nullptr && rd->getQualifiedNameAsString() == name &&
         rd->getASTContext().getSourceManager().isInSystemHeader(rd->getLocation());
}

// std::thread of the library (STN-249).
inline bool plainThreadRecord(const clang::CXXRecordDecl* rd) { return stdThreadRecord(rd, "std::thread"); }

// std::jthread (STN-206) or std::thread (STN-249).
inline bool taskThreadRecord(const clang::CXXRecordDecl* rd) {
  return stdThreadRecord(rd, "std::jthread") || plainThreadRecord(rd);
}

}  // namespace pork
