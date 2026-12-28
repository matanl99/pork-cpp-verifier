#pragma once

#include <algorithm>

// STN-177: jämförare som inte är en strikt svag ordning ([alg.sorting]) där
// standarden kräver en: <=, >=, == och != är aldrig irreflexiva eller ingen
// ordning alls, så behållaren eller algoritmen är odefinierad oavsett värden.
// Standardens egna funktionsobjekt, och egna jämförare (en funktion eller
// lambda) vars kropp bara är `return a <= b;` (>=, ==, !=), också med samma
// medlem på båda sidor (`a.x <= b.x`): comp(a, a) är då sann, så den är inte
// irreflexiv. Andra egna jämförare prövas inte.

#include <clang/AST/DeclCXX.h>
#include <clang/AST/DeclFriend.h>
#include <clang/AST/Expr.h>
#include <clang/AST/ExprCXX.h>
#include <clang/AST/Stmt.h>
#include <clang/AST/DeclTemplate.h>
#include <clang/AST/Type.h>
#include "Lookup.hpp"
#include "LibraryOrigin.hpp"

#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace pork {

// The operator with its operands swapped: `b <= a` is `a >= b`.
inline std::string turned(const std::string& op) {
  if (op == "<=") return ">=";
  if (op == ">=") return "<=";
  if (op == "<") return ">";
  if (op == ">") return "<";
  return op;  // ==, !=
}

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
  // `y >= x` with the parameters (x, y) is a <= b: the operands say which.
  return "a " + (mirrored(l, r, a, b) ? op : turned(op)) + " b";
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

// the classes whose values an ordering compares by their own operator<:
// the type itself (std::min(a, b)), the pointee of a pointer, the value_type
// of an iterator or a range, the element of a C array (a range too), and the
// members of std::pair, std::tuple, std::optional and std::variant (compared
// member by member). Only classes of the program, not std's.
inline void orderedClasses(clang::QualType t, std::vector<const clang::CXXRecordDecl*>& out, int depth = 0) {
  if (t.isNull() || depth > 4) return;
  t = t.getNonReferenceType().getCanonicalType();
  if (t->isPointerType()) return orderedClasses(t->getPointeeType(), out, depth + 1);
  if (const clang::ArrayType* at = t->getAsArrayTypeUnsafe())
    return orderedClasses(at->getElementType(), out, depth + 1);
  const clang::CXXRecordDecl* rd = t->getAsCXXRecordDecl();
  if (rd == nullptr || !rd->hasDefinition()) return;
  rd = rd->getDefinition();
  if (pork::library::projectDeclaration(*rd)) {
    if (!rd->isLambda() && std::find(out.begin(), out.end(), rd) == out.end()) out.push_back(rd);
    return;
  }
  std::string name = rd->getQualifiedNameAsString();
  if (name == "std::pair" || name == "std::tuple" || name == "std::optional" || name == "std::variant") {
    if (const auto* spec = llvm::dyn_cast<clang::ClassTemplateSpecializationDecl>(rd))
      for (const clang::TemplateArgument& a : spec->getTemplateArgs().asArray()) {
        if (a.getKind() == clang::TemplateArgument::Type) orderedClasses(a.getAsType(), out, depth + 1);
        else if (a.getKind() == clang::TemplateArgument::Pack)
          for (const clang::TemplateArgument& p : a.pack_elements())
            if (p.getKind() == clang::TemplateArgument::Type) orderedClasses(p.getAsType(), out, depth + 1);
      }
    return;
  }
  clang::IdentifierInfo& vt = rd->getASTContext().Idents.get("value_type");
  for (const clang::NamedDecl* d : rd->lookup(&vt))
    if (const auto* td = llvm::dyn_cast<clang::TypedefNameDecl>(d)) return orderedClasses(td->getUnderlyingType(), out, depth + 1);
}

