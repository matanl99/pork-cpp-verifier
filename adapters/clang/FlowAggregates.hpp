#pragma once

#include "Flow.hpp"
#include <clang/AST/Expr.h>
#include <llvm/ADT/STLFunctionalExtras.h>
#include <optional>

namespace pork::aggregates {

// Expressions borrow the AST. A null expression clears a nested record
// before its fields are written. Array elements have no field.
struct Part {
  std::string target;
  const clang::Expr* expr;
  const clang::FieldDecl* field;
};
using Plan = std::vector<Part>;
std::optional<Plan> planList(const clang::ASTContext&, const std::string&, const clang::Expr*, bool local);
const clang::InitListExpr* splittableList(const clang::Expr*);

using Place = llvm::function_ref<std::optional<std::string>(const clang::Expr*)>;
bool parameterFields(const clang::FunctionDecl&, Place, const std::string&, clang::QualType,
                     const clang::Expr*, std::vector<FlowStmt>&);
std::optional<FlowValues> choiceRead(const clang::FunctionDecl&, Place, const clang::ConditionalOperator&,
                                     const clang::FieldDecl&);

}  // namespace pork::aggregates
