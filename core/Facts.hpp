#pragma once

#include "Assumptions.hpp"
#include "Flow.hpp"
#include "StackUsage.hpp"

#include <cstdint>
#include <expected>
#include <functional>
#include <map>
#include <optional>
#include <memory>
#include <set>
#include <string>
#include <tuple>
#include <string_view>
#include <utility>
#include <vector>

namespace pork {

// En "reason" är varför något INTE är Stone. nullopt betyder godkänt.
using Reason = std::optional<std::string>;

// En anropad funktion, som anroparen ser den.
// Ett dispatchande anrop (virtuellt, kan nå vilken override som helst)
// registreras under "dispatch:" + usr för den anropade metoden.
inline constexpr std::string_view kDispatchPrefix = "dispatch:";
// STN-174: ett std-anrop som kör en virtuell metod i std::error_category
// (`ec.message()`, `ec == std::errc::...`). Nyckeln är kNoOverridePrefix + den
// virtuella metodens usr; en override i de analyserade källorna underkänner
// anroparen (programmets kod, STN-67).
inline constexpr std::string_view kNoOverridePrefix = "nooverride:";
// STN-174: anropet rör filsystemet; antagandet "filesystem: no race".
inline constexpr std::string_view kFilesystemKey = "filesystem:";
// a std function that orders by a comparator from the program (a
// function, a lambda, a function object) requires a strict weak order
// ([alg.sorting]). The key is kOrderPrefix + the usr of the function that
// compares; the assumption names it, and Silver proves the order on it.
inline constexpr std::string_view kOrderPrefix = "order:";
// STN-177: a std function whose predicate shall be an equivalence relation
// ([alg.unique], [alg.is.permutation], [list.ops]), with a predicate from
// the program. The key is kEquivalencePrefix + the usr of the function that
// compares; the assumption names it (Silver does not prove it yet).
inline constexpr std::string_view kEquivalencePrefix = "equivalence:";
// STN-201: a std::function given to a std function as its comparator. The
// key is kCallableOrderPrefix + the usr of its operator(); every target
// (FunctionFacts::callableOrder) shall be a strict weak ordering.
inline constexpr std::string_view kCallableOrderPrefix = "order-of:";
// STN-190: the function that std::async runs as a task (a function of the
// program or a lambda's call operator). The key is kAsyncPrefix + its usr.
// It runs in another thread, so everything it reaches transitively shall be
// code of the program or std, without output, dispatch or std's shared state.
inline constexpr std::string_view kAsyncPrefix = "async:";
// STN-204: a function that a parallel algorithm (std::for_each with an
// execution policy) calls from several threads at once: what its lambda
// argument calls of the program, or a function given by name. The key is
// kParallelPrefix + its usr; the same rules as for a task of std::async.
inline constexpr std::string_view kParallelPrefix = "parallel:";
// STN-7: a cast of *this to D in a member function of its CRTP base B,
// under the closed-world assumption that every B is the base of a D. The key
// is kCrtpPrefix + the usr of B; the adapter rejects the function when a unit
// makes a B that is not (Crtp.hpp).
inline constexpr std::string_view kCrtpPrefix = "crtp:";
// STN-238 (experiment): a use of a self-locking object with static storage.
// The key is kSharedStatePrefix + its name; the assumption names it. Its
// member functions lock, so a task may reach it.
inline constexpr std::string_view kSharedStatePrefix = "shared:";

struct Callee {
  std::string name;           // med templateargument, för utskrift: "std::clamp<float>"
  std::string qualifiedName;  // utan templateargument, matchas mot trust-listan och
                              // redovisas som antagande: "std::clamp", "std::optional::reset"
  bool trusted = false;       // deklarationen är märkt pork::trusted
  std::string alias{};        // ett annat namn som trust-listan också kan betro:
                              // "sqrt" för "std::sqrt" (glibc:s ::sqrt via using i std),
                              // "std::ranges::__find_if_fn::operator()" för "std::ranges::find_if"
  bool inProject = false;     // deklarerad utanför systemheaders (STN-128)
  std::string group{};        // en medlem i en betrodd klass: klassen i den korta formen
                              // av antagandena, med standardens alias ("std::string")
  std::string at{};           // första anropets plats, "fil:rad", för meddelanden ("" = okänd)
  std::string claim{};        // STN-258: what the trusted function declares (PORK_EFFECT)
};

// STN-24: the replaceable global allocation and deallocation functions
// ([new.delete]), every form: not trusted by the built-in list.
inline bool globalAllocationFunction(const std::string& qn) {
  return qn == "operator new" || qn == "operator new[]" || qn == "operator delete" || qn == "operator delete[]";
}

// STN-190: std functions that read or write state shared by every thread
// (a hidden static buffer, the C locale, the environment, the random state,
// the program's exit). A task of std::async shall not reach them.
inline bool sharedStateStd(const std::string& qn) {
  static const char* const names[] = {
      "rand", "srand", "strtok", "setlocale", "localeconv", "localtime", "gmtime", "ctime", "asctime",
      "getenv", "setenv", "putenv", "unsetenv", "tmpnam", "mblen", "mbtowc", "wctomb", "mbrlen", "mbrtowc",
      "wcrtomb", "strerror", "signal", "raise", "exit", "quick_exit", "abort", "atexit", "at_quick_exit",
      "system", "srandom", "random", "drand48", "srand48", "lrand48"};
  std::string n = qn.starts_with("std::") ? qn.substr(5) : qn;
  for (const char* s : names)
    if (n == s) return true;
  return qn.starts_with("std::locale") || qn.starts_with("std::random_device");
}

// STN-190: a call that changes the C or C++ global locale.
inline bool changesLocale(const std::string& qn) {
  return qn == "setlocale" || qn == "std::setlocale" || qn == "std::locale::global" || qn == "_wsetlocale";
}

// STN-190: what is wrong when a task of std::async calls c, which has no
// definition in the analysed sources (std, a trusted function, an
// assumption): input or output, a virtual call, the filesystem, std's shared
// state, or a function trusted outside std. `name` is how to show it.
inline std::optional<std::string> asyncLeafProblem(const std::string& key, const Callee& c) {
  // A type of std's that the function uses ("type std::jthread"): checked
  // as std's functions are (STN-206: a std::jthread's own thread is a task
  // of the function that starts it, checked there).
  const std::string q = c.qualifiedName.starts_with("type std::") ? c.qualifiedName.substr(5) : c.qualifiedName;
  if (key.starts_with(kDispatchPrefix))
    return "makes a virtual call ('" + c.name + "'), which may reach any override";
  if (key.starts_with(kCrtpPrefix)) return std::nullopt;  // an assumption about the program's classes
  if (key.starts_with(kSharedStatePrefix)) return std::nullopt;  // its member functions lock
  if (key.starts_with(kNoOverridePrefix) || key.starts_with(kFilesystemKey))
    return "calls '" + c.name + "', which reaches state shared by every thread";
  if (q.starts_with("output ") || q.starts_with("input ")) return "does input or output ('" + q.substr(q.find(' ') + 1) + "')";
  if (q.starts_with("precondition ") || q.starts_with("throws ") || q.starts_with("strict weak order ") ||
      q.starts_with("equivalence relation ") ||
      q == "std::async task" || q == "parallel algorithm element function" || q == "std::jthread thread")
    return std::nullopt;
  if (!q.starts_with("std::") && !q.starts_with("__gnu_cxx::"))
    return "calls '" + c.name + "', which has no definition in the analysed sources (a trusted function may reach "
           "state shared by every thread)";
  if (sharedStateStd(q)) return "calls '" + c.name + "', which uses state shared by every thread";
  return std::nullopt;
}

// Aliasfrågor mellan en port och dess implementationer (STN-55), som inte går
// att avgöra i en TU: implementationerna kan ligga i andra. Typer anges med
// sitt kanoniska namn; `reach` är typerna som ett objekt av typen kan
// innehålla (typen själv, fält, baser, typargument, transitivt).
struct RefShape {        // en kontextreferens (STN-53) i en klass
  std::string field;     // "Logger::text_"
  std::string type;
  std::set<std::string> reach;
  bool isConst = false;
};
struct ArgShape {        // ett referensargument i ett dispatchande anrop
  std::string text;      // som i källan
  std::string type;
  std::set<std::string> reach;
  bool isConst = false;
  // Vägen börjar i *this och går bara genom värdefält: objekten som
  // innehåller argumentet är kända (typerna längs vägen). Annars okända.
  bool known = false;
  std::set<std::string> containers;
};
struct DispatchCall {
  std::string usr;       // den anropade metoden (utan kDispatchPrefix)
  std::vector<ArgShape> args;
};

// STN-270: what a function does that may allocate, or a call to follow, in
// source order. `own`: the function itself may allocate here (`what` names
// it: "new Widget", "throw", "std::vector::push_back"). `call`: a call of
// the function `usr` (named `what`), whose own answer counts. `closed`: a
// dispatching call of `usr` on a class with internal linkage: `usr` and
// every override of it in the run count. `assumed`: a call of the trusted
// function `what`, marked PORK_NO_ALLOC: believed (STN-272).
struct AllocEvent {
  enum class Kind { own, call, closed, assumed };
  Kind kind = Kind::own;
  std::string what;
  std::string usr{};
  std::string file{};
  unsigned line = 0;
  bool implicit = false;  // a call the source does not write (a destructor, a copy)
  bool operator==(const AllocEvent&) const = default;
};

// STN-270: the first allocation of an answer: what, where, in which
// function, and a note ("trusted", "not analysed", ...).
struct AllocSite {
  std::string what;
  std::string file{};
  unsigned line = 0;
  bool implicit = false;
  std::string note{};
  std::string in{};
  bool operator==(const AllocSite&) const = default;
};

// "std::vector::push_back at a.cpp:12 (implicit, note, in fill)", the file
// as `path` gives it.
inline std::string allocationText(const AllocSite& s,
                                  const std::function<std::string(const std::string&)>& path = {}) {
  std::string text = s.what;
  if (!s.file.empty()) text += " at " + (path ? path(s.file) : s.file) + ":" + std::to_string(s.line);
  std::string inner;
  if (s.implicit) inner = "implicit";
  if (!s.note.empty()) inner += (inner.empty() ? "" : ", ") + s.note;
  if (!s.in.empty()) inner += (inner.empty() ? "" : ", ") + ("in " + s.in);
  return inner.empty() ? text : text + " (" + inner + ")";
}

// Silver: en funktion översatt till C (för CBMC). Varje funktion översätts för
// sig; kärnan sätter ihop programmet för en funktion och allt den anropar.
// Självtest av förvillkoren: ett eget program som antar dem och sedan har
// __CPROVER_assert(0, kSatisfiableMarker). Kan förvillkoren gälla misslyckas
// den (som väntat); håller den kan de aldrig gälla, och då är varje bevis tomt.
// Eget program: i samma program som beviset gjorde den cbmc mångdubbelt långsammare.
inline constexpr const char* kSatisfiableMarker = "pork: preconditions are satisfiable";

// Självtest av räckvidden: ett eget program med PORK_REACH_<namn>
// definierat, där varje sats i funktionen har __CPROVER_assert(0, "<markör>
// <namn> <id>"). En markör som inte misslyckas nås aldrig inom modellens
// gränser (--vector-bound, --unwind), och då är beviset tomt för den delen.
inline constexpr const char* kReachMarker = "pork: reached";

// Ett översättningsfel som är modellens gräns och inte en form som saknas: en
// vektor eller sträng med ett konstant antal element större än modellens plats.
// The verdict reports the limit directly (core/Silver.cpp).
inline constexpr std::string_view kModelLimit = "pork model limit: ";

// Ett bevisprogram: inte ett självtest (nåbarheten, förvillkoren) eller ett
// beroendeorakel, där en FAILURE är ett svar och inte ett fel.
inline constexpr const char* kUniqueMarker = "pork: two permitted return values";
inline constexpr const char* kGoldMarker = "pork: alternative output violates POST";
// GLD-8: the question whether the exit guard holds (or, with
// PORK_EXIT_NEVER, fails) for every allowed input.
inline constexpr const char* kExitGuardMarker = "pork: exit guard question";
// GLD-8: the goldEntry of a [[noreturn]] declared exit, which is never run.
inline constexpr const char* kNoNormalExit = "/* GLD-8: no normal exit */\n";
inline constexpr const char* kOracleMarker = "pork flow oracle";

// SLV-260: a heap query is the proof program with `#define PORK_HEAP_BOUND
// <b>` first and the root's heapEntry, which asserts this after the call.
// The harness gives the peak (and the overflow flag) as trace inputs.
inline constexpr const char* kHeapMarker = "pork: heap bound";
inline constexpr const char* kHeapPeakInput = "pork heap peak";
inline constexpr const char* kHeapOverflowInput = "pork heap overflow";
inline bool isProofProgram(std::string_view program) {
  return !program.starts_with("#define PORK_REACH_") && program.find(kSatisfiableMarker) == std::string_view::npos &&
         program.find(kUniqueMarker) == std::string_view::npos &&
         program.find(kOracleMarker) == std::string_view::npos && program.find(kGoldMarker) == std::string_view::npos;
}
inline constexpr auto kApplyProofBound = "#define PORK_APPLY_PROOF_BOUND 1\n";
inline std::string reachMacro(const std::string& cname) { return "PORK_REACH_" + cname; }
// SLV-127: defined in the programs whose root (the function proved) is cname.
inline std::string rootMacro(const std::string& cname) { return "PORK_ROOT_" + cname; }
// A hint about the code, not about its safety (a `note:` on stderr), at a
// place in the function's own file. It names its help entry.
struct LineNote {
  unsigned line = 0;
  unsigned column = 0;
  std::string text;
  bool operator==(const LineNote&) const = default;
};

struct ReachPoint {
  unsigned line = 0;  // i C++-källan
  unsigned column = 0;
  // SLV-70: satsen kan inte ge ett körtidsfel (`return;`, `return` av en
  // konstant utan sidoeffekter som ryms i returtypen).
  bool harmless = false;
  bool operator==(const ReachPoint&) const = default;
};

// Beroendeoraklet (--flow-oracle, docs/bronze.md steg 3): ett löv är en del av
// en indata eller utdata som platsmodellen i --flow namnger ("t.total@Totals",
// "v[*]", "return"). assume/compare: C-villkor för att körning a och b har lika
// värde där (assume över hela lagringen, compare bara över det som finns).
struct OracleLeaf {
  std::string path;
  std::string assume;
  std::string compare;
  bool output = false;  // utdata: T&-parameter, *this i icke-const metod, resultatet
};
struct FlowOracleHarness {
  std::string setup;  // indata för körning a och b (godtyckliga, giltiga)
  std::string run;    // båda anropen av __entry (förvillkoren antas), resultat pork_ra/pork_rb
  std::vector<OracleLeaf> leaves;
};

// SLV-125: what a loop in another unit needs of a step with PORK_POST,
// whose body only its own unit sees: parameters (by index) whose size the
// contract keeps, parameters its precondition reads, and its counting
// fields (`r.f == st.f + C` with the result, `w.f == PORK_OLD(w.f) + C`).
struct StepContract {
  struct Counting {
    bool result = false;   // new value in the result, old in param; else both in param
    unsigned param = 0;
    std::string field;     // empty: the integer itself
    std::int64_t step = 0;
    bool operator==(const Counting&) const = default;
  };
  std::set<unsigned> keepsSize;
  std::set<unsigned> preconditionReads;
  std::vector<Counting> counting;
  bool operator==(const StepContract&) const = default;
};

struct Replacement {
  std::string reference, name, signature, location, error;
  // Nonempty only for a checked span-to-pointer signature mapping.
  std::string bufferReferenceSignature{};
  bool operator==(const Replacement&) const = default;
};

// DIA-8: the loop of one function of a pair, by rounds. The reference
// folds a round over the span one element a round (chunk 0); the
// implementation folds a round over C elements, then the rest one by one.
// A round is a C block that sets pork_out from pork_in_acc and the
// elements at pork_in_x: a call of a step function, or the loop body's own
// expression (DIA-8), translated from the same AST as the
// function.
struct Rounds {
  std::string start;      // the accumulator's start value, in decimal
  std::string acc, elem;  // the C types of the accumulator and the element
  unsigned chunk = 0;
  std::string round, rest{};
  // The USR of the step a round calls, when it is one call; empty inline.
  std::string roundStep{}, restStep{};
  // Every step function the rounds call: each shall be Silver on its own.
  std::vector<std::string> steps{};
  // DIA-8 S0 (--silver-via-equivalent): the start value is a constant
  // expression ([expr.const], no undefined behaviour), not only foldable.
  bool startConstant = false;
  // DIA-8 L1/L2: the C type of std::size_t, and PTRDIFF_MAX / sizeof(T)
  // in decimal, the largest size a span of T may have.
  std::string size{}, sizeLimit{};
  bool operator==(const Rounds&) const = default;
};

struct Comparison {
  std::string executable{};  // Optional definition without induction branches.
  std::string predicate, inputs, arguments, result, signature, unsupported;
  // Why the body alone cannot run in a comparison. A function the pair
  // only calls needs no more; unsupported also covers the signature.
  std::string bodyUnsupported{};
  std::string copies, copiedArguments, observations, model;
  bool alternative = false;
  // Equal read-only signatures share one input. Dynamic spans also
  // retain the pointer/count setup in inputs for a change of signature.
  std::string sharedInputs{};
  // DIA-7: the pointer parameters compared as places, each one the function
  // requires non-null ("0,2"). Both functions of a pair shall require the same.
  std::string nonNullPlaces{};
  std::optional<unsigned> spanBound{};  // reference domain may exceed the model
  // DIA-2: the library functions (system declarations) whose calls the
  // translation wrote out in the C body as its own model (std::array's
  // operator[], a std::string constructor), not as a call to a contract.
  std::set<std::string> libraryModels{};
  enum class Buffer { none, span, pointer, fixed };
  Buffer buffer = Buffer::none;
  bool variableArithmetic = false;  // auto solver hint for Diamond equality
  bool constantDivision = false;  // solver hint only, no change to the executable body
  // DIA-9: the declared exit's type; the body is then `<name>__exit(_Bool
  // *pork_raised, ...)` in executable.
  std::string exitType{};
  std::optional<Rounds> rounds{};
  bool operator==(const Comparison&) const = default;
};

struct DiamondResult {
  Replacement binding;
  std::set<std::string> shared{};
  std::string domain = "unchecked", status = "unchecked", detail{};
  bool proved = false;
  // The implementation is Silver but for a line of its own that the proof
  // never reaches: only a difference the comparison finds counts.
  bool unreached = false;
  bool operator==(const DiamondResult&) const = default;
};

struct CFunction {
  std::string name;  // C-namnet
  // Typer och kontraktsprototyper som definitionen behöver, i beroendeordning.
  // Nyckeln gör att samma typ från flera funktioner bara tas med en gång.
  std::vector<std::pair<std::string, std::string>> decls;
  std::string prototype;
  std::string definition;  // PORK_PRE kontrolleras (så anropas funktionen)
  std::string entry;       // PORK_PRE antas, plus pork_harness() som anropar med godtyckliga indata
  // SLV-246: the proved clause belongs to the function, and each
  // supported call names the exact type its continuation handles.
  std::string exitType{};
  std::string exitGuard{};
  std::map<std::string, std::string> exitCalls{};  // callee USR -> exception type
  // Optional advice after a timeout. Receiver sizes have separate
  // C expressions for the solver and C++ spellings for the user.
  std::map<std::string, std::string> receiverBounds{};
  std::vector<std::string> boundCandidates{};
  // Wider alternatives for the same expression, in increasing order.
  std::map<std::string, std::vector<std::string>> widerBounds{};
  std::string boundWitness{};
  std::string boundSkip{};  // opt-in explanation when translation produced no candidates
  std::string proofDomain{};  // display text, never an assumption on callers
  std::string satisfiable;  // självtest (eget program): förvillkoren antas, sedan kSatisfiableMarker; tomt = inga förvillkor
  std::vector<ReachPoint> reach;  // markörerna i definitionen, i id-ordning
  std::map<std::string, std::string> contracts;  // C-namn på anropade kontrakt -> C++-namn
  // the usr of a called function without a definition here, by its C name
  // (a key of contracts): the C++ name alone does not tell overloads apart
  std::map<std::string, std::string> contractUsrs;
  std::set<std::string> assumptions;  // modellens gränser, t.ex. "std::vector size <= 16"
  // SLV-16: what runs as often as the inputs say, which the prover unrolls
  // to --unwind: "the loop at line 2", "the recursive call at line 3". A
  // timeout names them (SLV-89).
  std::set<std::string> openRounds;
  // SLV-192: integer products of two values that are not constants, "the
  // product at line 5". A prover handles such a product bit by bit; a
  // timeout names them.
  std::set<std::string> openProducts;
  // SLV-192: floating-point multiplications and divisions with two
  // nonconstant operands. These are possible sources of cost on a timeout.
  std::set<std::string> openFloatOperations;
  // SLV-192: translated text operations and sequence growth in loop bodies.
  std::set<std::string> modelCosts;
  // SLV-70: modellen begränsar indata eller tillstånd (en storlek <= --vector-bound).
  // Utan det täcker modellen alla indata, och en sats som aldrig nås är död.
  bool bounded = false;
  // Testramens indata har en storleksgräns (roten i ett bevis), och
  // godtyckligt tillstånd i kroppen eller kontraktet (havoc efter ett kontrakt
  // eller en dispatch) har det. En inlinad funktions egen testram är inte med
  // i anroparens bevis.
  bool harnessBounded = false;
  // SLV-52: the invariants of objects inside the inputs that the root's
  // proof assumes on entry (`the invariant of 'T' inside 'p'`). The
  // reachability program leaves them out under PORK_FREE_INSIDE.
  std::vector<std::string> insideInvariants;
  // One entry per source loop in this translation. Rebuilding the
  // unrolled branch must not count the same statement twice.
  std::map<unsigned, bool> inductionForms{};
  // A generator was selected, but no loop requested a candidate from it.
  bool loopGeneratorSkipped = false;
  // SLV-125: the definition has induction loops, and with PORK_UNROLL defined
  // the same loops unrolled (the proof to fall back on).
  bool unrolled = false;
  // Some of them also when the function is called in another's proof (the
  // SLV-125 induction loops; SLV-127 search loops are only the root's).
  bool unrolledInCallers = false;
  // SLV-127: it has search loops (used only with PORK_ROOT_<name>).
  bool searchLoops = false;
  // Root-only accumulator proofs overapproximate the state after the loop.
  // Only a concrete retry can report a finding from such a proof.
  bool accumulatorInduction = false;
  // SLV-190: it has a std::unique_ptr<T> that may own an object of any
  // class derived from T, whose destruction runs a destructor it cannot see.
  bool destroysPolymorphic = false;
  // The assumptions only the unrolled loops make (`loop at line N: K
  // iterations`): they count only when the verdict comes from that proof.
  std::set<std::string> unrolledAssumptions;
  // SLV-127: those of the unrolled search loops, which are the root's proof
  // only with PORK_UNROLL, and always in a caller's proof.
  std::set<std::string> searchAssumptions;
  bool bodyBounded = false;
  // Anrop till egna funktioner som inte är definierade i den här TU:n: C-namn
  // -> kontraktets C-namn (tomt om inget kan finnas, t.ex. för metoder).
  // Silver tar med översättningen från en annan TU om den finns, annars kontraktet.
  std::map<std::string, std::string> externals;
  // SLV-21: of an external without a contract, a declaration without a
  // prototype (`int f_x();`). Silver puts it in a program that has no
  // translation of the function, so the program compiles and the prover
  // reports the missing body: "no contract for".
  std::map<std::string, std::string> bodiless;
  // SLV-125: with PORK_POST, what a loop in another unit needs of it as a
  // step (its USR in another unit's stepsWanted).
  std::optional<StepContract> step;
  // SLV-125: USRs of steps of loops here whose body is in another unit: the
  // unit is translated again with their StepContract.
  std::set<std::string> stepsWanted;
  // SLV-249: the functions without a definition in this unit that it calls
  // (USRs), so that a unit calling one with a declared exit in another unit
  // is translated again with that exit known (TranslateOptions::externalExits).
  std::set<std::string> exitsWanted;
  // Med PORK_POST: en version med samma namn och signatur som bara
  // kontrollerar förvillkoret och returnerar ett godtyckligt resultat som
  // uppfyller eftervillkoret (T&-parametrar och *this får godtyckliga nya
  // värden). Anropare använder den i stället för koden. Tom = ingen POST.
  std::string contract;
  Comparison comparison{};
  std::string uniqueEntry{};
  std::string goldEntry{};  // Optional witness query, with the same arbitrary outputs as contract.
  // GLD-8: with --gold, of a declared exit: the guard question (kExitGuardMarker).
  std::string exitGuardEntry{};
  // STN-228: the contract version for a caller outside the library, in a
  // receipt: as `contract`, also without a postcondition (the precondition
  // is checked, what the function may write gets arbitrary values). Only
  // with TranslateOptions::outsideContracts; empty when it cannot be made.
  std::string outside;
  std::set<std::string> contractCallees;  // USR för funktioner som PRE/POST/invarianter anropar
  // SLV-190: USRs of overriders the translation calls directly, on an owner
  // whose dynamic type the function knows. Stone sees a dispatching call;
  // Silver takes each into the proof as a callee.
  std::set<std::string> devirtualized;
  // SLV-203: the usrs of comparators whose strict weak order the
  // translation checks where it sorts by them (on the elements sorted), so
  // that this function needs no SLV-110 proof of their order. Only for an
  // algorithm whose every use of the comparator is so checked.
  std::set<std::string> orderChecked;
  // SLV-68: callees given a std::span over an owned array larger than the
  // model's capacity (USR -> its number of elements). The proof takes their
  // contract; it holds only if each is silver for every size.
  std::map<std::string, std::uint64_t> largeSpanCallees;
  // STN-83: USRs of functions called only in the operand of a throw,
  // or as the begin()/end() of a range-for over a forwarding class
  // (SLV-234), which the C code never contains; Silver leaves them out of
  // the proof.
  std::set<std::string> throwOnly;
  // Gränssnittskontrakt (kontraktsfilen): `_Bool <name>__pre(...)` och
  // `_Bool <name>__post([resultat,] ...)` för Liskov-bevisen. Tomt annars.
  std::string predicates;
  // Virtuell metod: per metod den uppfyller kontraktet för (sig själv och de
  // den överskuggar, usr) en pork_harness som antar kontraktets förvillkor,
  // anropar metoden och kontrollerar kontraktets eftervillkor.
  std::map<std::string, std::string> lsp;
  // for a function of two values of one type that returns bool, a
  // pork_harness that checks with arbitrary values that it is a strict weak
  // order (irreflexive, asymmetric, transitive, incomparability transitive).
  // Empty for other functions.
  std::string order;
  // SLV-52: a harness (`void pork_harness(void)`) that calls each lambda of
  // the function that captures nothing and takes scalars, with arbitrary
  // arguments; empty if there is none. lambdaReach: the ids in `reach` of
  // the statements of those lambdas. A statement there that the proof does
  // not reach counts as reached when the harness proves the lambda for
  // every argument and reaches it.
  std::string lambdaEntry;
  // SLV-259 (--heap): the entry with SLV-260's property after the call,
  // and the first request of the function that the translation does not
  // count ("new Cell at line 7 is not counted yet"); empty without --heap.
  std::string heapEntry{};
  std::string heapUncounted{};
  // The library operations the translation counts, one entry per call,
  // as "<what>@<file>:<line>" of their STN-270 event
  // ("std::vector::push_back@a.cpp:9"); the gate takes each event once.
  std::vector<std::string> heapCounted{};
  std::set<std::size_t> lambdaReach;
  // SLV-52: the ids in `reach` of each lambda instance that only std::visit's
  // dispatch calls, one set per alternative. [variant.visit] instantiates
  // the visitor for every alternative, so an instance for one the variant
  // never holds is not code the program runs.
  std::vector<std::set<std::size_t>> dispatchArms;
  // for a bounded model, macros that set larger bounds (twice
  // --vector-bound) and enough loop rounds, put before the proof program for
  // a second proof. An error found only there is still an error. Empty when
  // nothing in the model is bounded.
  std::string widePrefix;
  unsigned wideBound = 0;
  // --vector-bound, when the model is bounded (as widePrefix); 0 otherwise.
  unsigned sizeBound = 0;
  // SLV-130: every std::vector in the function is a reference parameter used
  // in place, so the program may be proved in model B (PORK_VECTOR_B), where
  // such a vector has any size.
  bool vectorB = false;
  bool sliceB = false;  // root-only sufficient proof for model B, retry concretely on any failure
  // SLV-130: the model is bounded also in model B (a bound other than the
  // size of a std::vector of model B).
  bool boundedB = false;
  // SLV-133: C names of integer value parameters the function divides by
  std::vector<std::string> divisors;
  // SLV-136: a precondition `a + c <= b` on unsigned values, which wraps
  // around for a large a, and the form that does not: `a <= b && b - a >= c`
  // in C (`cond`) and as the source writes it (`shown`), and the original
  // (`instead`).
  struct WrapBound {
    std::string cond;
    std::string shown;
    std::string instead;
  };
  std::vector<WrapBound> wraps;
  // HLP-FAST-BREAK-1: notes found while translating (an induction loop
  // whose step does nothing once a flag is set).
  std::vector<LineNote> notes;
  // Ärvda förvillkor (som SPARK:s Pre'Class): makronamn -> metod (usr) vars
  // gränssnittskontrakt gäller. Kärnan definierar makrot som kontraktets
  // __pre, eller som 1 om metoden saknar kontrakt.
  std::map<std::string, std::string> inherits;
  bool inheritsOnly = false;  // alla förvillkor är ärvda (självtestet behövs bara om något kontrakt finns)
  std::optional<FlowOracleHarness> oracle;  // nullopt: oracleWhy
  std::string oracleWhy;
};

// En varning som inte ändrar domen eller exitstatus (BRZ-7: en sats utan verkan).
struct Warning {
  std::string file;
  unsigned line = 0;
  unsigned column = 0;
  std::string message;
  auto operator<=>(const Warning&) const = default;
};

enum class LockHazard { none, thread, indirect };

// Det som samlas in per funktionsdefinition, oberoende av andra funktioner.
// Om funktionen är Stone avgörs först när alla översättningsenheter är lästa
// (se Classify.hpp), eftersom det beror på vad den anropar.
struct FunctionFacts {
  std::optional<Replacement> replacement{};
  std::string usr;   // Unified Symbol Resolution: samma nyckel i alla TU:er
  // STN-62, over units: the loan model's summary of the function as text,
  // for units that call it without its definition; and the USRs of the
  // functions without a definition here whose summary its check looked for.
  std::optional<std::string> loanSummary;
  std::set<std::string> loanSummariesWanted;
  // STN-94: definitionen efter preprocessorn (clangs ODRHash). Samma funktion
  // (en inline-funktion i en header) ska ha samma definition i varje TU.
  unsigned definitionHash = 0;
  std::string name;  // kvalificerat namn med templateargument, för utskrift
  // STN-228: a function another unit may call without seeing its body: it
  // has external linkage and its body runs from this definition (not inline,
  // constexpr, a lambda, a member of a local class, or an instance of a
  // template other than an explicit instantiation definition). Such a
  // function goes into the receipt (--receipt-out) with its type.
  bool exported = false;
  std::string signature;  // the function's type as clang prints it: "int (std::vector<int> &, const int &)"
  // STN-228: the linker names of an exported function (a constructor or a
  // destructor has several); the receipt keeps it only where the library
  // defines one of them.
  std::vector<std::string> symbols;
  // SLV-250: the function's linker names (a constructor or destructor has
  // several), to find its frame in the .su files of --stack-usage; only
  // filled when the run reads them, and empty for a template pattern.
  std::vector<std::string> linkNames;
  std::map<std::string, std::string> receiptTypes;
  std::string file;  // visningsläget, som clang skriver det (kan vara relativt)
  // The class the function is a member of, qualified, a class template
  // without its arguments ("ns::Stack"); empty for a free function and a
  // lambda. Only for the summary per class (--summary=units).
  std::string record;
  unsigned line = 0;
  unsigned column = 0;
  // `file` gjord absolut mot kompileringskommandots katalog: det --only
  // jämförs med (tomt = `file`). Utskriften använder `file`.
  std::string path;
  // Samma definition med andra visningslägen i andra TU:er (en header bakom
  // en villkorlig #line). Analyse väljer det som ligger inom --only.
  struct Site {
    std::string file;
    unsigned line = 0;
    unsigned column = 0;
    std::string path;
    bool operator==(const Site&) const = default;
  };
  std::vector<Site> otherSites;
  Reason local;                          // brott mot delmängden i själva funktionen
  // --reasons-out: every own reason (preprocessor, rules, loan model) in that
  // order; the first is `local` when `local` is set. Empty without the flag.
  std::vector<std::string> reasons;
  // --reasons-out: the rules ran after the preprocessor had already rejected
  // the function; these are the callees they saw (`callees` stays as before).
  std::map<std::string, Callee> laterCallees;
  // --loans=report: lånemodellens dom (Reason: tom = godkänd) och om
  // reglerna (LocalCheck) avvisade, var för sig. nullopt = inte rapporterat.
  // Stone-domen (`local`) innehåller alltid båda.
  std::optional<Reason> loans;
  // STN-89/STN-112: vad funktionen förutsätter vid ingången ("non-null 'p'"),
  // visas i domen för en Stone-funktion.
  // Transfer is allowed only at calls verified by the closed owner grammar.
  std::string ownershipContract{};
  // STN-244: the verdict uses local ownership (an owner, a transfer, or a
  // closed ownership region). A receipt gives it not-stone (STN-228).
  bool localOwnership = false;
  std::set<std::string> ownershipCalls{};
  // SLV-43: throws that the function's calls reach, at any depth, where
  // every such call is in a try block whose handler catches the class; by
  // (file, line) as the translation places them, with the name of the
  // function the throw is in (adapters/clang/CaughtThrows.hpp).
  std::map<std::pair<std::string, unsigned>, std::string> caughtThrows{};
  // SLV-43: the same for a modeled throw of a standard-library call
  // (std::vector::at, std::array::at, std::optional::value): by (file,
  // line, the start of the check's message), so that another check on
  // the same line stays an error.
  std::map<std::tuple<std::string, unsigned, std::string>, std::string> caughtModeledThrows{};
  // STN-244: the functions a local owner is lent to (usr -> name). None
  // may throw, at any depth: the owner would leak.
  std::map<std::string, std::string> lendCalls{};
  std::vector<std::string> requirements;
  bool rulesRejected = false;
  std::map<std::string, Callee> callees;  // usr -> anropad funktion, direkta anrop
  bool trusted = false;                  // märkt pork::trusted: kroppen analyseras inte
  bool isConsteval = false;              // SLV-62: körs aldrig vid körning, ingen Silver-dom
  // STN-185: a replacement of a replaceable global allocation
  // or deallocation function ([replacement.functions]), which std code calls.
  bool replacesAllocation = false;
  // STN-186: where a std::unique_ptr<T> gets its object. ownerTypes: the T of
  // every std::unique_ptr<T> the function can receive from outside (its
  // parameters and, for a method, the fields of its class, also nested).
  // rawOwners: T -> how this function fills a std::unique_ptr<T> with an object
  // the owner model does not follow (a raw pointer, a new-expression of another
  // type, a std::unique_ptr<D> whose D is not a polymorphic value).
  // ownerConversions: (D, B) for each std::unique_ptr<D> -> std::unique_ptr<B>.
  std::set<std::string> ownerTypes;
  std::map<std::string, std::string> rawOwners;
  std::set<std::pair<std::string, std::string>> ownerConversions;
  // STN-94: the declarations outside the function that it reaches (classes,
  // enums, typedefs, constants), by USR: their name and a hash of their
  // definition in this translation unit, compared across units.
  std::map<std::string, std::pair<std::string, unsigned>> declHashes;
  bool required = false;                 // märkt pork::stone: måste bli Stone
  // STN-270: the function's own allocation events in source order, and
  // whether it is marked PORK_NO_ALLOC (STN-272), on any declaration.
  std::vector<AllocEvent> allocEvents;
  bool noAlloc = false;
  std::string patternUsr;                // STN-45: the function template of a specialization
  bool declaresPost = false;             // Explicit PORK_POST in the contract prologue.
  bool declaresExit = false;             // PORK_THROWS_IF in the body (SLV-244, SLV-249)
  bool declaresDepends = false;          // PORK_DEPENDS någonstans i funktionen (BRZ-6)
  bool misplacedDepends = false;         // ett PORK_DEPENDS utanför kontraktsinledningen
  // Förekomsterna (StrayRequirement::occurrence) för kraven utanför
  // inledningen: rapporterar funktionen ett kravbrott släpps mallmönstrets fel
  // för samma förekomst.
  std::set<std::string> misplacedAt{};
  Assumptions assumedTypes;              // betrodda typer som används ("type std::optional")
  std::set<std::string> overrides;       // virtuella metoder som denna överskuggar (usr, transitivt)
  // STN-199: the std::function<Sig>::operator() (usr) of every conversion
  // to a std::function in this function: it is a target of their calls.
  std::set<std::string> callableFor;
  // STN-200: the std::function parameters (by value or const&) this
  // function keeps beyond its call (anything but calling, testing,
  // capturing by reference or handing on), where they are handed on
  // (param, callee usr, callee param), and the callbacks that capture by
  // reference it gives to others (callee usr, callee param).
  struct CallableFlow {
    unsigned param = 0;
    std::string callee;
    unsigned calleeParam = 0;
    bool operator==(const CallableFlow&) const = default;
  };
  struct BorrowedCallable {
    std::string callee;
    std::string calleeName;
    unsigned calleeParam = 0;
    bool operator==(const BorrowedCallable&) const = default;
  };
  std::set<unsigned> keptCallables;
  // STN-201: for a conversion to a std::function whose signature is that of
  // a comparator (usr of its operator()), what is wrong with the converted
  // callable as a comparator ("" when nothing).
  std::map<std::string, std::string> callableOrder;
  // STN-236: the T (canonical name) of each std::shared_ptr<T> the function
  // writes through, and of each shared owner it hands to another thread (a
  // task's argument, capture or parameter, a queue port's message). A T
  // that some function writes through shared ownership goes to no other
  // thread (Classify).
  std::set<std::string> sharedWrites;
  std::set<std::string> sharedSent;
  // STN-238: only calls made inside a guard inherit its lock. An
  // ordinary helper may also be entered while its caller holds a lock.
  std::string locks;
  std::set<std::string> heldCalls;
  bool requiresLock = false;
  LockHazard failureWhenHeld = LockHazard::none;
  std::vector<CallableFlow> callableFlows;
  std::vector<BorrowedCallable> borrowedCallables;
  // Metod: klassens form (STN-55). fieldReach = typer som fälten (även
  // basernas) kan innehålla, contextRefs = kontextreferenserna, hasPorts =
  // klassen har portreferenser (kan anropa tillbaka).
  std::set<std::string> fieldReach;
  std::vector<RefShape> contextRefs;
  bool hasPorts = false;
  bool constMethod = false;
  // STN-188: for a constructor, why it does more than bind its reference
  // parameters to reference fields ("" = it only binds them). For a function
  // with composition roots whose constructor is defined in another unit, the
  // usrs of those constructors (the whole program checks them).
  std::string rootBinding;
  // STN-188, STN-228: a constructor with a body here that only binds them
  // (rootBinding empty); its receipt says so, for a root in a program.
  bool rootBinds = false;
  std::set<std::string> rootConstructors;
  std::vector<DispatchCall> dispatchCalls;  // dispatchande anrop med referensargument
  // STN-109: kan funktionen själv skriva genom en dold referens (ett referens-
  // eller pekarfält, ett okänt mål)? Sant tills reglerna har godkänt kroppen.
  bool writesHidden = true;
  // Anrop i ett uttryck på objekt/argument med icke-const kontextreferens:
  // usr -> skälet, som gäller om den anropade (transitivt) skriver dolt.
  std::map<std::string, std::string> readOnlyCalls;
  // STN-17: T&-parametrar (and `T*` ones, the out-pointer form) (index, utan this) och om funktionen skriver
  // hela parametern på varje normal väg innan den läser den: "" = ja, annars
  // varför inte ("reads 'out' before writing it"). Saknas: inte en sådan parameter.
  std::map<unsigned, std::string> paramInit;
  // For a parameter of paramInit that the function may return without
  // writing all of ("may return without writing all of 'out'", and nothing
  // read before it is written): the parts (fields, "" the whole) it writes
  // on every normal return.
  std::map<unsigned, std::set<std::string>> paramWrites;
  // Anrop där en lokal utan initierare skickas som T&-argument: den anropades
  // usr, parameterns index och anroparens meddelande (inleds med "local
  // variable 'x' without initializer is passed to 'f', which"). Godkänt bara om
  // den anropade har paramInit[index] == "".
  struct OutCall {
    std::string usr;
    unsigned index = 0;
    std::string what;
    // outCalls: the parts of the local the caller needs from the call (a
    // struct or array with one out-argument call); nullopt: all of it.
    std::optional<std::set<std::string>> parts;
    bool operator==(const OutCall&) const = default;
  };
  std::vector<OutCall> outCalls;
  // Över enheter (STN-89): `std::unique_ptr<T>&`-parametrarna (index) som
  // funktionen enligt lånemodellen aldrig lämnar tomma.
  std::set<unsigned> keptOwners;
  // Anrop där lånemodellen antog att ett `std::unique_ptr<T>&`-argument till en
  // funktion i en annan enhet behålls (`what` inleder skälet). Godkänt bara om
  // den anropade har index i keptOwners.
  std::vector<OutCall> keptCalls;
  // the reference and pointer parameters (index) whose holdings the
  // function requires nothing of. unrequiredCalls: calls where the loan model
  // assumed that of a callee in another unit for an argument that may be
  // empty in part; accepted only if the callee has index in unrequiredParams.
  std::set<unsigned> unrequiredParams;
  std::vector<OutCall> unrequiredCalls;
  // STN-170: `const char*` parameters (index -> name) that the
  // function uses as C strings (written out, or handed on to such a
  // parameter): every caller must pass a C string whose source Stone knows.
  // The caller's side: cStringCalls are the arguments for a `const char*`
  // parameter of the program's own that are no known source (`what` begins
  // the reason; rejected only if the callee needs a C string there), and
  // cStringForwards the parameters of the caller handed on as such an
  // argument (the caller needs a C string there if the callee does).
  std::map<unsigned, std::string> cStringParams;
  std::vector<OutCall> cStringCalls;
  struct CStringForward {
    std::string usr;
    unsigned index = 0;  // the callee's parameter
    unsigned param = 0;  // the caller's parameter
    std::string name;
    bool operator==(const CStringForward&) const = default;
  };
  std::vector<CStringForward> cStringForwards;
  // STN-234: the functions this one gives to a function pointer parameter
  // whose targets are not known (`usr`; `what` begins the reason). Each shall
  // not throw, at any depth.
  std::vector<OutCall> noThrowCalls;
  // STN-115 across units. objectUses: for each parameter (index;
  // kThisObject = the object of a member function) what the function does
  // with the object it gets there, should that be an object under
  // construction or destruction: the virtual functions it calls on it
  // through dispatch (usr -> name, as named in the call), and the functions
  // with no body in its unit that it hands the object to (usr, index). A
  // non-empty `unknown` says what else it does with it that pork does not
  // follow ("hands it to the dispatching call 'Observer::notify'").
  // Only for a function without reasons.
  static constexpr unsigned kThisObject = ~0u;
  struct ObjectCall {
    std::string usr;
    unsigned index = 0;
    std::string name;
    bool operator==(const ObjectCall&) const = default;
  };
  struct ObjectUse {
    std::map<std::string, std::string> virtualCalls;
    std::vector<ObjectCall> handedTo;
    std::string unknown;
    bool operator==(const ObjectUse&) const = default;
  };
  std::map<unsigned, ObjectUse> objectUses;
  // The other side, for a constructor or destructor of a polymorphic class
  // C: the functions with no body in its unit that get the object
  // (cdtorCalls), and for every virtual function of C and its bases (usr)
  // the final overrider in C (usr, "" when it is pure virtual), which a
  // virtual call on the object reaches there ([class.cdtor]/4).
  std::vector<ObjectCall> cdtorCalls;
  std::map<std::string, std::string> finalOverriders;
  std::string contractFor;    // gränssnittskontrakt (PORK_INTERFACE_CONTRACT): metodens usr
  bool declContract = false;  // metod med egna PORK_PRE/PORK_POST i kroppen
  // --flow (Bronze steg 1): kroppen som flödesgraf. nullopt = inte begärd/betrodd.
  std::optional<FlowGraph> flow;
  // Silver: C-översättningen eller varför den inte gick. nullopt = inte översatt.
  std::optional<std::expected<CFunction, std::string>> c;
  // Only for the adaptive portfolio. Translation of the same AST and input
  // domain with additional working space, including every inlined callee.
  std::shared_ptr<const std::expected<CFunction, std::string>> retryC{};
  // Virtuella anrop på *this i konstruktorns eller destruktorns kropp,
  // som inte når härledda klassers overrides (C++ Core Guidelines C.82).
  std::vector<Warning> warnings;
  // STN-39: notes on Stone's verdict (a position that may be the end of
  // its range is dereferenced: left to Silver).
  std::vector<LineNote> notes{};
};

using FactsMap = std::map<std::string, FunctionFacts>;  // usr -> fakta

// BRZ-6: ett PORK_DEPENDS utanför varje funktionskropp (fältinitierare,
// initierare för en global, defaultargument). Det hör inte till någon
// funktion och håller aldrig.

struct StrayRequirement {
  std::string file;
  unsigned line = 0;
  unsigned column = 0;
  std::string where;  // "the initializer of field 'Cfg::b'"
  std::string problem = "is outside a function body";
  // Ett felplacerat krav i ett mallmönster ("must come before all other
  // statements"). Släpps bara om en analyserad instans rapporterar samma
  // plats (FunctionFacts::misplacedAt); en bortvald if constexpr-gren gör det
  // inte.
  bool inTemplate = false;
  // Förekomstens identitet: mallens usr (för ett mallmönster), den verkliga
  // filen och byteoffseten, inte visningsläget (#line kan ge två förekomster
  // samma fil, rad och kolumn).
  std::string occurrence{};
  std::string path{};  // `file` absolut, för --only (som FunctionFacts::path)
  auto operator<=>(const StrayRequirement&) const = default;
};

// Namn (utan templateargument) på funktioner som räknas som Stone utan analys
// när de saknar definition i de analyserade källorna. Motsvarar SPARK:s
// specifikationer vars kroppar inte är i SPARK: antaganden, inte bevis.
//
// `names` kan innehålla jokertecken: "std::optional::*" betror alla medlemmar.
// `types` är klasstemplates vars instanser är värdetyper när alla typargument
// är det ("std::optional").
struct Receipts;  // Receipt.hpp

struct TrustList {
  std::set<std::string> names;
  // STN-228: the receipts the run reads (--receipt): a function without a
  // definition that one of them names gets the verdict the receipt gives it,
  // before the trust lines (nullptr: none).
  const Receipts* receipts = nullptr;
  bool writingReceipt = false;
  std::set<std::string> types;
  // STN-152: `arguments f`: f är betrodd och skriver bara genom sina argument,
  // som en std-funktion (STN-109). Också i `names`.
  std::set<std::string> argumentsOnly;
  // STN-173: `view U S`: U -> S (std::basic_string_view eller std::span).
  std::map<std::string, std::string> views;
  // STN-4: `type X` ur användarens trust-filer (inte den inbyggda): en rad
  // som inte namnger någon bibliotekstyp i de analyserade källorna ger en varning.
  std::set<std::string> userTypes;
  // STN-180: `fields C`: methods of C that write fields it may assume do not
  // break what the users of C's bad fields rely on. `allFields`
  // (--assume-fields=all): every class, for measuring.
  std::set<std::string> fields;
  // STN-207: `queue C`: the interface C is a queue port.
  std::set<std::string> queues;
  // SLV-21: the C name of each contract a --contracts file defines, and the
  // file (not contracts/std.c, not a receipt's). A Silver proof that uses
  // one rests on a contract nobody proved: its verdict says so.
  std::map<std::string, std::string> contractFiles;
  bool allFields = false;
  bool assumesFields(const std::string& qualifiedName) const { return allFields || fields.contains(qualifiedName); }
  // Rader som inte går att tolka ("view U" utan S); loadTrustList ger fel.
  std::vector<std::string> problems;

