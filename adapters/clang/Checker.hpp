// Stone's rules for statements and expressions: the class Checker of
// LocalCheck. Its member functions are defined in the Checker*.cpp files, one
// file per group of rules (the comments in the class name the file).
#pragma once

#include "LocalCheck.hpp"
#include "CompositionRoot.hpp"
#include "MainArgs.hpp"

#include "Assert.hpp"
#include "Comparators.hpp"
#include "OwnException.hpp"
#include "Dispatch.hpp"
#include "StdIterator.hpp"
#include "ArrayPositions.hpp"
#include "HintAttributes.hpp"
#include "EnumSwitch.hpp"
#include "TryPaths.hpp"
#include "Memset.hpp"
#include "TemplateArgs.hpp"
#include "LoanCheck.hpp"
#include "Lookup.hpp"
#include "Move.hpp"
#include "OwningField.hpp"
#include "PlainAggregate.hpp"
#include "ViewType.hpp"

#include "Span.hpp"
#include "StdOutput.hpp"
#include "PortArray.hpp"
#include "StringLiteralArg.hpp"
#include "LockedStatic.hpp"
#include "VectorBool.hpp"

#include "Assumptions.hpp"
#include "Initialization.hpp"
#include "OwnerOrigins.hpp"
#include "TypeRules.hpp"
#include "VectorTypes.hpp"
#include "Intrinsics.hpp"
#include "VlaPointer.hpp"
#include "Crtp.hpp"
#include "LibraryOrigin.hpp"

#include <clang/AST/Attr.h>
#include <clang/AST/CXXInheritance.h>
#include <clang/AST/FormatString.h>
#include <clang/AST/ParentMap.h>
#include <clang/AST/ParentMapContext.h>
#include <clang/Analysis/Analyses/LiveVariables.h>
#include <clang/Analysis/Analyses/PostOrderCFGView.h>
#include <clang/Analysis/Analyses/UninitializedValues.h>
#include <clang/Analysis/AnalysisDeclContext.h>
#include <clang/Analysis/CFG.h>
#include <clang/AST/DeclCXX.h>
#include <clang/AST/DeclTemplate.h>
#include <clang/AST/StmtCXX.h>
#include <clang/AST/Expr.h>
#include <clang/AST/ExprCXX.h>
#include <clang/AST/Stmt.h>
#include <clang/Basic/SourceManager.h>
#include <clang/UnifiedSymbolResolution/USRGeneration.h>
#include <llvm/ADT/SmallString.h>
#include <llvm/Support/raw_ostream.h>

#include <expected>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <utility>
#include <vector>

namespace pork::localcheck {

using namespace clang;

// From LocalCheck.cpp.
bool isUniquePtrType(QualType t);
bool isValuelessOwnerType(QualType t);
bool isSharedOwnerType(QualType t);
const Expr* sharedOwnerObject(const Expr* e);
std::string niebloidName(const FunctionDecl& fd);
bool conditionHint(const FunctionDecl& f);
std::string assumptionGroup(const FunctionDecl& fd);
bool returnsThis(const FunctionDecl& fd);
bool returnsMemberRef(const FunctionDecl& fd);
bool returnsMemberRefChecked(const FunctionDecl& fd);
std::optional<unsigned> returnsParamRefChecked(const FunctionDecl& fd);
std::vector<unsigned> returnsParamsRefChecked(const FunctionDecl& fd);
bool returnsConstRefIntoThis(const FunctionDecl& fd);
bool returnsConstRefOfProgram(const FunctionDecl& fd);
bool returnsThisChecked(const FunctionDecl& fd);
const Expr* stripNoOp(const Expr* e);
const CallExpr* asyncWaitedOn(const Expr* call);
bool isTemporary(const Expr* e);
bool isTemporaryThroughThis(const Expr* e);

// STN-191: appended to the reason when a pointer into an array is rejected.
inline constexpr const char* kArrayFormsHint =
    " (into an array, Stone permits *(a + k) with a constant k < N, one range of the array given to a std "
    "function, and loops with proven bounds on reads and steps. For c.data() on a vector, string or span, "
    "only the range [c.data(), c.data() + c.size()) and forward unit-step loops over it are allowed: STN-191)";

// STN-67: egen kod som en funktion i en systemheader kan köra. Följer de
// instansierade kropparna (och implicita specialmedlemmar) tills den når
// funktioner som användaren skrivit; de är anrop som Stone kräver.
class UserCodeScan {
 public:
  enum class Lambdas { Skip, ReportCalls };
  explicit UserCodeScan(Lambdas lambdas = Lambdas::Skip) : lambdas_(lambdas) {}

  // Like seen_, this covers all library bodies visited by this scan.
  bool hasIndirectCall() const { return indirect_; }

  std::vector<const FunctionDecl*> from(const FunctionDecl& f) {
    out_.clear();
    exprs_.clear();
    implicitCtors_.clear();
    function(f);
    return out_;
  }

  // Implicita standardkonstruktorer i användarens klasser som koden kör
  // efter senaste from() (STN-122).
  const std::vector<const CXXConstructorDecl*>& implicitCtors() const { return implicitCtors_; }

  // Uttryck i användarkod som den granskade koden utvärderar efter senaste
  // from(): standardargument till användarens funktioner och initierare av
  // fält i användarens klasser (`std::vector<Agg> v(3)` med
  // `struct Agg { unsigned v = current_setting; }`). De står i användarkod men
  // utvärderas här, där inget annat granskar dem (STN-30).
  const std::vector<const Expr*>& exprs() const { return exprs_; }

 private:
  void function(const FunctionDecl& f) {
    if (!seen_.insert(f.getCanonicalDecl()).second) return;
    const auto* md = dyn_cast<CXXMethodDecl>(&f);
    // Lambdans operator() granskas där den skrivs (STN-40); closure-typens
    // destruktor och kopiering följs (fångsterna).
    bool system = pork::library::systemDeclaration(f);
    if (!system && md != nullptr && md->getParent()->isLambda() && !isa<CXXDestructorDecl, CXXConstructorDecl>(md)) {
      // Lock regions need the lock state at invocation, including calls
      // made inside library templates, rather than at closure creation.
      if (lambdas_ == Lambdas::ReportCalls && md->getOverloadedOperator() == OO_Call) out_.push_back(md);
      return;
    }
    if (!system && (md == nullptr || md->isUserProvided())) {
      out_.push_back(&f);
      return;
    }
    const FunctionDecl* def = f.getDefinition();
    if (const auto* ctor = dyn_cast<CXXConstructorDecl>(&f); ctor != nullptr && !system && ctor->isDefaultConstructor())
      implicitCtors_.push_back(ctor);
    if (const auto* ctor = dyn_cast<CXXConstructorDecl>(def != nullptr ? def : &f))
      for (const CXXCtorInitializer* init : ctor->inits()) walk(init->getInit());
    if (const auto* dtor = dyn_cast<CXXDestructorDecl>(&f)) members(*dtor->getParent());
    if (def != nullptr) walk(def->getBody());
  }

  // Fält och baser förstörs efter destruktorns kropp.
  void members(const CXXRecordDecl& rd) {
    if (!rd.hasDefinition()) return;
    for (const Subobject& o : subobjects(rd)) destroy(o.type());
  }

  void destroy(QualType t) {
    if (t.isNull() || t->isReferenceType()) return;
    t = ctx(t);
    if (const CXXRecordDecl* rd = t->getAsCXXRecordDecl(); rd != nullptr && rd->hasDefinition())
      if (const CXXDestructorDecl* d = rd->getDefinition()->getDestructor()) function(*d);
  }

  static QualType ctx(QualType t) {
    t = t.getCanonicalType();
    while (const auto* a = dyn_cast<ArrayType>(t.getTypePtr())) t = a->getElementType().getCanonicalType();
    return t;
  }

