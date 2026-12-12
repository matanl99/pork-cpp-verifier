// pork-args: --silver
//
// SLV-124: a loop over a container stops at N + G + 1 rounds (25), so a
// loop that erases as it goes is proved within the time limit.

// std-trust: builtin
#include <array>
#include <cstddef>
#include <deque>
#include <list>
#include <vector>

// rules: SLV-124
// expect: silver: assuming
// expect[esbmc]: stone: not silver: prover failed: esbmc timed out
std::size_t drop_negative(std::vector<int>& v) {
  for (auto it = v.begin(); it != v.end();) {
    if (*it < 0)
      it = v.erase(it);
    else
      ++it;
  }
  return v.size();
}

// rules: SLV-124
// expect: silver: assuming
// expect[esbmc]: stone: not silver: prover failed: esbmc timed out
std::size_t drop_negative_deque(std::deque<int>& d) {
  for (auto it = d.begin(); it != d.end();) {
    if (*it < 0)
      it = d.erase(it);
    else
      ++it;
  }
  return d.size();
}

// rules: SLV-124
// expect: silver: assuming
// expect[esbmc]: stone: not silver: prover failed: esbmc timed out
std::size_t drop_negative_list(std::list<int>& l) {
  for (auto it = l.begin(); it != l.end();) {
    if (*it < 0)
      it = l.erase(it);
    else
      ++it;
  }
  return l.size();
}

// rules: SLV-124
// expect: silver: assuming
int total(const std::vector<int>& v) {
  int s = 0;
  for (const int x : v) s += x % 3;
  return s;
}

// The error comes late in the loop and is still found.
// rules: SLV-124
// expect: stone: not silver: precondition of 'std::array::operator[]': index < size()
int copy_into_twenty(const std::vector<int>& v) {
  std::array<int, 20> a{};
  std::size_t k = 0;
  for (auto it = v.begin(); it != v.end(); ++it) {
    a[k] = *it;
    ++k;
  }
  return a[0];
}

// Walking the container twice needs more rounds than the limit.
// rules: SLV-124
// expect: stone: not silver: loop may need more than 25 iterations (a loop over a container; raise --vector-growth)
// expect[esbmc]: stone: not silver: prover failed: esbmc timed out
int walk_twice(const std::vector<int>& v) {
  int s = 0;
  bool again = false;
  for (auto it = v.begin(); it != v.end();) {
    s += *it % 3;
    ++it;
    if (it == v.end() && !again) {
      it = v.begin();
      again = true;
    }
  }
  return s;
}
