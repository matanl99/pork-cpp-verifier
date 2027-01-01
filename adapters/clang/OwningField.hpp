#pragma once

// STN-106. Check encapsulation and prove ownership changes from method
// bodies. The type checker validates the pointee separately. Loan checking
// uses the recorded field transitions at each call.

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
#include <expected>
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
std::expected<OwnerProof, std::string> proveOwnerMethods(const clang::FieldDecl&);

namespace owning_detail {

// Uttrycket namnger fältet (som medlem eller som medlemspekare `&C::f`).
bool mentionsField(const clang::Stmt* s, const clang::FieldDecl& f);

using namespace clang;

const Expr* skipParens(const Expr* e);

// this->f (implicit eller explicit this).
bool isThisField(const Expr* e, const FieldDecl& f);

bool nullConstant(const Expr* e, ASTContext& ctx);

bool globalAllocation(const FunctionDecl* fn);

// `new T(...)` / `new T{...}`: ingen array, ingen placering, globala operator new.
const CXXNewExpr* plainNew(const Expr* e, QualType pointee, ASTContext& ctx);

// std::exchange(o.f, nullptr) med o = parametern `self` (C&&): o.f, annars nullptr.
const MemberExpr* exchangeFrom(const Expr* e, const FieldDecl& f, const ParmVarDecl* self, ASTContext& ctx);

// Flyttkonstruktorns handskrivna form av std::exchange(o.f, nullptr):
//   C(C&& o) : f(o.f) { o.f = nullptr; ... }
// där nollningen är kroppens första sats. Mellan stegen körs bara de andra
// fältens initierare, som inte når o.f (f används bara genom this, f); kastar
// en av dem körs inte C:s destruktor, och o äger fortfarande objektet.
// Ger läsningen o.f i initieraren och o.f i tilldelningen, annars tomt.
// Tilldelningen själv sanktioneras inte: den är en vanlig nollning av o.f
// (lånemodellen: o.f tom), inte `f = std::exchange(...)` i en flyttilldelning.
std::vector<const Expr*> nulledByHand(const CXXConstructorDecl& c, const Expr* init, const FieldDecl& f,
                                      const ParmVarDecl* self, ASTContext& ctx);

// Keep the polarity explicit. A guard for a transfer must exclude self.
bool selfComparison(const Expr* c, const ParmVarDecl& o, BinaryOperatorKind op);

bool selfGuard(const Expr* c, const ParmVarDecl& o);

// STN-106 (e): flyttilldelningen har formen
//   if (this != &o) { ...; delete f; f = std::exchange(o.f, nullptr); ... }
//   return *this;
// där paret står direkt efter varandra i if-satsens block. `uses` får paret.
std::optional<std::string> moveAssignProblem(const CXXMethodDecl& m, const FieldDecl& f, OwningUses& uses);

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

  const Stmt* parent(std::size_t up) const;

  void walk(const Stmt* s, bool lambda, bool unevaluated);

  void use(const MemberExpr* m, bool lambda, bool unevaluated);

  // Det avrefererade objektet (på nivå `level`), eller ett fält i det, lämnas
  // ut som ett lån i stället för att läsas: returneras, får sin adress tagen,
  // binds till en referens eller skickas som referensargument.
  std::optional<std::string> handsOut(std::size_t level) const;

  // Ett anrop (på nivå `level`) av const-metoden md på det ägda objektet: en
  // läsning, så länge resultatet inte kan vara ett lån av det ägda (en
  // referens, en pekare eller en klass) som lämnas ut (handsOut). Tal, enum
  // och void är alltid värden.
  bool constCall(const CXXMethodDecl& md, std::size_t level) const;

  // Det avrefererade objektet (på nivå `level` i stacken) används bara läsande:
  // fält för fält, sedan ett värde eller ett anrop av en const-metod.
  bool readOnly(const Expr* x, std::size_t level) const;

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
std::optional<std::string> ownerStructureProblem(const clang::FieldDecl& f);

// Minne per instans (LocalCheck/LoanCheck skapas per funktion).
// A successful proof ties the allocation site to its length field.
const clang::FieldDecl* arrayLength(const clang::FieldDecl&, OwningUses* = nullptr,
                                    std::optional<OwnerProof>* = nullptr);
// STN-106: for a field that the class allocates with new[] and that is no
// array owner, why it is not one; nullopt for an array owner or a field
// that no new[] allocates.
std::optional<std::string> arrayOwnerProblem(const clang::FieldDecl& f);
bool resetField(const clang::FieldDecl&, OwningUses&);
bool resetFunction(const clang::FunctionDecl&, std::optional<std::string>&);

class OwningFields {
 public:
  bool allowReset = false;
  std::optional<std::string> problem(const clang::FieldDecl& f) {
    if (auto it = memo_.find(&f); it != memo_.end()) return it->second;
    std::optional<OwnerProof> array;
    if (arrayLength(f, &uses_, &array)) {
      if (array) {
        for (auto& [method, effect] : array->effects)
          effects_[method].push_back(std::move(effect));
        inferred_.insert(&f);
      }
      return remember(f, std::nullopt);
    }
    if (allowReset && resetField(f, uses_)) return remember(f, std::nullopt);
    auto proof = proveOwnerMethods(f);
    if (!proof) return remember(f, proof.error());
    uses_.sanctioned.merge(proof->uses.sanctioned);
    for (auto& [method, effect] : proof->effects)
      effects_[method].push_back(std::move(effect));
    inferred_.insert(&f);
    return remember(f, std::nullopt);
  }
  // The answer for f, kept for the next question. It is returned from the
  // argument, not copied back out of the map's node.
  std::optional<std::string> remember(const clang::FieldDecl& f, std::optional<std::string> answer) {
    memo_.insert_or_assign(&f, answer);
    return answer;
  }
  bool inferred(const clang::CXXRecordDecl* rd) {
    if (!rd || !rd->hasDefinition()) return false;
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
