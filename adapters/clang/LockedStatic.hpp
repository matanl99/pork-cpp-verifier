#pragma once

// STN-238 (experiment): an object of a self-locking class with static
// storage, and a function that only hands out a reference to one
// (`static T& instance() { static T t; return t; }`).

#include <clang/AST/Decl.h>
#include <clang/AST/DeclCXX.h>
#include <clang/AST/Expr.h>
#include <clang/AST/ExprCXX.h>
#include <clang/AST/RecursiveASTVisitor.h>
#include <clang/AST/Stmt.h>
#include <clang/AST/DeclTemplate.h>
#include <clang/Basic/SourceManager.h>

#include <functional>
#include <string>

namespace pork {
namespace localcheck {
const clang::FieldDecl* selfLockingMutexOf(const clang::CXXRecordDecl& decl);  // LocalCheck.cpp
}

// A value through which the library could call the program's code: a
// function, a pointer to one, a pointer to a member, a closure, a
// std::function or another callable class of the program's.
inline bool mayCarryCode(clang::QualType t) {
  using namespace clang;
  t = t.getCanonicalType().getNonReferenceType();
  if (t->isFunctionType() || t->isMemberPointerType()) return true;
  if (t->isPointerType()) {
    QualType to = t->getPointeeType();
    return to->isFunctionType() || to->isVoidType() || mayCarryCode(to);
  }
  if (const auto* at = dyn_cast<ArrayType>(t.getTypePtr())) return mayCarryCode(at->getElementType());
  if (t->isArithmeticType() || t->isEnumeralType() || t->isNullPtrType()) return false;
  return true;  // any class: not followed
}

// An initializer that runs none of the program's code. Only: literals,
// arithmetic and enum constants (constexpr), and calls of the library's
// functions and constructors whose arguments are such expressions of
// arithmetic or enum type or string literals. Nothing that could carry code
// reaches the library (`std::invoke(f)`, also with f a constexpr pointer).
inline bool libraryOnlyInit(const clang::Stmt* s) {
  using namespace clang;
  if (s == nullptr) return true;
  if (isa<LambdaExpr, CXXNewExpr, CXXThrowExpr, StmtExpr, CXXThisExpr, UnaryExprOrTypeTraitExpr>(s))
    return isa<UnaryExprOrTypeTraitExpr>(s);
  const auto* e = dyn_cast<Expr>(s);
  if (e == nullptr) return false;
  if (isa<StringLiteral>(e->IgnoreParenImpCasts())) return true;
  if (const auto* dr = dyn_cast<DeclRefExpr>(e)) {
    const auto* v = dyn_cast<VarDecl>(dr->getDecl());
    QualType t = v != nullptr ? v->getType().getCanonicalType() : QualType();
    return v != nullptr && v->isConstexpr() && (t->isArithmeticType() || t->isEnumeralType());
  }
  const SourceManager* sm = nullptr;
  const FunctionDecl* fd = nullptr;
  if (const auto* c = dyn_cast<CallExpr>(e)) {
    fd = c->getDirectCallee();
    if (fd == nullptr || isa<CXXMemberCallExpr>(c) || isa<CXXOperatorCallExpr>(c)) return false;
    sm = &fd->getASTContext().getSourceManager();
    if (!sm->isInSystemHeader(fd->getLocation())) return false;
    for (const Expr* a : c->arguments())
      if (!libraryOnlyInit(a)) return false;
    return true;
  }
  if (const auto* c = dyn_cast<CXXConstructExpr>(e)) {
    fd = c->getConstructor();
    if (fd == nullptr || !fd->getASTContext().getSourceManager().isInSystemHeader(fd->getLocation())) return false;
    for (const Expr* a : c->arguments())
      if (!libraryOnlyInit(a)) return false;
    return true;
  }
  // Everything else is an operand of arithmetic or enum type (or a
  // conversion, a temporary, a braced list around one).
  if (!isa<ImplicitCastExpr, ParenExpr, MaterializeTemporaryExpr, CXXBindTemporaryExpr, ExprWithCleanups, InitListExpr,
           CXXDefaultArgExpr, CXXFunctionalCastExpr, CXXStaticCastExpr, ConstantExpr, CXXStdInitializerListExpr>(e) &&
      mayCarryCode(e->getType()))
    return false;
  if (const auto* d = dyn_cast<CXXDefaultArgExpr>(e)) return libraryOnlyInit(d->getExpr());
  for (const Stmt* k : e->children())
    if (!libraryOnlyInit(k)) return false;
  return true;
}

// The library's classes whose default constructor builds nothing but
// what its template arguments name (a comparator, a hash, an allocator,
// the members of a pair): no element, no call of the program's code.
inline bool knownDefaultConstructed(const std::string& name) {
  static const char* const names[] = {
      "std::vector", "std::deque", "std::list", "std::forward_list", "std::map", "std::multimap", "std::set",
      "std::multiset", "std::unordered_map", "std::unordered_multimap", "std::unordered_set",
      "std::unordered_multiset", "std::basic_string", "std::optional", "std::unique_ptr", "std::shared_ptr",
      "std::weak_ptr", "std::mutex", "std::pair", "std::tuple", "std::array", "std::less", "std::greater",
      "std::equal_to", "std::hash", "std::allocator", "std::char_traits", "std::default_delete"};
  for (const char* n : names)
    if (name == n) return true;
  return false;
}

// Default construction of a T runs none of the program's code.
inline bool defaultConstructionRunsNoProgramCode(clang::QualType t, const clang::ASTContext& ctx, unsigned depth = 0) {
  using namespace clang;
  if (depth > 12) return false;
  t = t.getCanonicalType();
  if (t->isReferenceType()) return false;
  if (const auto* at = ctx.getAsArrayType(t)) return defaultConstructionRunsNoProgramCode(ctx.getBaseElementType(at), ctx, depth + 1);
  const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
  if (rd == nullptr) return true;  // a scalar: nothing runs
  if (!rd->hasDefinition()) return false;
  rd = rd->getDefinition();
  if (rd->isUnion() || rd->isLambda()) return false;
  if (rd->hasTrivialDefaultConstructor()) return true;
  if (ctx.getSourceManager().isInSystemHeader(rd->getLocation())) {
    const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(rd);
    std::string name = spec != nullptr ? spec->getSpecializedTemplate()->getQualifiedNameAsString()
                                       : rd->getQualifiedNameAsString();
    if (!knownDefaultConstructed(name)) return false;
    if (spec == nullptr) return true;
    std::function<bool(const TemplateArgument&)> ok = [&](const TemplateArgument& a) {
      if (a.getKind() == TemplateArgument::Type) return defaultConstructionRunsNoProgramCode(a.getAsType(), ctx, depth + 1);
      if (a.getKind() == TemplateArgument::Pack) {
        for (const TemplateArgument& k : a.pack_elements())
          if (!ok(k)) return false;
        return true;
      }
      return a.getKind() == TemplateArgument::Integral;
    };
    for (const TemplateArgument& a : spec->getTemplateArgs().asArray())
      if (!ok(a)) return false;
    return true;
  }
  // A class of the program's: no constructor written by the program runs,
  // and every base and field is built the same way.
  for (const CXXConstructorDecl* c : rd->ctors())
    if (c->isDefaultConstructor() && (c->isUserProvided() || c->isDeleted())) return false;
  if (rd->isPolymorphic()) return false;
  for (const CXXBaseSpecifier& b : rd->bases())
    if (!defaultConstructionRunsNoProgramCode(b.getType(), ctx, depth + 1)) return false;
  for (const FieldDecl* f : rd->fields()) {
    if (f->hasInClassInitializer()) {
      if (!libraryOnlyInit(f->getInClassInitializer())) return false;
      continue;
    }
    QualType ft = f->getType().getCanonicalType();
    if (const auto* at = ctx.getAsArrayType(ft)) ft = ctx.getBaseElementType(at);
    if (ft->getAsCXXRecordDecl() == nullptr) return false;  // a scalar without initializer: no value
    if (!defaultConstructionRunsNoProgramCode(ft, ctx, depth + 1)) return false;
  }
  return true;
}

// `static T t;` whose construction runs none of the program's code. The
// first call then initializes t without coming back to the function it is
// in ([stmt.dcl]/3: that is undefined).
inline bool libraryOnlyDefaultConstruction(const clang::VarDecl& def, const clang::CXXRecordDecl& rd) {
  using namespace clang;
  const Expr* init = def.getInit();
  if (const auto* w = dyn_cast_or_null<ExprWithCleanups>(init)) init = w->getSubExpr();
  const auto* ce = dyn_cast_or_null<CXXConstructExpr>(init);
  if (ce == nullptr || ce->getNumArgs() != 0) return false;
  const CXXConstructorDecl* ctor = ce->getConstructor();
  if (ctor == nullptr || ctor->getParent()->getCanonicalDecl() != rd.getCanonicalDecl()) return false;
  return defaultConstructionRunsNoProgramCode(def.getType(), rd.getASTContext());
}

// Every access to the state of such an object goes through a member
// function that locks, and no loan into the state leaves the lock, so two
// functions that reach it are as two threads that share it.
// Initialization: constant (no code runs at start or at the first call: no
// order between translation units, no initialization that reaches itself),
// or, for a static local, a default construction that runs only the
// library's code at the first call (thread-safe, [stmt.dcl]/3).
// Destruction: at program exit, by the class's implicit destructor. A use
// after that (from the destructor of another object with static storage,
// from an exit handler) is outside what the verdict covers, as the
// assumption says.
inline bool lockedStaticObject(const clang::VarDecl& vd) {
  using namespace clang;
  if (vd.hasLocalStorage() || vd.getTLSKind() != VarDecl::TLS_None) return false;
  QualType t = vd.getType();
  if (t->isReferenceType() || t.isConstQualified() || t.isVolatileQualified()) return false;
  const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
  if (rd == nullptr || localcheck::selfLockingMutexOf(*rd) == nullptr) return false;
  rd = rd->getDefinition();
  const VarDecl* def = vd.getDefinition();
  if (def == nullptr || def->isInvalidDecl() || def->getType()->isDependentType()) return false;
  if (def->getInit() == nullptr || def->getInit()->isValueDependent()) return false;
  if (const CXXDestructorDecl* d = rd->getDestructor(); d != nullptr && d->isUserProvided()) return false;
  if (def->hasConstantInitialization()) return true;
  // The first call builds it: only where the compiler guards that against
  // two threads ([stmt.dcl]/3; not with -fno-threadsafe-statics).
  return def->isStaticLocal() && vd.getASTContext().getLangOpts().ThreadsafeStatics &&
         libraryOnlyDefaultConstruction(*def, *rd);
}

// Its fields have destructors, which run at program exit: the verdict
// holds for uses before that.
inline bool destroyedAtExit(const clang::VarDecl& vd) {
  return vd.getType().isDestructedType() != clang::QualType::DK_none;
}

// `e` names such an object: the variable itself, or a static data member.
inline const clang::VarDecl* lockedStaticRef(const clang::Expr* e) {
  using namespace clang;
  if (e == nullptr) return nullptr;
  e = e->IgnoreParenImpCasts();
  const VarDecl* vd = nullptr;
  if (const auto* dr = dyn_cast<DeclRefExpr>(e)) vd = dyn_cast<VarDecl>(dr->getDecl());
  else if (const auto* m = dyn_cast<MemberExpr>(e)) vd = dyn_cast<VarDecl>(m->getMemberDecl());
  return vd != nullptr && lockedStaticObject(*vd) ? vd : nullptr;
}

// A function with a visible body, not a member function of an object, that
// returns `T&` for a self-locking T and whose every return names one
// object of that kind. The variable, or null.
inline const clang::VarDecl* lockedAccessor(const clang::FunctionDecl& fd) {
  using namespace clang;
  const FunctionDecl* def = nullptr;
  if (!fd.hasBody(def) || def == nullptr) return nullptr;
  if (const auto* md = dyn_cast<CXXMethodDecl>(def); md != nullptr && !md->isStatic()) return nullptr;
  QualType ret = def->getReturnType();
  if (!ret->isLValueReferenceType() || ret->getPointeeType().isConstQualified() ||
      ret->getPointeeType().isVolatileQualified())
    return nullptr;
  struct Returns : RecursiveASTVisitor<Returns> {
    const VarDecl* one = nullptr;
    bool ok = true, any = false;
    bool TraverseLambdaExpr(LambdaExpr*) { return true; }
    bool VisitReturnStmt(ReturnStmt* r) {
      const VarDecl* vd = lockedStaticRef(r->getRetValue());
      if (vd == nullptr || (one != nullptr && one->getCanonicalDecl() != vd->getCanonicalDecl())) ok = false;
      one = vd;
      any = true;
      return true;
    }
  } v;
  v.TraverseStmt(def->getBody());
  return v.ok && v.any ? v.one : nullptr;
}

// A call of such a function.
inline const clang::VarDecl* lockedAccessorCall(const clang::Expr* e) {
  using namespace clang;
  if (e == nullptr) return nullptr;
  const auto* call = dyn_cast<CallExpr>(e->IgnoreParenImpCasts());
  if (call == nullptr || isa<CXXMemberCallExpr>(call) || isa<CXXOperatorCallExpr>(call)) return nullptr;
  const FunctionDecl* fd = call->getDirectCallee();
  return fd != nullptr ? lockedAccessor(*fd) : nullptr;
}

}  // namespace pork