  void walk(const Stmt* s) {
    if (s == nullptr) return;
    if (const auto* c = dyn_cast<CallExpr>(s)) {
      if (const FunctionDecl* f = c->getDirectCallee()) function(*f);
      // Scalar pseudo-destruction has no callee and runs no callback.
      else if (!isa<CXXPseudoDestructorExpr>(c->getCallee()->IgnoreParenImpCasts())) indirect_ = true;
    } else if (const auto* c = dyn_cast<CXXConstructExpr>(s)) {
      function(*c->getConstructor());
    } else if (const auto* c = dyn_cast<CXXInheritedCtorInitExpr>(s)) {
      // En ärvd konstruktor (`using Base::Base;`) anropar basens: std::optional
      // kopierar sitt värde så (_Optional_payload ärver _Optional_payload_base).
      function(*c->getConstructor());
    } else if (const auto* d = dyn_cast<CXXDeleteExpr>(s)) {
      destroy(d->getDestroyedType());
    } else if (const auto* b = dyn_cast<CXXBindTemporaryExpr>(s)) {
      if (const CXXDestructorDecl* d = b->getTemporary()->getDestructor()) function(*d);
    } else if (const auto* d = dyn_cast<CXXDefaultArgExpr>(s)) {
      if (pork::library::projectDeclaration(*d->getParam())) exprs_.push_back(d->getExpr());
      walk(d->getExpr());
    } else if (const auto* d = dyn_cast<CXXDefaultInitExpr>(s)) {
      if (pork::library::projectDeclaration(*d->getField())) exprs_.push_back(d->getExpr());
      walk(d->getExpr());
    } else if (const auto* l = dyn_cast<LambdaExpr>(s)) {
      // STN-67: a library visitor can dispatch through a function table.
      // Its generic body still has dependent calls. Follow each concrete
      // operator() here, even if the table hides the call site.
      const auto* op = l->getCallOperator();
      if (const auto* ft = op->getDescribedFunctionTemplate(); ft && pork::library::systemDeclaration(*op)) {
        for (const Expr* init : l->capture_inits()) walk(init);
        for (const FunctionDecl* instance : ft->specializations()) function(*instance);
        return;
      }
      walk(l->getBody());
    } else if (const auto* ds = dyn_cast<DeclStmt>(s)) {
      for (const Decl* d : ds->decls())
        if (const auto* vd = dyn_cast<VarDecl>(d); vd != nullptr && vd->hasLocalStorage()) destroy(vd->getType());
    }
    for (const Stmt* c : s->children()) walk(c);
  }

  Lambdas lambdas_;
  bool indirect_ = false;
  std::set<const FunctionDecl*> seen_;
  std::vector<const FunctionDecl*> out_;
  std::vector<const Expr*> exprs_;
  std::vector<const CXXConstructorDecl*> implicitCtors_;
};

// ---------------------------------------------------------------------------
// Vägar (variabel/fält) för aliasing-kontroll
// ---------------------------------------------------------------------------

// a, a.b.c, this->x (eller bara x i en metod), *this. Två vägar överlappar
// om de har samma rot och den ena är ett prefix av den andra.
//
// En lokal referens bunden till en väg löses upp till den vägen. En referens
// bunden till ett element (`Vec2& p = t.players[i]`) blir en *öppen* väg till
// behållaren (`t.players`): någon okänd del av den. Fältåtkomst på en öppen
// väg förfinar den inte. Vägarna används för G4 (vad som skrivs, `written_`),
// std::move (STN-57) och dolda referenser (hiddenAlias); lån och alias mellan
// argument avgör lånemodellen (LoanCheck).
struct Path {
  const Decl* root = nullptr;  // nullptr = this
  std::vector<const FieldDecl*> fields;
  std::string text;            // som i källan: "b.pos", "p"
  bool open = false;

  bool overlaps(const Path& o) const {
    if (root != o.root) return false;
    for (std::size_t i = 0; i < std::min(fields.size(), o.fields.size()); ++i)
      if (fields[i] != o.fields[i]) return false;
    return true;
  }
};

// ---------------------------------------------------------------------------
// Satser och uttryck
// ---------------------------------------------------------------------------

class Checker {
 public:
  Checker(TypeRules& types, std::map<std::string, Callee>& callees, const OwnershipFacts* ownership = nullptr)
      : ownership_(ownership), types_(types), callees_(callees) {}

  // --reasons-out: statements and steps after the first obstacle are checked
  // too, and their reasons go to `out`. The first reason is still the one
  // returned, so the verdict does not change.
  void collectAll(std::vector<std::string>* out) { collect_ = out; }

  // In CheckerStatements.cpp: statements, try and throw, constant tables, views, range for, paths and writes,
  // returned references.
  // STN-171: locals without initializer assigned by a read that succeeded
  // before every use (inputAssignedLocals).
  void allowInputAssigned(std::set<const VarDecl*> vars) { inputAssigned_ = std::move(vars); }
  void allowUnassigned(const FunctionDecl& fd, std::set<const VarDecl*> maybe,
                       std::set<const UnaryOperator*> early, std::set<const DeclRefExpr*> assigned);

  // Funktionen returnerar `const T&` (se checkFunction och refReturnSource).
  void allowRefReturn() { refReturn_ = true; }
  // STN-206: the call operator whose body this checker checks.
  void setLambdaOperator(const CXXMethodDecl& op) { lambdaOperator_ = &op; }
  // STN-57, STN-190: the body that decides whether root is used after a
  // move or get(): the function's, or for a local of the lambda being
  // checked, the lambda's. nullptr: none (a capture, in a lambda).
  const FunctionDecl* moveBody(const VarDecl* root) const;

  // Funktionen returnerar `const T*` (se checkFunction och pointerReturnSource).
  void allowPointerReturn() { pointerReturn_ = true; }
  // STN-10, STN-11: the result is `T&` or `T*` (not const), a writable loan.
  void allowMutableReturn() { mutableReturn_ = true; }

  // STN-170: en egen inserterare returnerar sin ström (`return out << x;`).
  void allowStreamReturn(const ParmVarDecl* stream) { streamReturn_ = stream; }
  void allowThisReturn() { thisReturn_ = true; }
  // STN-238: guard initializers are checked by the region walk.
  void allowSelfLock(const VarDecl* v) { selfLocks_.insert(v); }
  void allowMemberRef() { memberRef_ = true; }
  // STN-267: `const C&` parameters that the function only reads around C's
  // bad fields with (LocalCheck checked every use).
  void allowAroundParameter(const clang::ParmVarDecl* p) { aroundParams_.insert(p); }

  // STN-187: the one declaration in main that copies the command line.
  void allowArgvCopy(const VarDecl* v) { argvCopy_ = v; }
  // STN-187: the reads argv[k] after a guard on argc (argvReadsOf).
  void allowArgvReads(std::set<const ArraySubscriptExpr*> reads) { argvReads_ = std::move(reads); }
  // e (through conversions) is one of them; records the assumption `input argv`.
  bool argvRead(const Expr* e);

  // STN-191: the decays and steps of positions in an owned array that stay
  // inside it (ArrayPositions.hpp).
  void allowArrayPositions(ArrayPositions p) { positions_ = std::move(p); }
  bool localPointerFromArray(const Expr* e) const;
  bool rootName(const Expr* e) const;
  void allowRoots(std::set<const VarDecl*> roots);
  void allowViewField(const CXXMethodDecl& m, const ViewInfo& v);
  bool ownViewField(const Expr* e) const;
  bool viewFieldStep(const Expr* pointer, const Expr* offset, bool compound = false);
  void allowAliasInit(const std::set<const UnaryOperator*>& addresses,
                      std::set<std::pair<const LambdaExpr*, const VarDecl*>> captures);
  void allowOutInit(std::set<const VarDecl*> structs, std::set<const Expr*> outArgs,
                    std::map<const VarDecl*, std::string> why);
  std::string notInitialized(const VarDecl& vd) const;
  void setLiveness(const FunctionDecl& fd, std::map<const Stmt*, std::set<const VarDecl*>> live);

  Checker(TypeRules& types, std::map<std::string, Callee>& callees, std::set<const VarDecl*>& written)
      : types_(types), callees_(callees), written_(written) {}
  Reason ctorInits(const CXXConstructorDecl& ctor);
  std::set<const FieldDecl*> bodyFills(const CXXConstructorDecl& ctor) const;
  Reason body(const Stmt* s, const FunctionDecl* fd = nullptr);

  Reason stmt(const Stmt* s) { return stmtImpl(withoutHints(s)); }
  bool note(Reason& first, Reason r);

 private:
  Reason stmtImpl(const Stmt* s);
  static bool catchableType(const CXXRecordDecl& rd);
  static const CXXRecordDecl* stdException(const CXXRecordDecl* rd, const ASTContext& ctx);
  std::optional<Reason> caughtWhat(const Expr* e);
  Reason tryStmt(const CXXTryStmt& ts);
  Reason unassignedAcrossTry(const CXXTryStmt& ts) const;
  bool assignedBeforeTry(const CXXTryStmt& ts, const VarDecl& vd) const;
  static bool stdString(QualType t);
  Reason messageArgument(const CXXConstructorDecl& ctor, const Expr* arg, const std::string& type);
  Reason throwOwn(const CXXConstructExpr& ce, const CXXRecordDecl& rd);
  Reason throwStmt(const CXXThrowExpr& te);
  bool constantTable(const Expr* e) const;
  static bool returnsConstRef(const Expr* e);
  static bool temporaryRange(const Expr* e);
  static bool directoryIterator(const CXXRecordDecl& rd);
  Reason directoryLoop(const CXXForRangeStmt& rf, const CXXRecordDecl& rd);