// the operator< (or, for std::greater, operator>) that compares two
// values of a class of the program: a member (also from a base), a free
// function in the class's namespace or a friend, taking the class on both
// sides; else a user-written operator<=> the comparison is rewritten to.
// A defaulted operator<=> compares the members and gives none.
inline std::vector<const clang::FunctionDecl*> userOrdering(const clang::CXXRecordDecl* rd, bool greater = false) {
  std::vector<const clang::FunctionDecl*> out;
  if (rd == nullptr || !rd->hasDefinition()) return out;
  rd = rd->getDefinition();
  clang::ASTContext& ctx = rd->getASTContext();
  const clang::CXXRecordDecl* canon = rd->getCanonicalDecl();
  auto isClass = [&](clang::QualType t) {
    const clang::CXXRecordDecl* r = t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl();
    return r != nullptr && (r->getCanonicalDecl() == canon || (r->hasDefinition() && rd->isDerivedFrom(r)));
  };
  auto take = [&](const clang::NamedDecl* d) {
    if (const auto* u = llvm::dyn_cast<clang::UsingShadowDecl>(d)) d = u->getTargetDecl();
    std::vector<const clang::FunctionDecl*> fs;
    if (const auto* f = llvm::dyn_cast<clang::FunctionDecl>(d)) fs.push_back(f);
    else if (const auto* t = llvm::dyn_cast<clang::FunctionTemplateDecl>(d))
      for (const clang::FunctionDecl* sp : t->specializations()) fs.push_back(sp);
    for (const clang::FunctionDecl* f : fs) {
      if (f->isDefaulted()) continue;
      if (const auto* m = llvm::dyn_cast<clang::CXXMethodDecl>(f); m != nullptr && objectMember(m)) {
        if (f->getNumParams() == 1 && isClass(f->getParamDecl(0)->getType())) out.push_back(f);
      } else if (f->getNumParams() == 2 && isClass(f->getParamDecl(0)->getType()) &&
                 isClass(f->getParamDecl(1)->getType())) {
        out.push_back(f);
      }
    }
  };
  auto collect = [&](clang::OverloadedOperatorKind op) {
    clang::DeclarationName name = ctx.DeclarationNames.getCXXOperatorName(op);
    const clang::CXXRecordDecl* cls = rd;
    for (int depth = 0; cls != nullptr && depth < 8; ++depth) {
      bool found = false;
      for (const clang::NamedDecl* d : cls->lookup(name)) found = true, take(d);
      if (found || cls->getNumBases() != 1) break;
      const clang::CXXRecordDecl* b = cls->bases_begin()->getType()->getAsCXXRecordDecl();
      cls = b != nullptr && b->hasDefinition() ? b->getDefinition() : nullptr;
    }
    // The class and its bases: their friends and their namespaces (as
    // argument-dependent lookup finds a free operator).
    std::vector<const clang::CXXRecordDecl*> classes{rd};
    rd->forallBases([&](const clang::CXXRecordDecl* b) {
      classes.push_back(b);
      return true;
    });
    std::vector<const clang::DeclContext*> spaces;
    for (const clang::CXXRecordDecl* c : classes) {
      if (c->hasDefinition())
        for (const clang::FriendDecl* f : c->getDefinition()->friends())
          if (const clang::NamedDecl* d = f->getFriendDecl(); d != nullptr && d->getDeclName() == name) take(d);
      const clang::DeclContext* ns = c->getDeclContext();
      while (ns != nullptr && !ns->isFileContext()) ns = ns->getParent();
      if (ns != nullptr && std::find(spaces.begin(), spaces.end(), ns) == spaces.end()) spaces.push_back(ns);
    }
    for (const clang::DeclContext* ns : spaces)
      for (const clang::NamedDecl* d : ns->lookup(name)) take(d);
  };
  collect(greater ? clang::OO_Greater : clang::OO_Less);
  if (out.empty()) collect(clang::OO_Spaceship);
  std::sort(out.begin(), out.end());
  out.erase(std::unique(out.begin(), out.end()), out.end());
  return out;
}

