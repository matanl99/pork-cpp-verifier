#pragma once
// Live variables after each statement of a function's CFG (STN-57): shared
// by the function checks and the check of a lambda's body (STN-206).
#include "TryPaths.hpp"

#include <clang/Analysis/Analyses/LiveVariables.h>
#include <clang/Analysis/AnalysisDeclContext.h>

#include <map>
#include <memory>
#include <set>

namespace pork {

// Levande variabler efter varje uttryck i fd:s CFG. killAtAssign = false: en
// tilldelning `p = x` till en referens är en användning, ingen ny bindning,
// så bara deklarationen avslutar liveness. Observer får värdet efter satsen
// (analysen går baklänges och anropas före överföringen).
inline std::map<const clang::Stmt*, std::set<const clang::VarDecl*>> liveAfterStatements(const clang::FunctionDecl& fd) {
  using namespace clang;
  std::map<const Stmt*, std::set<const VarDecl*>> out;
  if (!fd.hasBody()) return out;
  AnalysisDeclContextManager mgr(fd.getASTContext());
  mgr.getCFGBuildOptions().setAllAlwaysAdd();
  // Konstruktorns initierare i CFG:n: `data(std::move(values))` (STN-57).
  mgr.getCFGBuildOptions().AddInitializers = true;
  AnalysisDeclContext* ac = mgr.getContext(&fd);
  if (ac == nullptr || ac->getCFG() == nullptr) return out;
  prepareCfg(*ac->getCFG());
  std::unique_ptr<LiveVariables> lv = LiveVariables::computeLiveness(*ac, false);
  if (lv == nullptr) return out;
  struct Collect : LiveVariables::Observer {
    std::map<const Stmt*, std::set<const VarDecl*>>& out;
    explicit Collect(std::map<const Stmt*, std::set<const VarDecl*>>& o) : out(o) {}
    void observeStmt(const Stmt* s, const CFGBlock*, const LiveVariables::LivenessValues& v) override {
      std::set<const VarDecl*>& live = out[s];  // ett uttryck kan förekomma flera gånger: unionen
      for (const VarDecl* d : v.liveDecls) live.insert(d);
      // STN-84: en levande bindning håller den dolda variabeln och sin
      // hållare levande; det är de som bär lånen (clang räknar bindningen).
      for (const BindingDecl* b : v.liveBindings) {
        if (const auto* dd = dyn_cast_or_null<VarDecl>(b->getDecomposedDecl())) live.insert(dd);
        if (const VarDecl* holding = b->getHoldingVar()) live.insert(holding);
      }
    }
  } collect(out);
  lv->runOnAllBlocks(collect);
  addHandlerLiveness(*ac->getCFG(), out, false);  // STN-175
  return out;
}

}  // namespace pork
