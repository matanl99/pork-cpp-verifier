// pork-args: --silver
//
// SLV-96: en lokal span kopierad från en annan lokal span (till samma typ
// eller till dynamisk storlek), och en standardkonstruerad span med dynamisk
// storlek (tom). Kopian pekar in i samma data, så storleken ryms inom gränsen
// som för källan, och Stone håller källan vid liv och oförändrad.

#include <array>
#include <span>
#include <vector>

// rules: SLV-96
// expect: silver: assuming
int copy_of_local(int a) {
  const int one[1] = {a};
  const std::span<const int> t{one};
  const std::span<const int> u = t;
  return u[0];
}

// rules: SLV-96, SLV-15
// expect: stone: not silver: precondition of 'std::span::operator[]': index < size()
int copy_of_local_past(int a) {
  const int one[1] = {a};
  const std::span<const int> t{one};
  const std::span<const int> u = t;
  return u[1];
}

// rules: SLV-96
// expect: silver: assuming
int copy_chain(const std::vector<int>& v) {
  const std::span<const int> t{v};
  const std::span<const int> u = t;
  const std::span<const int> w = u;
  return w.empty() ? 0 : w.back();
}

// rules: SLV-96, SLV-15
// expect: stone: not silver: precondition of 'std::span::front': !empty()
int copy_chain_empty(const std::vector<int>& v) {
  const std::span<const int> t{v};
  const std::span<const int> u = t;
  return u.front();
}

// Fast storlek till dynamisk.
// rules: SLV-96
// expect: silver: assuming
int fixed_to_dynamic(int a) {
  const std::array<int, 3> arr{a, 2, 3};
  const std::span<const int, 3> t{arr};
  const std::span<const int> u = t;
  return u[2];
}

// rules: SLV-96, SLV-15
// expect: stone: not silver: precondition of 'std::span::operator[]': index < size()
int fixed_to_dynamic_past(int a) {
  const std::array<int, 3> arr{a, 2, 3};
  const std::span<const int, 3> t{arr};
  const std::span<const int> u = t;
  return u[3];
}

// rules: SLV-96
// expect: silver: assuming
int subspan_of_copy(int a) {
  const int two[2] = {a, 1};
  const std::span<const int> t{two};
  const std::span<const int> u = t;
  return u.subspan(1)[0];
}

// rules: SLV-96
// expect: silver: assuming
int default_is_empty() {
  std::span<const int> u;
  return u.empty() ? -1 : u.front();
}

// rules: SLV-96, SLV-15
// expect: stone: not silver: precondition of 'std::span::operator[]': index < size()
int default_index() {
  std::span<const int> u;
  return u[0];
}

// rules: SLV-96
// expect: silver: assuming
int assign_local(int a) {
  const int two[2] = {a, 1};
  const std::span<const int> t{two};
  // expect-warning: the initialisation of 'u' has no effect
  std::span<const int> u;
  u = t;
  return u[1];
}

// rules: SLV-96, SLV-15
// expect: stone: not silver: precondition of 'std::span::operator[]': index < size()
int assign_local_past(int a) {
  const int two[2] = {a, 1};
  const std::span<const int> t{two};
  // expect-warning: the initialisation of 'u' has no effect
  std::span<const int> u;
  u = t;
  return u[2];
}

// Kopian lånar det källan lånar: att ändra vektorn medan kopian används stoppas i Stone.
// rules: SLV-96
// expect: not-stone: loans
int copy_then_grow(std::vector<int>& v) {
  const std::span<const int> t{v};
  const std::span<const int> u = t;
  v.push_back(1);
  return u.empty() ? 0 : u[0];
}

#ifdef PORK_RUN
#include <pork/run.hpp>
namespace {
std::vector<int> v3{1, 2, 3};
}
PORK_RUN_CASES(
    {"copy_of_local", [] { return copy_of_local(5) == 5 ? 0 : 1; }},
    {"copy_chain", [] { return copy_chain(v3) == 3 ? 0 : 1; }},
    {"fixed_to_dynamic", [] { return fixed_to_dynamic(1) == 3 ? 0 : 1; }},
    {"subspan_of_copy", [] { return subspan_of_copy(9) == 1 ? 0 : 1; }},
    {"default_is_empty", [] { return default_is_empty() == -1 ? 0 : 1; }},
    {"assign_local", [] { return assign_local(4) == 1 ? 0 : 1; }})
#endif
