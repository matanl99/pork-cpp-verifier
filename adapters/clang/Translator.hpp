// Silver's translation of a function to C: the class Translator of
// CTranslate. Its member functions are defined in the Translator*.cpp files,
// one file per group (the comments in the class name the file).
#pragma once

#include "Intrinsics.hpp"
#include "VectorPlace.hpp"
#include "LibraryOrigin.hpp"
#include "CTranslate.hpp"
#include "Lookup.hpp"
#include "VlaPointer.hpp"
#include "CStdTypes.hpp"
#include "Memset.hpp"
#include "ArrayPositions.hpp"
#include "PorkStringText.inc"
#include "FieldId.hpp"
#include "Ports.hpp"

#include "Assert.hpp"
#include "Dispatch.hpp"
#include "HintAttributes.hpp"
#include "Move.hpp"
#include "OwningField.hpp"
#include "PlainAggregate.hpp"
#include "TemplateArgs.hpp"
#include "LocalCheck.hpp"
#include "Span.hpp"
#include "StdFunctionLocals.hpp"
#include "StdOutput.hpp"
#include "StringLiteralArg.hpp"
#include "VectorBool.hpp"

#include <cctype>
#include <clang/AST/ASTContext.h>
#include <clang/AST/Attr.h>
#include <clang/AST/DeclCXX.h>
#include <clang/AST/DeclTemplate.h>
#include <clang/AST/Expr.h>
#include <clang/AST/ExprCXX.h>
#include <clang/AST/ParentMap.h>
#include <clang/AST/ParentMapContext.h>
#include <clang/AST/DynamicRecursiveASTVisitor.h>
#include <clang/AST/Stmt.h>
#include <clang/AST/StmtCXX.h>
#include <clang/Basic/SourceManager.h>
#include <clang/Lex/Lexer.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <regex>
#include <set>

namespace pork::ctranslate {

// SLV-189: the most elements a leading PORK_PRE of fd allows p (TranslatorRun.cpp).
std::optional<std::uint64_t> preSizeBound(const clang::FunctionDecl& fd, const clang::ParmVarDecl& p,
                                          const clang::ASTContext& ctx);

using namespace clang;
using llvm::dyn_cast;
using llvm::isa;

// __int128 is a GCC and Clang extension: __extension__ keeps -Wpedantic quiet.
__extension__ typedef __int128 Int128;

using Text = std::expected<std::string, std::string>;

// Sprid fel uppåt: TRY(x, uttryck) ger std::string x eller returnerar felet.
#define PORK_CAT2(a, b) a##b
#define PORK_CAT(a, b) PORK_CAT2(a, b)
#define TRY(var, ...)                                                  \
  auto PORK_CAT(var, _r) = (__VA_ARGS__);                              \
  if (!PORK_CAT(var, _r)) return std::unexpected(PORK_CAT(var, _r).error()); \
  std::string var = std::move(*PORK_CAT(var, _r))

// From CTranslate.cpp.
std::unexpected<std::string> fail(std::string why);
std::string hash8(const std::string& s);
std::string ident(const std::string& s);
std::string openTargetsHint();
std::string quoted(const std::string& s);
// `text` with the line marker `at` before each statement line that has none:
// a check the prover makes of a statement the translation adds is then on
// a line of the source, not on the running line of the C program.
std::string linesAt(const std::string& text, const std::string& at);
const CXXMethodDecl* invariantOf(QualType t);
bool invariantHelper(const CXXMethodDecl& inv, const FunctionDecl& fd);
std::string interfaceContractName(const CXXMethodDecl& md);
std::string cFunctionName(const FunctionDecl& fd);
std::vector<const FieldDecl*> allFields(const CXXRecordDecl& rd);
const FieldDecl* asField(const ValueDecl* d);
// A field's name in its C struct. An anonymous union member (STN-268) has
// none in C++; in C it is pork_anon<k>, k its index (SLV-254).
inline std::string cField(const FieldDecl& f) {
  return f.getName().empty() ? "pork_anon" + std::to_string(f.getFieldIndex()) : f.getNameAsString();
}
bool isMemberwiseAssign(const CXXOperatorCallExpr& oc);

// SLV-98, SLV-85: fälten som programmet kan läsa. Testramen antar giltighet
// (storleksgränser, bool 0/1, enums, flyttal) bara för dem: ett antagande som
// tas bort gör mängden indata större, aldrig mindre, så ett bevis gäller
// fortfarande; det som inget läser kan inte ge ett fynd.
//
// Läst är ett fält som funktionen, något den anropar (transitivt, kroppar i
// den här TU:n), en invariant eller ett förvillkor/eftervillkor nämner
// (MemberExpr). Ett värde som når kod pork inte ser in i (en std-funktion som
// inte bara läser storlek eller väljer ut ett element, en funktion utan kropp
// här, en virtuell metod, en funktionspekare) räknas som läst helt: alla fält
// i typen och i allt den innehåller (mallargument, element, pekarmål).
// Nycklarna är fälten, inte vägarna: läses Commodity::low någonstans antas
// det överallt.
class InputReads : public DynamicRecursiveASTVisitor {
 public:
  InputReads() {
    ShouldVisitImplicitCode = true;
    ShouldVisitTemplateInstantiations = true;
  }

  void function(const FunctionDecl* fd) {
    if (fd != nullptr) todo_.push_back(fd);
  }
  void type(QualType t) { invariantsOf(t); }

  std::set<const FieldDecl*> run() {
    while (!todo_.empty()) {
      const FunctionDecl* fd = todo_.back();
      todo_.pop_back();
      const FunctionDecl* def = nullptr;
      if (!fd->hasBody(def)) def = fd->getDefinition();
      if (def == nullptr || !done_.insert(def->getCanonicalDecl()).second) continue;
      if (const auto* md = dyn_cast<CXXMethodDecl>(def); md != nullptr && objectMember(md))
        invariantsOf(def->getASTContext().getCanonicalTagType(md->getParent()));
      for (const ParmVarDecl* p : def->parameters()) {
        QualType t = p->getType();
        // SLV-50: addTypeInvariants checks the object behind a mutable pointer.
        if (t->isPointerType() && !t->getPointeeType().isConstQualified()) t = t->getPointeeType();
        invariantsOf(t);
      }
      invariantsOf(def->getReturnType());
      TraverseDecl(const_cast<FunctionDecl*>(def));
    }
    return std::move(fields_);
  }

  bool VisitMemberExpr(MemberExpr* m) override {
    if (const auto* f = dyn_cast<FieldDecl>(m->getMemberDecl())) fields_.insert(f);
    return true;
  }
  bool VisitCXXDefaultArgExpr(CXXDefaultArgExpr* e) override { return TraverseStmt(e->getExpr()); }
  bool VisitCXXDefaultInitExpr(CXXDefaultInitExpr* e) override { return TraverseStmt(e->getExpr()); }
  bool VisitVarDecl(VarDecl* v) override {
    // SLV-74: en egen destruktor körs i slutet av blocket och kan läsa fälten.
    QualType t = v->getType().getCanonicalType();
    while (const auto* a = dyn_cast<ArrayType>(t.getTypePtr())) t = a->getElementType().getCanonicalType();
    if (const auto* rd = t->getAsCXXRecordDecl(); rd != nullptr && rd->hasDefinition())
      if (const CXXDestructorDecl* d = rd->getDefinition()->getDestructor(); d != nullptr && d->isUserProvided())
        function(d);
    return true;
  }

  bool VisitCallExpr(CallExpr* c) override {
    const FunctionDecl* fd = c->getDirectCallee();
    std::vector<const Expr*> operands(c->arguments().begin(), c->arguments().end());
    if (const auto* mc = dyn_cast<CXXMemberCallExpr>(c)) operands.push_back(mc->getImplicitObjectArgument());
    if (fd == nullptr) return wholeAll(operands);  // funktionspekare, beroende anrop
    if (system(*fd)) return transparent(*fd, c) ? true : wholeAll(operands);
    // En virtuell metod: vilken kropp som körs är okänt.
    if (const auto* md = dyn_cast<CXXMethodDecl>(fd); md != nullptr && md->isVirtual()) return wholeAll(operands);
    const FunctionDecl* def = nullptr;
    if (!fd->hasBody(def)) return wholeAll(operands);  // en annan TU, betrodd, utan definition
    function(def);
    return true;
  }

  bool VisitCXXConstructExpr(CXXConstructExpr* c) override {
    const CXXConstructorDecl* ctor = c->getConstructor();
    std::vector<const Expr*> operands(c->arguments().begin(), c->arguments().end());
    if (ctor == nullptr) return wholeAll(operands);
    if (system(*ctor)) return ctor->isCopyOrMoveConstructor() || c->getNumArgs() == 0 ? true : wholeAll(operands);
    if (ctor->isTrivial()) return true;  // en ren kopia eller ingenting
    const FunctionDecl* def = nullptr;
    if (ctor->hasBody(def) || (def = ctor->getDefinition()) != nullptr) {
      function(def);
      return true;
    }
    // En implicit kopiering som inte definierats än: varje fält kopieras med
    // sin egen konstruktor, som kan läsa.
    if (ctor->isDefaulted() && ctor->isCopyOrMoveConstructor()) return true;
    return wholeAll(operands);
  }

 private:
  bool system(const FunctionDecl& fd) const {
    return library::inStdNamespace(fd) || pork::library::systemDeclaration(fd);
  }

  // std-anrop som bara läser storleken, väljer ut ett element eller flyttar
  // en iterator: det de ger tillbaka analyseras där det används.
  bool transparent(const FunctionDecl& fd, const CallExpr* c) const {
    static const std::set<std::string> casts{"move", "forward", "as_const", "addressof", "move_if_noexcept"};
    std::string name = fd.getNameAsString();
    if (!isa<CXXMethodDecl>(&fd) && casts.contains(name)) return true;
    // Iteratorernas fria operatorer (==, !=, -, <) i __gnu_cxx och std.
    if (fd.isOverloadedOperator() && !isa<CXXMethodDecl>(&fd))
      return std::ranges::all_of(c->arguments(), [&](const Expr* a) {
        return iteratorType(a->getType()) || a->getType()->isIntegralOrEnumerationType();
      });
    const auto* md = dyn_cast<CXXMethodDecl>(&fd);
    if (md == nullptr) return false;
    const CXXRecordDecl* rd = md->getParent();
    if (rd->getNameAsString().find("iterator") != std::string::npos) return true;
    static const std::set<std::string> sequences{"vector", "basic_string", "basic_string_view", "span", "array",
                                                 "optional", "unique_ptr"};
    if (!sequences.contains(rd->getNameAsString())) return false;
    if (isa<CXXConversionDecl>(md)) return md->getReturnType()->isBooleanType();
    static const std::set<std::string> observers{
        "size",  "empty", "length", "capacity", "max_size", "operator[]", "at",   "front",     "back",
        "begin", "end",   "cbegin", "cend",     "rbegin",   "rend",       "data", "has_value", "value",
        "operator*", "operator->", "get"};
    return observers.contains(name);
  }

  static bool iteratorType(QualType t) {
    const CXXRecordDecl* rd = t.getNonReferenceType()->getAsCXXRecordDecl();
    return rd != nullptr && rd->getNameAsString().find("iterator") != std::string::npos;
  }

  bool wholeAll(const std::vector<const Expr*>& operands) {
    for (const Expr* e : operands) whole(e->getType());
    return true;
  }

  void whole(QualType t, unsigned depth = 0) {
    if (t.isNull() || depth > 32) return;
    t = t.getNonReferenceType().getCanonicalType().getUnqualifiedType();
    if (const auto* p = t->getAs<PointerType>()) return whole(p->getPointeeType(), depth + 1);
    if (const auto* a = dyn_cast<ArrayType>(t.getTypePtr())) return whole(a->getElementType(), depth + 1);
    if (!wholeTypes_.insert(t.getTypePtr()).second) return;
    const CXXRecordDecl* rd = t->getAsCXXRecordDecl();
    if (rd == nullptr || !rd->hasDefinition()) return;
    rd = rd->getDefinition();
    invariantsOf(t);
    if (const auto* spec = dyn_cast<ClassTemplateSpecializationDecl>(rd))
      for (QualType a : typeArguments(*spec)) whole(a, depth + 1);  // a pack too: std::tuple<A, B>
    // libstdc++:s egna fält är inte porks modell; mallargumenten räcker.
    if (pork::library::systemDeclaration(*rd)) return;
    if (rd->isLambda()) {  // fångsterna läses i kroppen, som analyseras
      if (const CXXMethodDecl* op = rd->getLambdaCallOperator()) function(op);
      return;
    }
    for (const CXXBaseSpecifier& b : rd->bases()) whole(b.getType(), depth + 1);
    for (const FieldDecl* f : rd->fields()) {
      fields_.insert(f);
      whole(f->getType(), depth + 1);
    }
  }

  bool invariantsOf(QualType t, unsigned depth = 0);
  std::map<std::pair<const Type*, unsigned>, bool> invariantReads_;

  std::vector<const FunctionDecl*> todo_;
  std::set<const FunctionDecl*> done_;
  std::set<const Type*> wholeTypes_;
  std::set<const FieldDecl*> fields_;
};

struct TranslationSignature;
struct TranslationHarness;

// SLV-232: the period of a std::chrono::duration as a reduced fraction, and
// a duration's (or time_point's) count type with its period.
struct ChronoRatio {
  std::int64_t num;
  std::int64_t den;
};
struct ChronoInfo {
  QualType rep;
  ChronoRatio period;
};

class Translator {
 public:
  Translator(const FunctionDecl& fd, const TranslateOptions& options, const std::set<unsigned>& nonNullParams)
      : fd_(fd), ctx_(fd.getASTContext()), sm_(ctx_.getSourceManager()), options_(options),
        nonNullParams_(nonNullParams) {}

  // Coordinates translation of one function.
  std::expected<CFunction, std::string> run();
  bool declaresExit() const { return declaredExit_.has_value(); }

 private:

