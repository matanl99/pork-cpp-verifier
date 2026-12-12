// STN-173: egna vytyper som std-vyer. En rad `view U S` i trust-filen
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
#include <clang/AST/ParentMapContext.h>
#include <clang/AST/DynamicRecursiveASTVisitor.h>
#include <clang/Basic/SourceManager.h>

#include <optional>
#include <string>
#include <vector>

#include "Facts.hpp"

namespace pork {

struct ViewInfo {
  std::string label;    // "view mine::View std::basic_string_view"
  bool stringView = false;  // S = std::basic_string_view (annars std::span)
  clang::QualType element;  // E, utan const
  bool constElement = true;  // pekarfälten är const E*
  const clang::FieldDecl* pointer = nullptr;  // vyns enda pekarfält (data_)
  const clang::FieldDecl* size = nullptr;     // och dess enda heltalsfält (size_)
};

namespace view_detail {

// `= nullptr`, `= 0`, `{}` (värdeinitiering): en tom vy.
inline bool zeroInit(const clang::Expr& e) {
  using namespace clang;
  const Expr* x = e.IgnoreParenImpCasts();
  if (const auto* l = dyn_cast<InitListExpr>(x)) {
    if (l->getNumInits() == 0) return true;
    if (l->getNumInits() != 1) return false;
    x = l->getInit(0)->IgnoreParenImpCasts();
  }
  if (isa<CXXNullPtrLiteralExpr, ImplicitValueInitExpr, CXXScalarValueInitExpr>(x)) return true;
  if (const auto* i = dyn_cast<IntegerLiteral>(x)) return i->getValue() == 0;
  return false;
}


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

class Allocation : public clang::DynamicRecursiveASTVisitor {
 public:
  bool VisitCXXNewExpr(clang::CXXNewExpr*) override { return found("a new-expression"); }
  bool VisitCXXDeleteExpr(clang::CXXDeleteExpr*) override { return found("a delete-expression"); }
  bool VisitCallExpr(clang::CallExpr* c) override {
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
  std::string publicField;
  for (const FieldDecl* f : rd->fields()) {
    QualType t = f->getType().getCanonicalType();
    // Invarianten `data_[0..size_)` gäller bara om ingen utanför
    // medlemmarna kan ändra fälten, och om de börjar som en tom vy.
    if (f->getAccess() == AS_public && publicField.empty()) publicField = f->getNameAsString();
    if (t->isIntegerType() && !t->isBooleanType() && !t->isEnumeralType()) {
      if (info.size != nullptr) return fail("has two integer fields (a view has one pointer and one size)");
      if (const Expr* i = f->getInClassInitializer(); i != nullptr && !view_detail::zeroInit(*i))
        return fail("starts with a size that is not 0 ('" + f->getNameAsString() + "')");
      info.size = f;
      continue;
    }
    if (!t->isPointerType())
      return fail("has field '" + f->getNameAsString() + "' of type " + f->getType().getAsString() +
                  " (only pointers to the element type and integers)");
    QualType p = t->getPointeeType();
    if (p.isVolatileQualified() || p->isVoidType() || p->isFunctionType() || p->isPointerType() || p->isArrayType() ||
        (p->getAsCXXRecordDecl() != nullptr && p->getAsCXXRecordDecl()->getCanonicalDecl() == rd->getCanonicalDecl()))
      return fail("has field '" + f->getNameAsString() + "' of type " + f->getType().getAsString() +
                  " (only pointers to the element type and integers)");
    if (info.pointer != nullptr) return fail("has two pointer fields (a view has one pointer and one size)");
    info.pointer = f;
    element = p.getUnqualifiedType();
    constElement = constElement && p.isConstQualified();
  }
  if (element.isNull()) return fail("has no pointer field to an element");
  if (info.size == nullptr) return fail("has no integer field for its size");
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
  if (!publicField.empty())
    return fail("has the public field '" + publicField + "' (the fields of a view are private)");
  info.element = element;
  info.constElement = constElement;
  info.label = "view " + name + " " + kind;
  return info;
}

// En medlem i U med samma namn och form som en i S (E = elementtypen):
// basic_string_view: U(), U(const E*, n), U(const E*), data, size, length,
// empty, operator[], front, back, remove_prefix, remove_suffix;
// span: U(), U(E*, n), data, size, empty, operator[], front, back.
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
  if (name == "size" || name == "length") {
    if (name == "length" && !v.stringView) return false;
    return n == 0 && integer(r);
  }
  if (name == "empty") return n == 0 && r->isBooleanType();
  if (name == "data") return n == 0 && elementPointer(r);
  if (name == "front" || name == "back") return n == 0 && elementValue(r);
  if (name == "[]") return n == 1 && integer(m.getParamDecl(0)->getType()) && elementValue(r);
  return false;
}

namespace view_detail {

// `data_` eller `size_` genom *this (nullptr annars).
inline const clang::FieldDecl* ownField(const clang::Expr* e, const ViewInfo& v) {
  using namespace clang;
  const auto* m = dyn_cast<MemberExpr>(e->IgnoreParenImpCasts());
  if (m == nullptr || !isa<CXXThisExpr>(m->getBase()->IgnoreParenImpCasts())) return nullptr;
  const auto* f = dyn_cast<FieldDecl>(m->getMemberDecl());
  if (f == nullptr) return nullptr;
  if (f->getCanonicalDecl() == v.pointer->getCanonicalDecl()) return v.pointer;
  if (f->getCanonicalDecl() == v.size->getCanonicalDecl()) return v.size;
  return nullptr;
}

inline const clang::ParmVarDecl* paramRef(const clang::Expr* e) {
  const auto* d = clang::dyn_cast<clang::DeclRefExpr>(e->IgnoreParenImpCasts());
  return d == nullptr ? nullptr : clang::dyn_cast<clang::ParmVarDecl>(d->getDecl());
}

// Varje förekomst av ett vyfält eller en parameter, och om den bara läses
// (under en LValueToRValue-konvertering, genom parenteser). Allt annat (=,
// op=, ++, &, en referens) räknas som en skrivning; de tillåtna formerna
// känns igen på sina satser.
struct Uses : clang::DynamicRecursiveASTVisitor {
  const ViewInfo& v;
  clang::ASTContext& ctx;
  std::vector<std::pair<const clang::Expr*, const clang::NamedDecl*>> writes;
  explicit Uses(const ViewInfo& view, clang::ASTContext& c) : v(view), ctx(c) {}
  bool TraverseLambdaExpr(clang::LambdaExpr*) override { return true; }
  bool read(const clang::Expr* e) {
    using namespace clang;
    DynTypedNode n = DynTypedNode::create(*e);
    for (;;) {
      DynTypedNodeList ps = ctx.getParents(n);
      if (ps.empty()) return false;
      if (const auto* p = ps[0].get<ParenExpr>()) {
        n = ps[0];
        (void)p;
        continue;
      }
      // a branch of `c ? size_ : b.size_` is read when the whole
      // conditional is (its condition is a value anyway).
      if (ps[0].get<ConditionalOperator>() != nullptr) {
        n = ps[0];
        continue;
      }
      const auto* c = ps[0].get<ImplicitCastExpr>();
      return c != nullptr && c->getCastKind() == CK_LValueToRValue;
    }
  }
  bool VisitMemberExpr(clang::MemberExpr* m) override {
    if (const clang::FieldDecl* f = ownField(m, v); f != nullptr && !read(m)) writes.push_back({m, f});
    return true;
  }
  bool VisitDeclRefExpr(clang::DeclRefExpr* d) override {
    if (const auto* p = clang::dyn_cast<clang::ParmVarDecl>(d->getDecl()); p != nullptr && !read(d))
      writes.push_back({d, p});
    return true;
  }
};

}  // namespace view_detail

// a member of U whose only change is S's remove_suffix: one statement
// of the body `--size_`, `size_--`, `size_ -= 1` or `size_ -= n`, with n an
// integer parameter it does not change, and no other write to the fields.
// The amount ("1" or the parameter's name), or nullopt.
inline std::optional<std::string> suffixShrink(const clang::CXXMethodDecl& m, const ViewInfo& v) {
  using namespace clang;
  const FunctionDecl* def = m.getDefinition();
  if (def == nullptr || def->getBody() == nullptr || m.isConst() || isa<CXXConstructorDecl>(m)) return std::nullopt;
  const auto& md = *cast<CXXMethodDecl>(def);
  view_detail::Uses uses(v, md.getASTContext());
  uses.TraverseStmt(md.getBody());
  const Expr* write = nullptr;
  for (const auto& [e, d] : uses.writes) {
    if (!isa<FieldDecl>(d) || write != nullptr) return std::nullopt;  // a parameter, or a second write
    write = e;
  }
  if (write == nullptr || view_detail::ownField(write, v) != v.size) return std::nullopt;
  for (const Stmt* st : md.getBody()->children()) {
    if (const auto* u = dyn_cast<UnaryOperator>(st); u != nullptr && u->isDecrementOp() &&
                                                    u->getSubExpr()->IgnoreParens() == write->IgnoreParens())
      return std::string("1");
    const auto* b = dyn_cast<CompoundAssignOperator>(st);
    if (b == nullptr || b->getOpcode() != BO_SubAssign || b->getLHS()->IgnoreParens() != write->IgnoreParens())
      continue;
    const Expr* r = b->getRHS()->IgnoreParenImpCasts();
    if (const auto* one = dyn_cast<IntegerLiteral>(r); one != nullptr && one->getValue() == 1) return std::string("1");
    if (const ParmVarDecl* p = view_detail::paramRef(r);
        p != nullptr && p->getType()->isIntegerType() && !p->getType()->isBooleanType())
      return p->getNameAsString();
  }
  return std::nullopt;
}

// STN-173: varför medlemmen m i vytypen U kan bryta vyns invariant
// (`data_[0..size_)` är giltigt, `size()` är `size_`), eller nullopt. Fälten
// skrivs bara i S:s former, med S:s egna satser: `U()` (tom), `U(p, n) :
// data_(p), size_(n)`, `U(x) : data_(x.data()), size_(x.size())`,
// `remove_prefix(n) { data_ += n; size_ -= n; }`, `remove_suffix(n) { size_
// -= n; }`. S:s läsare returnerar fälten oförändrade: `return size_;`
// (size, length), `return size_ == 0;` (empty), `return data_;` (data).
inline std::optional<std::string> viewMemberProblem(const clang::CXXMethodDecl& m, const ViewInfo& v) {
  using namespace clang;
  using view_detail::paramRef;
  using view_detail::zeroInit;
  const FunctionDecl* def = m.getDefinition();
  if (def == nullptr || def->getBody() == nullptr) return std::nullopt;
  const auto& md = *cast<CXXMethodDecl>(def);
  ASTContext& ctx = md.getASTContext();
  std::string self = "'" + md.getNameAsString() + "' of the view type " + md.getParent()->getNameAsString();
  bool matched = matchesViewMember(md, v);
  std::string name = md.isOverloadedOperator() ? (md.getOverloadedOperator() == OO_Subscript ? "[]" : "")
                                               : md.getNameAsString();
  auto field = [&](const FieldDecl* f) { return "'" + f->getNameAsString() + "'"; };

  // a defaulted copy or move (constructor or assignment) takes both
  // fields from the same view, as S's copy does.
  if (md.isDefaulted()) {
    if (const auto* c = dyn_cast<CXXConstructorDecl>(&md); c != nullptr && c->isCopyOrMoveConstructor())
      return std::nullopt;
    if (md.isCopyAssignmentOperator() || md.isMoveAssignmentOperator()) return std::nullopt;
  }

  // Konstruktorns initierare.
  if (const auto* c = dyn_cast<CXXConstructorDecl>(&md)) {
    const Expr* pInit = nullptr;
    const Expr* nInit = nullptr;
    for (const CXXCtorInitializer* i : c->inits()) {
      if (!i->isMemberInitializer() || !i->isWritten()) continue;
      const FieldDecl* f = i->getMember();
      if (f->getCanonicalDecl() == v.pointer->getCanonicalDecl()) pInit = i->getInit();
      if (f->getCanonicalDecl() == v.size->getCanonicalDecl()) nInit = i->getInit();
    }
    auto sizeZero = [&]() {  // size_ har startvärdet 0 (i klassen eller i listan)
      if (nInit != nullptr) return zeroInit(*nInit);
      const Expr* d = v.size->getInClassInitializer();
      return d != nullptr && zeroInit(*d);
    };
    auto bad = [&]() {
      return self + " initializes " + field(v.pointer) + " and " + field(v.size) +
             " otherwise than S's constructors (STN-173: a pointer and its size, both from the same source)";
    };
    if (sizeZero()) {
      // en tom vy: [data_, data_ + 0) är giltigt för varje pekare som
      // de vanliga reglerna godtar (nullptr, en literal)
    } else if (pInit == nullptr || nInit == nullptr) {
      return bad();
    } else if (const ParmVarDecl* p = paramRef(pInit); p != nullptr && c->getNumParams() == 2 &&
               p == c->getParamDecl(0) && paramRef(nInit) == c->getParamDecl(1)) {
      // U(p, n) : data_(p), size_(n)
    } else {
      // U(x) : data_(x.data()), size_(x.size()) med samma parameter x av std-typ.
      auto call = [&](const Expr* e, StringRef want) -> const ParmVarDecl* {
        const auto* mc = dyn_cast<CXXMemberCallExpr>(e->IgnoreParenImpCasts());
        if (mc == nullptr || mc->getMethodDecl() == nullptr || mc->getMethodDecl()->getName() != want) return nullptr;
        if (!ctx.getSourceManager().isInSystemHeader(mc->getMethodDecl()->getLocation())) return nullptr;
        return paramRef(mc->getImplicitObjectArgument());
      };
      const ParmVarDecl* a = call(pInit, "data");
      if (a == nullptr || a != call(nInit, "size")) return bad();
    }
  }

  view_detail::Uses uses(v, ctx);
  uses.TraverseStmt(md.getBody());
  // Skrivningar till fälten: bara remove_prefix/remove_suffix, som hela satser.
  std::vector<const Expr*> fieldWrites;
  for (const auto& [e, d] : uses.writes) {
    if (isa<FieldDecl>(d)) fieldWrites.push_back(e);
    else if (matched && (name == "[]" || name == "remove_prefix" || name == "remove_suffix") &&
             d == md.getParamDecl(0))
      return self + " changes its parameter '" + d->getNameAsString() +
             "' (STN-173: the index or count is S's, unchanged)";
  }
  if (!fieldWrites.empty()) {
    auto statement = [&](const Expr* f, const FieldDecl* want, BinaryOperatorKind op) -> const Stmt* {
      if (view_detail::ownField(f, v) != want) return nullptr;
      for (const Stmt* s : md.getBody()->children())
        if (const auto* b = dyn_cast<CompoundAssignOperator>(s);
            b != nullptr && b->getOpcode() == op && b->getLHS()->IgnoreParens() == f->IgnoreParens() &&
            paramRef(b->getRHS()) == md.getParamDecl(0))
          return s;
      return nullptr;
    };
    bool ok = false;
    if (matched && name == "remove_prefix" && fieldWrites.size() == 2) {
      const Expr* a = fieldWrites[0];
      const Expr* b = fieldWrites[1];
      ok = (statement(a, v.pointer, BO_AddAssign) && statement(b, v.size, BO_SubAssign)) ||
           (statement(b, v.pointer, BO_AddAssign) && statement(a, v.size, BO_SubAssign));
    } else if (matched && name == "remove_suffix" && fieldWrites.size() == 1) {
      ok = statement(fieldWrites[0], v.size, BO_SubAssign) != nullptr;
    }
    // remove_suffix under another name (pop_back: `--size_`); its
    // callers get the precondition (LocalCheck, recordCallee).
    if (!ok && suffixShrink(md, v)) ok = true;
    if (!ok)
      return self + " changes " + field(view_detail::ownField(fieldWrites[0], v)) +
             " (STN-173: only S's constructors, remove_prefix and remove_suffix change a view, in S's way)";
  }
  if (!matched) return std::nullopt;
  // S:s läsare: precis fältet.
  auto onlyReturn = [&]() -> const Expr* {
    const auto* body = dyn_cast<CompoundStmt>(md.getBody());
    if (body == nullptr || body->size() != 1) return nullptr;
    const auto* r = dyn_cast<ReturnStmt>(body->body_front());
    return r == nullptr || r->getRetValue() == nullptr ? nullptr : r->getRetValue()->IgnoreParenImpCasts();
  };
  if (name == "size" || name == "length") {
    const Expr* r = onlyReturn();
    if (r == nullptr || view_detail::ownField(r, v) != v.size)
      return self + " does not return " + field(v.size) + " (STN-173: S's size() is the view's size)";
  }
  if (name == "data") {
    const Expr* r = onlyReturn();
    if (r == nullptr || view_detail::ownField(r, v) != v.pointer)
      return self + " does not return " + field(v.pointer) + " (STN-173)";
  }
  if (name == "empty") {
    const Expr* r = onlyReturn();
    const auto* b = r == nullptr ? nullptr : dyn_cast<BinaryOperator>(r);
    const auto* zero = b == nullptr ? nullptr : dyn_cast<IntegerLiteral>(b->getRHS()->IgnoreParenImpCasts());
    if (b == nullptr || b->getOpcode() != BO_EQ || view_detail::ownField(b->getLHS(), v) != v.size ||
        zero == nullptr || zero->getValue() != 0)
      return self + " is not " + field(v.size) + " == 0 (STN-173)";
  }
  return std::nullopt;
}

}  // namespace pork
