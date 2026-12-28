// STN-17: the initialization analysis of LocalCheck (Initialization.cpp).
#pragma once

#include "LocalCheck.hpp"

#include <clang/AST/Decl.h>
#include <clang/AST/Expr.h>
#include <clang/AST/Stmt.h>

#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace pork::localcheck {

// Local variables of fd that may be read before they are assigned (nullopt:
// no CFG).
std::optional<std::set<const clang::VarDecl*>> maybeUnassignedLocals(const clang::FunctionDecl& fd);
// STN-17: the uses of a local without initializer, as seen against where
// it is assigned on every path (`x = e`, a memset or memcpy of the whole,
// or an out argument in outArgs, LocalInit::outArgs).
struct EarlyUses {
  std::set<const clang::UnaryOperator*> addresses;  // `&x` before x is assigned on some path
  std::set<const clang::DeclRefExpr*> assignedRefs;  // `x` where x is assigned on every path
};
// nullopt: no CFG.
std::optional<EarlyUses> earlyUses(const clang::FunctionDecl& fd, const std::set<const clang::Expr*>& outArgs);
// STN-171: locals without initializer that a formatted input reads into
// and that are used only where they are assigned on every path, a read that
// succeeded assigning its targets. nullopt if the CFG could not be built.
std::optional<std::set<const clang::VarDecl*>> inputAssignedLocals(const clang::FunctionDecl& fd);
// Does s name the variable v (also in a lambda)?
bool mentions(const clang::Stmt* s, const clang::VarDecl* v);

// STN-17, anroparen: lokala utan initierare (skalärer, och structar
// med trivial standardkonstruktor) som får sitt värde genom ett T&-argument.
struct LocalInit {
  std::set<const clang::VarDecl*> structs;     // structar och arrayer som aldrig läses före en skrivning
  std::set<const clang::VarDecl*> loopScalars;  // skalärer som en loop skriver före varje läsning
  std::map<const clang::VarDecl*, std::string> why;  // struct eller array som läses före skrivning: var
  std::set<const clang::Expr*> outArgs;        // T&-argumenten (DeclRefExpr) till egen kod, and `&x` to an out pointer
  std::vector<FunctionFacts::OutCall> conditions;
  // Undantaget (STN-17): skalärer som får sitt värde genom en lokal pekare eller en
  // lambda, med de `&x` och lambdor som då är tillåtna.
  std::set<const clang::VarDecl*> aliasScalars;
  std::set<const clang::UnaryOperator*> aliasAddresses;
  std::set<std::pair<const clang::LambdaExpr*, const clang::VarDecl*>> aliasCaptures;
  bool cfg = true;
};

LocalInit localInitialization(const clang::FunctionDecl& fd, const LoanSummaries* lib);

}  // namespace pork::localcheck
