#pragma once

#include "Facts.hpp"
#include "Levels.hpp"
#include "Ports.hpp"

#include <expected>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace pork {

// STN-244: the receipt's reason for a function whose verdict uses local
// ownership.
inline constexpr char kLocalOwnershipReceipt[] = "local ownership (STN-244) is not recorded in a receipt";

// STN-228: a receipt is what pork found for the exported functions of a
// library (FunctionFacts::exported), written next to the library file when
// the library is built (--receipt-out) and read when a program that links it
// is analysed (--receipt). A call of a function without a definition in the
// analysed sources that a receipt names gets the verdict the receipt gives
// it, instead of needing a trust line: Stone or better is accepted, with the
// receipt as an assumption; anything else is a reason. The receipt is tied
// to the library file by its SHA-256, checked when it is read.
//
// The text, one line per fact, a function's facts indented under it:
//
//   pork-receipt 2
//   pork 0.22.0
//   library libgeo.a sha256 12c1...
//   header geo.hpp sha256 34ab...
//   header-bodies 1
//   body 123 c:@N@geo@F@divisor#
//   function c:@N@geo@F@forward_keep#&$@N@geo@S@Sink#&1$@N@std@S@vector>#I#$@N@std@S@allocator>#I#
//     name geo::forward_keep
//     signature int (geo::Sink &, const std::vector<int> &)
//     abi <target, signature or type name><TAB><fingerprint>
//     level stone
//     via <usr of the PORK_EQUIVALENT reference, DIA-8>
//     throws-if <exception type><TAB><guard, as the verdict shows it>
//     allocates nothing
//     assuming dispatch geo::Sink::put
//     assuming type std::vector
//     dispatch c:@N@geo@S@Sink@F@put#I#
//     requires non-null 'p'
//     reason uses variable 'geo::kept' with static storage
//     loans <the loan summary as text>
//     c <a line of the C contract>
//     flow<TAB>s<TAB>v
//     flow-dep<TAB>return<TAB>v[*]
//     flow-always<TAB>...
//     flow-effect<TAB>port
//
// `allocates nothing` (STN-272): the function and everything it calls
// allocate nothing, with no believed mark on the way (STN-270); without
// the line a caller counts the call as allocating.
// `level` is diamond, gold, silver, bronze, stone, trusted or not-stone,
// as in the report; `reason` only for not-stone. `throws-if` (SLV-249)
// only on a silver function whose declared exit was proved: its contract
// is then only the exceptional one (`<name>__exit`), whose first line
// repeats the type and the guard (kExitContractMarker). An `assuming` line may end in a tab and the
// class the assumption belongs to (`std::vector::clear<TAB>std::vector`),
// for the short form, and in another tab what a trusted function declares
// (STN-258, `Channel::send<TAB><TAB>reads its arguments, keeps no loan`).
// `assuming` lines are the verdict's
// assumptions in their full form. `dispatch` names a virtual method the
// function may call through a dispatching call, directly or through what
// it calls (STN-52): the program that links the library may define
// overrides of it, and each of them shall be Stone there; a method with
// internal linkage has none there and is left out. `loans` is the
// loan model's summary of the function (STN-62), as one unit gives it to
// another. The `c` lines are the C contract of a silver function, line by
// line, for the Silver proofs of its callers (written with --silver). The `flow` lines
// are the function's derived flow (FlowSummary, BRZ-2), fields separated by
// tabs since a place may contain spaces: `flow` with the parameters,
// `flow-dep` an output and the inputs it depends on, `flow-always` an
// output written on every normal return, `flow-effect` external, port,
// outside or throws.
//
// SHD-11: the receipt of a Shield product has the product's verdict after
// the headers, the level with the counts of the verdict line and each
// trusted or assumed name on a line of its own:
//
//   shield stone trusted-functions 1 trusted-fields 0 declared-effects 0 trusted-contracts 0 library-functions 1
//   shield-trusted-function geo::raw_copy
//   shield-library-function strlen
//   shield-standard-library glibc 2.44
//
// with `shield-trusted-field`, `shield-declared-effect <name><TAB><effect>`,
// `shield-trusted-contract` and `shield-compiler-support` (a function the
// compiler emits for the language, which the client's link supplies) the
// same way. A receipt without them says
// nothing about Shield.
// The format of a receipt, its first line (format 2: a function line may
// say gold).
inline constexpr int kReceiptFormatNumber = 2;
inline constexpr std::string_view kReceiptFormat = "pork-receipt 2";
// SLV-249: the first line of the exceptional contract a receipt carries for
// a declared exit, followed by its type, a tab and its guard.
inline constexpr std::string_view kExitContractMarker = "// pork throws-if ";

