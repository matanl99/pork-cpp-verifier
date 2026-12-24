// std-trust: builtin
//
// The forms in docs/quick_start.md, "Appendix: forms that work", with their
// verdicts. When a rule changes one of these, change the page too.

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <expected>
#include <charconv>
#include <fstream>
#include <iostream>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// --- Parameters and results -------------------------------------------------

// rules: STN-1
// expect: stone
int square(int x) { return x * x; }

// rules: STN-35
// expect: stone: assuming
std::size_t count_long(const std::vector<std::string>& words) {
  std::size_t n = 0;
  for (const std::string& w : words)
    if (w.size() > 3) ++n;
  return n;
}

// rules: STN-62
// expect: stone: assuming
void append_twice(std::vector<int>& out, int x) {
  out.push_back(x);
  out.push_back(x);
}

// rules: STN-41
// expect: stone: assuming
int sum(std::span<const int> xs) {
  int s = 0;
  for (int x : xs) s += x;
  return s;
}

// rules: STN-39
// expect: stone: assuming
std::size_t vowels(std::string_view s) {
  std::size_t n = 0;
  for (char c : s)
    if (c == 'a' || c == 'e') ++n;
  return n;
}

struct Stats {
  int min;
  int max;
};

// rules: STN-2
// expect: stone: assuming
Stats stats(std::span<const int> xs) {
  Stats s{0, 0};
  for (int x : xs) {
    s.min = std::min(s.min, x);
    s.max = std::max(s.max, x);
  }
  return s;
}

// rules: STN-35
// expect: stone: assuming
std::optional<std::size_t> find_index(std::span<const int> xs, int key) {
  for (std::size_t i = 0; i < xs.size(); ++i)
    if (xs[i] == key) return i;
  return std::nullopt;
}

// rules: STN-84
// expect: stone: assuming
std::expected<int, std::string> parse_int(std::string_view s) {
  int v = 0;
  auto [ptr, ec] = std::from_chars(s.data(), s.data() + s.size(), v);
  if (ec != std::errc{} || ptr != s.data() + s.size()) return std::unexpected(std::string("not a number"));
  return v;
}

struct Item {
  std::string name;
  int price = 0;
};

// rules: STN-62
// expect: stone: assuming
void add_item(std::vector<Item>& items, std::string name, int price) { items.push_back(Item{std::move(name), price}); }

// rules: STN-10
// expect: stone: assuming
const std::string& first_word(const std::vector<std::string>& v) { return v[0]; }

// rules: STN-62
// expect: not-stone: loans: returns a loan of 's[*]', which does not outlive the function
std::string_view name_view() {
  std::string s = "x";
  return s;
}

// rules: STN-62
// expect: stone: assuming
std::string name_copy() {
  std::string s = "x";
  return s;
}

// --- References, copies and indices -----------------------------------------

// rules: STN-62
// expect: not-stone: loans: changes 'v' while 'first' borrows 'v[*]' and is used later
int keep_reference(std::vector<int>& v) {
  const int& first = v[0];
  v.push_back(1);
  return first;
}

// rules: STN-62
// expect: stone: assuming
int keep_copy(std::vector<int>& v) {
  int first = v[0];
  v.push_back(1);
  return first;
}

// rules: STN-62
// expect: stone: assuming
int keep_index(std::vector<int>& v) {
  std::size_t i = 0;
  v.push_back(1);
  return v[i];
}

// rules: STN-62
// expect: stone: assuming
std::size_t copy_before_change(std::vector<std::string>& v) {
  std::string s = v[0];
  v.push_back(s);
  return s.size();
}

// rules: STN-62
// expect: stone: assuming
const Item* find_price(const std::vector<Item>& items, int price) {
  for (const Item& i : items)
    if (i.price == price) return &i;
  return nullptr;
}

// rules: STN-62
// expect: not-stone: loans: changes 'items' while 'p' borrows 'items[*]' and is used later
int pointer_then_change(std::vector<Item>& items) {
  const Item* p = find_price(items, 3);
  items.push_back(Item{"y", 2});
  return p != nullptr ? p->price : 0;
}