  // a view built in the range of a range-for: std::views::iota(a, b)
  // over integers, or a container named by a path followed by views::filter,
  // transform, reverse, take and drop. The view lives as long as the loop.
  struct ViewChain {
    const Expr* base = nullptr;              // the container; null for iota
    std::vector<const Expr*> callables;      // filter/transform arguments
    std::vector<const Expr*> counts;         // iota bounds, take/drop counts
    // preconditions of the view ([range.iota.view]: a <= b;
    // [range.take.view], [range.drop.view]: n >= 0). lo null means 0.
    struct Precondition {
      std::string what;
      const Expr* lo;
      const Expr* hi;
    };
    std::vector<Precondition> preconditions;
    bool filter = false;  // a filter_view in the chain
  };
  static const Expr* peel(const Expr* e);
  static std::string viewObject(const Expr* e);

  static bool integral(const Expr* e) { return e->getType()->isIntegerType() && !e->getType()->isBooleanType(); }
  bool viewChain(const Expr* e, ViewChain& vc);
  Reason viewCallables(const ViewChain& vc);
  static void viewCalls(const Stmt* st, std::vector<const FunctionDecl*>& calls);
  Reason viewPreconditions(const ViewChain& vc, const std::string& where);
  Reason viewArguments(const Expr* e);
  Reason rangeFor(const CXXForRangeStmt& rf);
  // STN-35: views::zip(r1, ..., rn) and views::enumerate(r) over named
  // ranges; empty when the range is no such view.
  struct TupleView {
    std::string what;                 // "zip" or "enumerate"
    std::vector<const Expr*> bases;   // the ranges, in order
  };
  std::optional<TupleView> tupleView(const Expr* e);
  Reason tupleViewFor(const CXXForRangeStmt& rf, const TupleView& tv);

  enum class Mode { value, constRef, mutRef };

  // Ett anrop uppdelat: funktion, ev. objekt (med läge) och argument.
  std::set<const Expr*> handedOver_;

  // o.release() direkt till en ny ägare (STN-90)
  struct CallParts {
    const FunctionDecl* callee = nullptr;
    const Expr* object = nullptr;
    bool arrow = false;
    Mode objectMode = Mode::value;
    std::vector<const Expr*> args;
    const Expr* call = nullptr;  // anropsuttrycket (för livslängden av lån), om känt
    bool dispatch = false;       // virtuellt anrop som inte avgörs statiskt
    // STN-203: the local function pointer the call goes through; its
    // targets are callees already, and callee is one of them (the same
    // parameters).
    const VarDecl* pointer = nullptr;
  };

  struct Use {
    const Expr* e;  // nullptr för en fångst (då är path satt)
    Mode mode;
    std::optional<Path> path = std::nullopt;
    // Ett pekarargument som aliasreglerna ser som `*e`: typen är
    // det pekaren pekar på, vägen är path (`&x`) eller okänd.
    bool pointer = false;
    // The callee only reads through this argument when it is a pointer
    // (libraryReadsThrough).
    bool readsThrough = false;
  };
  const Expr* ownedArrayBase(const ArraySubscriptExpr& subscript) const;
  const Expr* constTableBase(const ArraySubscriptExpr& subscript) const;
  bool isOwnedArrayName(const Expr* e) const;
  std::optional<Path> pathOf(const Expr* e) const;
  void noteWrite(const Path& p) const;
  void noteUnknownWrite() const;
  bool visibleWrite(const Path& p, int depth) const;

 public:
  struct Effects {
    bool writesHidden = false;
    std::map<std::string, std::string> readOnlyCalls;  // usr -> skäl om den skriver dolt
    // see FunctionFacts::cStringParams.
    std::map<unsigned, std::string> cStringParams;
    std::vector<FunctionFacts::OutCall> cStringCalls;
    std::vector<FunctionFacts::CStringForward> cStringForwards;
    std::vector<FunctionFacts::OutCall> noThrowCalls;  // STN-234
    std::map<std::string, std::string> callableOrder;  // STN-201
    std::set<std::string> sharedWrites, sharedSent;    // STN-236
  };
  void recordEffects(Effects* e) { effects_ = e; }

 private:
  Reason refReturnSource(const Expr* e) const;
  Reason memberRefSource(const Expr* e) const;
  static Reason outlivesCall(const Path& p, const std::string& what);
  Reason pointerReturnSource(const Expr* e);
  Reason mutablePointerSource(const Expr* e);

  // Första icke-tomma orsaken, i ordning (till skillnad från all()).
  template <typename... F>
  Reason inOrder(F... fs) {
    Reason out;
    auto step = [&](auto& f) {
      if (out && collect_ == nullptr) return;
      note(out, f());
    };
    (step(fs), ...);
    return out;
  }

  // En init-sats/villkorsvariabel i en if/for/while/switch: lånen den
  // deklarerar lever i hela satsen (stmt() släpper dem vid satsens slut).
  Reason decls(const Stmt* s) { return s == nullptr ? std::nullopt : stmtImpl(s); }

  // Första icke-tomma orsaken. Argumenten utvärderas alla, i ospecificerad
  // ordning: bara för deluttryck som inte deklarerar något.
  template <typename... R>
  static Reason all(R... rs) {
    Reason out;
    ((out = out ? out : rs), ...);
    return out;
  }
  static bool isMemberwiseAssign(const CXXOperatorCallExpr* oc);
  bool pathCallAssign(const CXXOperatorCallExpr* oc) const;
  void noteWrites(const Expr* lhs) const;
  std::vector<Path> pathsOfCall(const Expr* e) const;
  bool refersInto(const VarDecl* vd, const Decl* root) const;
  Reason pathCallAssignment(const Expr* lhs, const Expr* rhs);
  static bool isMemberwiseCopy(const CXXConstructorDecl& c);

  // Ett uttryck som står som egen sats (eller som for-loopens steg). Bara
  // här får den yttersta noden vara en sidoeffekt (++, --, =, op=, eller ett
  // anrop som ändrar sina argument); operanderna får inte ha egna
  // sidoeffekter. Samma regel som SPARK: inga sidoeffekter inuti uttryck.
  // STN-170: `s << a << b ...;` som hel sats. Strömmen (std::cout, std::cerr,
  // std::clog eller en std::ostream&-parameter) och stegen, vänster till
  // höger: det insatta värdet och, för en egen inserterare, dess funktion.
  struct OutputStep {
    const Expr* inserted;
    const FunctionDecl* userInserter;  // null: std:s operator<<
  };
  struct OutputChain {
    std::string stream;
    std::vector<OutputStep> steps;
    const Expr* root = nullptr;  // strömmen längst till vänster
  };

