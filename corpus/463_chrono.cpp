// STN-4: durations and time points of <chrono> are values (counts of ticks);
// arithmetic, comparison and the casts are trusted std. now() of a clock reads
// the system's clock and is input, like std::cin (STN-171); sleep_for waits.
// std-trust: builtin
#include <chrono>
#include <thread>

// rules: STN-4
// expect: stone: assuming
long long whole_seconds(long long ms) {
  const std::chrono::milliseconds span(ms);
  return std::chrono::duration_cast<std::chrono::seconds>(span).count();
}

// rules: STN-4
// expect: stone: assuming
bool longer(int minutes_a, int seconds_b) {
  const auto a = std::chrono::minutes(minutes_a);
  const auto b = std::chrono::seconds(seconds_b);
  return a > b;
}

// rules: STN-4
// expect: stone: assuming
double in_hours(double seconds) {
  const std::chrono::duration<double> span(seconds);
  return std::chrono::duration<double, std::ratio<3600>>(span).count();
}

// rules: STN-171
// expect: stone: assuming input std::chrono::steady_clock::now
long long elapsed_us() {
  const auto begun = std::chrono::steady_clock::now();
  const auto ended = std::chrono::steady_clock::now();
  return std::chrono::duration_cast<std::chrono::microseconds>(ended - begun).count();
}

// rules: STN-171
// expect: stone: assuming input std::chrono::system_clock::now
bool after_epoch() {
  const auto t = std::chrono::system_clock::now();
  return t.time_since_epoch().count() > 0;
}

// rules: STN-4
// expect: stone: assuming
void pause_ms(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"whole_seconds", [] { return whole_seconds(2500) == 2 ? 0 : 1; }},
    {"longer", [] { return longer(1, 59) && !longer(1, 61) ? 0 : 1; }},
    {"in_hours", [] { return in_hours(7200.0) == 2.0 ? 0 : 1; }},
    {"elapsed_us", [] { return elapsed_us() >= 0 ? 0 : 1; }});
#endif
