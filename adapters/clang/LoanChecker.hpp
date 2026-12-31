// The loan model's checker of one function: the class LoanChecker of
// LoanCheck. Its member functions are defined in the LoanChecker*.cpp files,
// one file per group (the comments in the class name the file).
#pragma once

#include "LoanCheck.hpp"
#include "LoanLiveness.hpp"
#include "LoanModel.hpp"
#include "CompositionRoot.hpp"
#include "MainArgs.hpp"
#include "OwnException.hpp"
#include "StdOutput.hpp"
#include "PortArray.hpp"
#include "StringLiteralArg.hpp"
#include "TemplateArgs.hpp"
#include "Assert.hpp"
#include "StdIterator.hpp"
#include "ArrayPositions.hpp"

#include "EnumSwitch.hpp"
#include "TryPaths.hpp"
#include "Memset.hpp"
#include "HintAttributes.hpp"
#include "LocalCheck.hpp"
#include "Lookup.hpp"
#include "OwningField.hpp"
#include "PlainAggregate.hpp"

#include <clang/AST/ASTContext.h>
#include <clang/AST/Attr.h>
#include <clang/AST/DeclCXX.h>
#include <clang/AST/DeclTemplate.h>
#include <clang/AST/Expr.h>
#include <clang/AST/ExprCXX.h>
#include <clang/AST/ParentMapContext.h>
#include <clang/AST/StmtCXX.h>
#include <clang/Analysis/Analyses/LiveVariables.h>
#include <clang/Lex/Lexer.h>
#include <clang/Analysis/Analyses/PostOrderCFGView.h>
#include <clang/Analysis/AnalysisDeclContext.h>
#include <clang/Analysis/CFG.h>
#include <clang/Basic/SourceManager.h>

#include <map>
#include <set>
#include <tuple>
#include <string>
#include <vector>

namespace pork {

using namespace clang;
using namespace loancheck;

// Across units: a run mode where a `std::unique_ptr<T>&` argument to an own function without a
// definition in the TU is assumed kept (not emptied). Each such assumption becomes a condition
// that the core checks against the callee's summary (keptOwnerParams).
struct KeptMode {
  bool all = false;                                         // all assumptions allowed
  std::set<std::pair<const Expr*, unsigned>, SrcLess> allowed;       // otherwise only these
  std::map<std::pair<const Expr*, unsigned>, KeptOwnerCall, SrcLess> used;  // the ones that were made
};

struct LoanContext::Impl {
  const LoanSummaries& lib;
  std::map<const FunctionDecl*, std::optional<Summary>, SrcLess> summaries;  // nullopt: in progress
  std::map<const FunctionDecl*, Reason, SrcLess> verdicts;
  // STN-39: per function, (line, column) of each dereference of a position
  // a std algorithm returned over pointers that may be the end of its
  // range: Silver's question, which the report says in a note. Not part of
  // the summary (nothing a caller needs).
  std::map<const FunctionDecl*, std::set<std::pair<unsigned, unsigned>>, SrcLess> endsLeftToSilver{};
  // openedIn: whether the class has fields or bases. field_empty() goes through all the
  // class's declarations up to the first field (nlohmann::basic_json has hundreds of members
  // before the fields), and the question is asked for every call.
  std::map<const CXXRecordDecl*, bool, SrcLess> hasParts{};
  // A function that calls itself: its summary is found as a fixpoint, and
  // while it is, only its own body sees the candidate (`iterating`); the
  // bodies being checked, innermost last (`running`).
  std::set<const FunctionDecl*, SrcLess> iterating{};
  std::vector<const FunctionDecl*> running{};
  // STN-62, over units: summaries from other units by USR (setImports), the
  // ones read so far, the unit's fields by USR, and what was looked for.
  const std::map<std::string, std::string>* imports = nullptr;
  std::map<const FunctionDecl*, std::optional<Summary>, SrcLess> importedSummaries{};
  std::optional<std::map<std::string, const FieldDecl*>> fieldsByUsr{};
  // by the function whose body asked (a lambda's: the function it is in)
  std::map<const FunctionDecl*, std::set<std::string>, SrcLess> wanted{};
  bool localOwners = false;
  std::string dump{};  // --dump-loan-summary (LoanSummaryDump.hpp)
  std::map<const FunctionDecl*, OwnershipFacts> owners{};
  const OwnershipFacts& ownership(const FunctionDecl& fd) {
    static const OwnershipFacts empty;
    if (!localOwners) return empty;
    // A summary request may reach the declaration before the definition.
    // Always inspect the definition and share one entry across redeclarations.
    const auto* definition = fd.getDefinition();
    if (!definition) return empty;
    return owners.try_emplace(fd.getCanonicalDecl(), *definition).first->second;
  }
  const Summary* imported(const FunctionDecl& fd);
  // STN-258: the summary a trusted function declares (PORK_EFFECT), in
  // the form of an imported one; nullptr without a valid mark.
  std::map<const FunctionDecl*, std::optional<Summary>, SrcLess> declaredSummaries{};
  const Summary* declared(const FunctionDecl& fd);
  const Summary* summary(const FunctionDecl& fd);
  Reason runOnce(const FunctionDecl& fd, Summary& summary);
  Reason run(const FunctionDecl& fd);
  Reason runBody(const FunctionDecl& fd, Summary& summary, KeptMode* kept, int* lenient = nullptr);
  Reason lambdasOf(const FunctionDecl& fd);
};

namespace loancheck {

// STN-236: includes shared owners nested in fields and container elements.
bool mayHoldShared(QualType t);

// A class of the program whose copies and moves are the compiler's all the
// way down (LoanCheckerExpressions.cpp), or a std class.
bool implicitCopies(const CXXRecordDecl* rd, int depth = 0);

// --- The check --------------------------------------------------------------

// The loans per local variable, and emptiness (STN-89): places (std::unique_ptr, a local pointer
// from get()) that may be empty, where a place also covers everything under it, and places that
// are surely not empty (checked or assigned). `outsideEmpty`: what is reached through reference
// fields may be empty.
struct State : std::map<const VarDecl*, std::set<int>, SrcLess> {
  // Loans stored outside the function (in a parameter, *this): they live after the function,
  // so they count as used until the end. Loan -> target.
  std::map<int, Place> heldOutside;
  // STN-244 has one allocation site. Its iteration-local identity is the
  // place owner[*]. Keep both alternatives at a control-flow join.
  bool ownerLive = false;
  const Stmt* ownerReleased = nullptr;
  void joinOwner(const State& from) {
    ownerLive |= from.ownerLive;
    if (!ownerReleased) ownerReleased = from.ownerReleased;
  }
  std::set<Place> empty;
  std::set<Place> full;
  // Places that the function itself may have emptied (a move, reset, an assignment, a call,
  // the constructor's unconstructed fields), as opposed to a check (`if (p)`) that only says
  // the place was already empty. Only grows. The summary's exitEmpty includes only these.
  std::set<Place> emptied;
  bool outsideEmpty = false;
  // STN-54: a call that reaches a port may empty everything outside the function (the
  // parameters' targets, *this) until it is checked again.
  bool externalEmpty = false;
  // STN-112: vectors, spans and views that are surely not empty (after a check, or a span from
  // a non-empty object). Only for data(): a change of the place forgets it
  // (LoanChecker::forgetChanged).
  std::set<Place> nonEmpty;
  // vector, deque and list whose last element is known non-empty (a
  // push_back or emplace_back of a non-empty owner, nothing changed since):
  // `c.back()` is that element. Forgotten like nonEmpty.
  std::set<Place> backFull;
  // STN-160: local std::vector, std::deque and std::list of observing
  // pointers whose elements are all known non-null: declared empty, and
  // since then only push_back or emplace_back of a non-null pointer. Any
  // other change forgets it, as for nonEmpty and backFull.
  std::set<Place> elementsFull;
  // STN-191: local iterators that are end() of a std::array<T, N> with
  // N > 0 (assigned so, nothing else done to them since): `--it` gives the
  // last element.
  std::set<Place> atEnd;
  // STN-227: local std::vector whose size is known exactly, with a lower
  // bound for its capacity: declared empty, since then only reserve(n) with
  // a constant n and push_back or emplace_back. A push_back with size below
  // the bound does not reallocate. Forgotten like nonEmpty; a join keeps
  // only what both paths know alike.
  std::map<Place, std::pair<unsigned long long, unsigned long long>> sizeCap;
  // STN-89, [variant.get]: local or parameter std::variant places known to
  // hold alternative I (a test holds_alternative<T>, index() == I or
  // get_if<T>(&v) != nullptr, or emplace<T> or an assignment of exactly T),
  // nothing changed since: get_if for that alternative gives no null
  // pointer. Forgotten like nonEmpty.
  std::set<std::pair<Place, unsigned>> holds;
  // STN-39: local pointers set to a position a std algorithm returned that
  // may be the end of its range (endPositions_), not tested against an end
  // since. Only for the report's note; a join keeps what any path has.
  std::set<Place> mayBeEnd;
  bool operator==(const State&) const = default;
};

class LoanChecker {
 public:
  LoanChecker(const FunctionDecl& fd, std::map<const Stmt*, std::set<const VarDecl*>> live,
              LoanContext::Impl& ctx, Summary& record, KeptMode* kept = nullptr, int* lenient = nullptr)
      : ownership_(ctx.ownership(fd)), fd_(fd), sm_(fd.getASTContext().getSourceManager()), live_(std::move(live)), ctx_(ctx), record_(record),
        kept_(kept), lenient_(lenient) {}

