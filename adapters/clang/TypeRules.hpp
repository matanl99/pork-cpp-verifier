// Stone's type rules: which types are value types, loan values, object
// types and owners (STN-14, STN-39, STN-63, STN-88, STN-106 ...). Used by the
// rules of LocalCheck and by the facts it gathers for other functions.
#pragma once

#include "ConditionWait.hpp"
#include "Atomics.hpp"
#include "CObservingArray.hpp"
#include "LibraryOrigin.hpp"
#include "VectorTypes.hpp"
#include "MutableLambda.hpp"
#include <set>

#include "FunctionPointer.hpp"
#include "LocalCheck.hpp"
#include "Lookup.hpp"

#include "Assert.hpp"
#include "Comparators.hpp"
#include "TemplateArgs.hpp"
#include "LoanCheck.hpp"
#include "OwningField.hpp"
#include "PlainAggregate.hpp"
#include "ViewType.hpp"

#include "Span.hpp"
#include "StdOutput.hpp"
#include "PortArray.hpp"

#include "Assumptions.hpp"
#include "PorkHeader.hpp"

#include <clang/AST/DynamicRecursiveASTVisitor.h>

#include <functional>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace pork {
// STN-257: the field is marked PORK_TRUSTED.
inline bool trustedField(const clang::FieldDecl& f) { return hasAnnotation(f, Annotation::trusted); }

// STN-257: why the class cannot vouch for the trusted field f, or nothing:
// f is private and named (by a member access or a pointer to the member)
// only in the bodies of PORK_TRUSTED member functions: not elsewhere in
// their declarations, not in a static member's or another field's
// initializer, not in a lambda or a local class in them, not by a friend or
// by a member of a nested class that is not trusted; every constructor
// that is not deleted is trusted, or f has an initializer; the copy and
// move constructors and assignments are deleted or trusted, none of them
// implicit and usable (it would copy the handle); a destructor written in
// the class is trusted.
inline std::optional<std::string> whyNotTrustedField(const clang::FieldDecl& f, const clang::CXXRecordDecl& rd) {
  using namespace clang;
  if (f.getAccess() != AS_private) return std::string("it is not private");
  if (!rd.friends().empty()) return std::string("the class has friends");
  auto trusted = [](const FunctionDecl& fd) { return hasAnnotation(fd, Annotation::trusted); };
  auto name = [](const FunctionDecl& fd) { return "'" + fd.getQualifiedNameAsString() + "'"; };
  // Where f is named: a function that is not trusted, or a lambda or a
  // local class inside a trusted one.
  struct Uses : DynamicRecursiveASTVisitor {
    const FieldDecl* field = nullptr;
    const Stmt* skip = nullptr;  // a body searched on its own
    unsigned nested = 0;
    bool TraverseStmt(Stmt* st) override {
      return st != nullptr && st == skip ? true : DynamicRecursiveASTVisitor::TraverseStmt(st);
    }
    bool found = false, inNested = false;
    bool TraverseLambdaExpr(LambdaExpr* l) override {
      ++nested;
      bool r = DynamicRecursiveASTVisitor::TraverseLambdaExpr(l);
      --nested;
      return r;
    }
    bool TraverseCXXRecordDecl(CXXRecordDecl* d) override {
      ++nested;
      bool r = DynamicRecursiveASTVisitor::TraverseCXXRecordDecl(d);
      --nested;
      return r;
    }
    void named() {
      found = true;
      inNested = inNested || nested != 0;
    }
    bool VisitMemberExpr(MemberExpr* m) override {
      if (m->getMemberDecl() == field) named();
      return true;
    }
    // `&C::f`, a pointer to the member: `this->*(&C::f)` names it too.
    bool VisitDeclRefExpr(DeclRefExpr* d) override {
      if (d->getDecl() == field) named();
      return true;
    }
  };
  std::function<std::optional<std::string>(const CXXRecordDecl&)> scan =
      [&](const CXXRecordDecl& r) -> std::optional<std::string> {
    for (const Decl* d : r.decls()) {
      if (const auto* inner = dyn_cast<CXXRecordDecl>(d); inner != nullptr && !inner->isImplicit()) {
        if (inner->hasDefinition() && !inner->getDefinition()->friends().empty())
          return "the nested class '" + inner->getNameAsString() + "' has friends";
        if (inner->hasDefinition())
          if (auto w = scan(*inner->getDefinition())) return w;
        continue;
      }
      auto names = [&](const Decl* x) {
        Uses u;
        u.field = &f;
        u.TraverseDecl(const_cast<Decl*>(x));
        return u;
      };
      auto namesIn = [&](const Expr* e) {
        Uses u;
        u.field = &f;
        u.TraverseStmt(const_cast<Expr*>(e));
        return u.found;
      };
      const FunctionDecl* fd = nullptr;
      if (const auto* t = dyn_cast<FunctionTemplateDecl>(d)) fd = t->getTemplatedDecl();
      else fd = dyn_cast<FunctionDecl>(d);
      if (fd == nullptr) {
        // Anything else in the class (a static member and its initializer,
        // also one defined outside, another field's initializer, an alias
        // or static_assert): only the bodies of trusted member functions
        // may name the field.
        const auto* vd = dyn_cast<VarDecl>(d);
        const VarDecl* vdef = vd != nullptr ? vd->getDefinition() : nullptr;
        if (names(d).found || (vdef != nullptr && vdef != vd && names(vdef).found)) {
          const auto* nd = dyn_cast<NamedDecl>(d);
          return (nd != nullptr && !nd->getName().empty() ? "'" + nd->getQualifiedNameAsString() + "'"
                                                          : std::string("a declaration in the class")) +
                 " names it outside a PORK_TRUSTED member function";
        }
        continue;
      }
      const FunctionDecl* def = nullptr;
      fd->hasBody(def);
      // A default argument is evaluated by the caller, also for a trusted
      // function.
      for (const FunctionDecl* x : {fd, def})
        if (x != nullptr)
          for (const ParmVarDecl* p : x->parameters())
            if (p->hasDefaultArg() && !p->hasUnparsedDefaultArg() && !p->hasUninstantiatedDefaultArg() &&
                namesIn(p->getDefaultArg()))
              return "a default argument of " + name(*fd) + " names it";
      // The rest of the declaration outside the body: the template's
      // parameters and their defaults, the types (`decltype(&C::f)`), a
      // trailing requires clause, also on an out-of-line definition.
      for (const FunctionDecl* x : {fd, def}) {
        if (x == nullptr) continue;
        Uses u;
        u.field = &f;
        u.skip = def != nullptr ? def->getBody() : nullptr;
        const Decl* whole = x->getDescribedFunctionTemplate() != nullptr
                                ? static_cast<const Decl*>(x->getDescribedFunctionTemplate())
                                : x;
        u.TraverseDecl(const_cast<Decl*>(whole));
        if (u.found) return "the declaration of " + name(*fd) + " names it outside its body";
      }
      if (def == nullptr) continue;
      Uses u = names(def);
      if (!u.found) continue;
      if (!trusted(*fd)) return name(*fd) + " names it and is not PORK_TRUSTED";
      if (u.inNested) return "a lambda or local class in " + name(*fd) + " names it";
    }
    return std::nullopt;
  };
  if (auto w = scan(rd)) return w;
  const bool hasInit = f.hasInClassInitializer();
  for (const CXXConstructorDecl* c : rd.ctors()) {
    if (c->isDeleted() || c->isCopyOrMoveConstructor()) continue;
    if (c->isImplicit()) {
      if (!hasInit) return std::string("the implicit default constructor leaves it unset");
      continue;
    }
    if (!trusted(*c) && !hasInit) return name(*c) + " is not PORK_TRUSTED and it has no initializer";
  }
  if (rd.needsImplicitDefaultConstructor() && !hasInit)
    return std::string("the implicit default constructor leaves it unset");
  const CXXMethodDecl *copyCtor = nullptr, *moveCtor = nullptr, *copyAssign = nullptr, *moveAssign = nullptr;
  for (const CXXConstructorDecl* c : rd.ctors()) {
    if (c->isCopyConstructor()) copyCtor = c;
    if (c->isMoveConstructor()) moveCtor = c;
  }
  for (const CXXMethodDecl* m : rd.methods()) {
    if (m->isCopyAssignmentOperator()) copyAssign = m;
    if (m->isMoveAssignmentOperator()) moveAssign = m;
  }
  // Not declared yet (clang declares an implicit member where it is used):
  // implicit and usable by the rules of [class.copy].
  const bool userCopy = rd.hasUserDeclaredCopyConstructor(), userCopyAssign = rd.hasUserDeclaredCopyAssignment(),
             userMove = rd.hasUserDeclaredMoveConstructor(), userMoveAssign = rd.hasUserDeclaredMoveAssignment(),
             userDtor = rd.hasUserDeclaredDestructor();
  if (copyCtor == nullptr && !userMove && !userMoveAssign && !rd.defaultedCopyConstructorIsDeleted())
    return std::string("the implicit copy constructor copies it");
  if (copyAssign == nullptr && !userMove && !userMoveAssign) return std::string("the implicit copy assignment copies it");
  if (moveCtor == nullptr && !userCopy && !userCopyAssign && !userMoveAssign && !userDtor &&
      !rd.defaultedMoveConstructorIsDeleted())
    return std::string("the implicit move constructor copies it");
  if (moveAssign == nullptr && !userCopy && !userCopyAssign && !userMove && !userDtor)
    return std::string("the implicit move assignment copies it");
  for (auto [m, what] : {std::pair<const CXXMethodDecl*, const char*>{copyCtor, "copy constructor"},
                         {moveCtor, "move constructor"},
                         {copyAssign, "copy assignment"},
                         {moveAssign, "move assignment"}}) {
    if (m == nullptr || m->isDeleted() || trusted(*m)) continue;
    if (m->isImplicit() || m->isDefaulted())
      return std::string("the ") + (m->isImplicit() ? "implicit " : "defaulted ") + what + " copies it";
    return name(*m) + " is not PORK_TRUSTED";
  }
  if (const CXXDestructorDecl* d = rd.getDestructor(); d != nullptr && d->isUserProvided() && !trusted(*d))
    return name(*d) + " is not PORK_TRUSTED";
  return std::nullopt;
}

// What a field is to the type rules, by its declaration and type alone
// (TypeRules::fieldKind). Each rule that walks the fields of a class
// switches on it, so a new kind shows every place that must decide on it.
// Whether a reference is a context reference (STN-53: to a value type) is
// not part of it: that asks whyNotValue, which records assumptions, and
// is asked where the rule needs it.
enum class FieldKind {
  trusted,        // marked PORK_TRUSTED (STN-257)
  portReference,  // I& or const I& of an interface (STN-51)
  portArray,      // std::array<std::reference_wrapper<I>, N> (STN-51)
  pointer,        // owning (STN-106), observing (STN-172) or neither
  reference,      // any other lvalue reference: a context reference (STN-53) or a loan field (STN-158)
  iterator,       // a std::vector iterator in a class of the program
  other,          // judged by its type (whyNotFieldType); an rvalue reference too
};

}  // namespace pork

namespace pork::localcheck {

using namespace clang;

// Ett delobjekt: en direkt bas eller ett fält, i initieringsordning (P-c i
// docs/stone_model.md). Allt som handlar om initiering, värdetyper,
// destruktorer och `hasFields` går genom subobjects(): en ny sorts delobjekt
// blir en ändring på ett ställe.
struct Subobject {
  const CXXBaseSpecifier* base = nullptr;  // eller
  const FieldDecl* field = nullptr;
  QualType type() const { return base != nullptr ? base->getType() : field->getType(); }
};
std::vector<Subobject> subobjects(const CXXRecordDecl& rd);
bool hasFields(QualType t);
std::optional<std::string> repeatedBase(const CXXRecordDecl& rd);

bool sharedOwnership(const std::string& tmpl);
bool sharedOwnerTemplate(const std::string& tmpl);
// STN-238: the mutex of a self-locking class, if any.
const FieldDecl* selfLockingMutexOf(const CXXRecordDecl& decl);
std::string withoutTemplateArgs(const std::string& qn);
std::string assumptionClass(const CXXRecordDecl& rd, const std::string& tmpl);

class TypeRules {
 public:
  bool trustsFunction(const std::string& qualified) const { return trust_.trustsFunction(qualified); }
  const TrustList& trust() const { return trust_; }
  void assume(const std::string& what) { assumed_.insert(what); }
  // `type X`, med klassens alias som etikett när det finns ett (std::string).
  static Assumption typeAssumption(const CXXRecordDecl& rd, const std::string& tmpl) {
    std::string cls = assumptionClass(rd, tmpl);
    return Assumption("type " + tmpl, cls == tmpl ? "" : cls);
  }
  // STN-79: summaries/std.txt markerar funktionen med `calls`.
  bool callsNow(const std::string& qualified) const {
    return summaries_ != nullptr && summaries_->callsNow(qualified);
  }
  // STN-177: summaries/std.txt marks the function with `orders`.
  bool ordersBy(const std::string& qualified) const {
    return summaries_ != nullptr && summaries_->ordersBy(qualified);
  }
  // STN-189: summaries/std.txt marks the function with `reads`.
  bool readsThrough(const std::string& qualified) const {
    return summaries_ != nullptr && summaries_->readsThrough(qualified);
  }
  TypeRules(const ASTContext& ctx, const TrustList& trust, Assumptions& assumed,
            const LoanSummaries* summaries = nullptr)
      : ctx_(ctx), policy_(ctx.getPrintingPolicy()), trust_(trust), assumed_(assumed), summaries_(summaries) {
    policy_.SuppressTagKeyword = true;  // "Holder", inte "struct Holder"
  }

  std::string typeName(QualType t) const { return t.getAsString(policy_); }

  // nullopt = värdetyp. Annars en (ev. tom) förklaring som läggs efter typnamnet.
  //
  // Värdetyper: heltal (inkl. bool och char), flyttal, enum, structar enligt
  // recordReason och betrodda typer. Inte volatile, pekare, referenser, arrayer.
  std::optional<std::string> whyNotValue(QualType t) {
    if (t.isNull()) return "";
    QualType c = t.getCanonicalType();
    if (c.isVolatileQualified()) return "";
    if (const auto* b = dyn_cast<BuiltinType>(c.getTypePtr()))
      // std::nullptr_t has one value and points at nothing.
      return (b->isInteger() || b->isFloatingPoint() || b->isNullPtrType()) ? std::nullopt
                                                                            : std::optional<std::string>("");
    if (c->isEnumeralType()) return std::nullopt;
    if (const auto* v = vectorType(c)) {  // STN-269
      if (auto r = vectorReason(*v, ctx_)) return " (" + *r + ")";
      return std::nullopt;
    }
    if (const CXXRecordDecl* rd = c->getAsCXXRecordDecl()) {
      if (auto r = recordReason(*rd)) {
        // The way to the union is told once, by the outermost type: a walk
        // that is under way only asks whether a type is a value type (two
        // library types that reach each other would otherwise start new
        // walks without end).
        if (!innerWalk_ && (r->ends_with(" is a union") || r->find(" is a union)") != std::string::npos ||
                            r->find(", which holds a union (") != std::string::npos))
          if (auto inner = libraryInnerCause(*rd)) return " (" + *inner + ")";
        return " (" + *r + ")";
      }
      return std::nullopt;
    }
    // A struct or union of C is a RecordDecl but not a CXXRecordDecl.
    if (const RecordDecl* rd = c->getAsRecordDecl()) {
      if (rd->isUnion()) {  // STN-268
        if (auto r = scalarUnionReason(*rd)) return " (" + *r + ")";
        return std::nullopt;
      }
      if (auto r = cStructReason(*rd)) return " (" + *r + ")";
      return std::nullopt;
    }
    return "";
  }

  // STN-268: why a union of the program is not a scalar union, or nullopt.
  // Its members are scalars (integer, bool, character, enum, floating), or
  // structs and classes without bases whose special members are trivial
  // and whose fields are all such members, or arrays T[N] of those; its own
  // special members are implicit or defaulted, and it has no other member
  // function. A union of the library is judged as before (" is a union").
  std::optional<std::string> scalarUnionReason(const RecordDecl& decl) {
    const RecordDecl* rd = decl.getDefinition();
    auto nameOf = [](const RecordDecl& r) {
      if (const TypedefNameDecl* td = r.getTypedefNameForAnonDecl()) return td->getNameAsString();
      std::string tag = r.getNameAsString();
      return tag.empty() ? std::string("the unnamed union") : tag;
    };
    std::string name = nameOf(rd != nullptr ? *rd : decl);
    if (rd == nullptr) return name + " is incomplete";
    const bool cxx = isa<CXXRecordDecl>(rd);
    const std::string rule = cxx ? " (STN-268; std::variant holds such alternatives)" : " (STN-268)";
    if (const auto* c = dyn_cast<CXXRecordDecl>(rd)) {
      for (const CXXMethodDecl* m : c->methods()) {
        if (m->isImplicit()) continue;
        const bool special = isa<CXXConstructorDecl>(m) || isa<CXXDestructorDecl>(m) ||
                             m->isCopyAssignmentOperator() || m->isMoveAssignmentOperator();
        if (!special) return name + " has the member function '" + m->getNameAsString() + "'" + rule;
        if (m->isUserProvided())
          return name + " has a user-provided " +
                 (isa<CXXConstructorDecl>(m) ? std::string("constructor")
                  : isa<CXXDestructorDecl>(m) ? std::string("destructor")
                                              : std::string("assignment operator")) +
                 rule;
      }
      if (c->getDescribedClassTemplate() != nullptr || c->isDependentContext()) return name + " is a template" + rule;
    }
    for (const FieldDecl* f : rd->fields()) {
      std::string member = f->getNameAsString().empty() ? std::string("an unnamed member") : "member '" + f->getNameAsString() + "'";
      if (f->isBitField()) return member + " of " + name + " is a bit-field" + rule;
      if (auto w = scalarMemberReason(f->getType(), 0)) return member + " of " + name + " " + *w + rule;
    }
    return std::nullopt;
  }