  static bool matches(const std::set<std::string>& set, const std::string& qualifiedName) {
    if (set.contains(qualifiedName)) return true;
    for (const auto& n : set)
      if (n.ends_with("::*") && qualifiedName.starts_with(n.substr(0, n.size() - 1))) return true;
    return false;
  }
  bool trustsFunction(const std::string& qualifiedName) const { return matches(names, qualifiedName); }
  // STN-228, STN-257: a line `C::f` (or `ns::*`) trusts the field C::f that
  // a receipt's function relies on (`trusted field C::f`).
  bool trustsField(const std::string& qualifiedName) const { return matches(names, qualifiedName); }
  bool writesOnlyArguments(const std::string& qualifiedName) const { return matches(argumentsOnly, qualifiedName); }
};

// STN-169: threads are not supported. A call to, or a type from, the thread
// library that the trust file does not cover gets that reason, not a hint
// to trust it: trusting a thread, a future or an atomic would only claim
// what nothing checks (the sharing between threads, STN-79).
inline bool threadName(const std::string& qualifiedName) {
  for (const char* p : {"std::thread", "std::jthread", "std::future", "std::async", "std::shared_future",
                        "std::promise", "std::packaged_task", "std::latch", "std::barrier",
                        "std::counting_semaphore", "std::binary_semaphore"})
    if (qualifiedName == p || qualifiedName.starts_with(std::string(p) + "::")) return true;
  // std::atomic, std::atomic_ref, std::atomic_flag, the std::atomic_*
  // functions, and the library's own bases of them (std::__atomic_base).
  return qualifiedName.starts_with("std::atomic") || qualifiedName.starts_with("std::__atomic");
}
inline constexpr const char* threadsNotSupported = "threads are not supported (STN-169)";

struct GoldResult {
  enum class Status { notRun, proved, nonrestricting, unknown };
  Status status = Status::notRun;
  std::string detail{};
  bool operator==(const GoldResult&) const = default;
};

// Slutligt besked för en funktion.
// SLV-188: where a prover stopped without an answer, as data: the phase of
// the query (proof, reachability, self-test), the tool, the limit it
// stopped at, and the reason text the verdict got from it. The report
// reads it only while the verdict's reason still starts with that text: a
// later step that writes another reason leaves the stop behind, and the
// reason is then read as before.
struct ProverStop {
  std::string phase;
  std::string tool;
  bool limit = false;  // at a limit (time, budget, memory, conflicts), not a failure of the tool
  unsigned timeoutSeconds = 0, budgetSeconds = 0, memoryMB = 0, conflicts = 0;
  std::string reason;
  bool operator==(const ProverStop&) const = default;
};

struct Verdict {
  enum class Kind { silver, stone, trusted, notStone };