  // In LoanCheckerState.cpp: the state and the loans, liveness per field, outer objects that may be the same, the
  // function's summary.
  Reason run(const CFG& cfg, AnalysisDeclContext& ac);

  // What is known of a called function: one answer for every rule that
  // asks. `call` is the call when there is one: a call by qualified name
  // (`b.Base::f(v)`) runs that function, not an override, so a virtual
  // function then has its own summary.
  enum class CalleeSource {
    analysed,    // its definition is in this unit; summary when the model accepts it
    imported,    // defined in another unit (STN-62); summary from there, if any
    declared,    // trusted, with a declared effect (STN-258)
    library,     // std and the library rules (LoanSummaries)
    dispatched,  // a virtual call: any override may run
    none,        // no summary: a template, or no body
  };
  struct CalleeKnowledge {
    CalleeSource source = CalleeSource::none;
    const Summary* summary = nullptr;
    bool trusted = false;  // pork::trusted
  };
 private:
  // STN-238: guard declarations and the ends of their protected regions.
  std::map<const VarDecl*, const Stmt*> guards_;
  std::set<const Stmt*> selfLock_;
  std::string waitNote_;  // STN-266: the condition variable of the wait being applied
  bool conditionWait(const Expr* call, const State& s);
  bool selfLockPart(const Stmt* st);
  // STN-239: the types of what an object of type t holds in its loan fields
  // (the targets of its pointers, references and std::reference_wrapper,
  // also in its elements and owned parts); nullopt when it may hold
  // anything else (an iterator, a view, a closure, a type not followed).
  std::optional<std::set<const Type*>> heldTypes(QualType t);
  bool heldTypes(QualType t, std::set<const Type*>& out, std::set<const Type*>& seen);
  std::optional<std::set<const Type*>> rootTypes(const Root& r);
  static void mergeAtEnd(State& s, const State& o);
  static void join(State& s, const State& old);
  int issue(Place p, bool exclusive, const std::vector<const FieldDecl*>& slot = {});
  std::set<int> bind(const std::vector<PlaceRef>& refs);
  State parameters();
  void ownershipStep(const Stmt* st, State& s);
  void fail(const Stmt* at, std::string why);
  void unsupported(const Expr* e, const char* what);
  static std::string declName(const NamedDecl& d);
  std::string name(const VarDecl* v) const;
  static std::string fieldName(const FieldDecl& f);
  std::string text(const Place& p) const;
  void fieldLiveness(const CFG& cfg);
  bool deadSlot(const VarDecl* v, int id, const Stmt* at, const State& s,
                const std::set<const VarDecl*, SrcLess>& live) const;
  std::set<const VarDecl*, SrcLess> liveAt(const Stmt* at, const State& s) const;
  std::set<const VarDecl*, SrcLess> liveAtEndOf(const CFGBlock& b, const State& s);
  bool assignedBeforeUse(const Stmt* move, const Place& moved, const VarDecl* holder, const State& s) const;
  void selfLoanOrder(const VarDecl& vd, const Stmt* at, const State& s);
  void unwinding(const Stmt* at, const State& s);
  static std::vector<Place> extendedTemporaries(const VarDecl& v);
  static const MaterializeTemporaryExpr* extendedBy(const VarDecl& v);
  bool destroyedByUserCode(const VarDecl& v) const;
  bool userDestruction(QualType t, std::set<const Type*>& seen) const;
  QualType rootType(const Root& r) const;

