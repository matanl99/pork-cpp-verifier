#pragma once

// RAII med ett ägande pekarfält (STN-106). Delas av LocalCheck (typregeln och
// new/delete) och LoanCheck (fältet som en std::unique_ptr<T>).
//
// Ett fält `T* f` i en klass C är ägande när C tar objektet i konstruktorerna,
// släpper det i destruktorn och gör allt annat med det inuti C. Kontrollen är
// syntaktisk och stannar inom C: f är private, C har inga vänner, inga
// nästlade eller lokala klasser, och alla medlemsfunktioner är definierade i
// klassdefinitionen. Då kommer ingen annan kod åt f (åtkomstkontrollen), och
// alla användningar syns i varje TU som ser klassen.
//
// `ownedFieldProblem(f)`: nullopt = formen stämmer (T:s värdetyp prövas av
// typregeln). `OwningUses::sanctioned`: new- och delete-uttrycken som formen
// godtar, och `o.f` i std::exchange(o.f, nullptr).

#include <clang/AST/ASTContext.h>
#include <clang/AST/DeclCXX.h>
#include <clang/AST/DeclFriend.h>
#include <clang/AST/DeclTemplate.h>
#include <clang/AST/Expr.h>
#include <clang/AST/ExprCXX.h>
#include <clang/AST/StmtCXX.h>

#include "OwnerSlot.hpp"

#include <algorithm>
#include <array>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace pork {

struct OwningUses {
  std::set<const clang::Expr*> sanctioned;  // new, delete, o.f i std::exchange
};

// A method effect belongs to a verified field, never to a method name.
struct OwnerTransition {
  struct Slots {
    OwnerSlot receiver, peer;
    void join(const Slots& other) {
      receiver.join(other.receiver);
      peer.join(other.peer);
    }
    bool operator==(const Slots&) const = default;
  };
  struct Exit {
    Slots normal;
    std::optional<Slots> exceptional;
  };
  const clang::FieldDecl* field = nullptr;
  bool hasPeer = false;
  bool releases = false;
  // Index by receiver occupancy, then peer occupancy. Same-object calls
  // have just one independent input and are checked separately.
  std::array<std::array<Exit, 2>, 2> distinct;
  std::array<Exit, 2> same;
};
struct OwnerProof {
  OwningUses uses;
  std::map<const clang::CXXMethodDecl*, OwnerTransition> effects;
};
bool testOwnerFlow();
bool primaryOwnerFlow();
std::optional<OwnerProof> proveOwnerMethods(const clang::FieldDecl&, std::optional<std::string>&);

