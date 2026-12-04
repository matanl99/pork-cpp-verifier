// En vy över en temporär sträng i en range-for (C++23, P2718): både vyn och
// strängen lever loopen ut, så det vyn pekar på lever lika länge (S22).
// Det som något i en temporär håller (ett element, det en förlängd sträng
// äger) är det temporären håller.
#include <string>
#include <string_view>
#include <vector>

// rules: STN-151
// expect: stone: assuming
std::string make_string() { return "abc"; }

// rules: STN-151
// expect: stone: assuming
int view_of_temporary() {
  int n = 0;
  for (char c : std::string_view(make_string())) n += c;
  return n;
}

// rules: STN-151
// expect: stone: assuming
int views_in_temporary_vector() {
  int n = 0;
  for (std::string_view sv : std::vector<std::string_view>{make_string()}) n += static_cast<int>(sv.size());
  return n;
}

// Vyn sparas och läses efter loopen, när strängen är död (STN-32).
// rules: STN-151, STN-32
// expect: not-stone: loans: 'w' borrows a temporary[*]
int view_kept_after_loop() {
  std::vector<std::string_view> w;
  for (std::string_view sv : std::vector<std::string_view>{make_string()}) w.push_back(sv);
  return w.empty() ? 0 : static_cast<int>(w[0].size());
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"view_of_temporary", [] { return view_of_temporary() == 'a' + 'b' + 'c' ? 0 : 1; }},
               {"views_in_temporary_vector", [] { return views_in_temporary_vector() == 3 ? 0 : 1; }})
#endif