  static bool external(const Root& r) { return r.kind == Root::referent || r.kind == Root::self; }
  static bool memberTarget(const Root& r);
  const VarDecl* capturedVar(const Root& r) const;
  static bool distinctCaptures(const VarDecl& a, const VarDecl& b);
  bool mayAlias(const Root& a, const Root& b, bool ownBody = true);
  static bool contextReferent(const Root& r);
  bool pointerFieldReferent(const Root& r);
  bool makesHolder(const CXXRecordDecl* c);
  std::map<const CXXRecordDecl*, bool> holderMade_;
  bool closureParamCapture(const Root& r) const;
  bool ownParameterOrSelf(const Root& r) const;
  bool mayOverlap(const Place& a, const Place& b, bool ownBody = true);
  bool pointerFieldsDistinct() const;
  static bool owned(const Place& p);
  bool mayInvalidate(const Place& changed, const Place& loan);
  // STN-236: the place as part of the object behind a std::shared_ptr<T>
  // (root Root::shared, the path from that object), when the place may lie
  // there; a place whose types are not followed is all of an unknown T.
  std::optional<Place> sharedForm(const Place& p) const;
  QualType placeRootType(const Root& r) const;
  // Two places that may be one object because both lie behind shared owners.
  bool sharedOverlap(const Place& a, const Place& b) const;
  bool sameOrShared(const Place& a, const Place& b) const { return overlap(a, b) || sharedOverlap(a, b); }
  void changeOutside(const Stmt* at, const State& s, const std::string& callee);
  std::optional<int> slotOf(const Root& r) const;
  bool throughPointerField(const Path& path) const;
  void recordWrite(const Place& p, unsigned char keeps);
  std::optional<Summary::Ret> summaryRef(const PlaceRef& r) const;
  std::optional<int> holderSlot(const Root& r) const;
  void recordReturns(const std::vector<PlaceRef>& refs);
  void recordStores(const std::vector<PlaceRef>& target, const std::vector<PlaceRef>& refs);
  static bool belowElement(const Place& p, const Place& loan);
  bool holdsAddress(const VarDecl* v);
  void change(const Place& p, const Stmt* at, const State& s, bool keepsPointees = false,
              bool keepsAddresses = false);
  void changeKeeping(const Place& p, const Stmt* at, const State& s, unsigned char keeps);
  void change(const std::vector<PlaceRef>& refs, const Stmt* at, const State& s);
  static bool fixedArray(QualType t);
  static bool splitsByFields(const CXXRecordDecl* rd);
  static bool holdsFixedArray(QualType t, unsigned depth = 0);
  QualType arrayElement(QualType t) const;
  void changedParts(const Place& p, QualType t, std::vector<Place>& out, unsigned depth = 0) const;
  void changeParts(const Place& p, QualType t, const Stmt* at, const State& s);

  // In LoanCheckerExpressions.cpp: expressions, operands, the results of calls.
  static const Expr* strip(const Expr* e);
  std::vector<PlaceRef> places(const Expr* e, const State& s);
  std::vector<PlaceRef> held(const std::set<int>& ids, bool exclusive) const;
  std::vector<PlaceRef> heldBy(const Expr* e, const State& s, bool throughWrite = false);
  const VarDecl* localHolder(const Place& p) const;
  static bool slotMayHold(const std::vector<const FieldDecl*>& slot, const std::vector<const FieldDecl*>& path);
  static bool loanField(const FieldDecl* f);
  bool localPlace(const Place& p) const;
  Root holderRoot(const Place& p) const;
  std::vector<PlaceRef> heldIn(const std::vector<PlaceRef>& objects, QualType t, const Expr* e, const State& s,
                               bool throughWrite = false);
  std::vector<PlaceRef> referenceMembers(QualType t, const PlaceRef* writeThrough, bool& other);
  bool ownExceptionWithoutLoans(const Expr* op);
  static bool stdExceptionFromMessage(const Expr* op);
  std::vector<PlaceRef> values(const Expr* e, const State& s);
  std::vector<PlaceRef> slottedList(const InitListExpr* l, const State& s);
  void collectInit(const Expr* i, std::vector<PlaceRef>& out, const State& s);

  // --- Calls -----------------------------------------------------------------
  struct Operand {
    const Expr* e;
    QualType param;  // null: the object, or variadic
    bool object = false;
  };
  bool selfSwapDefined(const FunctionDecl* fd, const Stmt* call, const Expr* a, const Expr* b) const;
  bool selfIterSwapDefined(const FunctionDecl* fd, const Stmt* call) const;
  static bool selfAssignDefined(const FunctionDecl* fd);
  bool distinctElements(const Expr* a, const Expr* b) const;
  QualType paramType(const FunctionDecl* fd, unsigned i);
  std::vector<Operand> operands(const CallExpr* c, const FunctionDecl* fd);
  static bool localStreamCall(const Expr* e);
  static const Expr* streamOperand(const CallExpr* c);
  std::vector<PlaceRef> operandPlaces(const Operand& o, const State& s);
  bool byReference(const Operand& o) const;
  static QualType operandType(const Operand& o);