// rules: STN-62
// expect: not-stone: loans: changes 's' while 'v' borrows 's[*]' and is used later
std::size_t view_then_change(std::string& s) {
  std::string_view v = s;
  s += "more text that may reallocate";
  return v.size();
}

// rules: STN-62
// expect: stone: assuming
void element_by_value(std::vector<int>& v) { append_twice(v, v[0]); }

// rules: STN-62
// expect: stone: assuming
void reset_then_read(std::vector<int>& v, const int& x) {
  v.clear();
  v.push_back(x);
}

// rules: STN-62
// expect: not-stone: loans: operands 'v' and 'v[*]' of the call to 'reset_then_read' may be the same object and one is changed
void element_by_reference(std::vector<int>& v) { reset_then_read(v, v[0]); }

// --- Loops ------------------------------------------------------------------

// rules: STN-35
// expect: stone: assuming
void double_all(std::vector<int>& v) {
  for (int& x : v) x *= 2;
}

// rules: STN-35
// expect: stone: assuming
int sum_backwards(const std::vector<int>& v) {
  int s = 0;
  for (std::size_t i = v.size(); i-- > 0;) s += v[i];
  return s;
}

// rules: STN-62
// expect: stone: assuming
void erase_negative(std::vector<int>& v) {
  for (auto it = v.begin(); it != v.end();)
    if (*it < 0) it = v.erase(it);
    else ++it;
}

// rules: STN-62
// expect: stone: assuming
void erase_negative_std(std::vector<int>& v) {
  std::erase_if(v, [](int x) { return x < 0; });
}

// rules: STN-62
// expect: not-stone: loans: changes 'v' while the range-for iterator borrows 'v[*]' and is used later
void grow_in_range_for(std::vector<int>& v) {
  for (int x : v)
    if (x < 0) v.push_back(-x);
}

// rules: STN-62
// expect: stone: assuming
void grow_by_index(std::vector<int>& v) {
  std::size_t n = v.size();
  for (std::size_t i = 0; i < n; ++i)
    if (v[i] < 0) v.push_back(-v[i]);
}

// rules: STN-35
// expect: stone: assuming
void print_map(const std::map<std::string, int>& m) {
  for (const auto& [key, value] : m) std::cout << key << ' ' << value << '\n';
}

// rules: STN-35
// expect: stone: assuming
void bump_range_for(std::map<std::string, int>& m) {
  for (auto& [key, value] : m) value += 1;
}

// rules: STN-62
// expect: stone: assuming
void bump_iterator(std::map<std::string, int>& m) {
  for (auto it = m.begin(); it != m.end(); ++it) it->second += 1;
}

// rules: STN-62
// expect: stone: assuming
int lookup(const std::map<std::string, int>& m, const std::string& k) {
  auto it = m.find(k);
  return it == m.end() ? 0 : it->second;
}

// rules: STN-177
// expect: stone: assuming
void sort_by_price(std::vector<Item>& items) {
  std::sort(items.begin(), items.end(), [](const Item& a, const Item& b) { return a.price < b.price; });
}

// rules: STN-177
// expect: not-stone: which is not a strict weak ordering
void sort_by_price_le(std::vector<Item>& items) {
  std::sort(items.begin(), items.end(), [](const Item& a, const Item& b) { return a.price <= b.price; });
}

// --- Ownership and pointers -------------------------------------------------

struct Node {
  int value = 0;
  std::unique_ptr<Node> next;
};

// rules: STN-186
// expect: stone: assuming
std::unique_ptr<Node> make_node(int v) {
  auto n = std::make_unique<Node>();
  n->value = v;
  return n;
}

// rules: STN-89
// expect: stone: assuming
std::unique_ptr<Node> make_node_braced(int v) { return std::make_unique<Node>(Node{v, nullptr}); }

// rules: STN-89
// expect: not-stone: loans: dereferences 'p', which may be empty
int use_after_move(std::unique_ptr<int> p) {
  std::unique_ptr<int> q = std::move(p);
  return *p;
}

// rules: STN-112
// expect: stone
int value_or_zero(const int* p) { return p != nullptr ? *p : 0; }

// --- Classes ----------------------------------------------------------------

