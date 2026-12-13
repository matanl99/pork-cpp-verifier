// STN-77: the std iterator forms of copy, copy_if, copy_backward, move,
// move_backward, transform, partial_sum and adjacent_difference return a
// position in the destination ("Returns: result + N"), so the result
// borrows the destination only (resultIn in summaries/std.txt). Before, it
// borrowed every argument, and `it - out.begin()` was rejected.

// std-trust: builtin
#include <algorithm>
#include <array>
#include <cstdint>
#include <numeric>
#include <utility>
#include <vector>

using Bytes = std::vector<std::uint8_t>;

// rules: STN-77
// expect: stone: assuming
long copied(Bytes& out, const Bytes& src) {
  auto it = std::copy(src.begin(), src.end(), out.begin());
  return it - out.begin();
}

// rules: STN-77
// expect: stone: assuming
long copied_from_array(Bytes& out) {
  const std::array<std::uint8_t, 3> b{1, 2, 3};
  auto it = std::copy(b.begin(), b.end(), out.begin());
  return it - out.begin();
}

// rules: STN-77
// expect: stone: assuming
long kept(Bytes& out, const Bytes& src) {
  auto it = std::copy_if(src.begin(), src.end(), out.begin(), [](std::uint8_t x) { return x > 3; });
  return it - out.begin();
}

// rules: STN-77
// expect: stone: assuming
long backward(Bytes& out, const Bytes& src) {
  auto it = std::copy_backward(src.begin(), src.end(), out.end());
  return it - out.begin();
}

// rules: STN-77
// expect: stone: assuming
long moved(Bytes& out, Bytes& src) {
  auto it = std::move(src.begin(), src.end(), out.begin());
  return it - out.begin();
}

// rules: STN-77
// expect: stone: assuming
long incremented(Bytes& out, const Bytes& src) {
  auto it = std::transform(src.begin(), src.end(), out.begin(),
                           [](std::uint8_t x) { return static_cast<std::uint8_t>(x + 1); });
  return it - out.begin();
}

// rules: STN-77
// expect: stone: assuming
long xored(Bytes& out, const Bytes& a, const Bytes& b) {
  auto it = std::transform(a.begin(), a.end(), b.begin(), out.begin(),
                           [](std::uint8_t x, std::uint8_t y) { return static_cast<std::uint8_t>(x ^ y); });
  return it - out.begin();
}

// rules: STN-77
// expect: stone: assuming
long sums(std::vector<int>& out, const std::vector<int>& src) {
  auto it = std::partial_sum(src.begin(), src.end(), out.begin());
  return it - out.begin();
}

// The result does not borrow the source: changing it afterwards is fine.
// rules: STN-77
// expect: stone: assuming
std::uint8_t source_changed(Bytes& out, Bytes& src) {
  if (src.size() > out.size() || src.size() == out.size()) return 0;
  auto it = std::copy(src.begin(), src.end(), out.begin());
  src.push_back(1);
  return *it;
}

// The result is a position in out, not in src.
// rules: STN-77
// expect: not-stone: loans: subtracts 'src[*]' from 'out[*]', which are not known to be the same object
long wrong_object(Bytes& out, const Bytes& src) {
  auto it = std::copy(src.begin(), src.end(), out.begin());
  return it - src.begin();
}

// The result borrows out: out goes away while it is used.
// rules: STN-77
// expect: not-stone: loans: 'it' borrows 'out[*]', which goes out of scope at line 103 while 'it' is used at line 104
std::uint8_t dangling(const Bytes& src) {
  Bytes keep(1);
  Bytes::iterator it = keep.begin();
  {
    Bytes out(src.size() + 1);
    it = std::copy(src.begin(), src.end(), out.begin());
  }
  return *it;
}

// rules: STN-77
// expect: not-stone: loans: changes 'out' while 'it' borrows 'out[*]' and is used later
std::uint8_t destination_grown(Bytes& out, const Bytes& src) {
  auto it = std::copy(src.begin(), src.end(), out.begin());
  out.push_back(1);
  return *it;
}

// std::ranges::copy returns {in, out}: in points into src and still borrows it.
// rules: STN-77
// expect: not-stone: loans: changes 'src' while 'r' borrows 'src[*]' and is used later
std::uint8_t ranges_in(Bytes& out, Bytes& src) {
  auto r = std::ranges::copy(src.begin(), src.end(), out.begin());
  src.push_back(1);
  return *r.in;
}