  bool operandLoanBearing(const Operand& o) { return types_.loanBearing(operandType(o)); }
  bool internalStorage(QualType t);
  static bool viewLike(QualType t);
  static bool ownsStorage(QualType t);
  std::vector<Place> openedIn(const Place& p, QualType t, bool nested);
  bool hasParts(const CXXRecordDecl* rd);
  static bool ownerOperand(const Operand& o);
  bool lambdaWritesCaptures(const CXXRecordDecl& rd);
  CalleeKnowledge calleeKnowledge(const FunctionDecl* fd, const Expr* call = nullptr);
  std::vector<const Summary*> destructorSummaries(QualType t);
  const Summary* ownSummary(const FunctionDecl* fd, const Expr* call = nullptr) {
    return calleeKnowledge(fd, call).summary;
  }
  static const Operand* operandFor(const std::vector<Operand>& ops, unsigned slot);
  bool pointerLike(const Operand& o) const;
  std::vector<PlaceRef> heldByOperand(const Operand& o, const State& s);
  std::vector<PlaceRef> mapSlot(const std::vector<Operand>& ops, unsigned slot, const Path& path, const State& s,
                                bool* viaHeld = nullptr);
  std::vector<PlaceRef> mapRet(const std::vector<Operand>& ops, const Summary::Ret& r, const State& s);
  std::vector<PlaceRef> callResult(const CallExpr* c, const State& s);
  // STN-192: a local std::future that holds loans of its task.
  std::vector<std::vector<PlaceRef>> taskParameters(const std::vector<const Expr*>& args, const State& s);
  std::vector<PlaceRef> asyncLoans(const std::vector<const Expr*>& args, const State& s);
  // STN-237: the objects behind the shared owners a task gets (in its
  // arguments and captures), each the whole shared T (STN-236): to write
  // when the task's function may write it, to read otherwise.
  std::vector<PlaceRef> sharedTaskLoans(const std::vector<const Expr*>& args);
  static void sharedTypesIn(QualType t, std::set<const Type*>& out, std::set<const Type*>& seen);
  void futureWrites(const Expr& d, const State& s);
  std::set<const VarDecl*> refFutures_;  // STN-208: futures whose task got a std::ref
  std::set<const VarDecl*> lambdaFutures_;  // STN-209: futures whose task captures by reference
  static const CallExpr* asyncInit(const Expr* init);
  static bool futureLocal(const VarDecl* vd);
  void futureInit(const VarDecl* vd, const std::vector<const Expr*>& args, const Stmt* at, State& s,
                  bool add = false);
  static bool threadVector(const VarDecl* vd);
  static bool futureVector(const VarDecl* vd);
  const VarDecl* joinLoopVector(const CXXForRangeStmt& rf) const;
  static const CXXConstructExpr* jthreadInit(const VarDecl* vd);
  void futureUse(const DeclRefExpr& d, State& s);
  void taskStarts(const std::vector<const Expr*>& args, const VarDecl* holder, const Stmt* at, const State& s);
  std::optional<std::pair<Place, Place>> overlappingTaskArguments(const std::vector<const Expr*>& args, const State& s);
  void asyncWaitedHere(const CallExpr& c, const Stmt* at, State& s);
  std::set<const Expr*> copiedIntoBuilt(const FunctionDecl* fd, QualType t, const std::vector<const Expr*>& args);
  // A std maker whose result moves or copies the argument into a new object
  // (make_unique<T>(T{...}), make_optional(x), make_tuple(x)).
  bool movedIntoMade(const FunctionDecl* fd, const Expr* arg, unsigned nargs) const;
  bool movedIntoMadeType(const FunctionDecl* fd, QualType argType, unsigned nargs) const;
  // v = t or v.emplace<T>(t) on a std::variant, t of exactly one
  // alternative's type, copied (implicitCopies) into it.
  static bool variantTakesCopy(const CXXMethodDecl* md, QualType target, QualType arg);
  std::set<const Expr*> copiedIntoMadeObject(const CallExpr* c, const FunctionDecl* fd);
  std::vector<PlaceRef> callResultUncached(const CallExpr* c, const State& s);
  std::vector<PlaceRef> constructResult(const CXXConstructExpr* c, const State& s);
  std::vector<PlaceRef> heldByEveryArgument(const CXXConstructExpr* c, const State& s);
  const VarDecl* consumedVariable(const Expr* call, const std::vector<Operand>& ops);

  // In LoanCheckerCalls.cpp: known objects and positions, the effects of calls, what calls and lambdas store.
  static std::optional<std::vector<const FieldDecl*>> knownContainer(const Place& p);

