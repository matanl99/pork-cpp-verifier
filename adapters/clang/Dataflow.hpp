// A forward dataflow over a clang CFG with a state at the entry of each
// block and on each edge. The rule says what an edge does (the condition of
// a branch refines the state on each arm, an edge no path takes is
// skipped) and how two states join; the solver keeps the states, the work
// list and the test for a change.
#pragma once

#include <clang/Analysis/CFG.h>

#include <algorithm>
#include <map>
#include <optional>
#include <utility>
#include <vector>

namespace pork::dataflow {

// What the rule decides for one edge.
enum class Step {
  take,   // the edge carries the state given
  skip,   // no path takes the edge
  abort,  // the rule gives up on the function
};

template <class State>
struct Forward {
  using Edge = std::pair<const clang::CFGBlock*, const clang::CFGBlock*>;
  // The state at the entry of each block reached and on each edge taken;
  // a block or an edge missing is not reached.
  std::map<const clang::CFGBlock*, State> entry;
  std::map<Edge, State> edges;
};

// The fixpoint from `start` at the entry block. `State::merge(other)`
// joins other into the state and says whether it changed; it shall be
// monotone, so that the order of the work list does not matter. For each
// block taken from the work list, `atBlock(block, states)` runs first (to
// read the edges into it), then `atEdge(block, arm, next, states, out)` for
// each reachable successor: arm counts every successor in the order of
// CFGBlock::succs(), and the rule writes the state on the edge into `out`.
// A block is queued again when its entry or an edge into it changed.
// Nullopt when the rule gave up.
template <class State, class AtBlock, class AtEdge>
std::optional<Forward<State>> forward(const clang::CFG& cfg, State start, AtBlock atBlock, AtEdge atEdge) {
  Forward<State> states;
  std::vector<const clang::CFGBlock*> todo{&cfg.getEntry()};
  states.entry.emplace(todo.front(), std::move(start));
  while (!todo.empty()) {
    const clang::CFGBlock* block = todo.back();
    todo.pop_back();
    atBlock(*block, std::as_const(states));
    unsigned arm = 0;
    for (const clang::CFGBlock::AdjacentBlock& successor : block->succs()) {
      unsigned k = arm++;
      const clang::CFGBlock* next = successor.getReachableBlock();
      if (next == nullptr) continue;
      State out{};
      Step step = atEdge(*block, k, *next, std::as_const(states), out);
      if (step == Step::abort) return std::nullopt;
      if (step == Step::skip) continue;
      auto [e, freshEdge] = states.edges.try_emplace({block, next}, out);
      bool edgeChanged = freshEdge || e->second.merge(out);
      auto [it, fresh] = states.entry.try_emplace(next, out);
      bool entryChanged = fresh || it->second.merge(out);
      if (entryChanged || edgeChanged) todo.push_back(next);
    }
  }
  return states;
}

// A must analysis: what holds on every path, the intersection where paths
// join.
template <class Set>
struct Intersection {
  Set items;
  bool merge(const Intersection& other) {
    auto before = items.size();
    std::erase_if(items, [&](const auto& x) { return !other.items.contains(x); });
    return items.size() != before;
  }
};

// The fixpoint of a must analysis from the empty set at the entry block:
// the set at the entry of each block reached. `transfer(block, set)` gives
// the set after the block's elements; `onEdge(from, to, set)` adds what an
// edge proves (a branch on whether a read succeeded). The transfer shall be
// monotone (of the form (s \ K) ∪ G).
template <class Set, class Transfer, class OnEdge>
std::map<const clang::CFGBlock*, Set> mustEntries(const clang::CFG& cfg, Transfer transfer, OnEdge onEdge) {
  using State = Intersection<Set>;
  Set after;
  auto atBlock = [&](const clang::CFGBlock& b, const Forward<State>& states) {
    after = transfer(b, states.entry.at(&b).items);
  };
  auto atEdge = [&](const clang::CFGBlock& b, unsigned, const clang::CFGBlock& next, const Forward<State>&,
                    State& out) {
    out.items = after;
    onEdge(b, next, out.items);
    return Step::take;
  };
  std::map<const clang::CFGBlock*, Set> entries;
  if (auto states = forward(cfg, State{}, atBlock, atEdge))
    for (auto& [b, st] : states->entry) entries.emplace(b, std::move(st.items));
  return entries;
}

}  // namespace pork::dataflow
