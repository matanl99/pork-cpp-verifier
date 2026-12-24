#pragma once

#include <optional>
#include <string>
#include <set>
#include <vector>

namespace clang {
class CXXMethodDecl;
class Expr;
class FieldDecl;
}

namespace pork {
// Each published exit has a matching extent. A missing exit is unreachable.
struct ArrayOccupancy {
  bool receiver, peer;
  bool operator==(const ArrayOccupancy&) const = default;
};
struct ArrayTransition {
  const clang::CXXMethodDecl* method;
  bool same;
  ArrayOccupancy input;
  std::optional<ArrayOccupancy> normal, exceptional;
};
struct ArrayProof {
  std::vector<ArrayTransition> transitions;
  std::string failure;
  std::set<const clang::Expr*> operations{};
};
ArrayProof proveArrayMethods(const clang::FieldDecl& pointer, const clang::FieldDecl& length);
bool arrayAccessor(const clang::CXXMethodDecl& method, const clang::FieldDecl& pointer,
                   const clang::FieldDecl& length);
}  // namespace pork
