// std-trust: builtin
// pork-args: --silver
#include <algorithm>
#include <array>
#include <cassert>
#include <compare>
#include <vector>

struct Rank {
  int priority;
  int ticket;
  // rules: SLV-60
  // expect: silver: assuming
  friend auto operator<=>(const Rank& a, const Rank& b) { return a.priority <=> b.priority; }
  // rules: SLV-1
  // expect: silver
  friend bool operator==(const Rank& a, const Rank& b) { return a.priority == b.priority; }
};

struct Entry {
  int time;
  // rules: SLV-1
  // expect: silver
  bool operator<(const Entry& other) const { return time > other.time; }
};

// rules: SLV-203
// expect: silver: assuming
void by_member() {
  std::array<Entry, 3> jobs{{{3}, {8}, {4}}};
  std::sort(jobs.begin(), jobs.end());
  assert(jobs[0].time == 8 && jobs[2].time == 3);
}

// rules: SLV-203
// expect: silver: assuming
void by_friend() {
  std::vector<Rank> jobs{{1, 7}, {4, 9}, {1, 5}};
  std::ranges::stable_sort(jobs);
  assert(jobs[0].ticket == 7 && jobs[1].ticket == 5 && jobs[2].priority == 4);
}

// rules: SLV-203
// expect: silver: assuming
void raw() {
  Rank jobs[] = {{9, 1}, {3, 5}};
  std::sort(jobs, jobs + 2);
  assert(jobs[0].ticket == 5);
}

// rules: SLV-203
// expect: stone: not silver: assertion
void unstable() {
  std::array<Rank, 2> jobs{{{1, 7}, {1, 5}}};
  std::ranges::sort(jobs);
  assert(jobs[0].ticket == 7);
}

// rules: SLV-202, STN-177
// expect: silver: assuming
void by_ticket() {
  std::array<Rank, 2> jobs{{{1, 7}, {2, 5}}};
  std::ranges::sort(jobs, {}, [](const Rank& x) { return x.ticket; });
  assert(jobs[0].priority == 2);
}

// rules: SLV-202
// expect: silver: assuming
void negative_key() {
  int scores[] = {4, 9, 2};
  std::ranges::sort(scores, {}, [](int x) { return -x; });
  assert(scores[0] == 9 && scores[2] == 2);
}

// rules: SLV-202, STN-177
// expect: stone: not silver: arithmetic overflow
void lowest_key() {
  int scores[] = {2, -2147483647 - 1};
  std::ranges::sort(scores, {}, [](int x) { return -x; });
}

// rules: SLV-202, STN-177
// expect: not-stone: not a strict weak ordering
void bad_comparator() {
  std::array<Rank, 2> jobs{{{3, 5}, {7, 5}}};
  std::ranges::sort(jobs, [](int a, int b) { return a <= b; }, [](const Rank& x) { return x.ticket; });
}
