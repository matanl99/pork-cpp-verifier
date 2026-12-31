#pragma once

// STN-175: vägarna från ett try-block till dess hanterare.
//
// clangs CFG har ett block per try-sats vars terminator är satsen
// (`T: try ...`) och vars efterföljare är hanterarna. Utan AddEHEdges har det
// blocket inga föregångare, så hanterarna är oåtkomliga, och med AddEHEdges
// går kanterna bara ut efter anrop (inte konstruktorer) och efter anropet,
// inte före. Ett undantag kan lämna try-blocket i varje punkt där något kan
// kasta, med tillståndet där. Därför:
//
// - connectHandlers lägger en kant till try-blocket från ett block i det, så
//   att hanterarna är åtkomliga (och liveness går bakåt genom dem). Kanten
//   går från ett block med en efterföljare, så att ett villkors två
//   efterföljare (sant, falskt) förblir två.
// - Varje framåtanalys slår ihop tillståndet före och efter varje element i
//   try-blocket in i try-blocket (dispatch) och avslutar där livstiden för
//   try-blockets lokala variabler (de förstörs före hanteraren).
// - Bakåtanalyser (liveness) lägger till det som lever i hanterarna i varje
//   punkt i try-blocket.

#include "EnumSwitch.hpp"

#include <clang/AST/DynamicRecursiveASTVisitor.h>
#include <clang/AST/StmtCXX.h>
#include <clang/Analysis/CFG.h>

#include <algorithm>
#include <map>
#include <set>
#include <vector>

namespace pork {

struct TryPaths {
  // Varje sats i ett try-block (alla nivåer) -> try-blocken (dispatch-blocken)
  // den ligger i, innersta först.
  std::map<const clang::Stmt*, std::vector<const clang::CFGBlock*>> dispatchOf;
  // Dispatch-block -> lokala variabler deklarerade i try-blocket.
  std::map<const clang::CFGBlock*, std::set<const clang::VarDecl*>> localsOf;