  // STN-268: why t is no scalar member of a union ("is a pointer"), or
  // nullopt.
  std::optional<std::string> scalarMemberReason(QualType t, unsigned depth) {
    if (depth > 8) return std::string("is nested too deeply");
    if (t->isReferenceType()) return std::string("is a reference");
    QualType c = t.getCanonicalType();
    if (c.isVolatileQualified()) return std::string("is volatile");
    if (c->isAtomicType()) return std::string("is _Atomic");
    if (const auto* a = ctx_.getAsConstantArrayType(c)) {
      if (a->getSize().isZero()) return std::string("is an array of length 0");
      if (auto w = scalarMemberReason(a->getElementType(), depth + 1)) return "is an array whose element " + *w;
      return std::nullopt;
    }
    if (c->isArrayType()) return std::string("is an array without a constant length");
    if (c->isAnyPointerType() || c->isMemberPointerType()) return std::string("is a pointer");
    if (const auto* b = dyn_cast<BuiltinType>(c.getTypePtr()))
      return b->isInteger() || b->isFloatingPoint() ? std::nullopt
                                                    : std::optional<std::string>("has type " + typeName(t));
    if (c->isEnumeralType()) return std::nullopt;
    const RecordDecl* rd = c->getAsRecordDecl();
    if (rd == nullptr) return "has type " + typeName(t);
    if (rd->isUnion()) return "is a union";
    if (pork::library::systemDeclaration(*rd)) return "has the library type " + typeName(t);
    if ((rd = rd->getDefinition()) == nullptr) return "has the incomplete type " + typeName(t);
    if (const auto* cx = dyn_cast<CXXRecordDecl>(rd)) {
      if (cx->getNumBases() != 0) return "has type " + typeName(t) + ", which has a base";
      if (!cx->isTrivial()) return "has type " + typeName(t) + ", whose special members are not all trivial";
    }
    for (const FieldDecl* f : rd->fields()) {
      if (f->isBitField()) return "has type " + typeName(t) + ", whose field '" + f->getNameAsString() + "' is a bit-field";
      if (auto w = scalarMemberReason(f->getType(), depth + 1))
        return "has type " + typeName(t) + ", whose field '" + f->getNameAsString() + "' " + *w;
    }
    return std::nullopt;
  }

  // STN-260: a complete struct of C is a value type when every field is a
  // value type, an owned array of them, or an observing pointer field
  // (`const T *`, STN-172; a handle `const struct E *`, STN-181). The forms
  // not decided yet are rejected, each named: bit-fields, flexible array
  // members, anonymous members, packed structs, _Atomic, volatile, other
  // pointer fields and union fields. A pointer field whose target reaches
  // the struct is a graph and rejected before its target is judged, so the
  // walk ends.
  std::optional<std::string> cStructReason(const RecordDecl& decl) {
    const RecordDecl* rd = decl.getDefinition();
    // `typedef struct { ... } T;` is named by its typedef. A struct with
    // neither a tag nor a typedef (`struct { int *p; } in;`) is the field's
    // type, which the reason around this one has just named with its place.
    auto nameOf = [](const RecordDecl& r) {
      if (const TypedefNameDecl* td = r.getTypedefNameForAnonDecl()) return td->getNameAsString();
      std::string tag = r.getNameAsString();
      return tag.empty() ? std::string("the unnamed struct") : tag;
    };
    std::string name = nameOf(rd != nullptr ? *rd : decl);
    if (rd == nullptr) return name + " is incomplete";
    if (rd->hasAttr<PackedAttr>() || rd->hasAttr<MaxFieldAlignmentAttr>())
      return name + " is packed (STN-260)";
    for (const FieldDecl* f : rd->fields()) {
      QualType t = f->getType();
      // STN-268: an anonymous scalar union's members are fields of the
      // struct.
      if (f->isAnonymousStructOrUnion() && t->isUnionType()) {
        if (auto w = scalarUnionReason(*t->getAsRecordDecl())) return name + " has an anonymous union member: " + *w;
        continue;
      }
      if (f->isAnonymousStructOrUnion()) return name + " has an anonymous struct member (STN-260)";
      std::string field = "field '" + f->getNameAsString() + "' of " + name;
      if (f->isBitField()) return field + " is a bit-field (STN-260)";
      if (t->isIncompleteArrayType()) return field + " is a flexible array member (STN-260)";
      if (t->isAtomicType()) return field + " is _Atomic (STN-260)";
      QualType inner = t;
      while (const auto* a = ctx_.getAsArrayType(inner)) inner = a->getElementType();
      if (inner.isVolatileQualified()) return field + " is volatile (STN-260)";
      if (inner->isAtomicType()) return field + " is _Atomic (STN-260)";
      if (inner->isPointerType()) {
        // A fixed array of observing pointers (`const struct E *p[2]`):
        // each element is such a field, all of them the place p[*].
        if (t->isArrayType()) {
          const auto* a = ctx_.getAsConstantArrayType(t);
          if (a == nullptr || a->getSize() == 0 || !a->getElementType()->isPointerType())
            return field + " is an array of pointers other than `const T *p[N]` (STN-260)";
          if (auto w = whyNotCObservingField(a->getElementType(), *rd)) return field + ", an array whose element" + *w;
          continue;
        }
        if (auto w = whyNotCObservingField(t, *rd)) return field + *w;
        continue;
      }
      if (inner->isUnionType()) {  // STN-268
        if (auto w = scalarUnionReason(*inner->getAsRecordDecl())) return field + " is a union: " + *w;
        continue;
      }
      auto w = t->isConstantArrayType() ? whyNotOwnedArray(t) : whyNotValue(t);
      if (w) return field + " has type " + typeName(t) + *w;
    }
    return std::nullopt;
  }

  // A library type (one declared in a system header) that is no value type
  // for a union it holds inside, out of the program's sight: std::streampos
  // is std::fpos<__mbstate_t>, and __mbstate_t holds a union. The reason
  // says first what the type holds and then the way there, so that the line
  // starts near the user's code: "std::fpos<__mbstate_t>, which holds a
  // union (not supported in Stone; inside it: template argument __mbstate_t
  // of std::fpos<__mbstate_t>, field '__value' of __mbstate_t)". nullopt
  // when the type is the program's, or no union is reached through library
  // types only. A pointer or a reference the program gives as a template
  // argument (std::vector<int*>) keeps its own reason.
  std::optional<std::string> libraryInnerCause(const CXXRecordDecl& rd) {
    if (!inSystemHeader(rd)) return std::nullopt;
    std::vector<std::string> path;
    std::set<const CXXRecordDecl*> seen;
    Assumptions assumed = assumed_;  // the walk assumes nothing
    innerWalk_ = true;
    bool found = unionInside(rd, path, seen);
    innerWalk_ = false;
    assumed_ = std::move(assumed);
    if (!found || path.empty()) return std::nullopt;
    std::string way;
    for (const std::string& step : path) way += (way.empty() ? "" : ", ") + step;
    return recordName(rd) + ", which holds a union (not supported in Stone; inside it: " + way + ")";
  }

  static bool inSystemHeader(const CXXRecordDecl& rd) {
    return pork::library::systemDeclaration(rd);
  }

  // Whether a union makes the library type `rd` no value type, through its
  // template arguments, bases and fields that are library types; `path`
  // gets the steps there. A trusted type (std::optional, whose payload is a
  // union) is not looked into: its own fields are no reason.
  bool unionInside(const CXXRecordDecl& rd, std::vector<std::string>& path, std::set<const CXXRecordDecl*>& seen) {
    const CXXRecordDecl* def = rd.getDefinition();
    if (def == nullptr || !inSystemHeader(*def) || !seen.insert(def->getCanonicalDecl()).second) return false;
    if (const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(def);
        spec != nullptr &&
        trust_.types.contains(withoutTemplateArgs(spec->getSpecializedTemplate()->getQualifiedNameAsString())))
      return false;
    std::string name = recordName(*def);
    auto through = [&](QualType t, std::string step) {
      const CXXRecordDecl* inner = t.getCanonicalType()->getAsCXXRecordDecl();
      if (inner == nullptr || !whyNotValue(t.getCanonicalType())) return false;
      path.push_back(std::move(step));
      if (inner->isUnion() || unionInside(*inner, path, seen)) return true;
      path.pop_back();
      return false;
    };
    if (const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(def))
      for (const TemplateArgument& a : spec->getTemplateArgs().asArray())
        if (a.getKind() == TemplateArgument::Type &&
            through(a.getAsType(), "template argument " + typeName(a.getAsType()) + " of " + name))
          return true;
    for (const CXXBaseSpecifier& b : def->bases())
      if (through(b.getType(), "base " + typeName(b.getType()) + " of " + name)) return true;
    for (const FieldDecl* f : def->fields())
      if (through(f->getType(), "field '" + f->getNameAsString() + "' of " + name)) return true;
    return false;
  }

  bool isValueType(QualType t) { return !whyNotValue(t); }

  // a polymorphic class whose own object may be a local variable, a
  // temporary or a return value: its dynamic type is its static type, so its
  // calls are ordinary calls. It is an object type (STN-50) with a virtual
  // destructor or final, and every field, in it and its bases, is a value
  // type (no port or context reference). A copy stays rejected (STN-8), so
  // nothing is sliced.
  bool polymorphicValue(QualType t) {
    const CXXRecordDecl* rd = t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl();
    if (rd == nullptr || t.getCanonicalType().isVolatileQualified() || !rd->hasDefinition()) return false;
    rd = rd->getDefinition();
    if (!rd->isPolymorphic() || rd->isAbstract() || objectReason(*rd)) return false;
    const CXXDestructorDecl* d = rd->getDestructor();
    if (!rd->hasAttr<FinalAttr>() && (d == nullptr || !d->isVirtual())) return false;
    std::vector<const CXXRecordDecl*> todo{rd};
    while (!todo.empty()) {
      const CXXRecordDecl* c = todo.back();
      todo.pop_back();
      if (pork::library::systemDeclaration(*c)) return false;
      for (const FieldDecl* f : c->fields())
        if (whyNotValue(f->getType())) return false;
      for (const CXXBaseSpecifier& b : c->bases()) {
        const CXXRecordDecl* base = b.getType()->getAsCXXRecordDecl();
        if (base == nullptr || !base->hasDefinition() || b.isVirtual()) return false;
        todo.push_back(base->getDefinition());
      }
    }
    return true;
  }

  // STN-190: std::future<T> (libstdc++ declares it in std).
  // libstdc++ declares wait() and valid() in its base std::__basic_future.
  static bool isFutureRecord(const CXXRecordDecl* rd) {
    const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(rd);
    if (spec == nullptr) return false;
    std::string n = spec->getSpecializedTemplate()->getQualifiedNameAsString();
    return n == "std::future" || n == "std::__basic_future";
  }
  // STN-190: a type whose value may borrow (a pointer, a reference, a type
  // marked [[gsl::Pointer]] such as std::span or an iterator), also inside a
  // template argument or a field: the task would share what it borrows.
  // At any depth: a record already being looked at further up adds nothing
  // on a second visit (its fields and bases are looked at there), so a
  // class that names itself through a CRTP base (`struct S :
  // Printable<S>`) ends the search (TypeSearch).
  bool borrows(QualType t) {
    TypeSearch search;
    return borrows(t, search);
  }
  // STN-250: whether a value of t may change thread: be copied or moved to
  // another thread, or lent to it exclusively (to write). nullopt, or why
  // not, to follow ", which may not change thread". Derived: a value type
  // that borrows nothing reaches nothing but itself, and is bound to no
  // thread.
  std::optional<std::string> whyNotSend(QualType t) {
    // const changes nothing here; volatile stays (not a value type).
    t = t.getNonReferenceType().getCanonicalType();
    t.removeLocalConst();
    if (auto w = whyNotValue(t)) return ": it is not a value type" + *w;
    if (borrows(t)) return ": it borrows, and the other thread would reach what it borrows";
    return std::nullopt;
  }
  // STN-250: whether an object of type t may be shared: read by several
  // threads at once through const access. nullopt, or why not, to follow
  // ", which may not be shared". Derived: a value type has no mutable
  // member (STN-2), so a const access changes nothing another thread reads,
  // and if it borrows nothing it reaches nothing that may change.
  std::optional<std::string> whyNotSync(QualType t) {
    // const changes nothing here; volatile stays (not a value type).
    t = t.getNonReferenceType().getCanonicalType();
    t.removeLocalConst();
    if (auto w = whyNotValue(t)) return ": it is not a value type" + *w;
    if (borrows(t)) return ": it borrows, and the threads would reach what it borrows through it";
    return std::nullopt;
  }
  // A search through a type at any depth: `open` holds the classes being
  // looked at further up, with their depth (one met again adds nothing
  // there), `done` the answers already known, so a class met many times is
  // looked at once. `low` is the smallest depth of an open class an answer
  // relied on, as a lowlink in Tarjan's search for strongly connected
  // components: a "no" that relied on a class further up holds only inside
  // the search of that class and is not kept. One that relied only on the
  // class itself (a CRTP base `struct S : Tag<S>`) is final once the class
  // is closed, and is kept.
  struct TypeSearch {
    static constexpr std::size_t none = std::numeric_limits<std::size_t>::max();
    std::map<const CXXRecordDecl*, std::size_t> open;
    std::map<const CXXRecordDecl*, bool> done;
    std::size_t low = none;
  };
  bool borrows(QualType t, TypeSearch& search) {
    t = t.getCanonicalType();
    if (t->isPointerType() || t->isReferenceType() || t->isMemberPointerType()) return true;
    if (const auto* a = t->getAsArrayTypeUnsafe()) return borrows(a->getElementType(), search);
    const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
    if (rd == nullptr || !rd->hasDefinition()) return false;
    rd = rd->getDefinition();
    if (isGslPointerRecord(*rd)) return true;
    return searchClass(*rd, search, [&](QualType sub) { return borrows(sub, search); });
  }
  // STN-109: whether a value of t may give write access to what it borrows:
  // a pointer or reference to non-const, a view whose element access is not
  // const (std::span<int>, an iterator), or a class with such a field or
  // base. std::span<const T>, std::string_view, a `const T&` field and a
  // const_iterator give only reads.
  bool borrowsWritable(QualType t) {
    TypeSearch search;
    return borrowsWritable(t, search);
  }
  bool borrowsWritable(QualType t, TypeSearch& search) {
    t = t.getCanonicalType();
    if (t->isMemberPointerType()) return true;
    if (t->isPointerType() || t->isReferenceType()) return !t->getPointeeType().isConstQualified();
    if (const auto* a = t->getAsArrayTypeUnsafe()) return borrowsWritable(a->getElementType(), search);
    const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
    if (rd == nullptr || !rd->hasDefinition()) return false;
    rd = rd->getDefinition();
    if (isGslPointerRecord(*rd)) return !pork::library::systemDeclaration(*rd) || !constElementAccess(*rd);
    return searchClass(*rd, search, [&](QualType sub) { return borrowsWritable(sub, search); });
  }
  // The template arguments of rd, and for a class of the program its
  // fields (STN-106 a: an owning field carries the loans of what it owns)
  // and bases: whether `part` holds for one of them.
  template <class Part>
  bool searchClass(const CXXRecordDecl& rd, TypeSearch& search, Part part) {
    if (auto it = search.done.find(&rd); it != search.done.end()) return it->second;
    const std::size_t depth = search.open.size();
    if (auto [it, fresh] = search.open.emplace(&rd, depth); !fresh) {
      search.low = std::min(search.low, it->second);
      return false;
    }
    const std::size_t outerLow = std::exchange(search.low, TypeSearch::none);
    bool out = false;
    if (const auto* s = dyn_cast<ClassTemplateSpecializationDecl>(&rd))
      for (QualType a : typeArguments(*s))  // a pack too: std::tuple<long*>
        out = out || part(a);
    if (!out && pork::library::projectDeclaration(rd)) {
      for (const FieldDecl* f : rd.fields()) {
        QualType ft = f->getType();
        if (ft->isPointerType() && owning_.owning(f)) ft = ft->getPointeeType();
        out = out || part(ft);
      }
      for (const CXXBaseSpecifier& b : rd.bases()) out = out || part(b.getType());
    }
    search.open.erase(&rd);
    // Relied on nothing further up: final. Otherwise the class further up
    // gives the answer, and this one is worked out again from outside.
    const bool final = search.low >= depth;
    if (out || final) search.done.emplace(&rd, out);
    search.low = std::min(final ? TypeSearch::none : search.low, outerLow);
    return out;
  }
  // A std view or iterator whose element access (operator*, or operator[]
  // when it has no operator*) gives a const reference or a value.
  static bool constElementAccess(const CXXRecordDecl& rd) {
    const CXXMethodDecl* access = nullptr;
    for (OverloadedOperatorKind k : {OO_Star, OO_Subscript}) {
      for (const CXXMethodDecl* m : rd.methods())
        if (m->getOverloadedOperator() == k && (k != OO_Star || m->getNumParams() == 0)) access = m;
      if (access != nullptr) break;
    }
    if (access == nullptr) return false;
    QualType r = access->getReturnType();
    return !r->isReferenceType() || r->getPointeeType().isConstQualified();
  }
  static bool isFutureType(QualType t) { return isFutureRecord(t.getCanonicalType()->getAsCXXRecordDecl()); }
  // STN-211: std::stop_token, which a std::jthread hands its function.
  static bool isStopToken(QualType t) {
    const CXXRecordDecl* rd = t.isNull() ? nullptr : t.getCanonicalType()->getAsCXXRecordDecl();
    return rd != nullptr && rd->getQualifiedNameAsString() == "std::stop_token" &&
           pork::library::systemDeclaration(*rd);
  }