  // constPointer: *this i en const-metod på en klass som innehåller en
  // std::string (SLV-59), en pekare som inte skriver.
  enum class Self { none, value, pointer, constPointer };
  bool selfIsPointer() const { return self_ == Self::pointer || self_ == Self::constPointer; }
  static std::string forAll(const std::string& k, const std::string& limit, const std::string& cond);
  std::optional<std::string> sameValue(QualType t, const std::string& a, const std::string& b, bool compare);
  bool oracleLeaves(QualType t, const std::string& path, const std::string& a, const std::string& b, bool output,
                    std::vector<OracleLeaf>& out);
  std::string orderHarness(const TranslationHarness& frame);
  struct Cond {
    std::string line, text, what;
    bool inside = false;  // an invariant of the objects inside an input (SLV-19)
    // Alternate call using the immediately preceding nested invariant result.
    std::string withInside{};
  };
  bool reusableInside(const CXXMethodDecl& inv);
  static std::string invariantChecks(const std::vector<Cond>& conditions, bool assume, bool location);
  bool binaryFloat(QualType t) const;
  std::expected<void, std::string> buildHarness(const TranslationSignature&, TranslationHarness&);
  void buildOracle(const TranslationSignature&, const TranslationHarness&);
  void buildComparison(const TranslationSignature&, const TranslationHarness&, const std::vector<Cond>&,
                       const std::string& proofConditionText);
  void buildRounds();  // DIA-8
  // run() in stages (TranslatorRun.cpp). What the stages share.
  struct RunState {
    const CXXConstructorDecl* ctor = nullptr;  // SLV-39
    unsigned harnessBounds = 0;                // inputBounds_ after the harness
    std::vector<Cond> pre;           // preconditions, the type invariants first
    std::size_t invariantsAt = 0;    // how many of pre are type invariants
    std::vector<Cond> invPost;       // type invariants on exit
    std::vector<Postcondition> posts;
    std::vector<const Expr*> unchanged;  // PORK_UNCHANGED (SLV-49)
    std::string proofConditionText;      // PORK_PROVED_FOR
    std::vector<const Stmt*> stmts;      // the body's statements
    std::size_t first = 0;               // the first after the contract
    SourceLocation bodyEnd;
    // The saved values: all of them at the start of the body, the PORK_OLD
    // ones and the PORK_UNCHANGED ones apart for the contract (SLV-49, SLV-51).
    std::string old, savedOlds;
    struct Kept {
      std::string type, name, text, what;
    };
    std::vector<Kept> kept;
    std::string body;   // the translated body
    std::string where;  // the function's line
    std::string gated;  // PORK_PROVED_FOR, for a root proof or a probe
    std::string holds;  // the precondition as a predicate (SLV-125)
    std::string goldQuery, candidate, equalResults;  // Gold
    std::string exitGuardQuery;  // GLD-8
  };
  std::expected<void, std::string> prepareRun();
  std::expected<void, std::string> readContractPrologue(RunState& s);
  std::expected<void, std::string> addTypeInvariants(RunState& s, const TranslationSignature& signature);
  std::expected<void, std::string> addInheritedPreconditions(RunState& s);
  std::expected<void, std::string> addSavedValues(RunState& s);
  Text translateBody(RunState& s);
  std::string exitDefinition(const RunState& s);
  std::string defineFunction(const RunState& s, const TranslationHarness& frame, const std::string& name, bool assume);
  void buildDefinition(RunState& s, const TranslationHarness& frame);
  Text contractText(RunState& s, const TranslationHarness& frame);
  std::string lambdaCopies(std::string& text, bool assumed) const;
  std::expected<void, std::string> buildContract(RunState& s, const TranslationHarness& frame);
  std::expected<void, std::string> buildInterfacePredicates(const RunState& s, const TranslationHarness& frame);
  std::expected<void, std::string> buildLiskovProofs(const RunState& s, const TranslationHarness& frame);
  std::expected<void, std::string> buildEntries(const RunState& s, TranslationHarness& frame);
  void addBoundDecls();
  void findBoundCandidates(const RunState& s);
  void buildSatisfiable(const RunState& s, const TranslationHarness& frame);
  std::optional<std::string> variableArrayPointerUse();  // STN-254
  Text cType(QualType t);
  // SLV-255 (TranslatorSimd.cpp): vector values as structs of lanes.
  Text simdType(const VectorType& v);
  std::optional<Text> simdExpr(const Expr* e);
  Text intrinsicInline(const CallExpr& c);
  Text vectorLoad(const CallExpr& c, const MemoryIntrinsic& m);  // SLV-262
  Text vectorStore(const CallExpr& c, const MemoryIntrinsic& m);  // SLV-262
  Text vectorRange(const VectorPlace& place, std::uint64_t count, const std::string& what, std::string& at);
  std::vector<std::string> intrinsicStack_;  // the intrinsics being inlined, outermost first
  void simdWrap64();
  Text simdWrap(BinaryOperatorKind op, QualType et, const std::string& a, const std::string& b);
  Text simdLane(BinaryOperatorKind op, QualType et, QualType rt, const std::string& a, const std::string& b,
                std::string& checks);
  Text simdBinary(BinaryOperatorKind op, QualType lt, QualType bt, QualType rt, const std::string& a,
                  const std::string& b);
  template <typename F>
  Text simdMap(const VectorType& from, const VectorType& to, const std::string& x, F f);
  const ConstantArrayType* ownedArray(QualType t) const;
  std::pair<std::string, std::string> revLength(const Expr* container, const std::string& o) const;
  Text checkedIndex(const Expr* idx, const llvm::APInt& size, const std::string& message, const std::string& thrown = "");
  Text arrayCall(const CallExpr& c, const CXXMethodDecl& md, const Expr* object, unsigned first);
  Text bitsetCall(const CallExpr& c, const CXXMethodDecl& md, const Expr* object, unsigned first);
  Text swapPaths(const Expr* a, const Expr* b, const std::string& what);
  std::optional<Text> arrayFunction(const CallExpr& c, const FunctionDecl& callee);
  std::optional<Text> exchangeFunction(const CallExpr& c, const FunctionDecl& callee);
  Text arrayCompare(const Expr* a, const Expr* b, const ConstantArrayType& at, bool order);
  std::optional<Text> arrayRelational(const CXXRewrittenBinaryOperator& rw);
  Text arrayStruct(const ConstantArrayType& at);
  Text positionElement(const array_positions::Position& p, const std::string& index);
  std::optional<array_positions::Position> readPosition(const Expr* e);
  Text subscript(const ArraySubscriptExpr& s);
  Text vlaStruct(QualType element);  // STN-254: {size, data} for a pointer to an array of variable length
  QualType assocValue(const ClassTemplateSpecializationDecl& spec);
  QualType assocKey(const ClassTemplateSpecializationDecl& spec) { return spec.getTemplateArgs()[0].getAsType(); }
  std::string assocName(const ClassTemplateSpecializationDecl& spec) { return "std::" + spec.getName().str(); }
  std::string assocKeyAt(const ClassTemplateSpecializationDecl& spec, const std::string& slot);
  Text keyLess(QualType k, const std::string& a, const std::string& b);
  Text keyEq(QualType k, const std::string& a, const std::string& b);
  // SLV-139: a class key of an unordered container, compared by its own
  // operator== and hashed by the program's std::hash<K>.
  const FunctionDecl* keyEqualOperator(QualType k) const;
  bool readsKey(QualType param, QualType k) const;
  std::optional<std::string> memberwiseEq(QualType k, const std::string& a, const std::string& b);
  const CXXMethodDecl* keyHashOperator(const ClassTemplateSpecializationDecl& spec) const;
  Text keyMethodCall(const FunctionDecl& fd, const std::string& self, const std::vector<std::string>& args);
  std::optional<Text> stdHashCall(const CallExpr& c, const FunctionDecl& callee, const Expr* object, unsigned first);
  Text assocStruct(const ClassTemplateSpecializationDecl& spec);
  // SLV-36: declarations outside the input loops and the maximum
  // number of visits to a binding site inside all enclosing loops.
  struct InputStorage {
    std::string& declarations;
    std::string capacity;
    InputStorage elements(const std::string& n) const {
      return {declarations, capacity.empty() ? n : capacity + " * " + n};
    }
  };
  std::string assocValid(const ClassTemplateSpecializationDecl& spec, const std::string& path,
                         const InputStorage& storage);
  std::string assocGrowMessage(const ClassTemplateSpecializationDecl& spec) const;
  Text assocPlace(const ClassTemplateSpecializationDecl& spec, const std::string& o, const std::string& key,
                  const std::function<Text(const std::string&)>& init, const std::string& insertedVar);
  Text assocAdd(const ClassTemplateSpecializationDecl& spec, const std::string& o, const std::string& key,
                const std::function<Text(const std::string&)>& init);
  Text assocFill(const ClassTemplateSpecializationDecl& spec, const std::string& slot, const std::string& key,
                 const std::string& mapped);
  Text assocArg(const Expr* e, QualType t);
  Text assocCall(const CallExpr& c, const CXXMethodDecl& md, const Expr* object, unsigned first,
                 const ClassTemplateSpecializationDecl& spec, const std::string& slotResult = {});

