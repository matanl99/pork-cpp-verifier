// pork-args: --silver
//
// SLV-232: a std::chrono::duration is its count, a time_point the count
// since its clock's epoch. Conversions and arithmetic compute as libstdc++
// does, so an overflow in a conversion is a run-time error.

// std-trust: builtin
#include <chrono>

using namespace std::chrono_literals;

// The model computes exactly: 2500 ms are 2 s after truncation.
// rules: SLV-232
// expect: silver: assuming
int whole_seconds() {
  auto d = std::chrono::duration_cast<std::chrono::seconds>(2s + 500ms);
  return 10 / static_cast<int>(d.count() - 1);
}

// ... and the same with 1999 ms divides by zero.
// rules: SLV-232
// expect: stone: not silver (error): division by zero
int whole_seconds_wrong() {
  auto d = std::chrono::duration_cast<std::chrono::seconds>(1999ms);
  return 10 / static_cast<int>(d.count() - 1);
}

// Seconds to milliseconds multiplies by 1000: an unknown count overflows.
// rules: SLV-232
// expect: stone: not silver (error): arithmetic overflow on signed *
long long to_millis(std::chrono::seconds s) { return std::chrono::duration_cast<std::chrono::milliseconds>(s).count(); }

// rules: SLV-232
// expect: silver: assuming
long long to_millis_bounded(std::chrono::seconds s) {
  if (s < -1000000s || s > 1000000s) return 0;
  return std::chrono::duration_cast<std::chrono::milliseconds>(s).count();
}

// Microseconds to seconds divides: no overflow.
// rules: SLV-232
// expect: silver: assuming
long long to_seconds(std::chrono::microseconds d) { return std::chrono::duration_cast<std::chrono::seconds>(d).count(); }

// rules: SLV-232
// expect: silver: assuming
double as_seconds(std::chrono::milliseconds d) { return std::chrono::duration<double>(d).count(); }

// Two readings of a clock may be anything: their difference may overflow.
// rules: SLV-232
// expect: stone: not silver (error): arithmetic overflow on signed -
long long elapsed_us() {
  auto t0 = std::chrono::steady_clock::now();
  auto t1 = std::chrono::steady_clock::now();
  return std::chrono::duration_cast<std::chrono::microseconds>(t1 - t0).count();
}

// rules: SLV-232
// expect: silver: assuming
bool ordered() {
  auto a = std::chrono::steady_clock::now();
  auto b = std::chrono::steady_clock::now();
  return a <= b || a > b;
}

// rules: SLV-232
// expect: stone: not silver (error): division by zero
long long per_part(std::chrono::milliseconds d, unsigned parts) { return (d / parts).count(); }

// rules: SLV-232
// expect: silver: assuming
long long stepped() {
  std::chrono::seconds s{};
  s += 3s;
  ++s;
  s *= 2;
  return 10 / (s.count() - 7);
}
