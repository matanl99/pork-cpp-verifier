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

// --loans: the loan model (docs/stone_model.md) always runs; Stone requires
// both LocalCheck and the loan model to approve (LocalCheck no longer has
// rules for all loans, so Stone without the model would be unsound).
//  enforce = default
//  report  = the same Stone verdict, plus a line with the verdicts of the
//            model and of the rules separately (tests/check_loans.py)
enum class LoanMode { enforce, report };

struct LoanOptions {
  LoanMode mode = LoanMode::enforce;
  LoanSummaries summaries;  // std summaries (summaries/std.txt + --summaries)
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

// The loan model for a function: places, loans and summaries instead of a
// rule per idiom. A loan must not survive a change of what is borrowed (G2);
// arguments to the same call do not overlap when one of them is written (G3).
// Unknown expressions that carry loans give no, never yes.
Reason checkLoans(const clang::FunctionDecl& fd);

// STN-106: new does not propagate loans from the initializer to the owner.
bool carriesLoans(clang::QualType type);

// A niebloid in std::ranges (`std::ranges::sort` is an object whose
// operator() is the algorithm, of type `__sort_fn`): the algorithm's name
// ("sort"), otherwise empty. A call of it is a call of a free function, for
// both LoanCheck and LocalCheck, and the trust name is `std::ranges::sort`
// (STN-24).
std::string niebloid(const clang::FunctionDecl& fd);

// __gnu_cxx::__normal_iterator<...>: an iterator (gsl::Pointer) regardless of headers.
// Also the iterators of std::vector<bool> (STN-242).
// Also std::mdspan with the default accessor, a view (STN-243).
bool isStdIteratorWrapper(const clang::CXXRecordDecl& rd);

// The rule in the std summaries for a call of fd (no rule: the default).
// LocalCheck uses the same lookup (what a reference from std borrows).
LoanRule libraryRule(const LoanSummaries& lib, const clang::FunctionDecl* fd);

// Over units: a call where a `std::unique_ptr<T>&` argument (index without
// the object) to an own function that has no definition in the TU was assumed
// kept. `what` opens the reason if the callee does not keep it.
struct KeptOwnerCall {
  const clang::FunctionDecl* callee = nullptr;
  unsigned index = 0;
  std::string what;
  // instead, the argument (a reference to what holds owners)
  // may be empty in part, and the callee was assumed to require nothing of
  // it; it may leave it anything.
  bool nothingRequired = false;
};

// One per translation unit: summaries of own functions (what they change,
// what the return borrows), derived from the bodies and reused at calls.
// Called functions are summarized on demand, regardless of order.
class LoanContext {
 public:
  // The library must outlive the context. `dump`: --dump-loan-summary.
  explicit LoanContext(const LoanSummaries& lib, bool localOwners = false, std::string dump = {});
  ~LoanContext();
  LoanContext(const LoanContext&) = delete;
  LoanContext& operator=(const LoanContext&) = delete;

  const OwnershipFacts& ownership(const clang::FunctionDecl& fd);
  Reason check(const clang::FunctionDecl& fd);

  // What the function relies on at entry (STN-89, STN-112), for the verdict:
  // "non-null 'p'", "non-empty 'o.p'". Empty if no requirement (or no
  // summary). After check().
  std::vector<std::string> requirements(const clang::FunctionDecl& fd) const;
  // The pointer parameters (index) that the function requires not to be null (STN-112).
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

  // Over units, after a check() that failed: the same check where
  // `std::unique_ptr<T>&` arguments to own functions without a definition in
  // the TU are assumed kept. Approved: the assumptions needed (fewer are tried
  // by dropping one at a time), and the function's summary becomes the approved
  // one. Otherwise nullopt.
  std::optional<std::vector<KeptOwnerCall>> checkAssumingKept(const clang::FunctionDecl& fd);
  // The `std::unique_ptr<T>&` parameters (index) that the function, according
  // to its summary, never leaves empty. After an approved check().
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
  // STN-39: (line, column) of each dereference in fd of a position a std
  // algorithm returned over pointers that may be the end of its range.
  std::set<std::pair<unsigned, unsigned>> endsLeftToSilver(const clang::FunctionDecl& fd) const;

  struct Impl;

 private:
  std::unique_ptr<Impl> impl_;
};

}  // namespace pork
