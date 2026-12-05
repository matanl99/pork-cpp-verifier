// pork-args: --silver
//
// Anrop och range-for på en lokal std::span<const T> översätts som på en
// parameter (SLV-96). Spanen skapas bara från en vektor, en span-parameter
// eller en ägd array (SLV-68), så storleken ryms alltid inom gränsen.
// subspan, first och last ger en ny span med förvillkoren i [span.sub].

#include <array>
#include <span>
#include <vector>

// rules: SLV-96, SLV-15
// expect: stone: not silver: precondition of 'std::span::front': !empty()
int front_of_empty() {
  const std::vector<int> v;
  const std::span<const int> s{v};
  return s.front();
}

// rules: SLV-96, SLV-15
// expect: silver: assuming
int front_checked(const std::vector<int>& v) {
  const std::span<const int> s{v};
  if (s.empty()) return 0;
  return s.front() / 2 + s.back() / 2;
}

// rules: SLV-96, SLV-68
// expect: silver: assuming
int one_element(int a) {
  const int one[1] = {a};
  const std::span<const int> sp{one};
  return sp[0];
}

// rules: SLV-96, SLV-15
// expect: stone: not silver: precondition of 'std::span::operator[]': index < size()
int past_the_array(int a) {
  const std::array<int, 2> two{a, a};
  const std::span<const int> sp{two};
  return sp[2];
}

// rules: SLV-96
// expect: silver: assuming
long sum_local(std::span<const short> in) {
  const std::span<const short> s = in;
  long total = 0;
  for (const short x : s) total += x;
  return total + static_cast<long>(s.size());
}

// rules: SLV-96
// expect: silver: assuming
int rest_first(std::span<const int> s) {
  return s.size() > 1 ? s.subspan(1)[0] : 0;
}

// rules: SLV-96
// expect: stone: not silver: precondition of 'std::span::subspan': offset <= size()
int offset_past_end(std::span<const int> s) {
  return s.subspan(2)[0];
}

// rules: SLV-96
// expect: silver: assuming
int offset_at_end(std::span<const int> s) {
  if (s.size() < 2) return 0;
  return static_cast<int>(s.subspan(2).size());
}

// rules: SLV-96
// expect: stone: not silver: precondition of 'std::span::subspan': offset <= size() && count <= size() - offset
int count_past_end(std::span<const int> s) {
  if (s.size() < 3) return 0;
  return s.subspan(2, 2)[0];
}

// rules: SLV-96
// expect: silver: assuming
long first_and_last(std::span<const short> s) {
  if (s.size() < 2) return 0;
  const std::span<const short> head = s.first(2);
  return static_cast<long>(head[1]) - s.last(1)[0];
}

// rules: SLV-96
// expect: stone: not silver: precondition of 'std::span::last': count <= size()
int last_of_empty(std::span<const int> s) {
  return s.last(1)[0];
}
