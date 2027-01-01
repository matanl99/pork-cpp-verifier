// SLV-259 (--heap): ghost counters for the heap a call requests. A request
// adds to the live count and raises the peak; a release subtracts. Each
// counted request names the expression that makes it, and a request of
// the function that no translation counted makes the bound unknown
// (CFunction::heapUncounted), so that no request is left out.
#include <clang/AST/DynamicRecursiveASTVisitor.h>
#include <clang/AST/ExprCXX.h>

#include <optional>

#include "Translator.hpp"

using namespace clang;

namespace pork::ctranslate {

namespace {

// The counters live only in a heap query (PORK_HEAP_BOUND, SLV-260). In
// any other program the macros are empty, and their arguments are not
// evaluated. A product, sum or count outside 64 bits sets the overflow
// flag, which makes the bound unknown.
constexpr const char* kHeapDecls = R"(#ifdef PORK_HEAP_BOUND
static long long pork_heap_live;
static long long pork_heap_peak;
static _Bool pork_heap_overflow;
static void pork_heap_request(unsigned long long n)
{
  long long s;
  if (n > 9223372036854775807ull || __builtin_add_overflow(pork_heap_live, (long long)n, &s)) {
    pork_heap_overflow = 1;
    return;
  }
  pork_heap_live = s;
  if (s > pork_heap_peak) pork_heap_peak = s;
}
static void pork_heap_release(unsigned long long n)
{
  long long s;
  if (n > 9223372036854775807ull || __builtin_sub_overflow(pork_heap_live, (long long)n, &s)) {
    pork_heap_overflow = 1;
    return;
  }
  pork_heap_live = s;
}
static unsigned long long pork_heap_elements(unsigned long long count, unsigned long long size,
                                             unsigned long long cookie)
{
  unsigned long long b;
  if (__builtin_mul_overflow(count, size, &b) || __builtin_add_overflow(b, cookie, &b)) {
    pork_heap_overflow = 1;
    return 0;
  }
  return b;
}
/* SLV-259: a std::vector's ghost capacity c, read as at least its size
   (an input's c is any value from its size up). An insertion of n that
   does not fit requests s + max(s, n) elements, then releases the old c;
   reserve(n) with n > c requests n, then releases c. */
static void pork_heap_grow(unsigned long *cap, unsigned long size, unsigned long n, unsigned long long elem)
{
  unsigned long c = *cap < size ? size : *cap;
  unsigned long len;
  if (n > c - size) {
    if (__builtin_add_overflow(size, size > n ? size : n, &len)) {
      pork_heap_overflow = 1;
      return;
    }
    pork_heap_request(pork_heap_elements(len, elem, 0));
    pork_heap_release(pork_heap_elements(c, elem, 0));
    c = len;
  }
  *cap = c;
}
static void pork_heap_reserve(unsigned long *cap, unsigned long size, unsigned long n, unsigned long long elem)
{
  unsigned long c = *cap < size ? size : *cap;
  if (n > c) {
    pork_heap_request(pork_heap_elements(n, elem, 0));
    pork_heap_release(pork_heap_elements(c, elem, 0));
    c = n;
  }
  *cap = c;
}
/* SLV-259: a std::string's ghost capacity c, at least its size and the
   small string's PORK_HEAP_SMALL_STRING (held in place, 0 in a new
   object). Growing to a length l > c requests max(l, 2c) + 1 bytes, then
   releases c + 1 if it was on the heap; a string built with l > small
   requests l + 1. */
static void pork_heap_string(unsigned long *cap, unsigned long size, unsigned long l)
{
  unsigned long c = *cap < size ? size : *cap;
  unsigned long n;
  if (c < PORK_HEAP_SMALL_STRING) c = PORK_HEAP_SMALL_STRING;
  if (l > c) {
    if (__builtin_mul_overflow(c, 2ul, &n) || l == ~0ul) {
      pork_heap_overflow = 1;
      return;
    }
    if (l > n) n = l;
    pork_heap_request(n + 1ull);
    if (c > PORK_HEAP_SMALL_STRING) pork_heap_release(c + 1ull);
    c = n;
  }
  *cap = c;
}
static void pork_heap_string_built(unsigned long *cap, unsigned long l)
{
  if (l > PORK_HEAP_SMALL_STRING) {
    pork_heap_request(l + 1ull);
    *cap = l;
  }
}
#define PORK_HEAP_NEW(n) pork_heap_request(n)
#define PORK_HEAP_FREE(n) pork_heap_release(n)
#define PORK_HEAP_ELEMENTS(count, size, cookie) pork_heap_elements((count), (size), (cookie))
#define PORK_HEAP_GROW(cap, size, n, elem) pork_heap_grow(&(cap), (size), (n), (elem))
#define PORK_HEAP_RESERVE(cap, size, n, elem) pork_heap_reserve(&(cap), (size), (n), (elem))
#define PORK_HEAP_STRING(cap, size, l) pork_heap_string(&(cap), (size), (l))
#define PORK_HEAP_STRING_BUILT(cap, l) pork_heap_string_built(&(cap), (l))
#else
#define PORK_HEAP_NEW(n) ((void)0)
#define PORK_HEAP_FREE(n) ((void)0)
#define PORK_HEAP_ELEMENTS(count, size, cookie) 0ull
#define PORK_HEAP_GROW(cap, size, n, elem) ((void)0)
#define PORK_HEAP_RESERVE(cap, size, n, elem) ((void)0)
#define PORK_HEAP_STRING(cap, size, l) ((void)0)
#define PORK_HEAP_STRING_BUILT(cap, l) ((void)0)
#endif
)";

bool makesUnique(const CallExpr& c) {
  const FunctionDecl* f = c.getDirectCallee();
  return f != nullptr && f->getQualifiedNameAsString().starts_with("std::make_unique");
}

}  // namespace