namespace owning_detail {

// Uttrycket namnger fältet (som medlem eller som medlemspekare `&C::f`).
inline bool mentionsField(const clang::Stmt* s, const clang::FieldDecl& f) {
  using namespace clang;
  if (s == nullptr) return false;
  if (const auto* m = dyn_cast<MemberExpr>(s); m != nullptr && m->getMemberDecl() == &f) return true;
  if (const auto* r = dyn_cast<DeclRefExpr>(s); r != nullptr && r->getDecl() == &f) return true;
  for (const Stmt* c : s->children())
    if (mentionsField(c, f)) return true;
  return false;
}

using namespace clang;

inline const Expr* skipParens(const Expr* e) {
  for (;;) {
    e = e->IgnoreParens();
    if (const auto* w = dyn_cast<ExprWithCleanups>(e)) {
      e = w->getSubExpr();
      continue;
    }
    return e;
  }
}

// this->f (implicit eller explicit this).
inline bool isThisField(const Expr* e, const FieldDecl& f) {
  const auto* m = dyn_cast<MemberExpr>(skipParens(e));
  return m != nullptr && m->getMemberDecl() == &f && m->isArrow() &&
         isa<CXXThisExpr>(m->getBase()->IgnoreParenImpCasts());
}

inline bool nullConstant(const Expr* e, ASTContext& ctx) {
  return e->IgnoreParenImpCasts()->isNullPointerConstant(ctx, Expr::NPC_ValueDependentIsNotNull) != Expr::NPCK_NotNull;
}

inline bool globalAllocation(const FunctionDecl* fn) {
  return fn != nullptr && fn->isReplaceableGlobalAllocationFunction() &&
         fn->getDeclContext()->getRedeclContext()->isTranslationUnit();  // <new>: extern "C++"
}

// `new T(...)` / `new T{...}`: ingen array, ingen placering, globala operator new.
inline const CXXNewExpr* plainNew(const Expr* e, QualType pointee, ASTContext& ctx) {
  const auto* n = dyn_cast<CXXNewExpr>(skipParens(e)->IgnoreImpCasts());
  if (n == nullptr || n->isArray() || n->getNumPlacementArgs() != 0) return nullptr;
  if (!globalAllocation(n->getOperatorNew())) return nullptr;
  // operator delete finns bara när initieringen kan kasta.
  if (n->getOperatorDelete() != nullptr && !globalAllocation(n->getOperatorDelete())) return nullptr;
  if (!ctx.hasSameUnqualifiedType(n->getAllocatedType(), pointee)) return nullptr;
  return n;
}

// std::exchange(o.f, nullptr) med o = parametern `self` (C&&): o.f, annars nullptr.
inline const MemberExpr* exchangeFrom(const Expr* e, const FieldDecl& f, const ParmVarDecl* self, ASTContext& ctx) {
  if (self == nullptr) return nullptr;
  const auto* c = dyn_cast<CallExpr>(skipParens(e)->IgnoreImpCasts());
  const FunctionDecl* fn = c != nullptr ? c->getDirectCallee() : nullptr;
  if (fn == nullptr || fn->getQualifiedNameAsString() != "std::exchange" || c->getNumArgs() != 2) return nullptr;
  if (!nullConstant(c->getArg(1)->IgnoreImplicit(), ctx)) return nullptr;
  const auto* m = dyn_cast<MemberExpr>(skipParens(c->getArg(0)));
  if (m == nullptr || m->getMemberDecl() != &f || m->isArrow()) return nullptr;
  const auto* dr = dyn_cast<DeclRefExpr>(m->getBase()->IgnoreParenImpCasts());
  return dr != nullptr && dr->getDecl() == self ? m : nullptr;
}

// Flyttkonstruktorns handskrivna form av std::exchange(o.f, nullptr):
//   C(C&& o) : f(o.f) { o.f = nullptr; ... }
// där nollningen är kroppens första sats. Mellan stegen körs bara de andra
// fältens initierare, som inte når o.f (f används bara genom this, f); kastar
// en av dem körs inte C:s destruktor, och o äger fortfarande objektet.
// Ger läsningen o.f i initieraren och o.f i tilldelningen, annars tomt.
// Tilldelningen själv sanktioneras inte: den är en vanlig nollning av o.f
// (lånemodellen: o.f tom), inte `f = std::exchange(...)` i en flyttilldelning.
inline std::vector<const Expr*> nulledByHand(const CXXConstructorDecl& c, const Expr* init, const FieldDecl& f,
                                             const ParmVarDecl* self, ASTContext& ctx) {
  auto fromSelf = [&](const Expr* e) -> const MemberExpr* {
    const auto* m = dyn_cast<MemberExpr>(skipParens(e));
    if (m == nullptr || m->getMemberDecl() != &f || m->isArrow()) return nullptr;
    const auto* dr = dyn_cast<DeclRefExpr>(m->getBase()->IgnoreParenImpCasts());
    return dr != nullptr && dr->getDecl() == self ? m : nullptr;
  };
  if (self == nullptr) return {};
  const auto* read = dyn_cast<ImplicitCastExpr>(skipParens(init));
  if (read == nullptr || read->getCastKind() != CK_LValueToRValue) return {};
  const MemberExpr* from = fromSelf(read->getSubExpr());
  if (from == nullptr) return {};
  const auto* body = dyn_cast_or_null<CompoundStmt>(c.getBody());
  if (body == nullptr || body->body_empty()) return {};
  const auto* a = dyn_cast<BinaryOperator>(*body->body_begin());
  if (a == nullptr || a->getOpcode() != BO_Assign || !nullConstant(a->getRHS(), ctx)) return {};
  const MemberExpr* cleared = fromSelf(a->getLHS());
  if (cleared == nullptr) return {};
  return {from, cleared};
}

// `this != &o` eller `&o != this`.
inline bool selfGuard(const Expr* c, const ParmVarDecl& o) {
  const auto* b = dyn_cast<BinaryOperator>(skipParens(c));
  if (b == nullptr || b->getOpcode() != BO_NE) return false;
  auto isThis = [](const Expr* e) { return isa<CXXThisExpr>(e->IgnoreParenImpCasts()); };
  auto isAddr = [&](const Expr* e) {
    const auto* u = dyn_cast<UnaryOperator>(e->IgnoreParenImpCasts());
    if (u == nullptr || u->getOpcode() != UO_AddrOf) return false;
    const auto* dr = dyn_cast<DeclRefExpr>(u->getSubExpr()->IgnoreParenImpCasts());
    return dr != nullptr && dr->getDecl() == &o;
  };
  return (isThis(b->getLHS()) && isAddr(b->getRHS())) || (isAddr(b->getLHS()) && isThis(b->getRHS()));
}

// STN-106 (e): flyttilldelningen har formen
//   if (this != &o) { ...; delete f; f = std::exchange(o.f, nullptr); ... }
//   return *this;
// där paret står direkt efter varandra i if-satsens block. `uses` får paret.
inline std::optional<std::string> moveAssignProblem(const CXXMethodDecl& m, const FieldDecl& f, OwningUses& uses) {
  ASTContext& ctx = f.getASTContext();
  std::string n = f.getNameAsString();
  std::string form = "the move assignment operator is not 'if (this != &o) { delete " + n + "; " + n +
                     " = std::exchange(o." + n + ", nullptr); } return *this;'";
  const ParmVarDecl* o = m.getParamDecl(0);
  const auto* body = dyn_cast_or_null<CompoundStmt>(m.getBody());
  if (o == nullptr || body == nullptr || body->size() < 2) return form;
  const auto* ret = dyn_cast<ReturnStmt>(body->body_back());
  const auto* deref = ret != nullptr && ret->getRetValue() != nullptr
                          ? dyn_cast<UnaryOperator>(ret->getRetValue()->IgnoreParenImpCasts()) : nullptr;
  if (deref == nullptr || deref->getOpcode() != UO_Deref || !isa<CXXThisExpr>(deref->getSubExpr()->IgnoreParenImpCasts()))
    return form;
  for (const Stmt* st : body->body()) {
    const auto* i = dyn_cast<IfStmt>(st);
    if (i == nullptr || i->getInit() != nullptr || i->getConditionVariable() != nullptr || i->getElse() != nullptr ||
        !selfGuard(i->getCond(), *o))
      continue;
    const auto* then = dyn_cast<CompoundStmt>(i->getThen());
    if (then == nullptr) return form;
    const Stmt* prev = nullptr;
    for (const Stmt* x : then->body()) {
      const auto* d = dyn_cast_or_null<CXXDeleteExpr>(prev);
      const auto* a = isa<Expr>(x) ? dyn_cast<BinaryOperator>(skipParens(cast<Expr>(x))) : nullptr;
      prev = x;
      if (d == nullptr || a == nullptr || a->getOpcode() != BO_Assign) continue;
      if (d->isArrayForm() || !globalAllocation(d->getOperatorDelete()) || !isThisField(d->getArgument()->IgnoreParenImpCasts(), f) ||
          !isThisField(a->getLHS(), f))
        continue;
      const MemberExpr* from = exchangeFrom(a->getRHS(), f, o, ctx);
      if (from == nullptr) continue;
      uses.sanctioned.insert(d);
      uses.sanctioned.insert(cast<MemberExpr>(d->getArgument()->IgnoreParenImpCasts()));
      uses.sanctioned.insert(cast<MemberExpr>(skipParens(a->getLHS())));
      uses.sanctioned.insert(from);
      uses.sanctioned.insert(a);
      uses.sanctioned.insert(cast<Expr>(skipParens(i->getCond())));  // vakten
      return std::nullopt;
    }
  }
  return form;
}

// Användningarna av f i en medlemsfunktions kropp, med föräldrar.
class UseScan {
 public:
  UseScan(const FieldDecl& f, ASTContext& ctx, OwningUses& uses) : f_(f), ctx_(ctx), uses_(uses) {}