  // In TranslatorOwners.cpp: std::unique_ptr, owning pointer fields, shared owners, pair and tuple, records, optional
  // and expected.
  bool runsUserDestructor(QualType t, std::set<const CXXRecordDecl*>& seen);
  bool destroys(QualType t);
  bool userMove(QualType t, int depth = 0);
  bool userAssign(QualType t, int depth = 0);
  const CXXDestructorDecl* directDestructor(QualType t, bool exactType = false);
  bool calleeDestroys(QualType t);
  bool vectorOwner(QualType t);
  Text ownerMovedIn(const Expr* arg, QualType vt, const std::string& container);
  const FieldDecl* releasedField(const FunctionDecl& fd);
  Text releaseConsumed(const Expr* arg);
  std::optional<std::string> memberDestruction(QualType t, const std::string& self, int depth = 0,
                                               bool exactType = false);
  bool calleeDestroysArgument(const Expr* call, unsigned i);
  const Expr* elidedTemporary(const Expr* init, QualType target);
  void throwOnlyCallees(const Stmt* body);
  std::optional<std::string> unsupportedDestruction(const Stmt* s);
  std::string destructorCall(const CXXDestructorDecl& d, const std::string& self);
  Text ownedDestruction(QualType t, const std::string& o);
  std::string check(const std::string& cond, const std::string& msg, const std::string& thrown = "",
                    const CXXRecordDecl* thrownClass = nullptr);
  static std::vector<std::string> stdExceptionChain(const std::string& e);
  std::optional<std::string> catchJump(const std::string& thrown, const CXXRecordDecl* thrownClass);
  std::string destroyFrom(std::size_t depth) const;
  std::optional<std::string> destroysInStd(const CallExpr& c, const FunctionDecl& callee);
  bool destroysOnAssign(QualType t);
  const FieldDecl* owningField(const Expr* e);
  Text ownedStruct(const FieldDecl& f);
  std::string ownedDeref(const std::string& o, const FieldDecl& f);
  Text ownedValue(const FieldDecl& f, const Expr* e);
  Text newValue(const CXXNewExpr& n, QualType t);
  bool localOwned(const Expr* e) const;  // SLV-242
  Text localNew(const CXXNewExpr& n);
  Text localDelete(const CXXDeleteExpr& d);
  std::string localArrayLength();  // SLV-242: local array owners
  Text localArrayNew(const CXXNewExpr& n, QualType t);
  Text localArrayStorage(const CXXNewExpr& n);
  Text localArrayElement(const ArraySubscriptExpr& a);
  bool localArrayOwned(const Expr* base) const;
  // SLV-259 (--heap): the counter statements for a request of `bytes`, or
  // of `count` elements of `element`, which `at` makes, and for a release.
  // Empty without --heap. heapCounted_ holds what was counted; the rest
  // is CFunction::heapUncounted.
  std::string heapRequest(const Expr& at, const std::string& bytes);
  std::string heapArrayRequest(const Expr& at, const std::string& count, QualType element);
  std::string heapRelease(const std::string& bytes);
  std::string heapArrayRelease(const std::string& count, QualType element);
  std::string heapBytes(QualType t) const;
  void heapDecls();
  void heapEntry(const std::string& harness);
  void findUncountedRequests();
  std::set<const Expr*> heapCounted_;
  // SLV-259: the ghost capacity of a std::vector of scalar elements, as
  // a field of its struct in a heap query, and the counting of a call of
  // push_back, emplace_back or reserve on a path to one (empty otherwise).
  std::string heapVectorField(const ClassTemplateSpecializationDecl& spec);
  Text heapVectorCall(const CallExpr& c, const std::string& member, const Expr* object, unsigned first,
                      const ClassTemplateSpecializationDecl& spec);
  // The same for a std::string the function builds; for one it did not,
  // CFunction::heapUncounted names it.
  Text heapStringCall(const CallExpr& c, const std::string& member, const Expr* object, unsigned first,
                      const ClassTemplateSpecializationDecl& spec);
  Text heapStringBuilt(const CXXConstructExpr& c, const ClassTemplateSpecializationDecl& spec,
                       const StringLiteral& lit, const std::string& value);
  std::string heapSite(const std::string& what, SourceLocation at) const;
  bool unusedPointer(const FieldDecl* f);
  bool observedPointer(const FieldDecl* f);
  bool observedPointee(QualType pointer, bool writable = false);
  bool holdsPart(QualType outer, QualType inner, int depth);
  Text writablePointerAlias(QualType root, const std::string& name);
  std::map<const FieldDecl*, std::string> aliasedPointers_;  // SLV-201: placeholders, with why
  const FieldDecl* observedPointerRead(const Expr* e);
  const FieldDecl* observedElementRead(const Expr* e);
  Text observedElementDeref(const Expr* e);
  Text observedPointerType(const FieldDecl& f);
  Text observedPointerType(QualType pointer);
  std::string observedPointerInput(QualType pointer, const std::string& field);
  Text observedPointerValue(const FieldDecl& f, const Expr* e);
  Text observedPointerValue(const std::string& name, const Expr* e);
  bool addressOfCopy(const Expr* e);
  static bool sharedSpec(QualType t);
  // SLV-118: a local std::shared_ptr or std::weak_ptr (TranslatorShared.cpp).
  static const ClassTemplateSpecializationDecl* sharedOwnerSpec(QualType t);
  static QualType sharedPointee(const ClassTemplateSpecializationDecl& spec);
  std::optional<std::string> sharedOwnerProblem(QualType t);
  bool plainShared(QualType t);
  bool exposesShared(QualType t);
  Text sharedStruct(const ClassTemplateSpecializationDecl& spec);
  static std::string sharedDeref(const std::string& o, const std::string& member);
  Text sharedFrom(const Expr* x, const std::string& ct, QualType to);
  Text sharedConstruct(const CXXConstructExpr& c);
  Text sharedCall(const CallExpr& c, const CXXMethodDecl& md, const Expr* object, unsigned first);
  std::optional<Text> sharedFunction(const CallExpr& c, const FunctionDecl& callee);
  Text sharedAlive(const CallExpr& c, const std::string& w, QualType pointee);
  bool holdsShared(QualType t);
  static bool functionMember(const FieldDecl* f);
  bool holdsFunctionMember(QualType t);
  std::optional<std::string> sharedLifetime();
  // SLV-185: std::valarray, only as local variables used through members.
  std::optional<std::string> valarrayUse();
  Text valarrayConstruct(const CXXConstructExpr& c, const ClassTemplateSpecializationDecl& spec);
  Text valarrayExpr(const Expr* e, const ClassTemplateSpecializationDecl& spec);
  Text valarrayCall(const CallExpr& c, const CXXMethodDecl& md, const Expr* object, unsigned first);
  // SLV-186: a flat container only through members without iterators.
  std::optional<std::string> flatUse();
  // The associative container a member call is made on: the class of the
  // member, or for a member of a flat container's base the object's type.
  const ClassTemplateSpecializationDecl* assocOfMember(const CXXMethodDecl& md, const Expr* object);
  // The object without its conversion to a flat container's base.
  static const Expr* flatObject(const CXXMethodDecl& md, const Expr* object);
  // SLV-187: std::initializer_list only as a local read through its members.
  std::optional<std::string> initListUse();
  std::optional<std::string> concurrentTask();
  // SLV-159: a local std::future from std::async, translated as the call.
  struct Task {
    const Expr* start;               // std::async(...) or the std::jthread's constructor
    std::vector<const Expr*> args;   // start's arguments
    const FunctionDecl* callee;      // the function the task runs
    unsigned first;                  // index of the callee among args
    bool thread;                     // a std::jthread, not a std::future
    const LambdaExpr* lambda = nullptr;  // a lambda expression as the task (callee: its call operator)
    bool token = false;                  // f takes the std::jthread's std::stop_token first
    bool always = true;    // runs for sure: a thread, or std::launch::async
    bool deferred = false;  // std::launch::deferred: runs only at get() or wait()
    bool writes = false;    // writes through a reference, a std::span or a capture
    // Whether the task ran is then unknown in C (SLV-159).
    bool mayNotRun() const { return !always && writes; }
  };
  std::optional<std::string> taskForm(Task& task) const;
  const CallExpr* asyncCall(const Expr* e) const;
  const CXXConstructExpr* threadStart(const VarDecl& vd) const;
  const Task* taskStart(const Stmt* s) const;
  const CXXMemberCallExpr* taskQuery(const Stmt* s) const;
  Text taskLocal(const VarDecl& vd, const Task& task);
  Text taskCall(const Task& task);
  Text taskElement(const Task& task);
  std::string stopSeen();
  bool stopState(const ParmVarDecl& p) const;
  const ClassTemplateSpecializationDecl* taskVectorSpec(QualType t) const;
  bool overTaskVector(const CXXForRangeStmt& rf) const;
  const VarDecl* taskVectorOf(const CXXMemberCallExpr& mc) const;
  Text taskMemberCall(const CXXMemberCallExpr& c);
  std::string unusedPointerStruct();
  const FieldDecl* unusedPointerRead(const Expr* e);
  Text unusedPointerId(const Expr* e);
  bool nullConstant(const Expr* e);
  Text unusedPointerUse(const FieldDecl& f);
  Text fieldInit(const FieldDecl& f, const Expr* e);
  Text uniqueStruct(const ClassTemplateSpecializationDecl& spec);
  static const CXXRecordDecl* polymorphicPointee(QualType t);
  Text polymorphicOwnerFrom(const Expr* x, const std::string& ct);
  Text polymorphicReceiver(const Expr* object);
  // SLV-190: a local owner whose object is a D for its whole life (made by
  // std::make_unique<D> and used only for dispatching calls and tests).
  struct KnownDynamic {
    const CXXRecordDecl* type = nullptr;
    std::string object;  // the C variable that holds the D
  };
  const CallExpr* knownDynamicMake(const VarDecl& vd) const;
  Text polymorphicObject(const CallExpr& c, const FunctionDecl& callee, const std::string& var);
  std::optional<Text> knownDynamicCall(const CallExpr& c, const CXXMethodDecl& md, const Expr* object,
                                       unsigned first);
  std::map<const VarDecl*, KnownDynamic> knownDynamic_;
  static constexpr const char* kUniqueArray = "std::unique_ptr<T[]>";
  static const Type* uniqueArrayElement(const ClassTemplateSpecializationDecl& spec);
  Text uniqueArrayStruct(const ClassTemplateSpecializationDecl& spec);
  Text uniqueArrayIndex(const std::string& o, const Expr* index);
  Text uniqueArrayMake(const CallExpr& c, QualType elem);
  bool hasUniqueParts(QualType t, int depth = 0);
  Text clearMoved(QualType t, const std::string& path, int depth = 0);
  const Expr* movedPath(const Expr* arg);
  Text movedValue(const Expr* arg);
  static std::string uniqueDeref(const std::string& o, const std::string& member);
  Text uniqueFrom(const Expr* x);
  Text uniqueConstruct(const CXXConstructExpr& c);
  Text uniqueCall(const CallExpr& c, const CXXMethodDecl& md, const Expr* object, unsigned first);
  std::optional<Text> uniqueFunction(const CallExpr& c, const FunctionDecl& callee);
  Text indirectStruct(const ClassTemplateSpecializationDecl& spec);
  static std::string indirectDeref(const std::string& o, const std::string& member);
  Text indirectConstruct(const CXXConstructExpr& c);
  Text indirectCall(const CallExpr& c, const CXXMethodDecl& md, const Expr* object, unsigned first);
  std::optional<Text> indirectFunction(const CallExpr& c, const FunctionDecl& callee);
  Text tupleStruct(const ClassTemplateSpecializationDecl& spec);
  Text tupleOf(QualType t, const std::vector<const Expr*>& args);
  Text tupleConstruct(const CXXConstructExpr& c, const ClassTemplateSpecializationDecl& spec);
  std::optional<std::size_t> tupleIndex(const FunctionDecl& callee, const ClassTemplateSpecializationDecl& spec);
  Text elementEq(QualType t, const std::string& a, const std::string& b);
  Text elementOrder(QualType t, const std::string& a, const std::string& b);
  std::optional<Text> tupleFunction(const CallExpr& c, const FunctionDecl& callee);
  std::optional<Text> tupleRelational(const CXXRewrittenBinaryOperator& rw);
  Text tupleCall(const CallExpr& c, const CXXMethodDecl& md, const Expr* object, unsigned first);
  Text record(const CXXRecordDecl& decl);
  Text cRecord(const RecordDecl& rd);
  std::optional<std::string> baseConstructorProblem(const CXXRecordDecl& rd);
  Text optionalStruct(const ClassTemplateSpecializationDecl& spec);
  std::string optionalDeref(const std::string& o, const std::string& member);
  std::string optionalCheck(const std::string& cond, const std::string& member);
  static std::string optionalHelper(const std::string& structName);
  Text optionalPayload(const Expr* arg, QualType valueType);
  Text convertedTo(const Expr* arg, QualType to);
  QualType arithmeticCommon(QualType a, QualType b) const;
  Text convertedValue(QualType from, QualType to, const std::string& x, const Expr* constant = nullptr,
                      bool accumulated = false);
  Text optionalConstruct(const CXXConstructExpr& c, const ClassTemplateSpecializationDecl& spec);
  Text objectExpr(const Expr* object);
  QualType objectType(const Expr* object);
  static QualType expectedValue(const ClassTemplateSpecializationDecl& spec);
  static QualType expectedError(const ClassTemplateSpecializationDecl& spec);
  Text expectedStruct(const ClassTemplateSpecializationDecl& spec);
  Text unexpectedStruct(const ClassTemplateSpecializationDecl& spec);
  Text unexpectedConstruct(const CXXConstructExpr& c, const ClassTemplateSpecializationDecl& spec);
  Text expectedConstruct(const CXXConstructExpr& c, const ClassTemplateSpecializationDecl& spec);
  Text expectedConverted(const Expr* from, const ClassTemplateSpecializationDecl& to);
  Text expectedCall(const CallExpr& c, const CXXMethodDecl& md, const Expr* object, unsigned first,
                    const ClassTemplateSpecializationDecl& spec);
  Text optionalCall(const CallExpr& c, const CXXMethodDecl& md, const Expr* object, unsigned first,
                    const ClassTemplateSpecializationDecl& spec);

  // --- std::vector<T> ---------------------------------------------------------
  // SLV-85: kapaciteten (plats i modellen) och största storleken för indata.
  unsigned capacity() const { return options_.vectorBound + options_.vectorGrowth; }

  // the bounds are macros in the C text (boundsDecl), so that the core
  // can prove the same program again with larger ones (CFunction::widePrefix).
  //
  // SLV-130: an array of the model has PORK_CAP elements (arrayCap); every
  // comparison and loop limit with the capacity is PORK_LIM, which is
  // PORK_CAP in model A and no limit in model B. A loop that model A stops at
  // the capacity then runs to the true size in model B, and the prover's
  // loop bound, a finding of the model, stops it instead.
  std::string bound() const { return "PORK_LIM"; }
  static std::string arrayCap() { return "PORK_CAP"; }

  // In TranslatorVectors.cpp: std::vector, strings, span.
  std::string inputBound(bool modelBVector = false);
  static std::string seqArray(const ClassTemplateSpecializationDecl& spec);
  std::string seqLimit(const ClassTemplateSpecializationDecl& spec) const;
  std::string inplaceGrow(const ClassTemplateSpecializationDecl& spec, const std::string& cond,
                          const std::string& member);
  static bool modelBVector(const ClassTemplateSpecializationDecl& spec);
  bool mentionsVector(QualType t, int depth = 0) const;
  const ParmVarDecl* modelBParam(const Expr* e) const;
  std::vector<std::string> divisorParams();
  bool modelBFits() const;
  bool modelBHolder(QualType t) const;
  // SLV-130: a std::span<const T> parameter of integers used in place has
  // model B too (its data an object of exactly size elements).
  bool modelBSpan(const ParmVarDecl& p) const;
  void needModelB();
  Text pathStruct();
  Text vectorStruct(const ClassTemplateSpecializationDecl& spec);
  Text stringLiteral(const ClassTemplateSpecializationDecl& spec, const StringLiteral& lit);
  Text stringArg(const ClassTemplateSpecializationDecl& spec, const Expr* e);
  Text stringAppend(const ClassTemplateSpecializationDecl& spec, const std::string& o, const std::string& x);
  void needStringHelpers();
  Text seqDecl(const Expr* e, const ClassTemplateSpecializationDecl* spec, QualType viewType, const std::string& var);
  std::optional<Text> compareCall(const CallExpr& c, const Expr* object, unsigned first,
                                  const ClassTemplateSpecializationDecl* spec);
  std::optional<Text> searchCall(const CallExpr& c, const CXXMethodDecl& md, const Expr* object, unsigned first,
                                 const ClassTemplateSpecializationDecl* spec);
  Text stringSubstr(const CallExpr& c, const Expr* object, unsigned first, const ClassTemplateSpecializationDecl& spec);
  Text substrValue(const std::string& name, const std::string& z, const std::string& o, const std::string& pos,
                   const std::string& count, const std::string& message);
  Text seqOrder(OverloadedOperatorKind op, const std::string& ct, const std::string& x, const std::string& y);
  Text stringReplace(const ClassTemplateSpecializationDecl& spec, const Expr* object, const std::string& pos,
                     const std::string& cnt, const std::string& x, const std::string& member);
  Text stringFilled(const ClassTemplateSpecializationDecl& spec, const Expr* n, const Expr* ch);
  Text stringIterReplace(const CallExpr& c, const Expr* object, const ClassTemplateSpecializationDecl& spec);
  Text replacement(const ClassTemplateSpecializationDecl& spec, const CallExpr& c, unsigned from, unsigned to);
  Text literalPrefix(const ClassTemplateSpecializationDecl& spec, const StringLiteral& lit, const Expr* n);
  const Expr* cStringOf(const Expr* e);
  Text stringFromCString(const ClassTemplateSpecializationDecl& spec, const Expr* str, const Expr* n);
  Text stringFromCPointer(const ClassTemplateSpecializationDecl& spec, const Expr* p);
  Text iterString(const ClassTemplateSpecializationDecl& spec, const Expr* j1, const Expr* j2);
  bool reservedInFunction(const Expr* object) const;
  Text stringCall(const CallExpr& c, const CXXMethodDecl& md, const Expr* object, unsigned first,
                  const ClassTemplateSpecializationDecl& spec);
  std::optional<Text> listConstruct(const CXXConstructExpr& c, const ClassTemplateSpecializationDecl& spec);
  std::optional<Text> assocListConstruct(const CXXConstructExpr& c);
  Text listSequence(const InitListExpr& lst, QualType type, const ClassTemplateSpecializationDecl& spec);
  std::optional<Text> countConstruct(const CXXConstructExpr& c, const ClassTemplateSpecializationDecl& spec);
  std::optional<Text> orderingFunction(const CallExpr& c);
  std::optional<Text> stringFunction(const CallExpr& c);
  std::optional<Text> sequenceEquality(const CallExpr& c);
  Text valueInit(QualType t);
  Text spanStruct(const ClassTemplateSpecializationDecl& spec);
  static std::string spanMessage(const std::string& op);

  // Metoder på en span (SLV-96): en parameter eller lokal är en väg; annars (ett
  // anropsresultat, `s.subspan(1)[0]`) en kopia i en statement expression.
  // subspan/first/last ger en ny {size, data} med förvillkoren i [span.sub].
  bool innerPart_ = false;
  const Expr* largeArraySpan(const Expr* object, uint64_t& n) const;
  Text spanCall(const CallExpr& c, const CXXMethodDecl& md, const Expr* object, unsigned first);
  Text spanFrom(QualType spanType, const Expr* src);

