// STN-4: the calendar types of <chrono> are small values with a wide
// contract: an invalid date is a value with ok() == false. Time zones read
// the tz database and stay outside the trust.
// std-trust: builtin
#include <chrono>

// rules: STN-4
// expect: stone: assuming
bool feb_has_29(int y) {
  using namespace std::chrono;
  return (year{y} / February / 29).ok();
}

// rules: STN-4
// expect: stone: assuming
unsigned month_length(int y, unsigned m) {
  using namespace std::chrono;
  const year_month_day_last end{year{y}, month_day_last{month{m}}};
  return static_cast<unsigned>(end.day());
}

// rules: STN-4
// expect: stone: assuming
unsigned iso_weekday(int y, unsigned m, unsigned d) {
  using namespace std::chrono;
  const weekday w{sys_days{year_month_day{year{y}, month{m}, day{d}}}};
  return w.iso_encoding();
}

// rules: STN-4
// expect: stone: assuming
int next_year_number(int y) {
  using namespace std::chrono;
  const year later = year{y} + years{1};
  return static_cast<int>(later);
}

// rules: STN-4
// expect: stone: assuming
unsigned third_friday_day(int y, unsigned m) {
  using namespace std::chrono;
  const year_month_weekday ymw{year{y}, month{m}, Friday[3]};
  return static_cast<unsigned>(year_month_day{sys_days{ymw}}.day());
}

// rules: STN-4
// expect: stone: assuming
bool literal_date_ok() {
  using namespace std::chrono;
  return (2025y / March / 31d).ok();
}

// The time zone database is read from disk: not trusted.
// rules: STN-4
// expect: zone_label_length: not-stone
unsigned long zone_label_length() {
  const std::chrono::time_zone* zone = std::chrono::locate_zone("UTC");
  return zone->name().size();
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"feb_has_29", [] { return feb_has_29(2000) && !feb_has_29(2100) ? 0 : 1; }},
               {"month_length", [] { return month_length(2025, 4) == 30 ? 0 : 1; }},
               {"iso_weekday", [] { return iso_weekday(2026, 12, 13) == 7 ? 0 : 1; }},
               {"next_year_number", [] { return next_year_number(1999) == 2000 ? 0 : 1; }},
               {"third_friday_day", [] { return third_friday_day(2026, 1) == 16 ? 0 : 1; }},
               {"literal_date_ok", [] { return literal_date_ok() ? 0 : 1; }},
               {"month_length#2", [] { (void)month_length(2025, 14); return 0; }},
               {"iso_weekday#2", [] { (void)iso_weekday(2025, 2, 30); return 0; }},
               {"next_year_number#2", [] { (void)next_year_number(32767); return 0; }})
#endif