  // In CheckerStreams.cpp: output, C strings, streams, input, memset and memcpy.
  static std::optional<OutputChain> outputChain(const Expr* e);
  static bool manipulator(const Expr* e);
  static const CallExpr* manipulatorCall(const Expr* e);
  static const CallExpr* quotedCall(const Expr* e);
  const CallExpr* quotedCString(const Expr* e) const;
  static bool literalChoice(const Expr* arg);
  Reason choiceConditions(const Expr* arg);
  bool typeInfoQuery(const CXXTypeidExpr& ti) const;
  static bool functionNameText(const Expr* e);
  static bool literalDecay(const CastExpr& c);
  static bool literalChoiceDecay(const CastExpr& c);
  static bool charPointer(QualType t);
  bool classicLocale(const Expr* e) const;
  bool classicObservation(const CallParts& c) const;
  std::set<const VarDecl*> classicLocales_;
  static bool systemStdClass(const CXXRecordDecl* rd, const char* name);
  static bool stdCategoryObject(const Expr* e);
  static bool constCharPointer(QualType t);
  const CXXConstructExpr* pathFromText(const Expr* at) const;
  const ParmVarDecl* cStringParam(const DeclRefExpr* dr) const;
  static bool constCharArrayRef(QualType t);
  bool literalArray(const VarDecl& v) const;
  void cStringArgument(const FunctionDecl& callee, unsigned i, const Expr* argument);
  enum class TextOrigin { CString, StringStorage };
  bool cStringSource(const Expr* e, TextOrigin origin = TextOrigin::CString, int depth = 0) const;
  bool stringCharRead(const ArraySubscriptExpr& a) const;
  bool cStringDecay(const CastExpr& c) const;
  std::set<const VarDecl*> literalLoopVariables_;
  bool onlyStringReads(const VarDecl* p, bool arrayRef, const Stmt* body) const;
  bool textArgument(const CastExpr& c, bool loopElement) const;
  bool overwriteBufferAt(const ArraySubscriptExpr& a) const;
  Reason overwriteOperation(const CallParts& c);
  static bool outputTimePoint(const clang::ClassTemplateSpecializationDecl& spec, bool& precondition);
  static bool isFlatMapIterator(const CXXRecordDecl* rd);
  static const CXXOperatorCallExpr* flatMapElementAccess(const MemberExpr& m);
  static bool insertable(const Expr* arg, bool wide = false);
  Reason streamReturnSource(const Expr* e);
  Reason streamLocal(const VarDecl& vd, const std::string& kind);
  static std::optional<bool> streamMember(const CXXMethodDecl& md, const std::string& kind);
  bool streamRule(const Expr* e);
  Reason condition(const Expr* e);
  static const Expr* logicalOperand(const Expr* e);
  static bool hasInputOperand(const Expr* e);
  Reason inputOperands(const Expr* e);
  static bool inputManipulator(const Expr* e);
  static bool readable(QualType t, bool getline);
  Reason inputStatement(const InputExpr& in);
  std::optional<Reason> formatStateCall(const Expr* e);
  void markReadAccesses(const Expr* e);
  Reason outputStatement(const OutputChain& c);
  std::optional<std::string> memsetScalars(QualType t, bool& wide) const;
  Reason memsetStmt(const CallExpr& c);
  Reason memsetThroughPointer(const CallExpr& c) const;
  Reason bufferWriteStmt(const CallExpr& c, const BufferWrite& w);  // STN-255
  static std::optional<QualType> punScalar(QualType t);
  std::optional<std::string> whyNotPunRecord(QualType t, unsigned depth = 0);
  Reason punTypes(QualType to, QualType from, const std::string& what);
  Reason memcpyStmt(const CallExpr& c);

  // In CheckerEffects.cpp: effects and their order, declarations, bindings.
  Reason exprStmt(const Expr* e);
  Reason assignment(const Expr* lhs, const Expr* rhs);
  Reason written(const Expr* lhs);
  const CallExpr* insertingRoot(const Expr* e) const;
  Reason effectAllowedInBranches(const Expr* e);
  static const BinaryOperator* valueAssignment(const Expr* e);
  static const Expr* sequencedTop(const Expr* e);
  Reason effectAllowed(const Expr* e, bool assignValue = true);
  bool mayHaveEffect(const FunctionDecl* fd) const;
  bool writesThroughByValue(const FunctionDecl& fd) const;
  static bool stdViewConstruction(const CXXConstructExpr& c);
  mutable std::map<const FunctionDecl*, bool> writesThroughByValue_;
  bool readsThroughPointersOnly(const FunctionDecl* fd) const;
  bool feedsReadOnlyCall(const CallExpr& c) const;
  bool writesOnlyUnreached(const Stmt* s, const std::set<const VarDecl*>& named) const;
  bool accessorCall(const FunctionDecl* fd) const;
  bool readAccess(const CallExpr& c);
  void markReadAccessors(const Expr* condition);
  bool argumentReachesPort(const CallExpr& c);
  static std::string callName(const Expr* c);

  struct OneCall {
    const Expr* call = nullptr;  // anropet som får rätten
    std::string why;             // varför inget får den (tomt: inget att säga)
    std::vector<const Expr*> access{};  // accessor calls that need no right of their own
  };
  static bool onlyObjectChanges(const FunctionDecl& fd);
  bool argumentOf(const CallExpr& c, const Expr* top) const;
  static bool onlyNumbersBeside(const Stmt* list, const Stmt* self, const CallExpr& accessor);
  static bool iteratorConversion(const CXXConstructExpr& c);
  static bool plainCopy(const CXXConstructorDecl* ctor, int depth = 0);
  static bool writesInside(const Stmt* s);
  OneCall oneEffectCall(const Expr* e);
  Reason innerSideEffect(const Expr* op, const Expr* target, const Expr* value, const std::string& opText);
  static bool insideTry(const Expr& e, ParentMapContext& pm);
  bool generatorCopy(const VarDecl& v) const;
  bool unreachedBy(const VarDecl& v, const std::set<const VarDecl*>& named) const;
  static const Expr* valueCall(const Expr* e);
  bool inertArgument(const Expr* e, const std::set<const VarDecl*>& named) const;
  static bool isUninitializedConstruct(const Expr* e);
  Reason checkUnassigned(const VarDecl& vd);
  Reason boundUnassigned(const Path& p, const Expr* use) const;
  static bool isInitialized(const VarDecl& vd);
  static std::string localName(const VarDecl& vd);
  std::set<const Expr*> countedCalls_;
  bool localRegex(const VarDecl& v);
  std::set<const Expr*> regexObservers_;
  bool countedTraversal(const DeclStmt& ds, const VarDecl& it);
  Reason declStmt(const DeclStmt* ds);
  Reason decomposition(const DecompositionDecl& dd);
  Reason bindReference(const VarDecl& vd);
  bool arrayDataStep(const BinaryOperator& b) const;
  bool endPointer(const BinaryOperator& b) const;
  bool namedEndPointer(const Expr* e) const;
  std::string sourceOf(const Expr* e) const;
  static bool charsResultPtr(const Expr* e);
  Reason boundaryUse(const Expr* e, const std::string& what);

  // Uttrycket som granskas just nu (det innersta): anropets plats när ett
  // anrop registreras (Callee::at).
  const Expr* currentExpr_ = nullptr;
  bool taskArgument(const Expr* e) const;
  struct CurrentExpr {
    const Expr*& slot;
    const Expr* saved;
    CurrentExpr(const Expr*& s, const Expr* e) : slot(s), saved(s) { slot = e; }
    ~CurrentExpr() { slot = saved; }
  };
  const CallExpr* currentCall(const FunctionDecl& callee) const;
  Reason reversedRange(const CallParts& c) const;
  Reason pointerReach(const CallParts& c) const;
  Reason stepOutOfStdArray(const Expr* e) const;
  std::string callSite() const;

  // In CheckerExpressions.cpp: expressions, this, uninitialized values, casts, statics, narrow std contracts.
  Reason expr(const Expr* e);
  // The parts of expr(), in its order. A part that may leave the expression to
  // the parts after it returns an ExprPart: engaged when it decided (its
  // reason, none when accepted), empty when expr() goes on.
  struct Decided {
    Reason reason;
  };
  using ExprPart = std::optional<Decided>;
  // pass in expr(): the sub-expression keeps the right to a side effect.
  Reason passOn(const Expr* sub, bool effectHere) {
    effectOk_ = effectHere;
    return expr(sub);
  }
  ExprPart exprEarlyForm(const Expr* e);
  Reason vectorAccess(const CallExpr& c, const MemoryIntrinsic& m, bool statement);  // STN-273
  ExprPart exprStream(const Expr* e, bool effectHere);
  ExprPart exprMemberCallForm(const Expr* e);
  ExprPart exprLambda(const Expr* e);
  ExprPart exprNamedForm(const Expr* e);
  ExprPart exprSourceInfo(const Expr* e);
  ExprPart exprLibraryForm(const Expr* e);
  Reason exprNotValue(const Expr* e);
  ExprPart exprPolymorphic(const Expr* e);
  ExprPart exprConstant(const Expr* e);
  ExprPart exprWrapper(const Expr* e, bool effectHere);
  Reason exprMember(const MemberExpr* m, bool effectHere);
  ExprPart exprSubscript(const Expr* e);
  ExprPart exprVector(const Expr* e);
  ExprPart exprInitializer(const Expr* e);
  Reason exprConstruct(const CXXConstructExpr* ce, bool effectHere);
  Reason exprUnary(const UnaryOperator* u);
  Reason exprBinary(const BinaryOperator* b);
  ExprPart exprPorkMacro(const Expr* e);
  ExprPart exprClosureCall(const CXXOperatorCallExpr* oc, bool effectHere);
  ExprPart exprCall(const Expr* e, bool effectHere);
  Reason exprNew(const CXXNewExpr* n);
  Reason exprDelete(const CXXDeleteExpr* d);
  static bool usesThis(const Stmt* s);
  static std::set<const FieldDecl*> earlierFields(const FieldDecl& f);
  static bool usesThisExceptInitialized(const Stmt* s, const CXXRecordDecl& rd,
                                        const std::set<const FieldDecl*>& initialized);
  Reason constructorCall(const CXXConstructExpr& ce);
  Reason systemUninitialized(const CXXRecordDecl& rd);
  Reason partUninitialized(const CXXRecordDecl& part);
  Reason defaultInit(const CXXRecordDecl& rd, bool zeroed = false);
  Reason defaultInit(const CXXRecordDecl& rd, bool zeroed, std::map<const CXXRecordDecl*, Reason>& done);
  Reason subobjectsInit(const CXXRecordDecl& rd, bool zeroed, std::map<const CXXRecordDecl*, Reason>& done);