  // In TranslatorContracts.cpp. A PRE also records bounds after translation.
  using PostNames = std::map<const ValueDecl*, std::string>;
  enum class ContractUse { expression, precondition };
  enum class PostUse { check, assume };
  Text contractExpr(const Expr* e, ContractUse use = ContractUse::expression);
  Text postText(const std::vector<Postcondition>& posts, const std::string& result,
                PostUse use, PostNames names = {});

  // In TranslatorViews.cpp: std::string_view, vector elements, priority_queue, variant, lambdas.
  Text viewStruct(const ClassTemplateSpecializationDecl& spec);
  static std::string viewMessage(const std::string& op, const std::string& cond);
  Text viewLiteral(QualType viewType, const StringLiteral& lit);
  Text countedLiteral(QualType type, const StringLiteral& lit, const Expr* count, bool view);
  Text literalArray(const StringLiteral& lit, const FunctionDecl* owner = nullptr);
  std::optional<std::string> viewSourceProblem(const Expr* e) const;
  bool cStringPointer(QualType t) const;
  Text viewFromCString(QualType viewType, const Expr* arg);
  bool cStringParameter(const ParmVarDecl& p) const;
  bool viewStaysWithCopy(const VarDecl& r) const;
  Text viewFromString(QualType viewType, const Expr* object);
  Text viewConstruct(const CXXConstructExpr& c);
  Text stringFromView(QualType stringType, const Expr* view);
  Text viewCall(const CallExpr& c, const CXXMethodDecl& md, const Expr* object, unsigned first);
  std::optional<Text> viewFunction(const CallExpr& c);
  std::optional<std::string> tooLarge(const std::string& seq, std::uint64_t count, SourceLocation at) const;
  std::optional<std::string> tooLarge(const std::string& seq, const Expr* n) const;
  std::string vectorGrowMessage(const std::string& seq = "std::vector") const;
  static std::string vectorMessage(const std::string& seq, const std::string& op);
  Text vectorElement(const std::string& seq, const std::string& member, const std::string& o, bool path,
                     const std::string& index, const std::string& helper);

  // SLV-103: std::priority_queue<T, std::vector<T>, Compare> är vektorns
  // struct ({ size, data[N] }), elementen i den ordning de kom. top() är ett
  // största element enligt jämföraren (det första av dem; vilket av flera
  // lika som C++ ger är ospecificerat men de är lika i ordningen), pop() tar
  // bort det genom att flytta det sista elementet dit. Ingen heap: bara
  // värdena och storleken syns utåt. Jämföraren: std::less eller
  // std::greater (<T>, <>, std::ranges::) på heltal, enum och std::pair av
  // dem; annat avböjs.
  struct QueueOrder {
    QualType element;
    bool greater;
  };
  Text queueOrderLess(QualType t, const std::string& a, const std::string& b);
  std::expected<QueueOrder, std::string> queueOrder(const ClassTemplateSpecializationDecl& spec);
  Text priorityQueueStruct(const ClassTemplateSpecializationDecl& spec);
  Text adaptorCall(const CallExpr& c, const CXXMethodDecl& md, const Expr* object, unsigned first);
  Text priorityQueueCall(const CallExpr& c, const CXXMethodDecl& md, const Expr* object, unsigned first,
                         const ClassTemplateSpecializationDecl& spec);
  Text vectorCall(const CallExpr& c, const CXXMethodDecl& md, const Expr* object, unsigned first,
                  const ClassTemplateSpecializationDecl& spec, const std::string* as = nullptr);
  Text vectorCallModel(const CallExpr& c, const CXXMethodDecl& md, const Expr* object, unsigned first,
                       const ClassTemplateSpecializationDecl& spec, const std::string* as);
  // SLV-147: std::inplace_vector: its capacity checked before the sequence model.
  Text inplaceCall(const CallExpr& c, const CXXMethodDecl& md, const Expr* object, unsigned first,
                   const ClassTemplateSpecializationDecl& spec, std::uint64_t cap);
  Text variantStruct(const ClassTemplateSpecializationDecl& spec);
  // SLV-254: scalar unions of the program (TranslatorUnions.cpp).
  const RecordDecl* programUnion(QualType t) const;
  const RecordDecl* unionOf(const MemberExpr& m) const;
  Text unionStruct(const RecordDecl& rd);
  const MemberExpr* unionAccess(const Expr* e) const;
  std::optional<Text> unionStore(const Expr* lhs, const Expr* rhs);
  std::optional<Text> unionMember(const MemberExpr& m);
  Text unionValue(const RecordDecl& u, const FieldDecl& f, const std::string& v);
  Text unionDefault(const RecordDecl& u);
  std::optional<Text> unionList(const InitListExpr& il);
  std::string unionValid(const RecordDecl& u, const std::string& path, const InputStorage& storage);
  Text activeTest(const Expr& member);
  // C (SLV-254 (f) to (m)).
  struct CUnionPlace {
    std::string slot, pointer, offset, type, setup;
    const FieldDecl* member = nullptr;
    std::vector<unsigned> bytes, bools;
    std::size_t size = 0;
    std::vector<const FieldDecl*> members;
  };
  bool cUnion(const RecordDecl& u) const;
  std::size_t unionSize(const RecordDecl& u) const;
  std::optional<std::vector<unsigned>> valueBytes(QualType t) const;
  std::vector<unsigned> boolBytes(QualType t) const;
  Text cZero(QualType t);
  Text cUnionMember(const MemberExpr& m);
  std::expected<CUnionPlace, std::string> cUnionPlace(const MemberExpr& m, const Expr* x);
  std::string cUnionReadChecks(const CUnionPlace& p);
  std::string cUnionWrites(const CUnionPlace& p, bool whole);
  std::optional<Text> cUnionRead(const CastExpr& c);
  Text cUnionStore(const MemberExpr& m, const Expr* lhs, const Expr* rhs);
  std::optional<Text> cUnionUpdate(const Expr* e);
  std::map<const MemberExpr*, std::string> cUnionSlot_;
  std::map<const Expr*, std::string> exprOverrides_;
  std::set<const Expr*> updating_;
  // The union accesses whose part a plain assignment stores to (SLV-254 (b)).
  std::set<const MemberExpr*> partStores_;
  std::expected<std::size_t, std::string> altIndex(const ClassTemplateSpecializationDecl& spec, QualType t);
  Text variantOf(const ClassTemplateSpecializationDecl& spec, std::size_t k, const std::string& value);
  Text variantDefault(const ClassTemplateSpecializationDecl& spec);
  std::string variantAlt(const std::string& v, std::size_t k, const std::string& what);
  std::optional<Text> variantFunction(const CallExpr& c, const FunctionDecl& callee);
  std::optional<Text> getIfTest(const Expr* e);
  Text variantCall(const CallExpr& c, const CXXMethodDecl& md, const Expr* object, unsigned first,
                   const ClassTemplateSpecializationDecl& spec);
  std::optional<Text> optionalCompare(const CallExpr& c, const FunctionDecl& callee);
  std::optional<Text> expectedCompare(const CallExpr& c);
  std::optional<Text> vocabularyOrder(const CallExpr& c);
  std::optional<Text> vocabularyOrder(const CXXRewrittenBinaryOperator& rw);
  std::optional<Text> vocabularyOrder(OverloadedOperatorKind op, const Expr* a, const Expr* b);
  // The C function of a lambda's call operator; `le`, its expression when
  // there is one, places it (else the closure class does).
  // `[*this]`: the body's `this` is the closure's copy of the object,
  // which the C form of a lambda has no place for yet (not translated).
  static bool capturesStarThis(const CXXRecordDecl& closure) {
    for (const LambdaCapture& c : closure.captures())
      if (c.capturesThis()) return true;
    return false;
  }
  static constexpr const char* starThisReason = "captures *this (not translated yet)";
  Text lambdaFunction(const CXXMethodDecl& op, const LambdaExpr* le, bool generatorState = false);
  std::string captureArgs(const LambdaExpr& le, const VarDecl* lambdaVar);
  Text lambdaCall(const CXXMethodDecl& op, const LambdaExpr& le, const VarDecl* lambdaVar,
                  const std::vector<std::string>& args);
  Text lambdaArgCall(const Expr* f, QualType param, const std::string& arg, const std::string& what);
  Text monadicCall(const CallExpr& c, const std::string& member, const Expr* object, unsigned first, bool expected);
  Text argument(const FunctionDecl& callee, unsigned i, const Expr* arg);

  // SLV-48: en iterator i en std::vector/std::string är ett index i
  // behållaren, som är en stabil väg (stablePath). begin() är 0, end() är size;
  // Stones lånemodell har visat att behållaren inte ändras så att iteratorn
  // blir ogiltig medan den används.
  struct Iter {
    const Expr* container;
    std::string index;
  };
  bool convertible(QualType from, QualType to) const;
  const Expr* wholeSpan(const Expr* first, const Expr* last) const;
  bool elementHeld(const Expr* object) const;

  // In TranslatorAlgorithms.cpp: algorithm dispatch and input ranges.
  // In TranslatorSequenceEdits.cpp: list operations and sequence edits.
  // In TranslatorModifying.cpp: copy, swap, transform, generate and for_each.
  // In TranslatorNumeric.cpp: numeric algorithms and folds.
  // In TranslatorOrdering.cpp: ordering, extrema, heaps and permutations.
  // In TranslatorIterators.cpp: iterator operations and comparisons.
  // In TranslatorValues.cpp: variant visitation and valid input values.
  // In TranslatorSearch.cpp: searches, scans and equality.
  Text listOperation(const CallExpr& c, const Expr* object, unsigned first, const ClassTemplateSpecializationDecl& spec,
                     const std::string& o, const std::string& seq, const std::string& member);
  std::optional<std::string> listMoves(const Expr* object, const Expr* call, const std::string& seq,
                                       const std::string& member);
  const Expr* wholeArray(const Expr* first, const Expr* last) const;
  std::expected<Iter, std::string> iterOf(const Expr* e);
  std::expected<Iter, std::string> seqEdit(const CXXMemberCallExpr& mc, const CXXMethodDecl& md, const Expr* object);
  std::expected<std::string, std::string> rangeInsert(const std::string& o, const ClassTemplateSpecializationDecl& spec,
                                                     const std::string& seq, const std::string& member,
                                                     const std::string& pos, const Expr* first, const Expr* last);

