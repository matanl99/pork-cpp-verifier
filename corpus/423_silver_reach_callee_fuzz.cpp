// SLV-52 and SLV-88 together: with the random runs on, the called function's
// markers count too. The runs used to answer with the root's markers only,
// so a caller with bounded inputs failed on statements in the called
// function that every input reaches (corpus 338 runs without the random runs).
// pork-args: --silver --silver-fuzz-reach=true --silver-eva=false --silver-timeout=10 --no-warnings
#include <string>
#include <vector>

// rules: SLV-52, SLV-88
// expect: silver
bool is_three(unsigned long n) {
  const bool x = n == 3;
  return x;
}

// rules: SLV-52, SLV-88
// expect: silver: assuming
bool string_size(const std::string& s) { return is_three(s.size()); }

// rules: SLV-52, SLV-88
// expect: silver: assuming
bool vector_size(const std::vector<int>& v) { return is_three(v.size()); }

// A statement that needs more than the model's bounds: the runs never reach
// it, so the program goes on to cbmc, whose answer holds.
// Model B (SLV-130), where the vector has any size, reaches it.
// rules: SLV-52, SLV-88, SLV-130
// expect: silver: assuming std::vector size <= PTRDIFF_MAX / element size
int helper(const std::vector<int>& v) {
  if (v.size() > 20) {
    return 0;
  }
  return 2;
}

// rules: SLV-52, SLV-88, SLV-130
// expect: stone: not silver: division by zero in 100 / helper(...) at 423_silver_reach_callee_fuzz.cpp:39
// expect[esbmc]: stone: not silver: division by zero at 423_silver_reach_callee_fuzz.cpp:
int via_helper(const std::vector<int>& v) { return 100 / helper(v); }

// A std::string keeps the bound of model A: never reached, as cbmc says.
// rules: SLV-52, SLV-88
// expect: stone: not silver: line 46 is never reached in the proof
int helper_text(const std::string& s) {
  if (s.size() > 20) {
    return 0;
  }
  return 2;
}
// rules: SLV-52, SLV-88
// expect: stone: not silver: line 46 of 'helper_text' is never reached in the proof of this caller
int via_helper_text(const std::string& s) { return 100 / helper_text(s); }
