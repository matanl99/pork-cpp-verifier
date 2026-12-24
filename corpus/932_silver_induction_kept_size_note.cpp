// pork-args: --silver --silver-timeout=30
//
// SLV-125: a step may get the container of the loop's condition by
// reference when its contract keeps the size (PORK_UNCHANGED(d.size())).
// Without that the loop is unrolled, as the step might change the bound;
// when that alone keeps the loop from the form, a note on stderr names the
// line to add (HLP-KEPT-SIZE-1). An unrolled loop holds only up to
// --vector-bound elements, or stops at the bound on rounds.

// std-trust: builtin
#include <cstddef>
#include <cstdint>
#include <pork/annotations.hpp>
#include <vector>

namespace kept_size {

inline constexpr std::size_t slice = 16;

// rules: SLV-17
// expect: silver: assuming std::vector size <= PTRDIFF_MAX / element size
bool fill_slice(std::vector<std::uint8_t>& dst, std::size_t from) {
  PORK_PRE(from <= dst.size());
  PORK_POST(bool, true);
  for (std::size_t k = 0; k < slice; ++k) {
    if (k >= dst.size() - from) return true;
    dst[from + k] = 1;
  }
  return true;
}

// rules: SLV-17, SLV-49
// expect: silver: assuming std::vector size <= PTRDIFF_MAX / element size
bool fill_slice_kept(std::vector<std::uint8_t>& dst, std::size_t from) {
  PORK_PRE(from <= dst.size());
  PORK_UNCHANGED(dst.size());
  PORK_POST(bool, true);
  for (std::size_t k = 0; k < slice; ++k) {
    if (k >= dst.size() - from) return true;
    dst[from + k] = 1;
  }
  return true;
}

// The counter by reference too: not the form for another reason, no note.
// rules: SLV-17
// expect: silver: assuming std::vector size <= PTRDIFF_MAX / element size
bool fill_at(std::vector<std::uint8_t>& dst, std::size_t& from) {
  PORK_PRE(from <= dst.size());
  PORK_POST(bool, true);
  if (from < dst.size()) dst[from] = 1;
  return true;
}

// rules: SLV-125
// expect: silver: assuming std::vector size <= 16
bool fill_all(std::vector<std::uint8_t>& out) {
  for (std::size_t from = 0; from < out.size(); from += slice) {
    // expect-note: 'kept_size::fill_slice' gets 'out', the container of the loop's condition, by reference, and its contract does not keep the size; add 'PORK_UNCHANGED(dst.size());'
    if (!fill_slice(out, from)) return false;
  }
  return true;
}

// rules: SLV-125
// expect: silver: assuming std::vector size <= PTRDIFF_MAX / element size
bool fill_all_kept(std::vector<std::uint8_t>& out) {
  for (std::size_t from = 0; from < out.size(); from += slice) {
    if (!fill_slice_kept(out, from)) return false;
  }
  return true;
}

// rules: SLV-125
// expect: stone: not silver (model limit): loop proof reached the unrolling limit of 64 steps
bool fill_each(std::vector<std::uint8_t>& out) {
  for (std::size_t from = 0; from < out.size(); from += 1) {
    if (!fill_at(out, from)) return false;
  }
  return true;
}

}  // namespace kept_size
