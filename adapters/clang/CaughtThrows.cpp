#include "CaughtThrows.hpp"

#include <clang/AST/ExprCXX.h>
#include <clang/AST/RecursiveASTVisitor.h>
#include <clang/AST/StmtCXX.h>
#include <clang/Basic/SourceManager.h>

#include <set>
#include <vector>

using namespace clang;

namespace pork {
namespace {

// The throw-expressions of a body with a class operand, not in a lambda.
struct Throws : RecursiveASTVisitor<Throws> {
  std::vector<const CXXThrowExpr*> found;
  bool TraverseLambdaExpr(LambdaExpr*) { return true; }
  bool VisitCXXThrowExpr(CXXThrowExpr* t) {
    if (t->getSubExpr() != nullptr && t->getSubExpr()->getType()->getAsCXXRecordDecl() != nullptr) found.push_back(t);
    return true;
  }
};

bool catches(const CXXCatchStmt& h, const CXXRecordDecl& thrown) {
  if (h.getExceptionDecl() == nullptr) return true;  // catch (...)
  const CXXRecordDecl* hc = h.getCaughtType().getNonReferenceType()->getAsCXXRecordDecl();
  if (hc == nullptr) return false;
  if (thrown.getCanonicalDecl() == hc->getCanonicalDecl()) return true;
  return thrown.hasDefinition() && thrown.isDerivedFrom(hc);
}

struct Callees : RecursiveASTVisitor<Callees> {
  std::vector<const FunctionDecl*> found;
  bool TraverseLambdaExpr(LambdaExpr*) { return true; }
  bool VisitCallExpr(CallExpr* c) {
    if (const FunctionDecl* callee = c->getDirectCallee()) found.push_back(callee);
    return true;
  }
};

// A throw that leaves a function with a non-throwing exception
// specification calls std::terminate ([except.spec]); a destructor counts
// as one whatever it says.
bool stopsThrows(const FunctionDecl& fd) {
  if (isa<CXXDestructorDecl>(fd)) return true;
  const auto* proto = fd.getType()->getAs<FunctionProtoType>();
  return proto != nullptr && proto->isNothrow();
}

// A throw a call can reach, with the function it is in; `terminates` when
// it would pass through a function that stopsThrows on the way out.
struct Reached {
  const CXXThrowExpr* thrown;
  const FunctionDecl* in;
  bool terminates;
};

// The throws of `fd`'s body and of the functions it calls, at any depth
// (each function once per value of `terminates`: reached both ways, its
// throws are listed both ways).
void throwsFrom(const FunctionDecl& fd, bool terminates, std::set<std::pair<const FunctionDecl*, bool>>& seen,
                std::vector<Reached>& out) {
  const FunctionDecl* def = fd.getDefinition();
  if (def == nullptr || def->getBody() == nullptr) return;
  terminates = terminates || stopsThrows(*def) || stopsThrows(fd);
  if (!seen.insert({def->getCanonicalDecl(), terminates}).second) return;
  Throws throws;
  throws.TraverseStmt(def->getBody());
  for (const CXXThrowExpr* t : throws.found) out.push_back({t, def, terminates});
  Callees callees;
  callees.TraverseStmt(def->getBody());
  for (const FunctionDecl* c : callees.found) throwsFrom(*c, terminates, seen, out);
}

struct HasTry : RecursiveASTVisitor<HasTry> {
  bool found = false;
  bool TraverseLambdaExpr(LambdaExpr*) { return true; }
  bool VisitCXXTryStmt(CXXTryStmt*) {
    found = true;
    return false;
  }
};

struct Calls : RecursiveASTVisitor<Calls> {
  using Site = std::pair<std::string, unsigned>;
  const SourceManager& sm;
  std::vector<const CXXTryStmt*> tries{};
  std::map<Site, std::string> caught{};
  std::set<Site> uncaught{};

  explicit Calls(const SourceManager& s) : sm(s) {}
  bool TraverseLambdaExpr(LambdaExpr*) { return true; }
  // Only the try block is guarded by the handlers, not the handlers.
  bool TraverseCXXTryStmt(CXXTryStmt* t) {
    tries.push_back(t);
    TraverseStmt(t->getTryBlock());
    tries.pop_back();
    for (unsigned k = 0; k < t->getNumHandlers(); ++k) TraverseStmt(t->getHandler(k));
    return true;
  }
  // Every throw a call can reach, at any depth: caught when a handler
  // around this call catches its class. A site some call reaches without
  // such a handler is not caught (the throw may leave the function).
  bool VisitCallExpr(CallExpr* c) {
    const FunctionDecl* callee = c->getDirectCallee();
    if (callee == nullptr) return true;
    std::set<std::pair<const FunctionDecl*, bool>> seen;
    std::vector<Reached> throws;
    throwsFrom(*callee, false, seen, throws);
    for (const auto& [t, in, terminates] : throws) {
      const CXXRecordDecl* thrown = t->getSubExpr()->getType()->getAsCXXRecordDecl();
      bool handled = false;
      for (auto it = tries.rbegin(); it != tries.rend() && !handled; ++it)
        for (unsigned k = 0; k < (*it)->getNumHandlers() && !handled; ++k)
          handled = catches(*(*it)->getHandler(k), *thrown);
      PresumedLoc p = sm.getPresumedLoc(sm.getExpansionLoc(t->getBeginLoc()));
      if (!p.isValid()) continue;
      Site site{std::string(p.getFilename()), p.getLine()};
      if (handled && !terminates)
        caught.emplace(site, in->getQualifiedNameAsString());
      else
        uncaught.insert(site);
    }
    return true;
  }
};

}  // namespace

std::map<std::pair<std::string, unsigned>, std::string> caughtThrows(const FunctionDecl& fd) {
  if (fd.getBody() == nullptr) return {};
  HasTry hasTry;
  hasTry.TraverseStmt(fd.getBody());
  if (!hasTry.found) return {};
  Calls calls(fd.getASTContext().getSourceManager());
  calls.TraverseStmt(fd.getBody());
  // The function's own throws (a recursive call reaches them too) are
  // never counted as caught: one outside a try block is its own error.
  Throws own;
  own.TraverseStmt(fd.getBody());
  for (const CXXThrowExpr* t : own.found) {
    PresumedLoc p = fd.getASTContext().getSourceManager().getPresumedLoc(
        fd.getASTContext().getSourceManager().getExpansionLoc(t->getBeginLoc()));
    if (p.isValid()) calls.uncaught.insert({std::string(p.getFilename()), p.getLine()});
  }
  for (const auto& site : calls.uncaught) calls.caught.erase(site);
  return std::move(calls.caught);
}

}  // namespace pork
