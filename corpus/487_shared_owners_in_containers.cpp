// STN-88: shared owners as elements of std containers. A container of
// std::shared_ptr<T> is a value type when T is: it owns its owners, and the
// objects behind them are read only. Emptiness of the elements is followed
// as for std::unique_ptr elements (STN-89, STN-91): a value-initialised
// element is empty, one made by std::make_shared is not.
// std-trust: builtin

#include <array>
#include <deque>
#include <list>
#include <map>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

struct Reading {
  int value = 0;
};

using Shared = std::shared_ptr<Reading>;

// --- Stone ------------------------------------------------------------------

// rules: STN-88, STN-35
// expect: stone: assuming
int vector_of_owners() {
  std::vector<Shared> all;
  auto r = std::make_shared<Reading>();
  all.push_back(r);
  all.push_back(r);
  all.emplace_back(std::make_shared<Reading>());
  int sum = 0;
  for (const Shared& s : all)
    if (s) sum += s->value;
  return sum;
}

// rules: STN-88, STN-35
// expect: stone: assuming
int list_of_owners() {
  std::list<Shared> all{std::make_shared<Reading>(), std::make_shared<Reading>()};
  Shared last = all.back();
  all.push_front(last);
  int sum = 0;
  for (const Shared& s : all)
    if (s) sum += s->value;
  return sum;
}

// rules: STN-88
// expect: stone: assuming
int array_of_owners() {
  std::array<Shared, 2> pair{std::make_shared<Reading>(), nullptr};
  Shared first = pair[0];
  pair[1] = first;
  const Shared& second = pair[1];
  return second ? second->value : -1;
}

// rules: STN-88
// expect: stone: assuming
int deque_of_owners() {
  std::deque<Shared> q;
  q.push_back(std::make_shared<Reading>());
  q.push_front(q.front());
  int v = q.front() ? q.front()->value : 0;
  q.pop_back();
  return v;
}

// rules: STN-88
// expect: stone: assuming
int map_of_owners(const std::map<int, Shared>& by_id, int id) {
  auto it = by_id.find(id);
  if (it == by_id.end() || !it->second) return -1;
  return it->second->value;
}

// An element read, then the container grows: the vector moves its owners,
// which keep their values (STN-91), so the object the reference is into
// lives on, as behind std::unique_ptr elements.
// rules: STN-88, STN-91
// expect: stone: assuming
int reference_across_growth(std::vector<Shared>& all) {
  if (all.empty() || !all[0]) return 0;
  const int& v = all[0]->value;
  all.push_back(std::make_shared<Reading>());
  return v;
}

// Clearing destroys the owner the reference was read through.
// rules: STN-88, STN-91
// expect: not-stone: loans
int reference_across_clear(std::vector<Shared>& all) {
  if (all.empty() || !all[0]) return 0;
  const int& v = all[0]->value;
  all.clear();
  return v;
}

// A copy of the owner keeps the object while the container changes.
// rules: STN-88
// expect: stone: assuming
int copy_out_then_clear(std::vector<Shared>& all) {
  if (all.empty() || !all[0]) return 0;
  Shared keep = all[0];
  all.clear();
  return keep->value;
}

// Owners in an optional and in a pair.
// rules: STN-88
// expect: stone: assuming
int owner_in_optional(const std::optional<Shared>& o, const std::pair<Shared, int>& p) {
  int a = (o && *o) ? (*o)->value : 0;
  int b = p.first ? p.first->value : 0;
  return a + b + p.second;
}

// --- Not Stone --------------------------------------------------------------

// rules: STN-88
// expect: not-stone: writes through shared ownership
void write_through_element(std::vector<Shared>& all) {
  for (Shared& s : all)
    if (s) s->value = 0;
}

// A value-initialised element is empty.
// rules: STN-88, STN-89
// expect: not-stone: empty
int resized_element() {
  std::vector<Shared> all;
  all.resize(1);
  return all[0]->value;
}

// As for std::unique_ptr elements, the elements of a parameter are assumed
// full: the requirement goes to the callers (STN-89).
// rules: STN-88, STN-89
// expect: stone: assuming
int map_value_of_parameter(const std::map<int, Shared>& by_id) {
  auto it = by_id.find(1);
  if (it == by_id.end()) return -1;
  return it->second->value;
}

// m[k] inserts a value-initialised, empty owner.
// rules: STN-88, STN-89
// expect: not-stone: empty
int inserted_map_value() {
  std::map<int, Shared> by_id;
  const Shared& s = by_id[1];
  return s->value;
}

// rules: STN-88, STN-89
// expect: not-stone: empty
int array_default_element() {
  std::array<Shared, 2> pair{};
  return pair[0]->value;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"vector_of_owners", [] { return vector_of_owners() == 0 ? 0 : 1; }},
               {"list_of_owners", [] { return list_of_owners() == 0 ? 0 : 1; }},
               {"array_of_owners", [] { return array_of_owners() == 0 ? 0 : 1; }},
               {"deque_of_owners", [] { return deque_of_owners() == 0 ? 0 : 1; }},
               {"copy_out_then_clear", [] {
                  std::vector<Shared> all{std::make_shared<Reading>()};
                  return copy_out_then_clear(all) == 0 ? 0 : 1;
                }})
#endif