void Translator::heapDecls() { out_.decls.emplace_back("pork_heap", kHeapDecls); }

std::string Translator::heapBytes(QualType t) const {
  return std::to_string(ctx_.getTypeSizeInChars(t).getQuantity()) + "ull";
}

std::string Translator::heapRequest(const Expr& at, const std::string& bytes) {
  if (!options_.heap) return "";
  heapDecls();
  heapCounted_.insert(&at);
  return "PORK_HEAP_NEW(" + bytes + "); ";
}

// [expr.new], Itanium C++ ABI 2.7: new T[n] of a T with a non-trivial
// destructor stores the count before the elements.
std::string Translator::heapArrayRequest(const Expr& at, const std::string& count, QualType element) {
  if (!options_.heap) return "";
  const CXXRecordDecl* rd = ctx_.getBaseElementType(element)->getAsCXXRecordDecl();
  const bool cookie = rd != nullptr && rd->hasDefinition() && !rd->hasTrivialDestructor();
  return heapRequest(at, "PORK_HEAP_ELEMENTS((unsigned long long)(" + count + "), " + heapBytes(element) + ", " +
                             (cookie ? "PORK_HEAP_COOKIE" : "0ull") + ")");
}

std::string Translator::heapRelease(const std::string& bytes) {
  if (!options_.heap) return "";
  heapDecls();
  return "PORK_HEAP_FREE(" + bytes + "); ";
}

std::string Translator::heapArrayRelease(const std::string& count, QualType element) {
  if (!options_.heap) return "";
  const CXXRecordDecl* rd = ctx_.getBaseElementType(element)->getAsCXXRecordDecl();
  const bool cookie = rd != nullptr && rd->hasDefinition() && !rd->hasTrivialDestructor();
  return heapRelease("PORK_HEAP_ELEMENTS((unsigned long long)(" + count + "), " + heapBytes(element) + ", " +
                     (cookie ? "PORK_HEAP_COOKIE" : "0ull") + ")");
}

// The element type of a std::vector whose heap is counted: a scalar other
// than bool, whose elements allocate nothing (std::vector<bool> keeps words
// of bits, [vector.bool]).
static std::optional<QualType> countedVectorElement(const ClassTemplateSpecializationDecl& spec) {
  if (spec.getQualifiedNameAsString() != "std::vector" || spec.getTemplateArgs().size() == 0 ||
      spec.getTemplateArgs()[0].getKind() != TemplateArgument::Type)
    return std::nullopt;
  QualType t = spec.getTemplateArgs()[0].getAsType().getCanonicalType();
  if (!t->isScalarType() || t->isBooleanType()) return std::nullopt;
  return t;
}