  Kind kind = Kind::stone;
  std::string reason;                 // notStone: varför; stone: varför inte silver ("" = ej prövad)
  Assumptions assumptions;  // stone/silver: betrodda funktioner den vilar på (transitivt)
  std::string provedFor{};  // nonempty only when evidence needed the restricted domain
  // SLV-249: a proved declared exit (PORK_THROWS_IF): the exception type
  // and the entry guard under which it may escape. Empty otherwise.
  std::string provedExitType{};
  std::string provedExitGuard{};
  // Selected root queries only. A match describes the generated program,
  // not a successful proof of the whole function.
  unsigned loopsSeen = 0, loopsMatched = 0;
  bool retriedUnrolled = false, safetyTimedOut = false;
  std::string unmatchedCallee{};
  std::string proverNote{};           // silver: hur beviset kom till, om inte som vanligt

  std::string modelInputs{};
  // SLV-145: every finding of the proof that gave the answer, as
  // "file:line: description" (the reason names the first and counts the rest).
  std::vector<std::string> findings{};
  // The same findings in parts, for --verdicts-out: the file as the prover
  // names it, the text without the tip, and the tip.
  struct FindingPart {
    std::string file{};
    unsigned line = 0;
    std::string text{};
    std::string advice{};
    bool operator==(const FindingPart&) const = default;
  };
  std::vector<FindingPart> findingParts{};
  std::vector<ReachPoint> deadCode{};  // SLV-70: död kod som inte kan ge ett körtidsfel (varning)
  std::vector<LineNote> notes{};       // hints about the code (note:), HLP-FAST-BREAK-1
  std::vector<std::string> flow{};  // --flow: härlett flöde för en Stone-funktion (ingen dom)
  std::vector<std::string> flowOracle{};  // --flow-oracle: beroendeoraklets utfall
  // Bronze (spec/3_bronze.txt): nullopt = inga flödeskrav, "" = kraven håller,
  // annars varför inte (då är funktionen inte silver).
  std::optional<std::string> bronze{};
  // Bevisad fri från körtidsfel men inte silver för att ett flödeskrav inte
  // håller (BRZ-4). Oraklet prövar flödet ändå.
  bool runtimeProved = false;
  // SLV-89: inte silver för att bevisaren inte svarade inom en gräns (tid,
  // minne, konflikter): inget fynd. Räknas i rapportens sista rad.
  bool limitHit = false;
  std::optional<ProverStop> stop{};
  // silver whose proof covers inputs of at most this many elements
  // (--vector-bound): the report says `silver (up to N elements)`. 0: the
  // proof covers every input the types allow.
  unsigned sizeBound = 0;
  // SLV-252: for silver from the function's own proof, an upper bound on the
  // rounds that proof unrolled with unwinding assertions (so on the depth of
  // any recursion in it); 0 when no such proof gave the verdict.
  unsigned proofRounds = 0;
  // SLV-253: with --stack-usage, the frames' directory (for every verdict
  // in scope), and for a Silver verdict either its bound or why it has none.
  std::string stackFrom{};
  std::optional<std::uint64_t> stackBound{};
  std::string stackUnknown{};
  // SLV-257: the places in the body that start a thread, with their bounds.
  std::vector<ThreadStack> threads{};
  // SLV-258 to SLV-261 (--heap): the heap bound of a Silver verdict, in
  // requested bytes, or why it is unknown. heapShown when the line is
  // there (a verdict of Silver or above).
  bool heapShown = false;
  std::optional<std::uint64_t> heapBound{};
  std::string heapUnknown{};
  // N when the bound rests on --vector-bound (a heap query whose model
  // bounds a size to N elements); a 0 from STN-270 does not.
  unsigned heapUpTo = 0;
  // DIA-8 (--silver-via-equivalent): Silver for every length through the
  // round comparison with this reference (its name), where the function's
  // own proof was bounded: `silver (via PORK_EQUIVALENT(ref))`.
  std::string silverVia{};
  std::string silverViaUsr{};
  // SLV-150: not silver without a proof of its own (no answer, model limit,
  // not supported): the checks of its code that are not done, as
  // `index (line 4)`, or `unknown` when there is no program to list them from.
  std::vector<std::string> unchecked{};
  // Bounds the proof checks itself (`loop at line 9: 64 iterations`, a loop
  // with a constant count from the code, SLV-81): not in `assumptions`,
  // listed only by --verdicts-out.
  std::set<std::string> derived{};
  // Silver: the usr of each called function without a definition in the
  // proof, by the name "no contract for" gives it ("" when the name is that
  // of several, overloads), so that a receipt can say why it has none.
  std::map<std::string, std::string> contractUsrs{};

