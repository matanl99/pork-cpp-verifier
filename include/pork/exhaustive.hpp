#pragma once

// Exhaustive reference checks (tests/check_exhaustive.py). A case file puts
// its checks last, inside #ifdef PORK_EXHAUSTIVE, so that pork never sees
// them:
//
//   #ifdef PORK_EXHAUSTIVE
//   #include <pork/exhaustive.hpp>
//   PORK_EXHAUSTIVE_CASES(
//       {"halve", [](std::uint8_t a, std::uint8_t, pork_exhaustive::Log& log) {
//          if (!(a % 2 == 0)) return pork_exhaustive::skip;       // the precondition
//          int r = halve(a);
//          log.value("a", a);
//          log.value("r", r);
//          return r * 2 == a ? pork_exhaustive::holds : pork_exhaustive::broken;
//        }})
//   #endif
//
// The name is the function the check is about, as pork reports it. The
// check runs for every pair of 8-bit inputs (a, b): `skip` when the inputs
// do not meet the precondition (they are not allowed), `holds` when the
// postcondition holds, `broken` when it does not. A sanitizer report while
// the check runs is a run-time error on an allowed input. log.branch(n)
// marks a branch reached; log.value(name, v) records a value shown for a
// witness. The check is written by hand, separately from the contract.
//
// Run with no argument the program lists its cases; with a name it runs
// that case over all inputs and prints:
//   allowed N      inputs that meet the precondition
//   broken N       of them, with the postcondition broken
//   branches N     distinct branches marked
//   witness A B name=value ...   the first broken input, if any
// A sanitizer that stops the run prints `crashed A B` first.

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <set>
#include <utility>
#include <vector>

#if defined(__has_include)
#if __has_include(<sanitizer/common_interface_defs.h>)
#include <sanitizer/common_interface_defs.h>
#define PORK_EXHAUSTIVE_DEATH_CALLBACK 1
#endif
#endif

namespace pork_exhaustive {

enum Outcome : int { skip = -1, holds = 0, broken = 1 };

struct Log {
  std::vector<std::pair<const char*, long long>> values;
  std::set<int> branches;
  void value(const char* name, long long v) { values.emplace_back(name, v); }
  void branch(int n) { branches.insert(n); }
};

struct Case {
  const char* name;
  Outcome (*run)(std::uint8_t a, std::uint8_t b, Log& log);
};

inline int current_a = -1;
inline int current_b = -1;

inline void on_death() {
  std::printf("crashed %d %d\n", current_a, current_b);
  std::fflush(stdout);
}

inline int run_all(const Case& c) {
#ifdef PORK_EXHAUSTIVE_DEATH_CALLBACK
  __sanitizer_set_death_callback(on_death);
#endif
  long allowed = 0, broken_count = 0;
  std::set<int> branches;
  bool witnessed = false;
  for (int a = 0; a < 256; ++a)
    for (int b = 0; b < 256; ++b) {
      current_a = a;
      current_b = b;
      Log log;
      Outcome o = c.run(static_cast<std::uint8_t>(a), static_cast<std::uint8_t>(b), log);
      branches.insert(log.branches.begin(), log.branches.end());
      if (o == skip) continue;
      ++allowed;
      if (o != broken) continue;
      ++broken_count;
      if (!witnessed) {
        witnessed = true;
        std::printf("witness %d %d", a, b);
        for (const auto& [name, v] : log.values) std::printf(" %s=%lld", name, v);
        std::printf("\n");
      }
    }
  std::printf("allowed %ld\nbroken %ld\nbranches %zu\n", allowed, broken_count, branches.size());
  return 0;
}

}  // namespace pork_exhaustive

#define PORK_EXHAUSTIVE_CASES(...)                                               \
  int main(int argc, char** argv) {                                              \
    static const ::pork_exhaustive::Case cases[] = {__VA_ARGS__};                \
    for (const ::pork_exhaustive::Case& c : cases) {                             \
      if (argc < 2) std::puts(c.name);                                           \
      else if (std::strcmp(argv[1], c.name) == 0) return ::pork_exhaustive::run_all(c); \
    }                                                                            \
    return argc < 2 ? 0 : 99;                                                    \
  }