  // nullopt = alla användningar godtas.
  std::optional<std::string> body(const CXXMethodDecl& m, const Stmt* s) {
    method_ = &m;
    stack_.clear();
    walk(s, false, false);
    return problem_;
  }

  unsigned deletes = 0;  // `delete f;` som sats i destruktorns kropp

 private:
  void fail(const std::string& why) {
    if (!problem_) problem_ = why;
  }

  std::string where() const { return "'" + method_->getQualifiedNameAsString() + "'"; }
  std::string name() const { return "'" + f_.getNameAsString() + "'"; }

  const Stmt* parent(std::size_t up) const {
    std::size_t k = stack_.size();
    std::size_t seen = 0;
    while (k > 0) {
      const Stmt* p = stack_[--k];
      if (isa<ParenExpr, ExprWithCleanups>(p)) continue;
      // const läggs till (Node* -> const Node*, objektet i ett anrop av en
      // const-metod): samma objekt.
      if (const auto* c = dyn_cast<ImplicitCastExpr>(p); c != nullptr && c->getCastKind() == CK_NoOp) continue;
      if (seen++ == up) return p;
    }
    return nullptr;
  }

  void walk(const Stmt* s, bool lambda, bool unevaluated) {
    if (s == nullptr || problem_) return;
    if (const auto* d = dyn_cast<DeclStmt>(s))
      for (const Decl* x : d->decls()) {
        if (isa<RecordDecl>(x)) return fail(where() + " declares a local class");  // en enum når inte f
        // 6 (granskning 2026-12-04): en uppdelning av klassen namnger f utan
        // MemberExpr i kroppen (`auto& [p] = *this;`).
        if (const auto* dd = dyn_cast<DecompositionDecl>(x)) {
          const CXXRecordDecl* of = dd->getType().getNonReferenceType()->getAsCXXRecordDecl();
          if (of != nullptr && of->getCanonicalDecl() == cast<CXXRecordDecl>(f_.getParent())->getCanonicalDecl())
            return fail(where() + " decomposes the class of " + name());
        }
      }
    if (const auto* l = dyn_cast<LambdaExpr>(s)) {
      stack_.push_back(s);
      // 8: fångstinitierarna här, kroppen en gång och som lambda.
      for (const Expr* c : l->capture_inits()) walk(c, lambda, unevaluated);
      walk(l->getBody(), true, unevaluated);
      stack_.pop_back();
      return;
    }
    if (const auto* d = dyn_cast<CXXDefaultInitExpr>(s)) {
      stack_.push_back(s);
      walk(d->getExpr(), lambda, unevaluated);
      stack_.pop_back();
      return;
    }
    if (const auto* d = dyn_cast<CXXDefaultArgExpr>(s)) {
      stack_.push_back(s);
      walk(d->getExpr(), lambda, unevaluated);
      stack_.pop_back();
      return;
    }
    bool uneval = unevaluated || isa<UnaryExprOrTypeTraitExpr, CXXTypeidExpr, CXXNoexceptExpr>(s);
    if (const auto* m = dyn_cast<MemberExpr>(s); m != nullptr && m->getMemberDecl() == &f_) use(m, lambda, uneval);
    if (const auto* r = dyn_cast<DeclRefExpr>(s); r != nullptr && r->getDecl() == &f_)
      fail(name() + " is named as a member pointer in " + where());
    stack_.push_back(s);
    for (const Stmt* c : s->children()) walk(c, lambda, uneval);
    stack_.pop_back();
  }