  // The known path to an object (a container that the call is made on).
  static std::optional<std::vector<const FieldDecl*>> knownObject(const Place& p) { return known(p, false); }
  static std::optional<std::vector<const FieldDecl*>> known(const Place& p, bool elements);
  static bool sameBinding(const Place& a, const Place& b);
  static bool mustBeSameObject(const Place& a, const Place& b);
  bool manyObjects(const Root& r);
  static bool mustPointInto(const Place& loan, const Place& object);
  static bool rangeForBounds(const Expr* a, const Expr* b);
  static bool endPointer(const BinaryOperator* b);
  static bool endPointerExpr(const Expr* e);
  std::optional<std::pair<std::string, std::string>> differentObjects(const std::vector<PlaceRef>& a,
                                                                       const std::vector<PlaceRef>& b);
  bool freeStdFunction(const FunctionDecl* fd) const;
  static bool stringCopy(const FunctionDecl& fd);
  static bool inInterval(const LoanRule& rule, std::size_t a, std::size_t b, std::size_t firstArg);
  static bool bothInput(const LoanRule& rule, std::size_t a, std::size_t b, std::size_t firstArg);
  bool samePosition(const LoanRule& rule, std::size_t a, std::size_t b, std::size_t firstArg,
                    const std::vector<Operand>& ops) const;
  bool stdPositionBundle(QualType t) const;
  bool rangePosition(const LoanRule& rule, std::size_t a, std::size_t b, std::size_t firstArg,
                     const std::vector<Operand>& ops) const;
  static const Expr* beginOperand(const Expr* e);
  bool offsetPosition(const LoanRule& rule, std::size_t a, std::size_t b, std::size_t firstArg,
                      const std::vector<Operand>& ops) const;
  bool offsetOf(const Expr* e, const Expr* base, bool plus) const;
  bool sameExpression(const Expr* a, const Expr* b) const;
  const Expr* iteratorValue(const Expr* e) const;
  bool onlyStdCalls(const Stmt* s) const;
  bool isOwnerMethod(const CXXMethodDecl& md) const;
  static bool ownIterator(const CXXRecordDecl& owner, QualType param);
  std::map<const VarDecl*, int, SrcLess> vectorSwapLoans(const FunctionDecl* fd,
                                                       const std::vector<Operand>& ops, const State& s);
  // What callEffects knows about one call, shared by its parts.
  // The operands that can reach the same object: reference operands (what they
  // denote) and loan-carrying operands (what they point to).
  struct Reach {
    std::vector<PlaceRef> places;
    bool written;
    bool loanSet;  // a loan-carrying value (iterator, span, lambda)
    std::size_t operand;
    bool invalidates = true;  // the write invalidates owned storage (not `insert`)
    bool direct = false;      // what the operand denotes (not what it holds)
  };
  struct CallSite {
    CallSite(const Expr* callExpr, const FunctionDecl* callee, const std::vector<Operand>& operands,
             const LoanRule& loanRule, const CXXMethodDecl* method, const Summary* summary)
        : call(callExpr), fd(callee), ops(operands), rule(loanRule), effect(loanRule.effect), md(method),
          own(summary), ownChanges(operands.size()), ownKeeps(operands.size()), ownDirect(operands.size(), 0),
          ownThrough(operands.size(), 0), firstArg(!operands.empty() && operands.front().object ? 1 : 0),
          readOnlyLoans(operands.size(), 0) {}
    const Expr* call;
    const FunctionDecl* fd;
    const std::vector<Operand>& ops;
    const LoanRule& rule;
    const Effect effect;
    const CXXMethodDecl* md;
    // Own function with a summary: exactly what it changes, per operand.
    const Summary* own;
    std::vector<std::vector<PlaceRef>> ownChanges;
    std::vector<std::vector<unsigned char>> ownKeeps;  // parallel to ownChanges
    std::vector<char> ownDirect, ownThrough;
    // What a loan-carrying class operand holds, when the call may write
    // through it (G3 inside one argument).
    std::vector<std::pair<std::size_t, std::vector<PlaceRef>>> heldLoans;
    // The argument's number (without the object), for `position`/`range`.
    std::size_t firstArg;
    // STN-168, nodeArguments: an argument that is only read while the new
    // node is built (a const T&, or a view whose loans only read).
    std::vector<char> readOnlyLoans;
    std::vector<Reach> refs;
    std::vector<PlaceRef> through;  // written through loans that the operands hold
    std::vector<std::vector<PlaceRef>> compared;  // operands of a comparison
    bool port = false;
    // The summary is all the call does (see callEffects).
    bool wholeEffect = false;
    QualType copiedValue;
  };
  // fail(at, why), and true: a part of callEffects that stops the call.
  bool stopAt(const Stmt* at, std::string why);
  void callEffects(const Expr* call, const FunctionDecl* fd, const std::vector<Operand>& ops, State& s);
  void identityCallEffects(const Expr* call, State& s);
  bool movesOwnLoan(const Expr* call, const FunctionDecl* fd, const std::vector<Operand>& ops, State& s);
  void ownSummaryWrites(CallSite& c, State& s);
  void operandReaches(CallSite& c, State& s);
  bool entrySeparated(const Root& a, const Root& b, const State& s) const;
  bool spanInputChecks(CallSite& c, State& s);
  bool ownIteratorChecks(CallSite& c, State& s);
  bool iteratorComparisonChecks(CallSite& c, State&);
  bool rangeChecks(CallSite& c, State&);
  bool writtenOperandChecks(CallSite& c, State& s);
  bool aliasChecks(CallSite& c, State& s);
  bool heldLoanChecks(CallSite& c, State&);
  void emptiedByCall(CallSite& c, State& s);
  bool applyOwnSummary(CallSite& c, State& s);
  void applyLibraryEffects(CallSite& c, State& s);
  std::map<const Expr*, QualType, SrcLess> pairParts(const std::vector<Operand>& ops, const LoanRule& rule,
                                                     const CXXMethodDecl* md) const;
  std::set<const Expr*> copiedIntoElement(const std::vector<Operand>& ops, const CXXMethodDecl* md);
  void storedByCall(const std::vector<Operand>& ops, const CXXMethodDecl* md, bool exchanges, const Expr* call,
                    State& s, const std::map<const Expr*, QualType, SrcLess>& parts = {});
  void storeIn(const std::vector<PlaceRef>& where, const std::vector<PlaceRef>& incoming, const Expr* call,
               State& s, const std::vector<bool>& own = {});
  void storedThroughView(const std::vector<Operand>& ops, std::size_t k, const Expr* call, State& s);
  bool callableOnly(const Operand& other, QualType element);
  QualType copiedElementType(const FunctionDecl* fd, const std::vector<Operand>& ops);
  static QualType absolutePlaceType(const Place& m);
  std::vector<PlaceRef> contextAtCaller(const Place& m, bool exclusive, const CXXRecordDecl& cls,
                                        const std::vector<Operand>& ops, const State& s);
  std::vector<PlaceRef> atCaller(const Place& m, bool exclusive, const FunctionDecl* fd,
                                 const std::vector<Operand>& ops, const Expr* call, const State& s);
  std::vector<Place> atCaller(const Place& m, const FunctionDecl* fd, const std::vector<Operand>& ops,
                              const Expr* call, const State& s);
  static const LambdaExpr* lambdaOf(const Expr* e);
  void storedByLambda(const CXXMethodDecl& op, const std::vector<Operand>& ops, const Expr* call, State& s);

  // In LoanCheckerEmptiness.cpp: statements and elements, emptiness.
  void assignOrigin(const VarDecl* vd, const Expr* init, const Stmt* at, State& s);
  void rebinding(const VarDecl* vd, State& s);
  void escape(const std::vector<PlaceRef>& refs, const Stmt* at, const char* how);
  bool keptAssumption(const Expr* call, const FunctionDecl* fd, const Operand& o, std::size_t index,
                      const std::vector<PlaceRef>& places);
  bool nothingRequiredAssumption(const Expr* call, const FunctionDecl* fd, const Operand& o, std::size_t index,
                                 const Place& m);
  bool nothingRequiredOf(const Expr* call, const FunctionDecl* fd, const Operand& o, std::size_t index,
                         const std::string& what, bool pointer);
  static bool isUniquePtr(QualType t);
  static bool isValuelessOwner(QualType t);
  bool containsUnique(QualType t);
  static bool stdOnly(QualType t);
  static bool emptyStdClass(QualType t);
  static QualType elementFor(const CXXConstructExpr* c, unsigned i);
  static bool scalarCopiedInto(QualType arg, QualType built);
  static bool memberwiseRunsNoUserCode(QualType t, std::set<const CXXRecordDecl*, SrcLess>& seen);
  bool elementsRunNoUserCode(QualType t) const;
  static QualType iteratorReferent(QualType t);
  QualType writableReferent(QualType t);
  static QualType valueType(QualType t);
  bool copiesElement(QualType container, QualType arg) const;
  static QualType elementType(QualType t);