  // a closure whose every capture is a copy of a value type (no
  // reference, no `this`) and whose call operator is const (not mutable): it
  // owns its state like a struct of those values, so it is a value type
  // (`auto make_adder(int n) { return [n](int x) { return x + n; }; }`).
  // `*this` captures a copy of the current object ([expr.prim.lambda.capture]),
  // a field of the closure like `[c = *this]`; the fields are checked below.
  bool valueClosure(const CXXRecordDecl& rd) {
    if (!rd.isLambda()) return false;
    for (const LambdaCapture& c : rd.captures()) {
      if (c.capturesThis() && c.getCaptureKind() == LCK_StarThis) continue;
      if (c.capturesThis() || c.capturesVLAType() || !c.capturesVariable() || c.getCaptureKind() != LCK_ByCopy)
        return false;
    }
    for (const FieldDecl* f : rd.fields())
      if (f->getType()->isReferenceType() || whyNotValue(f->getType())) return false;
    const CXXMethodDecl* op = rd.getLambdaCallOperator();
    if (op == nullptr) return false;
    // STN-218: with an explicit object parameter the body changes no copy
    // it captured unless self is a non-const reference (with captures).
    if (op->isExplicitObjectMemberFunction()) {
      QualType self = op->getParamDecl(0)->getType();
      return rd.capture_size() == 0 || !self->isReferenceType() || self.getNonReferenceType().isConstQualified();
    }
    return !mutableCallOperator(*op);
  }

  // STN-199: a specialization of std::function.
  static bool stdFunction(QualType t) {
    const auto* rd = dyn_cast_or_null<ClassTemplateSpecializationDecl>(t.getCanonicalType()->getAsCXXRecordDecl());
    return rd != nullptr && rd->getQualifiedNameAsString() == "std::function" &&
           pork::library::systemDeclaration(*rd);
  }

  // a closure whose captures are references or copies of values,
  // with a const call operator, and at least one reference.
  bool borrowingClosure(const CXXRecordDecl& rd) {
    if (!rd.isLambda() || valueClosure(rd)) return false;
    for (const LambdaCapture& c : rd.captures())
      if (c.capturesThis() || c.capturesVLAType() || !c.capturesVariable()) return false;
    for (const FieldDecl* f : rd.fields())
      if (whyNotValue(f->getType().getNonReferenceType())) return false;
    const CXXMethodDecl* op = rd.getLambdaCallOperator();
    return op != nullptr && op->isConst();
  }

  // STN-225: the shape of a closure that fd may return: written in fd, a
  // borrowing closure, not generic, whose call operator returns a value
  // type. Checker::readOnlyLambda adds that the body writes nothing it
  // captures, so a call only reads through the captures. The loan model
  // follows the returned closure as an object with reference fields: it
  // borrows what the captures refer to.
  bool returnedClosure(const CXXRecordDecl& rd, const FunctionDecl* fd = nullptr) {
    if (!borrowingClosure(rd) || rd.isGenericLambda()) return false;
    if (fd != nullptr && !fd->Encloses(rd.getDeclContext())) return false;
    const CXXMethodDecl* op = rd.getLambdaCallOperator();
    if (op == nullptr || op->isExplicitObjectMemberFunction()) return false;
    QualType r = op->getReturnType();
    return r->isVoidType() || (!r->isReferenceType() && !r->isPointerType() && !whyNotValue(r) && !borrows(r));
  }

  // a polymorphic base B that a std::unique_ptr<B> may own: a virtual
  // destructor (delete through B is defined, [expr.delete]/3), no virtual
  // bases, not in a system header, every field in it and its bases a value
  // type. B may be abstract. What the pointer owns is a class D made by
  // make_unique<D> and converted to unique_ptr<B>; that conversion requires D
  // to be a polymorphic value (polymorphicValue, checked in LocalCheck).
  bool polymorphicBase(QualType t) {
    const CXXRecordDecl* rd = t.getCanonicalType()->getAsCXXRecordDecl();
    if (rd == nullptr || t.getCanonicalType().isVolatileQualified() || !rd->hasDefinition()) return false;
    rd = rd->getDefinition();
    const CXXDestructorDecl* d = rd->getDestructor();
    if (!rd->isPolymorphic() || d == nullptr || !d->isVirtual()) return false;
    std::vector<const CXXRecordDecl*> todo{rd};
    while (!todo.empty()) {
      const CXXRecordDecl* c = todo.back();
      todo.pop_back();
      if (pork::library::systemDeclaration(*c)) return false;
      for (const FieldDecl* f : c->fields())
        if (whyNotValue(f->getType())) return false;
      for (const CXXBaseSpecifier& b : c->bases()) {
        const CXXRecordDecl* base = b.getType()->getAsCXXRecordDecl();
        if (base == nullptr || !base->hasDefinition() || b.isVirtual()) return false;
        todo.push_back(base->getDefinition());
      }
    }
    return true;
  }

  // Lånar resultatet av ett std-anrop bara objektet (eller första argumentet
  // för en fri funktion)? Enligt std-sammanfattningarna (summaries/std.txt):
  // effekterna access, writeAccess och insert. Utan sammanfattningar: nej.
  // STN-74: tar anropet en position eller ett intervall (summaries/std.txt)?
  std::pair<bool, bool> positionArgs(const FunctionDecl& fd) const {
    if (summaries_ == nullptr) return {false, false};
    LoanRule rule = libraryRule(*summaries_, &fd);
    return {rule.position, rule.range};
  }

  // STN-35, [range.iota.view]: std::ranges::iota_view<I, B> with I an
  // integer (not bool) and B an integer or std::unreachable_sentinel_t
  // (`iota_view(4)`, no bound). Its elements are values, and stepping them
  // runs no code of the program.
  static bool integerIotaView(const CXXRecordDecl* rd) {
    const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(rd);
    if (spec == nullptr || !pork::library::systemDeclaration(*spec) ||
        spec->getSpecializedTemplate()->getQualifiedNameAsString() != "std::ranges::iota_view" ||
        spec->getTemplateArgs().size() != 2)
      return false;
    auto integer = [](const TemplateArgument& a) {
      return a.getKind() == TemplateArgument::Type && a.getAsType()->isIntegerType() &&
             !a.getAsType()->isBooleanType();
    };
    const TemplateArgument& b = spec->getTemplateArgs()[1];
    const CXXRecordDecl* unreachable = b.getKind() == TemplateArgument::Type ? b.getAsType()->getAsCXXRecordDecl() : nullptr;
    return integer(spec->getTemplateArgs()[0]) &&
           (integer(b) || (unreachable != nullptr && pork::library::systemDeclaration(*unreachable) &&
                           unreachable->getQualifiedNameAsString() == "std::unreachable_sentinel_t"));
  }

  // A member of std::ranges::view_interface<D> with D such an iota_view
  // ([view.interface]): front, back, empty, operator bool and operator[]
  // give a value computed from the view's bounds and change nothing.
  static bool iotaInterfaceRead(const CXXMethodDecl& md) {
    const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(md.getParent());
    if (spec == nullptr || !pork::library::systemDeclaration(*spec) ||
        spec->getSpecializedTemplate()->getQualifiedNameAsString() != "std::ranges::view_interface" ||
        spec->getTemplateArgs().size() != 1 || spec->getTemplateArgs()[0].getKind() != TemplateArgument::Type ||
        !integerIotaView(spec->getTemplateArgs()[0].getAsType()->getAsCXXRecordDecl()))
      return false;
    if (isa<CXXConversionDecl>(md)) return md.getReturnType()->isBooleanType();
    if (md.getOverloadedOperator() == OO_Subscript) return true;
    if (md.getIdentifier() == nullptr) return false;
    const llvm::StringRef n = md.getName();
    return n == "front" || n == "back" || n == "empty";
  }

  // STN-37/78: std.txt säger att anropet inte skriver (reads, access). En
  // saknad rad = okänt = skriver (strängare, aldrig osunt).
  bool libraryReads(const FunctionDecl& fd) const {
    if (const auto* md = dyn_cast<CXXMethodDecl>(&fd); md != nullptr && iotaInterfaceRead(*md)) return true;
    if (summaries_ == nullptr) return false;
    LoanRule rule = libraryRule(*summaries_, &fd);
    if (rule.origin.empty()) return false;
    if (rule.effect == LoanEffect::reads || rule.effect == LoanEffect::access) return true;
    // STN-142: en metod som ger *this (std::back_insert_iterator::operator*)
    // ändrar inget; std::move och std::forward (fria) följer STN-57.
    const auto* md = dyn_cast<CXXMethodDecl>(&fd);
    return rule.effect == LoanEffect::identity && md != nullptr && objectMember(md);
  }

  // STN-133: `m[k]` på std::map/unordered_map: en icke-const std-metod som
  // ger T& in i objektet och som std.txt säger sätter in (insert).
  // std::flat_map (writeAccess: the insert moves the elements, so the loan
  // model ends every loan into the object).
  bool libraryInsertingAccessor(const FunctionDecl& fd) const {
    const auto* md = dyn_cast<CXXMethodDecl>(&fd);
    if (summaries_ == nullptr || md == nullptr || !objectMember(md) || md->isConst() ||
        !md->getReturnType()->isLValueReferenceType() ||
        pork::library::projectDeclaration(*md))
      return false;
    LoanRule rule = libraryRule(*summaries_, &fd);
    return !rule.origin.empty() && (rule.effect == LoanEffect::insert || rule.effect == LoanEffect::writeAccess);
  }

  // STN-134: resultatet håller argumenten själva (back_inserter).
  bool libraryHoldsWhole(const FunctionDecl& fd) const {
    if (summaries_ == nullptr) return false;
    LoanRule rule = libraryRule(*summaries_, &fd);
    return !rule.origin.empty() && rule.holdsWhole;
  }

  // STN-39: argument nummer k (utan objektet) är början eller
  // slutet av ett intervall i std.txt (interval(i,j)).
  bool libraryIntervalArg(const FunctionDecl& fd, unsigned k) const {
    if (summaries_ == nullptr) return false;
    LoanRule rule = libraryRule(*summaries_, &fd);
    for (const auto& [i, j] : rule.intervals)
      if (i == k || j == k) return true;
    return false;
  }

  // STN-191: the rule std.txt gives the function (an empty origin: none).
  LoanRule libraryRuleOf(const FunctionDecl& fd) const {
    return summaries_ != nullptr ? libraryRule(*summaries_, &fd) : LoanRule{};
  }

  // STN-191: arguments i and j (without the object) are a range [first, last)
  // in std.txt (interval(i,j)).
  bool libraryInterval(const FunctionDecl& fd, unsigned i, unsigned j) const {
    if (summaries_ == nullptr) return false;
    LoanRule rule = libraryRule(*summaries_, &fd);
    for (const auto& [x, y] : rule.intervals)
      if (x == i && y == j) return true;
    return false;
  }

  // STN-101: std.txt säger att anropet ger objektet ett bestämt värde (clear).
  bool libraryResets(const FunctionDecl& fd) const {
    if (summaries_ == nullptr) return false;
    LoanRule rule = libraryRule(*summaries_, &fd);
    return !rule.origin.empty() && rule.resets;
  }

  bool borrowsOnlyFirst(const FunctionDecl& fd) const {
    if (summaries_ == nullptr) return false;
    LoanEffect e = libraryRule(*summaries_, &fd).effect;
    return e == LoanEffect::access || e == LoanEffect::writeAccess || e == LoanEffect::insert;
  }

  // STN-75: en ägd array, inbäddad lagring med storlek känd vid
  // kompileringen. Elementen är värden (också med egen kod vid kopiering
  // och destruktion, som std::string), ägande pekare eller själva ägda
  // arrayer. Arrayen som helhet är fortfarande ingen värdetyp (den kan
  // inte kopieras eller returneras); se Checker::ownedArrayBase för var den
  // får användas. nullopt = ägd array, annars en förklaring efter typnamnet.
  std::optional<std::string> whyNotOwnedArray(QualType t) {
    const auto* array = ctx_.getAsConstantArrayType(t);
    if (array == nullptr) return "";
    if (array->getSize().isZero()) return " (array of length 0)";
    QualType element = array->getElementType();
    if (element->isConstantArrayType()) return whyNotOwnedArray(element);
    // A value type with code of its own (std::string, std::vector) is an
    // element as in a std::array: the loan model follows the elements as
    // a[*] and what they own as a[*][*]. std::unique_ptr and
    // std::shared_ptr own the only code they run (moves and the
    // destructor), followed the same way.
    if (auto w = whyNotValue(element))
      return " (element type " + typeName(element) + *w + ")";
    return std::nullopt;
  }

  bool isOwnedArray(QualType t) { return t->isConstantArrayType() && !whyNotOwnedArray(t); }

  // STN-39: a field of the program's own class whose type is libstdc++'s
  // iterator of a contiguous container
  // (`__gnu_cxx::__normal_iterator<const int*, std::vector<int>>`) is a loan
  // value like a std::span field: it borrows the elements, which the loan
  // model follows, not its pointer field. nullopt: not such an iterator;
  // "": one whose element is a value type and whose container Stone
  // accepts; otherwise why not.
  // The kind of field f of rd (FieldKind). No side effects. With
  // `marks` false, the kind the field would have without PORK_TRUSTED.
  FieldKind fieldKind(const FieldDecl& f, const CXXRecordDecl& rd, bool marks = true) const {
    QualType t = f.getType();
    if (marks && trustedField(f)) return FieldKind::trusted;
    if (isPortReference(t)) return FieldKind::portReference;
    if (isPortArray(t)) return FieldKind::portArray;
    if (t->isPointerType()) return FieldKind::pointer;
    if (t->isLValueReferenceType()) return FieldKind::reference;
    if (iteratorShape(t, rd) != nullptr) return FieldKind::iterator;
    return FieldKind::other;
  }

  // A field of type std::vector<T>::iterator (libstdc++'s
  // __gnu_cxx::__normal_iterator<T*, V>) in a class of the program: the
  // specialization, or null.
  static const ClassTemplateSpecializationDecl* iteratorShape(QualType t, const CXXRecordDecl& owner) {
    if (inSystemHeader(owner)) return nullptr;
    const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(t.getCanonicalType()->getAsCXXRecordDecl());
    if (spec == nullptr || spec->getSpecializedTemplate()->getQualifiedNameAsString() != "__gnu_cxx::__normal_iterator" ||
        !inSystemHeader(*spec))
      return nullptr;
    const TemplateArgumentList& args = spec->getTemplateArgs();
    if (args.size() != 2 || args[0].getKind() != TemplateArgument::Type ||
        args[1].getKind() != TemplateArgument::Type || !args[0].getAsType()->isPointerType())
      return nullptr;
    return spec;
  }

  // An iterator field (iteratorShape): "" when it is allowed, else why
  // not; nullopt for any other field.
  std::optional<std::string> iteratorField(QualType t, const CXXRecordDecl& owner) {
    const ClassTemplateSpecializationDecl* spec = iteratorShape(t, owner);
    if (spec == nullptr) return std::nullopt;
    const TemplateArgumentList& args = spec->getTemplateArgs();
    QualType element = args[0].getAsType()->getPointeeType();
    if (auto w = whyNotValue(element.getUnqualifiedType()))
      return " (it points to " + typeName(element) + ", which is not a value type" + *w + ")";
    if (auto w = whyNotValue(args[1].getAsType())) return " (it iterates over " + typeName(args[1].getAsType()) + *w + ")";
    return std::string();
  }

