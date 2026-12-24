#pragma once

#include <optional>
#include <string>

namespace clang {
class CXXRecordDecl;
class FunctionDecl;
}

namespace pork::flowtypes {

std::optional<std::string> ownershipQuery(const clang::FunctionDecl&);
bool stdIterator(const clang::CXXRecordDecl*);
bool iteratorOperator(const clang::FunctionDecl&);

}  // namespace pork::flowtypes