  Place selfPlace() const { return {rootOf(&fd_, Root::self), {}}; }
  const FieldDecl* captureField(const VarDecl& vd) const;

  // What a loan-carrying value (pointer, iterator, view, lambda) reaches may contain a
  // unique_ptr: the pointer's target, operator* of an iterator, the element type of a view,
  // what a lambda captures.
  std::set<const CXXRecordDecl*, SrcLess> reachSeen_;
  static const FieldDecl* singleTextView(const CXXRecordDecl* rd);
  bool reachesUnique(QualType t);
  static const Expr* creation(const Expr* e);

  static Place tempPlace(const Expr* e) { return {rootOf(creation(e), Root::temporary), {}}; }
  static Place norm(Place p);
  std::vector<Place> trackedPlaces(const Expr* e, const State& s);

  // e covers p: everything under e (and e itself).
  static bool covers(const Place& e, const Place& p) { return overlap(e, p) && e.path.size() <= p.path.size(); }
  bool strong(const Place& p);
  // STN-172: a pointer parameter the function never changes (no `p = `,
  // `++p`, `&p`): what it points to is one object, as for a reference.
  bool fixedPointerParameter(const Decl* d);
  void listObserving(const Place& at, const Expr* init, State& s);
  std::map<const Decl*, bool> fixedPointers_;
  // A pointer member of a local that std::minmax_element or
  // std::ranges::minmax_element initialised and that is only read
  // (minmaxElementPosition).
  bool minmaxElementPosition(const Expr* e);
  std::map<const Decl*, bool> minmaxPositions_;
  // STN-172: a parameter whose object holds exactly one pointer, an
  // observing field: the place of the field and the root of what it points
  // to. That is one object at a time, as long as the field is not changed.
  struct OneSlot {
    Place slot;
    Root held;
  };
  const std::optional<OneSlot>& oneSlot(const Decl* d);
  std::map<const Decl*, std::optional<OneSlot>> oneSlots_;
  void forgetHeld(const Place& changed, State& s);
  void forgetHeld(State& s);
  static bool outsideRoot(const Place& p);
  static bool constantStatic(const Root& r);
  bool maybeEmpty(const Place& p, const State& s) const;
  bool anyEmpty(const Place& p, const State& s) const;
  void setEmpty(const Place& p, State& s);
  static void testedEmpty(const Place& p, State& s);
  void setFull(const Place& p, State& s);
  void clearUnder(const Place& p, State& s);
  std::optional<int> emptySlot(const Root& r) const;
  static Path relPath(const Place& p);
  void recordRequire(const Place& p, bool all);
  void recordExit(const State& x, bool exceptional = false);
  void requireFull(const std::vector<Place>& ps, const Stmt* at, const State& s);
  std::vector<Path> trackedFields(QualType t, unsigned depth = 0);
  std::optional<std::vector<Path>> constructorEmptyParts(QualType t, const FunctionDecl* via = nullptr);
  std::vector<Place> emptyParts(const Place& base, QualType t, unsigned depth = 0);

  struct Subobject {
    const FieldDecl* field;
  };
  static std::vector<Subobject> subobjectsOf(const CXXRecordDecl& rd);
  void copyStates(const Place& dst, const Place& src, QualType t, State& s);
  void initFrom(const Place& dst, const Expr* e, State& s);
  bool valueMaybeEmpty(const Expr* e, const State& s);
  std::optional<Place> releaseKey(const Expr* e);
  static bool nonEmptyStdArray(const CXXRecordDecl& rd);
  static bool fixedSize(const CXXRecordDecl& rd);
  static bool emptyArrayPosition(const Expr* e);
  const Expr* emptyDataObject(const Expr* e) const;
  // A step of a pointer by an integer: `p + n`, `n + p`, `p - n`, and the
  // same as a call, std::next(p, n) and std::prev(p, n) (also the
  // std::ranges objects). offset null is a step of 1; back a step
  // towards the start.
  struct PointerStep {
    const Expr* pointer;
    const Expr* offset;
    bool back;
  };
  static std::optional<PointerStep> pointerStep(const Expr* e);
  std::optional<std::int64_t> backwards(const PointerStep& step) const;
  bool lastOfNonEmpty(const PointerStep& step, const State& s);
  const Expr* pointerEndObject(const Expr* e) const;
  static bool endOfNonEmptyArray(const Expr* e);
  static const VarDecl* decremented(const Stmt* st);
  std::optional<bool> stepBackFromEnd(const PointerStep& step) const;
  void constructEmptiness(const CXXConstructExpr* c, State& s);
  void listEmptiness(const InitListExpr* il, State& s);
  void resultEmptiness(const CallExpr* c, const LoanRule& rule, const Summary* own, State& s);
  std::vector<Place> targetsFor(const Expr* call, const std::vector<Operand>& ops, unsigned slot, const Path& path,
                                const State& s);
  void ownRequirements(const Expr* call, const FunctionDecl* fd, const std::vector<Operand>& ops, const Summary& own,
                       const State& s);
  void ownExit(const Expr* call, const FunctionDecl* fd, const std::vector<Operand>& ops, const Summary& own, State& s);
  bool userCodeIn(QualType t, unsigned depth = 0);
  bool copiedImplicitly(QualType t, unsigned depth = 0);
  bool madeImplicitly(const CallExpr* call, QualType argument);
  void unknownRequirements(const Expr* call, const FunctionDecl* fd, const LoanRule& rule,
                           const std::vector<Operand>& ops, const State& s);

  // A pointer value (STN-89, STN-112): not null, a pointer parameter assumed not null at entry
  // (a requirement if the function relies on it), or maybe null. Unknown pointer values
  // (std::get_if, a call that returns a pointer) may be null.
  enum class Null { no, assumed, maybe };

