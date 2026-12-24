// Experimental join proofs for local threads and vectors of joining threads.
#pragma once
namespace clang {
class VarDecl;
class FunctionDecl;
class CXXForRangeStmt;
}
namespace pork {
inline bool threadFlow = false;
bool proveThreadJoin(const clang::VarDecl&, const clang::FunctionDecl&);
bool immediateThreadJoin(const clang::VarDecl&);
bool extendedJoinLoop(const clang::CXXForRangeStmt&);
}
