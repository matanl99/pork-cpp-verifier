// STN-222: a class whose begin() and end() return the begin and end of
// one of its std container fields is iterated as that field.
// std-trust: builtin

#include <map>
#include <string>
#include <vector>

struct Playlist {
  std::vector<int> seconds;
  // rules: STN-222
  // expect: stone: assuming
  auto begin() { return seconds.begin(); }
  // rules: STN-222
  // expect: stone: assuming
  auto end() { return seconds.end(); }
  // rules: STN-222
  // expect: stone: assuming
  auto begin() const { return seconds.begin(); }
  // rules: STN-222
  // expect: stone: assuming
  auto end() const { return seconds.end(); }
};

// rules: STN-222
// expect: stone: assuming
int total_minutes(const Playlist& p) {
  int total = 0;
  for (int s : p) total += s % 3600 / 60;
  return total;
}

// Writes through the loop variable go to the field's elements.
// rules: STN-222
// expect: stone: assuming
void trim(Playlist& p) {
  for (int& s : p) s = s % 600;
}

// rules: STN-222
// expect: stone: assuming
Playlist two_tracks() {
  Playlist p;
  p.seconds.assign(2, 90);
  return p;
}

// A temporary range lives for the loop.
// rules: STN-222
// expect: stone: assuming
int fresh_minutes() {
  int total = 0;
  for (int s : two_tracks()) total += s / 60;
  return total;
}

// The loop borrows the field: changing it in the body is caught.
// rules: STN-222, STN-62
// expect: not-stone: loans: changes 'p.seconds' while the range-for iterator borrows 'p.seconds[*]'
void repeat(Playlist& p) {
  for (int& s : p) p.seconds.push_back(s);
}

// rules: STN-222
// expect: not-stone: calls Playlist::begin, whose iterator only a range-for over its class may use (STN-222)
bool empty(const Playlist& p) {
  return p.begin() == p.end();
}

struct Scores {
  std::map<std::string, int> points;
  // rules: STN-222
  // expect: stone: assuming
  auto begin() const { return points.begin(); }
  // rules: STN-222
  // expect: stone: assuming
  auto end() const { return points.end(); }
};

// rules: STN-222
// expect: stone: assuming
int best(const Scores& s) {
  int top = 0;
  for (const auto& [name, value] : s)
    if (value > top && !name.empty()) top = value;
  return top;
}

struct Split {
  std::vector<int> head;
  std::vector<int> tail;
  // rules: STN-222
  // expect: stone: assuming
  auto begin() const { return head.begin(); }
  // rules: STN-222
  // expect: stone: assuming
  auto end() const { return tail.end(); }
};

// rules: STN-222
// expect: not-stone: range-for over const Split: its begin() and end() must be
int mixed(const Split& s) {
  int n = 0;
  for (int x : s) n += x % 10;
  return n;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"total_minutes", [] { return total_minutes(Playlist{{120, 61}}) == 3 ? 0 : 1; }},
               {"trim", [] { Playlist p{{700}}; trim(p); return p.seconds[0] == 100 ? 0 : 1; }},
               {"fresh_minutes", [] { return fresh_minutes() == 2 ? 0 : 1; }},
               {"best", [] { return best(Scores{{{"a", 3}, {"b", 7}}}) == 7 ? 0 : 1; }})
#endif
