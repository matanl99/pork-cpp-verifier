// STN-188: a composition root, a local of a polymorphic class that borrows
// earlier locals of the same block as ports (`FileReader reader; Service
// service(reader);`). This header has only the form of the declaration,
// shared by the rules (LocalCheck, which also checks the types, the
// constructor and every other use of the borrowed locals) and the loan model
// (LoanCheck, which does not follow these borrows: the rules keep the
// borrowed locals unused while the root lives).
#pragma once

#include <clang/AST/ASTContext.h>
#include <clang/AST/Attr.h>
#include <clang/AST/Decl.h>
#include <clang/AST/DeclCXX.h>
#include <clang/AST/Expr.h>
#include <clang/AST/ExprCXX.h>
#include <clang/AST/ParentMapContext.h>
#include <clang/AST/DynamicRecursiveASTVisitor.h>
#include <clang/AST/Stmt.h>
#include <clang/Basic/SourceManager.h>

#include <optional>
#include <set>
#include <string>
#include <vector>

namespace pork {

using namespace clang;

struct RootLoan {
  const VarDecl* local;    // the borrowed local
  const Expr* argument;    // where it is passed
  bool writable;           // bound to a reference to non-const
};

struct RootForm {
  const VarDecl* root;
  const DeclStmt* decl;
  const CompoundStmt* block;
  const CXXConstructExpr* construct;
  std::vector<RootLoan> loans;
};

// Does the class (or a base) have a reference field?
inline bool hasReferenceField(const CXXRecordDecl& rd, int depth = 0) {
  if (!rd.hasDefinition() || depth > 16) return false;
  const CXXRecordDecl* def = rd.getDefinition();
  for (const FieldDecl* f : def->fields())
    if (f->getType()->isReferenceType()) return true;
  for (const CXXBaseSpecifier& b : def->bases())
    if (const CXXRecordDecl* base = b.getType()->getAsCXXRecordDecl())
      if (hasReferenceField(*base, depth + 1)) return true;
  return false;
}

// A local of a polymorphic class with a reference field, declared alone
// directly in a block and made by a constructor with at least one reference
// parameter: a candidate for STN-188. The form says nothing yet about whether
// the declaration is allowed; it is the declaration to judge as a root.
inline std::optional<RootForm> rootCandidate(const VarDecl& vd, ASTContext& ctx) {
  if (!vd.hasLocalStorage() || isa<ParmVarDecl>(vd) || vd.getType()->isReferenceType()) return std::nullopt;
  const CXXRecordDecl* rd = vd.getType()->getAsCXXRecordDecl();
  if (rd == nullptr || !rd->hasDefinition() || !rd->getDefinition()->isPolymorphic() ||
      !hasReferenceField(*rd->getDefinition()))
    return std::nullopt;
  const Expr* init = vd.getInit();
  if (init == nullptr) return std::nullopt;
  if (const auto* w = dyn_cast<ExprWithCleanups>(init)) init = w->getSubExpr();
  const auto* ce = dyn_cast<CXXConstructExpr>(init->IgnoreImplicit());
  if (ce == nullptr) return std::nullopt;
  bool refParam = false;
  for (unsigned i = 0; i < ce->getNumArgs() && i < ce->getConstructor()->getNumParams(); ++i)
    refParam = refParam || ce->getConstructor()->getParamDecl(i)->getType()->isLValueReferenceType();
  if (!refParam) return std::nullopt;
  DynTypedNodeList ps = ctx.getParentMapContext().getParents(vd);
  const DeclStmt* ds = ps.empty() ? nullptr : ps[0].get<DeclStmt>();
  if (ds == nullptr) return std::nullopt;
  DynTypedNodeList bs = ctx.getParentMapContext().getParents(*ds);
  const CompoundStmt* block = bs.empty() ? nullptr : bs[0].get<CompoundStmt>();
  RootForm form{&vd, ds, block, ce, {}};
  return form;
}

// a type that cannot keep a borrow of anything: numbers, enums,
// arrays of them, and classes whose fields (and bases) are such, or a std
// class that is no view (gsl::Pointer, an iterator) and whose type arguments
// are such (std::string, std::vector<int>). No reference, pointer, view or
// std::function.
inline bool borrowFree(QualType t, int depth = 0) {
  if (depth > 16) return false;
  t = t.getCanonicalType();
  if (t->isReferenceType() || t->isAnyPointerType() || t->isMemberPointerType()) return false;
  if (t->isArithmeticType() || t->isEnumeralType()) return true;
  if (const ArrayType* a = t->getAsArrayTypeUnsafe()) return borrowFree(a->getElementType(), depth + 1);
  const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
  if (rd == nullptr || !rd->hasDefinition()) return false;
  rd = rd->getDefinition();
  if (rd->isLambda()) return false;
  auto pointerAttr = [](const CXXRecordDecl& r) {
    if (r.hasAttr<PointerAttr>()) return true;
    const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(&r);
    return spec != nullptr && spec->getSpecializedTemplate()->getTemplatedDecl()->hasAttr<PointerAttr>();
  };
  if (pointerAttr(*rd)) return false;
  if (rd->getASTContext().getSourceManager().isInSystemHeader(rd->getLocation())) {
    std::string name = rd->getQualifiedNameAsString();
    if (name.find("iterator") != std::string::npos || name.find("Iterator") != std::string::npos ||
        name == "std::function" || name == "std::move_only_function" || name == "std::reference_wrapper" ||
        name == "std::span" || name == "std::basic_string_view")
      return false;
    if (const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(rd))
      for (const TemplateArgument& a : spec->getTemplateArgs().asArray()) {
        if (a.getKind() == TemplateArgument::Type && !borrowFree(a.getAsType(), depth + 1)) return false;
        if (a.getKind() == TemplateArgument::Pack) return false;
      }
    return true;
  }
  for (const FieldDecl* f : rd->fields())
    if (!borrowFree(f->getType(), depth + 1)) return false;
  for (const CXXBaseSpecifier& b : rd->bases())
    if (b.isVirtual() || !borrowFree(b.getType(), depth + 1)) return false;
  return true;
}

// the root's class (and its bases) holds nothing that could keep a
// borrow of a value it is given: every field is a port reference (to a
// polymorphic class) or borrow-free.
inline bool rootHoldsOnlyPorts(const CXXRecordDecl& rd, int depth = 0) {
  if (depth > 16 || !rd.hasDefinition()) return false;
  const CXXRecordDecl* def = rd.getDefinition();
  for (const FieldDecl* f : def->fields()) {
    QualType t = f->getType();
    if (t->isLValueReferenceType()) {
      const CXXRecordDecl* to = t->getPointeeType()->getAsCXXRecordDecl();
      if (to != nullptr && to->hasDefinition() && to->getDefinition()->isPolymorphic()) continue;
      return false;
    }
    if (!borrowFree(t)) return false;
  }
  for (const CXXBaseSpecifier& b : def->bases()) {
    const CXXRecordDecl* base = b.getType()->getAsCXXRecordDecl();
    if (base == nullptr || b.isVirtual() || !rootHoldsOnlyPorts(*base, depth + 1)) return false;
  }
  return true;
}

// a `const T&` parameter, T a borrow-free class or number that is not
// polymorphic, of a constructor whose class holds only ports and
// borrow-free values: the constructor can only copy or read it (a name, a
// path), so the root keeps no borrow of the argument, which is checked as
// any argument (a temporary or a literal included).
inline bool copiedValueParam(const CXXConstructorDecl& ctor, const ParmVarDecl& p) {
  QualType pt = p.getType();
  if (!pt->isLValueReferenceType() || !pt->getPointeeType().isConstQualified()) return false;
  QualType t = pt->getPointeeType();
  if (const CXXRecordDecl* rd = t->getAsCXXRecordDecl(); rd != nullptr && rd->hasDefinition() &&
                                                         rd->getDefinition()->isPolymorphic())
    return false;
  return borrowFree(t) && rootHoldsOnlyPorts(*ctor.getParent());
}

// Is v declared alone directly in the root's block or in an enclosing block
// of the same function, before the statement that holds the root? Such a
// local outlives the root (it is destroyed after the root's block ends). A
// lambda body is a boundary.
inline bool declaredBefore(const RootForm& form, const VarDecl& v) {
  ASTContext& ctx = v.getASTContext();
  const Stmt* child = form.decl;
  const Stmt* block = form.block;
  for (int depth = 0; depth < 64; ++depth) {
    if (const auto* cs = dyn_cast<CompoundStmt>(block)) {
      for (const Stmt* st : cs->body()) {
        if (st == child) break;
        if (const auto* ds = dyn_cast<DeclStmt>(st); ds != nullptr && ds->isSingleDecl() && ds->getSingleDecl() == &v)
          return true;
      }
    }
    // Up to the next enclosing statement; stop at the function or a lambda
    // (a lambda body's parent is its call operator, a declaration).
    DynTypedNodeList parents = ctx.getParents(*block);
    if (parents.size() != 1) return false;
    const Stmt* up = parents[0].get<Stmt>();
    if (up == nullptr || isa<LambdaExpr>(up)) return false;
    child = block;
    block = up;
  }
  return false;
}

// The locals passed to the constructor's reference parameters, each a named
// local declared alone before the root (declaredBefore); false when an
// argument to a reference parameter is anything else.
inline bool rootLoans(RootForm& form) {
  if (form.block == nullptr || !form.decl->isSingleDecl()) return false;
  const CXXConstructorDecl* ctor = form.construct->getConstructor();
  for (unsigned i = 0; i < form.construct->getNumArgs(); ++i) {
    if (i >= ctor->getNumParams()) return false;  // a variadic constructor
    QualType pt = ctor->getParamDecl(i)->getType();
    if (!pt->isLValueReferenceType()) continue;  // a value: checked as any argument
    if (copiedValueParam(*ctor, *ctor->getParamDecl(i))) continue;  // as a value
    const Expr* a = form.construct->getArg(i)->IgnoreParenImpCasts();  // also to a base
    const auto* dr = dyn_cast<DeclRefExpr>(a);
    const auto* lv = dr != nullptr ? dyn_cast<VarDecl>(dr->getDecl()) : nullptr;
    if (lv == nullptr || !lv->hasLocalStorage() || isa<ParmVarDecl>(lv) || lv->getType()->isReferenceType())
      return false;
    if (!declaredBefore(form, *lv)) return false;
    form.loans.push_back({lv, form.construct->getArg(i), !pt->getPointeeType().isConstQualified()});
  }
  return !form.loans.empty();
}

// STN-188: the constructor only binds its reference parameters to reference
// fields (`reader_(r)`), and uses them nowhere else, so the root keeps no
// other borrow.
inline std::optional<std::string> rootConstructorProblem(const CXXConstructorDecl& ctor) {
  const auto* def = dyn_cast_or_null<CXXConstructorDecl>(ctor.getDefinition());
  std::string name = ctor.getParent()->getNameAsString();
  if (def == nullptr || !def->isUserProvided() || def->getBody() == nullptr)
    return "the constructor of " + name + " has no definition";
  if (def->isDelegatingConstructor()) return "the constructor of " + name + " delegates";
  std::set<const ParmVarDecl*> refs;
  for (const ParmVarDecl* p : def->parameters())
    if (p->getType()->isLValueReferenceType() && !copiedValueParam(*def, *p)) refs.insert(p);
  std::set<const DeclRefExpr*> bound;
  for (const CXXCtorInitializer* in : def->inits()) {
    if (!in->isWritten() || !in->isMemberInitializer()) continue;
    const auto* dr = dyn_cast<DeclRefExpr>(in->getInit()->IgnoreParenImpCasts());
    if (dr != nullptr && in->getMember()->getType()->isLValueReferenceType() &&
        refs.contains(dyn_cast<ParmVarDecl>(dr->getDecl())))
      bound.insert(dr);
  }
  struct Uses : DynamicRecursiveASTVisitor {
    const std::set<const ParmVarDecl*>& refs;
    const std::set<const DeclRefExpr*>& bound;
    const ParmVarDecl* other = nullptr;
    Uses(const std::set<const ParmVarDecl*>& r, const std::set<const DeclRefExpr*>& b) : refs(r), bound(b) {
      ShouldVisitImplicitCode = true;
    }
    bool VisitDeclRefExpr(DeclRefExpr* d) override {
      const auto* p = dyn_cast<ParmVarDecl>(d->getDecl());
      if (p != nullptr && refs.contains(p) && !bound.contains(d) && other == nullptr) other = p;
      return true;
    }
  } uses(refs, bound);
  for (const CXXCtorInitializer* in : def->inits()) uses.TraverseStmt(const_cast<Expr*>(in->getInit()));
  uses.TraverseStmt(def->getBody());
  if (uses.other != nullptr)
    return "the constructor of " + name + " uses '" + uses.other->getNameAsString() +
           "' other than to bind a reference field";
  return std::nullopt;
}

}  // namespace pork
