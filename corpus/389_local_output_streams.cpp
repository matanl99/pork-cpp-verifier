// STN-170: en lokal std::ofstream eller std::ostringstream är en utström som
// std::cout: vänster operand i en kedja av <<, argument till en
// std::ostream&-parameter, och några frågor (is_open, good, !s, str()).
// Allt annat underkänns. Inläsning stöds inte.

// std-trust: builtin

#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <utility>

#include <pork/annotations.hpp>

// rules: STN-170
// expect: stone: assuming output std::ostream&
void put(std::ostream& out, const int n) { out << n << ';'; }

// rules: STN-170
// expect: stone: assuming output std::ofstream
void to_file(const std::string& path, const int n) {
  std::ofstream f(path);
  f << "n = " << n << '\n';
}

// rules: STN-170
// expect: stone: assuming output std::ofstream
bool to_file_checked(const int n) {
  std::ofstream f("/dev/null", std::ios::app);
  if (!f) {
    return false;
  }
  f << n << '\n';
  f.flush();
  bool ok = f.good();
  f.close();
  return ok && !f.is_open();
}

// rules: STN-170
// expect: stone: assuming type std::allocator, type std::basic_ostringstream, type std::basic_string, type std::char_traits
std::string to_string(const int n) {
  std::ostringstream s;
  s << "n=" << n;
  return s.str();
}

// rules: STN-170
// expect: stone: assuming output std::ostream&, type std::allocator, type std::basic_ostringstream, type std::basic_string, type std::char_traits
std::string via_parameter(const int a, const int b) {
  std::ostringstream s;
  put(s, a);
  s << b;
  put(s, a + b);
  return s.str();
}

// Bronze: utdata in i strömmen och anrop som tar den som std::ostream& gör
// att texten beror på det som skrevs in.
// rules: STN-170, BRZ-6
// expect: bronze: assuming output std::ostream&, type std::allocator, type std::basic_ostringstream, type std::basic_string, type std::char_traits
std::string depends_on_both(const int a, const int b) {
  PORK_DEPENDS_RESULT(a, b);
  std::ostringstream s;
  s << a;
  put(s, b);
  return s.str();
}

// rules: STN-170, BRZ-6
// expect-violation
// expect: stone: not bronze: the result depends on b, which PORK_DEPENDS does not allow
std::string depends_through_parameter(const int a, const int b) {
  PORK_DEPENDS_RESULT(a);
  std::ostringstream s;
  s << a;
  put(s, b);
  return s.str();
}

// rules: STN-170
// expect: not-stone: local variable 't' of type std::ostringstream is moved from another stream (STN-170: a stream is never moved or copied)
void moved() {
  std::ostringstream s;
  std::ostringstream t = std::move(s);
  t << 1;
}

// rules: STN-170
// expect: not-stone: local variable 'r' has type std::ostringstream & (std::basic_ostringstream<char> is not supported
void through_reference() {
  std::ostringstream s;
  std::ostringstream& r = s;
  r << 1;
}

// rules: STN-170
// expect: not-stone: lambda captures 's' of type std::ostringstream
void captured() {
  std::ostringstream s;
  auto f = [&s] { s << 1; };
  f();
}

// rules: STN-170
// expect: not-stone: calls 'view' on output stream 's' (STN-170: only <<, put, close, flush, is_open, the state queries and str)
std::size_t viewed() {
  std::ostringstream s;
  s << 12;
  return s.view().size();
}

// rules: STN-170
// expect: not-stone: calls 'str' on output stream 's' (STN-170: only <<, put, close, flush, is_open, the state queries and str)
void replaced() {
  std::ostringstream s;
  s.str("abc");
}

// rules: STN-170
// expect: not-stone: side effect inside expression: 'close' changes output stream 'f'
int closed_inside(int n) {
  std::ofstream f("/dev/null");
  n = (f.close(), n);
  return n;
}

// rules: STN-170
// expect: not-stone: local variable 'f' of type std::ofstream is opened with a path of type const char * (STN-170: a std::string, a std::filesystem::path or a literal)
void pointer_path(const char* path) {
  std::ofstream f(path);
  f << 1;
}

// rules: STN-170
// expect: not-stone: local variable 'f' of type std::ofstream is opened with a mode that is not a constant (STN-170)
void variable_mode(const std::ios::openmode mode) {
  std::ofstream f("/dev/null", mode);
  f << 1;
}

// rules: STN-170
// expect: not-stone: parameter 'f' has type std::ofstream & (std::basic_ofstream<char> is not supported
void by_file(std::ofstream& f) { f << 1; }

// rules: STN-170
// expect: not-stone: uses output stream 'f' other than as the left operand of <<
void to_file_reference() {
  std::ofstream f("/dev/null");
  by_file(f);
}

// rules: STN-170, STN-171
// expect: not-stone: inserts the buffer of a stream that is not a local input stream (STN-171
void buffer() {
  std::ostringstream s;
  std::ostringstream t;
  t << s.rdbuf();
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"to_file", [] { to_file("/dev/null", 3); return 0; }},
    {"to_file_checked", [] { return to_file_checked(4) ? 0 : 1; }},
    {"to_string", [] { return to_string(12) == "n=12" ? 0 : 1; }},
    {"via_parameter", [] { return via_parameter(1, 2) == "1;23;" ? 0 : 1; }})
#endif
