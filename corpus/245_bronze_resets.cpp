// BRZ-8: en hel överskrivning av en std-behållare (clear, assign, kopiering
// eller flytt av samma typ) tar bort beroendet på det gamla värdet, så ett
// PORK_DEPENDS behöver inte nämna utdatan själv.
// pork-args: --no-warnings
#include <pork/annotations.hpp>
#include <tuple>
#include <vector>

// rules: BRZ-8
// expect: bronze: assuming
void clear_then_fill(const std::vector<int>& a, std::vector<int>& out) {
  PORK_DEPENDS(out, a);
  out.clear();
  for (int x : a) out.push_back(x);
}

// rules: BRZ-8
// expect: bronze: assuming
void assign_empty_then_fill(const std::vector<int>& a, std::vector<int>& out) {
  PORK_DEPENDS(out, a);
  out = std::vector<int>{};
  for (int x : a) out.push_back(x);
}

// rules: BRZ-8
// expect: bronze: assuming
void assign_copy(const std::vector<int>& a, std::vector<int>& out) {
  PORK_DEPENDS(out, a);
  out = a;
}

// rules: BRZ-8
// expect: bronze: assuming
void assign_count(unsigned n, int x, std::vector<int>& out) {
  PORK_DEPENDS(out, n, x);
  out.assign(n, x);
}

// Den tidiga returen lämnar out orörd: out beror verkligen på out.
// rules: BRZ-8
// expect: stone: not bronze: out depends on out, which PORK_DEPENDS does not allow
// expect-violation
void early_return(const std::vector<int>& a, std::vector<int>& out) {
  PORK_DEPENDS(out, a);
  if (a.empty()) return;
  out = a;
}

// push_back lägger till: out beror på out.
// rules: BRZ-8
// expect: stone: not bronze: out depends on out, which PORK_DEPENDS does not allow
// expect-violation
void append(int x, std::vector<int>& out) {
  PORK_DEPENDS(out, x);
  out.push_back(x);
}

struct Keep {
  int kept;
  int copied;
  // rules: BRZ-8
  // expect: stone
  Keep(int k, int c) : kept(k), copied(c) {}
  // rules: BRZ-8
  // expect: stone
  Keep(const Keep& o) = default;
  // rules: BRZ-8
  // expect: stone
  Keep& operator=(const Keep& o) {
    copied = o.copied;
    return *this;
  }
};

// Elementens egen operator= behåller ett fält, och vector::operator= kan
// återanvända gamla element: out beror på out.
// rules: BRZ-8
// expect: stone: not bronze: out depends on out, which PORK_DEPENDS does not allow
// expect-violation
void assign_keep(const std::vector<Keep>& a, std::vector<Keep>& out) {
  PORK_DEPENDS(out, a);
  out = a;
}

// Likaså för ett element i en std::tuple (ett parameterpack): tuple::operator=
// använder Keeps operator=, så out beror på out.
// rules: BRZ-8
// expect: stone: not bronze: out depends on out, which PORK_DEPENDS does not allow
// expect-violation
void assign_keep_tuple(const std::tuple<Keep, int>& a, std::tuple<Keep, int>& out) {
  PORK_DEPENDS(out, a);
  out = a;
}