  // STN-141: p's null state before exchange(p, v), per call.
  struct OldNull {
    Null null = Null::maybe;
    std::vector<Place> assumed;
  };
  std::map<const CallExpr*, OldNull, SrcLess> exchangedOld_;
  Null pointerNull(const Expr* e, const State& s, std::vector<Place>* assumed = nullptr);
  std::optional<Null> rangePositionNull(const FunctionDecl* callee, const CallExpr* call, unsigned skip,
                                        const State& s, std::vector<Place>* assumed);
  bool rangeFormPosition(const FunctionDecl& callee) const;
  static bool choosesElement(const FunctionDecl& callee);

  bool pointerMaybeNull(const Expr* e, const State& s) { return pointerNull(e, s) == Null::maybe; }
  static bool ownedPolymorphic(const Expr* e);
  std::string pointerText(const Expr* arg);
  void requireNonNull(const Expr* arg, const Expr* call, const std::string& callee, const State& s);
  const FieldDecl* observingField(const FieldDecl* f);
  bool observingElement(const Expr* e);
  static bool holdsObservingArray(QualType t);
  static bool holdsObservingArray(QualType t, std::map<const RecordDecl*, bool>& done);
  static bool observingArrayPlace(const Place& p);
  bool entryOrNonNull(const Place& m, const State& s);
  void copyObservingArrays(const Place& dst, const Place* src, QualType t, State& s);
  std::vector<std::pair<Place, bool>> observingArrayCopy(const Place& dst, const Place* src, QualType t, const State& s);
  void setObservingArrays(const std::vector<std::pair<Place, bool>>& states, State& s);
  bool declaredEmptyOfPointers(const VarDecl& v) const;
  const VarDecl* localVectorOf(const Expr* object) const;
  std::optional<std::pair<Place, std::pair<unsigned long long, unsigned long long>>> sizeCapAfter(const Stmt* st, const State& s) const;
  bool appendsWithinCapacity(const Expr* call, const State& s) const;
  bool declaredNonNullList(const VarDecl& v, const State& s);
  static const InitListExpr* listWrittenInPlace(const Expr* a);
  std::vector<Place> appendsNonNull(const Stmt* st, State& s);
  std::vector<Place> clearsPointers(const Stmt* st);
  static QualType ownerOptionalValue(QualType opt);
  const Expr* ownerIntoOptional(QualType opt, const Expr* e) const;
  bool elementKnownNonNull(const Place& p, const State& s) const;
  // std::get_if(&v) for an alternative v is known to hold (State::holds).
  bool heldGetIf(const CallExpr* call, const State& s);
  // The variant places a statement gives a known alternative (emplace<T>,
  // an assignment of exactly T).
  std::vector<std::pair<Place, unsigned>> alternativeAfter(const Stmt* st, const State& s);
  const FieldDecl* observingMember(const Expr* e);
  bool neverNullField(const FieldDecl& f);
  void observingPaths(QualType t, std::vector<const FieldDecl*>& path, std::vector<std::vector<const FieldDecl*>>& out,
                      int depth = 0);
  const VarDecl* localPointer(const Expr* e) const;
  std::vector<const VarDecl*> assignedPointers(const Expr* e) const;
  void assignObserving(const Expr* field, const Expr* value, State& s);
  void assignPointer(const VarDecl* v, const Expr* value, State& s);
  const Expr* steppedIterator(const Stmt* st) const;
  std::string mayBeNull(const Expr* x) const;
  void stepPointer(const Expr* e, const Stmt* at, const State& s);
  void derefPointer(const Expr* e, const Stmt* at, const State& s);
  // STN-39: the calls whose result rangePositionNull gave as not null
  // though it may be the end of the range.
  std::set<const CallExpr*> endPositions_;
  void noteEndLeftToSilver(const Expr* x, const Stmt* at, const State& s);

  // In LoanCheckerData.cpp: data() on a vector, span or view.
  bool viewData(const CXXMemberCallExpr* mc) const;
  bool viewType(QualType t) const;
  bool readsOwnSize(const MemberExpr& m) const;
  static bool fixedNonEmpty(QualType t);
  bool knownNonEmpty(const Expr* obj, const State& s);
  static bool nonEmptyList(const Expr* e);

  // `c.empty()`, `c.size() == 0`, `c.size() != 0`, `c.size() > 0` (and conversely, `0 <
  // c.size()`) for a c of a type with data() above.
  struct EmptinessTest {
    const Expr* e;
    bool positive;  // true condition = not empty
  };
  std::optional<EmptinessTest> emptinessTest(const Expr* c) const;

  // After a statement: what changed may be empty (change() sees every write that the loan
  // model sees). Conservatively also: a call that may change an object (a non-const argument
  // or object, except where std.txt says it only reads) forgets it too. A span or view built
  // from a non-empty object is non-empty (the loan keeps the object unchanged while it is
  // used, G2).
  std::vector<Place> changed_;
  std::vector<Place> pushedBack_;
  static bool backContainer(const CXXRecordDecl* rd);
  static bool appendsAtBack(const Expr* call, const FunctionDecl* fd);
  bool backKnownFull(const Expr* e, const State& s);
  void afterStmt(const Stmt* st, State& s);

  // Villkor: `p`, `!p`, `p != nullptr`, `p.get() == nullptr`, `b` (pekare).
  struct NullTest {
    const Expr* e;
    bool positive;  // true condition = not empty
    const Expr* end = nullptr;  // `e == c.end()`: the end it is compared with
  };
  std::optional<NullTest> nullTest(const Expr* c) const;
  std::vector<Place> testedPlaces(const Expr* e, const State& s);
  bool tracksEngagement(QualType t);
  void refineWith(State& e, const Expr* c, bool truth);
  bool selfMoveEdge(const CFGBlock& pred, const CFGBlock& b);
  std::optional<unsigned> assertKey(SourceLocation loc) const;
  std::optional<unsigned> assertKey(const CFGBlock& b) const;
  bool touchesAssert(const CFGBlock& b, unsigned key) const;

