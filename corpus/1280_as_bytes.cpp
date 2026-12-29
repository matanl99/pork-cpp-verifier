// std-trust: builtin
#include <span>
#include <vector>

// rules: STN-41
// expect: stone: assuming
std::byte first(std::span<const char16_t, 2> data) {
  auto bytes = std::as_bytes(data);
  return bytes[0];
}

// rules: STN-41
// expect: stone: assuming
int zeros(std::span<const char32_t> data) {
  int n = 0;
  for (auto b : std::as_bytes(data))
    if (b == std::byte{}) ++n;
  return n;
}

// rules: STN-41
// expect: stone: assuming
bool empty() {
  std::span<const char, 0> data{};
  return std::as_bytes(data).empty();
}

// rules: STN-41
// expect: stone: assuming
auto from_caller(std::span<int> data) { return std::as_bytes(data); }

// rules: STN-41
// expect: not-stone: returns a loan
auto escape() {
  int local[2]{4, 8};
  return std::as_bytes(std::span{local});
}

// rules: STN-41
// expect: not-stone: changes
std::byte invalidated(std::vector<int>& v) {
  auto bytes = std::as_bytes(std::span{v});
  v.clear();
  return bytes[0];
}

// rules: STN-41
// expect: not-stone: as_writable_bytes
auto writable(std::span<int> data) { return std::as_writable_bytes(data); }

// rules: STN-41
// expect: not-stone: to_integer
int convert(std::span<const int, 1> data) {
  return std::to_integer<int>(std::as_bytes(data)[0]);
}
