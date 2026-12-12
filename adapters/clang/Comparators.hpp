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

#include <optional>
#include <string>
#include <string_view>
#include <vector>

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

// A body for which comp(x, x) holds for every x (so comp is not irreflexive):
// `true`, a <= b, a >= b, a == b, !(b < a), !(a > b) (and mirrored) between
// mirrored operands, or an `||` with such a side (`a < b || a == b`).
inline std::optional<std::string> reflexiveExpr(const clang::Expr* e, const clang::ParmVarDecl* a,
                                                const clang::ParmVarDecl* b) {
  e = e->IgnoreParenImpCasts();
  if (const auto* t = llvm::dyn_cast<clang::CXXBoolLiteralExpr>(e)) {
    if (t->getValue()) return std::string("always true");
    return std::nullopt;
  }
  if (const auto* bo = llvm::dyn_cast<clang::BinaryOperator>(e); bo != nullptr && bo->getOpcode() == clang::BO_LOr) {
    if (auto l = reflexiveExpr(bo->getLHS(), a, b)) return "an || with " + *l;
    if (auto r = reflexiveExpr(bo->getRHS(), a, b)) return "an || with " + *r;
    return std::nullopt;
  }
  const clang::Expr *l = nullptr, *r = nullptr;
  // `!(b < a)` is a <= b, `!(a > b)` too (and >= for the others).
  if (const auto* un = llvm::dyn_cast<clang::UnaryOperator>(e); un != nullptr && un->getOpcode() == clang::UO_LNot) {
    const clang::Expr* in = un->getSubExpr()->IgnoreParenImpCasts();
    bool less = false;
    if (const auto* bo = llvm::dyn_cast<clang::BinaryOperator>(in);
        bo != nullptr && (bo->getOpcode() == clang::BO_LT || bo->getOpcode() == clang::BO_GT))
      l = bo->getLHS(), r = bo->getRHS(), less = bo->getOpcode() == clang::BO_LT;
    else if (const auto* oc = llvm::dyn_cast<clang::CXXOperatorCallExpr>(in);
             oc != nullptr && oc->getNumArgs() == 2 &&
             (oc->getOperator() == clang::OO_Less || oc->getOperator() == clang::OO_Greater))
      l = oc->getArg(0), r = oc->getArg(1), less = oc->getOperator() == clang::OO_Less;
    if (l == nullptr) return std::nullopt;
    if (mirrored(l, r, a, b)) return std::string(less ? "!(a < b), that is a >= b" : "!(a > b), that is a <= b");
    if (mirrored(l, r, b, a)) return std::string(less ? "!(b < a), that is a <= b" : "!(b > a), that is a >= b");
    return std::nullopt;
  }
  std::string op;
  if (const auto* bo = llvm::dyn_cast<clang::BinaryOperator>(e)) {
    switch (bo->getOpcode()) {
      case clang::BO_LE: case clang::BO_GE: case clang::BO_EQ: break;
      default: return std::nullopt;
    }
    l = bo->getLHS(), r = bo->getRHS(), op = bo->getOpcodeStr().str();
  } else if (const auto* oc = llvm::dyn_cast<clang::CXXOperatorCallExpr>(e); oc != nullptr && oc->getNumArgs() == 2) {
    switch (oc->getOperator()) {
      case clang::OO_LessEqual: case clang::OO_GreaterEqual: case clang::OO_EqualEqual: break;
      default: return std::nullopt;
    }
    l = oc->getArg(0), r = oc->getArg(1), op = clang::getOperatorSpelling(oc->getOperator());
  } else {
    return std::nullopt;
  }
  if (!mirrored(l, r, a, b) && !mirrored(l, r, b, a)) return std::nullopt;
  return "a " + op + " b";
}

// Den egna jämförarens kropp `return E;` när E inte är en strikt svag
// ordning till formen: reflexive (above), or a != b (not asymmetric).
inline std::optional<std::string> nonStrictBody(const clang::FunctionDecl* fd) {
  if (fd == nullptr) return std::nullopt;
  if (const clang::FunctionDecl* def = fd->getDefinition()) fd = def;
  if (fd->getNumParams() != 2 || fd->getBody() == nullptr) return std::nullopt;
  const auto* body = llvm::dyn_cast<clang::CompoundStmt>(fd->getBody());
  if (body == nullptr || body->size() != 1) return std::nullopt;
  const auto* ret = llvm::dyn_cast<clang::ReturnStmt>(body->body_front());
  if (ret == nullptr || ret->getRetValue() == nullptr) return std::nullopt;
  const clang::ParmVarDecl* a = fd->getParamDecl(0);
  const clang::ParmVarDecl* b = fd->getParamDecl(1);
  const clang::Expr* e = ret->getRetValue()->IgnoreParenImpCasts();
  if (auto r = reflexiveExpr(e, a, b)) return r;
  const clang::Expr *l = nullptr, *r = nullptr;
  if (const auto* bo = llvm::dyn_cast<clang::BinaryOperator>(e); bo != nullptr && bo->getOpcode() == clang::BO_NE)
    l = bo->getLHS(), r = bo->getRHS();
  else if (const auto* oc = llvm::dyn_cast<clang::CXXOperatorCallExpr>(e);
           oc != nullptr && oc->getNumArgs() == 2 && oc->getOperator() == clang::OO_ExclaimEqual)
    l = oc->getArg(0), r = oc->getArg(1);
  if (l != nullptr && (mirrored(l, r, a, b) || mirrored(l, r, b, a))) return std::string("a != b");
  return std::nullopt;
}

inline std::optional<std::string> nonStrictClosure(const clang::CXXRecordDecl* rd);

