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
  bool reset() const { return reset_; }
  bool produces() const { return produces_; }
  bool consumes() const { return consumes_; }
  bool transfers() const { return reset_ || produces_ || consumes_ || owner_ || !callees_.empty(); }
  bool acquire(const clang::Stmt* node) const { return node == acquisition_; }
  const auto& callees() const { return callees_; }
  // STN-244: calls the owner is lent to; each callee shall not throw.
  const auto& lends() const { return lends_; }
  bool checked(const clang::Stmt* node) const { return nodes_.contains(node); }
  std::optional<std::string> failure;
  // The failure breaks the lifetime rules in a form STN-244 covers (a leak,
  // a wrong release), rather than naming a form it does not cover.
  bool lifetime = false;

 private:
  bool reset_ = false;
  bool produces_ = false;
  bool consumes_ = false;
  const clang::Stmt* acquisition_ = nullptr;
  std::set<const clang::FunctionDecl*> callees_, lends_;
  const clang::VarDecl* owner_ = nullptr;
  std::set<const clang::Stmt*> nodes_, deleteOperands_;
};
}  // namespace pork