  template <typename Range>
  static std::vector<const Expr*> argList(Range range) {
    std::vector<const Expr*> out;
    for (const Expr* a : range) out.push_back(a);
    return out;
  }

  template <typename Range>
  Reason args(Range range) {
    for (const Expr* arg : range)
      if (auto r = expr(arg)) return r;
    return std::nullopt;
  }
  Mode objectMode(const CXXMethodDecl& md, const Expr* call) const;
  const Expr* accessorObject(const Expr* e) const;
  static std::string exprText(const Expr* e, const std::string& object);
  const Expr* dereferencedIteratorSource(const Expr* e) const;
  const Expr* accessorRoot(const Expr* e) const;
  void markRead(const Expr* e);

  // `e` skrivs (tilldelning, ++, T&-argument). Ett accessor-anrop i roten är
  // en skrivning till behållaren; den spåras som en väg (pathOf), så själva
  // anropet räknas inte som en egen sidoeffekt.
  void markWrite(const Expr* e) { markRead(e); }
  static bool removesConst(const CastExpr& c);
  Reason dynamicCast(const CXXDynamicCastExpr& dc);

  template <typename Pass>
  Reason castExpr(const CastExpr* c, Pass pass) {
    // STN-163: en explicit kast till T&& flyttar utan STN-57-kontrollerna
    // (bara std::move känns igen, moveArg). Granskning 2026-12-04, L2.
    // Kompilatorns egna kast i en defaulted flytt (clang CastForMoving) har en
    // punkt som källintervall (en skriven static_cast<T&&>(x) sträcker sig över
    // uttrycket); de är memberwise-flytten (STN-72), inte koden.
    const auto* named = dyn_cast<CXXNamedCastExpr>(c);
    bool written = named == nullptr || named->getBeginLoc() != named->getEndLoc();
    if (isa<ExplicitCastExpr>(c) && c->isXValue() && written)
      return std::string("cast to an rvalue reference (use std::move, STN-57)");
    if (c->getCastKind() == CK_LValueToRValue) {
      markRead(c->getSubExpr());
      // STN-18: a read only. Keep checking the pointer and its loan as for *p.
      if (const auto* a = dyn_cast<ArraySubscriptExpr>(c->getSubExpr()->IgnoreParens());
          a != nullptr && stringCharRead(*a))
        return expr(a->getBase());
    }
    // LocalCheck 9 (granskning 2026-12-04): en explicit kast som tar bort
    // const (`(int&)x`, `const_cast`, `(T*)p` på en const-pekare) står inte
    // på tillåtelselistan; den stoppades bara av lånemodellen.
    if (isa<ExplicitCastExpr>(c) && removesConst(*c)) return std::string("cast removes const");
    // C converts `const int*` to `int*` implicitly, with only a warning
    // (C11 6.5.16.1 constraint, diagnosed as a warning by clang and gcc): a
    // write through the result to a const object is undefined (6.7.3p6).
    // C++ rejects the conversion, so this is C only.
    if (!isa<ExplicitCastExpr>(c) && !types_.context().getLangOpts().CPlusPlus && removesConst(*c))
      return std::string("implicit conversion removes const (C allows it with a warning; keep the const)");
    switch (c->getCastKind()) {
      case CK_NullToPointer:
        // GNU NULL has integer type. Accept only the literal under a
        // null pointer conversion, never skip an expression computing zero.
        if (isa<GNUNullExpr>(c->getSubExpr()->IgnoreParens())) return std::nullopt;
        return pass(c->getSubExpr());
      case CK_LValueToRValue: case CK_NoOp:
      case CK_IntegralCast: case CK_IntegralToBoolean: case CK_IntegralToFloating:
      case CK_FloatingToIntegral: case CK_FloatingToBoolean: case CK_FloatingCast:
      case CK_BooleanToSignedIntegral:
      case CK_PointerToBoolean:  // if (p)
      case CK_ToVoid:  // inuti ett uttryck: operanden granskas som vanligt
      // Implicit konvertering via konstruktor/konverteringsfunktion: själva
      // anropet ligger under och granskas som ett anrop.
      case CK_ConstructorConversion: case CK_UserDefinedConversion:
      // STN-2: en icke-virtuell bas är en del av objektet (vägen: pathOf).
      case CK_UncheckedDerivedToBase: case CK_DerivedToBase:
        return pass(c->getSubExpr());
      case CK_ArrayToPointerDecay:
        // an ordinary string literal as `const char*`: static storage,
        // terminated, read-only. What may be done with the pointer is
        // decided where it is used (cStringSource for output).
        if (literalDecay(*c)) return std::nullopt;
        // STN-29: a literal choice whose branches have the same array
        // type (`b ? "a" : "b"`) decays as a whole; its branches are such
        // text, and only its conditions run code.
        if (literalChoiceDecay(*c)) return choiceConditions(c->getSubExpr());
        // STN-170: a char array known to hold a C string, read as one.
        if (cStringDecay(*c)) return pass(c->getSubExpr());
        if (positions_.decays.contains(c)) return pass(c->getSubExpr());  // STN-191
        if (types_.context().getAsConstantArrayType(c->getSubExpr()->getType()))
          return std::string("unsupported cast: ") + c->getCastKindName() + kArrayFormsHint;
        return std::string("unsupported cast: ") + c->getCastKindName();
      // STN-269: a scalar broadcast to every lane.
      case CK_VectorSplat:
        return pass(c->getSubExpr());
      case CK_BitCast:
        // STN-269: a vector read as another of the same size: its bits.
        if (pork::vectorType(c->getType()) != nullptr && pork::vectorType(c->getSubExpr()->getType()) != nullptr &&
            types_.isValueType(c->getType()) && types_.isValueType(c->getSubExpr()->getType()))
          return pass(c->getSubExpr());
        // STN-254: a pointer to an array given where a pointer to an array
        // of variable length is expected (`&a` for `const T (*)[n]`). The
        // lengths shall be equal (C11 6.7.6.2p6), which Silver checks at
        // the call.
        if (vlaPointerCast(*c)) return pass(c->getSubExpr());
        // STN-18: C's NULL, `((void*)0)`, converted to another pointer type
        // is the null pointer, as `0` is. Only that spelling: a cast to
        // `void*` of the literal 0 (C11 6.3.2.3p3); any other conversion
        // from `void*` stays rejected.
        if (!types_.context().getLangOpts().CPlusPlus && cNullPointer(c->getSubExpr())) return std::nullopt;
        return std::string("unsupported cast: ") + c->getCastKindName();
      case CK_BaseToDerived:
        // STN-7: `static_cast<const D&>(*this)` in a CRTP base B = Base<D>:
        // assumed, with every B the base of a D, which the whole program
        // checks (Crtp.hpp).
        if (std::optional<CrtpCast> crtp = crtpCast(*c)) {
          callees_.emplace(crtpKey(*crtp->base),
                           Callee{recordName(*crtp->base), "every " + recordName(*crtp->base) + " is a " +
                                                               recordName(*crtp->derived) + " (CRTP)",
                                  true, ""});
          // `this` itself is no place to check; `*this` is.
          if (c->getType()->isPointerType()) return std::nullopt;
          return pass(c->getSubExpr());
        }
        // Otherwise C++23 gives the derived object without a cast,
        // `this const auto& self`.
        if (const auto* u = dyn_cast<UnaryOperator>(c->getSubExpr()->IgnoreParenImpCasts());
            u != nullptr && u->getOpcode() == UO_Deref && isa<CXXThisExpr>(u->getSubExpr()->IgnoreParenImpCasts()))
          return std::string("unsupported cast: BaseToDerived of *this (a derived class through its base, as in CRTP)");
        return std::string("unsupported cast: ") + c->getCastKindName();
      default:
        return std::string("unsupported cast: ") + c->getCastKindName();
    }
  }
  bool vlaPointerCast(const CastExpr& c) const { return pork::vlaPointerCast(c); }
  static bool holdsNoAddress(QualType t);
  static bool staticStringInit(const Expr* e, QualType field);
  bool dynamicConstGlobal(const VarDecl& vd) const;
  bool lockedStatic(const VarDecl& vd) const;
  bool libraryInitializedConstant(const VarDecl& vd) const;
  Reason staticVariable(const VarDecl& vd) const;
  Reason declRef(const DeclRefExpr* dr);
  static bool stdLoanOperation(const FunctionDecl& fd);