// a member ordering operator whose body is only `return m OP o.m;` (or
// `o.m OP m`) with OP one of <=, >=, == and !=: x OP x holds for it, as for
// a two-parameter comparator (STN-177).
inline std::optional<std::string> nonStrictMember(const clang::FunctionDecl* fd) {
  const auto* m = llvm::dyn_cast_or_null<clang::CXXMethodDecl>(fd);
  if (m == nullptr || !objectMember(m) || m->getNumParams() != 1) return std::nullopt;
  if (const clang::FunctionDecl* def = m->getDefinition()) fd = def;
  const auto* body = llvm::dyn_cast_or_null<clang::CompoundStmt>(fd->getBody());
  if (body == nullptr || body->size() != 1) return std::nullopt;
  const auto* ret = llvm::dyn_cast<clang::ReturnStmt>(body->body_front());
  if (ret == nullptr || ret->getRetValue() == nullptr) return std::nullopt;
  const auto* bo = llvm::dyn_cast<clang::BinaryOperator>(ret->getRetValue()->IgnoreParenImpCasts());
  if (bo == nullptr) return std::nullopt;
  std::string op;
  switch (bo->getOpcode()) {
    case clang::BO_LE: op = "<="; break;
    case clang::BO_GE: op = ">="; break;
    case clang::BO_EQ: op = "=="; break;
    case clang::BO_NE: op = "!="; break;
    default: return std::nullopt;
  }
  const clang::ParmVarDecl* other = fd->getParamDecl(0);
  auto field = [&](const clang::Expr* x, bool self) -> const clang::ValueDecl* {
    const auto* me = llvm::dyn_cast<clang::MemberExpr>(x->IgnoreParenImpCasts());
    if (me == nullptr) return nullptr;
    const clang::Expr* base = me->getBase()->IgnoreParenImpCasts();
    if (self ? llvm::isa<clang::CXXThisExpr>(base)
             : (llvm::isa<clang::DeclRefExpr>(base) && llvm::cast<clang::DeclRefExpr>(base)->getDecl() == other))
      return me->getMemberDecl();
    return nullptr;
  };
  const clang::ValueDecl* l = field(bo->getLHS(), true);
  const clang::ValueDecl* r = field(bo->getRHS(), false);
  bool swapped = l == nullptr || l != r;  // `o.m OP m`: other is b, *this is a
  if (swapped) l = field(bo->getLHS(), false), r = field(bo->getRHS(), true);
  if (l != nullptr && l == r) return "a " + (swapped ? turned(op) : op) + " b";
  return std::nullopt;
}

// an operator that orders is like a comparator, and a member one
// also must not change the object it is called on.
inline std::optional<std::string> writingOrdering(const clang::FunctionDecl& f) {
  if (const auto* m = llvm::dyn_cast<clang::CXXMethodDecl>(&f); m != nullptr && objectMember(m) && !m->isConst())
    return std::string("is not const");
  return writingParameter(f);
}

