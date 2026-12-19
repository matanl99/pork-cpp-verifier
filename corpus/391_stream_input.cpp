// STN-171: inläsning med `>>` och std::getline ur std::cin, en
// std::istream&-parameter eller en lokal std::ifstream eller
// std::istringstream, som hel sats eller som hela villkoret i if, while och
// for. Målen är skalärer (inte pekare eller uppräkningar) och std::string,
// skrivna som genom T&: de ska ha ett värde innan, eftersom en misslyckad
// läsning kan lämna dem som de var.

// std-trust: builtin

#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#include <pork/annotations.hpp>

// rules: STN-170
// expect: stone: assuming output std::ostream&
void print_to(std::ostream& out, const int n) { out << n; }

// rules: STN-171
// expect: stone: assuming input std::cin
int from_cin() {
  int n = 0;
  std::cin >> n;
  return n;
}

// rules: STN-171
// expect: stone: assuming input std::istream&
int sum_all(std::istream& in) {
  int sum = 0;
  int x = 0;
  while (in >> x) {
    sum = (sum + x) % 1000;
  }
  return sum;
}

// rules: STN-171
// expect: stone: assuming input std::istream&
int difference(std::istream& in) {
  int a = 0;
  unsigned b = 0;
  if (!(in >> std::ws >> a >> b)) {
    return -1;
  }
  return a - static_cast<int>(b % 100);
}

// rules: STN-171
// expect: stone: assuming std::basic_string::basic_string, type std::allocator, type std::basic_istringstream, type std::basic_string, type std::char_traits
int count_lines(const std::string& text) {
  std::istringstream s(text);
  std::string line;
  int k = 0;
  while (std::getline(s, line)) {
    k += 1;
  }
  return k;
}

// rules: STN-171
// expect: stone: assuming std::basic_string::basic_string, std::basic_string::size, type std::allocator, type std::basic_istringstream, type std::basic_string, type std::char_traits
std::size_t first_field(const std::string& text) {
  std::istringstream s(text);
  std::string field;
  std::getline(s, field, ',');
  return field.size();
}

// rules: STN-171
// expect: stone: assuming input std::ifstream
int from_file(const std::string& path) {
  std::ifstream f(path);
  if (!f.is_open()) {
    return -1;
  }
  int n = 0;
  f >> n;
  f.close();
  return n;
}

// Inläsning i ett element: en vanlig skrivning genom T& (indexet är Silvers).
// rules: STN-171
// expect: stone: assuming input std::istream&, std::vector::operator[], type std::allocator, type std::vector
void into_element(std::istream& in, std::vector<int>& v) {
  in >> v[0];
}

// Bronze: det inlästa beror på strömmen.
// rules: STN-171, BRZ-6
// expect: bronze: assuming type std::allocator, type std::basic_istringstream, type std::basic_string, type std::char_traits
int parsed(const std::string& text) {
  PORK_DEPENDS_RESULT(text);
  std::istringstream s(text);
  int n = 0;
  s >> n;
  return n;
}

// rules: STN-171, BRZ-6
// expect-violation
// expect: stone: not bronze: the result depends on text, which PORK_DEPENDS does not allow
int sum_parsed(const std::string& text, const int k) {
  PORK_DEPENDS_RESULT(k);
  std::istringstream s(text);
  int n = 0;
  s >> n;
  return n + k;
}

// En fils innehåll är ingen av funktionens platser.
// rules: STN-171, BRZ-6
// expect-violation
// expect: stone: not bronze: flow not computed: input from a file (its content is not a place of the function)
int file_depends(const std::string& path) {
  PORK_DEPENDS_RESULT(path);
  std::ifstream f(path);
  int n = 0;
  f >> n;
  return n;
}

// rules: STN-171
// expect: not-stone: local variable 'n' is read into before it is assigned, and used where the read may have failed (STN-171: a failed read leaves it as it was)
int uninitialized(std::istream& in) {
  int n;
  in >> n;
  return n;
}

// rules: STN-171
// expect: not-stone: reads a value of type char[8] from std::istream& (STN-171: only scalars other than pointers and enumerations, and std::string)
void into_array(std::istream& in) {
  char buf[8] = {};
  in >> buf;
}

// rules: STN-171
// expect: not-stone: reads from std::istream& inside an expression (STN-171: only as a statement or the whole condition)
int in_expression(std::istream& in) {
  int x = 0;
  return (in >> x) ? x : -1;
}

// rules: STN-171
// expect: not-stone: calls 'get' on input stream std::istream& (STN-171: only >>, std::getline and the state queries)
int single_char(std::istream& in) {
  return in.get();
}

// rules: STN-171
// expect: not-stone: calls 'str' on input stream 's' (STN-171: only >>, std::getline, close, is_open and the state queries)
std::string rest(const std::string& text) {
  std::istringstream s(text);
  return s.str();
}

