// pork-args: --silver
//
// SLV-142: a loop proved by induction whose round is a plain call of its
// step, where the step returns at once when a flag in the state is set,
// gets a note on stderr: the rest of the rounds do nothing. Only a note:
// the verdicts are as without it.

// std-trust: builtin
#include <cstddef>
#include <cstdint>
#include <pork/annotations.hpp>
#include <span>

namespace notes {

constexpr std::size_t kMax = std::size_t{1} << 20;

struct Sum {
  bool stop;
  std::uint32_t total;
};

// rules: SLV-125
// expect: silver: assuming
Sum add_four(Sum st, std::size_t k, std::span<const std::uint8_t, 4> part) {
  PORK_PRE(k <= kMax && st.total <= (k << 8));
  PORK_POST(Sum r, r.total <= ((k + 4) << 8));
  if (st.stop) return st;
  for (std::uint8_t b : part) {
    if (b == 0xff) {
      st.stop = true;
      return st;
    }
    st.total += b;
  }
  return st;
}

// The state as the step's result: the same note.
// rules: SLV-142
// expect: silver: assuming
std::uint32_t total_of(std::span<const std::uint8_t> in) {
  PORK_PRE(in.size() <= kMax);
  Sum st{false, 0};
  // expect-note: 'notes::add_four' does nothing once 'st.stop' holds, but the loop still runs every round; letting it return false then, with 'if (!notes::add_four(...)) break;', may be faster [HLP-FAST-BREAK-1]
  for (std::size_t k = 0; k + 4 <= in.size(); k += 4) st = add_four(st, k, in.subspan(k).first<4>());
  return st.total;
}

// rules: SLV-125
// expect: silver: assuming
bool add_four_or_stop(std::size_t k, std::span<const std::uint8_t, 4> part, Sum& st) {
  PORK_PRE(k <= kMax && st.total <= (k << 8));
  PORK_POST(bool, st.total <= ((k + 4) << 8));
  for (std::uint8_t b : part) {
    if (b == 0xff) return false;
    st.total += b;
  }
  return true;
}

// The loop leaves when the step is done: no note.
// rules: SLV-142
// expect: silver: assuming
std::uint32_t total_until(std::span<const std::uint8_t> in) {
  PORK_PRE(in.size() <= kMax);
  Sum st{false, 0};
  for (std::size_t k = 0; k + 4 <= in.size(); k += 4)
    if (!add_four_or_stop(k, in.subspan(k).first<4>(), st)) break;
  return st.total;
}

// rules: SLV-125
// expect: silver: assuming
void add_unless_last(std::size_t k, std::span<const std::uint8_t, 4> part, Sum& st, std::size_t last) {
  PORK_PRE(k <= kMax && st.total <= (k << 8));
  PORK_POST(void, st.total <= ((k + 4) << 8));
  if (k == last) return;
  for (std::uint8_t b : part) st.total += b;
}

// The early return reads no state, only the counter and a value: no note.
// rules: SLV-142
// expect: silver: assuming
std::uint32_t total_but_one(std::span<const std::uint8_t> in, std::size_t last) {
  PORK_PRE(in.size() <= kMax);
  Sum st{false, 0};
  for (std::size_t k = 0; k + 4 <= in.size(); k += 4) add_unless_last(k, in.subspan(k).first<4>(), st, last);
  return st.total;
}

}  // namespace notes
