#pragma once

// STN-265: the one form of std::atomic Stone allows: an atomic counter or
// flag, std::atomic<T> with T an integer type or bool, used through load,
// store, fetch_add and fetch_sub with the default order
// (std::memory_order_seq_cst). Every other atomic, operation and order
// stays rejected (STN-169).

#include "LibraryOrigin.hpp"

#include <clang/AST/DeclTemplate.h>
#include <clang/AST/ExprCXX.h>

#include <string>

namespace pork::atomics {

// std::atomic<T> with T an integer type (not an enumeration) or bool, as
// declared by the library.
inline bool counterRecord(const clang::CXXRecordDecl* rd) {
  const auto* spec = llvm::dyn_cast_or_null<clang::ClassTemplateSpecializationDecl>(rd);
  if (spec == nullptr || !library::systemDeclaration(*spec) || !library::inStdNamespace(*spec)) return false;
  if (spec->getSpecializedTemplate()->getName() != "atomic") return false;
  const clang::TemplateArgumentList& args = spec->getTemplateArgs();
  if (args.size() != 1 || args[0].getKind() != clang::TemplateArgument::Type) return false;
  clang::QualType t = args[0].getAsType().getCanonicalType();
  return t->isIntegerType() && !t->isEnumeralType() && !t.isVolatileQualified();
}

inline bool counterType(clang::QualType t) {
  if (t.isNull()) return false;
  return counterRecord(t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl());
}

// std::atomic, or a base the library gives it (std::__atomic_base): a class
// whose members are atomic operations.
inline bool atomicClass(const clang::CXXRecordDecl& rd) {
  const std::string n = rd.getQualifiedNameAsString();
  return library::inStdNamespace(rd) && (n == "std::atomic" || n.starts_with("std::__atomic"));
}

// The atomic counter that a member of std::atomic or of a base the library
// gives it (std::__atomic_base<int>) is called on: the class of the object
// before clang's conversion to the base.
inline const clang::Expr* counterObject(const clang::Expr* object) {
  if (object == nullptr) return nullptr;
  const clang::Expr* o = object->IgnoreParenImpCasts();
  clang::QualType t = o->getType();
  if (t->isPointerType()) t = t->getPointeeType();
  return counterType(t) ? o : nullptr;
}

// The four operations, each with its default order: every argument of
// type std::memory_order is the default one ([atomics.types.operations]).
inline bool allowedMember(const clang::CXXMethodDecl& m) {
  if (!m.getDeclName().isIdentifier()) return false;
  llvm::StringRef n = m.getName();
  return n == "load" || n == "store" || n == "fetch_add" || n == "fetch_sub";
}

inline bool defaultOrder(const clang::CallExpr& c) {
  for (const clang::Expr* a : c.arguments())
    if (const clang::EnumDecl* e = a->getType()->getAsEnumDecl();
        e != nullptr && e->getName() == "memory_order" && !llvm::isa<clang::CXXDefaultArgExpr>(a))
      return false;
  return true;
}

// x.load(), x.store(v), x.fetch_add(v), x.fetch_sub(v) on an atomic counter
// x, each with the default order.
inline bool counterCall(const clang::CXXMemberCallExpr& c) {
  const clang::CXXMethodDecl* m = c.getMethodDecl();
  return m != nullptr && allowedMember(*m) && counterObject(c.getImplicitObjectArgument()) != nullptr &&
         defaultOrder(c);
}

}  // namespace pork::atomics
