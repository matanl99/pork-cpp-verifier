#pragma once

#include "LibraryOrigin.hpp"

#include <clang/AST/DeclTemplate.h>
#include <clang/AST/ExprCXX.h>

#include <optional>

#include <string>

namespace pork::library {

// The std calls that give the address of an array's elements, as one
// classification: the trust key, the loan summary, the parameter mode and
// the position rules (STN-191) ask it, so that another overload is one
// more case here, not one more test in each analysis.
enum class DataForm {
  none,
  freeOnArray,       // std::data(T (&)[N])
  freeOnStdArray,    // std::data(std::array<T, N>&): runs that std::array's data()
  memberOfStdArray,  // std::array<T, N>::data()
};

namespace detail {
// std::array as the library declares it: no specialization of the program's.
inline bool stdArray(const clang::CXXRecordDecl* rd) {
  const auto* a = llvm::dyn_cast_or_null<clang::ClassTemplateSpecializationDecl>(rd);
  return a && a->getSpecializationKind() == clang::TSK_ImplicitInstantiation && systemDeclaration(*a) &&
         a->getSpecializedTemplate()->getQualifiedNameAsString() == "std::array";
}
}  // namespace detail

// A call of another function, of a data() of the program's own, or of an
// explicit specialization: none.
inline DataForm dataForm(const clang::FunctionDecl& f) {
  using namespace clang;
  if (!f.getIdentifier() || f.getName() != "data" || !systemDeclaration(f) || !f.getReturnType()->isPointerType())
    return DataForm::none;
  if (const auto* m = dyn_cast<CXXMethodDecl>(&f)) {
    // An explicit specialization of the member is the program's.
    if (m->isStatic() || m->getNumParams() != 0 || m->getTemplateSpecializationKind() == TSK_ExplicitSpecialization)
      return DataForm::none;
    return detail::stdArray(m->getParent()) ? DataForm::memberOfStdArray : DataForm::none;
  }
  if (!inStdNamespace(f) || f.getTemplateSpecializationKind() != TSK_ImplicitInstantiation || f.getNumParams() != 1 ||
      !f.getParamDecl(0)->getType()->isLValueReferenceType())
    return DataForm::none;
  QualType t = f.getParamDecl(0)->getType().getNonReferenceType();
  if (f.getASTContext().getAsConstantArrayType(t)) return DataForm::freeOnArray;
  return detail::stdArray(t->getAsCXXRecordDecl()) ? DataForm::freeOnStdArray : DataForm::none;
}

// std::data(c) can run arbitrary c.data(): only on a built-in array or a
// std::array. Trust, loan summaries and positions share the restriction.
inline bool arrayData(const clang::FunctionDecl& f) {
  DataForm d = dataForm(f);
  return d == DataForm::freeOnArray || d == DataForm::freeOnStdArray;
}

// std::begin(a) and std::end(a) on a built-in array `T (&)[N]`
// ([iterator.range]): the address of its first element and one past its
// last. Like std::data(a) they change nothing in a; what is written through
// the result is the enclosing expression's. Only the array overload: on a
// container std::begin(c) runs c.begin(), which the program may define.
inline bool arrayBound(const clang::FunctionDecl& f) {
  using namespace clang;
  if (!f.getIdentifier() || (f.getName() != "begin" && f.getName() != "end") || isa<CXXMethodDecl>(&f) ||
      !systemDeclaration(f) || !inStdNamespace(f) || !f.getReturnType()->isPointerType() ||
      f.getTemplateSpecializationKind() != TSK_ImplicitInstantiation || f.getNumParams() != 1 ||
      !f.getParamDecl(0)->getType()->isLValueReferenceType())
    return false;
  return f.getASTContext().getAsConstantArrayType(f.getParamDecl(0)->getType().getNonReferenceType()) != nullptr;
}

// A std class whose data() members are all const (std::string_view,
// std::span): std::data(v) and std::ranges::data(v) run v.data(), std's own
// code that changes nothing in v ([iterator.range], [range.prim.data]).
// Not std::vector or std::string, whose non-const data() is chosen for a
// non-const object.
inline bool constDataClass(clang::QualType t) {
  using namespace clang;
  const CXXRecordDecl* rd = t.getNonReferenceType()->getAsCXXRecordDecl();
  if (rd == nullptr || (rd = rd->getDefinition()) == nullptr || !inStdNamespace(*rd)) return false;
  bool any = false;
  for (const NamedDecl* d : rd->lookup(&rd->getASTContext().Idents.get("data"))) {
    const auto* m = dyn_cast<CXXMethodDecl>(d);
    if (m == nullptr || m->isStatic() || m->getNumParams() != 0) continue;
    if (!m->isConst()) return false;
    any = true;
  }
  return any;
}

// std::data(v) on such a class: the free template, one lvalue reference;
// and std::data(il) of an initializer_list, by value, il.begin()
// ([support.initlist.range]).
inline bool viewData(const clang::FunctionDecl& f) {
  using namespace clang;
  if (!f.getIdentifier() || f.getName() != "data" || isa<CXXMethodDecl>(&f) || !systemDeclaration(f) ||
      !inStdNamespace(f) || f.getTemplateSpecializationKind() != TSK_ImplicitInstantiation || f.getNumParams() != 1)
    return false;
  QualType t = f.getParamDecl(0)->getType();
  if (const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
      rd != nullptr && rd->getQualifiedNameAsString() == "std::initializer_list")
    return true;
  return t->isLValueReferenceType() && constDataClass(t);
}

// The class template of the lvalue passed to std::data or a ranges
// access object. Only implicit instantiations from the library qualify.
inline std::string dataOwnerName(const clang::FunctionDecl& f) {
  using namespace clang;
  if (!systemDeclaration(f) || f.getTemplateSpecializationKind() != TSK_ImplicitInstantiation ||
      f.getNumParams() != 1 || !f.getParamDecl(0)->getType()->isLValueReferenceType())
    return {};
  const auto* c = llvm::dyn_cast_or_null<ClassTemplateSpecializationDecl>(
      f.getParamDecl(0)->getType().getNonReferenceType()->getAsCXXRecordDecl());
  if (c == nullptr || c->getSpecializationKind() != TSK_ImplicitInstantiation || !systemDeclaration(*c)) return {};
  return c->getSpecializedTemplate()->getQualifiedNameAsString();
}

// std::data(c) on a std::vector or a std::basic_string as the library
// declares them (no specialization of the program's): c.data(), std's own
// code, which changes nothing in c ([iterator.range], [vector.data],
// [string.accessors]). The non-const data() is chosen for a non-const c;
// what is written through its result is the enclosing expression's, as for
// c.data() itself. The result follows c.data(): null for an empty vector,
// never for a string.
inline bool ownerData(const clang::FunctionDecl& f) {
  using namespace clang;
  if (!f.getIdentifier() || f.getName() != "data" || isa<CXXMethodDecl>(&f) || !inStdNamespace(f)) return false;
  const std::string n = dataOwnerName(f);
  return n == "std::vector" || n == "std::basic_string";
}

// The key std.trust names the free form by (its template is std::data for
// every container; only these forms are trusted). Empty: the call's own name.
inline std::string dataTrustKey(const clang::FunctionDecl& f) {
  return arrayData(f)   ? "array:std::data"
         : viewData(f)  ? "view:std::data"
         : ownerData(f) ? "owner:std::data"
                        : std::string();
}

// `c.name()` with no arguments: the call, its method, the object c and the
// class template the method belongs to (null when its class is not a
// specialization). e is taken as it stands (the caller strips parentheses
// and casts as its rule says). Which templates, and which origin (std
// namespace, system header), count is the caller's.
struct MemberCall {
  const clang::CXXMemberCallExpr* call = nullptr;
  const clang::CXXMethodDecl* method = nullptr;
  const clang::Expr* object = nullptr;
  const clang::ClassTemplateSpecializationDecl* spec = nullptr;
};

inline std::optional<MemberCall> noArgumentCall(const clang::Expr* e, llvm::StringRef name) {
  using namespace clang;
  const auto* mc = llvm::dyn_cast_or_null<CXXMemberCallExpr>(e);
  const CXXMethodDecl* m = mc != nullptr ? mc->getMethodDecl() : nullptr;
  if (m == nullptr || mc->getNumArgs() != 0 || m->getIdentifier() == nullptr || m->getName() != name)
    return std::nullopt;
  return MemberCall{mc, m, mc->getImplicitObjectArgument(),
                    llvm::dyn_cast<ClassTemplateSpecializationDecl>(m->getParent())};
}

}  // namespace pork::library
