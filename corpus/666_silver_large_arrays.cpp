// pork-args: --silver
//
// SLV-125 over a std::array of 64 KiB: the forms in the quick start's
// section "Large arrays in Silver". Each loop is one call of a step that
// gets the array and k, so it is proved by induction for all 65536 rounds.
// Loops whose bound is not the array's size (a length n, a half, the
// neighbours of a stencil, rows and columns, backwards) are written over the
// whole array, and the step decides what a round does. A plain loop is
// unrolled and stops at --unwind. Last, a 1 MiB array through a span whose
// step gets parts: each proof sees only what its function gets.

// std-trust: builtin
#include <array>
#include <cstddef>
#include <cstdint>
#include <pork/annotations.hpp>
#include <span>

namespace large {

constexpr std::size_t kSize = 65536;
constexpr std::size_t kWidth = 256;
using Image = std::array<std::uint8_t, kSize>;

// --- in place: the step gets the array and k ---------------------------

// rules: SLV-17
// expect: silver: assuming
void invert_at(Image& img, std::size_t k) {
    PORK_PRE(k < img.size());
    PORK_POST(void, true);
    img[k] = static_cast<std::uint8_t>(255 - img[k]);
}

// rules: SLV-125
// expect: silver: assuming
void invert(Image& img) {
    for (std::size_t k = 0; k < img.size(); ++k) invert_at(img, k);
}

// The same loop without a step is unrolled. Over 4 KiB, so that the proof
// that it stops at --unwind is quick; over the whole image it takes most of
// the time limit.
using Strip = std::array<std::uint8_t, 4096>;

// rules: SLV-16
// expect: stone: not silver (model limit): loop proof reached the unrolling limit of
void invert_plain(Strip& img) {
    for (std::size_t k = 0; k < img.size(); ++k) img[k] = static_cast<std::uint8_t>(255 - img[k]);
}

// --- reading with state: the bound on the state grows with k -----------

struct Sum {
    std::uint64_t total;
};

// rules: SLV-17
// expect: silver: assuming
bool add_at(const Image& img, std::size_t k, Sum& s) {
    PORK_PRE(k < img.size() && s.total <= (k << 8));
    PORK_POST(bool, s.total <= ((k + 1) << 8));
    s.total += img[k];
    return true;
}

// rules: SLV-125
// expect: silver: assuming
std::uint64_t brightness(const Image& img) {
    Sum s{0};
    for (std::size_t k = 0; k < img.size(); ++k)
        if (!add_at(img, k, s)) break;
    return s.total;
}

// --- a length n: the step stops the loop -------------------------------

// rules: SLV-17
// expect: silver: assuming
bool invert_below(Image& img, std::size_t k, std::size_t n) {
    PORK_PRE(k < img.size());
    PORK_POST(bool, true);
    if (k >= n) return false;
    img[k] = static_cast<std::uint8_t>(255 - img[k]);
    return true;
}

// rules: SLV-125
// expect: silver: assuming
void invert_first(Image& img, std::size_t n) {
    for (std::size_t k = 0; k < img.size(); ++k)
        if (!invert_below(img, k, n)) break;
}

// --- rows and columns: one loop, the step computes y and x -------------

// rules: SLV-17
// expect: silver: assuming
void darken_at(Image& img, std::size_t k) {
    PORK_PRE(k < img.size());
    PORK_POST(void, true);
    const std::size_t y = k / kWidth;
    const std::size_t x = k % kWidth;
    if (y == 0 || x == 0) return;  // the border stays
    img[k] = static_cast<std::uint8_t>(img[k] / 2u);
}

// rules: SLV-125
// expect: silver: assuming
void darken(Image& img) {
    for (std::size_t k = 0; k < img.size(); ++k) darken_at(img, k);
}

// --- backwards: the step mirrors k --------------------------------------

// rules: SLV-17
// expect: silver: assuming
void invert_mirror_at(Image& img, std::size_t k) {
    PORK_PRE(k < img.size());
    PORK_POST(void, true);
    const std::size_t i = img.size() - 1 - k;
    img[i] = static_cast<std::uint8_t>(255 - img[i]);
}

// rules: SLV-125
// expect: silver: assuming
void invert_backwards(Image& img) {
    for (std::size_t k = 0; k < img.size(); ++k) invert_mirror_at(img, k);
}

// --- reverse: the step swaps in the first half and stops the loop -------

// rules: SLV-17
// expect: silver: assuming
bool swap_at(Image& img, std::size_t k) {
    PORK_PRE(k < img.size());
    PORK_POST(bool, true);
    if (k >= img.size() / 2) return false;
    const std::uint8_t t = img[k];
    img[k] = img[img.size() - 1 - k];
    img[img.size() - 1 - k] = t;
    return true;
}

// rules: SLV-125
// expect: silver: assuming
void reverse(Image& img) {
    for (std::size_t k = 0; k < img.size(); ++k)
        if (!swap_at(img, k)) break;
}

// --- a stencil: the step copies the edges --------------------------------

// rules: SLV-17
// expect: silver: assuming
void blur_at(const Image& src, Image& dst, std::size_t k) {
    PORK_PRE(k < src.size());
    PORK_POST(void, true);
    if (k == 0 || k + 1 == src.size()) {
        dst[k] = src[k];
        return;
    }
    dst[k] = static_cast<std::uint8_t>((src[k - 1] + 2u * src[k] + src[k + 1]) / 4u);
}

// rules: SLV-125
// expect: silver: assuming
void blur(const Image& src, Image& dst) {
    for (std::size_t k = 0; k < src.size(); ++k) blur_at(src, dst, k);
}

// --- comparing two arrays: the step answers, the loop returns ------------
// SLV-52: the reachability self-test reaches both returns with two 64 KiB
// inputs, as cbmc no longer writes a counterexample for each of them.

// rules: SLV-17
// expect: silver: assuming
bool same_at(const Image& a, const Image& b, std::size_t k) {
    PORK_PRE(k < a.size() && k < b.size());
    PORK_POST(bool, true);
    return a[k] == b[k];
}

// rules: SLV-125, SLV-52
// expect: silver: assuming
bool equal(const Image& a, const Image& b) {
    for (std::size_t k = 0; k < a.size(); ++k)
        if (!same_at(a, b, k)) return false;
    return true;
}

// --- a member array: the loop is in a static member, the member passes ---

class Frame {
  public:
    // rules: SLV-125
    // expect: silver: assuming
    void invert() { invert_all(pixels_); }

