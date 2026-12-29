// STN-170: the format manipulators that set or clear flags of the stream,
// std::setbase and std::(re)setiosflags, std::quoted of a string, and a
// std::filesystem::path (written as std::quoted(p.string())), a std::bitset and
// a std::complex of a floating-point type.
// std-trust: builtin

#include <bitset>
#include <complex>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>

// rules: STN-170
// expect: stone: assuming output std::cout
void table_row(int x) {
  std::cout << std::left << std::setw(8) << x << std::right << std::showbase << std::hex << x << std::uppercase
            << '\n';
}

// rules: STN-170
// expect: stone: assuming output std::cout
void float_forms(double d) {
  std::cout << std::showpos << std::hexfloat << d << std::defaultfloat << std::noshowpos << std::setbase(16) << 42
            << std::setiosflags(std::ios::showpoint) << d << '\n';
}

// rules: STN-170
// expect: stone: assuming output std::cout
void quote(const std::string& s) {
  std::cout << std::quoted(s) << ' ' << std::quoted("literal") << ' ' << std::quoted(s, '\'', '\\') << '\n';
}

// rules: STN-170, STN-174
// expect: stone: assuming output std::cout
void show_path(const std::filesystem::path& p) { std::cout << p << '\n'; }

// rules: STN-170
// expect: stone: assuming output std::cout
void show_bits(unsigned x) { std::cout << std::bitset<8>(x) << '\n'; }

// rules: STN-170
// expect: stone: assuming output std::cout
void show_complex(const std::complex<double>& z) { std::cout << z << '\n'; }

// A complex of int is unspecified ([complex.numbers.general]).
// rules: STN-170
// expect: not-stone: inserts a value of type const std::complex<int> into std::cout
void show_complex_int(const std::complex<int>& z) { std::cout << z << '\n'; }

// The format-state members set what the manipulators set.
// rules: STN-170
// expect: stone: assuming output std::cout
void three_places(double x) {
  std::cout.precision(3);
  std::cout.setf(std::ios::fixed, std::ios::floatfield);
  std::cout << x << '\n';
  std::cout.unsetf(std::ios::fixed);
}

// rules: STN-170
// expect: stone: assuming output std::ostream&
void padded(std::ostream& out, int n) {
  out.width(5);
  out.fill('.');
  out << n << '\n';
}

// rules: STN-170
// expect: stone: assuming
std::string padded_text(int n) {
  std::ostringstream text;
  text.width(4);
  text.fill('0');
  text << n;
  return text.str();
}

int digits = 4;

// The arguments are read like any other.
// rules: STN-170
// expect: not-stone: uses variable 'digits' with static storage
void global_precision(double x) {
  std::cout.precision(digits);
  std::cout << x << '\n';
}

// The pointer may lack its terminator: every caller has to give a C string,
// as for `std::cout << s`.
// rules: STN-170
// expect: stone: assuming output std::cout; requires C string 's'
void quote_pointer(const char* s) { std::cout << std::quoted(s) << '\n'; }

// Reading through std::quoted is input, not output (STN-171 does not allow it).
// rules: STN-171
// expect: not-stone: from std::cin
void read_quoted(std::string& s) { std::cin >> std::quoted(s); }

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"padded_text", [] { return padded_text(7) == "0007" ? 0 : 1; }});
#endif
