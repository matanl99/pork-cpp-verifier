// std-trust: builtin
// A std::fstream& parameter is followed as a std::iostream& (STN-171): its
// direction at entry is unknown, so a read needs a flush or a seek first
// and a write a seek; std::fstream's own members are not allowed.
#include <fstream>
#include <iomanip>
#include <iostream>
#include <string>
#include <utility>

#include <pork/annotations.hpp>

// rules: STN-171
// expect: stone: assuming input std::iostream&, output std::iostream&
int store_then_load(std::fstream& file, int value) {
  file.seekp(0);
  file << value << ' ';
  file.seekg(0);
  int back = 0;
  file >> back;
  return back;
}

// rules: STN-171
// expect: stone: assuming input std::iostream&, output std::cout
void echo_first_line(std::fstream& file) {
  file.seekg(0);
  std::string line;
  if (std::getline(file, line)) std::cout << line << '\n';
}

// rules: STN-171
// expect: stone: assuming input std::iostream&, output std::iostream&
int append_and_read(std::fstream& file) {
  file.seekp(0, std::ios::end);
  file << 7;
  file.flush();
  int next = 0;
  file >> next;
  return next;
}

// rules: STN-171
// expect: stone: assuming input std::iostream&
bool usable(std::fstream& file) { return file.good() && !file.eof(); }

// rules: STN-171
// expect: not-stone: reads 'file' before a flush or seek
int read_at_entry(std::fstream& file) {
  int first = 0;
  file >> first;
  return first;
}

// rules: STN-171
// expect: not-stone: writes 'file' before a seek
void write_at_entry(std::fstream& file) { file << 1; }

// rules: STN-171
// expect: not-stone: reads 'file' after a write without a flush or seek
int read_after_write(std::fstream& file) {
  file.seekp(0);
  file << 2;
  int got = 0;
  file >> got;
  return got;
}

// rules: STN-171
// expect: not-stone: calls 'close' on input stream std::iostream&
void close_it(std::fstream& file) { file.close(); }

// rules: STN-171
// expect: not-stone: calls 'swap' on input stream std::iostream&
void exchange(std::fstream& left, std::fstream& right) { left.swap(right); }

// rules: STN-170
// expect: not-stone: is moved from another stream
void take_over(std::fstream& file) { std::fstream mine = std::move(file); }

// rules: STN-171
// expect: not-stone: uses the stream parameter 'file' other than as the stream of
void forward(std::fstream& file) { echo_first_line(file); }

// rules: STN-170
// expect: not-stone: return type std::fstream &
std::fstream& same(std::fstream& file) { return file; }

// rules: STN-171
// expect: not-stone: parameter 'file' has type const std::fstream &
bool peek_state(const std::fstream& file) { return file.good(); }

// Bronze (STN-170, BRZ-1): output to the parameter changes it with the
// inserted values, as for a std::iostream& parameter.
// rules: STN-171, BRZ-1
// expect: bronze: assuming
void fill_allowed(std::fstream& file, char c) {
  PORK_DEPENDS(file, file, c);
  file.seekp(0);
  file << std::setfill(c);
}

// rules: STN-171, BRZ-1
// expect: stone: not bronze: file depends on c, which PORK_DEPENDS does not allow
// expect-violation
void fill_excluded(std::fstream& file, char c) {
  PORK_DEPENDS(file, file);
  file.seekp(0);
  file << std::setfill(c);
}

// rules: STN-171, BRZ-1
// expect: stone: not bronze: the result depends on u, which PORK_DEPENDS does not allow
// expect-violation
unsigned read_back(std::fstream& file, unsigned u) {
  PORK_DEPENDS_RESULT(file);
  file.seekp(0);
  file << u << ' ';
  file.seekg(0);
  unsigned r = 0;
  file >> r;
  return r;
}
