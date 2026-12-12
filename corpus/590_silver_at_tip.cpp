// pork-args: --silver
//
// SLV-132: when Silver cannot prove an index into a container that has at(),
// the reason ends with a tip: at() throws std::out_of_range, a defined error
// at run time instead of undefined behaviour. The function stays stone with
// at() too (a reachable throw is a run-time error, SLV-43).

// std-trust: builtin
#include <array>
#include <cstddef>
#include <deque>
#include <span>
#include <string>
#include <vector>

namespace tip {

// rules: SLV-132
// expect: stone: not silver: precondition of 'std::vector::operator[]': index < size() at 590_silver_at_tip.cpp:21 (prove it, or use at() to throw std::out_of_range instead)
int score_of(const std::vector<int>& scores, std::size_t player) {
  return scores[player];
}

// std::string allows s[s.size()], so its condition is index <= size().
// rules: SLV-132
// expect: stone: not silver: precondition of 'std::string::operator[]': index <= size() at 590_silver_at_tip.cpp:28 (prove it, or use at() to throw std::out_of_range instead)
char initial(const std::string& name, std::size_t k) {
  return name[k];
}

// rules: SLV-132
// expect: stone: not silver: precondition of 'std::array::operator[]': index < size() at 590_silver_at_tip.cpp:34 (prove it, or use at() to throw std::out_of_range instead)
int weekday_hours(const std::array<int, 7>& hours, std::size_t day) {
  return hours[day];
}

// rules: SLV-132
// expect: stone: not silver: precondition of 'std::deque::operator[]': index < size() at 590_silver_at_tip.cpp:40 (prove it, or use at() to throw std::out_of_range instead)
int queued(const std::deque<int>& q, std::size_t k) {
  return q[k];
}

// With at(): the throw is reachable, and there is no tip.
// rules: SLV-132, SLV-43
// expect: stone: not silver: precondition of 'std::vector::at': index < size() at 590_silver_at_tip.cpp:47
int score_at(const std::vector<int>& scores, std::size_t player) {
  return scores.at(player);
}

// std::span has no at() before C++26: no tip.
// rules: SLV-132
// expect: stone: not silver: precondition of 'std::span::operator[]': index < size() at 590_silver_at_tip.cpp:54
int span_score(std::span<const int> scores, std::size_t player) {
  return scores[player];
}

// Proved: no tip.
// rules: SLV-132
// expect: silver: assuming std::vector size <= PTRDIFF_MAX / element size
int score_or_zero(const std::vector<int>& scores, std::size_t player) {
  return player < scores.size() ? scores[player] : 0;
}

}  // namespace tip
