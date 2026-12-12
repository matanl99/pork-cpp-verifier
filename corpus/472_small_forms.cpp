// Four small forms that carry no run-time risk: a user-defined
// literal is a call of its literal operator, a local enumeration or
// namespace alias is only names, an ordinary string literal may bind to
// `const T&` with T an array of char, and a facet of the program's own may
// derive from std::locale::facet (its mutable reference count belongs to
// the library's locale code).
// std-trust: builtin

#include <iterator>
#include <locale>
#include <string>
#include <string_view>

using namespace std::literals;

// rules: STN-4
// expect: stone: assuming std::basic_string::size
std::size_t text_lengths() { return ("abc"s).size() + "de"sv.size(); }

// rules: STN-7
// expect: stone
constexpr double operator""_half(long double x) { return static_cast<double>(x) / 2.0; }

// rules: STN-7
// expect: stone
double half_of_three() { return 3.0_half; }

int g_seen = 0;

// rules: STN-22
// expect: not-stone: uses variable 'g_seen' with static storage
int operator""_seen(unsigned long long x) {
  ++g_seen;
  return static_cast<int>(x);
}

// The literal operator is not stone, so neither is its caller.
// rules: STN-22
// expect: not-stone: calls non-stone 'operator""_seen'
int seen_five() { return 5_seen; }

// rules: STN-1
// expect: stone
int colour_code(int a) {
  enum class Colour { red, green };
  const Colour c = a > 0 ? Colour::red : Colour::green;
  return c == Colour::red ? 1 : 2;
}

namespace outer::inner {
// rules: STN-1
// expect: stone
constexpr int twice(int x) { return 2 * x; }
}  // namespace outer::inner

// rules: STN-1
// expect: stone
int via_alias(int a) {
  namespace oi = outer::inner;
  return oi::twice(a);
}

template <typename T>
// rules: STN-6
// expect: stone: assuming std::size
std::size_t length_of(const T& a) {
  return std::size(a);
}

// rules: STN-6
// expect: stone: assuming std::size
std::size_t literal_length() { return length_of("abc"); }

struct YesNo : std::numpunct<char> {
 protected:
  // rules: STN-7
  // expect: stone: assuming std::allocator::allocator
  std::string do_truename() const override { return "yes"; }
  // rules: STN-7
  // expect: stone: assuming std::allocator::allocator
  std::string do_falsename() const override { return "no"; }
};

// The facet itself is still no value type: an object of it is not passed
// around (only through std::locale, which owns it).
// rules: STN-7
// expect: not-stone: expression of type const std::numpunct<char>
std::string YesNo_probe(const YesNo& f) { return f.truename(); }