// A std::string (char, std::allocator<char>): libstdc++'s small string.
static bool countedString(const ClassTemplateSpecializationDecl& spec) {
  if (spec.getQualifiedNameAsString() != "std::basic_string" || spec.getTemplateArgs().size() != 3) return false;
  const TemplateArgumentList& a = spec.getTemplateArgs();
  if (a[0].getKind() != TemplateArgument::Type || a[2].getKind() != TemplateArgument::Type) return false;
  const CXXRecordDecl* alloc = a[2].getAsType()->getAsCXXRecordDecl();
  return a[0].getAsType().getCanonicalType()->isCharType() &&
         !a[0].getAsType().getCanonicalType()->isWideCharType() && alloc != nullptr &&
         alloc->getQualifiedNameAsString() == "std::allocator";
}

// The "<what>@<file>:<line>" of the STN-270 event at `at`.
std::string Translator::heapSite(const std::string& what, SourceLocation at) const {
  const SourceManager& sm = ctx_.getSourceManager();
  PresumedLoc p = sm.getPresumedLoc(sm.getExpansionLoc(at));
  if (!p.isValid()) return "";
  return what + "@" + p.getFilename() + ":" + std::to_string(p.getLine());
}

std::string Translator::heapVectorField(const ClassTemplateSpecializationDecl& spec) {
  if (!options_.heap || (!countedVectorElement(spec) && !countedString(spec))) return "";
  return "#ifdef PORK_HEAP_BOUND\n  unsigned long pork_heap_cap;\n#endif\n";
}

// A call on a path to the vector, with arguments without side effects (the
// counting reads them once more), is counted, and its STN-270 event noted.
Text Translator::heapVectorCall(const CallExpr& c, const std::string& member, const Expr* object, unsigned first,
                                const ClassTemplateSpecializationDecl& spec) {
  if (!options_.heap || spec.getQualifiedNameAsString() != "std::vector") return "";
  const std::optional<QualType> element = countedVectorElement(spec);
  const bool grows = member == "push_back" || member == "emplace_back" || member == "reserve";
  // std::vector<bool> keeps words of bits, and other elements may
  // allocate themselves: the reason, for the gate (SLV-259).
  if (!element && grows && out_.heapUncounted.empty() && object != nullptr) {
    QualType t = object->getType().getNonReferenceType();
    if (t->isPointerType()) t = t->getPointeeType();
    const std::string type = t.getUnqualifiedType().getAsString(ctx_.getPrintingPolicy());
    out_.heapUncounted = type == "std::vector<bool>" ? type + " is not counted yet"
                                                     : "the elements of " + type + " are not counted yet";
  }
  if (!element || object == nullptr || !isPath(object) || object->HasSideEffects(ctx_)) return "";
  const unsigned nargs = c.getNumArgs() - first;
  std::string o;
  if (member == "push_back" || member == "emplace_back") {
    if (member == "push_back" ? nargs != 1 : nargs > 1) return "";
    TRY(p, objectExpr(object));
    o = "PORK_HEAP_GROW(" + p + ".pork_heap_cap, " + p + ".size, 1ul, " + heapBytes(*element) + ")";
  } else if (member == "reserve" && nargs == 1 && !c.getArg(first)->HasSideEffects(ctx_)) {
    TRY(p, objectExpr(object));
    TRY(n, expr(c.getArg(first)));
    o = "PORK_HEAP_RESERVE(" + p + ".pork_heap_cap, " + p + ".size, (unsigned long)(" + n + "), " +
        heapBytes(*element) + ")";
  } else {
    return "";
  }
  const std::string site = heapSite("std::vector::" + member, c.getBeginLoc());
  if (site.empty()) return "";
  heapDecls();
  out_.heapCounted.push_back(site);
  return o;
}

// The local variable of the function, by value, that `object` names or is
// a field of: a string the function builds. Another root (a parameter, a
// reference, a pointer, a global) holds a string whose capacity the
// caller chose.
static const VarDecl* builtHere(const Expr* object, const FunctionDecl& fd) {
  const Expr* e = object->IgnoreParenImpCasts();
  while (const auto* m = dyn_cast<MemberExpr>(e)) {
    if (m->isArrow()) return nullptr;
    e = m->getBase()->IgnoreParenImpCasts();
  }
  const auto* ref = dyn_cast<DeclRefExpr>(e);
  const auto* var = ref != nullptr ? dyn_cast<VarDecl>(ref->getDecl()) : nullptr;
  if (var == nullptr || isa<ParmVarDecl>(var) || !var->hasLocalStorage() || var->getType()->isReferenceType() ||
      var->getDeclContext() != &fd)
    return nullptr;
  return var;
}

