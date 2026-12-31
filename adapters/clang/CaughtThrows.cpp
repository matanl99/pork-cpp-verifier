#include "CaughtThrows.hpp"

#include <clang/AST/ASTContext.h>
#include <clang/AST/ExprCXX.h>
#include <clang/AST/ParentMapContext.h>
#include <clang/AST/RecursiveASTVisitor.h>
#include <clang/AST/StmtCXX.h>
#include <clang/Basic/SourceManager.h>

#include <algorithm>
#include <set>
#include <string_view>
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

// The standard-library calls whose throw the translation models (a check
// that leaves through an enclosing handler, else fails with its message):
// the class, the member, the start of the check's message, and the
// exception with its bases ([std.exceptions]). Other modeled throws
// (std::deque::at, std::map::at, std::expected::value, std::get, ...) are
// not listed: in a called function they stay errors.
struct Modeled {
  std::string_view record, member, message;
  std::vector<std::string_view> classes;
};
const std::vector<Modeled>& modeledThrows() {
  static const std::vector<Modeled> table = {
      {"std::vector", "at", "precondition of 'std::vector::at'",
       {"std::out_of_range", "std::logic_error", "std::exception"}},  // [vector.overview], [sequence.reqmts]
      {"std::array", "at", "precondition of 'std::array::at'",
       {"std::out_of_range", "std::logic_error", "std::exception"}},  // [array.overview], [sequence.reqmts]
      {"std::optional", "value", "std::optional::value throws std::bad_optional_access",
       {"std::bad_optional_access", "std::exception"}},  // [optional.observe], [optional.bad.access]
  };
  return table;
}

const Modeled* modeledThrow(const CallExpr& c) {
  const auto* mc = dyn_cast<CXXMemberCallExpr>(&c);
  const CXXMethodDecl* md = mc != nullptr ? mc->getMethodDecl() : nullptr;
  if (md == nullptr || md->getParent() == nullptr || !md->getDeclName().isIdentifier()) return nullptr;
  const std::string record = md->getParent()->getQualifiedNameAsString();
  for (const Modeled& m : modeledThrows())
    if (record == m.record && std::string_view(md->getName()) == m.member) return &m;
  return nullptr;
}

bool catchesModeled(const CXXCatchStmt& h, const Modeled& m) {
  if (h.getExceptionDecl() == nullptr) return true;  // catch (...)
  const CXXRecordDecl* hc = h.getCaughtType().getNonReferenceType()->getAsCXXRecordDecl();
  if (hc == nullptr) return false;
  const std::string name = hc->getQualifiedNameAsString();
  return std::ranges::find(m.classes, name) != m.classes.end();
}

bool catches(const CXXCatchStmt& h, const CXXRecordDecl& thrown) {
  if (h.getExceptionDecl() == nullptr) return true;  // catch (...)
  const CXXRecordDecl* hc = h.getCaughtType().getNonReferenceType()->getAsCXXRecordDecl();
  if (hc == nullptr) return false;
  if (thrown.getCanonicalDecl() == hc->getCanonicalDecl()) return true;
  return thrown.hasDefinition() && thrown.isDerivedFrom(hc);
}

// The calls of a body, not in a lambda; a modeled standard-library call
// apart, with the lines the translation may give its check: the call's and
// its statement's (a #line directive starts each statement).
struct Callees : RecursiveASTVisitor<Callees> {
  struct ModeledCall {
    const Modeled* model;
    std::vector<SourceLocation> at;
  };
  ASTContext& ctx;
  std::vector<const FunctionDecl*> found{};
  std::vector<ModeledCall> modeled{};
  explicit Callees(ASTContext& c) : ctx(c) {}
  bool TraverseLambdaExpr(LambdaExpr*) { return true; }
  bool VisitCallExpr(CallExpr* c) {
    if (const Modeled* m = modeledThrow(*c)) {
      ModeledCall call{m, {c->getBeginLoc()}};
      DynTypedNode node = DynTypedNode::create(*c);
      for (;;) {
        auto parents = ctx.getParents(node);
        if (parents.empty()) break;
        node = parents[0];
        if (node.get<VarDecl>() != nullptr) continue;  // its initializer: on to the DeclStmt
        const Stmt* s = node.get<Stmt>();
        if (s == nullptr) break;
        if (!isa<Expr>(s)) {
          call.at.push_back(s->getBeginLoc());
          break;
        }
      }
      modeled.push_back(std::move(call));
      return true;
    }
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
  const CXXThrowExpr* thrown;  // or
  const Modeled* model;
  std::vector<SourceLocation> at;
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
  for (const CXXThrowExpr* t : throws.found) out.push_back({t, nullptr, {t->getBeginLoc()}, def, terminates});
  Callees callees(def->getASTContext());
  callees.TraverseStmt(def->getBody());
  for (const auto& [model, at] : callees.modeled) out.push_back({nullptr, model, at, def, terminates});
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
  using ModeledSite = std::tuple<std::string, unsigned, std::string>;
  const SourceManager& sm;
  std::vector<const CXXTryStmt*> tries{};
  std::map<Site, std::string> caught{};
  std::set<Site> uncaught{};
  std::map<ModeledSite, std::string> caughtModeled{};
  std::set<ModeledSite> uncaughtModeled{};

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
    for (const auto& [t, model, at, in, terminates] : throws) {
      const CXXRecordDecl* thrown = t != nullptr ? t->getSubExpr()->getType()->getAsCXXRecordDecl() : nullptr;
      bool handled = false;
      for (auto it = tries.rbegin(); it != tries.rend() && !handled; ++it)
        for (unsigned k = 0; k < (*it)->getNumHandlers() && !handled; ++k)
          handled = thrown != nullptr ? catches(*(*it)->getHandler(k), *thrown)
                                      : catchesModeled(*(*it)->getHandler(k), *model);
      for (SourceLocation loc : at) {
        PresumedLoc p = sm.getPresumedLoc(sm.getExpansionLoc(loc));
        if (!p.isValid()) continue;
        if (model != nullptr) {
          ModeledSite site{std::string(p.getFilename()), p.getLine(), std::string(model->message)};
          if (handled && !terminates)
            caughtModeled.emplace(site, in->getQualifiedNameAsString());
          else
            uncaughtModeled.insert(site);
          continue;
        }
        Site site{std::string(p.getFilename()), p.getLine()};
        if (handled && !terminates)
          caught.emplace(site, in->getQualifiedNameAsString());
        else
          uncaught.insert(site);
      }
    }
    return true;
  }
};

}  // namespace

CaughtThrowSites caughtThrows(const FunctionDecl& fd) {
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
  // So are its own modeled calls: one the translation leaves to a local
  // handler has no failure, one outside a try block is its own error.
  Callees ownCalls(fd.getASTContext());
  ownCalls.TraverseStmt(fd.getBody());
  for (const auto& [model, at] : ownCalls.modeled)
    for (SourceLocation loc : at) {
      PresumedLoc p = fd.getASTContext().getSourceManager().getPresumedLoc(
          fd.getASTContext().getSourceManager().getExpansionLoc(loc));
      if (p.isValid()) calls.uncaughtModeled.insert({std::string(p.getFilename()), p.getLine(), std::string(model->message)});
    }
  for (const auto& site : calls.uncaught) calls.caught.erase(site);
  for (const auto& site : calls.uncaughtModeled) calls.caughtModeled.erase(site);
  return {std::move(calls.caught), std::move(calls.caughtModeled)};
}

}  // namespace pork