  bool empty() const { return localsOf.empty(); }
  const std::vector<const clang::CFGBlock*>* dispatches(const clang::Stmt* s) const {
    auto it = dispatchOf.find(s);
    return it == dispatchOf.end() ? nullptr : &it->second;
  }
  bool isDispatch(const clang::CFGBlock* b) const { return localsOf.contains(b); }
};

inline const clang::CXXTryStmt* tryOf(const clang::CFGBlock& b) {
  return llvm::dyn_cast_or_null<clang::CXXTryStmt>(b.getTerminatorStmt());
}

// Try-blocken i cfg, utan att ändra den.
inline TryPaths tryPaths(const clang::CFG& cfg) {
  using namespace clang;
  TryPaths out;
  struct Collect : DynamicRecursiveASTVisitor {
    Collect() { ShouldVisitLambdaBody = false; }
    std::vector<const Stmt*> stmts;
    std::set<const VarDecl*> locals;
    bool VisitStmt(Stmt* s) override {
      stmts.push_back(s);
      return true;
    }
    bool VisitVarDecl(VarDecl* v) override {
      if (v->hasLocalStorage()) locals.insert(v);
      return true;
    }
  };
  // Innersta först: ett yttre try-block läggs till efter ett inre, så sortera
  // efter storleken på try-blocket (ett inre är mindre).
  std::vector<std::pair<std::size_t, const CFGBlock*>> order;
  std::map<const CFGBlock*, std::vector<const Stmt*>> stmtsOf;
  for (const CFGBlock* b : cfg) {
    const CXXTryStmt* t = tryOf(*b);
    if (t == nullptr) continue;
    Collect c;
    c.TraverseStmt(const_cast<CompoundStmt*>(t->getTryBlock()));
    order.emplace_back(c.stmts.size(), b);
    stmtsOf[b] = std::move(c.stmts);
    out.localsOf[b] = std::move(c.locals);
  }
  std::sort(order.begin(), order.end());
  for (const auto& [size, b] : order)
    for (const Stmt* s : stmtsOf[b]) out.dispatchOf[s].push_back(b);
  return out;
}

// Gör hanterarna åtkomliga: en kant till varje dispatch-block från ett block
// vars sista sats ligger i try-blocket och som har högst en efterföljare
// (finns inget sådant: från det första blocket med en sats i try-blocket).
inline void connectHandlers(clang::CFG& cfg) {
  using namespace clang;
  TryPaths paths = tryPaths(cfg);
  if (paths.empty()) return;
  std::map<const CFGBlock*, CFGBlock*> source, fallback;
  for (CFGBlock* b : cfg) {
    if (paths.isDispatch(b)) continue;
    const Stmt* lastStmt = nullptr;
    std::set<const CFGBlock*> any;
    for (const CFGElement& e : *b)
      if (auto cs = e.getAs<CFGStmt>()) {
        lastStmt = cs->getStmt();
        if (const auto* ds = paths.dispatches(lastStmt))
          for (const CFGBlock* d : *ds) any.insert(d);
      }
    for (const CFGBlock* d : any)
      if (!fallback.contains(d)) fallback[d] = b;
    const auto* ds = lastStmt != nullptr ? paths.dispatches(lastStmt) : nullptr;
    if (ds == nullptr || b->succ_size() > 1) continue;
    for (const CFGBlock* d : *ds)
      if (!source.contains(d)) source[d] = b;
  }
  for (CFGBlock* d : cfg) {
    if (!paths.isDispatch(d)) continue;
    CFGBlock* from = source.contains(d) ? source[d] : fallback.contains(d) ? fallback[d] : nullptr;
    if (from == nullptr) continue;  // ett tomt try-block: inget kan kasta
    from->addSuccessor(CFGBlock::AdjacentBlock(d, true), cfg.getBumpVectorContext());
  }
}

// Liveness med hanterarna (STN-175): det som lever i början av en hanterare
// används vid varje punkt i try-blocket, där ett undantag kan gå dit. `out`
// är clangs "lever efter satsen" per CFG-sats, med hanterarna åtkomliga
// (connectHandlers); här läggs det till som bara lever för att en hanterare
// använder det. Liveness är distributiv (gen/kill), så tillägget är exakt.
// `killAtAssign`: en tilldelning `v = ...` till en variabel som inte är en
// referens avslutar v (som clangs killAtAssign).
inline void addHandlerLiveness(const clang::CFG& cfg, std::map<const clang::Stmt*, std::set<const clang::VarDecl*>>& out,
                               bool killAtAssign) {
  using namespace clang;
  TryPaths paths = tryPaths(cfg);
  if (paths.empty()) return;
  auto kills = [&](const Stmt* st, const VarDecl* v) {
    if (const auto* ds = dyn_cast<DeclStmt>(st))
      for (const Decl* d : ds->decls())
        if (d == v) return true;
    if (const auto* cs = dyn_cast<CXXCatchStmt>(st); cs != nullptr && cs->getExceptionDecl() == v) return true;
    if (const auto* b = dyn_cast<BinaryOperator>(st); killAtAssign && b != nullptr && b->getOpcode() == BO_Assign)
      if (const auto* dr = dyn_cast<DeclRefExpr>(b->getLHS()->IgnoreParenImpCasts()))
        return dr->getDecl() == v && !v->getType()->isReferenceType();
    return false;
  };
  // Det som lever i början av hanterarna: efter catch-satsen, utan
  // undantagsobjektet (det finns inte i try-blocket).
  auto handlerLive = [&]() {
    std::map<const CFGBlock*, std::set<const VarDecl*>> live;
    for (const CFGBlock* d : cfg) {
      if (!paths.isDispatch(d)) continue;
      std::set<const VarDecl*>& l = live[d];
      for (const CFGBlock::AdjacentBlock& h : d->succs()) {
        const CFGBlock* hb = h.getReachableBlock();
        if (hb == nullptr) continue;
        const auto* cs = dyn_cast_or_null<CXXCatchStmt>(hb->getLabel());
        if (cs == nullptr) continue;
        if (auto it = out.find(cs); it != out.end()) l.insert(it->second.begin(), it->second.end());
        l.erase(cs->getExceptionDecl());
      }
    }
    return live;
  };
  // En hanterare i ett yttre try-block kan själv ha ett try-block: upprepa
  // tills det som lever i hanterarna inte växer. Each round only adds
  // variables to `out`, so it ends, however deep the try blocks nest.
  for (;;) {
    std::map<const CFGBlock*, std::set<const VarDecl*>> handlers = handlerLive();
    std::map<const CFGBlock*, std::set<const VarDecl*>> liveIn;
    for (const auto& [d, l] : handlers) liveIn[d] = l;
    bool grew = false;
    for (bool changed = true; changed;) {
      changed = false;
      for (const CFGBlock* b : cfg) {
        if (paths.isDispatch(b)) continue;
        std::set<const VarDecl*> live;
        for (const CFGBlock::AdjacentBlock& succ : b->succs())
          if (const CFGBlock* sb = succ.getReachableBlock())
            if (auto it = liveIn.find(sb); it != liveIn.end()) live.insert(it->second.begin(), it->second.end());
        for (auto e = b->rbegin(); e != b->rend(); ++e) {
          std::optional<CFGStmt> cs = e->getAs<CFGStmt>();
          if (!cs) continue;
          const Stmt* st = cs->getStmt();
          if (auto it = out.find(st); it != out.end())
            for (const VarDecl* v : live) grew |= it->second.insert(v).second;
          std::erase_if(live, [&](const VarDecl* v) { return kills(st, v); });
          if (const auto* ds = paths.dispatches(st))
            for (const CFGBlock* d : *ds) live.insert(handlers[d].begin(), handlers[d].end());
        }
        std::set<const VarDecl*>& in = liveIn[b];
        if (in != live) {
          in = std::move(live);
          changed = true;
        }
      }
    }
    if (!grew) break;
  }
}

// Som alla analyser bygger sin CFG: switchar över enum (EnumSwitch.hpp) och
// hanterarna (STN-175).
inline void prepareCfg(clang::CFG& cfg) {
  restoreCoveredSwitchDefaults(cfg);
  connectHandlers(cfg);
}

}  // namespace pork