// SHD-11: what a receipt says about the Shield product it was written for.
struct ReceiptShield {
  std::string level;  // stone, bronze, silver or gold
  std::map<std::string, unsigned> counts;  // by key: trusted-functions, ...
  std::vector<std::string> trustedFunctions, trustedFields, trustedContracts, libraryFunctions;
  std::vector<std::pair<std::string, std::string>> effects;  // name, effect
  std::string standardLibrary;  // "glibc 2.44", empty without one
  std::vector<std::string> compilerSupport;  // memcpy, __divti3: the client's link supplies them
};

// The lines above, for the receipt of a Shield product.
std::string receiptShieldLines(const ReceiptShield& shield);

struct ReceiptEntry {
  std::string usr;
  std::string name;
  std::string signature;
  std::map<std::string, std::string> receiptTypes;
  // Parsed once: a level a receipt's function line may say (core/Levels.hpp).
  LevelName level = LevelName::notStone;
  std::string reason;
  // DIA-8: the usr of the PORK_EQUIVALENT reference its Silver rests on.
  std::string via{};
  // SLV-249: the proved declared exit (`throws-if`), whose exceptional
  // contract is the entry's contract. Empty: none.
  std::string exitType{};
  std::string exitGuard{};
  Assumptions assumptions;
  std::set<std::string> dispatches;
  std::vector<std::string> requirements;
  // BRZ-2, BRZ-7: the function's derived flow, for the flow of its callers
  // (nullopt: not computed, the call is unknown code to the flow).
  std::optional<FlowSummary> flow;
  // STN-62: the loan model's summary of the function (FunctionFacts::
  // loanSummary), for the loan check of its callers (nullopt: the default
  // for a call without a summary).
  std::optional<std::string> loans;
  // STN-228: the contract a caller's Silver proof uses for the function, as a C
  // translation unit of its own (types, the precondition checked, what it
  // may write arbitrary, the postcondition assumed). Only for a function
  // the library proved silver. Empty: none (the caller's proof has no
  // contract for it).
  std::string contract;
  // STN-188: a constructor that only binds its reference parameters to
  // reference fields, so a program may make a composition root with it;
  // rootBinding: why a constructor does more ("" with rootBinds, or for a
  // function that is no constructor with a body).
  bool rootBinds = false;
  std::string rootBinding;
  // STN-270, STN-272: the library found that the function and its callees
  // allocate nothing (`allocates nothing`).
  bool allocatesNothing = false;
  // A level that a proof orders: stone, bronze, silver, gold or diamond.
  bool stoneOrBetter() const { return levelRow(level).rank.has_value(); }
  // Proved free of run-time errors (silver, or gold or diamond over it):
  // the function has a contract a caller's proof may use.
  bool provedSilver() const { return atLeast(level, LevelName::silver); }
  std::string levelText() const { return std::string(levelWord(level)); }
};

struct Receipt {
  std::string porkVersion;
  std::string library;  // the library file's name, without a directory: "libgeo.a"
  std::string sha256;   // of the library file, lower case hex
  // the library's public headers: path (relative to the receipt's
  // directory, or absolute) and SHA-256, as --receipt-header gave them
  std::vector<std::pair<std::string, std::string>> headers;
  std::map<std::string, unsigned> headerBodies{};
  std::map<std::string, ReceiptEntry> entries;  // by usr
  std::optional<ReceiptShield> shield{};        // SHD-11
};

