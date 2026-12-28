// pork-args: --silver
// std-trust: builtin
//
// SLV-202: std::ranges::sort(r, comp, &P::k) compares the keys k, so the
// element type's own ordering takes no part, also when it has one: its
// order is neither assumed nor needed. Without a projection the elements'
// operator<=> is the comparator, also for a C array of them.
#include <algorithm>
#include <array>
#include <compare>
#include <functional>
#include <vector>

struct Job {
  int prio;
  int id;
  // rules: SLV-202
  // expect: silver
  friend bool operator==(const Job& a, const Job& b) { return a.id == b.id; }
  // rules: SLV-202
  // expect: silver: assuming type std::strong_ordering
  friend std::strong_ordering operator<=>(const Job& a, const Job& b) { return a.id <=> b.id; }
};

// rules: SLV-202
// expect: silver: assuming std::allocator::allocator, std::ranges::sort
int by_prio(void) {
  std::vector<Job> jobs{{3, 1}, {1, 2}, {2, 3}};
  std::ranges::sort(jobs, {}, &Job::prio);
  return 10 / (jobs[0].id == 2 && jobs[2].id == 1 ? 1 : 0);
}

// rules: SLV-202
// expect: silver: assuming std::array
int by_prio_descending(void) {
  std::array<Job, 3> jobs{{{3, 1}, {1, 2}, {2, 3}}};
  std::ranges::sort(jobs, std::ranges::greater{}, &Job::prio);
  // analyzer: core.DivideZero: CSA does not model std::ranges::sort; Silver proves the divisor is 1
  return 10 / (jobs[0].prio == 3 && jobs[1].prio == 2 ? 1 : 0);
}

// rules: SLV-202
// expect: stone: not silver (error): division by zero
int by_prio_wrong(void) {
  std::vector<Job> jobs{{3, 1}, {1, 2}, {2, 3}};
  std::ranges::sort(jobs, {}, &Job::prio);
  return 10 / (jobs[0].id == 1 ? 1 : 0);
}

// Without a projection Job's operator<=> orders a C array of jobs too; the
// sort of a class is not translated yet.
// rules: SLV-202
// expect: stone: not silver (not supported): cannot translate to C: std::ranges::sort with a non-scalar element type (not translated yet); assuming strict weak order 'operator<=>' of Job
int by_id(void) {
  Job jobs[2] = {{3, 2}, {1, 1}};
  std::ranges::sort(jobs);
  return jobs[0].prio;
}