  private:
    // rules: SLV-125
    // expect: silver: assuming
    static void invert_all(Image& img) {
        for (std::size_t k = 0; k < img.size(); ++k) invert_at(img, k);
    }

    Image pixels_{};
};

// --- larger arrays: a span, and the step gets parts --------------------

constexpr std::size_t kMax = std::size_t{1} << 24;
using Recording = std::array<std::uint8_t, std::size_t{1} << 20>;  // 1 MiB

// rules: SLV-17
// expect: silver: assuming
bool invert_block(std::size_t k, std::span<std::uint8_t, 16> part) {
    PORK_PRE(k <= kMax);
    PORK_POST(bool, true);
    for (std::uint8_t& b : part) b = static_cast<std::uint8_t>(255 - b);
    return true;
}

// rules: SLV-125, SLV-129
// expect: silver: assuming std::span size <= PTRDIFF_MAX / element size
void invert_all(std::span<std::uint8_t> bytes) {
    PORK_PRE(bytes.size() <= kMax);
    PORK_POST(void, true);
    for (std::size_t k = 0; k + 16 <= bytes.size(); k += 16)
        if (!invert_block(k, bytes.subspan(k).first<16>())) break;
}

// rules: SLV-68
// expect: silver: assuming
void invert_recording(Recording& rec) { invert_all(rec); }

class Recorder {
  public:
    // rules: SLV-68
    // expect: silver: assuming
    void invert() { invert_all(bytes_); }

  private:
    Recording bytes_{};
};

}  // namespace large