// The name of the root of `object`, for a message.
static std::string rootName(const Expr* object) {
  const Expr* e = object->IgnoreParenImpCasts();
  while (true) {
    if (const auto* m = dyn_cast<MemberExpr>(e)) e = m->getBase()->IgnoreParenImpCasts();
    else if (const auto* u = dyn_cast<UnaryOperator>(e); u != nullptr && u->getOpcode() == UO_Deref)
      e = u->getSubExpr()->IgnoreParenImpCasts();
    else break;
  }
  if (const auto* ref = dyn_cast<DeclRefExpr>(e)) return ref->getDecl()->getNameAsString();
  if (isa<CXXThisExpr>(e)) return "this";
  return "";
}

// A call whose value is not used: an expression statement, alone or as
// the body of a statement (if (b) s += 'c';), or a for loop's increment.
// In an expression, a return, a declaration or a condition it is used.
static bool discardedResult(const Expr& call, ASTContext& ctx) {
  const Stmt* child = &call;
  auto parents = ctx.getParents(*child);
  const Stmt* parent = parents.size() == 1 ? parents[0].get<Stmt>() : nullptr;
  if (const auto* cleanups = dyn_cast_or_null<ExprWithCleanups>(parent)) {
    child = cleanups;
    auto up = ctx.getParents(*cleanups);
    parent = up.size() == 1 ? up[0].get<Stmt>() : nullptr;
  }
  if (parent == nullptr || isa<Expr, ReturnStmt, DeclStmt>(parent)) return false;
  if (const auto* s = dyn_cast<IfStmt>(parent)) return s->getCond() != child && s->getInit() != child;
  if (const auto* s = dyn_cast<WhileStmt>(parent)) return s->getCond() != child;
  if (const auto* s = dyn_cast<DoStmt>(parent)) return s->getCond() != child;
  if (const auto* s = dyn_cast<SwitchStmt>(parent)) return s->getCond() != child && s->getInit() != child;
  if (const auto* s = dyn_cast<ForStmt>(parent)) return s->getCond() != child && s->getInit() != child;
  return isa<CompoundStmt, LabelStmt, CaseStmt, DefaultStmt, AttributedStmt, CXXForRangeStmt>(parent);
}

// SLV-259: push_back(ch), append(x) and operator+=(x) of one character,
// literal or string, and reserve(n), on a string the function builds.
Text Translator::heapStringCall(const CallExpr& c, const std::string& member, const Expr* object, unsigned first,
                                const ClassTemplateSpecializationDecl& spec) {
  const bool grows = member == "push_back" || member == "append" || member == "operator+=" || member == "reserve";
  if (!options_.heap || !grows || !countedString(spec) || object == nullptr) return "";
  if (builtHere(object, fd_) == nullptr) {
    if (out_.heapUncounted.empty()) {
      const std::string root = rootName(object);
      out_.heapUncounted = "the capacity of input string " + (root.empty() ? std::string("") : "'" + root + "' ") +
                           "is not known";
    }
    return "";
  }
  if (!isPath(object) || object->HasSideEffects(ctx_) || c.getNumArgs() != first + 1) return "";
  // append and += give the string (a reference), which the model may give
  // as a value: counted only when the result is not used, so that the
  // counting, before it, changes no translation the proof needs.
  if ((c.getType()->isReferenceType() || c.isGLValue()) && !discardedResult(c, ctx_)) return "";
  const Expr* x = c.getArg(first);
  if (x->HasSideEffects(ctx_)) return "";
  TRY(o, objectExpr(object));
  std::string length;
  if (member == "reserve") {
    if (!x->getType()->isIntegerType()) return "";
    TRY(n, expr(x));
    length = "(unsigned long)(" + n + ")";
  } else if (x->getType()->isCharType()) {  // as converted for the call: push_back(70)
    length = o + ".size + 1ul";
  } else if (const auto* lit = dyn_cast<StringLiteral>(x->IgnoreParenImpCasts()); lit != nullptr && member != "push_back") {
    llvm::StringRef bytes = lit->getBytes().take_until([](char ch) { return ch == '\0'; });
    length = o + ".size + " + std::to_string(bytes.size()) + "ul";
  } else if (stringSpec(x->getType().getNonReferenceType()) != nullptr && member != "push_back") {
    TRY(s, expr(x));
    length = o + ".size + (" + s + ").size";
  } else {
    return "";
  }
  const std::string site = heapSite("std::basic_string::" + member, c.getBeginLoc());
  if (site.empty()) return "";
  heapDecls();
  out_.heapCounted.push_back(site);
  return "PORK_HEAP_STRING(" + o + ".pork_heap_cap, " + o + ".size, " + length + ")";
}