  // Fältets typ som förklaring: en array prövas som ägd array.
  std::optional<std::string> whyNotFieldType(QualType t) {
    return t->isConstantArrayType() ? whyNotOwnedArray(t) : whyNotValue(t);
  }

  // Lånevärde: en typ som vore en värdetyp om den inte bar lån. Lånen
  // kontrolleras av lånemodellen (STN-62, alltid på), så reglerna behandlar
  // lånevärdet som ett värde:
  //  - pekare till en objekttyp,
  //  - std-typer som clang märker [[gsl::Pointer]] (iteratorer, span, string_view),
  //  - klassmallar i std som inte äger ([[gsl::Owner]]) och är betrodda eller
  //    har trivial destruktor (std::pair), med värden eller lånevärden som
  //    typargument och minst ett lånevärde.
  // En behållare av lånevärden (vector<int*>) är inget lånevärde här; som
  // argument till en betrodd std-mall godtas observerande pekare ändå
  // (STN-160, templateArgReason), och lånemodellen följer lån som lagras
  // genom anrop (push_back(&x), insertsArguments i summaries/std.txt).
  // STN-254: the length of an array type of variable length is a
  // parameter of integer type named directly, or `[*]` (no expression).
  static bool vlaLength(const VariableArrayType& a) {
    if (a.getSizeModifier() == ArraySizeModifier::Star && a.getSizeExpr() == nullptr) return true;
    const Expr* e = a.getSizeExpr();
    if (e == nullptr) return false;
    const auto* dr = dyn_cast<DeclRefExpr>(e->IgnoreParenImpCasts());
    const auto* pv = dr != nullptr ? dyn_cast<ParmVarDecl>(dr->getDecl()) : nullptr;
    return pv != nullptr && pv->getType()->isIntegerType() && !pv->getType()->isBooleanType();
  }
  bool isLoanValue(QualType t) {
    if (t.isNull()) return false;
    QualType c = t.getCanonicalType();
    if (c.isVolatileQualified() || c->isReferenceType()) return false;
    // STN-71: std::initializer_list<T> pekar på en temporär array; ett
    // lånevärde av en värdetyp T, oavsett trust-fil. T får själv vara en
    // sådan lista: de inre arrayerna lever lika länge som den yttre.
    if (auto element = initializerListElement(c))
      return isValueType(*element) || (initializerListElement(*element) && isLoanValue(*element));
    if (c->isPointerType()) {
      QualType p = c->getPointeeType();
      if (opaqueClass(p) && p.isConstQualified() && !p.isVolatileQualified()) return true;  // STN-181
      // A pointer to an array whose length is in its type, of value types
      // (`const int (*a)[8]`): C's form of `const int (&a)[8]`.
      if (const auto* arr = dyn_cast_or_null<ConstantArrayType>(ctx_.getAsArrayType(p));
          arr != nullptr && !p.isVolatileQualified() && isValueType(arr->getElementType()))
        return true;
      // STN-254: the same with the length a parameter of integer type
      // (`size_t n, const int (*a)[n]`), C's form of a span; `[*]` is that
      // type in a prototype and at a call.
      if (const auto* arr = dyn_cast_or_null<VariableArrayType>(ctx_.getAsArrayType(p));
          arr != nullptr && !p.isVolatileQualified() && isValueType(arr->getElementType()) && vlaLength(*arr))
        return true;
      return !p->isFunctionType() && !p->isVoidType() && !whyNotObject(p);
    }
    const CXXRecordDecl* rd = c->getAsCXXRecordDecl();
    if (rd == nullptr || !rd->hasDefinition()) return false;
    // STN-173: en egen vytyp (`view U S`) är ett
    // lånevärde som S.
    if (pork::library::projectDeclaration(*rd)) return viewOf(*rd, trust_).has_value();
    if (isGslPointerRecord(*rd)) return true;
    // STN-39: from_chars_result och to_chars_result, ett lånevärde
    // som pair<iterator, bool>: ptr lånar intervallets objekt, ec är ett värde.
    if (std::string n = rd->getQualifiedNameAsString(); n == "std::from_chars_result" || n == "std::to_chars_result")
      return true;
    const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(rd);
    if (spec == nullptr || isGslOwnerRecord(*rd)) return false;
    // Betrodd, eller utan något att äga: trivial destruktor (std::pair av en
    // iterator och en bool).
    std::string tmpl = withoutTemplateArgs(spec->getSpecializedTemplate()->getQualifiedNameAsString());
    if (sharedOwnership(tmpl)) return false;  // STN-88
    bool trusted = trust_.types.contains(tmpl);
    if (!trusted && !rd->getDefinition()->hasTrivialDestructor()) return false;
    bool loan = false;
    for (QualType a : typeArguments(*spec)) {
      if (isValueType(a)) continue;
      if (!isLoanValue(a)) return false;
      loan = true;
    }
    if (loan && trusted) assumed_.insert(typeAssumption(*rd, tmpl));
    return loan;
  }

  // Värde eller lånevärde.
  bool isValueOrLoan(QualType t) { return isValueType(t) || isLoanValue(t); }

  // STN-160: en observerande pekare (STN-112) till en icke-polymorf typ, som
  // element i en betrodd std-mall eller som range-for-variabel över en sådan.
  bool observingPointer(QualType t) {
    if (t.isNull() || !t->isPointerType() || !isLoanValue(t)) return false;
    const CXXRecordDecl* rd = t->getPointeeType()->getAsCXXRecordDecl();
    return rd == nullptr || !rd->hasDefinition() || !rd->getDefinition()->isPolymorphic();
  }

  // STN-123: en skrivbar vy, en typ vars const är grunt. En pekare till ett
  // icke-const objekt (inte void); en std-typ med en publik const-metod som ger icke-const
  // T&/T* eller en skrivbar vy som värde (std::span<T>, iteratorer över
  // icke-const element; inte span<const T> eller string_view), eller ett
  // publikt fält som är en; en egen klass med ett fält eller en bas som är en.
  // Referensfält räknas inte: de är kontextreferenser (STN-53).
  bool writableView(QualType t) {
    if (t.isNull()) return false;
    const Type* key = t.getCanonicalType().getUnqualifiedType().getTypePtr();
    if (auto it = writableViews_.find(key); it != writableViews_.end()) return it->second;
    std::set<const Type*> seen;
    bool w = writableView(t, seen);
    writableViews_[key] = w;
    return w;
  }

 private:
  bool writableView(QualType t, std::set<const Type*>& seen) {
    if (t.isNull()) return false;
    QualType c = t.getCanonicalType().getUnqualifiedType();
    if (c->isReferenceType()) return false;
    // void* ger ingen skrivåtkomst utan en cast (som Stone avvisar):
    // `QualType::getAsOpaquePtr() const`.
    if (c->isPointerType()) {
      QualType p = c->getPointeeType();
      return !p.isConstQualified() && !p->isFunctionType() && !p->isVoidType();
    }
    if (const ArrayType* a = ctx_.getAsArrayType(c)) return writableView(a->getElementType(), seen);
    const CXXRecordDecl* rd = c->getAsCXXRecordDecl();
    if (rd == nullptr || !rd->hasDefinition()) return false;
    rd = rd->getDefinition();
    if (!seen.insert(c.getTypePtr()).second) return false;
    bool system = pork::library::systemDeclaration(*rd);
    // En biblioteksklass: bara dess publika gränssnitt räknas, inte privata
    // pekarfält. En klass i projektet granskas på sina fält (STN-4).
    std::string name = rd->getQualifiedNameAsString();
    if (const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(rd))
      name = spec->getSpecializedTemplate()->getQualifiedNameAsString();
    if (system) {
      // Bara det publika gränssnittet: libstdc++:s interna fält och metoder
      // (`_M_data()` i basic_string) är inte åtkomliga för användaren.
      for (const CXXMethodDecl* m : rd->methods()) {
        if (m->isStatic() || !m->isConst() || m->getAccess() != AS_public) continue;
        // Reserverade namn är implementationens (`_M_const_cast()` i
        // libstdc++:s const_iterator för map/set ger en icke-const iterator).
        if (const IdentifierInfo* id = m->getIdentifier(); id != nullptr && id->getName().starts_with("_")) continue;
        QualType r = m->getReturnType();
        // Genom const T&/const T* nås ett const-objekt, som reglerna granskar
        // där det används; bara ett värde är ett nytt, icke-const objekt.
        if (r->isReferenceType() || r->isPointerType()) {
          QualType p = r->getPointeeType();
          if (p->isFunctionType() || p->isVoidType()) continue;
          if (!p.isConstQualified()) return true;
        } else if (writableView(r, seen)) {
          return true;
        }
      }
      for (const FieldDecl* f : rd->fields())
        if (f->getAccess() == AS_public && !f->getName().starts_with("_") && !f->getType()->isReferenceType() &&
            writableView(f->getType(), seen))
          return true;
      return false;
    }
    for (const FieldDecl* f : rd->fields())
      if (!f->getType()->isReferenceType() && writableView(f->getType(), seen)) return true;
    for (const CXXBaseSpecifier& b : rd->bases())
      if (writableView(b.getType(), seen)) return true;
    return false;
  }
  std::map<const Type*, bool> writableViews_;
  bool innerWalk_ = false;  // libraryInnerCause is walking (no nested walks)

 public:

  // STN-71: elementet i en initializer_list-parameter: en värdetyp, eller en
  // initializer_list av sådana (nästlade listor).
  std::optional<std::string> whyNotListElement(QualType t) {
    if (auto inner = initializerListElement(t)) return whyNotListElement(*inner);
    return whyNotValue(t);
  }

  // Elementtypen T om t är std::initializer_list<T>.
  static std::optional<QualType> initializerListElement(QualType t) {
    const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(
        t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl());
    if (spec == nullptr || spec->getSpecializedTemplate()->getQualifiedNameAsString() != "std::initializer_list")
      return std::nullopt;
    return spec->getTemplateArgs()[0].getAsType();
  }

  // STN-71. A const reference borrows both the list and its caller's
  // backing array. Do not admit pointers, nested loans or a writable view.
  static bool readOnlyListReference(QualType t) {
    if (!t->isLValueReferenceType()) return false;
    const QualType list = t.getNonReferenceType();
    if (!list.isConstQualified() || list.isVolatileQualified()) return false;
    auto element = initializerListElement(list);
    if (!element || !(*element)->isArithmeticType() || element->isVolatileQualified()) return false;
    const auto* rd = list->getAsCXXRecordDecl();
    return rd && pork::library::systemDeclaration(*rd);
  }

  // STN-222: a member function `begin()`, `end()`, `cbegin()` or `cend()`
  // whose whole body is `return F.NAME();` for a field F of its class of a
  // std container type that range-for allows: the field, or nothing. Its
  // result borrows *this; Checker allows a call of it only as the begin or
  // end of a range-for.
  static const FieldDecl* forwardingIterator(const FunctionDecl& fd) {
    const auto* md = dyn_cast<CXXMethodDecl>(&fd);
    if (md == nullptr || md->isStatic() || md->isVirtual() || md->getNumParams() != 0 || !md->getIdentifier())
      return nullptr;
    llvm::StringRef name = md->getName();
    if (name != "begin" && name != "end" && name != "cbegin" && name != "cend") return nullptr;
    if (pork::library::systemDeclaration(*md)) return nullptr;  // the program's
    const auto* body = dyn_cast_or_null<CompoundStmt>(md->getBody());
    if (body == nullptr || body->size() != 1) return nullptr;
    const auto* ret = dyn_cast<ReturnStmt>(body->body_front());
    const Expr* value = ret ? ret->getRetValue() : nullptr;
    if (value == nullptr) return nullptr;
    value = value->IgnoreImplicit();
    if (const auto* c = dyn_cast<CXXConstructExpr>(value); c != nullptr && c->getNumArgs() == 1)
      value = c->getArg(0)->IgnoreImplicit();
    const auto* call = dyn_cast<CXXMemberCallExpr>(value->IgnoreParens());
    const CXXMethodDecl* callee = call ? call->getMethodDecl() : nullptr;
    if (callee == nullptr || !callee->getIdentifier() || callee->getName() != name ||
        pork::library::projectDeclaration(*callee))
      return nullptr;
    const auto* member = dyn_cast<MemberExpr>(call->getImplicitObjectArgument()->IgnoreParenImpCasts());
    const auto* field = member ? dyn_cast<FieldDecl>(member->getMemberDecl()) : nullptr;
    if (field == nullptr || !isa<CXXThisExpr>(member->getBase()->IgnoreParenImpCasts()) ||
        field->getParent()->getCanonicalDecl() != md->getParent()->getCanonicalDecl() ||
        field->getType()->isReferenceType() || field->isMutable())
      return nullptr;
    const auto* spec = dyn_cast_or_null<ClassTemplateSpecializationDecl>(
        field->getType().getCanonicalType()->getAsCXXRecordDecl());
    if (spec == nullptr) return nullptr;
    static const std::set<std::string> containers = {
        "std::vector", "std::array", "std::list", "std::deque", "std::forward_list", "std::inplace_vector",
        "std::map", "std::multimap", "std::unordered_map", "std::unordered_multimap", "std::set",
        "std::multiset", "std::unordered_set", "std::unordered_multiset"};
    if (!containers.contains(spec->getSpecializedTemplate()->getQualifiedNameAsString())) return nullptr;
    auto& ctx = md->getASTContext();
    if (!ctx.hasSameUnqualifiedType(md->getReturnType(), call->getType())) return nullptr;
    return field;
  }

  static bool isGslPointerRecord(const CXXRecordDecl& rd) {
    if (rd.hasAttr<PointerAttr>() || isStdIteratorWrapper(rd)) return true;
    // libstdc++'s flat_map iterator, as in the loan model.
    if (const auto* outer = dyn_cast<CXXRecordDecl>(rd.getDeclContext());
        rd.getName() == "_Iterator" && outer != nullptr && outer->getName() == "_Flat_map_impl" &&
        library::inStdNamespace(*outer) && pork::library::systemDeclaration(rd))
      return true;
    const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(&rd);
    return spec != nullptr && spec->getSpecializedTemplate()->getTemplatedDecl()->hasAttr<PointerAttr>();
  }
  static bool isGslOwnerRecord(const CXXRecordDecl& rd) {
    if (rd.hasAttr<OwnerAttr>()) return true;
    const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(&rd);
    return spec != nullptr && spec->getSpecializedTemplate()->getTemplatedDecl()->hasAttr<OwnerAttr>();
  }

  // Gränssnitt: en klass utan datafält, vars baser också är gränssnitt, med
  // minst en virtuell funktion. En referens till ett gränssnitt är en port:
  // det finns inget i den som analysen kan se eller ändra direkt.
  bool isInterface(const CXXRecordDecl& decl) const {
    const CXXRecordDecl* rd = decl.getDefinition();
    if (rd == nullptr || !rd->isPolymorphic() || rd->isUnion() || rd->getNumVBases() != 0) return false;
    if (!rd->fields().empty()) return false;
    for (const CXXBaseSpecifier& b : rd->bases()) {
      const CXXRecordDecl* base = b.getType()->getAsCXXRecordDecl();
      if (base == nullptr || !isInterface(*base)) return false;
    }
    return true;
  }

  // STN-51: why a polymorphic class is no interface, for a field that would
  // be a port reference or a port array with it ("" when it is one, or is
  // not polymorphic: then the field is no port for another reason).
  std::string whyNotInterface(const CXXRecordDecl& decl) const {
    const CXXRecordDecl* rd = decl.getDefinition();
    if (rd == nullptr || !rd->isPolymorphic() || rd->isUnion() || isInterface(*rd)) return {};
    const std::string name = recordName(*rd);
    if (!rd->fields().empty())
      return name + " is no interface: it has field '" + rd->fields().begin()->getNameAsString() + "' (STN-51)";
    if (rd->getNumVBases() != 0) return name + " is no interface: it has a virtual base (STN-51)";
    for (const CXXBaseSpecifier& b : rd->bases())
      if (const CXXRecordDecl* base = b.getType()->getAsCXXRecordDecl(); base != nullptr) {
        if (auto why = whyNotInterface(*base); !why.empty()) return name + " is no interface: its base " + why;
        if (!base->isPolymorphic())
          return name + " is no interface: its base " + recordName(*base) +
                 (base->fields().empty() ? " has no virtual function (STN-51)"
                                         : " has field '" + base->fields().begin()->getNameAsString() + "' (STN-51)");
      }
    return {};
  }
  // The reason of whyNotInterface for a field `I&`, `const I&` or
  // `std::array<std::reference_wrapper<I>, N>`, as a parenthesis.
  std::optional<std::string> whyNotPort(QualType t) const {
    QualType target = portArrayTarget(t);
    const char* what = "port array";
    if (target.isNull()) {
      const auto* ref = t->getAs<LValueReferenceType>();
      if (ref == nullptr) return std::nullopt;
      target = ref->getPointeeType();
      what = "port reference";
    }
    const CXXRecordDecl* rd = target->getAsCXXRecordDecl();
    if (rd == nullptr) return std::nullopt;
    std::string why = whyNotInterface(*rd);
    if (why.empty()) return std::nullopt;
    return std::string(" (no ") + what + ": " + why + ")";
  }