  void use(const MemberExpr* m, bool lambda, bool unevaluated) {
    if (uses_.sanctioned.contains(m)) return;
    std::string other = name() + " is used in " + where() + " other than as a test, a comparison with nullptr, *" +
                        f_.getNameAsString() + " or " + f_.getNameAsString() + "->";
    if (lambda) return fail(name() + " is used in a lambda in " + where());
    if (unevaluated) return fail(name() + " is used in an unevaluated operand in " + where());
    if (!isThisField(m, f_)) return fail(name() + " is used through another object than this in " + where());
    const auto* read = dyn_cast_or_null<ImplicitCastExpr>(parent(0));
    if (read == nullptr || read->getCastKind() != CK_LValueToRValue) return fail(other);
    const Stmt* p = parent(1);
    if (p == nullptr) return fail(other);
    if (const auto* d = dyn_cast<CXXDeleteExpr>(p)) {
      if (!isa<CXXDestructorDecl>(method_))
        return fail("'delete " + f_.getNameAsString() + "' outside the destructor, in " + where());
      if (d->isArrayForm() || !globalAllocation(d->getOperatorDelete()))
        return fail(where() + " deletes " + name() + " other than with the global operator delete");
      // 3: deletes egen förälder, förbi parenteser runt operanden.
      std::size_t at = stack_.size();
      while (at > 0 && stack_[at - 1] != d) --at;
      if (at < 2 || stack_[at - 2] != method_->getBody())
        return fail("'delete " + f_.getNameAsString() + "' is nested in another statement in " + where());
      uses_.sanctioned.insert(d);
      ++deletes;
      return;
    }
    if (isa<CXXDestructorDecl>(method_)) return fail(name() + " is used in " + where() + " other than by delete");
    if (const auto* c = dyn_cast<ImplicitCastExpr>(p); c != nullptr && c->getCastKind() == CK_PointerToBoolean) return;
    if (const auto* b = dyn_cast<BinaryOperator>(p); b != nullptr && b->isEqualityOp()) {
      const Expr* o = skipParens(b->getLHS()) == read ? b->getRHS() : b->getLHS();
      if (nullConstant(o, ctx_)) return;
      return fail(other);
    }
    const Expr* deref = nullptr;
    if (const auto* a = dyn_cast<MemberExpr>(p); a != nullptr && a->isArrow()) deref = a;
    if (const auto* u = dyn_cast<UnaryOperator>(p); u != nullptr && u->getOpcode() == UO_Deref) deref = u;
    if (deref == nullptr) return fail(other);
    escapeAt_ = 1;
    if (method_->isConst() && !readOnly(deref, 1)) {
      if (std::optional<std::string> how = handsOut(escapeAt_); how && !how->starts_with("writes"))
        return fail(where() + " " + *how + " what " + name() + " owns, which an owning field does not allow");
      return fail(where() + " is const but may change what " + name() + " owns");
    }
  }