  // Algoritmer som skriver eller tar ett
  // delintervall, över std::vector/std::string med skalära element. Förvillkoren
  // ([alg.copy], [alg.fill], [alg.reverse], [alg.sort], [accumulate]): [first,
  // last) ett giltigt intervall, målet rymmer det, och för copy att d_first
  // inte ligger i [first, last).
  struct AlgoRange {
    Iter first, last;
    std::string o, f, l, et;
    const ClassTemplateSpecializationDecl* spec;
    // STN-191: a range of pointers into an owned array or a std::array has
    // its elements in `.v` and its size N in the type; no spec.
    std::string data = ".data";
    std::string size{};  // empty: o.size
    QualType element{};  // null: the spec's value type
  };
  static std::string sizeOf(const AlgoRange& r) { return r.size.empty() ? r.o + ".size" : r.size; }
  std::string rangeLimit(const AlgoRange& r, const std::string& i) const;
  QualType elementOf(const AlgoRange& r) { return r.element.isNull() ? optionalValue(*r.spec) : r.element; }
  // `scalar`: arithmetic or enumeration elements only; `records`
  // (SLV-203): elements of class type too.
  static bool rangeElement(QualType et, bool scalar, bool records);
  std::expected<AlgoRange, std::string> algoRange(const std::string& n, const Expr* x, const Expr* y, bool scalar,
                                                  bool records = false);
  std::optional<std::expected<AlgoRange, std::string>> positionRange(const std::string& n, const Expr* x, const Expr* y,
                                                                      bool scalar, bool records = false);
  std::string rangeHead(const AlgoRange& r, const std::string& n) const;
  std::string inRange(const AlgoRange& r, const std::string& i) const;
  // SLV-95: output position shared by algorithms writing a variable number of elements.
  struct VectorOutput {
    const Expr* container;
    std::string object, cursor, setup;
    bool append;
  };
  std::expected<VectorOutput, std::string> vectorOutput(const CallExpr& c, const std::string& n,
                                                       unsigned arg, QualType type, bool indexOnly);
  std::string writeElement(const VectorOutput& out, const std::string& value, const std::string& n) const;
  Text integerPredicate(const Expr* predicate, QualType type, const std::string& value);
  // `input` (SLV-229): the range already resolved, the output at argument
  // `out` and the predicate after it (a std::ranges form).
  std::expected<Iter, std::string> filteredCopy(const CallExpr& c, const std::string& n, bool indexOnly,
                                                const AlgoRange* input = nullptr, unsigned out = 2);
  std::optional<std::expected<Iter, std::string>> copyLoop(const CallExpr& c, bool indexOnly = false);
  std::expected<Iter, std::string> sequencePairLoop(const CallExpr& c, const std::string& n,
                                                    const AlgoRange* input = nullptr, unsigned out = 2);
  std::optional<std::expected<Iter, std::string>> rangesCopy(const CallExpr& c, bool indexOnly);
  std::optional<Text> rangesSwap(const CallExpr& c);
  std::expected<AlgoRange, std::string> spanRange(const std::string& n, const Expr* span, bool scalar,
                                                  bool records = false);
  std::expected<AlgoRange, std::string> wholeRange(const std::string& n, const Expr* whole);
  const Expr* spanBegin(const Expr* e) const;
  bool spanIterator(QualType t) const;
  bool discarded(const Expr& e);
  std::expected<Iter, std::string> copyFromArray(const Expr& a, const Expr* dFirst, const std::string& n);
  std::optional<std::expected<Iter, std::string>> transformLoop(const CallExpr& c, bool position = false);
  std::optional<std::expected<const CXXMethodDecl*, std::string>> functionObjectOperator(
      QualType t, const std::string& n = "std::transform", bool templates = false);
  static bool readOnlyCapture(const VarDecl& vd, const Stmt* body);
  std::string reduceLoop(const AlgoRange& r, const std::string& n, QualType rt, const std::string& ct,
                         const std::string& init, const std::string& call, const std::string& k,
                         const std::string& before = {});
  std::expected<std::string, std::string> accumulateStep(const std::string& n, const Expr* opArg, QualType accType,
                                                         QualType elemType, const std::string& acc,
                                                         const std::string& elem);
  // op(x0, x1) with op a lambda or a function of the program: the
  // statements that bind the arguments, the call, and its result type.
  struct BinaryCall {
    std::string bind;
    std::string call;
    QualType result;
    const FunctionDecl* op;  // the function called
  };
  // `object`: the C variable holding a function object op (bound once by
  // the caller); without it a function object is not translated.
  std::expected<BinaryCall, std::string> binaryCall(const std::string& n, const Expr* opArg, QualType t0,
                                                    const std::string& x0, QualType t1, const std::string& x1,
                                                    const std::string* object = nullptr);
  static const Expr* operationArgument(const Expr* opArg);
  // SLV-203: a comparator of the program over the elements of r: the copy
  // of its function object, the check that it is a strict weak ordering on
  // three elements drawn from r and any second range, and `less(name, x, y)`, which gives
  // `_Bool name = comp(x, y);`.
  struct ProgramOrder {
    std::string bind, check;
    std::function<Text(const std::string&, const std::string&, const std::string&)> less;
  };
  std::expected<ProgramOrder, std::string> programOrder(const AlgoRange& r, const std::string& n, const Expr* comp,
                                                        const FieldDecl* key, bool descending = false,
                                                        const LambdaExpr* projection = nullptr,
                                                        const AlgoRange* second = nullptr);
  std::optional<Text> extremaCall(const CallExpr& c, const VarDecl* local = nullptr);
  std::set<const VarDecl*> extremaResults_;
  Text comparatorSort(const AlgoRange& r, const std::string& n, const Expr* comp, const FieldDecl* key, bool stable,
                      const std::string& head, const std::string& middle = "",
                      const LambdaExpr* projection = nullptr, bool descending = false);
  Text heapAlgorithm(const AlgoRange& r, const std::string& n, bool greater, const std::string& head,
                     const std::string& middle = "");
  std::string arbitraryPermutation(const AlgoRange& r, const std::string& end, const std::string& q,
                                   const std::string& s, const std::string& t);
  std::expected<std::string, std::string> middleIndex(const AlgoRange& r, const std::string& n, const Expr* first,
                                                      const Expr* middle);
  std::expected<AlgoRange, std::string> inputRange(const std::string& n, const Expr* x, const Expr* y);
  std::optional<Text> foldCall(const CallExpr& c, const VarDecl* local = nullptr);
  std::map<const VarDecl*, const Expr*> foldResults_;
  std::optional<Text> generateCall(const CallExpr& c);
  std::optional<Text> forEachCall(const CallExpr& c);
  std::optional<Text> transformReduceCall(const CallExpr& c);  // SLV-171
  std::optional<bool> orderObject(const Expr* e) const;
  static bool policyFirst(const CallExpr& c);
  // SLV-112, SLV-175: std::partial_sum(first, last, d_first),
  // std::inclusive_scan(first, last, d_first) or std::exclusive_scan(first,
  // last, d_first, init): a prefix sum whose result is d_first + N.
  static bool prefixSum(const CallExpr& c);
  bool resultUnused(const Expr& e);
  std::string checkSorted(const AlgoRange& r, const std::string& n, const std::string& which) const;
  std::expected<Iter, std::string> partitionRange(const CallExpr& c, const std::string& n);
  std::expected<Iter, std::string> setOperation(const CallExpr& c, const std::string& n, bool indexOnly);
  Text compareRanges(const CallExpr& c, const std::string& n);
  std::optional<Text> algoCall(const CallExpr& c);
  std::optional<std::expected<Iter, std::string>> extremeLoop(const CallExpr& c);
  std::optional<std::expected<Iter, std::string>> assocIter(const CXXMemberCallExpr& mc, const CXXMethodDecl& md,
                                                            const Expr* object);
  Text iterDeref(const Expr* e);
  // SLV-48: begin/end of a std::string_view (const char*) and reverse
  // iterators of a std::string or std::string_view, written in place.
  const CXXMemberCallExpr* viewIterCall(const Expr* e) const;
  std::optional<Text> viewIterExpr(const Expr* e);
  std::optional<std::expected<Iter, std::string>> reverseIterOf(const Expr* e);
  std::optional<Text> reverseIterCall(const CallExpr& c);
  std::string iterMessage(const Iter& it, const std::string& op, const std::string& cond);
  Text iterMove(const Iter& it, const std::string& n, const std::string& op);
  std::expected<std::pair<Iter, Iter>, std::string> iterPair(const Expr* x, const Expr* y);
  const VarDecl* iterVar(const Expr* e);
  Text countArg(const Expr* e);
  std::optional<std::expected<Iter, std::string>> iterStep(const CallExpr& c);

  // Genomsökning av [start, end) i en behållare: find, find_if, find_if_not,
  // any_of, all_of, none_of, count, count_if; std:: med iteratorer i samma
  // behållare (first <= last är ett förvillkor) och std::ranges:: över en
  // behållare utan projektion.
  struct Scan {
    std::string algo;
    const Expr* container;
    std::string start, end, pre, match;
    // STN-191: positions in an array or std::array: its elements are
    // `o.v[i]`, and the loop runs to its true size (SLV-130), not
    // PORK_CAP. Null for a sequence of the model.
    QualType element{};
    std::string o{}, size{};
    // SLV-48: the predicate has state that its calls can change or read
    // (a capture by reference, of this or of a pointer, or mutable): then
    // the order of its calls can be seen.
    bool stateful = false;
  };
  std::optional<std::expected<Scan, std::string>> scan(const CallExpr& c);
  const Expr* throughIterConversions(const Expr* e) const;
  std::optional<std::expected<std::pair<const Expr*, std::string>, std::string>> eraseRemove(const CallExpr& c);
  std::string scanText(const Scan& sc, const std::string& body);
  std::string scanFirst(const Scan& sc, const std::string& hit, bool calls);
  std::optional<std::expected<Iter, std::string>> findLoop(const CallExpr& c);
  std::optional<std::expected<Iter, std::string>> boundLoop(const CallExpr& c);
  std::optional<std::expected<Iter, std::string>> adjacentLoop(const CallExpr& c);
  std::optional<Text> equalCall(const CallExpr& c);
  std::optional<Text> permutationCall(const CallExpr& c);
  std::optional<Text> scanCall(const CallExpr& c);
  std::optional<Text> iteratorCall(const CallExpr& c);

  // In TranslatorArrayIterators.cpp (SLV-134): a local iterator of a
  // std::array<T, N> (a pointer) is an index into the array's `.v`.
  struct ArrayPos {
    const Expr* array;
    std::uint64_t n;
    std::string index;  // C text of a long in [0, N]
  };
  std::optional<std::pair<const Expr*, bool>> arrayEnd(const Expr* e) const;
  bool isArrayPosition(const Expr* e) const;
  std::optional<std::expected<ArrayPos, std::string>> arrayPosition(const Expr* e);
  Text arrayMove(const ArrayPos& p, const Expr* n, bool back, const std::string& op);
  Text arrayElement(const ArrayPos& p, const std::string& op);
  std::optional<Text> arrayIterLocal(const VarDecl& vd);
  std::optional<Text> arrayIterUnary(const UnaryOperator& u);
  std::optional<Text> arrayIterAssign(const BinaryOperator& b);
  std::optional<Text> arrayAdvance(const CallExpr& c);
  // SLV-217: a place in an array of fixed size N: a constant position
  // (array_positions) or a std::array iterator (arrayPosition, SLV-134).
  struct ArrayPlace {
    std::string obj, index, size;  // C texts: `obj.v[index]`, N as `<N>ul`
    QualType element;
  };
  std::optional<std::expected<ArrayPlace, std::string>> arrayPlace(const Expr* e);
  std::optional<Text> arrayCountCall(const CallExpr& c);
  Text valueOnce(const Expr* e, const std::string& name);
  std::optional<Text> arrayCopy(const CallExpr& c, const std::string& n);
  std::optional<Text> arrayPairCall(const CallExpr& c, const std::string& n);
  std::optional<Text> arrayCopyVariant(const CallExpr& c, const std::string& n);
  // `result`: the call's result is used; its container is set and the
  // text's value is the result's index (SLV-226).
  std::optional<Text> arrayInPlace(const CallExpr& c, const std::string& n, const Expr** result = nullptr);
  std::optional<std::expected<Iter, std::string>> inPlaceResult(const CallExpr& c);
  std::optional<Text> arrayIterBinary(const BinaryOperator& b);
  std::optional<Text> arrayIterArgument(const FunctionDecl& callee, const Expr* arg);
  std::optional<std::expected<AlgoRange, std::string>> arrayIterRange(const std::string& n, const Expr* x,
                                                                       const Expr* y, bool scalar,
                                                                       bool records = false);
  std::optional<Text> iterRelational(const CXXRewrittenBinaryOperator& rw);
  std::optional<Text> seqRelational(const CXXRewrittenBinaryOperator& rw);
  Text visit(const CallExpr& c);
  Text zero(QualType t);
  std::optional<std::string> viewInInput(QualType t, const std::string& path, const InputStorage& storage);
  std::string assumeValid(QualType t, const std::string& path, const InputStorage& storage);
  std::string elementReference(QualType t, const std::string& ct, const std::string& field,
                               const InputStorage& storage);
  std::string assumeValid(QualType t, const std::string& path);
  std::string nestedInvariants(QualType t, const std::string& value, std::set<std::string>& types, unsigned depth = 0,
                               bool viaReferences = false);
  // SLV-19: the invariant of an object of type t and of the objects inside
  // it (nestedInvariants, through its reference fields too): a C condition,
  // "" when there is none.
  std::string invariantCondition(QualType t, const std::string& value);

  // In TranslatorExpressions.cpp: literals, expressions, casts, conversions, from_chars, format.
  Text intLiteral(const llvm::APSInt& v, QualType t);
  Text floatLiteral(const llvm::APFloat& v, QualType t);
  Text constant(const APValue& v, QualType t);
  std::string varName(const VarDecl& vd, unsigned index = 0);
  std::optional<Text> evaluatedObject(const MemberExpr& m);
  // An object expression evaluated once into a C variable (onceObject);
  // objectExpr gives the variable for it.
  std::pair<const Expr*, std::string> boundObject_{nullptr, {}};
  // A member call on an object that is no variable or member, for a model
  // that writes the object's expression more or less than once: a
  // temporary is evaluated once into a variable and `call` runs with it;
  // the result of a call or an assignment (a.set(), a += 1), which would
  // have to be changed in place, is not translated yet.
  std::optional<Text> onceObject(const Expr* object, const std::string& what, QualType type,
                                 const std::function<Text()>& call);
  // varName: the locals of each function (the outermost one, for a lambda
  // within it) that hide a parameter or an enclosing local, with their C name.
  std::map<const FunctionDecl*, std::map<const VarDecl*, std::string>> hidingLocals_;
  static void findHidingLocals(const FunctionDecl& fd, std::map<const VarDecl*, std::string>& out);
  // SLV-128: when parameters of one type have different size assumptions
  // (`std::span size <= 16` and `std::span size <= PTRDIFF_MAX / element
  // size`), each names its parameters: `std::span size <= 16 for 'src'`.
  void nameParameterSizes(const std::vector<std::pair<std::string, std::string>>& sizes);

  std::string selfValue() const { return selfIsPointer() ? "(*" + selfName_ + ")" : selfName_; }
  std::string selfPointer() const { return selfIsPointer() ? selfName_ : "&" + selfName_; }
  static bool isThis(const Expr* e);
  Text expr(const Expr* e);
  Text markedSideEffect(const Expr* e);
  bool atStatementLevel(const Expr* e) const;
  static bool keepsItself(const Expr* e);
  std::string discarded(const Expr* e, const std::string& t);
  Text unmarkedExpr(const Expr* e);
  Text castExpr(const CastExpr& c);
  Text baseCopy(const CastExpr& c, const Expr& sub, bool constTarget = false, bool pointee = false);
  Text basePart(const CastExpr& c, const Expr& sub, bool pointer);
  bool constantFits(const Expr& e, QualType to) const;
  static const EnumDecl* unfixedEnum(QualType t);
  static std::optional<std::pair<long long, long long>> enumRange(const EnumDecl& ed);
  bool constantInEnum(const Expr& e, const EnumDecl& ed) const;
  Text intToEnum(QualType from, QualType to, const EnumDecl& ed, const std::string& x);
  bool fits(QualType from, QualType to) const;
  Text checkedConversion(const std::string& f, const std::string& t, const std::string& x,
                         const std::string& cond, const char* message);
  Text compared(const BinaryOperator& b, const Expr* operand);
  Text intToInt(QualType from, QualType to, const std::string& x);

  // SLV-121: an implicit integer conversion without --silver-strict. As
  // intToInt, except that a char type (char, signed char, unsigned char,
  // char8_t) is a byte: between two of them nothing is checked, and a wider
  // value fits a byte when it fits signed or unsigned char. `char c =
  // std::tolower(u);` and a `[](unsigned char c)` over a std::string are
  // the usual way to write byte code, not a lost value.
  // The index of a bounds-checked operator[] or at() that turns from signed
  // into an unsigned type at least as wide: a negative value becomes at
  // least 2^(width - 1), above any size, so the bounds check (`index <
  // size()`) finds it. Checking the conversion too only doubles the work.
  std::set<const ImplicitCastExpr*> checkedIndex_;
  bool indexCheckedBySize(const ImplicitCastExpr& ic) const;
  bool isByte(QualType t) const;
  Text implicitIntToInt(QualType from, QualType to, const std::string& x);
  Text narrowFloat(QualType from, QualType to, const std::string& x);
  // SLV-212: float <-> double, with a NaN's sign kept open.
  Text floatCast(QualType from, QualType to, const std::string& x, const Expr* source = nullptr);
  Text floatToInt(QualType from, QualType to, const std::string& x);
  Text declRef(const DeclRefExpr& d);
  Text constantVar(const VarDecl& vd);

