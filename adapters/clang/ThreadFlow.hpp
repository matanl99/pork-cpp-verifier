// Experimental join proofs for local threads and vectors of joining threads.
#pragma once
namespace clang {
class VarDecl;
class DeclRefExpr;
class FunctionDecl;
class CXXForRangeStmt;
}
namespace pork {
const clang::DeclRefExpr* adjacentJoin(const clang::VarDecl&);
const char* threadJoinProblem(const clang::VarDecl&, const clang::FunctionDecl&);
bool immediateThreadJoin(const clang::VarDecl&);
bool extendedJoinLoop(const clang::CXXForRangeStmt&);
}