  // Det avrefererade objektet (på nivå `level`), eller ett fält i det, lämnas
  // ut som ett lån i stället för att läsas: returneras, får sin adress tagen,
  // binds till en referens eller skickas som referensargument.
  std::optional<std::string> handsOut(std::size_t level) const {
    for (std::size_t up = level + 1;; ++up) {
      const Stmt* p = parent(up);
      if (p == nullptr) return std::nullopt;
      if (isa<ParenExpr>(p)) continue;
      if (const auto* c = dyn_cast<ImplicitCastExpr>(p); c != nullptr && c->getCastKind() != CK_LValueToRValue) continue;
      if (const auto* m = dyn_cast<MemberExpr>(p); m != nullptr && !m->isArrow() && isa<FieldDecl>(m->getMemberDecl()))
        continue;
      // 5 (granskning 2026-12-04): ?: och komma lämnar vidare samma lån.
      if (isa<AbstractConditionalOperator>(p)) continue;
      if (const auto* b = dyn_cast<BinaryOperator>(p); b != nullptr && b->getOpcode() == BO_Comma) continue;
      if (const auto* b = dyn_cast<BinaryOperator>(p); b != nullptr && b->isAssignmentOp())
        return std::string("writes through a reference into");
      if (const auto* u = dyn_cast<UnaryOperator>(p); u != nullptr && u->isIncrementDecrementOp())
        return std::string("writes through a reference into");
      if (isa<ReturnStmt>(p)) return std::string("returns a reference into");
      if (const auto* u = dyn_cast<UnaryOperator>(p); u != nullptr && u->getOpcode() == UO_AddrOf)
        return std::string("takes the address of");
      if (isa<DeclStmt>(p)) return std::string("binds a reference to");
      if (isa<CallExpr, CXXConstructExpr>(p)) return std::string("passes a reference to");
      return std::nullopt;
    }
  }

  // Ett anrop (på nivå `level`) av const-metoden md på det ägda objektet: en
  // läsning, så länge resultatet inte kan vara ett lån av det ägda (en
  // referens, en pekare eller en klass) som lämnas ut (handsOut). Tal, enum
  // och void är alltid värden.
  bool constCall(const CXXMethodDecl& md, std::size_t level) const {
    if (!md.isConst() || !isa_and_nonnull<CXXMemberCallExpr>(parent(level))) return false;
    QualType rt = md.getReturnType();
    if (rt->isVoidType() || rt->isArithmeticType() || rt->isEnumeralType()) return true;
    if (!handsOut(level)) return true;
    escapeAt_ = level;  // resultatet lämnas ut, inte objektet
    return false;
  }

  // Det avrefererade objektet (på nivå `level` i stacken) används bara läsande:
  // fält för fält, sedan ett värde eller ett anrop av en const-metod.
  bool readOnly(const Expr* x, std::size_t level) const {
    if (const auto* a = dyn_cast<MemberExpr>(x); a != nullptr && isa<CXXMethodDecl>(a->getMemberDecl()))
      return constCall(*cast<CXXMethodDecl>(a->getMemberDecl()), level + 1);
    for (std::size_t up = level + 1;; ++up) {
      const Stmt* p = parent(up);
      if (p == nullptr) return false;
      if (const auto* m = dyn_cast<MemberExpr>(p); m != nullptr && !m->isArrow()) {
        if (isa<FieldDecl>(m->getMemberDecl())) continue;
        if (const auto* md = dyn_cast<CXXMethodDecl>(m->getMemberDecl())) return constCall(*md, up + 1);
        return false;
      }
      if (const auto* c = dyn_cast<ImplicitCastExpr>(p)) return c->getCastKind() == CK_LValueToRValue;
      return false;
    }
  }