  // Portreferens: I& eller const I& där I är ett gränssnitt.
  bool isPortReference(QualType t) const {
    const auto* ref = t->getAs<LValueReferenceType>();
    if (ref == nullptr) return false;
    const CXXRecordDecl* rd = ref->getPointeeType()->getAsCXXRecordDecl();
    return rd != nullptr && isInterface(*rd);
  }

  // A field `std::array<std::reference_wrapper<I>, N>` where I is an
  // interface: N port references chosen by index (`states_[i].get()`). Each
  // element is a port as `I&` is; the elements are not rebound outside the
  // constructor (reference_wrapper's operator= is no allowed call).
  bool isPortArray(QualType t) const {
    QualType target = portArrayTarget(t);
    const CXXRecordDecl* rd = target.isNull() ? nullptr : target->getAsCXXRecordDecl();
    return rd != nullptr && isInterface(*rd);
  }

  // STN-238: a self-locking class: a class of the program, not polymorphic,
  // without bases or friends, whose fields are all private and one of them a
  // std::mutex (mutable or not), the only mutable field. Its member
  // functions take that lock (checked per function); the class is an object
  // type, the mutex no field of its value. Returns the mutex field.
  const FieldDecl* selfLockingMutex(const CXXRecordDecl& decl) const { return selfLockingMutexOf(decl); }
  bool selfLocking(QualType t) const {
    const CXXRecordDecl* rd = t.isNull() ? nullptr : t.getNonReferenceType().getCanonicalType()->getAsCXXRecordDecl();
    return rd != nullptr && selfLockingMutex(*rd) != nullptr;
  }

  // Objekttyp: får vara *this och stå bakom en referens, men inte kopieras
  // (en polymorf klass skulle skäras av). En värdetyp är också en objekttyp.
  // Utöver värdetyperna: polymorfa klasser och klasser med baser, där
  // baserna är objekttyper och fälten värdetyper eller portreferenser.
  std::optional<std::string> objectReason(const CXXRecordDecl& decl) {
    auto valueReason = recordReason(decl);
    if (!valueReason) return std::nullopt;
    // A cycle back to a class whose answer is being worked out (`struct S {
    // std::atomic<S*> n; }`: the reason for the template argument S* asks
    // whether S is an object type): assumed, as in structuralRecordReason.
    // The outer call gives the answer. A recordReason under way that got
    // here does not keep its answer (reasonCut_).
    const auto* key = decl.getCanonicalDecl();
    if (!objectInProgress_.insert(key).second) {
      reasonCut_ = true;
      return std::nullopt;
    }
    struct Leave {
      std::set<const CXXRecordDecl*>& s;
      const CXXRecordDecl* k;
      ~Leave() { s.erase(k); }
    } leave{objectInProgress_, key};
    // STN-170: en ström bakom en referens (`std::istream&`): skälet säger vad
    // som gäller för strömmar, inte att typen har virtuella baser.
    if (const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(&decl);
        spec != nullptr && streamTemplate(spec->getSpecializedTemplate()->getQualifiedNameAsString()))
      return valueReason;
    // STN-169: a thread, also as an element or a field, behind a reference
    // too; the reason says so, not what the library's fields are.
    const FieldDecl* lockField = selfLockingMutex(decl);  // STN-238
    if (lockField == nullptr && valueReason->find(threadsNotSupported) != std::string::npos) return valueReason;
    // STN-88: inte heller en objekttyp bakom en referens.
    if (const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(&decl);
        spec != nullptr && sharedOwnership(spec->getSpecializedTemplate()->getQualifiedNameAsString()))
      return valueReason;
    std::string name = recordName(decl);
    const CXXRecordDecl* rd = decl.getDefinition();
    if (rd == nullptr) return name + " is incomplete";
    if (rd->isLambda()) return "lambda closure type";
    if (rd->isUnion()) {  // STN-268
      if (pork::library::systemDeclaration(*rd)) return name + " is a union";
      return scalarUnionReason(*rd);
    }
    if (rd->getNumVBases() != 0) return name + " has virtual base classes";
    // Samma bas med fält två gånger (D : L, R med L : B och R : B): två
    // B-delobjekt som lånemodellens vägar inte skiljer åt (d.L::v och d.R::v
    // blir båda d.v).
    if (auto twice = repeatedBase(*rd)) return name + " has base " + *twice + " more than once";
    for (const Subobject& o : subobjects(*rd)) {
      if (o.base != nullptr) {
        const CXXRecordDecl* base = o.type()->getAsCXXRecordDecl();
        if (base == nullptr) return name + " has a dependent base class";
        // [locale.facet]: std::locale::facet and the library's facets
        // (std::numpunct<char>) hold the reference count of the locales that
        // use the facet and caches, all private to std and read and written
        // only by the library's locale code. A facet of the
        // program's own (`struct yes_no : std::numpunct<char>`) is judged by
        // its own members; the calls into std are checked as calls.
        if (localeFacet(*base)) continue;
        if (auto r = objectReason(*base)) return name + " has base " + recordName(*base) + " (" + *r + ")";
        continue;
      }
      const FieldDecl* f = o.field;
      if (f == lockField) continue;  // STN-238
      if (lockField != nullptr && pork::conditions::conditionField(*f)) continue;  // STN-266
      std::string field = "field '" + f->getNameAsString() + "' of " + name;
      if (f->isMutable()) return field + " is mutable";
      const FieldKind kind = fieldKind(*f, *rd);
      switch (kind) {
        case FieldKind::trusted:  // STN-257, as for a value type
          if (auto w = whyNotTrustedField(*f, *rd)) return field + " is marked PORK_TRUSTED, but " + *w + " (STN-257)";
          assumed_.insert(Assumption("trusted field " + f->getQualifiedNameAsString()).from(AssumptionSource::attribute));
          continue;
        case FieldKind::portReference:
        case FieldKind::portArray: continue;
        case FieldKind::reference:
          if (isContextReference(f->getType())) continue;
          break;
        case FieldKind::pointer: break;
        case FieldKind::iterator:
        case FieldKind::other: break;
      }
      // STN-106: an owning field only in a value type (the class was then
      // accepted above), not in an object type that is no value type (a
      // polymorphic class).
      if (kind == FieldKind::pointer) {
        if (auto w = whyNotOwningField(*f, *rd)) {
          // what stops the field as observing (STN-172: the target is
          // no object type, a graph, ...) comes first. STN-106 (why it does
          // not own) when that says nothing, or when the class deletes a
          // non-const T* field: then it tries to own it (RAII), and that is
          // what to fix.
          if (owning_.problem(*f) != std::nullopt)
            if (auto ow = whyNotObservingField(*f, *rd))
              return field + " has type " + typeName(f->getType()) +
                     (ow->empty() || ownershipAttempt(*f, *rd) ? *w : *ow);
          if (owning_.problem(*f) == std::nullopt)
            return field + " has type " + typeName(f->getType()) + *w;
        }
        return valueReason;  // the class is no value type for another reason
      }
      if (auto it = iteratorField(f->getType(), *rd)) {
        if (!it->empty()) return field + " has type " + typeName(f->getType()) + *it;
        continue;
      }
      if (auto w = whyNotPort(f->getType())) return field + " has type " + typeName(f->getType()) + *w;
      if (auto w = whyNotFieldType(f->getType())) return field + " has type " + typeName(f->getType()) + *w;
    }
    // Två referensfält som kan peka på samma sak: skrivningar genom det ena
    // ändrar det andra, och det går inte att se i klassen.
    std::vector<HiddenRef> refs = hiddenRefs(ctx_.getCanonicalTagType(rd));
    for (std::size_t i = 0; i < refs.size(); ++i)
      for (std::size_t j = i + 1; j < refs.size(); ++j)
        if (reaches(refs[i].type, refs[j].type) || reaches(refs[j].type, refs[i].type))
          return name + " has reference fields '" + refs[i].field->getNameAsString() + "' and '" +
                 refs[j].field->getNameAsString() + "' that may refer to the same object";
    if (!specialMembersIgnored_.contains(rd->getCanonicalDecl()))
      if (auto what = userProvidedSpecialMember(*rd)) return name + " has a user-provided " + *what;
    return std::nullopt;
  }

  // STN-179: the fields that keep a class from being an object type, when
  // they are all that does: every field (of the class and of its bases) that
  // is not a value type or an object type's port or context reference, and
  // every mutable field. A user-provided copy or move constructor or
  // assignment operator of the class or a base counts as such a thing too:
  // a method that meets STN-179 never copies, moves or assigns the object.
  // nullopt when something else keeps it from being one (a virtual base, a
  // union class, a base twice, two reference fields that may be one
  // object), or when nothing does.
  std::optional<std::set<const FieldDecl*>> badFieldsOnly(const CXXRecordDecl& decl) {
    std::set<const FieldDecl*> bad;
    if (!collectBadFields(decl, bad)) return std::nullopt;
    if (!bad.empty()) return bad;
    // No bad field: the class qualifies when it is an object type with the
    // special members of itself and its bases left out. (A field whose type
    // has such members is no object type, so it is a bad field.)
    const CXXRecordDecl* rd = decl.getDefinition();
    std::set<const CXXRecordDecl*> classes;
    std::vector<const CXXRecordDecl*> todo{rd};
    while (!todo.empty()) {
      const CXXRecordDecl* k = todo.back()->getDefinition();
      todo.pop_back();
      if (k == nullptr || !classes.insert(k->getCanonicalDecl()).second) continue;
      for (const CXXBaseSpecifier& b : k->bases())
        if (const CXXRecordDecl* bd = b.getType()->getAsCXXRecordDecl()) todo.push_back(bd);
    }
    if (!userProvidedSpecialMemberIn(classes)) return std::nullopt;
    // Answers worked out with the members left out are not kept.
    auto savedCache = std::exchange(reasonCache_, {});
    const bool savedCut = reasonCut_;
    specialMembersIgnored_.insert(classes.begin(), classes.end());
    const bool object = !objectReason(*rd);
    specialMembersIgnored_.clear();
    reasonCache_ = std::move(savedCache);
    reasonCut_ = savedCut;
    if (!object) return std::nullopt;
    return bad;
  }

  // STN-179 (condition 5): a thread or lock type in the class, also deeper in
  // a field, says that the object is shared between threads.
  bool reachesConcurrency(QualType t) {
    std::set<const Type*> seen;
    return reachesConcurrency(t, seen);
  }

 private:
  bool collectBadFields(const CXXRecordDecl& decl, std::set<const FieldDecl*>& bad) {
    const CXXRecordDecl* rd = decl.getDefinition();
    if (rd == nullptr || rd->isLambda() || rd->isUnion() || rd->getNumVBases() != 0) return false;
    if (pork::library::systemDeclaration(*rd)) return false;
    if (repeatedBase(*rd)) return false;
    // Without the bad fields the class is at most an object type when it is
    // polymorphic or has port or context references: then owning and
    // observing pointer fields (parts of a value type, STN-106, STN-172) are
    // bad fields too.
    bool valueShape = !rd->isPolymorphic();
    for (const FieldDecl* f : rd->fields())
      if (FieldKind k = fieldKind(*f, *rd); k == FieldKind::portReference || k == FieldKind::portArray ||
                                            (k == FieldKind::reference && isContextReference(f->getType())))
        valueShape = false;
    for (const Subobject& o : subobjects(*rd)) {
      if (o.base != nullptr) {
        const CXXRecordDecl* base = o.type()->getAsCXXRecordDecl();
        if (base == nullptr || o.base->isVirtual()) return false;
        if (!objectReason(*base)) continue;
        if (!collectBadFields(*base, bad)) return false;
        continue;
      }
      const FieldDecl* f = o.field;
      if (!fieldFits(*f, *rd, valueShape)) bad.insert(f);
    }
    std::vector<HiddenRef> refs = hiddenRefs(ctx_.getCanonicalTagType(rd));
    for (std::size_t i = 0; i < refs.size(); ++i)
      for (std::size_t j = i + 1; j < refs.size(); ++j)
        if (reaches(refs[i].type, refs[j].type) || reaches(refs[j].type, refs[i].type)) return false;
    return true;
  }

  // A field as objectReason and structuralRecordReason accept it.
  bool fieldFits(const FieldDecl& f, const CXXRecordDecl& rd, bool valueShape) {
    if (f.isMutable()) return false;
    QualType t = f.getType();
    // A trusted field is a bad field for STN-179 as before STN-257, judged
    // as the field it would be unmarked: the methods that read around bad
    // fields are not trusted, so STN-257 keeps them away from it anyway.
    switch (fieldKind(f, rd, /*marks=*/false)) {
      case FieldKind::portReference:
      case FieldKind::portArray: return true;
      case FieldKind::reference:
        if (isContextReference(t)) return true;
        return valueShape && !whyNotReferenceField(t, rd);
      case FieldKind::pointer:
        if (!valueShape) return false;
        if (!whyNotOwningField(f, rd)) return true;
        if (owning_.problem(f) == std::nullopt) return false;
        return !whyNotObservingField(f, rd);
      case FieldKind::trusted:  // not with marks=false
      case FieldKind::iterator:  // by its type, unlike the two rules above
      case FieldKind::other: return !t->isReferenceType() && !whyNotFieldType(t);
    }
    return false;
  }

  bool reachesConcurrency(QualType t, std::set<const Type*>& seen) {
    if (t.isNull()) return false;
    QualType c = t.getNonReferenceType().getCanonicalType().getUnqualifiedType();
    while (c->isPointerType() || c->isArrayType())
      c = (c->isPointerType() ? c->getPointeeType() : QualType(c->getArrayElementTypeNoTypeQual(), 0))
              .getCanonicalType()
              .getUnqualifiedType();
    if (!seen.insert(c.getTypePtr()).second) return false;
    const CXXRecordDecl* rd = c->getAsCXXRecordDecl();
    if (rd == nullptr || (rd = rd->getDefinition()) == nullptr) return false;
    std::string name = rd->getQualifiedNameAsString();
    if (const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(rd)) {
      name = spec->getSpecializedTemplate()->getQualifiedNameAsString();
      for (QualType a : typeArguments(*spec))  // a pack too: std::tuple<std::mutex, int>
        if (reachesConcurrency(a, seen)) return true;
    }
    static const char* const kConcurrency[] = {
        "std::mutex", "std::recursive_mutex", "std::timed_mutex", "std::recursive_timed_mutex",
        "std::shared_mutex", "std::shared_timed_mutex", "std::atomic", "std::atomic_flag", "std::atomic_ref",
        "std::thread", "std::jthread", "std::condition_variable", "std::condition_variable_any", "std::future",
        "std::shared_future", "std::promise", "std::packaged_task", "std::counting_semaphore", "std::latch",
        "std::barrier", "std::stop_source", "std::stop_token", "std::lock_guard", "std::unique_lock",
        "std::scoped_lock", "std::shared_lock"};
    for (const char* n : kConcurrency)
      if (name == n) return true;
    if (name.starts_with("std::__") || name.find("::__") != std::string::npos) return false;
    if (pork::library::systemDeclaration(*rd)) {
      // A library class: its private fields are the library's (std::vector's
      // pointers); only the types it names above and its arguments count.
      return false;
    }
    for (const Subobject& o : subobjects(*rd))
      if (reachesConcurrency(o.type(), seen)) return true;
    return false;
  }

 public:
  // Når ett objekt av typen en port? Ett gränssnitt, eller en objekttyp med
  // en portreferens (i sig eller i en bas). Värdetyper gör det aldrig.
  // `asObject`: objektet i ett anrop som inte dispatchar; då körs klassens
  // egen kropp och bara portfälten räknas. Ett final-gränssnitt är ingen port
  // (alla anrop på det avgörs statiskt).
  bool reachesPort(QualType t, bool asObject = false) {
    t = t.getNonReferenceType();
    if (t->isPointerType()) t = t->getPointeeType();  // this
    const CXXRecordDecl* rd = t.getCanonicalType()->getAsCXXRecordDecl();
    if (rd == nullptr || (rd = rd->getDefinition()) == nullptr) return false;
    if (!asObject && isInterface(*rd) && !rd->hasAttr<FinalAttr>()) return true;
    for (const CXXBaseSpecifier& b : rd->bases())
      if (reachesPort(b.getType(), true)) return true;
    for (const FieldDecl* f : rd->fields())
      if (isPortReference(f->getType()) || isPortArray(f->getType())) return true;
    return false;
  }

  // Kanoniskt typnamn, samma i alla TU:er.
  static std::string typeKey(QualType t) {
    return t.getNonReferenceType().getCanonicalType().getUnqualifiedType().getAsString();
  }

