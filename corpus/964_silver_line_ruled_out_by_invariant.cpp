// pork-args: --silver
//
// SLV-52: a line that is never reached under the size bound, and that
// within the bound only inputs that break an invariant inside would reach.
// The reason names the invariant; a caller whose proof holds the body
// points to the function. More elements may reach the line too, so the
// reason does not rule the bound out. A line that only more elements
// reach keeps the reason about the bound.

// std-trust: builtin
#include <pork/annotations.hpp>
#include <vector>

namespace ruled_out {

struct Part {
  int level{1};
  // rules: SLV-19
  // expect: silver
  PORK_INVARIANT(level >= 0 && level <= 20);
};

// rules: SLV-52, SLV-19
// expect: stone: not silver: line 28 is never reached in the proof: within the model's bounds only inputs that break the invariant of 'ruled_out::Part' inside 'ps' reach it; if the check only repeats an invariant it can be removed, otherwise more elements (--vector-bound) may reach it
bool all_fine(const std::vector<Part>& ps) {
  for (const Part& p : ps) {
    if (p.level > 20) {
      return false;
    }
  }
  return true;
}

// rules: SLV-52, SLV-19
// expect: stone: not silver: line 28 of 'ruled_out::all_fine' is never reached in the proof of this caller: within the model's bounds only inputs that break the invariant of 'ruled_out::Part' inside 'ps' reach it in 'ruled_out::all_fine' itself
int uses(const std::vector<Part>& ps) { return all_fine(ps) ? 1 : 2; }

// rules: SLV-52
// expect: stone: not silver: line 42 is never reached in the proof: it needs more than the model's bounds
int beyond(const std::vector<Part>& ps) {
  if (ps.size() > 40) {
    return 1;
  }
  return 0;
}

// rules: SLV-52, SLV-19
// expect: silver: assuming std::vector size <= 16
int total(const std::vector<Part>& ps) {
  int sum = 0;
  for (const Part& p : ps) {
    if (p.level > 10) {
      sum += 1;
    }
  }
  return sum;
}

// A longer std::vector reaches the line too: the reason leaves that open.
// rules: SLV-52, SLV-19
// expect: stone: not silver: line 65 is never reached in the proof: within the model's bounds only inputs that break the invariant of 'ruled_out::Part' inside 'ps' reach it; if the check only repeats an invariant it can be removed, otherwise more elements (--vector-bound) may reach it
bool long_or_broken(const std::vector<Part>& ps) {
  for (const Part& p : ps) {
    if (ps.size() > 40 || p.level > 20) {
      return false;
    }
  }
  return true;
}

struct Count {
  int n{0};
  // rules: SLV-19
  // expect: silver
  PORK_INVARIANT(n >= 0);
};

// Invariants inside two inputs are left out together: either may be it.
// rules: SLV-52, SLV-19
// expect: stone: not silver: line 84 is never reached in the proof: within the model's bounds only inputs that break the invariant of 'ruled_out::Part' inside 'a' or the invariant of 'ruled_out::Count' inside 'b' reach it
bool two_inputs(const std::vector<Part>& a, const std::vector<Count>& b) {
  for (const Part& p : a) {
    if (p.level < 0) {
      return false;
    }
  }
  return b.size() < 100;
}

}  // namespace ruled_out