  mutable std::size_t escapeAt_ = 1;  // nivån vars användning lämnar ut ett lån (handsOut)
  const FieldDecl& f_;
  ASTContext& ctx_;
  OwningUses& uses_;
  const CXXMethodDecl* method_ = nullptr;
  std::vector<const Stmt*> stack_;
  std::optional<std::string> problem_;
};

}  // namespace owning_detail

// Shared structural requirements before checking the method bodies.
inline std::optional<std::string> ownerStructureProblem(const clang::FieldDecl& f) {
  using namespace clang;
  using namespace owning_detail;
  ASTContext& ctx = f.getASTContext();
  const auto* pt = f.getType().getCanonicalType()->getAs<PointerType>();
  if (pt == nullptr) return "not a pointer";
  QualType pointee = pt->getPointeeType();
  if (pointee->isArrayType() || pointee->isFunctionType() || pointee->isVoidType() || pointee->isPointerType())
    return "it points to " + pointee.getAsString();
  const auto* rd = dyn_cast<CXXRecordDecl>(f.getParent());
  if (rd == nullptr || !rd->hasDefinition()) return "its class is incomplete";
  rd = rd->getDefinition();
  std::string n = "'" + f.getNameAsString() + "'";
  if (f.getAccess() != AS_private) return n + " is not private";
  if (f.isMutable()) return n + " is mutable";
  if (rd->isUnion()) return "its class is a union";
  if (f.getType().isVolatileQualified()) return n + " is volatile";
  if (isa<ClassTemplateSpecializationDecl>(rd) || rd->isDependentContext() || rd->isLocalClass())
    return "its class is a template specialization or a local class";
  if (!rd->friends().empty()) return "its class has friends";
  if (const Expr* init = f.getInClassInitializer(); init != nullptr && !nullConstant(init, ctx))
    return n + " has a default member initializer other than nullptr";

  for (const Decl* d : rd->decls()) {
    if (const auto* nested = dyn_cast<CXXRecordDecl>(d); nested != nullptr && !nested->isInjectedClassName())
      return "its class has a nested class";
    if (isa<FunctionTemplateDecl, ClassTemplateDecl, VarTemplateDecl>(d)) return "its class has a member template";
    // 7 (granskning 2026-12-04): en statisk medlem kan publicera &C::f.
    if (const auto* v = dyn_cast<VarDecl>(d); v != nullptr && mentionsField(v->getInit(), f))
      return n + " is named in the initializer of the static member '" + v->getNameAsString() + "'";
  }
  for (const CXXMethodDecl* m : rd->methods())
    for (const ParmVarDecl* p : m->parameters())
      if (p->hasDefaultArg() && !p->hasUninstantiatedDefaultArg() && !p->hasUnparsedDefaultArg() &&
          mentionsField(p->getDefaultArg(), f))
        return n + " is named in a default argument of '" + m->getNameAsString() + "'";

  // Specialmedlemmar (e).
  bool moveDeclared = rd->hasUserDeclaredMoveConstructor() || rd->hasUserDeclaredMoveAssignment();
  if (rd->needsImplicitCopyConstructor() && !moveDeclared) return "its class is copyable (copy constructor)";
  if (rd->needsImplicitCopyAssignment() && !moveDeclared) return "its class is copyable (copy assignment)";
  if (rd->needsImplicitDefaultConstructor()) return "its class has an implicit default constructor";
  const CXXDestructorDecl* dtor = rd->getDestructor();
  if (dtor == nullptr || !dtor->isUserProvided()) return "no user-provided destructor deletes " + n;

  return std::nullopt;
}