  // Typerna ett objekt av typen kan innehålla (som reaches, men som mängd).
  void reachSet(QualType a, std::set<std::string>& out) {
    a = a.getNonReferenceType().getCanonicalType().getUnqualifiedType();
    if (!out.insert(typeKey(a)).second) return;
    const CXXRecordDecl* rd = a->getAsCXXRecordDecl();
    if (rd == nullptr || (rd = rd->getDefinition()) == nullptr) return;
    for (const CXXBaseSpecifier& b : rd->bases()) reachSet(b.getType(), out);
    for (const FieldDecl* f : rd->fields())
      if (!f->getType()->isReferenceType()) reachSet(f->getType(), out);
    if (const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(rd))
      for (QualType arg : typeArguments(*spec)) reachSet(arg, out);
  }

  // Kontextreferens: ett fält T& eller const T& där T är en värdetyp
  // (`Context& game_`). Ett dolt referensargument till varje metod: anroparen
  // ser det inte, så aliasregeln (hiddenAlias) gäller vid varje anrop.
  bool isContextReference(QualType t) {
    const auto* ref = t->getAs<LValueReferenceType>();
    return ref != nullptr && !ref->getPointeeType().isVolatileQualified() && isValueType(ref->getPointeeType());
  }

  struct HiddenRef {
    const FieldDecl* field;
    QualType type;  // T, kanoniskt utan const
    bool isConst;
  };

  // Kontextreferenserna i en objekttyp, även i baserna och i fält som är
  // objekt (`struct HW { View w; }` med `int& r_` i View).
  std::vector<HiddenRef> hiddenRefs(QualType t) {
    std::set<const Type*> seen;
    return hiddenRefs(t, seen);
  }
  std::vector<HiddenRef> hiddenRefs(QualType t, std::set<const Type*>& seen) {
    std::vector<HiddenRef> out;
    t = t.getNonReferenceType();
    if (t->isPointerType()) t = t->getPointeeType();  // this
    const CXXRecordDecl* rd = t.getCanonicalType()->getAsCXXRecordDecl();
    if (rd == nullptr || (rd = rd->getDefinition()) == nullptr) return out;
    if (!seen.insert(t.getCanonicalType().getUnqualifiedType().getTypePtr()).second) return out;
    for (const CXXBaseSpecifier& b : rd->bases())
      for (const HiddenRef& h : hiddenRefs(b.getType(), seen)) out.push_back(h);
    for (const FieldDecl* f : rd->fields()) {
      QualType ft = f->getType();
      if (isContextReference(ft)) {
        QualType p = ft->getPointeeType();
        out.push_back({f, p.getCanonicalType().getUnqualifiedType(), p.isConstQualified()});
      } else if (!ft->isReferenceType()) {
        if (const ArrayType* a = ctx_.getAsArrayType(ft)) ft = a->getElementType();
        if (ft->getAsCXXRecordDecl() != nullptr)
          for (const HiddenRef& h : hiddenRefs(ft, seen)) out.push_back(h);
      }
    }
    return out;
  }

  // Kan ett objekt av typen `a` innehålla ett objekt av typen `target`
  // (samma typ, ett fält, en bas eller ett typargument, transitivt)?
  bool reaches(QualType a, QualType target) {
    std::set<const Type*> seen;  // rekursiva typer (STN-63)
    return reaches(a, target, seen);
  }
  bool reaches(QualType a, QualType target, std::set<const Type*>& seen) {
    a = a.getNonReferenceType().getCanonicalType().getUnqualifiedType();
    target = target.getCanonicalType().getUnqualifiedType();
    if (a == target) return true;
    if (!seen.insert(a.getTypePtr()).second) return false;
    const CXXRecordDecl* rd = a->getAsCXXRecordDecl();
    if (rd == nullptr || (rd = rd->getDefinition()) == nullptr) return false;
    for (const CXXBaseSpecifier& b : rd->bases())
      if (reaches(b.getType(), target, seen)) return true;
    for (const FieldDecl* f : rd->fields())
      if (!f->getType()->isReferenceType() && reaches(f->getType(), target, seen)) return true;
    if (const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(rd))
      for (QualType arg : typeArguments(*spec))
        if (reaches(arg, target, seen)) return true;
    return false;
  }

  // Typen bakom en referens eller *this: värde- eller objekttyp.
  std::optional<std::string> whyNotObject(QualType t) {
    if (const CXXRecordDecl* rd = t.getCanonicalType()->getAsCXXRecordDecl();
        rd != nullptr && !t.getCanonicalType().isVolatileQualified()) {
      if (auto r = objectReason(*rd)) return " (" + *r + ")";
      return std::nullopt;
    }
    return whyNotValue(t);
  }

  // En struct är en värdetyp om en kopia är en kopia av värden och inget i
  // den kan peka ut annat minne:
  //  - betrodd klasstemplate (`type std::optional` i trust-filen) där alla
  //    typargument är värdetyper, eller
  //  - ingen union/lambda, inga basklasser eller virtuella funktioner, inga
  //    mutable-fält, alla fält värdetyper, och antingen trivialt kopierbar
  //    eller utan egna kopierings-/flytt-/destruktorfunktioner (då är en
  //    kopia en medlemsvis kopia av värden).
  //  - rekursiv via betrodda typer (STN-63, `struct Node { std::vector<Node>
  //    kids; }`): en värdetyp om den är det under antagandet att den är det
  //    (koinduktivt). Utan skyddet går whyNotValue/recordReason runt i oändlighet.
  //
  // Each class is judged once per TypeRules (reasonCache_): a type made of
  // many copies of one class would otherwise be walked once per copy, which
  // grows exponentially with its depth. The answer depends on whether the
  // class is inside another type (std::future, STN-190), so that is part of
  // the key. Not kept: an answer that took the assumption above for a class
  // still being judged (it holds only inside that walk), and one given while
  // libraryInnerCause walks (which sets the assumptions back). The first
  // answer has already recorded its assumptions in assumed_.
  std::optional<std::string> recordReason(const CXXRecordDecl& decl) {
    const std::pair<const CXXRecordDecl*, bool> key{decl.getCanonicalDecl(), !inProgress_.empty()};
    if (!innerWalk_)
      if (auto it = reasonCache_.find(key); it != reasonCache_.end()) return it->second;
    const bool outerCut = std::exchange(reasonCut_, false);
    std::optional<std::string> why = uncachedRecordReason(decl);
    if (!innerWalk_ && !reasonCut_) reasonCache_.emplace(key, why);
    reasonCut_ = reasonCut_ || outerCut;
    return why;
  }
  std::optional<std::string> uncachedRecordReason(const CXXRecordDecl& decl) {
    std::optional<std::string> why = structuralRecordReason(decl);
    if (!why) return why;
    // En obetrodd std-mall: dess interna fält (`_M_t`) säger inget för
    // användaren. Domen är densamma, bara skälet pekar på trust-filen.
    if (std::optional<std::string> tmpl = untrustedStdTemplate(decl)) {
      if (threadName(*tmpl))
        return *tmpl == "std::future" || atomics::counterRecord(&decl) ? why : std::string(threadsNotSupported);
      // Strömmar: en trust-rad hjälper inte (STN-170 godtar bara de tre
      // standardströmmarna och en std::ostream&-parameter), så tipset pekar dit.
      if (streamTemplate(*tmpl))
        return recordName(decl) +
               " is not supported here: output goes to std::cout, std::cerr, std::clog, a std::ostream& parameter "
               "or a local std::ofstream or std::ostringstream (STN-170); input comes from std::cin, a "
               "std::istream& parameter or a local std::ifstream or std::istringstream (STN-171)";
      // A trust line helps only when the template arguments are value types:
      // otherwise the reason after it is the argument, so say that now.
      for (const TemplateArgument& arg : cast<ClassTemplateSpecializationDecl>(decl).getTemplateArgs().asArray())
        if (auto r = templateArgReason(arg, recordName(decl))) return r;
      return recordName(decl) + " is not a trusted type (add 'type " + *tmpl + "' to a trust file)";
    }
    return why;
  }

  // Mallnamnet för en specialisering av en publik std-mall i en systemheader
  // som inte står i trust-filen (och inte har en egen regel: STN-71, STN-88).
  std::optional<std::string> untrustedStdTemplate(const CXXRecordDecl& decl) const {
    const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(&decl);
    if (spec == nullptr) return std::nullopt;
    if (pork::library::projectDeclaration(decl)) return std::nullopt;
    std::string tmpl = withoutTemplateArgs(spec->getSpecializedTemplate()->getQualifiedNameAsString());
    if (!tmpl.starts_with("std::") || tmpl.find("::_") != std::string::npos) return std::nullopt;
    if (trust_.types.contains(tmpl) || tmpl == "std::initializer_list" || sharedOwnership(tmpl)) return std::nullopt;
    return tmpl;
  }

  // STN-88: why std::shared_ptr<T> / std::weak_ptr<T> is not a shared owner.
  std::optional<std::string> sharedOwnerReason(const ClassTemplateSpecializationDecl& spec, const std::string& name) {
    const TemplateArgumentList& args = spec.getTemplateArgs();
    if (args.size() == 0 || args[0].getKind() != TemplateArgument::Type)
      return name + " shares ownership (two values may be the same object)";
    QualType t = args[0].getAsType();
    if (t->isArrayType()) return name + " shares ownership of an array (not supported)";
    // STN-238: a self-locking class may be shared: its member functions lock.
    if (const CXXRecordDecl* el = t->getAsCXXRecordDecl();
        el != nullptr && selfLockingMutex(*el) != nullptr && !objectReason(*el))
      return std::nullopt;
    // STN-265: so may an atomic counter: its operations do not race.
    if (atomics::counterType(t)) {
      assumed_.insert("type std::atomic");
      return std::nullopt;
    }
    if (auto w = whyNotValue(t.getUnqualifiedType()))
      return name + " shares ownership (two values may be the same object) of " + typeName(t) +
             ", which is not a value type: " + *w;
    return std::nullopt;
  }

  std::optional<std::string> structuralRecordReason(const CXXRecordDecl& decl) {
    std::string name = recordName(decl);
    const auto* key = decl.getCanonicalDecl();
    if (!inProgress_.insert(key).second) {  // antagandet
      reasonCut_ = true;
      return std::nullopt;
    }
    struct Leave {
      std::set<const CXXRecordDecl*>& s;
      const CXXRecordDecl* k;
      ~Leave() { s.erase(k); }
    } leave{inProgress_, key};
    // STN-169: std::thread and std::jthread are no templates, and their one
    // field is an id: structurally a value. Anywhere (a container element,
    // a field) destroying or replacing a joinable one is std::terminate.
    // Only a trust file's `type std::thread` covers it.
    if (std::string qn = decl.getQualifiedNameAsString();
        (qn == "std::thread" || qn == "std::jthread") && !trust_.types.contains(qn) &&
        pork::library::systemDeclaration(decl))
      // std::thread: point to the form that is allowed. Its destructor
      // calls std::terminate on a thread that was not joined, also when
      // something throws before join(); std::jthread's joins.
      return qn == "std::thread"
                 ? std::string(threadsNotSupported) + "; a local std::jthread, whose destructor joins, is (STN-206)"
                 : std::string(threadsNotSupported);
    if (const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(&decl)) {
      std::string tmpl = withoutTemplateArgs(spec->getSpecializedTemplate()->getQualifiedNameAsString());
      // STN-71: en vy av en temporär array, aldrig en värdetyp (inte heller
      // med `type std::initializer_list` i trust-filen).
      if (tmpl == "std::initializer_list") return name + " is a view of a temporary array";
      // STN-265: an atomic counter or flag, on its own (a local, a
      // parameter, the object behind a std::shared_ptr): what may be done
      // with it is checked per call (atomics::counterCall) and between
      // threads by the loan model, which follows the variable, not a field
      // or an element.
      if (atomics::counterRecord(&decl)) {
        if (inProgress_.size() > 1)
          return std::string(threadsNotSupported) + "; an atomic counter is, on its own: " + name +
                 " inside another type is not (STN-265)";
        assumed_.insert("type std::atomic");
        return std::nullopt;
      }
      // STN-190: std::future<T> from std::async, T a value type or void. It
      // is a value only on its own (a local, a return value, a temporary):
      // inside another type (a container, a field, a capture) or default
      // constructed it may hold no shared state, and get() is then undefined
      // ([futures.unique.future]/3).
      if ((tmpl == "std::future" || tmpl == "std::__basic_future") &&
          pork::library::systemDeclaration(decl)) {
        if (inProgress_.size() > 1)
          return name + " inside another type, where it may hold no shared state (STN-190)";
        const TemplateArgumentList& args = spec->getTemplateArgs();
        if (args.size() != 1 || args[0].getKind() != TemplateArgument::Type)
          return name + " is not supported (STN-190)";
        QualType r = args[0].getAsType();
        if (!r->isVoidType())
          if (auto w = whyNotValue(r)) return name + " of " + typeName(r) + ", which is not a value type" + *w;
        if (borrows(r)) return name + " of " + typeName(r) + ", which may borrow (STN-190)";
        assumed_.insert("type std::future");
        return std::nullopt;
      }
      // STN-88: delat ägande. enable_shared_from_this är aldrig en värdetyp.
      // std::shared_ptr<T> och std::weak_ptr<T> är delade ägare (en egen
      // kategori) när T är en värdetyp och inte en array: två vägar kan vara
      // samma objekt, och det når bara läsningar (shallowConst). Utan trust
      // gäller den vanliga regeln nedan.
      if (tmpl == "std::enable_shared_from_this") return name + " shares ownership (two values may be the same object)";
      if (sharedOwnerTemplate(tmpl)) {
        if (auto r = sharedOwnerReason(*spec, name)) return r;
      }
      // STN-4: `type X` gäller bibliotekstyper (i en systemheader), vars
      // fält pork inte ska tolka. En typ i projektet prövas på sina fält som
      // vilken typ som helst: trust-filen kan inte göra ett handtag
      // (`std::vector<int>* p_`) till en värdetyp.
      if (trust_.types.contains(tmpl) && pork::library::systemDeclaration(decl)) {
        // STN-177: en ordnad behållare med <=, >=, == eller != som jämförare.
        if (int k = orderingArgument(tmpl); k >= 0 && static_cast<unsigned>(k) < spec->getTemplateArgs().size() &&
                                            spec->getTemplateArgs()[k].getKind() == TemplateArgument::Type)
          if (auto bad = invalidOrdering(spec->getTemplateArgs()[k].getAsType()))
            return name + " orders by " + *bad + ", which is not a strict weak ordering (STN-177, [alg.sorting])";
        // a comparator class that may change the elements it compares.
        if (int k = orderingArgument(tmpl); k >= 0 && static_cast<unsigned>(k) < spec->getTemplateArgs().size() &&
                                            spec->getTemplateArgs()[k].getKind() == TemplateArgument::Type)
          if (const CXXRecordDecl* cmp = spec->getTemplateArgs()[k].getAsType()->getAsCXXRecordDecl();
              cmp != nullptr && pork::library::projectDeclaration(*cmp))
            for (const FunctionDecl* op : comparingFunctions(cmp))
              if (auto bad = writingParameter(*op))
                return name + " orders by '" + cmp->getQualifiedNameAsString() + "::operator()' (" + *bad + ")" +
                       kWritingComparator;
        // ordered by std::less or std::greater (the default), the key
        // class's own operator< or operator> compares.
        if (int k = orderingArgument(tmpl); k >= 0 && static_cast<unsigned>(k) < spec->getTemplateArgs().size() &&
                                            spec->getTemplateArgs()[k].getKind() == TemplateArgument::Type &&
                                            spec->getTemplateArgs()[0].getKind() == TemplateArgument::Type)
          if (const CXXRecordDecl* cmp = spec->getTemplateArgs()[k].getAsType()->getAsCXXRecordDecl(); cmp != nullptr) {
            std::string cn = cmp->getQualifiedNameAsString();
            bool greater = cn == "std::greater" || cn == "std::ranges::greater";
            if (greater || cn == "std::less" || cn == "std::ranges::less")
              for (std::vector<const CXXRecordDecl*> keys = [&] {
                     std::vector<const CXXRecordDecl*> k;
                     orderedClasses(spec->getTemplateArgs()[0].getAsType(), k);
                     return k;
                   }();
                   const CXXRecordDecl* key : keys)
                for (const FunctionDecl* op : userOrdering(key, greater)) {
                  std::string shown = orderingName(*op);
                  if (auto bad = nonStrictBody(op) ? nonStrictBody(op) : nonStrictMember(op))
                    return name + " orders by " + shown + " (" + *bad + "), which is not a strict weak ordering (STN-177, [alg.sorting])";
                  if (auto bad = writingOrdering(*op)) return name + " orders by " + shown + " (" + *bad + ")" + kWritingComparator;
                  assumed_.insert("strict weak order " + shown);
                }
          }
        // a comparator class from the program is assumed to be a
        // strict weak order (the containers are not translated for Silver
        // with one).
        if (int k = orderingArgument(tmpl); k >= 0 && static_cast<unsigned>(k) < spec->getTemplateArgs().size() &&
                                            spec->getTemplateArgs()[k].getKind() == TemplateArgument::Type)
          if (const CXXRecordDecl* cmp = spec->getTemplateArgs()[k].getAsType()->getAsCXXRecordDecl();
              cmp != nullptr && !cmp->isLambda() &&
              pork::library::projectDeclaration(*cmp))
            assumed_.insert("strict weak order '" + cmp->getQualifiedNameAsString() + "::operator()'");
        // STN-89: std::unique_ptr<T, D> with T a class without a
        // definition (the opaque handle of a C library) and D a deleter
        // class of the program: checked code cannot read or write through
        // it (T has no members), and destroying or resetting it calls D,
        // which is checked (or trusted) there.
        bool opaque = tmpl == "std::unique_ptr" && opaqueHandle(*spec);
        for (unsigned i = 0; i < spec->getTemplateArgs().size(); ++i)
          if (!(opaque && i == 0))
            if (auto r = templateArgReason(spec->getTemplateArgs()[i], name, tmpl)) return r;
        assumed_.insert(typeAssumption(decl, tmpl));
        return std::nullopt;
      }
    } else if (std::string qn = decl.getQualifiedNameAsString();
               trust_.types.contains(qn) && pork::library::systemDeclaration(decl)) {
      // STN-4: `type X` för en vanlig klass i en
      // systemheader (std::filesystem::path): hela klassen, inga typargument.
      assumed_.insert("type " + qn);
      return std::nullopt;
    }
    const CXXRecordDecl* rd = decl.getDefinition();
    if (rd == nullptr) return name + " is incomplete";
    if (rd->isLambda()) {
      if (valueClosure(*rd)) return std::nullopt;
      return "lambda closure type";
    }
    if (rd->isUnion()) {  // STN-268
      if (pork::library::systemDeclaration(*rd)) return name + " is a union";
      return scalarUnionReason(*rd);
    }
    if (rd->isPolymorphic()) {
      // STN-216: a final class is never a base, so a copy of it is never a
      // slice and its dynamic type is its static type: a value, when its
      // fields (also in its bases) are values (polymorphicValue), no field
      // is mutable and no base is there twice.
      if (!rd->hasAttr<FinalAttr>() || !polymorphicValue(rd->getASTContext().getCanonicalTagType(rd)))
        return name + " is polymorphic";
      if (auto twice = repeatedBase(*rd)) return name + " has base " + *twice + " more than once";
      for (const Subobject& o : subobjects(*rd))
        if (o.field != nullptr && o.field->isMutable())
          return "field '" + o.field->getNameAsString() + "' of " + name + " is mutable";
      return std::nullopt;
    }
    // STN-2: icke-virtuella baser som själva är värdetyper (deras fält är en
    // del av objektet). Virtuella baser delar en underobjekt mellan vägar.
    if (rd->getNumVBases() != 0) return name + " has virtual base classes";
    // Samma bas med fält två gånger (D : L, R med L : B och R : B): två
    // B-delobjekt som lånemodellens vägar inte skiljer åt (d.L::v och d.R::v
    // blir båda d.v).
    if (auto twice = repeatedBase(*rd)) return name + " has base " + *twice + " more than once";
    for (const Subobject& o : subobjects(*rd)) {
      if (o.base != nullptr) {
        if (o.base->isVirtual()) return name + " has virtual base classes";
        if (auto w = whyNotValue(o.type())) return "base " + typeName(o.type()) + " of " + name + *w;
        continue;
      }
      std::string field = "field '" + o.field->getNameAsString() + "' of " + name;
      if (o.field->isMutable()) return field + " is mutable";
      switch (fieldKind(*o.field, *rd)) {
        case FieldKind::trusted:
          // STN-257: a field marked PORK_TRUSTED (a library's handle) is
          // opaque: the class is a value for its users when only trusted
          // code can touch or copy the field. Visible as an assumption.
          if (auto w = whyNotTrustedField(*o.field, *rd))
            return field + " is marked PORK_TRUSTED, but " + *w + " (STN-257)";
          assumed_.insert("trusted field " + o.field->getQualifiedNameAsString());
          continue;
        case FieldKind::pointer:
          // STN-106: an owning pointer field (RAII) is part of the value.
          // STN-172: an observing `const T*` is a loan that may be null.
          if (auto w = whyNotOwningField(*o.field, *rd)) {
            if (owning_.problem(*o.field) == std::nullopt)
              return field + " has type " + typeName(o.type()) + *w;
            if (auto ow = whyNotObservingField(*o.field, *rd))  // as above
              return field + " has type " + typeName(o.type()) +
                     (ow->empty() || ownershipAttempt(*o.field, *rd) ? *w : *ow);
          }
          continue;
        case FieldKind::portReference:
        case FieldKind::reference:
          // A reference field in an aggregate is a loan field that is never
          // null and never rebound (`struct R { const std::string& s; }`),
          // like a pointer the loan model follows (STN-158). A port
          // reference is none in a value type.
          if (auto w = whyNotReferenceField(o.type(), *rd)) return field + " has type " + typeName(o.type()) + *w;
          continue;
        case FieldKind::iterator:
          if (auto it = iteratorField(o.type(), *rd); it && !it->empty())
            return field + " has type " + typeName(o.type()) + *it;
          continue;
        case FieldKind::portArray:  // no port in a value type: judged by its type
        case FieldKind::other:
          // STN-260 in C++: `const T *p[N]` in an aggregate that is a struct
          // of C, each element an observing pointer field (STN-172).
          if (cObservingArray(*o.field)) {
            QualType element = ctx_.getAsConstantArrayType(o.type())->getElementType();
            if (auto ow = whyNotObservingPointer(element, *o.field, *rd); ow && !ow->empty())
              return field + " has type " + typeName(o.type()) + " (element type " + typeName(element) + *ow + ")";
            else if (!ow)
              break;
          }
          if (auto w = whyNotFieldType(o.type())) return field + " has type " + typeName(o.type()) + *w;
          continue;
      }
    }
    // STN-53, STN-158: two reference fields that may refer to the same
    // object, as for an object type. Writes through one change the other,
    // which the class's member functions cannot see. A plain data aggregate
    // whose reference fields are all its own is exempt: they are loan fields
    // (STN-158), followed per field.
    if (auto two = aliasingReferenceFields(*rd)) return name + *two;
    // STN-72: egna kopierings-/flyttfunktioner gör inte typen till en
    // icke-värdetyp (fälten är värden, så en kopia kan inte dela minne). De
    // är funktioner som granskas, och varje implicit anrop av dem är ett
    // anrop (STN-23, STN-67).
    return std::nullopt;
  }

