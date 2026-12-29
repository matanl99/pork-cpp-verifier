// std-trust: builtin
// STN-170 (Bronze): output to a std::ostream& or std::iostream& parameter
// changes the parameter with the inserted values. The caller may read
// them back: a std::ostringstream's text, or fill() after std::setfill.
#include <iomanip>
#include <iostream>
#include <print>

#include <pork/annotations.hpp>

// rules: STN-170, BRZ-1
// expect: bronze: assuming output std::ostream&
void fill_allowed(std::ostream& out, char c) {
  PORK_DEPENDS(out, out, c);
  out << std::setfill(c);
}

// rules: STN-170, BRZ-1
// expect: bronze: assuming output std::ostream&
void value_allowed(std::ostream& out, int x) {
  PORK_DEPENDS(out, out, x);
  out << x << '\n';
}

// A literal adds no dependency.
// rules: STN-170, BRZ-1
// expect: bronze: assuming output std::ostream&
void literal_only(std::ostream& out) {
  PORK_DEPENDS(out, out);
  out << 1 << '\n';
}

// rules: STN-170, BRZ-1
// expect: bronze: assuming output std::ostream&, output std::println
void println_allowed(std::ostream& out, int x) {
  PORK_DEPENDS(out, out, x);
  std::println(out, "{}", x);
}

// --- Rejected ---

// rules: STN-170, BRZ-1
// expect: stone: not bronze: out depends on c, which PORK_DEPENDS does not allow
// expect-violation
void fill_excluded(std::ostream& out, char c) {
  PORK_DEPENDS(out, out);
  out << std::setfill(c);
}

// rules: STN-170, BRZ-1
// expect: stone: not bronze: file depends on c, which PORK_DEPENDS does not allow
// expect-violation
void fill_after_seek(std::iostream& file, char c) {
  PORK_DEPENDS(file, file);
  file.seekp(0);
  file << std::setfill(c);
}

// rules: STN-170, BRZ-1
// expect: stone: not bronze: out depends on x, which PORK_DEPENDS does not allow
// expect-violation
void value_excluded(std::ostream& out, int x) {
  PORK_DEPENDS(out, out);
  out << x << '\n';
}

// rules: STN-170, BRZ-1
// expect: stone: not bronze: out depends on x, which PORK_DEPENDS does not allow
// expect-violation
void println_excluded(std::ostream& out, int x) {
  PORK_DEPENDS(out, out);
  std::println(out, "{}", x);
}

// A read back after the write depends on the written value.
// rules: STN-170, STN-171, BRZ-1
// expect: stone: not bronze: the result depends on u, which PORK_DEPENDS does not allow
// expect-violation
unsigned read_back(std::iostream& file, unsigned u) {
  PORK_DEPENDS_RESULT(file);
  file.seekp(0);
  file << u << ' ';
  file.seekg(0);
  unsigned r = 0;
  file >> r;
  return r;
}
