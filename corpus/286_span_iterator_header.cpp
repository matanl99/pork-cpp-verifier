// En span-iterator är ett lån (gsl::Pointer) också när bara <span> är
// inkluderad: clang märker libstdc++:s __normal_iterator först med en
// behållarheader, och domen ska inte bero på vilka headers som finns.
#include <span>

struct H {
  std::span<int> s;
};

// rules: STN-39
// expect: stone: assuming
int first(std::span<const int> s) {
  auto it = s.begin();
  return it == s.end() ? 0 : *it;
}

// En läsvy ur en const vy (STN-153).
// rules: STN-39, STN-153
// expect: stone: assuming
int first_of(const H& h) {
  auto it = h.s.begin();
  return it == h.s.end() ? 0 : *it;
}

// Skrivning genom en iterator ur en const vy.
// rules: STN-39, STN-153
// expect: not-stone
void write_first(const H& h) {
  auto it = h.s.begin();
  *it = 1;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
static int data[2] = {4, 5};
PORK_RUN_CASES({"first", [] { return first(std::span<const int>(data)) == 4 ? 0 : 1; }},
               {"first_of", [] { return first_of(H{std::span<int>(data)}) == 4 ? 0 : 1; }},
               {"write_first", [] { write_first(H{std::span<int>(data)}); return data[0] == 1 ? 0 : 1; }})
#endif
