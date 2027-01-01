// SLV-259 (--heap): ghost counters for the heap a call requests. A request
// adds to the live count and raises the peak; a release subtracts. Each
// counted request names the expression that makes it, and a request of
// the function that no translation counted makes the bound unknown
// (CFunction::heapUncounted), so that no request is left out.
#include <clang/AST/DynamicRecursiveASTVisitor.h>
#include <clang/AST/ExprCXX.h>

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
#define PORK_HEAP_NEW(n) pork_heap_request(n)
#define PORK_HEAP_FREE(n) pork_heap_release(n)
#define PORK_HEAP_ELEMENTS(count, size, cookie) pork_heap_elements((count), (size), (cookie))
#else
#define PORK_HEAP_NEW(n) ((void)0)
#define PORK_HEAP_FREE(n) ((void)0)
#define PORK_HEAP_ELEMENTS(count, size, cookie) 0ull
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