  // Ett uttryck av lånevärdestyp (prvalue eller glvalue).
  bool isLoanValueExpr(const Expr* e) { return types_.isLoanValue(e->getType()); }
  bool minmaxReferencePair(const VarDecl& vd);
  Reason object(const Expr* base, bool arrow);
  Reason member(const MemberExpr* m);
  std::set<const MemberExpr*> timeFields_;
  bool inProject(const FunctionDecl& f) const;
  static bool touchesFilesystem(const FunctionDecl& f);
  static std::vector<const CXXMethodDecl*> errorCategoryCalls(const FunctionDecl& f);
  void randomDeviceInput();
  bool valarrayExpression(QualType t) const;
  bool rangesProjection(const Expr* e) const;
  const FunctionDecl* notFnFunction(const Expr* e) const;
  const CallExpr* notFnPredicate(const Expr* e) const;
  bool randomDeviceObject(const CallParts& c) const;
  Reason randomDeviceLocal(const VarDecl& vd);
  // STN-190: a local std::vector<std::future<R>> filled by std::async and
  // emptied by one range-for.
  QualType futureVectorElement(QualType t) const;
  bool jthreadVector(QualType t) const;
  Reason jthreadVectorLocal(const VarDecl& vd);
  bool jthreadVectorObject(const Expr* e);
  Reason jthreadEmplace(const CXXMemberCallExpr& mc);
  Reason futureVectorLocal(const VarDecl& vd);
  bool futureVectorObject(const Expr* e);
  Reason futureLoop(const CXXForRangeStmt& rf);
  bool localStacktrace(const VarDecl& v);
  std::set<const Stmt*> stackReads_;
  static bool specialMath(const FunctionDecl& f);
  static std::string templateOfParent(const CXXMethodDecl& m);

  static QualType bareType(QualType t) { return t.getNonReferenceType().getCanonicalType().getUnqualifiedType(); }
  bool viewTrust(const FunctionDecl& callee) const;
  Reason narrowStdContract(const FunctionDecl& callee);

  // In CheckerCalls.cpp: std::async, callees, user code, call parts, moves, ownership transfer.
  bool taskLambda(const Expr* e) const;
  bool heldByFutureVector(const CallExpr& call) const;
  bool stopTokenParameter(const Expr* e) const;
  Reason asyncCall(const Expr& call, const std::vector<const Expr*>& args, bool jthread,
                   std::vector<std::pair<const FunctionDecl*, std::string>>& tasks);
  static bool isJthread(QualType t);
  static bool isTaskThread(QualType t);  // std::jthread or std::thread (STN-249)
  bool onlyTaskRefs(const Expr* e) const;
  Reason jthreadLocal(const VarDecl& vd);
  void recordTasks(const std::vector<std::pair<const FunctionDecl*, std::string>>& tasks, bool jthread);
  // STN-205: a constant part [lo, hi) of the N elements of an array.
  struct ArrayPart {
    const ValueDecl* array = nullptr;
    unsigned long long lo = 0, hi = 0, n = 0;
    std::string shown;  // the argument as written
    // The array itself: a local reference followed to what it is bound to;
    // `unknown` when that is not a variable (`id(a)`): it may be any array.
    const ValueDecl* root = nullptr;
    bool unknown = false;
    // `s.first(k)` ([0, k)) or `s.subspan(k)` ([k, n)) with k a variable
    // that the guard keeps in [0, bound]: lo and hi then hold the widest
    // part, [0, bound) or [0, n), for the comparison with constant parts.
    const VarDecl* cut = nullptr;
    bool cutIsHi = false;
    unsigned long long bound = 0;
  };
  static bool mutableSpan(QualType t);
  const ValueDecl* spanArray(const Expr* e, unsigned long long& n) const;
  static bool spanOnlyRead(const VarDecl& s);
  std::expected<ArrayPart, std::string> arrayPart(const Expr* a) const;
  Reason recordArrayPart(ArrayPart p);
  Reason queueProblem(const CXXRecordDecl& rd);
  std::optional<std::string> queueTypeProblem(QualType t, bool result);
  // STN-192: const loans to a task.
  QualType readOnlyLoanTarget(QualType t) const;
  bool waitedForHere(const CallExpr& call) const;
  Reason recordCallee(const FunctionDecl& callee, bool dispatch = false);

 public:
  Reason recordUserCode(const FunctionDecl& f);
  Reason destroyed(QualType t);
  Reason destroyedMembers(const CXXRecordDecl& rd);

 private:
  bool userCodeMayWrite(const FunctionDecl& callee, QualType t) const;
  static bool isTrustedForwarding(const FunctionDecl& callee, unsigned i);
  Mode paramMode(const FunctionDecl& callee, unsigned i) const;
  bool libraryReadsThrough(const FunctionDecl& callee, unsigned i) const;
  bool constAccessOfStdClass(const FunctionDecl& callee) const;
  std::expected<CallParts, std::string> callParts(const Expr* e) const;
  std::expected<CallParts, std::string> callPartsOf(const Expr* e) const;
  static bool emplacesString(const CallParts& c);
  static bool literalArg(const CallParts& c, unsigned i);
  std::optional<Path> pointerTargetPath(const Expr* e, bool arrow) const;
  std::optional<Path> owningObjectPath(const Expr* e, bool arrow) const;
  std::vector<Use> usesOf(const CallParts& c) const;
  Reason movedFrom(const Expr* call, const Expr* arg);
  bool capturedByReference(const VarDecl* v) const;
  bool closureOf(const ValueDecl* d, const Decl* root) const;
  const CFG* moveCfg();
  Reason usedAfterMove(const Expr* call, const Path& moved);
  Reason destructorsMayRead(const Path& moved, QualType rootType) const;
  bool mayRead(const CXXDestructorDecl& d, const std::vector<const FieldDecl*>& rest) const;
  bool bodyMayRead(const FunctionDecl& f, const std::vector<const FieldDecl*>& rest,
                   std::set<const FunctionDecl*>& seen) const;
  Reason usesAfterMove(const Stmt* s, const Path& moved, const std::set<const DeclRefExpr*>& own,
                       std::map<const DeclRefExpr*, bool>& seen, bool& stop);
  Reason useAfterMove(const DeclRefExpr* dr, const Path& moved, const std::set<const DeclRefExpr*>& own, bool& kill);
  const CXXMemberCallExpr* resetCall(const Expr* e) const;
  bool futureValidCall(const Expr* e) const;
  bool optionalStateCall(const Expr* e) const;
  const Expr* assignedFrom(const Expr* e) const;
  Reason sameExpression(const Expr* call, const Path& moved, bool source);
  const Expr* largestPath(const DeclRefExpr* dr) const;
  Reason movedFromSource(const Expr* call, const Expr* arg, const Path& moved, const ParmVarDecl& source);
  Reason moveOrder(const CallParts& c);
  bool mentionsOverlapping(const Stmt* s, const Path& moved) const;
  bool mentions(const Stmt* s, const Decl* root) const;
  static const FunctionDecl* functionName(const Expr* e);
  Reason callArgument(const CallParts& c, unsigned i);
  static Reason convertingOwner(const CXXRecordDecl& target, llvm::ArrayRef<const Expr*> args);
  const CXXMemberCallExpr* handedOver(const CXXMethodDecl& md, const Expr* a) const;
  static bool releasedInto(const CXXRecordDecl& released, QualType to);
  Reason ownershipTransfer(const CallParts& c);
  Reason ownershipThroughStd(const CallParts& c);
  static bool releasedDefault(const CXXRecordDecl& rd);
  Reason ownerOwnTransfer(const CallParts& c, const CXXMethodDecl* md, const std::string& cls);