// rules: STN-171
// expect: not-stone: local variable 'f' of type std::ifstream is opened with a path of type const char * (STN-171: a std::string, a std::filesystem::path or a literal)
int pointer_path(const char* path) {
  std::ifstream f(path);
  int n = 0;
  f >> n;
  return n;
}

// rules: STN-171
// expect: not-stone: parameter 'in' has type std::wistream & (std::basic_istream<wchar_t> is not supported here
int wide(std::wistream& in) {
  int n = 0;
  in >> n;
  return n;
}

// --- 2b: `out << in.rdbuf();` kopierar resten av en lokal inström.

// rules: STN-171
// expect: stone: assuming input std::ifstream, type std::allocator, type std::basic_ostringstream, type std::basic_string, type std::char_traits
std::string whole_file(const std::string& path) {
  std::ifstream file(path);
  std::ostringstream buffer;
  buffer << file.rdbuf();
  return buffer.str();
}

// rules: STN-171
// expect: stone: assuming output std::ostream&, type std::allocator, type std::basic_istringstream, type std::basic_string, type std::char_traits
void copy_rest(std::ostream& out, const std::string& text) {
  std::istringstream s(text);
  int first = 0;
  s >> first;
  out << s.rdbuf();
}

// rules: STN-171
// expect: not-stone: inserts in.rdbuf() together with other values (STN-171: only as the only insertion)
void with_prefix(const std::string& text) {
  std::istringstream s(text);
  std::cout << "> " << s.rdbuf();
}

// Parameterns buffert kan vara anroparens egen, eller samma som utströmmens.
// rules: STN-171
// expect: not-stone: inserts the buffer of a stream that is not a local input stream (STN-171
void from_parameter(std::istream& in, std::ostream& out) {
  out << in.rdbuf();
}

// rules: STN-171
// expect: not-stone: local variable 'b' has type __stringbuf_type *
void kept_buffer(const std::string& text) {
  std::istringstream s(text);
  auto* b = s.rdbuf();
  (void)b;
}

// --- Del 3: en lokal std::stringstream är både ut- och inström. En
// strängbuffert tål att läsning och skrivning blandas.

// rules: STN-171
// expect: stone: assuming type std::basic_stringstream
int round_trip(const int n) {
  std::stringstream s;
  s << n << ' ' << n + 1;
  int a = 0;
  int b = 0;
  s >> a >> b;
  return a + b;
}

// rules: STN-171, BRZ-6
// expect: bronze: assuming output std::ostream&, std::basic_string::basic_string, std::operator+, type std::allocator, type std::basic_string, type std::basic_stringstream, type std::char_traits
std::string through_parameter(const int a, const int b) {
  PORK_DEPENDS_RESULT(a, b);
  std::stringstream s;
  s << a;
  print_to(s, b);
  std::string word;
  s >> word;
  return word + s.str();
}

// rules: STN-171
// expect: not-stone: inserts the buffer of 's' into itself (STN-171: it would read what it writes)
void into_itself(const int n) {
  std::stringstream s;
  s << n;
  s << s.rdbuf();
}

// rules: STN-171
// expect: stone: assuming output std::cout, type std::basic_stringstream
void copy_between(const int n) {
  std::stringstream a;
  std::stringstream b;
  a << n;
  b << a.rdbuf();
  std::cout << b.rdbuf();
}

// rules: STN-171
// expect: not-stone: calls 'view' on output stream 's'
std::size_t viewed(const int n) {
  std::stringstream s;
  s << n;
  return s.view().size();
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"sum_all", [] { std::istringstream s("1 2 3 x 4"); return sum_all(s) == 6 ? 0 : 1; }},
    {"difference", [] { std::istringstream s("  7 2"); return difference(s) == 5 ? 0 : 1; }},
    {"count_lines", [] { return count_lines("a\nb\nc") == 3 ? 0 : 1; }},
    {"first_field", [] { return first_field("abc,de") == 3 ? 0 : 1; }},
    {"from_file", [] { return from_file("/dev/null") == 0 ? 0 : 1; }},
    {"into_element", [] { std::istringstream s("9"); std::vector<int> v{1}; into_element(s, v); return v[0] == 9 ? 0 : 1; }},
    {"parsed", [] { return parsed("42") == 42 ? 0 : 1; }},
    {"sum_parsed", [] { return sum_parsed("40", 2) == 42 ? 0 : 1; }},
    {"whole_file", [] { return whole_file("/dev/null").empty() ? 0 : 1; }},
    {"copy_rest", [] { std::ostringstream o; copy_rest(o, "1 rest"); return o.str() == " rest" ? 0 : 1; }},
    {"round_trip", [] { return round_trip(4) == 9 ? 0 : 1; }},
    {"through_parameter", [] { return through_parameter(1, 2) == "1212" ? 0 : 1; }},
    {"copy_between", [] { copy_between(5); return 0; }})
#endif
