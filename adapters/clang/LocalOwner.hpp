#pragma once

#include <optional>
#include <set>
#include <string>

namespace clang {
class FunctionDecl;
class Stmt;
class VarDecl;
}

namespace pork {
// Keyed by exact AST nodes and owned by the translation unit's LoanContext.
// A missing entry grants no additional permissions.
class OwnershipFacts {
 public:
  OwnershipFacts() = default;
  explicit OwnershipFacts(const clang::FunctionDecl& fd);
  const clang::VarDecl* owner() const { return owner_; }
  bool deleteOperand(const clang::Stmt* node) const { return deleteOperands_.contains(node); }
  bool checked(const clang::Stmt* node) const { return nodes_.contains(node); }
  std::optional<std::string> failure;

 private:
  const clang::VarDecl* owner_ = nullptr;
  std::set<const clang::Stmt*> nodes_, deleteOperands_;
};
}  // namespace pork
