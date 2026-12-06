// STN-171 del 3: en lokal std::fstream och en std::iostream&-parameter är
// både ut- och inström. För en filbuffert är det odefinierat att läsa
// direkt efter en skrivning utan flush() eller en sökning, och att skriva
// direkt efter en läsning utan en sökning ([filebuf], C 7.21.5.3). Pork
// följer riktningen per ström och väg. En parameter börjar okänd.

// std-trust: builtin

#include <fstream>
#include <iostream>
#include <sstream>
#include <string>

#include <pork/annotations.hpp>

// rules: STN-171
// expect: stone: assuming input std::fstream, output std::fstream, type std::allocator, type std::basic_string, type std::char_traits
int write_then_read(const std::string& path, const int n) {
  std::fstream f(path, std::ios::in | std::ios::out | std::ios::trunc);
  f << n << '\n';
  f.seekg(0);
  int back = 0;
  f >> back;
  return back;
}

// rules: STN-171
// expect: stone: assuming input std::fstream, output std::fstream, type std::allocator, type std::basic_string, type std::char_traits
int flush_then_read(const std::string& path, const int n) {
  std::fstream f(path, std::ios::in | std::ios::out | std::ios::trunc);
  f << n;
  f.flush();
  int back = 0;
  f >> back;
  return back;
}

// rules: STN-171
// expect: stone: assuming input std::fstream, output std::fstream, type std::allocator, type std::basic_string, type std::char_traits
int update_in_loop(const std::string& path) {
  std::fstream f(path, std::ios::in | std::ios::out);
  int x = 0;
  for (int i = 0; i < 3; ++i) {
    f.seekg(0);
    f >> x;
    f.clear();
    f.seekp(0);
    f << x + 1;
  }
  return x;
}

// rules: STN-171
// expect: stone: assuming input std::iostream&, output std::iostream&
int rewrite(std::iostream& io, const int n) {
  io.seekp(0);
  io << n << '\n';
  io.seekg(0);
  int back = 0;
  io >> back;
  return back;
}

// rules: STN-171, BRZ-6
// expect: bronze: assuming input std::iostream&, output std::iostream&
int read_first(std::iostream& io) {
  PORK_DEPENDS_RESULT(io);
  io.flush();
  int x = 0;
  io >> x;
  return x;
}

// rules: STN-171
// expect: not-stone: reads 'f' after a write without a flush or seek (line 80; STN-171: undefined for a file buffer, [filebuf], C 7.21.5.3)
int read_after_write(const std::string& path, const int n) {
  std::fstream f(path, std::ios::in | std::ios::out | std::ios::trunc);
  f << n;
  int back = 0;
  f >> back;
  return back;
}

// rules: STN-171
// expect: not-stone: writes 'f' after a read without a seek (line 91; STN-171: undefined for a file buffer, [filebuf], C 7.21.5.3)
void write_after_read(const std::string& path) {
  std::fstream f(path, std::ios::in | std::ios::out);
  int x = 0;
  f >> x;
  f.flush();
  f << x + 1;
}

// Sökningen bara på en av vägarna.
// rules: STN-171
// expect: not-stone: reads 'f' after a write without a flush or seek (line 104; STN-171: undefined for a file buffer, [filebuf], C 7.21.5.3)
int seek_on_one_path(const std::string& path, const int n, const bool rewind) {
  std::fstream f(path, std::ios::in | std::ios::out | std::ios::trunc);
  f << n;
  if (rewind) {
    f.seekg(0);
  }
  int back = 0;
  f >> back;
  return back;
}

// Andra varvet läser efter förra varvets skrivning.
// rules: STN-171
// expect: not-stone: reads 'f' after a write without a flush or seek (line 114; STN-171: undefined for a file buffer, [filebuf], C 7.21.5.3)
void read_write_loop(const std::string& path) {
  std::fstream f(path, std::ios::in | std::ios::out);
  int x = 0;
  while (f >> x) {
    f.seekp(0);
    f << x;
  }
}

// rules: STN-171
// expect: not-stone: reads 'io' before a flush or seek (line 124; STN-171: the caller may have written it last, [filebuf], C 7.21.5.3)
int param_read(std::iostream& io) {
  int x = 0;
  io >> x;
  return x;
}

// rules: STN-171
// expect: not-stone: writes 'io' before a seek (line 131; STN-171: the caller may have read it last, [filebuf], C 7.21.5.3)
void param_write(std::iostream& io) {
  io << 1;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"write_then_read", [] { write_then_read("/dev/null", 3); return 0; }},
    {"flush_then_read", [] { flush_then_read("/dev/null", 3); return 0; }},
    {"update_in_loop", [] { update_in_loop("/dev/null"); return 0; }},
    {"rewrite", [] { std::stringstream s; return rewrite(s, 7) == 7 ? 0 : 1; }},
    {"read_first", [] { std::stringstream s("5"); return read_first(s) == 5 ? 0 : 1; }})
#endif
