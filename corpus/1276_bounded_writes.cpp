// std-trust: builtin
#include <algorithm>
#include <iterator>
#include <span>
#include <vector>

// rules: STN-191, STN-40
// expect: stone: assuming
void serials() {
  std::vector<unsigned> tags{9, 8, 7, 6};
  std::generate(tags.data(), tags.data() + 2, [id = 41u]() mutable { return ++id; });
}

// rules: STN-191, STN-40
// expect: stone: assuming
void samples() {
  int storage[6]{};
  std::span<int> notes(storage);
  std::generate(notes.data(), notes.data() + 6, [pitch = 60]() mutable { return pitch--; });
}

// rules: STN-191, STN-40
// expect: stone: assuming
void numbered() {
  int cells[7]{};
  // expect-warning: the initialisation of 'stop' has no effect
  const auto stop = std::generate_n(cells, 4, [n = 9]() mutable { return --n; });
}

// rules: STN-191
// expect: stone: assuming
void paint(int (&row)[9]) {
  std::fill_n(row + 5, 4, 17);
}

// rules: STN-191
// expect: stone: assuming
void header(std::vector<int>& packet) {
  if (packet.size() < 4) return;
  std::fill(packet.data(), packet.data() + 4, -1);
}

// rules: STN-191
// expect: stone: assuming
void prefix(std::span<int> part) {
  if (part.size() >= 3) std::generate(part.data(), part.data() + 3, [] { return 13; });
}

// rules: STN-191
// expect: not-stone: pointer arithmetic
void short_view(std::span<int> part) {
  if (part.size() >= 2) std::fill(part.data(), part.data() + 3, 0);
}

// rules: STN-191
// expect: not-stone: pointer arithmetic
void stale(std::vector<int>& v) {
  if (v.size() < 4) return;
  v.clear();
  std::fill(v.data(), v.data() + 4, 1);
}

// rules: STN-191
// expect: not-stone: pointer arithmetic
void other(std::vector<int>& a, std::vector<int>& b) {
  if (b.size() < 4) return;
  std::fill(a.data(), a.data() + 4, 1);
}

// rules: STN-191
// expect: not-stone: unsupported cast: ArrayToPointerDecay
void overflow() {
  int cells[7]{};
  std::generate_n(cells, 8, [] { return 1; });
}

// rules: STN-191
// expect: not-stone: unsupported cast: ArrayToPointerDecay
int past() {
  int cells[7]{};
  return *std::fill_n(cells, 7, 3);
}

// rules: STN-191
// expect: not-stone: pointer arithmetic
void short_init() {
  std::vector<int> v{2, 9};
  std::generate(v.data(), v.data() + 3, [] { return 7; });
}

// rules: STN-191
// expect: not-stone: unsupported cast: ArrayToPointerDecay
void unknown_count(int n) {
  int v[4]{};
  std::fill_n(v, n, 9);
}

// rules: STN-191
// expect: not-stone: pointer arithmetic
void mixed(std::span<int> a, std::span<int> b) {
  if (a.size() >= 4) std::fill(a.data(), b.data() + 4, 7);
}

// rules: STN-191
// expect: stone: assuming
void counted() {
  int v[4]{};
  std::generate_n(v, 4, [i = 4]() mutable { return --i; });
}

// rules: STN-191
// expect: stone: assuming
void direct() {
  int v[4]{};
  std::fill_n(v, 4, 1);
}

// rules: STN-191
// expect: stone: assuming
long written() {
  int ids[8]{};
  const auto tail = std::generate_n(ids, 8, [i = 7]() mutable { return ++i; });
  return std::distance(ids, tail);
}

// rules: STN-191
// expect: stone: assuming
long painted() {
  int line[6]{};
  const auto tail = std::fill_n(line + 2, 3, 5);
  return std::distance(line + 2, tail);
}

// rules: STN-191
// expect: not-stone: unsupported cast: ArrayToPointerDecay
long unrelated() {
  int a[3]{}, b[3]{};
  const auto tail = std::fill_n(a, 2, 5);
  return std::distance(b, tail);
}

// rules: STN-191
// expect: not-stone: unsupported cast: ArrayToPointerDecay
int mixed_use() {
  int ids[6]{};
  const auto tail = std::fill_n(ids, 6, 9);
  return std::distance(ids, tail) ? *tail : 0;
}

// rules: STN-191
// expect: stone: assuming
void sized() {
  std::vector<int> readings(6);
  std::fill(readings.data(), readings.data() + 6, 8);
}

// rules: STN-191
// expect: not-stone: pointer arithmetic
void single() {
  std::vector<int> readings{6};
  std::fill(readings.data(), readings.data() + 6, 8);
}
