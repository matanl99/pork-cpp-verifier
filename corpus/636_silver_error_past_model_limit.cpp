// pork-args: --silver
// A run-time error past a finding of the model (SLV-104, SLV-145): the
// vector may grow beyond the model at the first line, and the subspan after
// the fill of eight elements may be out of range. The search pass runs four
// rounds of each loop: its executions stop at the fill, it finds only the
// growth, and that is no answer. The proof finds both, and the error comes
// first in the reason.
// std-trust: builtin
#include <array>
#include <cstddef>
#include <span>
#include <vector>

// rules: SLV-104, SLV-145
// expect: stone: not silver: precondition of 'std::span::subspan': offset <= size() at 636_silver_error_past_model_limit.cpp:20 (+1 more)
std::size_t prepare(std::array<unsigned char, 8>& head, std::vector<unsigned char>& out,
                    std::span<const unsigned char> rest, std::size_t n, std::size_t at) {
  out.assign(n, 0);
  head.fill(0);
  std::span<const unsigned char> tail = rest.subspan(at);
  return tail.size();
}

// The same with the offset checked: the growth alone is the reason.
// rules: SLV-145
// expect: stone: not silver: std::vector may grow beyond
std::size_t prepare_checked(std::array<unsigned char, 8>& head, std::vector<unsigned char>& out,
                            std::span<const unsigned char> rest, std::size_t n, std::size_t at) {
  out.assign(n, 0);
  head.fill(0);
  if (at > rest.size()) return 0;
  std::span<const unsigned char> tail = rest.subspan(at);
  return tail.size();
}