  // std::from_chars for an integer, [charconv.from.chars].
  static const Expr* peel(const Expr* e) { return strip(e)->IgnoreParenImpCasts(); }
  static bool fromCharsResult(QualType t);
  static bool isFromChars(const FunctionDecl& f);
  const VarDecl* dataOf(const Expr* e);
  const VarDecl* dataPlus(const Expr* e, const Expr*& k);
  bool textUnchanged(const VarDecl& v);
  const VarDecl* fromCharsText(const CallExpr& c);
  std::optional<std::string> errcValue(const CallExpr& c, llvm::StringRef name);
  static const StringLiteral* formatLiteral(const Stmt* s);
  static std::optional<unsigned long> formatFixedLength(llvm::StringRef f);
  std::optional<Text> formatCall(const CallExpr& c, const FunctionDecl& callee);
  std::optional<Text> fromCharsCall(const CallExpr& c, const FunctionDecl& callee);
  // std::numeric_limits<T>::max() and the other constexpr members, as
  // constants (SLV-137).
  std::optional<Text> limitsCall(const CallExpr& c, const FunctionDecl& callee);
  std::optional<Text> fromCharsPtrCompare(const BinaryOperator& b);
  static const MemberExpr* ptrOfBinding(const Expr* e);
  // std::to_chars into a local std::array<char, N>, [charconv.to.chars] (SLV-135).
  static bool toCharsResult(QualType t);
  static bool isToChars(const FunctionDecl& f);
  std::optional<std::pair<const VarDecl*, std::uint64_t>> charArrayData(const Expr* e);
  Text charsOptions(const CallExpr& call, bool writing);
  std::optional<std::uint64_t> toCharsLength(const CallExpr& call);
  std::optional<Text> toCharsCall(const CallExpr& c, const FunctionDecl& callee);
  std::optional<Text> toCharsString(const CXXConstructExpr& c);
  static const Expr* stripInit(const Expr* e);

  // In TranslatorCalls.cpp: members, unary operators, bytes, calls, construction, initialization.
  Text member(const MemberExpr& m);
  Text unary(const UnaryOperator& u);
  Text narrowIncrement(const UnaryOperator& u, QualType t, const std::string& x);
  std::optional<Text> signedShiftLeft(const BinaryOperator& b, const std::string& l, const std::string& r);
  std::optional<Text> assumedArith(const BinaryOperator& b, const std::string& l, const std::string& r);
  std::optional<std::string> zeroTimesInfinity(const BinaryOperator& b, const std::string& l, const std::string& r);
  std::optional<Text> assumedNegation(const UnaryOperator& u, const std::string& x);
  static bool effectFree(const Expr* e);
  std::optional<Text> narrowCompound(const CompoundAssignOperator& ca, const std::string& l, const std::string& r);
  void byteDecls();
  Text validBits(QualType t, const std::string& lv, const std::string& src, const std::string& at = "0");
  std::optional<Text> byteCall(const CallExpr& c);
  Text address(const Expr* e);
  bool viaPointer(QualType param, const FunctionDecl* callee) const;
  bool constSelfPointer(const CXXMethodDecl& md) const;
  bool holdsString(QualType t, std::set<const CXXRecordDecl*>& seen) const;
  bool addressTaken(QualType t, const FunctionDecl& callee) const;
  mutable std::map<const FunctionDecl*, std::set<const Type*>> addressTaken_;
  static constexpr long long kLargeObjectBytes = 1024;
  // SLV-59: a harness input of at least this many bytes marks the program
  // (PORK_LARGE_INPUT) for cbmc's arrays as functions with its built-in
  // solver. Not below: on tables of some KiB (256 counts) that is slower
  // than the external solver on the arithmetic.
  static constexpr long long kHugeInputBytes = 65536;
  bool large(QualType t) const;
  // an object of at least kLargeObjectBytes, whatever the prover
  bool largeObject(QualType t) const;
  std::string input(QualType t, const std::string& ct, const std::string& name);
  Text pointerArgument(QualType param, const Expr* arg);
  static bool isTrustedCallee(const FunctionDecl& callee);
  Text contractFor(const FunctionDecl& callee);
  // A call to a function not defined in this unit: its contract, or a
  // declaration without a prototype when it has none (CFunction::bodiless).
  void externalCall(const FunctionDecl& callee, const std::string& name);
  std::optional<Text> toStringCall(const CallExpr& c, const FunctionDecl& callee);
  std::optional<Text> stoCall(const CallExpr& c, const FunctionDecl& callee);
  static const ClassTemplateSpecializationDecl* durationSpec(QualType t);
  static const ClassTemplateSpecializationDecl* timePointSpec(QualType t);
  static std::optional<ChronoInfo> chronoInfo(QualType t);
  Text chronoStruct(const ClassTemplateSpecializationDecl& spec);
  Text chronoCast(QualType from, QualType to, const std::string& x);
  Text chronoConvert(const std::string& x, const ChronoInfo& from, const ChronoInfo& to);
  ChronoInfo chronoCommon(const ChronoInfo& a, const ChronoInfo& b) const;
  Text chronoValue(QualType t, const std::string& count);
  Text chronoCountAs(const Expr* e, const ChronoInfo& to);
  std::optional<Text> chronoConstant(const Expr& e);
  Text chronoConstantValue(const APValue& v, QualType t);
  Text chronoConstruct(const CXXConstructExpr& c);
  std::optional<Text> chronoFunction(const CallExpr& c, const FunctionDecl& callee);
  Text chronoMember(const CallExpr& c, const CXXMethodDecl& md, const Expr* object, unsigned first);
  Text complexStruct(const ClassTemplateSpecializationDecl& spec);
  Text complexValue(QualType t, const std::string& re, const std::string& im);
  Text complexConstruct(const CXXConstructExpr& c);
  std::optional<Text> complexFunction(const CallExpr& c, const FunctionDecl& callee);
  static const ClassTemplateSpecializationDecl* randomEngineSpec(QualType t);
  static const ClassTemplateSpecializationDecl* uniformSpec(QualType t);
  static bool bernoulliType(QualType t);
  Text randomStruct(QualType t);
  std::string largestValue(QualType t);
  std::pair<std::string, std::string> engineRange(const ClassTemplateSpecializationDecl& spec, QualType rt);
  std::optional<Text> randomConstruct(const CXXConstructExpr& c);
  std::optional<Text> randomCall(const CallExpr& c, const FunctionDecl& callee);
  const ClassTemplateSpecializationDecl* mdspanSpec(QualType t);
  Text mdspanStruct(const ClassTemplateSpecializationDecl& spec);
  std::optional<std::pair<std::string, std::string>> mdspanSource(const Expr* e, QualType element, std::string& why);
  std::optional<Text> mdspanConstruct(const CXXConstructExpr& c);
  std::optional<Text> mdspanCall(const CallExpr& c, const CXXMethodDecl& md, const Expr* object, unsigned first);
  std::optional<std::string> mdspanUse();
  std::optional<Text> filesystemQuery(const CallExpr& c, const FunctionDecl& callee);
  Text anyStruct();
  std::optional<Text> anyCast(const CallExpr& c, const FunctionDecl& callee);
  Text errorCodeStruct();
  std::optional<Text> errorCodeMember(const CallExpr& c, const CXXMethodDecl& md, const Expr* object, unsigned first);
  std::optional<Text> pathCall(const CallExpr& c, const FunctionDecl& callee);
  bool largeSpanArgument(const CXXConstructExpr& c, const FunctionDecl*& withoutPost);
  static bool everyBitPatternIsAValue(QualType t);
  Text call(const CallExpr& c);
  Text callTranslation(const CallExpr& c);
  std::set<const CallExpr*> contractCalls_;  // calls of a callee's contract
  // call's forms before the callee (TranslatorCalls.cpp).
  std::optional<Text> callForm(const CallExpr& c);
  std::optional<Text> gcdLcmCall(const CallExpr& c);
  std::optional<Text> assignmentCall(const CallExpr& c);
  std::optional<Text> closureCall(const CallExpr& c, const FunctionDecl* callee);
  std::optional<Text> stdLibraryCall(const CallExpr& c, const FunctionDecl* callee);
  std::optional<Text> stdMemberCall(const CallExpr& c, const CXXMethodDecl& member, const Expr* object, unsigned first);
  std::optional<Text> sizeAccessCall(const CallExpr& c, const FunctionDecl& callee);
  Text constructEach(const CXXConstructExpr& c, const ConstantArrayType& at, const CXXConstructorDecl& ctor);
  Text constructorCall(const CXXConstructorDecl& ctor, const CXXConstructExpr& c, const std::string& self);
  const CXXConstructExpr* makeUniqueConstruct(const FunctionDecl& callee);
  Text makeUniqueCall(const CXXConstructorDecl& ctor, const CallExpr& c, const std::string& self);
  Text ctorInits(const CXXConstructorDecl& ctor);
  Text baseInit(const CXXCtorInitializer& init, const CXXConstructorDecl& ctor);
  Text construct(const CXXConstructExpr& c);
  Text constructTranslation(const CXXConstructExpr& c);
  Text defaultValue(const CXXRecordDecl& rd);
  // STN-104: an in-class initializer may read earlier fields of the object
  // being built. Such an object is built field by field in a statement
  // expression whose local `pork_new` is the object (fieldByField), and
  // `this` names it while the initializers are translated (SelfAsObject).
  // A method's own `self` keeps its name, so nothing is hidden.
  static constexpr const char* newObject = "pork_new";
  static bool readsThis(const Stmt* s);
  static Text fieldByField(const std::string& ct, const std::vector<std::pair<std::string, std::string>>& fields);
  struct SelfAsObject {
    Translator& t;
    Self saved;
    std::string savedName;
    explicit SelfAsObject(Translator& tr) : t(tr), saved(tr.self_), savedName(tr.selfName_) {
      t.self_ = Self::value;
      t.selfName_ = newObject;
    }
    ~SelfAsObject() {
      t.self_ = saved;
      t.selfName_ = savedName;
    }
    SelfAsObject(const SelfAsObject&) = delete;
    SelfAsObject& operator=(const SelfAsObject&) = delete;
  };
  Text initList(const InitListExpr& il);
  Text parenListInit(const CXXParenListInitExpr& pl);
  Text aggregateInit(QualType t, const std::vector<const Expr*>& inits, const Expr* filler);

  // In TranslatorStatements.cpp: statements, try, loop trips, induction.
  std::string quotedSource(SourceRange range);
  std::string where(SourceLocation loc);
  std::string sourceText(const Expr& e);
  void wrapBounds(const Expr* cond);
  std::string lineOf(SourceLocation loc);
  void noteModelCost(SourceLocation loc, std::string operation);
  static bool unreachableCall(const Expr* e);
  std::string reached(const Stmt* s);
  bool harmless(const Stmt* s) const;
  Text branch(const Stmt* s);
  std::optional<Text> outputStatement(const Expr* e);
  Text outputValues(const std::vector<const Expr*>& values);
  // SLV-138: a std::ostream (std::basic_ostream<char>) holds nothing of the
  // program's data: in C an empty struct, passed by pointer.
  static bool isOutputStreamRecord(const CXXRecordDecl& rd);
  // std::allocator<T> in a system header (SLV-35).
  bool isStdAllocator(const CXXRecordDecl& rd) const {
    return library::inStdNamespace(rd) && rd.getIdentifier() != nullptr && rd.getName() == "allocator" &&
           pork::library::systemDeclaration(rd);
  }
  Text streamStruct();
  // SLV-152: input (STN-171).
  static bool isInputStreamRecord(const CXXRecordDecl& rd);
  Text inputStreamStruct();
  Text inputStreamPointer(const Expr* e);
  std::optional<Text> inputExpression(const Expr* e);
  std::optional<Text> streamStateQuery(const Expr* e);
  std::optional<Text> streamMemberCall(const Expr* e);
  Text unitStruct();
  // std::source_location: its line and column; its texts are new at each
  // call (libraryText).
  bool isSourceLocation(const clang::CXXRecordDecl& rd) const;
  bool isSourceLocation(clang::QualType t) const;
  Text sourceLocationStruct();
  Text sourceLocationValue();
  Text libraryText(const std::string& kind);
  Text streamPointer(const Expr* e);
  Text insertedValue(const Expr* v);
  Text stmt(const Stmt* s);
  // stmt by kind (TranslatorStatements.cpp).
  Text exprStatement(const Expr* e, const std::string& at);
  Text blockStatement(const CompoundStmt* cs);
  Text returnStatement(const ReturnStmt* r, const std::string& at);
  Text declStatement(const DeclStmt* d, const std::string& at);
  Text ifStatement(const IfStmt* i, const std::string& at);
  Text whileStatement(const WhileStmt* w, const std::string& at);
  Text doStatement(const DoStmt* d, const std::string& at);
  Text forStatement(const ForStmt* f, const std::string& at);
  const VarDecl* caughtWhat(const Expr* e) const;
  std::optional<Text> caughtObject(const Expr* e);
  bool ownWhat(const CXXRecordDecl* c) const;
  Text tryStmt(const CXXTryStmt& ts, const std::string& at);
  bool quietConstruction(const Expr* e) const;
  static bool literalArguments(const Expr* e);
  static bool quietArgument(const Expr* x);
  std::string unrollHint(std::uint64_t trips) const;
  std::optional<std::uint64_t> constantTrips(const ForStmt& f) const;
  std::optional<std::uint64_t> fixedTrips(const ForStmt& f, bool* atMost = nullptr) const;

  // SLV-125: a loop proven by induction over the contract of its step:
  //   for (std::size_t k = K0; k + M <= data.size(); k += M)     (or k < data.size())
  //     <round>
  // where the round is one of
  //   st = step(args);   step(args);   if (!step(args)) return e;   (or break,
  //   or without the !). step is a free function of this TU with PORK_POST.
  // Its arguments are k, the state st, variables passed to T& parameters (the
  // state the round writes), other variables and constants read as values or
  // const&, and at most one part `data.subspan(k).first<M>()` or
  // `data.subspan(k, M)` of a std::span parameter. step's precondition is the
  // loop invariant.
  // SLV-125: a place the round reads or writes: a variable, or a chain of
  // fields of one or of *this (self), as in `h.data` or `pixels_`.
  struct PathKey {
    const VarDecl* root = nullptr;  // null for *this
    std::vector<const FieldDecl*> fields;
    bool overlaps(const PathKey& o) const;
  };
  std::optional<PathKey> fieldPath(const Expr* e) const;

