#pragma once

// STN-177: jämförare som inte är en strikt svag ordning ([alg.sorting]) där
// standarden kräver en: <=, >=, == och != är aldrig irreflexiva eller ingen
// ordning alls, så behållaren eller algoritmen är odefinierad oavsett värden.
// Standardens egna funktionsobjekt, och egna jämförare (en funktion eller
// lambda) vars kropp bara är `return a <= b;` (>=, ==, !=), också med samma
// medlem på båda sidor (`a.x <= b.x`): comp(a, a) är då sann, så den är inte
// irreflexiv. Andra egna jämförare prövas inte.

#include <clang/AST/DeclCXX.h>
#include <clang/AST/Expr.h>
#include <clang/AST/ExprCXX.h>
#include <clang/AST/Stmt.h>
#include <clang/AST/DeclTemplate.h>
#include <clang/AST/Type.h>

#include <array>
#include <optional>
#include <string>
#include <string_view>

namespace pork {

// Samma uttryck om parameter a och b byter plats: a mot b, och samma
// medlemmar på dem.
inline bool mirrored(const clang::Expr* x, const clang::Expr* y, const clang::ParmVarDecl* a,
                     const clang::ParmVarDecl* b) {
  x = x->IgnoreParenImpCasts();
  y = y->IgnoreParenImpCasts();
  if (const auto* dx = llvm::dyn_cast<clang::DeclRefExpr>(x)) {
    const auto* dy = llvm::dyn_cast<clang::DeclRefExpr>(y);
    return dy != nullptr && dx->getDecl() == a && dy->getDecl() == b;
  }
  if (const auto* mx = llvm::dyn_cast<clang::MemberExpr>(x)) {
    const auto* my = llvm::dyn_cast<clang::MemberExpr>(y);
    return my != nullptr && mx->getMemberDecl() == my->getMemberDecl() && mx->isArrow() == my->isArrow() &&
           llvm::isa<clang::FieldDecl>(mx->getMemberDecl()) && mirrored(mx->getBase(), my->getBase(), a, b);
  }
  return false;
}

// Operatorn i en egen jämförare `return a OP b;` med OP <=, >=, == eller !=
// mellan speglade uttryck, annars inget.
inline std::optional<std::string> nonStrictBody(const clang::FunctionDecl* fd) {
  if (fd == nullptr) return std::nullopt;
  if (const clang::FunctionDecl* def = fd->getDefinition()) fd = def;
  if (fd->getNumParams() != 2 || fd->getBody() == nullptr) return std::nullopt;
  const auto* body = llvm::dyn_cast<clang::CompoundStmt>(fd->getBody());
  if (body == nullptr || body->size() != 1) return std::nullopt;
  const auto* ret = llvm::dyn_cast<clang::ReturnStmt>(body->body_front());
  if (ret == nullptr || ret->getRetValue() == nullptr) return std::nullopt;
  const clang::Expr* e = ret->getRetValue()->IgnoreParenImpCasts();
  const clang::Expr *l = nullptr, *r = nullptr;
  std::string op;
  if (const auto* bo = llvm::dyn_cast<clang::BinaryOperator>(e)) {
    switch (bo->getOpcode()) {
      case clang::BO_LE: case clang::BO_GE: case clang::BO_EQ: case clang::BO_NE: break;
      default: return std::nullopt;
    }
    l = bo->getLHS(), r = bo->getRHS(), op = bo->getOpcodeStr().str();
  } else if (const auto* oc = llvm::dyn_cast<clang::CXXOperatorCallExpr>(e); oc != nullptr && oc->getNumArgs() == 2) {
    switch (oc->getOperator()) {
      case clang::OO_LessEqual: case clang::OO_GreaterEqual: case clang::OO_EqualEqual: case clang::OO_ExclaimEqual:
        break;
      default: return std::nullopt;
    }
    l = oc->getArg(0), r = oc->getArg(1), op = clang::getOperatorSpelling(oc->getOperator());
  } else {
    return std::nullopt;
  }
  const clang::ParmVarDecl* a = fd->getParamDecl(0);
  const clang::ParmVarDecl* b = fd->getParamDecl(1);
  if (!mirrored(l, r, a, b) && !mirrored(l, r, b, a)) return std::nullopt;
  return op;
}

inline std::optional<std::string> nonStrictClosure(const clang::CXXRecordDecl* rd);

// En egen jämförare som argument: en funktion (namn eller &namn) eller ett
// objekt av en lambdas typ. Texten för skälet, eller inget.
inline std::optional<std::string> nonStrictComparator(const clang::Expr* arg) {
  const clang::Expr* e = arg->IgnoreParenImpCasts();
  if (const auto* u = llvm::dyn_cast<clang::UnaryOperator>(e); u != nullptr && u->getOpcode() == clang::UO_AddrOf)
    e = u->getSubExpr()->IgnoreParenImpCasts();
  if (const auto* dr = llvm::dyn_cast<clang::DeclRefExpr>(e))
    if (const auto* fd = llvm::dyn_cast<clang::FunctionDecl>(dr->getDecl()))
      if (auto op = nonStrictBody(fd)) return "'" + fd->getNameAsString() + "' (a " + *op + " b)";
  return nonStrictClosure(arg->getType().getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl());
}

// En lambdas typ vars anropsoperator är en sådan jämförare.
inline std::optional<std::string> nonStrictClosure(const clang::CXXRecordDecl* rd) {
  if (rd == nullptr || !rd->isLambda()) return std::nullopt;
  const clang::CXXMethodDecl* call = rd->getLambdaCallOperator();
  if (call == nullptr) return std::nullopt;
  if (const clang::FunctionTemplateDecl* t = call->getDescribedFunctionTemplate()) {
    for (const clang::FunctionDecl* spec : t->specializations())
      if (auto op = nonStrictBody(spec)) return "a lambda (a " + *op + " b)";
    return std::nullopt;
  }
  if (auto op = nonStrictBody(call)) return "a lambda (a " + *op + " b)";
  return std::nullopt;
}

// Namnet på jämförartypen t om den är std::less_equal, std::greater_equal,
// std::equal_to eller std::not_equal_to (<T>, <> eller std::ranges::), eller
// en lambda med en sådan kropp.
inline std::optional<std::string> invalidOrdering(clang::QualType t) {
  if (t.isNull()) return std::nullopt;
  const clang::CXXRecordDecl* rd = t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl();
  if (rd == nullptr) return std::nullopt;
  if (auto lambda = nonStrictClosure(rd)) return lambda;
  std::string name = rd->getQualifiedNameAsString();
  for (std::string_view bad : {"less_equal", "greater_equal", "equal_to", "not_equal_to"})
    if (name == "std::" + std::string(bad) || name == "std::ranges::" + std::string(bad))
      return t.getNonReferenceType().getUnqualifiedType().getAsString(rd->getASTContext().getPrintingPolicy());
  return std::nullopt;
}

// Jämförarens plats bland templateargumenten för en ordnad behållare, eller
// -1: std::set/multiset<K, Compare>, std::map/multimap<K, V, Compare>,
// std::priority_queue<T, C, Compare>.
inline int orderingArgument(const std::string& tmpl) {
  if (tmpl == "std::set" || tmpl == "std::multiset") return 1;
  if (tmpl == "std::map" || tmpl == "std::multimap" || tmpl == "std::priority_queue") return 2;
  return -1;
}

// Algoritmer i <algorithm> vars jämförare ska vara en strikt svag ordning
// (std:: och std::ranges::). Inte de som tar ett likhetspredikat (equal,
// unique, search, adjacent_find, mismatch, ...): där är equal_to rätt.
inline bool orderingAlgorithm(const std::string& qualified) {
  static constexpr std::array<std::string_view, 34> names{
      "sort",          "stable_sort",   "partial_sort",   "partial_sort_copy",
      "nth_element",   "is_sorted",     "is_sorted_until", "lower_bound",
      "upper_bound",   "equal_range",   "binary_search",  "merge",
      "inplace_merge", "includes",      "set_union",      "set_intersection",
      "set_difference", "set_symmetric_difference", "push_heap", "pop_heap",
      "make_heap",     "sort_heap",     "is_heap",        "is_heap_until",
      "min",           "max",           "minmax",         "min_element",
      "max_element",   "minmax_element", "clamp",         "lexicographical_compare",
      "next_permutation", "prev_permutation"};
  std::string_view q = qualified;
  if (q.starts_with("std::ranges::")) q.remove_prefix(13);
  else if (q.starts_with("std::")) q.remove_prefix(5);
  else return false;
  for (std::string_view n : names)
    if (q == n) return true;
  return false;
}

}  // namespace pork