  // In CheckerSharing.cpp: const, shared owners, read views, formatted output, dispatch, polymorphism.
  Reason shallowConst(const CallParts& c);
  static bool sharedDeref(const Expr* e);
  static bool throughSharedOwner(const Expr* e);
  Reason sharedAccess(const CallParts& c);
  static QualType sharedElement(QualType t);
  // STN-236: a type whose object a write through shared ownership may change
  // without the other owners' emptiness facts seeing it: one that holds an
  // owner (std::unique_ptr, a shared owner, std::indirect, an owning field).
  bool holdsTrackedOwner(QualType t, unsigned depth = 0);
  // STN-236: the T of every shared owner anywhere in t, by canonical name.
  static void sharedTargets(QualType t, std::set<std::string>& out, std::set<const Type*>& seen);
  static std::string sharedKey(QualType t, const ASTContext& ctx);
  std::optional<QualType> constView(const Expr* e);
  bool readView(const Expr* e) const;
  bool becomesReadView(const VarDecl& v);
  static bool callable(const Expr* a);
  bool readingParams(const std::vector<QualType>& params) const;
  bool readingLambda(const Expr* a) const;
  static bool stdComparisonObject(const CXXRecordDecl* rd, const std::vector<const FunctionDecl*>& ops);
  bool readingCallable(const Expr* a) const;
  bool readingStdCall(const CallExpr& call, const FunctionDecl& f) const;
  bool readingResultOk(const CallExpr& call);
  bool readOnlyViewUse(const Expr* e);
  Reason constPointerField(const MemberExpr& m);
  bool readOnlyPointerUse(const Expr* e);
  bool constDestination(const Expr* e);
  bool positionCopy(const CallExpr& call, const FunctionDecl& f, unsigned k) const;
  Reason viewCopy(const CXXConstructExpr& ce);
  Reason viewArgument(const CallParts& c);
  static bool constTarget(QualType t);
  bool readOnlyUse(const Expr* e) const;
  Reason forOverwrite(const FunctionDecl& callee);
  Reason rawStorageAlgorithm(const FunctionDecl& callee);
  static bool formatOutput(const FunctionDecl& fd);
  static bool printsOutput(const FunctionDecl& fd);
  static bool formattable(const Expr* arg);
  Reason formatArguments(const CallParts& c);
  Reason cOutput(const CallParts& c, const std::string& name, bool effectHere);
  Reason ostreamIterator(const CallParts& c, const CXXConstructorDecl& ctor);
  struct KnownStdFunctionCall {
    std::vector<const FunctionDecl*> callees;
    bool mayBeEmpty;
  };
  const KnownStdFunctionCall* knownStdFunctionCall(const CallParts& c);
  std::map<const ParmVarDecl*, std::optional<KnownStdFunctionCall>> stdFunctionTargets_;
  Reason callWith(const CallParts& c, bool effectHere);
  Reason variantHash(const CallParts& c, bool& matched);
  void recordDispatch(const CallParts& c, const std::vector<Use>& given);

 public:
  Reason functionPointerParameter(const ParmVarDecl& p) { return functionPointerLocal(p); }  // STN-223
  void recordDispatchCalls(std::vector<DispatchCall>* out) { dispatchCalls_ = out; }

 private:
  bool ownPolymorphic(const Expr* e);
  Reason polymorphicCopy(const CXXConstructExpr& ce);
  static const CXXRecordDecl* uniquePointee(QualType t);
  Reason ownerConversion(QualType to, const Expr* from);
  Reason polymorphicOwnerConversion(const CXXConstructExpr& ce);
  Reason polymorphicAssignment(const CXXOperatorCallExpr& oc);
  static Reason singularIterator(const CXXConstructExpr& ce);
  Reason polymorphicSource(const CXXRecordDecl& klass, const Expr* a);
  Reason portEffect(const CallParts& c, const std::vector<Use>& uses, bool effectHere,
                    bool knownTargets = false);

  // In CheckerIterators.cpp: positions, iterators, arrays, hidden aliasing, lambdas, visit.
  void positionReads(const CallParts& c, bool effectHere);
  const CallExpr* eraseRemove(const CallParts& c, Reason& mismatch) const;
  static const Expr* throughConversions(const Expr* e);
  bool containerCall(const Expr* e, std::initializer_list<const char*> names, const Path& c) const;
  static bool isComparison(OverloadedOperatorKind k);
  static bool iteratorDifference(const clang::FunctionDecl& f);
  static bool isConstIterator(QualType t);
  bool stdPositionCall(const CallExpr& call) const;
  bool steppedPosition(const CallExpr& c) const;
  const Expr* iteratorSource(const Expr* e) const;
  std::optional<Reason> arrayFieldInit(const InitListExpr* parent, const Expr* init);
  Reason arrayElements(const Expr* init);
  static bool constantValue(QualType t);
  static bool emptyConstObject(const Use& u);

  // En temporär, eller std::move(x) (förbrukas; movedFrom har kontrollerat x).
  bool temporary(const Use& u) const {
    return u.e != nullptr && (isTemporary(u.e) || isTemporaryThroughThis(u.e) || moveArg(u.e) != nullptr);
  }
  std::optional<Path> pathOfUse(const Use& u) const;
  std::string pointerText(const Use& u) const;
  static QualType useType(const Use& u);
  std::vector<Use> withPointerArguments(const std::vector<Use>& uses) const;
  bool throughLoanPointer(const Use& u);
  Reason checkUses(const std::vector<Use>& uses, bool effectHere, const std::string& callee,
                   const FunctionDecl* direct = nullptr);
  Reason hiddenAlias(const std::vector<Use>& given, bool effectHere, const std::string& callee,
                     const FunctionDecl* direct);
  Reason postReason(const FunctionDecl& fd, const Postcondition& post);
  Reason oldReason(const Expr* value);
  static bool mentions(const Stmt* s, const ValueDecl* d);
  bool iteratorStep(const Expr* pointer, const Expr* offset) const;
  static bool inSystemHeader(const FunctionDecl& fd);
  enum class CaptureUse { ordinary, generator, immediate };
  Reason captures(const LambdaExpr& le, CaptureUse use = CaptureUse::ordinary);
  Reason copiedBy(const Expr* init);
  static bool initCapture(const LambdaCapture& c);  // STN-219: [x = expr]
  Reason lambdaVariable(const VarDecl& vd);
  Reason functionPointerLocal(const VarDecl& vd);  // STN-203
  static const LambdaExpr* immediateLambda(const Expr* e);
  const VarDecl* lambdaVar(const Expr* e) const;

  struct LambdaBody {
    Reason reason;
    std::set<const VarDecl*> written;  // fångade variabler som kroppen skriver till
    std::map<std::string, Callee> callees;  // STN-190: what the body calls (also in the function's)
  };
  const LambdaBody& lambdaBody(const CXXMethodDecl& op);
  const LambdaBody& checkLambdaBody(const CXXMethodDecl& op);
  static bool returnsLambdaArgument(const Expr* e);
  static const LambdaExpr* lambdaArgument(const Expr* e);
  static bool executionPolicy(QualType t);
  static bool sequencedPolicy(QualType t);
  Reason callsNow(const FunctionDecl& callee) const;
  static bool parallelAlgorithm(const FunctionDecl& callee);
  static bool parallelOrdering(const std::string& name);
  // Arguments 1 up to end (not included); the value of std::fill and
  // std::count is no range.
  Reason parallelElements(const CallParts& c, unsigned end = ~0u) const;
  Reason parallelTask(const CallParts& c, const std::string& shown, const std::map<std::string, Callee>& calls);
  bool closureParameter(const FunctionDecl& callee, const Expr* a) const;
  static std::vector<std::pair<const FunctionDecl*, std::string>> programComparators(const Expr* arg);
  std::optional<std::vector<const FunctionDecl*>> elementOrdering(const CallExpr& call,
                                                                  const FunctionDecl& callee) const;
  static std::optional<std::string> writingComparator(const Expr* arg);
  static std::vector<std::pair<const FunctionDecl*, std::string>> comparatorsOfType(QualType t);
  Reason closureValueArgument(const CallParts& c, const Expr* a);
  Reason lambdaArguments(const CallParts& c, std::vector<Use>& captured);
  bool returnsCallable(const FunctionDecl& callee, QualType t) const;
  bool discardedCall(const Expr* call) const;
  bool returnsFunctionArgument(const Expr* e) const;
  bool testedTryInsert(const Expr* e) const;
  void noThrowCall(const FunctionDecl& target, const std::string& what);  // STN-234
  Reason openPointerCall(const CallExpr& c, const VarDecl& p, bool effectHere);  // STN-234
  bool functionPointerParameterAt(const FunctionDecl& callee, unsigned i) const;  // STN-223  // STN-79, STN-203
  Reason lambdaCall(const CXXMethodDecl& op, const LambdaExpr& le, const std::vector<const Expr*>& args,
                    bool effectHere, const std::string& what);
  Reason visit(const CallExpr& c, bool effectHere);
  Reason visitOverloadSet(const CallExpr& c, const std::vector<const LambdaExpr*>& lambdas, bool effectHere);

  const OwnershipFacts* ownership_ = nullptr;
  TypeRules& types_;
  std::vector<std::string>* collect_ = nullptr;