  // STN-270: answered for a verdict of Stone or above; `allocation` is the
  // first allocation, nullopt when the function and its callees allocate
  // nothing.
  bool allocationAnswered = false;
  std::optional<AllocSite> allocation{};
  // STN-272: the trusted functions whose PORK_NO_ALLOC the answer believes
  // ("no allocation in f"), when it is "".
  std::set<std::string> allocationAssumed{};

  GoldResult gold{};
  enum class Uniqueness { notRun, unsupported, unique, multiple, unknown };
  Uniqueness uniqueness = Uniqueness::notRun;
  std::string uniquenessWitness{};
  // GLD-8: whether the guard of a proved declared exit excludes an allowed
  // input (only asked with --gold).
  enum class ExitGuard { notAsked, excludes, always, never, unknown };
  ExitGuard exitGuard = ExitGuard::notAsked;
  std::optional<DiamondResult> diamond{};

  static Verdict stone() { return {}; }
  static Verdict trust() { return {Kind::trusted, {}, {}}; }
  static Verdict notStone(std::string why) { return {Kind::notStone, std::move(why), {}}; }

  // Stone eller bättre.
  bool isStone() const { return kind == Kind::stone || kind == Kind::silver; }

  bool operator==(const Verdict&) const = default;
};

}  // namespace pork
