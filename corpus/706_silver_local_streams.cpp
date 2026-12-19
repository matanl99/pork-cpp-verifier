// pork-args: --silver
// std-trust: builtin
// SLV-155: local std::ofstream, std::ostringstream, std::ifstream and
// std::istringstream. A stream holds nothing of the program's data: its
// path or text is evaluated, what it reads is unknown (SLV-152), and the
// computations around it are proved as any others.
#include <pork/annotations.hpp>

#include <array>
#include <climits>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>

// Bytes written one at a time to a file opened in binary mode, the file
// checked when opened and after it is closed.
// rules: SLV-155
// expect: silver: assuming output std::ofstream, std::string size <= 16
bool save_header(const std::string& path, const std::array<unsigned char, 6>& header) {
  std::ofstream out(path, std::ios::binary);
  if (!out.is_open()) return false;
  for (unsigned char b : header) out << static_cast<char>(b);
  out.close();
  return !out.fail();
}

// put(c), flush() and good() on a local file.
// rules: SLV-155
// expect: silver: assuming output std::ofstream, std::filesystem::path size <= 16
bool save_bytes(const std::filesystem::path& path, const std::array<unsigned char, 4>& bytes) {
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  if (!out) return false;
  for (unsigned char b : bytes) out.put(static_cast<char>(b));
  out.flush();
  return out.good();
}

// rules: SLV-155
// expect: stone: not silver: arithmetic overflow on signed * in width * 3
// expect[esbmc]: stone: not silver: arithmetic overflow on signed *
bool save_row(int width) {
  std::ofstream out("row.txt");  // what is written is still proved: the width may overflow
  if (!out.is_open()) return false;
  out << width * 3 << '\n';
  return true;
}

// The index of a write is checked.
// rules: SLV-155
// expect: stone: not silver: precondition of 'std::array::operator[]': index < size() at 706_silver_local_streams.cpp:56
void save_entry(const std::array<int, 4>& table, std::size_t i) {
  std::ofstream out("entry.txt");
  out << table[i];
}

// put, flush and the state queries on std::cout.
// rules: SLV-155
// expect: silver: assuming output std::cout
bool console_tick() {
  std::cout.put('.');
  std::cout.flush();
  return !std::cout.fail();
}

// rules: SLV-155, SLV-176
// expect: silver: assuming
void format_pair(int a, int b) {
  std::ostringstream os;
  os << a << ' ' << b;
}

// str() is the text written: at least one digit (SLV-176).
// rules: SLV-176
// expect: silver: assuming
char first_digit(int n) {
  std::ostringstream os;
  os << n;
  return os.str()[0];
}

// Written in a loop, the stream is one of SLV-155: str() may be any
// string, also an empty one.
// rules: SLV-155
// expect: stone: not silver: precondition of 'std::string::operator[]': index < size()
char first_digit_in_loop(int n) {
  std::ostringstream os;
  for (int i = 0; i < 1; ++i) os << n;
  return os.str()[0];
}

// rules: SLV-155
// expect: silver: assuming std::basic_string::empty, std::basic_string::operator[], std::string size <= 16
char first_digit_checked(int n) {
  std::ostringstream os;
  for (int i = 0; i < 1; ++i) os << n;
  std::string s = os.str();
  if (s.empty()) return '0';
  return s[0];
}

// rules: SLV-155
// expect: stone: not silver: arithmetic overflow on signed + in x + 1
// expect[esbmc]: stone: not silver: arithmetic overflow on signed +
int parse_next(const std::string& text) {
  std::istringstream in(text);  // a number read from a text: any int, so x + 1 may overflow
  int x = 0;
  if (in >> x) return x + 1;
  return 0;
}

// rules: SLV-155
// expect: silver: assuming std::string size <= 16, type std::allocator, type std::basic_istringstream
int parse_next_guarded(const std::string& text) {
  std::istringstream in(text);
  int x = 0;
  if (in >> x && x < INT_MAX) return x + 1;
  return 0;
}

// rules: SLV-155
// expect: silver
long add_bounded(long sum, long x) {
  PORK_PRE(sum >= -1000000 && sum <= 1000000);
  PORK_POST(long r, r >= -1000000 && r <= 1000000);
  if (x > 1000 || x < -1000) return sum;
  if (sum + x > 1000000 || sum + x < -1000000) return sum;
  return sum + x;
}

// A file read to its end, proved by induction (SLV-154).
// rules: SLV-155
// expect: silver: assuming input std::ifstream, std::string size <= 16
long sum_file(const std::string& path) {
  std::ifstream in(path);
  if (!in.is_open()) return 0;
  long sum = 0;
  long x = 0;
  while (in >> x) sum = add_bounded(sum, x);
  in.close();
  return sum;
}

// The rest of one file copied into another.
// rules: SLV-155
// expect: silver: assuming input std::ifstream, output std::ofstream, std::string size <= 16
void copy_file(const std::string& from, const std::string& to) {
  std::ifstream in(from, std::ios::binary);
  std::ofstream out(to, std::ios::binary);
  out << in.rdbuf();
}

// A local std::stringstream (both ways) whose text the proof follows.
// rules: SLV-176
// expect: silver: assuming
int round_trip(int n) {
  std::stringstream s;
  s << n;
  int m = 0;
  s >> m;
  return m;
}

// Used in a loop, a std::stringstream is not translated yet.
// rules: SLV-155
// expect: stone: not silver (not supported): cannot translate to C: a local std::stringstream is not translated yet (SLV-155)
int round_trip_in_loop(int n) {
  std::stringstream s;
  for (int i = 0; i < 1; ++i) s << n;
  int m = 0;
  s >> m;
  return m;
}
