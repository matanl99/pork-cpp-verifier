#pragma once
#include "Facts.hpp"

namespace clang {
class FieldDecl;
class FunctionDecl;
class Expr;
class Stmt;
class VarDecl;
}

namespace pork {
namespace localcheck {
class TypeRules;
class Checker;
}
using GuardMap = std::map<const clang::VarDecl*, const clang::Stmt*>;
GuardMap regionGuards(const clang::FunctionDecl&);
const clang::VarDecl* regionGuard(const clang::Stmt*, const clang::FieldDecl&);
bool waitsForThread(const clang::Expr&);
Reason inspectLocks(const clang::FunctionDecl&, localcheck::TypeRules&, localcheck::Checker&, FunctionFacts*);
}  // namespace pork
