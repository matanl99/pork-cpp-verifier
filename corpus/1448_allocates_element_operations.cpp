// pork-args: --allocation
// std-trust: builtin
// STN-271 `elements`: a library operation that copies, compares or calls
// values of the types it is instantiated with allocates exactly when one of
// those operations does. Each is followed.
#include <algorithm>
#include <array>
#include <optional>
#include <span>
#include <string>
#include <vector>

struct Point {
  int x;
  int y;
};

struct Label {
  std::string text;
};

// A comparison that builds a string.
struct Keyed {
  int key;
};
// rules: STN-270
// expect: stone: assuming
// expect-allocates: std::basic_string::basic_string at
bool operator<(const Keyed& a, const Keyed& b) {
  std::string scratch(4, 'k');
  return a.key < b.key && !scratch.empty();
}

// --- std::optional --------------------------------------------------------

// rules: STN-270, STN-271
// expect: stone: assuming
// expect-allocates: nothing
std::optional<int> wrap(int x) {
  return x;
}

// rules: STN-270, STN-271
// expect: stone: assuming
// expect-allocates: nothing
int unwrap(const std::optional<int>& o) {
  return o.value_or(0);
}

// rules: STN-270, STN-271
// expect: stone: assuming
// expect-allocates: nothing
std::optional<Point> wrap_point(Point p) {
  return p;
}

// Copying a Label copies its string: Label's implicit copy constructor is
// followed.
// rules: STN-270, STN-271
// expect: stone: assuming
// expect-allocates: std::basic_string::basic_string(const std::basic_string<char> &) at
std::optional<Label> wrap_label(const Label& l) {
  return l;
}

// --- Algorithms -----------------------------------------------------------

// rules: STN-270, STN-271
// expect: stone: assuming
// expect-allocates: nothing
int least(const std::array<int, 4>& a) {
  return *std::min_element(a.begin(), a.end());
}

// rules: STN-270, STN-271
// expect: stone: assuming
// expect-allocates: nothing
long count_threes(const std::vector<int>& v) {
  return std::count(v.begin(), v.end(), 3);
}

// rules: STN-270, STN-271
// expect: stone: assuming
// expect-allocates: nothing
bool any_negative(std::span<const int> s) {
  return std::any_of(s.begin(), s.end(), [](int x) { return x < 0; });
}

// rules: STN-270, STN-271
// expect: stone: assuming
// expect-allocates: nothing
void sort_by_x(std::vector<Point>& v) {
  std::sort(v.begin(), v.end(), [](const Point& a, const Point& b) { return a.x < b.x; });
}

// The comparator the lambda is given allocates: followed.
// rules: STN-270, STN-271
// expect: stone: assuming
// expect-allocates: std::basic_string::basic_string at
void sort_by_name(std::vector<Point>& v) {
  std::sort(v.begin(), v.end(), [](const Point& a, const Point& b) {
    std::string ka(2, 'a');
    return a.x < b.x && !ka.empty();
  });
}

// The element type's operator< allocates (found in its namespace).
// rules: STN-270, STN-271
// expect: stone: assuming
// expect-allocates: std::basic_string::basic_string at
void sort_keyed(std::array<Keyed, 3>& a) {
  std::sort(a.begin(), a.end());
}

// rules: STN-270, STN-271
// expect: stone: assuming
// expect-allocates: nothing
int smaller(int a, int b) {
  return std::min(a, b);
}

// Comparing two strings is an operation on a std class that is not listed:
// it allocates (a cautious answer).
// rules: STN-270, STN-271
// expect: stone: assuming
// expect-allocates: std::basic_string (operations on its values) at
bool has_name(const std::vector<std::string>& v, const std::string& n) {
  return std::find(v.begin(), v.end(), n) != v.end();
}