// SLV-259: std::string s = "..." requests the literal's length + 1 when it
// is longer than the small string.
Text Translator::heapStringBuilt(const CXXConstructExpr& c, const ClassTemplateSpecializationDecl& spec,
                                 const StringLiteral& lit, const std::string& value) {
  if (!options_.heap || !countedString(spec)) return value;
  const std::string site = heapSite("std::basic_string::basic_string", c.getBeginLoc());
  if (site.empty()) return value;
  const std::size_t n = lit.getBytes().take_until([](char ch) { return ch == '\0'; }).size();
  heapDecls();
  out_.heapCounted.push_back(site);
  TRY(name, cType(ctx_.getCanonicalTagType(&spec)));
  const std::string t = "pork_hs" + std::to_string(++loops_);
  return "({ " + name + " " + t + " = " + value + "; PORK_HEAP_STRING_BUILT(" + t + ".pork_heap_cap, " +
         std::to_string(n) + "ul); " + t + "; })";
}

// SLV-260: the property of a heap query, after the call in the harness.
// The peak never falls, so its value after the call is the largest one
// between the entry and the return.
void Translator::heapEntry(const std::string& harness) {
  if (!options_.heap) return;
  heapDecls();
  out_.heapEntry = harness + "  __CPROVER_input(" + quoted(kHeapPeakInput) + ", pork_heap_peak);\n  __CPROVER_input(" +
                   quoted(kHeapOverflowInput) + ", (int)pork_heap_overflow);\n  __CPROVER_assert(!pork_heap_overflow && " +
                   "pork_heap_peak <= PORK_HEAP_BOUND, " + quoted(kHeapMarker) + ");\n}\n";
}

// Every new-expression (other than a placement new into given storage)
// and every std::make_unique of the function, its default member
// initializers included, shall have been counted.
void Translator::findUncountedRequests() {
  if (!options_.heap || !out_.heapUncounted.empty()) return;
  struct Requests : DynamicRecursiveASTVisitor {
    std::vector<const Expr*> found;
    Requests() { ShouldVisitImplicitCode = true; }
    bool VisitCXXNewExpr(CXXNewExpr* e) override {
      const FunctionDecl* op = e->getOperatorNew();
      if (e->getNumPlacementArgs() == 0 || op == nullptr || !op->isReservedGlobalPlacementOperator())
        found.push_back(e);
      return true;
    }
    bool VisitCallExpr(CallExpr* c) override {
      if (makesUnique(*c)) found.push_back(c);
      return true;
    }
    bool TraverseCXXDefaultInitExpr(CXXDefaultInitExpr* e) override {
      return TraverseStmt(e->getExpr()) && DynamicRecursiveASTVisitor::TraverseCXXDefaultInitExpr(e);
    }
  } requests;
  requests.TraverseDecl(const_cast<FunctionDecl*>(&fd_));
  for (const Expr* e : requests.found) {
    if (heapCounted_.contains(e)) continue;
    std::string what = "std::make_unique";
    if (const auto* n = dyn_cast<CXXNewExpr>(e))
      what = "new " + n->getAllocatedType().getAsString(ctx_.getPrintingPolicy()) + (n->isArray() ? "[]" : "");
    out_.heapUncounted = what + " at line " +
                         std::to_string(ctx_.getSourceManager().getPresumedLineNumber(e->getBeginLoc())) + " (in " +
                         fd_.getQualifiedNameAsString() + ") is not counted yet";
    return;
  }
}

}  // namespace pork::ctranslate