class Counter {
 public:
  // rules: STN-7
  // expect: stone
  void add(int x) {
    total_ += x;
    ++count_;
  }
  // rules: STN-7
  // expect: stone
  int total() const { return total_; }

 private:
  int total_ = 0;
  int count_ = 0;
};

// rules: STN-7
// expect: stone: assuming
int total_of(const std::vector<int>& v) {
  Counter c;
  for (int x : v) c.add(x);
  return c.total();
}

// --- Recursion --------------------------------------------------------------

bool is_even(unsigned n);

// rules: STN-7
// expect: stone
bool is_odd(unsigned n) { return n == 0 ? false : is_even(n - 1); }

// rules: STN-7
// expect: stone
bool is_even(unsigned n) { return n == 0 ? true : is_odd(n - 1); }

struct Tree {
  int value = 0;
  std::vector<Tree> kids;
};

// rules: STN-63
// expect: stone: assuming
int tree_sum(const Tree& t) {
  int s = t.value;
  for (const Tree& k : t.kids) s += tree_sum(k);
  return s;
}

// --- Copying data -----------------------------------------------------------

// rules: STN-62
// expect: stone: assuming
void assign_from(std::vector<int>& dst, std::span<const int> src) { dst.assign(src.begin(), src.end()); }

// rules: STN-62
// expect: stone: assuming
void copy_span(std::span<const int> src, std::span<int> dst) { std::copy(src.begin(), src.end(), dst.begin()); }

// rules: STN-62
// expect: not-stone: loans: iterator arguments 1 and 3 of 'std::copy' may point into the same object
void copy_overlapping(std::vector<int>& v) { std::copy(v.begin(), v.end(), v.begin() + 1); }

// rules: STN-157
// expect: stone: assuming
void copy_to_front(std::vector<int>& v) { std::copy(v.begin() + 1, v.end(), v.begin()); }

// rules: STN-62
// expect: stone: assuming
void zero_bytes(std::span<std::uint8_t> xs) { std::fill(xs.begin(), xs.end(), std::uint8_t{0}); }

struct Hdr {
  std::uint16_t kind;
  std::uint16_t len;
};

// rules: STN-17
// expect: stone: assuming std::memset
void clear_header(Hdr& h) { std::memset(&h, 0, sizeof h); }

// rules: STN-17, STN-39
// expect: stone: assuming
std::uint32_t float_bits(float f) {
  std::uint32_t u;
  std::memcpy(&u, &f, sizeof u);  // assigns all of u (STN-17)
  return u;
}

// rules: STN-255
// expect: stone: assuming std::memcpy, type std::span
void copy_bytes(std::span<const std::uint8_t> src, std::span<std::uint8_t> dst) {
  std::memcpy(dst.data(), src.data(), src.size());
}

// rules: STN-17
// expect: not-stone: memcpy other than between whole objects
void copy_pointer(std::span<std::uint8_t> dst, int* p) {
  std::memcpy(dst.data(), &p, sizeof p);
}

// rules: STN-255
// expect: stone: assuming std::memset, type std::span
void zero_with_memset(std::span<std::uint8_t> xs) { std::memset(xs.data(), 0, xs.size()); }

// rules: STN-17, STN-39
// expect: stone: assuming
Hdr header_from(const std::uint8_t (&raw)[4]) {
  // expect-warning: the initialisation of 'h' has no effect
  Hdr h{};
  std::memcpy(&h, raw, sizeof h);
  return h;
}

// --- main -------------------------------------------------------------------

// rules: STN-187
// expect: stone: assuming input argv
int main(int argc, char** argv) {
  std::vector<std::string> args(argv, argv + argc);
  if (args.size() < 2) {
    std::cerr << "usage: tool FILE\n";
    return 2;
  }
  std::ifstream in(args[1]);
  if (!in) {
    std::cerr << "cannot open " << args[1] << "\n";
    return 1;
  }
  std::vector<int> v;
  std::string line;
  while (std::getline(in, line)) {
    std::expected<int, std::string> n = parse_int(line);
    if (n) v.push_back(*n);
  }
  std::cout << sum(v) << "\n";
  return 0;
}