// The receipts a run reads, by the usr of each function they name. A
// function named by two receipts takes the first.
struct Receipts {
  std::vector<Receipt> all;
  // The flows the receipts give, by usr (the first receipt that names one).
  std::map<std::string, FlowSummary> flows() const {
    std::map<std::string, FlowSummary> out;
    for (const Receipt& r : all)
      for (const auto& [usr, e] : r.entries)
        if (e.flow && e.stoneOrBetter()) out.try_emplace(usr, *e.flow);
    return out;
  }
  // The loan summaries the receipts give, by usr (the first receipt that names one).
  std::map<std::string, std::string> loanSummaries() const {
    std::map<std::string, std::string> out;
    for (const Receipt& r : all)
      for (const auto& [usr, e] : r.entries)
        if (e.loans && e.stoneOrBetter()) out.try_emplace(usr, *e.loans);
    return out;
  }
  // SLV-249: the functions with a proved declared exit the receipts give
  // (USR -> exception type), for the calls of their callers.
  std::map<std::string, std::string> exits() const {
    std::map<std::string, std::string> out;
    for (const Receipt& r : all)
      for (const auto& [usr, e] : r.entries)
        if (!e.exitType.empty() && e.provedSilver() && !e.contract.empty()) out.try_emplace(usr, e.exitType);
    return out;
  }
  // The C contracts the receipts give (one translation unit each), for the
  // Silver proofs of their callers.
  std::vector<std::string> contracts() const {
    std::vector<std::string> out;
    std::set<std::string> seen;
    for (const Receipt& r : all)
      for (const auto& [usr, e] : r.entries)
        if (!e.contract.empty() && e.provedSilver() && seen.insert(usr).second)
          out.push_back(e.contract);
    return out;
  }
  // SLV-21: a function has one contract, over all receipts too. A clash:
  // one function whose contract differs between two receipts (the proof
  // would use the first without saying so), or two functions whose
  // contracts have one C name (the prover uses one of the two
  // definitions). Empty: none. The same contract in two receipts (one
  // library reached two ways, or analysed in two directories: the
  // `#line` lines are not compared) is no clash.
  std::string contractClash() const;
  // SLV-2: whether the unit of each contract above (by usr) took plain char
  // as unsigned (the line the translation starts with; without it, signed).
  std::map<std::string, bool> contractCharUnsigned() const {
    std::map<std::string, bool> out;
    for (const Receipt& r : all)
      for (const auto& [usr, e] : r.entries)
        if (!e.contract.empty() && e.provedSilver())
          out.try_emplace(usr, charUnsigned(e.contract));
    return out;
  }
  const ReceiptEntry* find(const std::string& usr, std::string* library = nullptr) const {
    for (const Receipt& r : all)
      if (auto it = r.entries.find(usr); it != r.entries.end()) {
        if (library != nullptr) *library = r.library;
        return &it->second;
      }
    return nullptr;
  }
};

// The assumption a verdict carries for a call that a receipt accepts.
inline std::string receiptAssumption(const std::string& library) { return "receipt " + library; }

