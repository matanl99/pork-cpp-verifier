// STN-170: a sys_time or local_time with an integer count may be
// inserted into an output stream ([time.clock.system.nonmembers],
// [time.clock.local]). The library computes the start of the value's day
// and converts it back to the count; with a signed 64-bit count below a
// day that overflows near the count's minimum, so the verdict carries the
// precondition. A sys_days needs none.
// std-trust: builtin
#include <chrono>
#include <iostream>

// rules: STN-170
// expect: stone: assuming output std::cout, precondition operator<<(sys_time) with the start of its day in range
void print_stamp(std::chrono::sys_seconds t) { std::cout << "at " << t << '\n'; }

// rules: STN-170
// expect: stone: assuming output std::cout, type std::chrono::duration
void print_day(std::chrono::sys_days d) { std::cout << d << '\n'; }

// A 32-bit count of hours is widened first: no precondition.
// rules: STN-170
// expect: stone: assuming output std::cout, type std::chrono::duration
void print_hour(std::chrono::sys_time<std::chrono::duration<int, std::ratio<3600>>> h) { std::cout << h << '\n'; }

// rules: STN-170
// expect: stone: assuming output std::clog, precondition operator<<(sys_time) with the start of its day in range
void print_local(std::chrono::local_time<std::chrono::milliseconds> t) { std::clog << t << '\n'; }

// The UTC clock is written through the leap-second database.
// rules: STN-170
// expect: not-stone: inserts a value of type
void print_utc(std::chrono::utc_seconds t) { std::cout << t << '\n'; }

// rules: STN-170
// expect: not-stone: inserts a value of type
void print_file_time(std::chrono::file_time<std::chrono::seconds> t) { std::cout << t << '\n'; }

#ifdef PORK_RUN
#include <limits>
#include <pork/run.hpp>
PORK_RUN_CASES({"print_stamp", [] { print_stamp(std::chrono::sys_seconds{std::chrono::seconds{1'800'000'000}}); return 0; }},
               // Below the precondition: the library overflows (an alarm).
               {"print_stamp#min", [] {
                  print_stamp(std::chrono::sys_seconds{std::chrono::seconds{std::numeric_limits<long long>::min()}});
                  return 0;
                }},
               {"print_day", [] { print_day(std::chrono::sys_days{std::chrono::days{20'000}}); return 0; }},
               {"print_hour", [] {
                  print_hour(std::chrono::sys_time<std::chrono::duration<int, std::ratio<3600>>>{
                      std::chrono::duration<int, std::ratio<3600>>{std::numeric_limits<int>::min()}});
                  return 0;
                }},
               {"print_local", [] { print_local(std::chrono::local_time<std::chrono::milliseconds>{}); return 0; }})
#endif