// [alg.sorting]/2: a comparator shall not apply a non-constant function
// through the dereferenced iterator. A comparing function that takes an
// element as a non-const lvalue reference may change it: the parameter, or nothing.
inline const char* const kWritingComparator =
    ", which may change the elements it compares (STN-177, [alg.sorting])";
inline std::optional<std::string> writingParameter(const clang::FunctionDecl& f) {
  for (const clang::ParmVarDecl* p : f.parameters()) {
    clang::QualType t = p->getType();
    if (t->isLValueReferenceType() && !t.getNonReferenceType().isConstQualified())
      return "takes '" + p->getNameAsString() + "' as a non-const reference";
  }
  return std::nullopt;
}

// the call operators of a function object class as name lookup
// finds them: in the class (a `using Base::operator()` included), else in its
// bases; every instance of a template operator().
inline void callOperators(const clang::CXXRecordDecl* rd, std::vector<const clang::FunctionDecl*>& out, int depth = 0) {
  if (rd == nullptr || !rd->hasDefinition() || depth > 8) return;
  rd = rd->getDefinition();
  clang::DeclarationName name = rd->getASTContext().DeclarationNames.getCXXOperatorName(clang::OO_Call);
  bool found = false;
  for (const clang::NamedDecl* d : rd->lookup(name)) {
    found = true;
    if (const auto* u = llvm::dyn_cast<clang::UsingShadowDecl>(d)) d = u->getTargetDecl();
    if (const auto* m = llvm::dyn_cast<clang::CXXMethodDecl>(d)) out.push_back(m);
    else if (const auto* t = llvm::dyn_cast<clang::FunctionTemplateDecl>(d))
      for (const clang::FunctionDecl* spec : t->specializations()) out.push_back(spec);
  }
  if (found) return;
  for (const clang::CXXBaseSpecifier& b : rd->bases())
    callOperators(b.getType()->getAsCXXRecordDecl(), out, depth + 1);
}

// the comparing functions of a class: a lambda's call operator (every
// instance), or the call operators as name lookup finds them.
inline std::vector<const clang::FunctionDecl*> comparingFunctions(const clang::CXXRecordDecl* rd) {
  std::vector<const clang::FunctionDecl*> out;
  if (rd == nullptr || !rd->hasDefinition()) return out;
  if (rd->isLambda()) {
    if (const clang::FunctionTemplateDecl* t = rd->getDependentLambdaCallOperator()) {
      for (const clang::FunctionDecl* sp : t->specializations()) out.push_back(sp);
    } else if (const clang::CXXMethodDecl* op = rd->getLambdaCallOperator()) {
      out.push_back(op);
    }
    return out;
  }
  callOperators(rd, out);
  return out;
}

// En egen jämförare som argument: en funktion (namn eller &namn) eller ett
// objekt av en lambdas typ. Texten för skälet, eller inget.
inline std::optional<std::string> nonStrictComparator(const clang::Expr* arg) {
  const clang::Expr* e = arg->IgnoreParenImpCasts();
  if (const auto* u = llvm::dyn_cast<clang::UnaryOperator>(e); u != nullptr && u->getOpcode() == clang::UO_AddrOf)
    e = u->getSubExpr()->IgnoreParenImpCasts();
  if (const auto* dr = llvm::dyn_cast<clang::DeclRefExpr>(e))
    if (const auto* fd = llvm::dyn_cast<clang::FunctionDecl>(dr->getDecl()))
      if (auto op = nonStrictBody(fd)) return "'" + fd->getNameAsString() + "' (" + *op + ")";
  return nonStrictClosure(arg->getType().getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl());
}

// En lambdas typ vars anropsoperator är en sådan jämförare, or a
// function object class of the program with such an operator().
inline std::optional<std::string> nonStrictClosure(const clang::CXXRecordDecl* rd) {
  if (rd == nullptr) return std::nullopt;
  if (!rd->isLambda()) {
    if (!rd->hasDefinition() || rd->getASTContext().getSourceManager().isInSystemHeader(rd->getLocation()))
      return std::nullopt;
    std::vector<const clang::FunctionDecl*> ops;
    callOperators(rd, ops);
    for (const clang::FunctionDecl* m : ops)
      if (auto op = nonStrictBody(m)) {
        const auto* cls = llvm::cast<clang::CXXRecordDecl>(m->getDeclContext());
        return "'" + cls->getQualifiedNameAsString() + "::operator()' (" + *op + ")";
      }
    return std::nullopt;
  }
  const clang::CXXMethodDecl* call = rd->getLambdaCallOperator();
  if (call == nullptr) return std::nullopt;
  if (const clang::FunctionTemplateDecl* t = call->getDescribedFunctionTemplate()) {
    for (const clang::FunctionDecl* spec : t->specializations())
      if (auto op = nonStrictBody(spec)) return "a lambda (" + *op + ")";
    return std::nullopt;
  }
  if (auto op = nonStrictBody(call)) return "a lambda (" + *op + ")";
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
// std::priority_queue<T, C, Compare>, std::flat_set/flat_multiset<K, Compare>,
// std::flat_map/flat_multimap<K, V, Compare>.
inline int orderingArgument(const std::string& tmpl) {
  if (tmpl == "std::set" || tmpl == "std::multiset" || tmpl == "std::flat_set" || tmpl == "std::flat_multiset")
    return 1;
  if (tmpl == "std::map" || tmpl == "std::multimap" || tmpl == "std::priority_queue" || tmpl == "std::flat_map" ||
      tmpl == "std::flat_multimap")
    return 2;
  return -1;
}

}  // namespace pork
