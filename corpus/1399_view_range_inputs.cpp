// std-trust: builtin
#include <ranges>
#include <vector>

// The output has the element type, but is a separate argument.
// rules: STN-35
// expect: stone: assuming
void add_reversed(const std::vector<int>& src, int& result) {
  for (int k : std::views::reverse(src)) result += k;
}

// rules: STN-35
// expect: stone: assuming
void send_backwards(const std::vector<int>& src, std::vector<int>& dst) {
  for (const int& k : src | std::views::reverse) dst.push_back(k);
}

// rules: STN-35
// expect: stone: assuming
void select_odd(const std::vector<int>& src, std::vector<int>& out) {
  for (int k : src | std::views::filter([](int v) { return v % 2 != 0; })) out.push_back(k);
}

// rules: STN-35
// expect: stone: assuming
void add_prefix(const std::vector<int>& src, int& sum) {
  for (int k : std::views::take(src, 4)) sum += k;
}

// rules: STN-35
// expect: stone: assuming
void suffix(const std::vector<int>& src, std::vector<int>& dst) {
  for (int k : src | std::views::drop(1) | std::views::transform([](int x) { return x * 2; }))
    dst.push_back(k);
}

// An alias is still the same vector, even in a chain of views.
// rules: STN-35
// expect: not-stone: loans: changes 'src' while the range-for iterator borrows 'src[*]'
void append_alias(std::vector<int>& src) {
  const auto& alias = src;
  for (int k : std::views::reverse(alias)) src.push_back(k);
}

// rules: STN-35
// expect: not-stone: loans: changes 'src' while the range-for iterator borrows 'src[*]'
void discard_alias(std::vector<int>& src) {
  const auto& alias = src;
  for (int k : alias | std::views::reverse | std::views::take(4)) src.clear();
}

// rules: STN-35
// expect: not-stone: loans: operands 'v' and 'v' of the call to 'send_backwards' may be the same object
void same_argument(std::vector<int>& v) {
  send_backwards(v, v);
}

// The predicate also borrows its capture.
// rules: STN-35
// expect: not-stone: loans: changes 'out' while the range-for iterator borrows 'out[*]'
void stale_predicate(const std::vector<int>& src, std::vector<int>& out) {
  if (out.empty()) return;
  const int& limit = out.front();
  for (int k : src | std::views::filter([&limit](int n) { return n > limit; })) out.push_back(k);
}

// rules: STN-35
// expect: not-stone: loans: changes 'src' while the range-for iterator borrows 'src[*]'
void mutate_filtered(std::vector<int>& src) {
  const auto& alias = src;
  for (int v : alias | std::views::filter([](int k) { return k > 0; })) src.push_back(v);
}

// rules: STN-35
// expect: not-stone: loans: changes 'src' while the range-for iterator borrows 'src[*]'
void mutate_transformed(std::vector<int>& src) {
  const auto& alias = src;
  for (int v : alias | std::views::drop(1) | std::views::transform([](int k) { return -k; }))
    src.push_back(v);
}
