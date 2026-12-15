// pork-args: --silver
//
// SLV-144: a loop that the prover unrolls many rounds, taking the address
// of a local array in every round (memcpy between a word and its bytes),
// has more addressed objects than cbmc makes room for by default. Silver
// then proves the same program again with room for more objects: the
// checks are the same.

// std-trust: builtin
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>

namespace c615 {

// rules: SLV-144
// expect: silver: assuming std::memcpy, type std::span
std::uint64_t load(std::span<const std::uint8_t, 8> part) {
  std::uint8_t a[8] = {};
  for (std::size_t k = 0; k < 8; ++k) a[k] = part[k];
  std::uint64_t w;
  std::memcpy(&w, a, sizeof w);
  return w;
}

// rules: SLV-144
// expect: silver: assuming std::memcpy, type std::span
void store(std::span<std::uint8_t, 8> part, std::uint64_t w) {
  std::uint8_t a[8] = {};
  std::memcpy(a, &w, sizeof a);
  for (std::size_t k = 0; k < 8; ++k) part[k] = a[k];
}

// rules: SLV-144
// expect: silver
std::uint64_t mix(std::uint64_t w) { return w ^ (w >> 7); }

// The word loop reads and writes eight bytes at a time; the rest one by one.
// rules: SLV-144
// expect: silver: assuming std::memcpy, std::span size <= 16
void transform(std::span<const std::uint8_t> in, std::span<std::uint8_t> out) {
  std::size_t n = in.size() < out.size() ? in.size() : out.size();
  std::size_t i = 0;
  for (; i + 8 <= n; i += 8) {
    std::uint64_t w = load(in.subspan(i).first<8>());
    store(out.subspan(i).first<8>(), mix(w));
  }
  for (; i < n; ++i) out[i] = std::uint8_t(in[i] ^ 0x5a);
}

}  // namespace c615