// Varför f inte är ett ägande fält (STN-106 a-f utom T:s värdetyp), eller nullopt.
// `uses` får de godtagna new/delete-uttrycken.
inline std::optional<std::string> ownedFieldProblem(const clang::FieldDecl& f, OwningUses& uses) {
  using namespace clang;
  using namespace owning_detail;
  if (auto problem = ownerStructureProblem(f)) return problem;
  ASTContext& ctx = f.getASTContext();
  QualType pointee = f.getType().getCanonicalType()->getPointeeType();
  const auto* rd = cast<CXXRecordDecl>(f.getParent())->getDefinition();
  const auto* dtor = rd->getDestructor();
  std::string n = "'" + f.getNameAsString() + "'";
  OwningUses local;
  const ParmVarDecl* moveSelf = nullptr;
  for (const CXXMethodDecl* m : rd->methods()) {
    if (m->isDeleted()) continue;
    std::string mn = "'" + m->getNameAsString() + "'";
    if (m->isCopyAssignmentOperator()) return "its class is copyable (copy assignment)";
    if (m->isMoveAssignmentOperator() && m->isUserProvided() && m->doesThisDeclarationHaveABody())
      if (auto p = moveAssignProblem(*cast<CXXMethodDecl>(m), f, local)) return p;
    if (const auto* c = dyn_cast<CXXConstructorDecl>(m); c != nullptr && c->isCopyConstructor())
      return "its class is copyable (copy constructor)";
    if (!m->isUserProvided()) return "member function " + mn + " is not user-provided";
    if (!m->doesThisDeclarationHaveABody()) return "member function " + mn + " is not defined in the class";
  }

  for (const CXXMethodDecl* m : rd->methods()) {
    if (m->isDeleted()) continue;
    const auto* c = dyn_cast<CXXConstructorDecl>(m);
    if (c == nullptr || c->isDelegatingConstructor()) continue;
    moveSelf = c->isMoveConstructor() ? c->getParamDecl(0) : nullptr;
    const CXXCtorInitializer* mine = nullptr;
    for (const CXXCtorInitializer* i : c->inits())
      if (i->getMember() == &f) mine = i;
    std::string cn = "constructor '" + c->getQualifiedNameAsString() + "'";
    if (mine == nullptr || mine->getInit() == nullptr) {
      if (f.getInClassInitializer() == nullptr) return cn + " does not initialize " + n;
      continue;
    }
    const Expr* init = mine->getInit();
    if (!mine->isWritten()) {
      if (f.getInClassInitializer() == nullptr) return cn + " does not initialize " + n;
      continue;  // standardinitieraren nullptr
    }
    if (const CXXNewExpr* ne = plainNew(init, pointee, ctx)) {
      local.sanctioned.insert(ne);
      continue;
    }
    if (nullConstant(skipParens(init), ctx)) continue;
    if (const MemberExpr* from = exchangeFrom(init, f, moveSelf, ctx)) {
      local.sanctioned.insert(from);
      continue;
    }
    if (auto byHand = nulledByHand(*c, init, f, moveSelf, ctx); !byHand.empty()) {
      local.sanctioned.insert(byHand.begin(), byHand.end());
      continue;
    }
    return cn + " initializes " + n + " with something other than new " + pointee.getAsString() +
           ", nullptr or std::exchange(o." + f.getNameAsString() + ", nullptr) (or o." + f.getNameAsString() +
           " with 'o." + f.getNameAsString() + " = nullptr;' first in the body)";
  }

  // Användningar (f, d): initierarna och kropparna.
  unsigned deletes = 0;
  for (const CXXMethodDecl* m : rd->methods()) {
    if (m->isDeleted()) continue;
    UseScan scan(f, ctx, local);
    if (const auto* c = dyn_cast<CXXConstructorDecl>(m))
      for (const CXXCtorInitializer* i : c->inits())
        if (i->getInit() != nullptr && i->isWritten())
          if (auto p = scan.body(*m, i->getInit())) return p;
    if (auto p = scan.body(*m, m->getBody())) return p;
    if (isa<CXXDestructorDecl>(m)) deletes = scan.deletes;
  }
  // Standardinitierare i andra fält ser this->f.
  for (const FieldDecl* other : rd->fields())
    if (other != &f && other->getInClassInitializer() != nullptr) {
      UseScan scan(f, ctx, local);
      if (auto p = scan.body(*dtor, other->getInClassInitializer()))
        return n + " is used in a default member initializer";
    }
  if (deletes != 1) return "the destructor does not have 'delete " + f.getNameAsString() + ";' once as a statement of its body";
  uses.sanctioned.insert(local.sanctioned.begin(), local.sanctioned.end());
  return std::nullopt;
}

// Minne per instans (LocalCheck/LoanCheck skapas per funktion).
// A successful proof ties the allocation site to its length field.
const clang::FieldDecl* arrayLength(const clang::FieldDecl&, OwningUses* = nullptr);
bool resetField(const clang::FieldDecl&, OwningUses&);
bool resetFunction(const clang::FunctionDecl&, std::optional<std::string>&);

