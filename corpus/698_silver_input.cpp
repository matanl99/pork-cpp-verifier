// pork-args: --silver
// std-trust: builtin
// SLV-152: reading from std::cin and a std::istream& parameter. The
// characters are not modelled: a read that succeeds gives any valid value,
// one that fails gives such a value or leaves the target as it was.
#include <climits>
#include <iostream>
#include <string>
#include <vector>

// rules: SLV-152
// expect: silver: assuming input std::cin
int read_amount() {
  int p = 0;
  if (std::cin >> p) return p;
  return 0;
}

// rules: SLV-152
// expect: stone: not silver: arithmetic overflow on signed + in p + 1
// expect[esbmc]: stone: not silver: arithmetic overflow on signed +
int next_amount() {
  int p = 0;  // any int may be read, also INT_MAX
  if (std::cin >> p) return p + 1;
  return 0;
}

// rules: SLV-152
// expect: silver: assuming input std::cin
int next_amount_guarded() {
  int p = 0;
  if (std::cin >> p && p < INT_MAX) return p + 1;
  return 0;
}

// rules: SLV-152
// expect: silver: assuming input std::istream&
int sum_of_two(std::istream& in) {
  long a = 0;
  long b = 0;
  if (in >> a >> b) return static_cast<int>(a % 1000 + b % 1000);
  return 0;
}

// std::cin passed on to a std::istream& parameter.
// rules: SLV-152
// expect: silver: assuming input std::cin, input std::istream&
int sum_from_console() { return sum_of_two(std::cin); }

// rules: SLV-152
// expect: silver: assuming input std::istream&, std::vector size <= PTRDIFF_MAX / element size
int lookup(std::istream& in, const std::vector<int>& table) {
  std::size_t i = 0;
  if (!(in >> i)) return -1;
  if (i < table.size()) return table[i];
  return -1;
}

// rules: SLV-152
// expect: stone: not silver: precondition of 'std::vector::operator[]': index < size() at 698_silver_input.cpp:63
int lookup_unchecked(std::istream& in, const std::vector<int>& table) {
  std::size_t i = 0;
  if (in >> i) return table[i];
  return -1;
}

// The place of a target is evaluated after the read before it.
// rules: SLV-152
// expect: stone: not silver: precondition of 'std::vector::operator[]': index < size() at 698_silver_input.cpp:72
int store_at(std::istream& in, std::vector<int>& slots) {
  std::size_t i = 0;
  if (in >> i >> slots[i]) return 1;
  return 0;
}

// A failed read may leave the string empty.
// rules: SLV-152
// expect: stone: not silver: precondition of 'std::string::operator[]': index <= size() at 698_silver_input.cpp:81
char third_on_failure() {
  std::string s = "abc";
  if (!(std::cin >> s)) return s[2];
  return 'x';
}

// rules: SLV-152
// expect: silver: assuming input std::istream&
std::size_t line_length(std::istream& in) {
  std::string s;
  std::getline(in, s);
  return s.size();
}

// rules: SLV-152
// expect: silver: assuming input std::istream&
int half_unless_failed(std::istream& in) {
  int x = 0;
  in >> x;
  if (in.fail()) return 0;
  return x / 2;
}

// rules: SLV-152
// expect: silver: assuming input std::istream&
int low_byte(std::istream& in) {
  unsigned u = 0;
  in >> std::hex >> u;
  return static_cast<int>(u & 0xffU);
}

// A finite value, which doubling may still overflow.
// rules: SLV-152
// expect: stone: not silver: arithmetic overflow on floating-point multiplication
double doubled(std::istream& in) {
  double d = 0;
  if (in >> d) return d * 2;
  return 0;
}