  struct Induction {
    const VarDecl* counter = nullptr;
    const VarDecl* data = nullptr;           // the container of the condition
    const CXXMemberCallExpr* size = nullptr;  // data.size()
    // The bound E of the condition: data.size(), or a fixed bound (a
    // constant, or variables the round does not write: boundVars).
    const Expr* bound = nullptr;
    std::set<const VarDecl*> boundVars;
    std::vector<PathKey> boundPaths;          // x in x.size() of a fixed bound, when x can change
    bool fits = false;                        // k + C <= E (else k < E)
    uint64_t margin = 0;                      // C in k + C <= E
    const VarDecl* state = nullptr;           // st in `st = step(...)`, or null
    const Expr* stateRef = nullptr;
    std::vector<const Expr*> written;         // arguments to T& parameters: variables or field paths
    const FunctionDecl* step = nullptr;
    const StepContract* contract = nullptr;  // step's, from its body here or from its own unit
    const CallExpr* call = nullptr;
    uint64_t width = 0;
    bool backward = false;                    // for (std::size_t k = E; k-- > 0;): k from E - 1 down to 0
    const DeclRefExpr* partData = nullptr;  // data in the part, or null
    const VarDecl* element = nullptr;        // x of a range-for (counter is null)
    // A counted loop: its parts (init null for a while loop; incStmt is the
    // step of k as the last statement of a while loop's body).
    const Stmt* init = nullptr;
    const Expr* cond = nullptr;
    const Expr* inc = nullptr;
    const Stmt* round = nullptr;
    const Stmt* incStmt = nullptr;
    // `k != E` (a generic round, k a std::size_t from 0 by 1) or `E - k > 0`
    // (k from 0 by 1): the rounds run with k < E, which a later round
    // assumes.
    bool notEqual = false;
    bool difference = false;  // the condition is `E - k > 0`
    // `for (T k = E; k > 0; --k)` with a generic round: k from E down to 1
    bool countdown = false;
    // `k = K0; do { <round> <step of k>; } while (k < E);`, a generic round
    bool doWhile = false;
    // `k < E` with k and E of one signed type (int, long, long long), a
    // generic round: k < E keeps ++k in range.
    bool signedCounter = false;
    const ParmVarDecl* stateParam = nullptr;          // step's parameter for st
    std::vector<const ParmVarDecl*> writtenParams;    // step's parameters for written
    bool dataWritten = false;                         // data among written (keepsSize)
    bool partWritten = false;                         // the part is a std::span<T>
    // a part of another span parameter at a position the round computes
    // (`out.subspan(w.pos).first<M>()`): the span in it, and whether written
    const DeclRefExpr* otherPart = nullptr;
    bool otherWritten = false;
    const Expr* otherOffset = nullptr;  // its position
    uint64_t otherCount = 0;            // and its number of elements
    const DeclRefExpr* spanWritten = nullptr;         // data, a std::span<T>, passed whole by value
    // SLV-125: a for loop whose round is not a call of step: the locals of
    // the function the round writes on a path that goes on to the next
    // round. The invariant is true.
    bool generic = false;
    std::vector<const VarDecl*> roundState;
    std::vector<const CallExpr*> roundSteps;  // their preconditions are the invariant
    std::vector<const DeclRefExpr*> roundSpans;  // std::span<T> parameters whose elements the round writes
    bool selfStep = false;                            // step is a method called on *this
    bool selfWritten = false;                         // ... and not const: the round writes *this
    // SLV-154: `while (in >> x) <round>`: the read, and its targets (locals
    // the step takes as values, which its precondition does not read).
    const Expr* input = nullptr;
    std::vector<const VarDecl*> inputTargets;
  };

  // A counting field: an integer field f of the state (or the state itself,
  // field null) that step's postcondition moves by a constant C each round
  // (`r.f == st.f + C`, `w.f == PORK_OLD(w.f) + C`). The loop invariant gets
  // f == f0 + C * rounds, f0 its value before the loop.
  struct Counting {
    const Expr* target;       // the state or the written variable
    const FieldDecl* field;   // null: the integer state itself
    std::int64_t step;
  };
  const Expr* stripped(const Expr* e) const;
  const DeclRefExpr* refTo(const Expr* e, const ValueDecl* v) const;
  bool hasPost(const FunctionDecl& fn) const;
  std::optional<StepContract> ownStepContract(const FunctionDecl& fn) const;
  const StepContract* stepContract(const FunctionDecl& fn) const;
  const DeclRefExpr* inductionPart(const Expr* e, const VarDecl& k, uint64_t m) const;
  const DeclRefExpr* positionPart(const Expr* e, const Expr** offset = nullptr, uint64_t* count = nullptr) const;
  Text otherPartFits(const Induction& ind);
  bool sizedContainer(QualType t) const;
  const VarDecl* counterDecl(const Stmt* s) const;
  std::optional<std::uint64_t> counterStep(const Expr* inc, const VarDecl& k) const;
  std::optional<Induction> induction(const ForStmt& f) const;
  std::optional<Induction> induction(const WhileStmt& w) const;
  std::optional<Induction> induction(const DoStmt& d) const;
  bool countedDown(Induction& ind, const VarDecl& k, const Expr* condition) const;
  bool counted(Induction& ind, const VarDecl& kd, const Expr* condition, const Expr* increment) const;
  bool countdownRound(Induction& ind, const VarDecl& k, const Expr* condition, const Expr* decrement) const;
  bool fixedBound(const Expr* e, const VarDecl& k, Induction& ind) const;
  std::optional<Induction> induction(const CXXForRangeStmt& rf) const;
  bool inductionRound(const Stmt* body, Induction& ind) const;
  std::vector<Counting> countingFields(const Induction& ind) const;

  // The counting fields in C: their start values before the loop, and the
  // relation to the rounds done (`rounds`, an expression of the index).
  struct CountingText {
    std::string start;
    std::vector<std::string> relations;  // each with "%R" for the rounds
    std::vector<std::string> names;      // the field, for the finding
    // Assumed at a jump, checked when the loop goes on (it follows from the
    // postcondition; the check keeps the proof from relying on the reading).
    std::string assume(const std::string& rounds) const {
      std::string out;
      for (const std::string& r : relations) out += "  __CPROVER_assume(" + with(r, rounds) + ");\n";
      return out;
    }
    std::string check(const std::string& at, const std::string& rounds) const {
      std::string out;
      for (std::size_t j = 0; j < relations.size(); ++j)
        out += at + "__CPROVER_assert(" + with(relations[j], rounds) + ", " +
               quoted("loop invariant: '" + names[j] + "' counts the rounds") + ");\n";
      return out;
    }
    static std::string with(std::string r, const std::string& rounds) {
      std::size_t p = r.find("%R");
      return r.replace(p, 2, rounds);
    }
  };
  std::expected<CountingText, std::string> countingText(const Induction& ind);
  bool preconditionUses(const FunctionDecl& fn, const ParmVarDecl& p) const;
  bool invariantOnEntry(const FunctionDecl& fn, QualType t, unsigned depth = 0) const;
  bool keepsSize(const FunctionDecl& fn, const ParmVarDecl& p) const;
  bool sizeOnly(const ParmVarDecl& p) const;
  Text orUnrolled(const std::string& proof, const Stmt& loop, bool rootOnly = false);
  Text inductionHavoc(const Induction& ind);
  Text inductionLoop(const Induction& ind, const std::string& at);
  bool genericRound(Induction& ind, const VarDecl& k) const;
  bool stepShaped(const Stmt* round) const;
  Text genericLoop(const Induction& ind, const std::string& at);
  Text genericDoLoop(const Induction& ind, const std::string& at);
  Text roundHavoc(const Induction& ind);
  // SLV-125: a range-for over a sequence whose round is statements, as the
  // counted for loop of genericRound: what the round writes, and its steps.
  struct GenericRange {
    std::vector<const VarDecl*> state;
    std::vector<const CallExpr*> steps;
    // the range, a std::span<T> parameter of integers, written through a
    // T& element, and the spans the round writes `s[e] = ...`
    std::vector<const DeclRefExpr*> spans;
  };
  std::optional<GenericRange> genericRange(const CXXForRangeStmt& rf) const;
  Text genericRangeLoop(const CXXForRangeStmt& rf, const GenericRange& g, const std::string& at,
                        const std::string& i, const std::string& decl, const std::string& size);
  Text inductionInput(const Induction& ind, const std::string& at);
  std::optional<Induction> inputInduction(const WhileStmt& w) const;
  // SLV-156: `while (<read>) <round>` whose round has several steps.
  struct RoundsInduction {
    const Expr* input = nullptr;
    const Stmt* round = nullptr;
    std::vector<const VarDecl*> targets;  // of the read
    std::vector<const VarDecl*> state;    // the locals outside the round that it writes
    std::vector<const CallExpr*> steps;   // calls whose preconditions are the invariant
  };
  std::optional<RoundsInduction> roundsInduction(const WhileStmt& w) const;
  Text inductionRounds(const RoundsInduction& r, const std::string& at);
  // SLV-156, SLV-125: the calls of a round that give the invariant (free
  // functions with a contract given state the round writes, whose
  // precondition reads only variables outside the round), and the invariant
  // they give with its finding.
  std::vector<const CallExpr*> roundSteps(const Stmt* round, const std::vector<const VarDecl*>& state,
                                          bool* refused = nullptr) const;
  Text roundInvariant(const std::vector<const CallExpr*>& steps, std::string* what);
  Text inductionDown(const Induction& ind, const std::string& at);
  void fastBreakNote(const Induction& ind);
  void wholeSpanNote(const ForStmt& f);
  void keptSizeNote(const ForStmt& f);
  // SLV-125: the condition of PORK_LOOP_INVARIANT when it is the first
  // statement of the loop body body; nullptr otherwise.
  static const Expr* bodyInvariant(const Stmt* body);
  // One effect check and translation for both unrolling and induction.
  Text checkedLoopInvariant(const Expr* c);
  // Its C condition for a generic round, with what a failed check says.
  Text roundLoopInvariant(const Stmt* body);
  // Whether call c is the first statement of the body of a loop of fd_.
  bool firstInLoopBody(const CallExpr& c) const;
  Text inductionRange(const CXXForRangeStmt& rf, const Induction& ind, const std::string& at, const std::string& i,
                      const std::string& decl, const std::string& n);

  // SLV-127: a search loop. Its rounds carry nothing from one round to the
  // next: a round that goes on (to the end of its body or by continue) writes
  // nothing declared outside the round. Only a round that leaves the loop
  // (return, break, throw) may write such variables, and only in a block that
  // ends with the leaving statement. Every round therefore starts from the
  // state before the loop, and the loop is one round at any position, or no
  // round that leaves.
  //
  // The check is on the source, conservative: a write is an assignment, ++,
  // --, a non-const reference, rvalue reference or pointer to non-const
  // argument, or a non-const member function, and its target is the
  // variable the expression starts from (through fields, [], *, at, front,
  // back, value). That variable shall be declared in the round, and a
  // variable declared in the round shall not be able to point outside it: a
  // reference or pointer only to const, a span only of const elements, no
  // iterator or other type that may hold an address.
  enum class Root { local, outer };

  // In TranslatorLoops.cpp: search rounds, loops, range for, element addresses, copies, locals, havoc, dispatch,
  // returned values.
  Root writeRoot(const Expr* e, const std::set<const VarDecl*>& local, const VarDecl** outer = nullptr) const;
  static bool accessorName(const std::string& name);
  bool roundLocalType(QualType t, unsigned depth = 0) const;
  // SLV-156: with outerWrites, a write to a variable outside the round is
  // collected there instead of refused, when the variable is a local of
  // the function (not a reference, static or of a type that can reach
  // other objects), and a stream is not data (SLV-138, SLV-152).
  // SLV-125: with spanWrites, a write `s[e] = ...` to an element of a
  // std::span<T> parameter s of integer elements is collected there (one
  // reference per parameter) instead of refused: a later round starts from
  // any values of its elements.
  bool searchRound(const Stmt* body, const VarDecl* element, std::set<const VarDecl*>* outerWrites = nullptr,
                   std::vector<const DeclRefExpr*>* spanWrites = nullptr) const;
  // SLV-125: e, a std::span<T> parameter of the function, of dynamic
  // extent, whose elements are integers (every bit pattern a value), or
  // nullptr.
  const DeclRefExpr* writableIntegerSpan(const Expr* e) const;
  Text searchRange(const CXXForRangeStmt& rf, const std::string& at, const std::string& i, const std::string& decl,
                   const std::string& n);

  // SLV-127: `for (T k = K0; k < E; ++k) <round>` (or k++, k += 1,
  // k = k + 1), k an integer of the type of E, E a constant, a variable
  // or x.size() of a path, and the round a search round in which k is
  // read only (it is declared outside the round).
  struct SearchFor {
    const VarDecl* counter = nullptr;
  };
  std::optional<SearchFor> searchFor(const ForStmt& f) const;
  Text searchLoop(const ForStmt& f, const SearchFor& s, const std::string& at);
  std::optional<llvm::APSInt> constantBound(const Expr* e) const;
  Text sliceStep(const ForStmt& f, std::uint64_t trips, const std::string& init, const std::string& body,
                 const std::string& inc, const std::string& at);
  static bool onlyRead(const VarDecl& v, const Stmt* body);
  static bool iteratorCondition(const Stmt* s);