  struct AssertEntry {
    std::set<Place> full;
    std::set<Place> empty;
    std::set<Place> nonEmpty;
    std::set<Place> mayBeEnd;
  };
  std::map<unsigned, AssertEntry> assertEntry_;
  void leaveAssert(State& e, unsigned key) const;
  void refine(State& e, const CFGBlock& pred, const CFGBlock& b);
  void stmt(const Stmt* st, State& s);
  void stmtDecl(const DeclStmt* ds, const Stmt* st, State& s);
  void stmtAssign(const BinaryOperator* b, const Stmt* st, State& s);
  void stmtCall(const CallExpr* c, const Stmt* st, State& s);
  void stmtConstruct(const CXXConstructExpr* c, State& s);
  void stmtReturn(const ReturnStmt* r, const Stmt* st, State& s);
  void stmtThrow(const CXXThrowExpr* te, const Stmt* st, State& s);
  static bool withoutLoanEffect(const Stmt* st);
  std::string temporaryText(const Place& p) const;
  void growLocal(const VarDecl* vd, const std::vector<PlaceRef>& refs, const Stmt* at, State& s, bool replace);
  bool storeInLocal(const std::vector<PlaceRef>& target, const std::vector<PlaceRef>& refs, const Stmt* at,
                    State& s, bool whole = false, QualType assigned = {});
  bool soleLoanPath(QualType t, const Place& p, QualType assigned);
  const CXXRecordDecl* rootClass(const Root& r) const;
  static bool mayContainScalar(const CXXRecordDecl& rd, QualType t, int depth = 0);
  bool heldScalars(const Root& r, const Root& target) const;
  bool holderOfViews(const Root& changed, const Root& loan) const;
  bool viewsOnly(const CXXRecordDecl& rd, int depth = 0) const;
  bool selfReference(const std::vector<PlaceRef>& target, const PlaceRef& r, const Stmt* at, bool initializing);
  void storeOutside(const std::vector<PlaceRef>& target, const std::vector<PlaceRef>& refs, const Stmt* at,
                    State& s, bool initializing = false);
  void initializer(const CXXCtorInitializer& init, State& s);
  void exchangeResult(const CallExpr* c, State& s);
  void owningInit(const FieldDecl& f, const Expr* init, State& s);
  void block(const CFGBlock& b, State& s);
  const CXXDestructorDecl* userDestructor(QualType t, std::set<const CXXRecordDecl*>& seen) const;
  void destructorEffects(const VarDecl& vd, State& s);
  void temporariesEnd(const Stmt* st, State& s);
  void destroy(const Expr* object, State& s);
  bool writesThroughHeld(QualType t, std::set<const CXXRecordDecl*>& seen) const;
  void lifetimeEnds(const VarDecl& vd, const Stmt* trigger, const std::set<const VarDecl*, SrcLess>& live, const Stmt* last,
                    const State& s);
  std::string scopeEndUse(const VarDecl* v, const Stmt* trigger, const char* sep) const;
  std::vector<SourceLocation> readsOf(const VarDecl* v) const;
  SourceLocation readAfter(const VarDecl* v, SourceLocation after) const;
  std::string changeUse(const VarDecl* v, const Stmt* at) const;
  void failChange(const Stmt* at, const std::string& why, const VarDecl* v);
  unsigned lineOf(SourceLocation l) const;
  void leaveTry(const CFGBlock& d, State& s);
  void exceptionEdge(const Stmt* st, const State& s);
  void toHandler(const CFGBlock& d, const State& s);
  bool inArgvCopy(const Stmt* st);
  std::optional<std::set<const Stmt*>> argvParts_;
  bool isArgvCopy(const VarDecl* vd) const;
  std::set<const Stmt*, SrcLess> memsetParts_;

  // STN-17: &x in memset over all of x (memsetWhole)
  const OwnershipFacts& ownership_;
  const FunctionDecl& fd_;
  const SourceManager& sm_;
  TryPaths tries_;
  const CFG* cfg_ = nullptr;  // STN-96: followed forward from a move (assignedBeforeUse)

                              // STN-175
  std::map<const CFGBlock*, State, SrcLess> thrown_;

     // STN-175: the state into the try block d
  bool thrownChanged_ = false;
  std::map<const Stmt*, std::set<const VarDecl*>> live_;
  AnalysisDeclContext* ac_ = nullptr;
  std::unique_ptr<LiveVariables> blockLive_;  // liveAtEndOf, computed when first needed
  bool blockLiveDone_ = false;

  // fieldLiveness.
  std::set<const VarDecl*, SrcLess> fieldVars_;
  std::map<const Stmt*, std::set<std::pair<const VarDecl*, const FieldDecl*>, SrcLess>, SrcLess> fieldLiveAfter_;
  LoanContext::Impl& ctx_;
  Summary& record_;
  KeptMode* kept_ = nullptr;

  // across units, only in a rerun
  // a move from a place of unknown state into a local makes the local
  // "may be empty" instead of requiring the place non-empty at entry;
  // counts how often that was done (nullptr: off, the requirement is made).
  int* lenient_ = nullptr;
  const VarDecl* consumed_ = nullptr;

  // during a `consumes` call
  mutable Types types_;

  // memory (mutable: used in const methods)
  std::vector<Loan> loans_;
  unsigned callDepth_ = 0;

  // callResult
  std::map<std::pair<const CallExpr*, const State*>, std::vector<PlaceRef>> callMemo_;

  // lookups only
  std::set<std::pair<const CallExpr*, const State*>> callsInProgress_;

  // lookups only
  std::set<const MaterializeTemporaryExpr*, SrcLess> tmpsInProgress_;

  // heldIn
  std::map<std::tuple<Place, bool, std::vector<const FieldDecl*>>, int> loanIds_;
  bool checking_ = false;
  // The callee while its object is written by a call that reaches a
  // polymorphic object: changeKeeping words a loan that ends as the call's.
  std::string portCall_;

  // A lambda that captures by reference or captures this may change an object when it is
  // called, without the call naming the object. Then emptiness for data() is not followed in
  // the function at all.
  bool trackViews_ = true;
  std::set<const Expr*> loopConditions_;

  // STN-191
  Reason error_;
  std::map<const CXXRecordDecl*, bool, SrcLess> uniqueMemo_;
};

}  // namespace loancheck

}  // namespace pork