  // STN-172: ett observerande pekarfält `const T*`: inte ägande, T en
  // värdetyp eller icke-polymorf objekttyp (som STN-112), inget delete av
  // fältet i klassen, inte i en union, och T når inte klassen (en graf).
  std::optional<std::string> whyNotObservingField(const FieldDecl& f, const CXXRecordDecl& rd) {
    return whyNotObservingPointer(f.getType(), f, rd);
  }

  // STN-172 for the type t of f, or of each element of f (cObservingArray).
  std::optional<std::string> whyNotObservingPointer(QualType t, const FieldDecl& f, const CXXRecordDecl& rd) {
    if (t.isVolatileQualified()) return " (volatile)";
    QualType pointee = t->getPointeeType();
    if (pointee.isVolatileQualified()) return "";
    if (pointee->isVoidType() || pointee->isFunctionType() || pointee->isPointerType() || pointee->isArrayType() ||
        pointee->isMemberPointerType())
      return "";
    // Bara egna klasser: en std-typs pekarfält är dess implementation
    // (std::span<const T, N>, __normal_iterator), som STN-4 inte tolkar.
    if (pork::library::systemDeclaration(rd)) return "";
    if (rd.isUnion()) return " (a pointer field in a union)";
    if (const CXXRecordDecl* prd = pointee->getAsCXXRecordDecl();
        prd != nullptr && prd->hasDefinition() && prd->getDefinition()->isPolymorphic())
      return " (pointer to a polymorphic type)";
    // Grafen före målets typ: en cykel (`A { const B* b; }`, `B { const A* a; }`)
    // skulle annars pröva A och B om varandra utan slut.
    if (graphReaches(pointee, rd))
      return " (" + typeName(pointee.getUnqualifiedType()) + " reaches " + recordName(rd) +
             ": a link in a graph, not a loan, STN-172)";
    // STN-181: `const T*` to a class without a definition in the unit: code
    // here cannot read, call or index through it, only copy, compare and
    // pass it on. A class template specialization may be completed when it
    // is used, so it is judged as before.
    if (opaqueClass(pointee) && pointee.isConstQualified()) {
      if (deletesField(f, rd)) return " (the class deletes it)";
      return std::nullopt;
    }
    if (auto w = whyNotObject(pointee.getUnqualifiedType())) return *w;
    if (deletesField(f, rd)) return " (the class deletes it)";
    return std::nullopt;
  }

  // STN-260: a pointer field of a struct of C: an observing pointer
  // `const T *` (STN-172) to a value type, or a handle `const struct E *`
  // to a struct the unit only declares (STN-181). nullopt when it is one;
  // otherwise the end of the reason, after the field's name.
  std::optional<std::string> whyNotCObservingField(QualType t, const RecordDecl& owner) {
    const std::string later = " (STN-260: only `const T *` is a pointer field of a struct of C";
    if (t.isVolatileQualified()) return " is volatile (STN-260)";
    if (t.isRestrictQualified()) return " is a restrict pointer" + later + ")";
    QualType pointee = t->getPointeeType();
    if (pointee->isVoidType()) return " is a void pointer" + later + ")";
    if (pointee->isFunctionType()) return " is a function pointer" + later + ")";
    if (pointee->isPointerType()) return " is a pointer to a pointer" + later + ")";
    if (pointee.isVolatileQualified()) return " is a pointer to volatile" + later + ")";
    if (pointee->isAtomicType()) return " is a pointer to _Atomic" + later + ")";
    if (!pointee.isConstQualified())
      return " is a pointer to non-const " + typeName(pointee) + later +
             ", an observing pointer; one the struct may write through or free is ownership, not yet)";
    if (pointee->isArrayType()) return " is a pointer to an array" + later + ")";
    if (opaqueClass(pointee)) return std::nullopt;  // STN-181: a handle
    if (pointee->isUnionType()) return " points to a union" + later + ")";
    if (cGraphReaches(pointee, owner))
      return " points to " + typeName(pointee.getUnqualifiedType()) + ", which reaches " +
             typeName(ctx_.getCanonicalTagType(&owner)) + " (a link in a graph, not a loan, STN-172)";
    if (auto w = whyNotValue(pointee.getUnqualifiedType()))
      return " points to " + typeName(pointee.getUnqualifiedType()) + ", which is no value type" + *w;
    return std::nullopt;
  }

  // Does a struct of C of type `from` reach the struct `target` through its
  // fields (pointer fields and arrays too), transitively?
  static bool cGraphReaches(QualType from, const RecordDecl& target) {
    std::set<const Type*> seen;
    return cGraphReaches(from, target, seen);
  }
  static bool cGraphReaches(QualType from, const RecordDecl& target, std::set<const Type*>& seen) {
    from = from.getCanonicalType().getUnqualifiedType();
    while (from->isPointerType() || from->isArrayType()) {
      from = from->isPointerType() ? from->getPointeeType() : QualType(from->getArrayElementTypeNoTypeQual(), 0);
      from = from.getCanonicalType().getUnqualifiedType();
    }
    const RecordDecl* rd = from->getAsRecordDecl();
    if (rd == nullptr || (rd = rd->getDefinition()) == nullptr) return false;
    if (rd->getCanonicalDecl() == target.getCanonicalDecl()) return true;
    if (!seen.insert(from.getTypePtr()).second) return false;
    for (const FieldDecl* fd : rd->fields())
      if (cGraphReaches(fd->getType(), target, seen)) return true;
    return false;
  }

  // STN-181: a class (not a template specialization) declared but not
  // defined in the unit; in C a struct (STN-260).
  static bool opaqueClass(QualType t) {
    const auto* rt = t.getCanonicalType()->getAs<RecordType>();
    if (rt == nullptr) return false;
    const RecordDecl* rd = rt->getDecl();
    return !isa<ClassTemplateSpecializationDecl>(rd) && rd->getDefinition() == nullptr && !rd->isUnion();
  }

  // Når ett objekt av typen `from` klassen `target` genom fält (också
  // referens- och pekarfält), baser eller typargument, transitivt?
  bool graphReaches(QualType from, const CXXRecordDecl& target) {
    std::set<const Type*> seen;
    return graphReaches(from, target, seen);
  }
  bool graphReaches(QualType from, const CXXRecordDecl& target, std::set<const Type*>& seen) {
    from = from.getNonReferenceType().getCanonicalType().getUnqualifiedType();
    while (from->isPointerType() || from->isArrayType()) {
      from = from->isPointerType() ? from->getPointeeType() : QualType(from->getArrayElementTypeNoTypeQual(), 0);
      from = from.getCanonicalType().getUnqualifiedType();
    }
    const CXXRecordDecl* rd = from->getAsCXXRecordDecl();
    if (rd == nullptr || (rd = rd->getDefinition()) == nullptr) return false;
    if (rd->getCanonicalDecl() == target.getCanonicalDecl()) return true;
    if (!seen.insert(from.getTypePtr()).second) return false;
    for (const CXXBaseSpecifier& b : rd->bases())
      if (graphReaches(b.getType(), target, seen)) return true;
    for (const FieldDecl* fd : rd->fields())
      if (graphReaches(fd->getType(), target, seen)) return true;
    if (const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(rd))
      for (QualType arg : typeArguments(*spec))
        if (graphReaches(arg, target, seen)) return true;
    return false;
  }

  // a class that deletes its non-const T* field tries to own it.
  static bool ownershipAttempt(const FieldDecl& f, const CXXRecordDecl& rd) {
    return !f.getType()->getPointeeType().isConstQualified() && deletesField(f, rd);
  }

  // Ett delete-uttryck på fältet i någon av klassens medlemsfunktioner.
  static bool deletesField(const FieldDecl& f, const CXXRecordDecl& rd) {
    struct Finder : DynamicRecursiveASTVisitor {
      const FieldDecl& f;
      bool found = false;
      explicit Finder(const FieldDecl& f) : f(f) {}
      bool VisitCXXDeleteExpr(CXXDeleteExpr* d) override {
        if (const auto* m = dyn_cast<MemberExpr>(d->getArgument()->IgnoreParenImpCasts()); m != nullptr && m->getMemberDecl() == &f)
          found = true;
        return true;
      }
    } finder(f);
    for (const CXXMethodDecl* m : rd.methods())
      if (const FunctionDecl* def = m->getDefinition(); def != nullptr && def->getBody() != nullptr)
        finder.TraverseStmt(def->getBody());
    return finder.found;
  }

  // STN-53, STN-158: " has reference fields 'a' and 'b' that may refer to
  // the same object" for a value type whose context references (also those
  // of its fields) may share their target, unless it is a plain data
  // aggregate and every one of them is its own field.
  std::optional<std::string> aliasingReferenceFields(const CXXRecordDecl& rd) {
    std::vector<HiddenRef> refs = hiddenRefs(ctx_.getCanonicalTagType(&rd));
    if (refs.size() < 2) return std::nullopt;
    if (plainAggregate(rd) &&
        std::ranges::all_of(refs, [&](const HiddenRef& h) { return h.field->getParent() == rd.getDefinition(); }))
      return std::nullopt;
    for (std::size_t i = 0; i < refs.size(); ++i)
      for (std::size_t j = i + 1; j < refs.size(); ++j)
        if (reaches(refs[i].type, refs[j].type) || reaches(refs[j].type, refs[i].type))
          return " has reference fields '" + refs[i].field->getNameAsString() + "' and '" +
                 refs[j].field->getNameAsString() + "' that may refer to the same object";
    return std::nullopt;
  }

  // STN-158: a reference field keeps a class of the program a value type
  // when its target is a value type (referenceFieldClass).
  std::optional<std::string> whyNotReferenceField(QualType t, const CXXRecordDecl& rd) {
    if (!referenceFieldClass(rd)) return "";
    QualType pointee = t->getPointeeType();
    if (pointee.isVolatileQualified()) return "";
    if (auto w = whyNotValue(pointee.getUnqualifiedType())) return *w;
    return std::nullopt;
  }

  // STN-106: varför fältet inte är ett ägande fält med en värdetyp. Formen
  // förklaras bara för klasser med egen destruktor (ett försök till RAII);
  // annars är skälet bara pekartypen.
  std::optional<std::string> whyNotOwningField(const FieldDecl& f, const CXXRecordDecl& rd) {
    if (auto p = owning_.problem(f)) {
      const CXXDestructorDecl* d = rd.getDestructor();
      // A field the class allocates with new[]: why it is not an array
      // owner, rather than the scalar owner's check.
      if (d != nullptr && d->isUserProvided())
        if (auto a = arrayOwnerProblem(f))
          return " (not an array owner, STN-106: " + *a +
                 "; an array owner is a closed class with one private pointer to arithmetic elements and one "
                 "private std::size_t length, or use std::unique_ptr<T[]> or std::vector<T>)";
      if (d != nullptr && d->isUserProvided()) return " (not an owning field, STN-106: " + *p + ")";
      return "";
    }
    QualType pointee = f.getType()->getPointeeType();
    if (auto w = whyNotValue(pointee.getUnqualifiedType())) return " (owns " + typeName(pointee) + *w + ")";
    if (carriesLoans(pointee))
      return " (owns " + typeName(pointee) + " which can carry a loan, STN-106)";
    return std::nullopt;
  }

