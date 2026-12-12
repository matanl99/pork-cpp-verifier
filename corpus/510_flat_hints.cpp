// the hinted forms of std::flat_set and std::flat_map take a position
// in the container itself, as for std::set; flat_map's iterator is a
// position. The elements live in a std::vector: an insertion ends every
// loan into the container (STN-95).
// std-trust: builtin
#include <flat_map>
#include <flat_set>

// rules: STN-95
// expect: stone: assuming
bool add_tag(std::flat_set<int>& tags, int t) {
  tags.emplace_hint(tags.end(), t);
  return tags.contains(t);
}

// rules: STN-95
// expect: stone: assuming
bool add_score(std::flat_map<int, int>& scores, int id, int points) {
  scores.emplace_hint(scores.begin(), id, points);
  return scores.contains(id);
}

// rules: STN-95
// expect: stone: assuming
bool known_id(std::flat_map<int, int>& scores, int id) {
  auto at = scores.find(id);
  return at != scores.end();
}

// rules: STN-95
// expect: stone: assuming
bool added_at_end(std::flat_map<int, int>& scores) {
  auto at = scores.try_emplace(scores.end(), 99, 0);
  return at != scores.end();
}

// The hint points into another map.
// rules: STN-95
// expect: not-stone: must point into
void hint_from_other(std::flat_map<int, int>& a, std::flat_map<int, int>& b) { a.emplace_hint(b.end(), 1, 1); }

// A position taken before an insertion is used after it.
// rules: STN-95
// expect: not-stone: loans: changes
bool stale_position(std::flat_map<int, int>& scores) {
  auto at = scores.find(1);
  scores.emplace_hint(scores.end(), 2, 5);
  return at != scores.end();
}

// The hint itself was taken before an insertion.
// rules: STN-95
// expect: not-stone: loans: changes
void stale_hint(std::flat_set<int>& tags) {
  auto end = tags.end();
  tags.insert(7);
  tags.emplace_hint(end, 8);
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"add_tag", [] { std::flat_set<int> s{3, 1}; return add_tag(s, 2) ? 0 : 1; }},
               {"add_score", [] { std::flat_map<int, int> m{{5, 1}}; return add_score(m, 2, 7) ? 0 : 1; }},
               {"known_id", [] { std::flat_map<int, int> m{{5, 1}}; return known_id(m, 5) ? 0 : 1; }},
               {"added_at_end", [] { std::flat_map<int, int> m{{5, 1}}; return added_at_end(m) ? 0 : 1; }},
               {"stale_position", [] { std::flat_map<int, int> m{{1, 1}}; return stale_position(m) ? 0 : 1; }},
               {"stale_hint", [] { std::flat_set<int> s{1, 9}; stale_hint(s); return 0; }})
#endif