// SLV-21 over a receipt (STN-228): `no contract for 'f'` in a Silver reason
// or finding, where f is a function of a receipt, says why the receipt has
// none: f is not silver in the library, or it is but its contract cannot be
// carried (a member function, a condition that calls other functions). The
// function is found by the usr the proof gives the name (usrs); without one
// (or with "", several overloads), by the name, and only when every
// function of the receipts with it gives the same answer.
inline std::string explainReceiptContracts(std::string text, const Receipts& receipts,
                                           const std::map<std::string, std::string>& usrs = {}) {
  static const std::string marker = "no contract for '";
  auto why = [](const std::string& name, const ReceiptEntry& e, const std::string& library) -> std::string {
    if (!e.stoneOrBetter()) return "";
    if (e.provedSilver())
      return "call to '" + name + "' (SLV-21): the receipt of " + library + " records " + e.levelText() +
             " without a contract";
    return "calls '" + name + "', which is " + e.levelText() + " but not silver in the receipt of " + library;
  };
  for (std::size_t at = text.find(marker); at != std::string::npos; at = text.find(marker, at + 1)) {
    std::size_t start = at + marker.size();
    std::size_t end = text.find('\'', start);
    if (end == std::string::npos) break;
    std::string name = text.substr(start, end - start);
    std::set<std::string> whys;
    if (auto u = usrs.find(name); u != usrs.end() && !u->second.empty()) {
      std::string library;
      if (const ReceiptEntry* e = receipts.find(u->second, &library)) whys.insert(why(name, *e, library));
    } else {
      for (const Receipt& r : receipts.all)
        for (const auto& [usr, e] : r.entries)
          if (e.name == name) whys.insert(why(name, e, r.library));
    }
    if (whys.size() != 1 || whys.begin()->empty()) continue;
    std::string replacement = *whys.begin();
    text.replace(at, end + 1 - at, replacement);
    at += replacement.size() - 1;
  }
  return text;
}

// --receipt-out: what the receipt says about the library file; `text`
// receives the receipt after the analysis.
// The C name a receipt's contract defines its function under: the target
// of its `#define f_... NAME` line, or empty.
std::string contractCName(const std::string& contract);

// SLV-21 for --receipt-out: a contract of the receipt text whose C name a
// contract file of the run (std.c, --contracts) defines too (`definedIn`:
// C name -> file). Every client would stop on it, so the library's run
// does. Empty: none.
std::string receiptOwnClash(std::string_view text, const std::map<std::string, std::string>& definedIn);

struct ReceiptOut {
  std::string porkVersion;
  std::string library;
  std::string sha256;
  std::vector<std::pair<std::string, std::string>> headers;  // as in Receipt
  std::string text;
  std::set<std::string> inputHeaders{};
  // The highest level the run proves (silver; gold with --gold, diamond
  // with --diamond): a function line says no more, as the report does.
  LevelName top = LevelName::silver;
  std::map<std::string, unsigned> headerBodies{};
  // The symbols the library defines: a function none of whose linker
  // names is among them is not in the library (a definition the analysis
  // read but the library does not link in), and is left out, named in
  // leftOut. Unset: no comparison (the unit tests).
  std::optional<std::set<std::string>> symbols{};
  std::vector<std::string> leftOut{};
  // DIA-8: functions whose `via` reference is not in the receipt, as
  // (name, the reference's name): a client reads them as Stone.
  std::vector<std::pair<std::string, std::string>> viaNotExported{};
};

// DIA-8: the functions of a receipt text whose `via` line names a
// reference that has no function line of its own in it, as (usr of the
// function, usr of the reference), in the receipt's order. A receipt that
// does not parse gives none.
std::vector<std::pair<std::string, std::string>> receiptViaNotExported(std::string_view text);

// STN-228: `text` with the path of each `#line N "path"` line that follows
// `prefix` (`"  c "` in a receipt, `""` in a contract) replaced by
// `path(old)`. A path with a backslash or a quote inside is kept as it is.
std::string mapLinePaths(std::string_view text, std::string_view prefix,
                         const std::function<std::string(const std::string&)>& path);

// The text above; an error names the line. A Shield line that disagrees
// with the function lines (SHD-11) is an error too.
std::expected<Receipt, std::string> parseReceipt(std::string_view text);

// The receipt of the exported functions among `facts` that `include` takes
// (the run's --only), with their final verdicts; a line says at most
// `top`, the run's highest level (ReceiptOut::top).
std::string writeReceipt(const FactsMap& facts, const std::map<std::string, Verdict>& verdicts,
                         const std::map<std::string, FlowSummary>& flows, const Receipts& read,
                         const std::string& porkVersion, const std::string& library, const std::string& sha256,
                         const std::vector<std::pair<std::string, std::string>>& headers,
                         const std::function<bool(const FunctionFacts&)>& include,
                         const std::map<std::string, unsigned>& headerBodies = {},
                         LevelName top = LevelName::silver);

}  // namespace pork