  OwningFields& owning() { return owning_; }

  // Parametrar: värdetyp, const T& (läsparameter) eller T& (in out) där T är
  // en värdetyp. Aliasing mellan referensparametrar stoppas hos anroparen.
  Reason paramReason(const ParmVarDecl& p) {
    QualType t = p.getType();
    std::string head = "parameter '" + p.getNameAsString() + "' has type " + typeName(t);
    // STN-190: a std::future parameter may hold no shared state (the caller
    // need not be Stone); only a local from std::async is known to.
    if (isFutureType(t.getNonReferenceType()))
      return head + ", which may hold no shared state (STN-190)";
    // STN-211: a std::stop_token by value or const&, only asked whether a
    // stop was requested; its stop state is synchronized by the library
    // ([thread.stoptoken.intro]).
    if (isStopToken(t.getNonReferenceType())) {
      if (t->isReferenceType() && !t.getNonReferenceType().isConstQualified())
        return head + ": only a std::stop_token by value or const& (STN-211)";
      return std::nullopt;
    }
    // a closure that captures by reference, as a parameter (value,
    // const& or forwarding reference): the caller counts the captures as
    // arguments of the call. Inside, the closure can only be called or passed
    // on as such a parameter: it is no value type, so it cannot be kept in a
    // local, a field or a global, or returned.
    if (const CXXRecordDecl* rd = t.getNonReferenceType()->getAsCXXRecordDecl();
        rd != nullptr && borrowingClosure(*rd))
      return std::nullopt;
    // STN-51: a port array by value or const&: N port references from the
    // caller. A non-const reference could rebind the caller's elements.
    if (isPortArray(t.getNonReferenceType()) &&
        (!t->isReferenceType() || t.getNonReferenceType().isConstQualified()))
      return std::nullopt;
    // std::span<const T> som värde: en läsvy, som const std::vector<T>& (Span.hpp).
    if (const auto* spec = constSpanSpec(t); spec != nullptr && !t->isReferenceType()) {
      if (auto w = whyNotValue(spanElement(*spec))) return head + *w;
      return std::nullopt;
    }
    // STN-71: std::initializer_list<T> som värde: en läsvy av anroparens
    // temporära array, som lever hela anropet.
    if (readOnlyListReference(t)) return std::nullopt;
    if (auto element = initializerListElement(t); element && !t->isReferenceType()) {
      if (auto w = whyNotListElement(*element)) return head + *w;
      return std::nullopt;
    }
    if (const auto* ref = t->getAs<LValueReferenceType>()) {
      // STN-75: `const T (&a)[N]`, `T (&a)[N]`: en ägd array genom referens.
      if (ref->getPointeeType()->isConstantArrayType()) {
        if (auto w = whyNotOwnedArray(ref->getPointeeType())) return head + *w;
        return std::nullopt;
      }
      if (auto w = whyNotObject(ref->getPointeeType())) return head + *w;
      return std::nullopt;
    }
    // STN-72: T&& i flyttkonstruktorn och flyttilldelningen av T själv, som
    // en T& (anroparen har gett upp värdet: std::move(x), STN-57, eller en
    // temporär).
    if (isMoveSource(p)) {
      if (auto w = whyNotValue(t.getNonReferenceType())) return head + *w;
      return std::nullopt;
    }
    // STN-72: any other T&& (a sink `set(std::string&& s)`, a forwarding
    // reference once instantiated) is a writable reference as T& is: the
    // caller gives a temporary or an object it gave up (std::move(x)), and
    // aliasing between reference parameters is checked at the calls (G3).
    if (const auto* rref = t->getAs<RValueReferenceType>()) {
      if (rref->getPointeeType()->isConstantArrayType()) {
        if (auto w = whyNotOwnedArray(rref->getPointeeType())) return head + *w;
        return std::nullopt;
      }
      if (auto w = whyNotObject(rref->getPointeeType())) return head + *w;
      return std::nullopt;
    }
    // STN-112: en observerande pekare till en värde- eller (icke-polymorf)
    // objekttyp; lånen och null följer lånemodellen.
    // a pointer to a polymorphic type is a reference that may be null;
    // arithmetic and indexing stay rejected for every pointer (STN-39), so a
    // Base* cannot step into an array of Derived ([expr.add]/6).
    if (t->isPointerType()) {
      QualType pointee = t->getPointeeType();
      if (isLoanValue(t)) return std::nullopt;
      // STN-223: a function pointer parameter whose targets are the
      // functions the unit's calls give it (FunctionPointer.hpp); its
      // signature is checked with the body (Checker::functionPointerLocal).
      if (pointee->isFunctionType() && localFunctionPointer(p)) {
        if (openFunctionPointer(p)) return std::nullopt;  // STN-234: Checker::functionPointerLocal
        auto targets = pointerTargets(p);
        if (!targets) return head + ": " + targets.error() + " (STN-223)";
        return std::nullopt;
      }
      if (pointee->isVoidType() || pointee->isFunctionType()) return head;
      if (auto w = whyNotObject(pointee)) return head + *w;
      return head;
    }
    // a std iterator by value (`template <class It> void
    // my_sort(It first, It last)`): a position in the caller's object, as a
    // local iterator. Iterator parameters of one type point into one object;
    // the loan model has the callers show it.
    if (stdIteratorType(t) && isLoanValue(t)) return std::nullopt;
    if (auto w = whyNotValue(t)) return head + *w;
    return std::nullopt;
  }

  // a std iterator class (it has iterator_category), not a view.
  static bool stdIteratorType(QualType t) {
    const CXXRecordDecl* rd = t.getCanonicalType()->getAsCXXRecordDecl();
    if (rd == nullptr || !rd->hasDefinition() || !isGslPointerRecord(*rd)) return false;
    if (pork::library::projectDeclaration(*rd)) return false;
    std::string n = rd->getQualifiedNameAsString();
    if (!n.starts_with("std::") && !n.starts_with("__gnu_cxx::")) return false;
    return !rd->lookup(&rd->getASTContext().Idents.get("iterator_category")).empty();
  }

  // std::locale::facet or a facet of the library's (std::numpunct<char>):
  // its state is private to the library's locale code.
  static bool localeFacet(const CXXRecordDecl& rd) {
    if (pork::library::projectDeclaration(rd)) return false;
    if (rd.getQualifiedNameAsString() == "std::locale::facet") return true;
    const CXXRecordDecl* def = rd.getDefinition();
    if (def == nullptr) return false;
    return !def->forallBases([](const CXXRecordDecl* b) {
      return b->getQualifiedNameAsString() != "std::locale::facet";
    });
  }

  // Parametern T&& i T(T&&) eller T::operator=(T&&).
  static bool isMoveSource(const ParmVarDecl& p) {
    if (!p.getType()->isRValueReferenceType()) return false;
    const auto* md = dyn_cast_or_null<CXXMethodDecl>(p.getDeclContext());
    if (md == nullptr) return false;
    const auto* ctor = dyn_cast<CXXConstructorDecl>(md);
    return (ctor != nullptr && ctor->isMoveConstructor()) || md->isMoveAssignmentOperator();
  }

  // Medlemsfunktioner: `this` är en const T& (const-metod) eller T& (övriga).
  Reason methodReason(const CXXMethodDecl& md) {
    if (md.isStatic()) return std::nullopt;  // ingen this: som en fri funktion
    // STN-7: an explicit object member function (`this const auto& self`) is
    // a free function whose first parameter is the object, checked as one.
    if (md.isExplicitObjectMemberFunction()) return std::nullopt;
    if (md.isVolatile()) return "volatile member function";
    if (auto r = objectReason(*md.getParent()))
      return "member of non-object type " + recordName(*md.getParent()) + " (" + *r + ")";
    return std::nullopt;
  }

 private:
  std::optional<std::string> templateArgReason(const TemplateArgument& a, const std::string& owner,
                                              const std::string& tmpl = "") {
    if (a.getKind() == TemplateArgument::Pack) {
      for (const TemplateArgument& p : a.pack_elements())
        if (auto r = templateArgReason(p, owner, tmpl)) return r;
      return std::nullopt;
    }
    if (a.getKind() != TemplateArgument::Type) return std::nullopt;  // heltal o.d.
    // STN-241: the node allocator of a node handle (libstdc++'s
    // std::allocator<_Rb_tree_node<V>> or <__detail::_Hash_node<V, b>>) is
    // the container's: the element types are its other arguments, checked
    // as usual.
    if (tmpl == "std::_Node_handle" || tmpl == "std::_Node_handle_common")
      if (const auto* al = dyn_cast_or_null<ClassTemplateSpecializationDecl>(a.getAsType()->getAsCXXRecordDecl());
          al != nullptr && al->getQualifiedNameAsString() == "std::allocator" && al->getTemplateArgs().size() == 1 &&
          al->getTemplateArgs()[0].getKind() == TemplateArgument::Type)
        if (const auto* node = al->getTemplateArgs()[0].getAsType()->getAsCXXRecordDecl();
            node != nullptr && (node->getQualifiedNameAsString() == "std::_Rb_tree_node" ||
                                node->getQualifiedNameAsString() == "std::__detail::_Hash_node"))
          return std::nullopt;
    // STN-199: the signature of a std::function: a result that is void or a
    // value type, parameters that are value types or references to them.
    if (tmpl == "std::function") {
      const auto* ft = a.getAsType()->getAs<FunctionProtoType>();
      if (ft == nullptr || ft->isVariadic())
        return "template argument " + typeName(a.getAsType()) + " of " + owner + " is not a function signature";
      if (QualType r = ft->getReturnType(); !r->isVoidType())
        if (auto w = whyNotValue(r))
          return "the result " + typeName(r) + " of " + owner + " is not a value type" + *w + " (STN-199)";
      for (QualType p : ft->getParamTypes())
        if (auto w = whyNotValue(p.getNonReferenceType()))
          return "the parameter " + typeName(p) + " of " + owner + " is not a value type or a reference to one" + *w +
                 " (STN-199)";
      return std::nullopt;
    }
    // STN-238: a shared owner of a self-locking class (and the library's
    // control block for it): its member functions lock.
    if (const CXXRecordDecl* el = a.getAsType()->getAsCXXRecordDecl();
        el != nullptr && selfLockingMutex(*el) != nullptr && sharedOwnerTemplate(withoutTemplateArgs(tmpl.empty() ? owner : tmpl)) &&
        !objectReason(*el))
      return std::nullopt;
    // STN-265: and of an atomic counter: its operations do not race.
    if (atomics::counterType(a.getAsType()) && sharedOwnerTemplate(withoutTemplateArgs(tmpl.empty() ? owner : tmpl)))
      return std::nullopt;
    // STN-199: a std::function inside another std template: std code may
    // make it from a callable (`v.emplace_back(lambda)`) where its
    // conversion is not checked.
    if (stdFunction(a.getAsType()))
      return "template argument " + typeName(a.getAsType()) + " of " + owner +
             ": std code may make it from a callable that pork does not see (STN-199)";
    // a closure type, even a value one, is no argument of a std class
    // template: std code may call it (a comparator, a hash) where no lambda
    // body is checked (`std::set<int, decltype(cmp)>` default-constructs one).
    if (const CXXRecordDecl* rd = a.getAsType()->getAsCXXRecordDecl(); rd != nullptr && rd->isLambda())
      return "template argument " + typeName(a.getAsType()) + " of " + owner + " is a lambda closure type";
    // [unique.ptr.runtime]: std::unique_ptr<T[]> owns an array of T on the
    // heap, made by new T[n] or make_unique<T[]>(n); its deleter is
    // default_delete<T[]>. The array is T's: a value type when T is one.
    if ((tmpl == "std::unique_ptr" || tmpl == "std::default_delete") && a.getAsType()->isIncompleteArrayType()) {
      QualType element = a.getAsType()->getAsArrayTypeUnsafe()->getElementType();
      if (auto w = whyNotValue(element))
        return "template argument " + typeName(a.getAsType()) + " of " + owner + " is not a value type" + *w;
      return std::nullopt;
    }
    // std::unique_ptr<B> for a polymorphic base B with a virtual
    // destructor. Destroying it runs the destructor of whatever class D the
    // pointer owns: "dispatch B::~B".
    if ((tmpl == "std::unique_ptr" || tmpl == "std::default_delete") && polymorphicBase(a.getAsType())) {
      const CXXRecordDecl* rd = a.getAsType()->getAsCXXRecordDecl()->getDefinition();
      assumed_.insert("dispatch " + rd->getDestructor()->getQualifiedNameAsString());
      return std::nullopt;
    }
    // STN-197: std::polymorphic<B> (and its std::allocator<B>) for a
    // polymorphic base B, as std::unique_ptr<B>: the object is of a class D
    // derived from B, destroyed and copied as a D.
    if (tmpl == "std::polymorphic") {
      QualType b = a.getAsType();
      if (const auto* al = dyn_cast_or_null<ClassTemplateSpecializationDecl>(b->getAsCXXRecordDecl());
          al != nullptr && al->getQualifiedNameAsString() == "std::allocator" && al->getTemplateArgs().size() == 1 &&
          al->getTemplateArgs()[0].getKind() == TemplateArgument::Type)
        b = al->getTemplateArgs()[0].getAsType();
      if (polymorphicBase(b)) {
        const CXXRecordDecl* rd = b->getAsCXXRecordDecl()->getDefinition();
        assumed_.insert("dispatch " + rd->getDestructor()->getQualifiedNameAsString());
        return std::nullopt;
      }
    }
    // STN-160: en observerande pekare (lånevärde, STN-39/112) som element i
    // en betrodd std-mall (`std::vector<const Pass*>`): lånen och null följer
    // lånemodellen, som för en behållare av vyer (STN-93).
    if (observingPointer(a.getAsType())) return std::nullopt;
    // STN-4: `void` (också const void) lagrar inget: `std::expected<void, E>`
    // håller bara E, `std::less<>` ingenting. `void*` är en pekare och prövas
    // som en sådan.
    if (a.getAsType()->isVoidType()) return std::nullopt;
    if (auto w = whyNotValue(a.getAsType()))
      return "template argument " + typeName(a.getAsType()) + " of " + owner +
             " is not a value type" + *w;
    return std::nullopt;
  }

  // std::unique_ptr<T, D>: T a class without a definition, D a class of the
  // program (not std::default_delete, which cannot delete an incomplete T).
  bool opaqueHandle(const ClassTemplateSpecializationDecl& spec) const {
    const auto& args = spec.getTemplateArgs();
    if (args.size() != 2 || args[0].getKind() != TemplateArgument::Type || args[1].getKind() != TemplateArgument::Type)
      return false;
    const CXXRecordDecl* t = args[0].getAsType()->getAsCXXRecordDecl();
    const CXXRecordDecl* d = args[1].getAsType()->getAsCXXRecordDecl();
    return t != nullptr && t->getDefinition() == nullptr && !isa<ClassTemplateSpecializationDecl>(t) && d != nullptr &&
           pork::library::projectDeclaration(*d);
  }

  static bool userProvidedSpecialMemberIn(const std::set<const CXXRecordDecl*>& classes) {
    for (const CXXRecordDecl* k : classes)
      if (const CXXRecordDecl* d = k->getDefinition(); d != nullptr && userProvidedSpecialMember(*d)) return true;
    return false;
  }

  static std::optional<std::string> userProvidedSpecialMember(const CXXRecordDecl& rd) {
    for (const CXXConstructorDecl* c : rd.ctors()) {
      if (c->isCopyConstructor() && c->isUserProvided()) return "copy constructor";
      if (c->isMoveConstructor() && c->isUserProvided()) return "move constructor";
    }
    for (const CXXMethodDecl* m : rd.methods()) {
      if (m->isCopyAssignmentOperator() && m->isUserProvided()) return "copy assignment operator";
      if (m->isMoveAssignmentOperator() && m->isUserProvided()) return "move assignment operator";
    }
    return std::nullopt;  // en egen destruktor är tillåten (STN-68)
  }

 public:
  const ASTContext& context() const { return ctx_; }

 private:
  const ASTContext& ctx_;
  PrintingPolicy policy_;
  const TrustList& trust_;
  Assumptions& assumed_;
  const LoanSummaries* summaries_;
  std::set<const CXXRecordDecl*> inProgress_;  // recordReason på väg ner (STN-63)
  std::map<std::pair<const CXXRecordDecl*, bool>, std::optional<std::string>> reasonCache_;  // recordReason
  bool reasonCut_ = false;  // an answer under way took the STN-63 assumption
  // STN-179: classes whose user-provided copy and move members objectReason
  // leaves out (badFieldsOnly).
  std::set<const CXXRecordDecl*> specialMembersIgnored_;
  std::set<const CXXRecordDecl*> objectInProgress_;  // objectReason on the way down
  OwningFields owning_;                         // STN-106
};

}  // namespace pork::localcheck
