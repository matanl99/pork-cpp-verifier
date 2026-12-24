#pragma once

#include <clang/AST/DeclCXX.h>
#include <llvm/ADT/SmallVector.h>

#include <cstddef>
#include <optional>
#include <vector>

namespace pork {

// Borrowed declarations, valid only within the current AST. Consumers can
// choose flowFieldId for dependency paths or source names for C expressions.
using FieldPath = llvm::SmallVector<const clang::FieldDecl*, 4>;
enum class FieldVisit { reject, leaf, descend };

// Walk ordinary records in declaration order. The caller chooses the supported
// types and limits. A rejected subtree invalidates all previously seen leaves.
template <class Classify>
std::optional<std::vector<FieldPath>> aggregateFields(clang::QualType type, Classify classify) {
  FieldPath path;
  std::vector<FieldPath> leaves;
  auto visit = [&](this auto&& self, clang::QualType t) -> bool {
    switch (classify(t, path.size(), leaves.size())) {
      case FieldVisit::reject: return false;
      case FieldVisit::leaf:
        leaves.push_back(path);
        return true;
      case FieldVisit::descend: break;
    }
    const auto* rd = t->getAsCXXRecordDecl();
    if (!rd || rd->isUnion() || rd->getNumBases() || rd->field_empty()) return false;
    for (const auto* field : rd->fields()) {
      if (field->getName().empty()) return false;
      path.push_back(field);
      if (!self(field->getType())) return false;
      path.pop_back();
    }
    return true;
  };
  if (!visit(type)) return std::nullopt;
  return leaves;
}

}  // namespace pork
