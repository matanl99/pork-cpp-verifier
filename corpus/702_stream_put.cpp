// STN-170: put(c) as a statement writes one character, taken by value and
// not formatted, to std::cout, std::cerr, std::clog, a std::ostream&
// parameter, a local std::ofstream or a local std::ostringstream, as `<<`
// does. Its argument is read as any expression; so are the arguments of
// the other members allowed on a stream (seekp, seekg, clear). write(p, n)
// stays rejected: Stone cannot tie the count to the buffer.
// std-trust: builtin

#include <cstddef>
#include <fstream>
#include <iostream>
#include <span>
#include <sstream>
#include <string>

// rules: STN-170
// expect: stone: assuming output std::ostream&
void write_byte(std::ostream& out, char c) { out.put(c); }

// rules: STN-170
// expect: stone: assuming output std::cout
void newline() { std::cout.put('\n'); }

// A small header of a binary file, one byte at a time.
// rules: STN-170
// expect: stone: assuming output std::ofstream
bool write_header(const std::string& path, std::span<const unsigned char> bytes) {
  std::ofstream file(path, std::ios::binary);
  file.put('B');
  file.put('M');
  for (unsigned char b : bytes) file.put(static_cast<char>(b));
  file.close();
  return !file.fail();
}

// rules: STN-170
// expect: stone: assuming type std::allocator, type std::basic_ostringstream
std::string letters(int n) {
  std::ostringstream s;
  for (int i = 0; i < n && i < 26; ++i) s.put(static_cast<char>('a' + i));
  return s.str();
}

// The result of put is the stream: not used inside an expression.
// rules: STN-170
// expect: not-stone
bool put_and_check(std::ostream& out) { return out.put('x').good(); }

// rules: STN-170
// expect: not-stone: calls 'write' on output stream std::ostream& (STN-170: only <<, put, flush and the state queries)
void write_two(std::ostream& out, const std::string& s) { out.write(s.data(), 2); }

int counter = 0;

// The argument is read as any expression: a variable with static storage
// is rejected there as anywhere.
// rules: STN-170
// expect: not-stone: uses variable 'counter' with static storage
void put_counter(std::ostream& out) { out.put(static_cast<char>(counter)); }

// rules: STN-171
// expect: not-stone: uses variable 'counter' with static storage
void seek_to_counter(std::iostream& io) { io.seekg(counter); }

// rules: STN-171
// expect: stone: assuming input std::fstream, output std::fstream
void rewind(const std::string& path, long n) {
  std::fstream f(path);
  f.seekp(n);
  f.seekg(0);
}
