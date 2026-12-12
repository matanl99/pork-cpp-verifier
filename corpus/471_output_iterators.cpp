// STN-134, STN-170: insert iterators in the built-in std trust, an
// insert iterator maker as an accessor next to the outermost call,
// std::ostream_iterator to a standard stream, the standard streams as
// arguments to a std::ostream& parameter of the program's own, and
// std::chrono::duration as an inserted value.
// std-trust: builtin

#include <algorithm>
#include <chrono>
#include <iostream>
#include <iterator>
#include <set>
#include <string>
#include <vector>

// rules: STN-134
// expect: stone: assuming
std::vector<int> evens(const std::vector<int>& values) {
  std::vector<int> out;
  std::copy_if(values.begin(), values.end(), std::back_inserter(out), [](int v) { return v % 2 == 0; });
  return out;
}

// rules: STN-134, STN-21
// expect: stone: assuming
std::set<int> distinct(const std::vector<int>& values) {
  std::set<int> out;
  std::copy(values.begin(), values.end(), std::inserter(out, out.begin()));
  return out;
}

// rules: STN-170
// expect: stone: assuming output std::cout
void list_all(const std::vector<int>& values) {
  std::copy(values.begin(), values.end(), std::ostream_iterator<int>(std::cout, ", "));
}

// rules: STN-170
// expect: stone: assuming output std::cerr
void words(const std::vector<std::string>& ws) {
  std::copy(ws.begin(), ws.end(), std::ostream_iterator<std::string>(std::cerr));
}

// rules: STN-170
// expect: stone: assuming output std::ostream&
void show_pair(std::ostream& out, int a, int b) { out << a << ' ' << b << '\n'; }

// rules: STN-170
// expect: stone: assuming output std::cerr, output std::cout
void show_both(int a, int b) {
  show_pair(std::cout, a, b);
  show_pair(std::cerr, b, a);
}

// rules: STN-170
// expect: stone: assuming output std::cout
void elapsed(std::chrono::milliseconds ms) { std::cout << ms << '\n'; }

struct Point {
  int x = 0;
};

// rules: STN-170
// expect: stone: assuming output std::ostream&
std::ostream& operator<<(std::ostream& out, const Point& p) { return out << p.x; }

// A value that << would write with code of the program's own.
// rules: STN-170
// expect: not-stone: std::ostream_iterator of
void points(const std::vector<int>& xs, const std::vector<Point>& ps) {
  std::copy(ps.begin(), ps.end(), std::ostream_iterator<Point>(std::cout));
  (void)xs;
}

// A separator that is not a literal.
// rules: STN-170
// expect: not-stone: separator that is not a string literal
void with_separator(const std::vector<int>& values, const char* sep) {
  std::copy(values.begin(), values.end(), std::ostream_iterator<int>(std::cout, sep));
}

// A stream parameter of the caller: not a standard stream.
// rules: STN-170
// expect: not-stone: to a stream other than std::cout
void to_stream(std::ostream& out, const std::vector<int>& values) {
  std::copy(values.begin(), values.end(), std::ostream_iterator<int>(out, " "));
}
