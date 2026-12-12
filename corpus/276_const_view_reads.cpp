// STN-153: läsning av en const std::span<T> genom iteratorer och läsande
// std-funktioner. Iteratorn ur en const vy är en läsvy: den får stegas och
// tilldelas, men allt genom den granskas som genom en const vy (STN-123).
#include <algorithm>
#include <span>
#include <vector>  // annars härleder clang inte gsl::Pointer för span-iteratorn (se PRECISION)

struct H {
  std::span<int> s;
};
using It = std::span<int>::iterator;
void touch(It& i);
void read_it(const It& i);

// --- godtas ------------------------------------------------------------------

// rules: STN-153
// expect: stone: assuming
int loop_it(const H& h) {
  int n = 0;
  for (auto it = h.s.begin(); it != h.s.end(); ++it) n += *it;
  return n;
}

// rules: STN-153
// expect: stone: assuming
int step_and_reassign(const H& h) {
  auto it = h.s.begin();
  it += 1;
  it = h.s.begin();
  return *(it + 0);
}

// rules: STN-153
// expect: stone: assuming
int pass_const_ref(const H& h) {
  auto it = h.s.begin();
  read_it(it);
  return *it;
}

// rules: STN-153
// expect: stone: assuming
bool find_it(const H& h, int x) { return std::find(h.s.begin(), h.s.end(), x) != h.s.end(); }

// rules: STN-153
// expect: stone: assuming
int find_read(const H& h, int x) {
  auto it = std::find(h.s.begin(), h.s.end(), x);
  return it != h.s.end() ? *it : 0;
}

// rules: STN-153
// expect: stone: assuming
bool ranges_find(const H& h, int x) { return std::ranges::find(h.s, x) != h.s.end(); }

// rules: STN-153
// expect: stone: assuming
int cbegin_loop(const H& h) {
  int n = 0;
  for (auto it = h.s.cbegin(); it != h.s.cend(); ++it) n += *it;
  return n;
}

// --- avvisas -----------------------------------------------------------------

// rules: STN-153
// expect: not-stone: writable access through a view read from a const object
void loop_write(const H& h) {
  for (auto it = h.s.begin(); it != h.s.end(); ++it) *it = 0;
}

// rules: STN-153
// expect: not-stone: writable access through a view read from a const object
void find_write(const H& h, int x) {
  auto it = std::find(h.s.begin(), h.s.end(), x);
  if (it != h.s.end()) *it = 0;
}

// rules: STN-153
// expect: not-stone: writable access through a view read from a const object
void bind_element(const H& h) {
  auto it = h.s.begin();
  int& r = *it;
  r = 1;
}

// rules: STN-153
// expect: not-stone: writable access through a view read from a const object
void assign_into_other(const H& h) {
  auto it = h.s.begin();
  It j = h.s.end();
  j = it;
  *j = 1;
}

// rules: STN-153
// expect: not-stone: passes a view read through a const object to 'touch' by non-const reference
void pass_ref(const H& h) {
  auto it = h.s.begin();
  touch(it);
}

// rules: STN-153
// expect: not-stone: lambda captures 'it', a view read through a const object, by reference
void lambda_ref(const H& h) {
  auto it = h.s.begin();
  auto f = [&it] { *it = 1; };
  f();
}

// Ett predikat kan skriva genom sitt argument: find_if läser inte bara.
// rules: STN-153, STN-189
// expect: not-stone: which may change the elements it is given (STN-189
bool find_if_writes(const H& h) {
  return std::find_if(h.s.begin(), h.s.end(), [](int& x) {
           x = 0;
           return true;
         }) != h.s.end();
}

#ifdef PORK_RUN
#include <pork/run.hpp>
#include <array>
static std::array<int, 3> data{1, 2, 3};
void touch(It&) {}
void read_it(const It&) {}
PORK_RUN_CASES(
    {"loop_it", [] { return loop_it(H{data}) == 6 ? 0 : 1; }},
    {"step_and_reassign", [] { return step_and_reassign(H{data}) == 1 ? 0 : 1; }},
    {"pass_const_ref", [] { return pass_const_ref(H{data}) == 1 ? 0 : 1; }},
    {"find_it", [] { return find_it(H{data}, 2) ? 0 : 1; }},
    {"find_read", [] { return find_read(H{data}, 3) == 3 ? 0 : 1; }},
    {"ranges_find", [] { return ranges_find(H{data}, 4) ? 1 : 0; }},
    {"cbegin_loop", [] { return cbegin_loop(H{data}) == 6 ? 0 : 1; }})
#endif
