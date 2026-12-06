// P-58 (STN-173): egna vytyper som std-vyer. En rad `view U S` i trust-filen
// (S = std::basic_string_view eller std::span) gör U till ett lånevärde som S
// när strukturen visar att U bara lånar: pekare till element och heltal,
// trivialt kopierbar, ingen egen destruktor, inga baser, inte polymorf, ingen
// allokering i medlemsfunktionerna. Alla medlemmar analyseras som vanligt;
// i en medlem med samma namn och form som en i S får U:s eget pekarfält
// indexeras och flyttas (`data_[i]`, `data_ + n`), under antagandet `view U S`
// (indexet ligger inom vyn, som S:s förvillkor). [[gsl::Pointer]] utan rad
// räcker inte. Delas av fakta-källan och LocalCheck.
#pragma once

#include <clang/AST/ASTContext.h>
#include <clang/AST/Attr.h>
#include <clang/AST/DeclCXX.h>
#include <clang/AST/DeclTemplate.h>
#include <clang/AST/ExprCXX.h>
#include <clang/AST/RecursiveASTVisitor.h>
#include <clang/Basic/SourceManager.h>

#include <optional>
#include <string>

#include "Facts.hpp"

namespace pork {

struct ViewInfo {
  std::string label;    // "view mine::View std::basic_string_view"
  bool stringView = false;  // S = std::basic_string_view (annars std::span)
  clang::QualType element;  // E, utan const
  bool constElement = true;  // pekarfälten är const E*
};

namespace view_detail {

inline bool charType(clang::QualType t) {
  t = t.getCanonicalType().getUnqualifiedType();
  return t->isCharType() || t->isWideCharType() || t->isChar8Type() || t->isChar16Type() || t->isChar32Type();
}

// Namnet som trust-raden använder: mallens namn för en specialisering.
inline std::string viewName(const clang::CXXRecordDecl& rd) {
  if (const auto* spec = llvm::dyn_cast<clang::ClassTemplateSpecializationDecl>(&rd))
    return spec->getSpecializedTemplate()->getQualifiedNameAsString();
  return rd.getQualifiedNameAsString();
}

class Allocation : public clang::RecursiveASTVisitor<Allocation> {
 public:
  bool VisitCXXNewExpr(clang::CXXNewExpr*) { return found("a new-expression"); }
  bool VisitCXXDeleteExpr(clang::CXXDeleteExpr*) { return found("a delete-expression"); }
  bool VisitCallExpr(clang::CallExpr* c) {
    if (const clang::FunctionDecl* f = c->getDirectCallee()) {
      std::string n = f->getQualifiedNameAsString();
      for (const char* a : {"malloc", "calloc", "realloc", "free", "std::malloc", "std::calloc", "std::realloc",
                            "std::free"})
        if (n == a) return found("a call of " + n);
    }
    return true;
  }
  std::optional<std::string> what;

