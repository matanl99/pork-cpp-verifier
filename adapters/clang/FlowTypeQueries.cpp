#include "LibraryOrigin.hpp"
#include "FlowTypeQueries.hpp"
#include "Lookup.hpp"
#include <clang/AST/ASTContext.h>
#include <clang/AST/DeclCXX.h>
#include <clang/Basic/SourceManager.h>

using namespace clang;

namespace pork::flowtypes {

std::optional<std::string> ownershipQuery(const FunctionDecl& f) {
  const auto* md = dyn_cast<CXXMethodDecl>(&f);
  if (md == nullptr || !library::inStdNamespace(*md->getParent()) || md->getIdentifier() == nullptr ||
      md->getParent()->getIdentifier() == nullptr)
    return std::nullopt;
  llvm::StringRef cls = md->getParent()->getName();
  cls.consume_front("__");
  if (cls != "shared_ptr" && cls != "weak_ptr") return std::nullopt;
  llvm::StringRef n = md->getName();
  if (n != "use_count" && n != "expired" && n != "lock" && n != "unique") return std::nullopt;
  return "std::" + cls.str() + "::" + n.str();
}

// An iterator class of the standard library (a class with
// iterator_category declared in a system header: std::reverse_iterator,
// libstdc++'s __gnu_cxx::__normal_iterator).
bool stdIterator(const CXXRecordDecl* rd) {
  if (rd == nullptr || !rd->hasDefinition()) return false;
  rd = rd->getDefinition();
  return rd->getASTContext().getSourceManager().isInSystemHeader(rd->getLocation()) &&
         !lookupName(*rd, "iterator_category").empty();
}

// A comparison or difference operator declared in a system header.
bool iteratorOperator(const FunctionDecl& f) {
  if (!f.getASTContext().getSourceManager().isInSystemHeader(f.getLocation())) return false;
  switch (f.getOverloadedOperator()) {
    case OO_EqualEqual:
    case OO_ExclaimEqual:
    case OO_Less:
    case OO_LessEqual:
    case OO_Greater:
    case OO_GreaterEqual:
    case OO_Spaceship:
    case OO_Minus:
      return true;
    default:
      return false;
  }
}

}  // namespace pork::flowtypes