// how a class's ordering operator is named in a reason or an assumption.
inline std::string orderingName(const clang::FunctionDecl& f) {
  std::string op = f.getNameAsString();
  if (const auto* m = llvm::dyn_cast<clang::CXXMethodDecl>(&f)) return "'" + m->getParent()->getQualifiedNameAsString() + "::" + op + "'";
  return "'" + op + "' of " + f.getParamDecl(0)->getType().getNonReferenceType().getUnqualifiedType().getAsString(
                                   f.getASTContext().getPrintingPolicy());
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
    if (!rd->hasDefinition() || pork::library::systemDeclaration(*rd))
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

// [alg.unique], [alg.is.permutation], [list.ops]: a predicate of
// std::unique, unique_copy, is_permutation and list::unique shall be an
// equivalence relation. A body `return E;` that is never one: `false`, or
// a comparison of the two operands other than a == b (a < b, a > b and
// a != b are irreflexive; a <= b and a >= b are not symmetric), also
// negated (`!(a == b)`). The text for the reason, or nothing.
inline std::optional<std::string> nonEquivalenceBody(const clang::FunctionDecl* fd) {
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
  if (const auto* t = llvm::dyn_cast<clang::CXXBoolLiteralExpr>(e); t != nullptr && !t->getValue())
    return std::string("always false");
  // `!(x OP y)` is the negated comparison: !(a == b) is a != b, !(b < a)
  // is a <= b (as STN-177 reads a sort's comparator).
  bool negated = false;
  if (const auto* un = llvm::dyn_cast<clang::UnaryOperator>(e); un != nullptr && un->getOpcode() == clang::UO_LNot) {
    negated = true;
    e = un->getSubExpr()->IgnoreParenImpCasts();
  }
  const clang::Expr *l = nullptr, *r = nullptr;
  std::string op;
  if (const auto* bo = llvm::dyn_cast<clang::BinaryOperator>(e); bo != nullptr && bo->isComparisonOp() &&
                                                                 bo->getOpcode() != clang::BO_Cmp) {
    l = bo->getLHS(), r = bo->getRHS(), op = bo->getOpcodeStr().str();
  } else if (const auto* oc = llvm::dyn_cast<clang::CXXOperatorCallExpr>(e); oc != nullptr && oc->getNumArgs() == 2) {
    switch (oc->getOperator()) {
      case clang::OO_Less: case clang::OO_Greater: case clang::OO_LessEqual: case clang::OO_GreaterEqual:
      case clang::OO_EqualEqual: case clang::OO_ExclaimEqual: break;
      default: return std::nullopt;
    }
    l = oc->getArg(0), r = oc->getArg(1), op = clang::getOperatorSpelling(oc->getOperator());
  } else {
    return std::nullopt;
  }
  bool swapped = false;
  if (mirrored(l, r, b, a)) swapped = true;
  else if (!mirrored(l, r, a, b)) return std::nullopt;
  std::string written = (negated ? "!(" : "") + std::string(swapped ? "b " : "a ") + op + (swapped ? " a" : " b") +
                        (negated ? ")" : "");
  if (negated) {
    static const std::map<std::string, std::string> opposite = {{"<", ">="}, {">", "<="}, {"<=", ">"},
                                                                {">=", "<"}, {"==", "!="}, {"!=", "=="}};
    op = opposite.at(op);
  }
  if (swapped) op = turned(op);
  // a == b may be one; every other comparison of the two is not (<, >, !=
  // are irreflexive; <=, >= are not symmetric).
  if (op == "==") return std::nullopt;
  std::string as = "a " + op + " b";
  return written == as ? as : written + ", that is " + as;
}

// A lambda type, or a function object class of the program, whose call
// operator has such a body.
inline std::optional<std::string> nonEquivalenceClosure(const clang::CXXRecordDecl* rd) {
  if (rd == nullptr) return std::nullopt;
  if (!rd->isLambda()) {
    if (!rd->hasDefinition() || pork::library::systemDeclaration(*rd)) return std::nullopt;
    std::vector<const clang::FunctionDecl*> ops;
    callOperators(rd, ops);
    for (const clang::FunctionDecl* m : ops)
      if (auto op = nonEquivalenceBody(m)) {
        const auto* cls = llvm::cast<clang::CXXRecordDecl>(m->getDeclContext());
        return "'" + cls->getQualifiedNameAsString() + "::operator()' (" + *op + ")";
      }
    return std::nullopt;
  }
  const clang::CXXMethodDecl* call = rd->getLambdaCallOperator();
  if (call == nullptr) return std::nullopt;
  if (const clang::FunctionTemplateDecl* t = call->getDescribedFunctionTemplate()) {
    for (const clang::FunctionDecl* spec : t->specializations())
      if (auto op = nonEquivalenceBody(spec)) return "a lambda (" + *op + ")";
    return std::nullopt;
  }
  if (auto op = nonEquivalenceBody(call)) return "a lambda (" + *op + ")";
  return std::nullopt;
}

// The predicate argument arg, when it is never an equivalence relation: a
// function (a name or &name) or an object of a lambda or program class
// with such a body, or std::less, std::greater, std::less_equal,
// std::greater_equal or std::not_equal_to (<T>, <> or std::ranges::).
inline std::optional<std::string> nonEquivalencePredicate(const clang::Expr* arg) {
  const clang::Expr* e = arg->IgnoreParenImpCasts();
  if (const auto* u = llvm::dyn_cast<clang::UnaryOperator>(e); u != nullptr && u->getOpcode() == clang::UO_AddrOf)
    e = u->getSubExpr()->IgnoreParenImpCasts();
  if (const auto* dr = llvm::dyn_cast<clang::DeclRefExpr>(e))
    if (const auto* fd = llvm::dyn_cast<clang::FunctionDecl>(dr->getDecl()))
      if (auto op = nonEquivalenceBody(fd)) return "'" + fd->getNameAsString() + "' (" + *op + ")";
  clang::QualType t = arg->getType().getNonReferenceType();
  const clang::CXXRecordDecl* rd = t.getCanonicalType()->getAsCXXRecordDecl();
  if (rd == nullptr) return std::nullopt;
  if (auto c = nonEquivalenceClosure(rd)) return c;
  std::string name = rd->getQualifiedNameAsString();
  for (std::string_view bad : {"less", "greater", "less_equal", "greater_equal", "not_equal_to"})
    if (name == "std::" + std::string(bad) || name == "std::ranges::" + std::string(bad))
      return t.getUnqualifiedType().getAsString(rd->getASTContext().getPrintingPolicy());
  return std::nullopt;
}

// The std functions whose predicate shall be an equivalence relation
// ([alg.unique], [alg.is.permutation], [list.ops]).
inline bool equivalenceAlgorithm(const std::string& name) {
  static const std::set<std::string> names = {
      "std::unique",         "std::unique_copy",         "std::is_permutation", "std::ranges::unique",
      "std::ranges::unique_copy", "std::ranges::is_permutation", "std::list::unique", "std::forward_list::unique",
      "std::__cxx11::list::unique"};
  return names.contains(name);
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
