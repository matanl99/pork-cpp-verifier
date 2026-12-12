// STN-170: the calendar values of std::chrono may be inserted into an
// output stream. They are written through std::format with a fixed
// specification; an invalid value is written with " is not a valid ...".
// std-trust: builtin
#include <chrono>
#include <iostream>
#include <sstream>
#include <string>

// rules: STN-170
// expect: stone: assuming output std::cout
void print_leap_day() {
  using namespace std::chrono;
  std::cout << "leap day: " << year_month_day{2028y / 2 / 29} << '\n';
}

// An invalid date is a value: it is written with a note, not undefined.
// rules: STN-170
// expect: stone: assuming output std::cout
void print_checked(int m, int d) {
  using namespace std::chrono;
  const year_month_day when{2027y / month{static_cast<unsigned>(m)} / day{static_cast<unsigned>(d)}};
  std::cout << when << (when.ok() ? " ok" : " rejected") << '\n';
}

// rules: STN-170
// expect: stone: assuming
std::string meeting_label(std::chrono::year_month_weekday w) {
  std::ostringstream out;
  out << "meeting " << w;
  return out.str();
}

// rules: STN-170
// expect: stone: assuming output std::cout
void print_parts() {
  using namespace std::chrono;
  std::cout << day{7} << ' ' << October << ' ' << year{1999} << ' ' << Thursday[last] << ' ' << (March / last) << '\n';
}

// A time zone reads the tz database: not trusted.
// rules: STN-4
// expect: not-stone: member access through pointer
void print_zone() { std::cout << std::chrono::current_zone()->name() << '\n'; }

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"print_leap_day", [] { print_leap_day(); return 0; }},
               {"print_checked", [] { print_checked(2, 30); return 0; }},
               {"print_checked#2", [] { print_checked(14, 1); return 0; }},
               {"meeting_label", [] {
                  using namespace std::chrono;
                  return meeting_label(2026y / May / Tuesday[2]) == "meeting 2026/May/Tue[2]" ? 0 : 1;
                }},
               {"print_parts", [] { print_parts(); return 0; }})
#endif
