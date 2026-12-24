// SLV-68: a std::span over an owned array larger than the model, given to a
// function with PORK_POST, is taken by the function's contract: the caller
// checks the precondition with the real size, and the elements of a writable
// span get new values. The called function has to be silver for every size.
// pork-args: --silver
#include <array>
#include <cstddef>
#include <cstdint>
#include <pork/annotations.hpp>
#include <span>

constexpr std::size_t kPixels = 4096;
using Image = std::array<std::uint8_t, kPixels>;

// rules: SLV-68
// expect: silver: assuming
bool invert_four(std::span<std::uint8_t, 4> px) {
  PORK_POST(bool, true);
  for (std::uint8_t& p : px) p = static_cast<std::uint8_t>(255 - p);
  return true;
}

// rules: SLV-68
// expect: silver: assuming
void invert_pixels(std::span<std::uint8_t> pixels) {
  PORK_PRE(pixels.size() <= kPixels);
  PORK_POST(void, true);
  for (std::size_t k = 0; k + 4 <= pixels.size(); k += 4)
    if (!invert_four(pixels.subspan(k).first<4>())) break;
}

// rules: SLV-68
// expect: silver: assuming
void invert_image(Image& img) { invert_pixels(img); }

// rules: SLV-68
// expect: silver: assuming
int still_in_range(Image& img) {
  invert_pixels(img);
  return img[kPixels - 1] + img[0];
}

// The elements get new values: the caller may not keep what it wrote.
// rules: SLV-68
// expect: stone: not silver: division by zero
int kept_value(Image& img) {
  img[3] = 1;
  invert_pixels(img);
  return 100 / img[3];
}

// rules: SLV-68
// expect: silver: assuming
std::uint64_t total(std::span<const std::uint8_t> pixels) {
  PORK_PRE(pixels.size() <= kPixels);
  PORK_POST(std::uint64_t, true);
  std::uint64_t t = 0;
  for (std::size_t k = 0; k < pixels.size() && k < 4; ++k) t += pixels[k];
  return t;
}

// A read-only span leaves the array as it was.
// rules: SLV-68
// expect: silver: assuming
int read_only(Image& img) {
  img[3] = 1;
  (void)total(img);
  return 100 / img[3];
}

// rules: SLV-68
// expect: silver: assuming
void clear_small(std::span<std::uint8_t> s) {
  PORK_PRE(s.size() <= 1000);
  PORK_POST(void, true);
  for (std::size_t k = 0; k < s.size() && k < 4; ++k) s[k] = 0;
}

// The precondition is checked with the real size.
// rules: SLV-68
// expect: stone: not silver: precondition of 'clear_small'
void too_big(Image& img) { clear_small(img); }

// The loop writes the span's elements: by induction, any size (SLV-125).
// rules: SLV-68, SLV-125
// expect: silver: assuming std::span size <= PTRDIFF_MAX / element size
void clear_first(std::span<std::uint8_t> s) {
  PORK_PRE(s.size() <= kPixels);
  PORK_POST(void, true);
  for (std::uint8_t& b : s) b = 0;
}

// clear_first holds for any size: the whole image goes by its contract.
// rules: SLV-68
// expect: silver: assuming std::span size <= PTRDIFF_MAX / element size
void bounded_callee(Image& img) { clear_first(img); }

// rules: SLV-68
// expect: silver: assuming
void invert_no_post(std::span<std::uint8_t> pixels) {
  PORK_PRE(pixels.size() <= kPixels);
  for (std::size_t k = 0; k + 4 <= pixels.size(); k += 4)
    if (!invert_four(pixels.subspan(k).first<4>())) break;
}

// rules: SLV-68
// expect: stone: not silver: cannot translate to C: std::span from an array of 4096 elements above --vector-bound + --vector-growth (with PORK_POST, 'invert_no_post' would take it by its contract, SLV-68)
void without_post(Image& img) { invert_no_post(img); }

using Flags = std::array<bool, kPixels>;

// rules: SLV-68
// expect: silver: assuming
void set_first(std::span<bool> s) {
  PORK_PRE(s.size() <= kPixels);
  PORK_POST(void, true);
  if (!s.empty()) s[0] = true;
}

// A bool has values that are not bit patterns of it: not translated.
// rules: SLV-68
// expect: stone: not silver: cannot translate to C: std::span from an array of 4096 elements above --vector-bound
void flags(Flags& f) { set_first(f); }

// Only the array passed to the callee may change, even at offset zero.
using Tile = std::array<std::uint8_t, 25>;
struct Frame { int head; Tile pixels; int tail; };
struct Tagged { Tile pixels; int tag; };

// rules: SLV-68
// expect: silver: assuming
int siblings(Frame& f) {
  f.head = 1;
  f.tail = 1;
  invert_pixels(f.pixels);
  return 100 / f.head + 100 / f.tail;
}

// rules: SLV-68
// expect: silver: assuming
int tag(Tagged& t) {
  t.tag = 1;
  invert_pixels(t.pixels);
  return 100 / t.tag;
}

// rules: SLV-68
// expect: stone: not silver: division by zero
int changed_pixel(Frame& f) {
  f.pixels[24] = 1;
  invert_pixels(f.pixels);
  return 100 / f.pixels[24];
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"invert_image", [] { Image img{}; invert_image(img); return img[0] == 255 && img[4095] == 255 ? 0 : 1; }},
    {"read_only", [] { Image img{}; return read_only(img) == 100 ? 0 : 1; }},
    {"bounded_callee", [] { Image img{}; img[7] = 3; bounded_callee(img); return img[7] == 0 ? 0 : 1; }},
    {"flags", [] { Flags f{}; flags(f); return f[0] ? 0 : 1; }})
#endif