  // --reasons-out, se collectAll
  std::vector<DispatchCall>* dispatchCalls_ = nullptr;
  std::map<std::string, Callee>& callees_;
  UserCodeScan userCode_;

  // STN-67
  const VarDecl* initializing_ = nullptr;

  // variabeln vars initierare granskas just nu
  bool viewArgument_ = false;

              // inside viewArguments
  std::set<const Expr*> viewArgs_;
  // STN-200: conversions to std::function that are callbacks of a call
  // (lambdaArguments of the outer call has checked them).
  std::set<const Expr*> callbackConversions_;
  // STN-202: the locals of borrowingFunctionLocal (also in lambdas_).
  std::set<const VarDecl*> functionLocals_;
  std::vector<ArrayPart> arrayParts_;  // STN-205: the parts given to tasks so far
  std::string taskVia_ = "calls std::async";  // how messages name the call that starts a task
  const CXXConstructExpr* jthreadInit_ = nullptr;  // STN-206: the constructor being checked
  std::set<const VarDecl*> jthreadLocals_;
  // STN-39: the locals initialised by std::minmax(a, b) /
  // std::ranges::minmax(a, b) (minmaxReferencePair) and those calls.
  std::set<const clang::VarDecl*> minmaxLocals_;
  std::set<const clang::Expr*> minmaxCalls_;
  bool minmaxPairExpr(const clang::Expr* e) const;
  std::set<const LambdaExpr*> taskLambdas_;  // STN-209: lambdas asyncCall allowed as a task          // STN-206: the locals jthreadLocal allowed
  std::map<const CXXRecordDecl*, Reason> queueChecked_;  // STN-207

         // view temporaries viewArguments accepted
  bool viewRangeFor_ = false;

              // inside rangeFor's view block
  bool effectOk_ = false;

                  // se expr()/effectAllowed()
  std::set<const VarDecl*> outInitStructs_;

  // structar utan initierare som skrivs före läsning
  std::set<const Expr*> outArgs_;

            // T&-argument som initierar en lokal
  std::map<const VarDecl*, std::string> outInitWhy_;

  // varför en struct eller array inte godtas
  bool pureCondition_ = false;
  bool inAssumption_ = false;  // STN-221: pureCondition_ for [[assume(e)]]

             // STN-20: inne i villkoret i en assert
  std::string oneCallWhy_;

                 // varför inget enskilt anrop fick rätten
  std::string oneCallSuffix() const { return oneCallWhy_.empty() ? std::string() : " (" + oneCallWhy_ + ")"; }
  const FunctionDecl* postFunction_ = nullptr;

  // granskar PORK_POST i den här funktionen
  const VarDecl* postResult_ = nullptr;

     // PORK_POST:s resultat
  bool inOld_ = false;

                          // inuti PORK_OLD
  const CXXRecordDecl* viewRecord_ = nullptr;

  // vytypen vars medlem granskas
  const CXXMethodDecl* viewMethod_ = nullptr;

  // medlemmen med S:s form
  ViewInfo viewInfo_;
  std::string viewLabel_;

                       // "view U S"
  std::set<const Expr*> effectGranted_;

    // STN-85: inre anrop som får ha sidoeffekt (eraseRemove)
  std::map<const VarDecl*, Path> refs_;
  // STN-10: a local reference bound to a call with several possible results
  // (`int& r = pick(a, b, c)`): each target (refs_ holds the first). pathOf
  // gives none for it; a write through it is a write to each (pathsOfCall).
  std::map<const VarDecl*, std::vector<Path>> refTargets_;

    // lokala referenser -> vad de är bundna till
  std::map<const BindingDecl*, Path> bindingPaths_;
  std::map<const Stmt*, std::set<const VarDecl*>> liveAfter_;

  // se setLiveness
  const FunctionDecl* moveFunction_ = nullptr;
  // STN-206: the lambda whose body this checker checks (checkLambdaBody).
  const CXXMethodDecl* lambdaOperator_ = nullptr;
  bool lambdaLiveness_ = false;  // liveAfter_ holds the lambda's liveness

                   // STN-96: funktionen vars CFG söks
  std::unique_ptr<AnalysisDeclContextManager> moveCfgManager_;

   // äger moveCfg_
  const CFG* moveCfg_ = nullptr;
  TryPaths moveTries_;

  // STN-175: try-blocken i moveCfg_
  bool refReturn_ = false;

                 // se allowRefReturn
  bool thisReturn_ = false;

                // STN-73: return *this som C&
  bool memberRef_ = false;
  std::set<const clang::ParmVarDecl*> aroundParams_;

                 // STN-76: T& in i *this
  const VarDecl* argvCopy_ = nullptr;
  std::set<const ArraySubscriptExpr*> argvReads_;

      // STN-187: args(argv, argv + argc) in main
  ArrayPositions positions_;

               // STN-191
  std::set<const VarDecl*> roots_;

         // STN-188: composition roots
  std::set<const Expr*> rootConstructs_;

   // STN-188: their constructor calls
  bool pointerReturn_ = false;
  bool mutableReturn_ = false;

             // se allowPointerReturn
  const ParmVarDecl* streamReturn_ = nullptr;

  // se allowStreamReturn
  const FunctionDecl* analysed_ = nullptr;
  std::set<const VarDecl*> selfLocks_;  // STN-238

          // allowUnassigned
  std::set<const VarDecl*> maybeUnassigned_;

        // kan läsas otilldelade (clang)
  std::set<std::pair<const LambdaExpr*, const VarDecl*>> aliasCaptures_;

  // pekare/lambda
  std::set<const VarDecl*> aliasUses_;

  // pekare/lambda: under lambdaCall
  std::set<const VarDecl*> unassigned_;
  std::set<const VarDecl*> inputAssigned_;  // STN-171
  // STN-190: verdicts on local vectors of futures, and the range-for
  // variables that walk one (each element emptied at most once).
  std::map<const VarDecl*, Reason> futureVectors_;
  std::map<const VarDecl*, Reason> jthreadVectors_;          // STN-210
  std::set<const CXXMemberCallExpr*> jthreadEmplaces_;       // STN-210: emplace_back that starts a thread
  std::set<const VarDecl*> futureElements_;

             // deklarerade utan initierare
  std::set<const VarDecl*> caughtNames_;

            // STN-175: hanterarnas undantagsobjekt
  std::set<const UnaryOperator*> addressBeforeAssigned_;
  // STN-17: `x` of a local without initializer where x is assigned on
  // every path; there it may be bound to a reference.
  std::set<const DeclRefExpr*> assignedRefs_;

  // &x innan x säkert tilldelats (STN-17)
  std::set<const VarDecl*> constantStatics_;

        // STN-99: statiska lokala konstanter
  std::set<const VarDecl*> readViews_;

              // STN-153: lokal vy ur en const vy, bara läsning
  mutable std::set<const FunctionDecl*> cStringFunctions_;

  // every return is a C string source
  mutable std::set<const FunctionDecl*> cStringPending_;
  std::set<const Expr*> readCalls_;

        // icke-const anrop vars resultat bara läses (objectMode)
  std::map<const VarDecl*, const LambdaExpr*> lambdas_;
  std::set<const VarDecl*> returnedClosures_;  // STN-225: locals that hold a returned closure
  bool returnedLambda(const LambdaExpr& le, bool readOnly = true);
  std::string writtenCapture(const LambdaExpr& le);
  bool readOnlyLambda(const LambdaExpr& le);
  bool closureFromCall(const Expr* e) const;
  bool returnedFunction(const Expr* conv, const LambdaExpr& le, bool readOnly = true);
  // STN-203: local function pointers and the functions they may hold.
  std::map<const VarDecl*, std::vector<const FunctionDecl*>> functionPointers_;
  // STN-234: function pointer parameters whose targets are not known.
  std::set<const VarDecl*> openPointers_;

  // lokala lambdor
  std::set<const Expr*> lambdaArgs_;

       // STN-79: granskade lambdaargument
  std::map<const CXXMethodDecl*, LambdaBody> ownLambdaBodies_;
  std::map<const CXXMethodDecl*, LambdaBody>* lambdaBodies_ = &ownLambdaBodies_;
  std::set<const CXXMethodDecl*> ownActiveLambdas_;
  std::set<const CXXMethodDecl*>* activeLambdas_ = &ownActiveLambdas_;

  // lambda bodies being checked
  std::set<const VarDecl*> ownWritten_;
  std::set<const VarDecl*>& written_ = ownWritten_;

  // rötter som skrivs (för lambdakroppar)
  Effects* effects_ = nullptr;
};

}  // namespace pork::localcheck
