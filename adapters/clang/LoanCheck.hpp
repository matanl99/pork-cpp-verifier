#pragma once

#include "Facts.hpp"
#include "LocalOwner.hpp"
#include "LoanSummaries.hpp"

#include <clang/AST/Decl.h>

#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace pork {

// --loans: lånemodellen (docs/stone_model.md) körs alltid; Stone kräver att
// både LocalCheck och lånemodellen godkänner (LocalCheck har inte längre
// regler för alla lån, så Stone utan modellen vore osunt).
//  enforce = standard
//  report  = samma Stone-dom, plus en rad med modellens och reglernas domar
//            var för sig (tests/check_loans.py)
enum class LoanMode { enforce, report };

struct LoanOptions {
  LoanMode mode = LoanMode::enforce;
  LoanSummaries summaries;  // std-sammanfattningar (summaries/std.txt + --summaries)
  // --reasons-out: collect every reason per function (FunctionFacts::reasons).
  // Kept here because these options reach every visitor; it changes no verdict.
  bool allReasons = false;
  // STN-62, over units: loan summaries of functions defined in other units
  // (USR -> text, LoanContext::exportSummary). Null: none.
  const std::map<std::string, std::string>* imports = nullptr;
  bool localOwners = false;
  // --dump-loan-summary: print the final loan summary of the functions this
  // names (and of the lambdas in them) to stderr. Changes no verdict.
  std::string dumpSummaries;
};

// Lånemodellen för en funktion: platser, lån och sammanfattningar i stället
// för en regel per idiom. Ett lån får inte överleva en ändring av det lånade
// (G2), argument till samma anrop överlappar inte när ett av dem skrivs (G3).
// Okända uttryck som bär lån ger nej, aldrig ja.
Reason checkLoans(const clang::FunctionDecl& fd);

// STN-106: new does not propagate loans from the initializer to the owner.
bool carriesLoans(clang::QualType type);

// En niebloid i std::ranges (`std::ranges::sort` är ett objekt vars
// operator() är algoritmen, av typen `__sort_fn`): algoritmens namn ("sort"),
// annars tomt. Ett anrop av den är ett anrop av en fri funktion, för både
// LoanCheck och LocalCheck, och trust-namnet är `std::ranges::sort` (STN-24).
std::string niebloid(const clang::FunctionDecl& fd);

// __gnu_cxx::__normal_iterator<...>: en iterator (gsl::Pointer) oavsett headers.
// Also the iterators of std::vector<bool> (STN-242).
// Also std::mdspan with the default accessor, a view (STN-243).
bool isStdIteratorWrapper(const clang::CXXRecordDecl& rd);

// Regeln i std-sammanfattningarna för ett anrop av fd (ingen regel: standarden).
// Samma uppslagning används av LocalCheck (vad en referens från std lånar).
LoanRule libraryRule(const LoanSummaries& lib, const clang::FunctionDecl* fd);

// Över enheter: ett anrop där ett `std::unique_ptr<T>&`-argument (index
// utan objektet) till en egen funktion som saknar definition i TU:n antogs
// behållet. `what` inleder skälet om den anropade inte behåller det.
struct KeptOwnerCall {
  const clang::FunctionDecl* callee = nullptr;
  unsigned index = 0;
  std::string what;
  // instead, the argument (a reference to what holds owners)
  // may be empty in part, and the callee was assumed to require nothing of
  // it; it may leave it anything.
  bool nothingRequired = false;
};

// En per översättningsenhet: sammanfattningar av egna funktioner (vad de
// ändrar, vad returen lånar), härledda ur kropparna och återanvända vid
// anrop. Anropade funktioner sammanfattas vid behov, oavsett ordning.
class LoanContext {
 public:
  // The library must outlive the context. `dump`: --dump-loan-summary.
  explicit LoanContext(const LoanSummaries& lib, bool localOwners = false, std::string dump = {});
  ~LoanContext();
  LoanContext(const LoanContext&) = delete;
  LoanContext& operator=(const LoanContext&) = delete;

  const OwnershipFacts& ownership(const clang::FunctionDecl& fd);
  Reason check(const clang::FunctionDecl& fd);

  // Det funktionen förlitar sig på vid ingången (STN-89, STN-112), för domen:
  // "non-null 'p'", "non-empty 'o.p'". Tomt om inget krav (eller ingen
  // sammanfattning). Efter check().
  std::vector<std::string> requirements(const clang::FunctionDecl& fd) const;
  // Pekarparametrarna (index) som funktionen kräver inte är null (STN-112).
  std::set<unsigned> nonNullParams(const clang::FunctionDecl& fd) const;
  // STN-179: may the method write in *this, or hand out a way to (a non-const
  // loan of a part of *this, returned or stored)? True without a known
  // summary. Calls check() if it has not run.
  bool writesSelf(const clang::FunctionDecl& fd);
  // STN-180: does the method hand out a way to write in *this (a non-const
  // loan of a part of *this, returned or stored)? True without a known
  // summary. Calls check() if it has not run.
  bool lendsSelf(const clang::FunctionDecl& fd);
  // STN-207: a parameter (index) whose loan the function keeps after it
  // returns (stored in *this or a parameter); -1 without a known summary.
  // Calls check() if it has not run.
  std::optional<int> keptParameter(const clang::FunctionDecl& fd);

  // Över enheter, efter en check() som underkände: samma kontroll där
  // `std::unique_ptr<T>&`-argument till egna funktioner utan definition i TU:n
  // antas behållna. Godkänd: de antaganden som behövs (färre prövas bort ett i
  // taget), och funktionens sammanfattning blir den godkända. Annars nullopt.
  std::optional<std::vector<KeptOwnerCall>> checkAssumingKept(const clang::FunctionDecl& fd);
  // `std::unique_ptr<T>&`-parametrarna (index) som funktionen enligt sin
  // sammanfattning aldrig lämnar tomma. Efter en godkänd check().
  std::set<unsigned> keptOwnerParams(const clang::FunctionDecl& fd) const;
  // the parameters (index) of reference or pointer type whose holdings
  // the accepted function requires nothing of (no "requires non-empty").
  std::set<unsigned> unrequiredParams(const clang::FunctionDecl& fd) const;

  // STN-62, over units: the summaries of functions defined in other units
  // (USR -> exportSummary's text). A call of a function without a definition
  // here uses its summary from there, if any; otherwise the default. The
  // map must outlive the context.
  void setImports(const std::map<std::string, std::string>* imports);
  // The summary of fd as text for other units, after an accepted check():
  // only a known summary whose places are all relative to the parameters
  // and *this, with fields that have a USR. Otherwise nullopt.
  std::optional<std::string> exportSummary(const clang::FunctionDecl& fd) const;
  // The USRs of the functions without a definition here whose summary the
  // check of fd's body (and of the lambdas in it) looked for.
  std::set<std::string> wanted(const clang::FunctionDecl& fd) const;

  struct Impl;

 private:
  std::unique_ptr<Impl> impl_;
};

}  // namespace pork