class OwningFields {
 public:
  bool allowReset = false;
  std::optional<std::string> problem(const clang::FieldDecl& f) {
    if (auto it = memo_.find(&f); it != memo_.end()) return it->second;
    if (arrayLength(f, &uses_)) return memo_[&f] = std::nullopt;
    if (allowReset && resetField(f, uses_)) return memo_[&f] = std::nullopt;
    const bool primary = primaryOwnerFlow();
    std::optional<std::string> issue;
    if (!primary) {
      issue = ownedFieldProblem(f, uses_);
      if (!issue || !testOwnerFlow()) return memo_[&f] = issue;
    }
    if (auto proof = proveOwnerMethods(f, issue)) {
      uses_.sanctioned.merge(proof->uses.sanctioned);
      for (auto& [method, effect] : proof->effects)
        effects_[method].push_back(std::move(effect));
      inferred_.insert(&f);
      return memo_[&f] = std::nullopt;
    }
    // A failed primary proof never falls back to legacy acceptance.
    return memo_[&f] = issue.value_or("owner transition could not be proved");
  }
  bool inferred(const clang::CXXRecordDecl* rd) {
    if (!testOwnerFlow() || !rd || !rd->hasDefinition()) return false;
    rd = rd->getDefinition();
    // Populate all summaries before looking up an individual method.
    bool found = false;
    for (const auto* f : rd->fields())
      if (owning(f) && inferred_.contains(f)) found = true;
    return found;
  }
  const std::vector<OwnerTransition>* transitions(const clang::FunctionDecl* fd) {
    const auto* m = clang::dyn_cast_or_null<clang::CXXMethodDecl>(fd);
    if (!m || !inferred(m->getParent())) return nullptr;
    const auto it = effects_.find(m->getCanonicalDecl());
    return it == effects_.end() ? nullptr : &it->second;
  }
  bool releases(const clang::FunctionDecl* fd) {
    const auto* t = transitions(fd);
    return t && t->size() == 1 && t->front().releases;
  }
  bool permitsSelf(const clang::FunctionDecl* fd) {
    const auto* t = transitions(fd);
    if (!t || t->size() != 1 || !t->front().hasPeer) return false;
    const auto* m = clang::cast<clang::CXXMethodDecl>(fd);
    if (!m->isMoveAssignmentOperator()) return true;
    // Keep the STN-108 direct self-move exception confined to one
    // arithmetic owner. Proving occupancy does not prove a record identity.
    const auto* rd = m->getParent();
    return std::distance(rd->field_begin(), rd->field_end()) == 1 &&
           t->front().field->getType()->getPointeeType()->isArithmeticType();
  }
  bool owning(const clang::FieldDecl* f) { return f != nullptr && f->getType()->isPointerType() && !problem(*f); }
  // STN-108: en klass (utan baser) vars alla fält är ägande fält. Tillståndet
  // efter en flytt bestäms då helt av klassens egna flyttfunktioner.
  bool ownerOnly(clang::QualType t) {
    const clang::CXXRecordDecl* rd = t.getNonReferenceType()->getAsCXXRecordDecl();
    if (rd == nullptr || !rd->hasDefinition()) return false;
    rd = rd->getDefinition();
    if (rd->getNumBases() != 0 || rd->field_empty()) return false;
    return std::ranges::all_of(rd->fields(), [&](const clang::FieldDecl* f) { return owning(f); });
  }
  // this->f där f är ägande.
  const clang::FieldDecl* owningMember(const clang::Expr* e) {
    const auto* m = clang::dyn_cast<clang::MemberExpr>(owning_detail::skipParens(e)->IgnoreParenImpCasts());
    if (m == nullptr) return nullptr;
    const auto* f = clang::dyn_cast<clang::FieldDecl>(m->getMemberDecl());
    return owning(f) ? f : nullptr;
  }
  // Godtagna new/delete-uttryck (kräver att fältet redan prövats).
  bool sanctioned(const clang::Expr* e) const { return uses_.sanctioned.contains(e); }
  // Ett new-uttryck i en konstruktors initierare för ett ägande fält.
  bool sanctionedNew(const clang::CXXNewExpr* n, const clang::CXXConstructorDecl* in) {
    if (in == nullptr) return false;
    for (const clang::CXXCtorInitializer* i : in->inits())
      if (const clang::FieldDecl* f = i->getMember(); f != nullptr && f->getType()->isPointerType() && owning(f))
        if (sanctioned(n)) return true;
    return false;
  }
  bool sanctionedDelete(const clang::CXXDeleteExpr* d, const clang::CXXDestructorDecl* in) {
    if (in == nullptr) return false;
    for (const clang::FieldDecl* f : in->getParent()->fields())
      if (f->getType()->isPointerType() && owning(f) && sanctioned(d)) return true;
    return false;
  }

 private:
  std::map<const clang::FieldDecl*, std::optional<std::string>> memo_;
  OwningUses uses_;
  std::set<const clang::FieldDecl*> inferred_;
  std::map<const clang::CXXMethodDecl*, std::vector<OwnerTransition>> effects_;
};

}  // namespace pork