 private:
  bool found(std::string w) {
    if (!what) what = std::move(w);
    return false;
  }
};

}  // namespace view_detail

// U som vy, eller varför inte (`problem`, bara när en trust-rad säger att U
// är en vy). nullopt och tomt problem: U är ingen vy.
inline std::optional<ViewInfo> viewOf(const clang::CXXRecordDecl& decl, const TrustList& trust,
                                      std::string* problem = nullptr) {
  using namespace clang;
  const CXXRecordDecl* rd = decl.getDefinition();
  if (rd == nullptr) return std::nullopt;
  const SourceManager& sm = rd->getASTContext().getSourceManager();
  if (sm.isInSystemHeader(rd->getLocation())) return std::nullopt;
  std::string name = view_detail::viewName(*rd);
  ViewInfo info;
  std::string kind;
  auto it = trust.views.find(name);
  if (it == trust.views.end()) return std::nullopt;
  kind = it->second;
  auto fail = [&](std::string why) -> std::optional<ViewInfo> {
    if (problem != nullptr) *problem = name + " " + why;
    return std::nullopt;
  };
  if (rd->isUnion()) return fail("is a union");
  if (rd->isPolymorphic()) return fail("is polymorphic");
  if (rd->getNumVBases() != 0 || rd->getNumBases() != 0) return fail("has base classes");
  if (const CXXDestructorDecl* d = rd->getDestructor(); d != nullptr && d->isUserProvided())
    return fail("has a user-provided destructor");
  QualType element;
  bool constElement = true;
  for (const FieldDecl* f : rd->fields()) {
    QualType t = f->getType().getCanonicalType();
    if (t->isIntegerType() && !t->isBooleanType() && !t->isEnumeralType()) continue;
    if (!t->isPointerType())
      return fail("has field '" + f->getNameAsString() + "' of type " + f->getType().getAsString() +
                  " (only pointers to the element type and integers)");
    QualType p = t->getPointeeType();
    if (p.isVolatileQualified() || p->isVoidType() || p->isFunctionType() || p->isPointerType() || p->isArrayType() ||
        (p->getAsCXXRecordDecl() != nullptr && p->getAsCXXRecordDecl()->getCanonicalDecl() == rd->getCanonicalDecl()))
      return fail("has field '" + f->getNameAsString() + "' of type " + f->getType().getAsString() +
                  " (only pointers to the element type and integers)");
    if (!element.isNull() && element != p.getUnqualifiedType())
      return fail("has pointer fields to two element types");
    element = p.getUnqualifiedType();
    constElement = constElement && p.isConstQualified();
  }
  if (element.isNull()) return fail("has no pointer field to an element");
  if (!rd->isTriviallyCopyable()) return fail("is not trivially copyable");
  for (const Decl* d : rd->decls())
    if (const auto* v = dyn_cast<VarDecl>(d); v != nullptr && v->isStaticDataMember() && !v->getType().isConstQualified())
      return fail("has the non-const static member '" + v->getNameAsString() + "'");
  for (const CXXMethodDecl* m : rd->methods()) {
    const FunctionDecl* def = m->getDefinition();
    if (def == nullptr || def->getBody() == nullptr) continue;
    view_detail::Allocation a;
    a.TraverseStmt(def->getBody());
    if (const auto* c = dyn_cast<CXXConstructorDecl>(def))
      for (const CXXCtorInitializer* i : c->inits())
        if (i->getInit() != nullptr) a.TraverseStmt(i->getInit());
    if (a.what) return fail("has " + *a.what + " in '" + m->getNameAsString() + "'");
  }
  if (kind != "std::basic_string_view" && kind != "std::span")
    return fail("is declared a view of " + kind + " (only std::basic_string_view or std::span)");
  info.stringView = kind == "std::basic_string_view";
  if (info.stringView && !view_detail::charType(element))
    return fail("points to " + element.getAsString() + ", not a character type (std::basic_string_view)");
  if (info.stringView && !constElement)
    return fail("points to non-const " + element.getAsString() + " (std::basic_string_view is a read view)");
  info.element = element;
  info.constElement = constElement;
  info.label = "view " + name + " " + kind;
  return info;
}

// En medlem i U med samma namn och form som en i S (E = elementtypen):
// basic_string_view: U(), U(const E*, n), U(const E*), data, size, length,
// empty, operator[], front, back, remove_prefix, remove_suffix;
// span: U(), U(E*, n), data, size, size_bytes, empty, operator[], front, back.
inline bool matchesViewMember(const clang::CXXMethodDecl& m, const ViewInfo& v) {
  using namespace clang;
  ASTContext& ctx = m.getASTContext();
  QualType e = v.element;
  auto same = [&](QualType a, QualType b) {
    return ctx.hasSameType(a.getCanonicalType().getUnqualifiedType(), b.getCanonicalType().getUnqualifiedType());
  };
  auto elementPointer = [&](QualType t) {  // const E* (string_view), E* eller const E* (span)
    if (!t->isPointerType() || !same(t->getPointeeType(), e)) return false;
    return !v.stringView || t->getPointeeType().isConstQualified();
  };
  auto elementValue = [&](QualType t) {  // E, const E&, E& (span över icke-const)
    if (const auto* r = t->getAs<LValueReferenceType>()) {
      if (!same(r->getPointeeType(), e)) return false;
      return r->getPointeeType().isConstQualified() || (!v.stringView && !v.constElement);
    }
    return same(t, e);
  };
  auto integer = [](QualType t) {
    t = t.getCanonicalType();
    return t->isIntegerType() && !t->isBooleanType() && !t->isEnumeralType();
  };
  unsigned n = m.getNumParams();
  if (const auto* c = dyn_cast<CXXConstructorDecl>(&m)) {
    if (c->isCopyOrMoveConstructor()) return false;
    if (n == 0) return true;
    if (n == 2) return elementPointer(c->getParamDecl(0)->getType()) && integer(c->getParamDecl(1)->getType());
    if (n == 1 && v.stringView) return elementPointer(c->getParamDecl(0)->getType());
    return false;
  }
  if (isa<CXXDestructorDecl, CXXConversionDecl>(&m) || m.isStatic()) return false;
  std::string name = m.isOverloadedOperator() ? (m.getOverloadedOperator() == OO_Subscript ? "[]" : "")
                                              : m.getNameAsString();
  QualType r = m.getReturnType();
  if (name == "remove_prefix" || name == "remove_suffix")
    return v.stringView && !m.isConst() && n == 1 && integer(m.getParamDecl(0)->getType()) && r->isVoidType();
  if (!m.isConst()) return false;
  if (name == "size" || name == "length" || name == "size_bytes") {
    if (name == "length" && !v.stringView) return false;
    if (name == "size_bytes" && v.stringView) return false;
    return n == 0 && integer(r);
  }
  if (name == "empty") return n == 0 && r->isBooleanType();
  if (name == "data") return n == 0 && elementPointer(r);
  if (name == "front" || name == "back") return n == 0 && elementValue(r);
  if (name == "[]") return n == 1 && integer(m.getParamDecl(0)->getType()) && elementValue(r);
  return false;
}

}  // namespace pork
