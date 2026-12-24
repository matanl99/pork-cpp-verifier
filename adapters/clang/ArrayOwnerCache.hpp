// Reuse array protocol checks during one traversal of a completed AST.
#pragma once
#include "OwningField.hpp"
#include <unordered_map>

namespace pork {
bool arrayAllowsEmptyTransfer(const clang::FieldDecl&);

class ArrayOwnerCache {
 public:
  explicit ArrayOwnerCache(const clang::ASTContext& ctx) : context_(ctx), previous_(current_) {
    current_ = this;
  }
  ~ArrayOwnerCache() { current_ = previous_; }
  ArrayOwnerCache(const ArrayOwnerCache&) = delete;
  ArrayOwnerCache& operator=(const ArrayOwnerCache&) = delete;

 private:
  friend bool arrayAllowsEmptyTransfer(const clang::FieldDecl&);
  friend const clang::FieldDecl* arrayLength(const clang::FieldDecl&, OwningUses*, std::optional<OwnerProof>*);
  struct Result {
    const clang::FieldDecl* length = nullptr;
    bool allowsEmptyTransfer = false;
    OwningUses uses;
    std::optional<OwnerProof> proof;
  };
  const clang::ASTContext& context_;
  ArrayOwnerCache* previous_;
  std::unordered_map<const clang::FieldDecl*, Result> fields_;
  // Only an optimization. A different worker or AST runs the full check.
  static inline thread_local ArrayOwnerCache* current_ = nullptr;
};
}  // namespace pork
