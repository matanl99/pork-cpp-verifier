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
// Comparison only. These observations are never exported as Stone facts.
struct LockRegion {
  std::string name, failure;
  // A method callable without a lock may also run under its caller's lock.
  std::string failureWhenHeld;
  bool requiresLock = false, acquires = false;
  std::set<std::string> heldCalls, otherCalls;
};
using LockRegions = std::map<std::string, LockRegion>;
const clang::VarDecl* regionGuard(const clang::Stmt*, const clang::FieldDecl&, bool unique);
bool waitsForThread(const clang::Expr&);
struct LoanOptions;
void inspectLocks(const clang::FunctionDecl&, const TrustList&, const LoanOptions&, LockRegions&);
void reportLocks(const LockRegions&, const FactsMap&);
}  // namespace pork
