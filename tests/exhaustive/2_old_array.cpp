// Family 2: an array updated in place, the contract with PORK_OLD (SLV-51).
// The inputs are the initial value of every element and an index.
#include <pork/annotations.hpp>

#include <array>
#include <cstddef>
#include <cstdint>

using Cells = std::array<std::uint8_t, 4>;

// Wraps at 255: the new value is the old one plus one, modulo 256, and the
// other cells keep theirs.
// reference: holds
void bump(Cells& c, std::size_t i) {
  PORK_PRE(i < 4);
  PORK_POST(void, c[i] == static_cast<std::uint8_t>(PORK_OLD(c[i]) + 1) &&
                      (i == 0 || c[0] == PORK_OLD(c[0])) && (i == 3 || c[3] == PORK_OLD(c[3])));
  c[i] = static_cast<std::uint8_t>(c[i] + 1);
}

// The claim that the cell grows is false at 255.
// reference: broken
void bump_wrong(Cells& c, std::size_t i) {
  PORK_PRE(i < 4);
  PORK_POST(void, c[i] > PORK_OLD(c[i]));
  c[i] = static_cast<std::uint8_t>(c[i] + 1);
}

// Saturating: grows unless it is at 255.
// reference: holds
void bump_saturating(Cells& c, std::size_t i) {
  PORK_PRE(i < 4);
  PORK_POST(void, (PORK_OLD(c[i]) == 255 && c[i] == 255) || c[i] == PORK_OLD(c[i]) + 1);
  if (c[i] != 255) c[i] = static_cast<std::uint8_t>(c[i] + 1);
}

// The claim that the cell next to i keeps its value is false: the step
// writes it too.
// reference: broken
void spill_wrong(Cells& c, std::size_t i) {
  PORK_PRE(i < 3);
  PORK_POST(void, c[i + 1] == PORK_OLD(c[i + 1]));
  c[i] = static_cast<std::uint8_t>(c[i] / 2);
  c[i + 1] = static_cast<std::uint8_t>(c[i + 1] | 1U);
}

#ifdef PORK_EXHAUSTIVE
#include <pork/exhaustive.hpp>
using pork_exhaustive::broken;
using pork_exhaustive::holds;
using pork_exhaustive::Log;
using pork_exhaustive::Outcome;
using pork_exhaustive::skip;

// a: the value of every cell, b: the index.
PORK_EXHAUSTIVE_CASES(
    {"bump",
     [](std::uint8_t a, std::uint8_t b, Log& log) -> Outcome {
       if (!(b < 4)) return skip;
       Cells c{a, a, a, a};
       const Cells old = c;
       bump(c, b);
       log.value("before", old[b]);
       log.value("after", c[b]);
       log.branch(a == 255 ? 0 : 1);
       bool others = true;
       for (std::size_t k = 0; k < 4; ++k)
         if (k != b) others = others && c[k] == old[k];
       return c[b] == static_cast<std::uint8_t>(old[b] + 1) && others ? holds : broken;
     }},
    {"bump_wrong",
     [](std::uint8_t a, std::uint8_t b, Log& log) -> Outcome {
       if (!(b < 4)) return skip;
       Cells c{a, a, a, a};
       const Cells old = c;
       bump_wrong(c, b);
       log.value("before", old[b]);
       log.value("after", c[b]);
       log.branch(a == 255 ? 0 : 1);
       return c[b] > old[b] ? holds : broken;
     }},
    {"bump_saturating",
     [](std::uint8_t a, std::uint8_t b, Log& log) -> Outcome {
       if (!(b < 4)) return skip;
       Cells c{a, a, a, a};
       const Cells old = c;
       bump_saturating(c, b);
       log.value("before", old[b]);
       log.value("after", c[b]);
       log.branch(a == 255 ? 0 : 1);
       return (old[b] == 255 && c[b] == 255) || c[b] == old[b] + 1 ? holds : broken;
     }},
    {"spill_wrong",
     [](std::uint8_t a, std::uint8_t b, Log& log) -> Outcome {
       if (!(b < 3)) return skip;
       Cells c{a, a, a, a};
       const Cells old = c;
       spill_wrong(c, b);
       log.value("before", old[b + 1]);
       log.value("after", c[b + 1]);
       log.branch(a % 2);
       return c[b + 1] == old[b + 1] ? holds : broken;
     }})
#endif
