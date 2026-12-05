// STN-62: ordningen mellan headers ändrar inget. libstdc++:s <cmath> och
// <math.h> öppnar std och __gnu_cxx först inne i `extern "C++"`; pork såg
// då iteratorer och behållare som egna klasser med egen lagring (LC5), och en
// adress till ett element genom en iterator lånade iteratorn (P-48 i
// stödmatrisen, regression från 7b010bf). <cmath> står därför
// först här. Motstycket: en span över en behållare av vyer lånar fortfarande
// behållarens egen lagring (LC5, som i 306).
#include <cmath>
#include <span>
#include <string>
#include <string_view>
#include <vector>

struct A {
  int n;
};

// rules: STN-62
// expect: stone: assuming
const A* range_for_pointer(const std::vector<A>& as) {
  for (const A& a : as)
    if (a.n == 0) return &a;
  return nullptr;
}

// rules: STN-62
// expect: stone: assuming
const int* range_for_int(const std::vector<int>& as) {
  for (const int& a : as)
    if (a == 0) return &a;
  return nullptr;
}

// rules: STN-62
// expect: stone: assuming
const A* iterator_loop(const std::vector<A>& as) {
  for (auto it = as.begin(); it != as.end(); ++it)
    if (it->n == 0) return &*it;
  return nullptr;
}

// rules: STN-62
// expect: stone: assuming
const A& range_for_reference(const std::vector<A>& as, const A& d) {
  for (const A& a : as)
    if (a.n == 0) return a;
  return d;
}

// rules: STN-62
// expect: stone: assuming
const char* range_for_string(const std::string& s) {
  for (const char& c : s)
    if (c == 'x') return &c;
  return nullptr;
}

// Elementet i en lokal: lånet går ut ur funktionen.
// rules: STN-62
// expect: not-stone: loans: returns a loan of 'as[*]', which does not outlive the function
const A* range_for_local(int k) {
  std::vector<A> as{{k}};
  for (const A& a : as)
    if (a.n == 0) return &a;
  return nullptr;
}

// rules: STN-62
// expect: not-stone: loans: changes 'names' while 'sp' borrows 'names[*]' and is used later
char span_over_views(std::string_view x) {
  std::vector<std::string_view> names;
  names.push_back(x);
  std::span<std::string_view> sp(names);
  names.push_back(x);
  return sp[0][0];
}
