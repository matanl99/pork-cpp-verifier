#pragma once

#include <clang/AST/DeclCXX.h>
#include <clang/AST/ExprCXX.h>

namespace pork {

// A lambda's call operator that may change what the lambda captured: not
// const. A C++23 `static` call operator is not const either, but it has no
// object: a static lambda captures nothing ([expr.prim.lambda.closure]).
inline bool mutableCallOperator(const clang::CXXMethodDecl& op) { return !op.isConst() && !op.isStatic(); }

// A lambda with state between calls: `mutable`. clang's
// LambdaExpr::isMutable() is "the call operator is not const", which a
// static call operator never is.
inline bool mutableLambda(const clang::LambdaExpr& le) {
  return le.isMutable() && !le.getCallOperator()->isStatic();
}

}  // namespace pork
