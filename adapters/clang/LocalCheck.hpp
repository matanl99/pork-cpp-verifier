#pragma once

#include "Facts.hpp"
#include "PorkHeader.hpp"
#include "LocalOwner.hpp"
#include "LoanSummaries.hpp"

#include <clang/AST/ASTContext.h>
#include <clang/AST/Decl.h>

#include <clang/AST/DeclTemplate.h>
#include <clang/AST/ExprCXX.h>

#include <optional>
#include <string_view>
#include <vector>
#include <vector>

namespace pork {

// STN-171, SLV-152: Stone and Silver must agree on which device
// receivers may be consumed without evaluating user code.
namespace localcheck {
bool randomDevice(const clang::CXXRecordDecl* rd);
bool randomDevice(clang::QualType t);
bool randomDeviceReceiver(const clang::CXXMethodDecl& method, const clang::Expr& object);
}  // namespace localcheck

// Kontrollerar en funktion mot Stone-delmängden, utan att titta på
// anropade funktioner (de samlas bara in i `callees`).
//
// Princip: tillåtelselista. Varje sats-/uttrycksslag som inte uttryckligen
// hanteras här ger "unsupported ...". Hellre falskt nej än falskt ja.
//
// `trust.types` avgör vilka klasstemplates som räknas som värdetyper; de som
// används läggs i `assumedTypes` ("type std::optional").
// STN-179, STN-180: what a method does with *this, as the loan model says.
enum class SelfUse { unknown, writesOnly, readsOnly };

Reason checkFunction(const clang::FunctionDecl& fd, const TrustList& trust,
                     std::map<std::string, Callee>& callees,
                     Assumptions& assumedTypes,
                     std::vector<DispatchCall>* dispatchCalls = nullptr,
                     const LoanSummaries* summaries = nullptr,
                     bool* writesHidden = nullptr,
                     std::map<std::string, std::string>* readOnlyCalls = nullptr,
                     std::vector<pork::FunctionFacts::OutCall>* outCalls = nullptr,
                     std::vector<std::string>* all = nullptr,
                     SelfUse selfUse = SelfUse::unknown,
                     pork::FunctionFacts* cStrings = nullptr, const OwnershipFacts& ownership = {});
// `cStrings`: gets cStringParams, cStringCalls and cStringForwards.
// `selfUse`: what the loan model says the method does with *this. A method of
// a class that only bad fields keep from being an object type, which does not
// touch them, is checked as if they were not there when it writes nothing in
// *this (STN-179), or when it lends nothing of *this and `fields C` is assumed
// (STN-180, the assumption is added to `assumedTypes`).
// `all` (--reasons-out): every reason the checks find, the returned one first
// (the steps after the first obstacle run too). The return value is the same
// with and without it.

// STN-17: för varje T&-parameter av en skalär eller en struct med
// skalära fält: "" om funktionen skriver hela på varje normal väg innan den
// läser den, annars varför inte. writes: for a parameter it may return
// without writing all of, the parts it writes on every normal return.
std::map<unsigned, std::string> parameterInitialization(const clang::FunctionDecl& fd,
                                                        const pork::LoanSummaries* lib,
                                                        std::map<unsigned, std::set<std::string>>* writes = nullptr);

// STN-186: FunctionFacts::ownerTypes, rawOwners and ownerConversions.
void ownerOrigins(const clang::FunctionDecl& fd, const TrustList& trust, FunctionFacts& f);
// the same for the initializer of a variable with static storage
// (namespace scope, a static data member), lambdas it runs and the implicit
// constructors it calls included.
void staticOwnerOrigins(const clang::VarDecl& v, const TrustList& trust, FunctionFacts& f);

// Klassens form för en metod (FunctionFacts::fieldReach m.fl., STN-55).
void classShape(const clang::CXXMethodDecl& md, const TrustList& trust, FunctionFacts& f);


// Unified Symbol Resolution för en deklaration ("" om den inte går att ta fram).
std::string usrOf(const clang::Decl& d);

// Kvalificerat namn med templateargument, t.ex. "Box<int>::get".
std::string displayName(const clang::FunctionDecl& fd);

// Kvalificerat namn utan templateargument, som matchas mot trust-listan:
// "std::clamp", "std::optional::reset", "std::ranges::find_if" (niebloid).
std::string trustName(const clang::FunctionDecl& fd);
// Det andra namnet trust-listan godtar ("sqrt" för std::sqrt,
// "std::ranges::__find_if_fn::operator()" för std::ranges::find_if), annars tomt.
std::string trustAlias(const clang::FunctionDecl& fd);

// Kvalificerat namn med templateargument, t.ex. "Box<Holder>".
std::string recordName(const clang::CXXRecordDecl& rd);

// Gränssnittskontrakt (PORK_INTERFACE_CONTRACT): den virtuella metoden det
// gäller, eller nullptr med orsaken i `why`.
bool isInterfaceContract(const clang::FunctionDecl& fd);
const clang::CXXMethodDecl* contractedMethod(const clang::FunctionDecl& fd, std::string* why = nullptr);

// Kontraktens hjälpfunktioner (pork::pre, post, depends, depends_result):
// inga anrop i programmet, bara krav (också en mallinstans av dem).
bool isContractHelper(const clang::FunctionDecl& fd);

// PORK_DEPENDS / PORK_DEPENDS_RESULT (Bronze, spec/3_bronze.txt): anropet,
// annars nullptr. result: kravet gäller returvärdet (alla argument tillåtna).
const clang::CallExpr* flowRequirement(const clang::Stmt* s, bool* result = nullptr);

// Ett anrop till PORK_DEPENDS/PORK_DEPENDS_RESULT, också före instansiering
// (i en mall: en olöst uppslagning vars kandidater är kravfunktionerna).
bool isRequirementCall(const clang::CallExpr& c);

// BRZ-1: kraven på tillåten plats, i ordning: i kroppens kontraktsinledning
// (PORK_PRE, PORK_POST, inledande assert och PORK_DEPENDS i valfri ordning),
// som Stone, översättaren och flödet läser den.
std::vector<const clang::CallExpr*> leadingRequirements(const clang::FunctionDecl& fd);

// BRZ-6: alla PORK_DEPENDS i funktionen (kropp, konstruktorinitierare,
// lambdor, ej utvärderade uttryck), också de som inte står på tillåten plats.
// Ett defaultargument räknas inte: det står utanför kroppen (requirementsIn).
// The same traversal can detect SLV-244 declarations hidden in unevaluated operands.
std::vector<const clang::CallExpr*> allRequirements(const clang::FunctionDecl& fd, bool* misplacedExit = nullptr);

// STN-51: a port accessor, a private, non-virtual member function that
// returns `I&` or `const I&` and whose body is `return ports_[i];` (or
// `.get()`) on a port array of *this with that I, after statements of the
// contract prologue (PORK_PRE, assert) and local variables of integer or
// enum type with an initializer (an index), every expression of it free of
// side effects (no call, assignment, ++ or --). The array field, or null. A
// call of it on *this is an element of the array at the caller.
const clang::FieldDecl* portAccessor(const clang::FunctionDecl& fd);
// The accessor such a call on *this calls, or null.
const clang::CXXMethodDecl* portAccessorCall(const clang::Expr* e);

// Villkoret i en PORK_PRE-sats (anrop till pork::pre), annars nullptr.
const clang::Expr* preCondition(const clang::Stmt* s);

// SLV-244: keep the guard separate from the preconditions. Its value
// cannot be assumed on entry or used to exclude a normal return.
struct ExceptionalExit {
  clang::QualType type;
  const clang::Expr* guard;
};
std::optional<ExceptionalExit> exceptionalExit(const clang::Stmt* s);

const clang::Expr* proofCondition(const clang::Stmt* s);

// A PORK_POST statement, read once: the result variable r (nullptr for a
// void function) and the condition c. Every user takes this, not the form it
// is written in; a form without a lambda needs only a new reader here.
struct Postcondition {
  // The C++ form, pork::post([&](R r) -> bool { return c; }): its lambda,
  // whose own form (result type, captures) the Stone check judges.
  const clang::LambdaExpr* lambda = nullptr;
  const clang::VarDecl* result = nullptr;
  // nullptr: the body is not a single return of a condition (unsupported).
  const clang::Expr* condition = nullptr;
  clang::SourceLocation at;
};
// The statement as a PORK_POST, otherwise nothing.
std::optional<Postcondition> postCondition(const clang::Stmt* s);
// Uttrycket i en PORK_UNCHANGED-sats (anrop till pork::unchanged), annars nullptr.
const clang::Expr* unchangedValue(const clang::Stmt* s);
// PORK_LOOP_INVARIANT(c): the condition c, otherwise nullptr.
const clang::Expr* loopInvariant(const clang::Stmt* s);
// Argumentet i PORK_OLD(e) (anrop till pork::old), annars nullptr.
const clang::Expr* oldValue(const clang::Expr* e);
// PORK_ACTIVE(x) when pork analyses: pork::active(x); its argument x.
const clang::Expr* activeArgument(const clang::Expr* e);

// Alternativen i en std::variant<A, B, ...>.
std::vector<clang::QualType> variantAlternatives(const clang::ClassTemplateSpecializationDecl& spec);

// operator() i en lambda för ett argument av typen `alt`: instansen av en
// generisk lambda vars första parameter är alt, annars den enda operatorn.
const clang::CXXMethodDecl* callOperatorFor(const clang::LambdaExpr& le, clang::QualType alt);
// The call operator of le for arguments of these types, one per parameter
// (an instance of a generic lambda, or the lambda's own), or nullptr.
const clang::CXXMethodDecl* callOperatorForAll(const clang::LambdaExpr& le, const std::vector<clang::QualType>& alts);
// [variant.visit]: every combination of alternatives of std::visit's
// variants, the first variant's alternative first; empty when there are
// more than `limit` combinations.
std::vector<std::vector<std::size_t>> visitCombinations(const std::vector<std::size_t>& counts, std::size_t limit);

// `Overloaded{l1, l2, ...}`: a temporary of an aggregate whose bases are all
// closure types, initialised by lambdas, with no fields and no members of its
// own but using-declarations (`using F::operator()...;`) and implicit ones.
// The lambdas, or nullopt for anything else.
std::optional<std::vector<const clang::LambdaExpr*>> overloadSetOfLambdas(const clang::Expr* e);

namespace localcheck {
// STN-212: the constructor behind a direct type_index name query.
const clang::CXXConstructExpr* typeIndexName(const clang::CXXMemberCallExpr& call);
}  // namespace localcheck

}  // namespace pork