  struct LoopCounter {
    std::string decl;
    std::string check;
  };
  LoopCounter loopCounter(const std::string& at, bool doLoop, std::optional<std::uint64_t> trips = std::nullopt,
                          SourceLocation loc = {}, bool container = false, bool atMost = false,
                          bool sized = false);
  static std::string loopBody(const std::string& body);
  Text positionLoop(const ForStmt& f, const array_positions::Loop& loop, const std::string& at);
  Text rangeFor(const CXXForRangeStmt& rf, const std::string& at);
  const Expr* forwardedRange(const CXXForRangeStmt& rf, const VarDecl** bound = nullptr);
  Text rangeForOver(const CXXForRangeStmt& rf, const std::string& at, const Expr* range, bool forwarded);
  std::optional<Text> viewRangeFor(const CXXForRangeStmt& rf, const std::string& at);
  Text viewCallable(const Expr* callable, const std::string& element, QualType elementType);
  Text loopCondition(const Expr* cond);
  bool isVectorSize(const Expr* e) const;
  std::expected<std::pair<std::string, std::string>, std::string> elementAddress(const Expr* e);
  std::optional<std::string> copyChangesMeaning(const VarDecl& ref, const Expr& object);
  std::optional<std::string> copyChangesMeaning(const VarDecl& ref, const CallExpr& call);
  std::optional<std::string> copyChangesMeaning(const VarDecl& ref, const CallExpr* callp, const Expr* object);
  Text local(const VarDecl& vd);
  // SLV-176: local string streams whose text the proof follows.
  std::map<const VarDecl*, bool> knownStreams_;
  // SLV-179: local vectors whose reserved capacity is followed, and those
  // whose declaration is being written.
  std::map<const VarDecl*, bool> capacityFloors_;
  std::set<const VarDecl*> capacityFloorDecl_;
  bool capacityFloor(const VarDecl& vd);
  const VarDecl* capacityFloorOf(const Expr* object);
  // SLV-182: local unordered containers whose bucket count is a variable,
  // and those whose declaration is being written.
  std::map<const VarDecl*, bool> bucketStates_;
  std::set<const VarDecl*> bucketStateDecl_;
  bool bucketState(const VarDecl& vd);
  const VarDecl* bucketStateOf(const Expr* object);
  std::string bucketLeast(const std::string& o) const;
  QualType knownStreamString(const VarDecl& vd);
  bool knownStream(const VarDecl& vd);
  const Stmt* streamUseParent(const Stmt* e, const Stmt** child);
  static bool statementSlot(const Stmt* up, const Stmt* c);
  bool knownStreamUse(const DeclRefExpr& dr);
  bool readTarget(const Expr* t);
  Text knownStreamStruct(const VarDecl& vd);
  static std::string knownStreamPrefix(const std::string& structName);
  std::string knownStreamGrow(const VarDecl& vd);
  Text knownStreamLocal(const VarDecl& vd);
  Text knownStreamRead(const VarDecl& vd, const InputExpr& in, bool negated);
  Text knownStreamWrite(const VarDecl& vd, const Expr* chain);
  std::optional<Text> knownStreamMember(const Expr* e);
  std::string nondet(const std::string& ct);
  std::string freeOrder(const std::string& type = "_Bool");
  static std::string mangled(const std::string& ct);
  bool hasRefFields(const CXXRecordDecl* rd, int depth = 0);
  Text havocSpan(const ClassTemplateSpecializationDecl& spec, const std::string& target);
  // assumeInvariants: the new values keep the type invariants (SLV-19),
  // where every function that may have written them checks them on exit.
  Text havocInto(QualType t, const std::string& target, bool writable, bool assumeInvariants = false);
  Text dispatchCall(const CallExpr& c, const CXXMethodDecl& md, unsigned first);
  static bool returnsOwnClass(const FunctionDecl& fd);
  Text dynamicCastTest(const CXXDynamicCastExpr& dc);
  // SLV-164: D for a method of a CRTP base B = Base<D> that casts *this to
  // D (B has no fields); null otherwise. Its self is the D object.
  static const CXXRecordDecl* crtpDerived(const CXXMethodDecl& md);
  QualType selfTypeOf(const CXXMethodDecl& md) const;
  static bool returnsPath(const FunctionDecl& fd, int depth = 0);
  static bool returnsLiteral(const FunctionDecl& fd, int depth = 0);
  Text pointerCType(QualType t);
  Text returnCType();
  Text nullableStruct(QualType pointee);
  Text returnValue(const Expr* e);
  std::expected<std::pair<std::string, std::string>, std::string> getIfSlot(const CallExpr& c, QualType pointee);
  Text getIf(const VarDecl& vd);

  const FunctionDecl& fd_;

  // SLV-94: funktionen vars return översätts just nu: fd_, eller operator()
  // i en lambda (lambdaFunction).
  const FunctionDecl* returnOf_ = &fd_;
  const CXXMethodDecl* contractOf_ = nullptr;

  // fd_ är gränssnittskontraktet för den här metoden
  ASTContext& ctx_;
  const SourceManager& sm_;
  TranslateOptions options_;
  // SLV-125: steps' contracts by canonical declaration (null: none), and
  // USRs of steps defined in another unit whose contract is not known yet.
  mutable std::map<const FunctionDecl*, std::optional<StepContract>> stepContracts_;
  mutable std::set<std::string> stepsWanted_;
  // keptSizeNote: take every container passed to a step as keeping its size.
  mutable bool assumeKeptSize_ = false;

  // Under testramens antaganden, fälten som programmet kan läsa (annars nullptr: allt).
  const std::set<const FieldDecl*>* reads_ = nullptr;
  unsigned sideEffectMarks_ = 0;

           // STN-20: markörer för inre sidoeffekter
  std::vector<std::string> issuedMarks_;
  CFunction out_;
  void openRound(const std::string& what, const std::string& at);
  Self self_ = Self::none;
  std::string selfName_ = "self";  // the C name of *this (SelfAsObject)
  std::set<const VarDecl*> pointers_;
  const Expr* refFieldTarget(const Expr* e) const;

  // T&-parametrar och lokala referenser: pekare i C
  std::map<std::string, std::string> shadows_;

  // pork_sh_<param>: kopior efter gränssnittsanrop (SLV-59)
  std::set<const VarDecl*> nullables_;

  // get_if-pekare: pekare i C, används som pekare
  std::set<const VarDecl*> observing_;
  // SLV-160: a local function pointer (STN-203) is the index of its target
  // among the functions it is given.
  std::map<const VarDecl*, std::vector<const FunctionDecl*>> fnPointers_;
  // SLV-174: local std::function values, by group of locals a copy joins.
  using FunctionTarget = pork::StdFunctionTarget;
  using FunctionGroup = pork::StdFunctionGroup;
  using FunctionSource = pork::StdFunctionSource;
  std::map<const VarDecl*, std::shared_ptr<FunctionGroup>> stdFunctions_;
  bool stdFunctionsScanned_ = false;
  void scanStdFunctions();
  void captureReason(FunctionGroup& g);
  Text stdFunctionParameterInput(const ParmVarDecl& p, const std::string& slot, std::string& setup,
                                 std::vector<std::string>& suffixes);  // SLV-241
  Text stdFunctionParamArgument(const ParmVarDecl& param, const Expr* arg);  // SLV-241
  Text capturedHavoc(const ParmVarDecl& p);  // SLV-241
  std::expected<FunctionSource, std::string> functionSource(const VarDecl& v, const Expr* e, bool converting);
  const VarDecl* stdFunctionVar(const Expr* e);
  std::string captureSlot(const VarDecl& v, std::size_t j, const VarDecl& captured);
  Text giveStdFunction(const VarDecl& v, const FunctionSource& s);
  Text stdFunctionLocal(const VarDecl& vd);
  std::optional<Text> stdFunctionCallExpr(const CallExpr& c);
  Text stdFunctionInvoke(const VarDecl& v, const std::vector<std::string>& args, SourceLocation at);
  const Expr* callableArg(const Expr* e);
  std::optional<Text> stdFunctionElementCall(const Expr* arg, const std::string& elem, QualType et, bool ordered,
                                             SourceLocation at, QualType* result);
  Text functionPointerLocal(const VarDecl& vd);
  const std::vector<const FunctionDecl*>* functionPointerVar(const Expr* e) const;
  std::optional<Text> functionPointerAssign(const BinaryOperator& b);
  std::optional<Text> functionPointerCall(const CallExpr& c);
  Text targetsCall(const std::vector<const FunctionDecl*>& targets, const std::string& sel, const std::string& args,
                   SourceLocation at);
  // SLV-172: a function name or a local function pointer as an algorithm's callable.
  struct Callable {
    std::vector<const FunctionDecl*> targets;
    std::string sel;
  };
  std::optional<Callable> functionCallable(const Expr* e);
  Text functionPointerArgument(const ParmVarDecl& param, const Expr* arg);  // SLV-173

  // SLV-50: pekarparametrar och lokala pekare, pekare i C
  std::set<unsigned> nonNullParams_;
  TranslationSignature describeSignature() const;
  // STN-187: main's copy of argc and argv, the C function's parameter.
  const VarDecl* argvCopy_ = nullptr;

    // STN-112: pekarparametrar som inte är null
  std::map<const CallExpr*, std::string> olds_;

  // SLV-51: PORK_OLD -> kopian från ingången
  std::map<const VarDecl*, const LambdaExpr*> lambdaVars_;
  std::map<const VarDecl*, Task> tasks_;  // SLV-159
  // SLV-159: local std::vector<std::future<R>> and std::vector<std::jthread>,
  // the push_back/emplace_back that start their tasks, the range-for
  // variables over their futures, and the element types (R, or nothing).
  std::set<const VarDecl*> taskVectors_;
  std::map<const Expr*, Task> vectorTasks_;
  std::set<const VarDecl*> taskElements_;
  std::set<const Type*> taskElementTypes_;
  std::map<const VarDecl*, const Expr*> searchRanges_;
  std::map<const VarDecl*, const Expr*> iters_;
  // SLV-180: `auto r = m.equal_range(k)`: the container of r.first and r.second.
  std::map<const VarDecl*, const Expr*> rangePairs_;
  std::optional<std::expected<Iter, std::string>> rangePairIter(const Expr* e);
  // SLV-181: local reverse iterators: the index of their base iterator.
  std::map<const VarDecl*, const Expr*> revIters_;
  std::optional<std::expected<Iter, std::string>> revIterOf(const Expr* e);
  Text revDeref(const Expr* e);
  std::optional<Text> reverseCall(const CallExpr& c);
  // SLV-134: std::array iterator variable -> the array and its N
  std::map<const VarDecl*, std::pair<const Expr*, std::uint64_t>> arrayIters_;

  // SLV-48: iteratorvariabel -> behållaren
  std::map<const CXXMethodDecl*, std::string> lambdaNames_;
  std::string lambdaDefs_;
  // SLV-18: each lambda's C name and definition, in the order they were
  // defined (an inner lambda before the one that calls it), for the
  // copies a contract uses (assumedLambdas).
  std::vector<std::pair<std::string, std::string>> lambdaDefList_;
  // SLV-52: calls of the lambdas that capture nothing with arbitrary
  // scalar arguments (out_.lambdaEntry).
  std::string lambdaProbes_;

  // Only live while translating a contract expression. Calls made here
  // are recorded in contractCallees. Assumed posts guard arithmetic (SLV-18).
  bool inContract_ = false;
  bool assumedPost_ = false;
  PostNames overrides_;  // entry values and the current POST lambda parameter

  // Emitted at each return, after translation of the contracts has finished.
  std::string postCheck_;
  // SLV-244: the expression is evaluated once, after all preconditions.
  std::optional<ExceptionalExit> declaredExit_;
  bool exitScope(const Stmt* s) const;
  std::optional<ExceptionalExit> calleeExit(const FunctionDecl* fd) const;
  const CXXRecordDecl* recordNamed(const std::string& qualified) const;
  std::optional<Text> exitStatement(const Stmt* s, const std::string& at);
  Text exitCall(const Stmt* s, const CallExpr& call, const ExceptionalExit& exit, const std::string& at);
  Text exitReceiver(const CXXMemberCallExpr& call);
  bool plainLocalObject(const VarDecl& v) const;
  const CallExpr* exitResult_ = nullptr;
  std::string exitValue_;
  std::string exitGuard_;
  std::string exitSignature_;
  std::string exitTransfer(QualType thrown, const std::string& type);
  std::string escapeCheck(const CXXThrowExpr& te, const std::string& type);

  std::set<std::string> types_;

        // deklarerade structar och hjälpfunktioner
  OwningFields owning_;

                // SLV-75: ägande pekarfält (STN-106)
  // SLV-74: destruktoranrop för lokaler med egen destruktor, ett omfång per
  // block; break/continue förstör omfången innanför loopen/switchen.
  std::vector<std::vector<std::string>> scopes_;
  std::set<const CallExpr*> releaseConsumed_;  // SLV-75: release() calls whose result is taken over

  // SLV-43, STN-175: the try blocks the statement being translated is in.
  struct TryFrame {
    unsigned id;
    const CXXTryStmt* ts;
    std::size_t depth;        // scopes_.size() at the try block
    std::vector<bool> used;   // a check jumps to handler k
    std::vector<bool> ownWhat;  // ... with a class that overrides what()
  };

  // The exception objects of the handlers being translated, with the C
  // name of the char that e.what() points to (caughtObject).
  std::map<const VarDecl*, std::string> caught_;
  std::vector<TryFrame> tries_;
  unsigned tryCount_ = 0;
  unsigned handlerDepth_ = 0;

  // > 0 inside a handler (SLV-52)
  std::vector<std::size_t> breakDepth_, continueDepth_;
  const Stmt* directChild_ = nullptr;

  // satsen som står direkt i det innersta blocket
  std::set<std::string> recordsInProgress_;

  // record() på väg ner (rekursiva typer, STN-63)
  unsigned loops_ = 0;
  // SLV-46: the base parts of derived objects passed to a call as a
  // non-const base: declared before the call, written back after it.
  struct BasePart {
    std::string before;
    std::string after;
  };
  std::vector<BasePart>* baseParts_ = nullptr;

                 // unika loopvariabler i harnessen
  // SLV-125: translating the unrolled variant of an induction loop.
  bool unrolling_ = false;
  // Generated induction block and its executable branch for a direct span traversal.
  std::vector<std::pair<std::string, std::string>> spanLoops_;

  // A statement's reach marker, kept when the statement is translated again.
  std::map<const Stmt*, unsigned> reachIds_;
  std::map<const CXXRecordDecl*, bool> holdsShared_;
  std::map<const CXXRecordDecl*, bool> holdsFunctionMember_;

  // SLV-118
  bool allowUnusedPointer_ = false;

  // SLV-117: unusedPointerId reads the field
  unsigned inputBounds_ = 0;

           // användningar av inputBound()
  bool otherBound_ = false;
};

}  // namespace pork::ctranslate
