// The help entries (docs/help/HLP-*.md): a reason that only one case gives
// names its entry last on the line, ` [HLP-SPAN-1]` (--hints=no leaves it
// out). The functions here are the entries' "before" examples; a line
// `// help: HLP-X` above one says that its verdict names that entry
// (`// help: none`: no entry), and tests/check_help.py checks that each
// entry's quotes are on such a line.
// No namespace: the quotes name the functions as they are written here.

// std-trust: builtin
#include <algorithm>
#include <cfenv>
#include <clocale>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <cwchar>
#include <fstream>
#include <functional>
#include <ios>
#include <iterator>
#include <memory>
#include <optional>
#include <span>
#include <pork/annotations.hpp>
#include <sstream>
#include <streambuf>
#include <string>
#include <strstream>
#include <string_view>
#include <vector>

// help: HLP-VLA-1
// rules: STN-14
// expect: not-stone: local variable 'buf' of type int[n] is a variable length array (a compiler extension, not C++): its size is decided at run time; use std::vector, or std::array with a bound [HLP-VLA-1]
int last_square(int n) {
  int buf[n];
  for (int i = 0; i < n; ++i) buf[i] = i * i;
  return buf[n - 1];
}

// help: HLP-MUTABLE-1
// rules: STN-40
// expect: not-stone: mutable lambda (state between calls) [HLP-MUTABLE-1]
int count_twice(int start) {
  auto next = [start]() mutable { return ++start; };
  next();
  return next();
}

// help: HLP-MUTABLE-1
// rules: STN-199
// expect: not-stone: mutable lambda converted to std::function: its state would change through a const call operator (STN-199) [HLP-MUTABLE-1]
std::function<long()> make_counter() {
  long n = 0;
  return [n]() mutable { return ++n; };
}

// The entry's "after": the state in a local captured by reference (STN-202),
// or in a class.
// help: none
// rules: STN-202
// expect: stone: assuming std::function
long count_three() {
  long n = 0;
  std::function<long()> next = [&n] {
    ++n;
    return n;
  };
  next();
  next();
  return next();
}

struct Counter {
  long n = 0;
  // help: none
  // rules: STN-40
  // expect: stone
  long next() {
    ++n;
    return n;
  }
};

// help: HLP-SPAN-1
// rules: STN-3
// expect: not-stone: unsupported expression: ArraySubscriptExpr on a pointer [HLP-SPAN-1]
int sum(const int* p, std::size_t n) {
  int s = 0;
  for (std::size_t i = 0; i < n; ++i) s += p[i];
  return s;
}

// help: HLP-SPAN-1
// rules: STN-39
// expect: not-stone: pointer arithmetic or ordering: ++ [HLP-SPAN-1]
int sum_walk(const int* b, const int* e) {
  int s = 0;
  for (; b != e; ++b) s += *b;
  return s;
}

std::string moods[] = {"calm", "busy"};

// An element of an array with static storage is not a pointer's: the
// entry is the one for the global.
// help: HLP-GLOBAL-1
// rules: STN-22
// expect: not-stone: uses variable 'moods' with static storage
std::string mood(int i) { return moods[i]; }

int counter = 0;

// help: HLP-GLOBAL-1
// rules: STN-20
// expect: not-stone: side effect inside expression: ++ (only a local variable or value parameter of arithmetic type may change inside an expression; 'counter' is not a local variable) [HLP-GLOBAL-1]
int next_id() { return ++counter; }

// help: HLP-GLOBAL-1
// rules: STN-22
// expect: not-stone: uses variable 'counter' with static storage [HLP-GLOBAL-1]
int last_id() { return counter; }

// help: HLP-EFFECT-1
// rules: STN-20
// expect: not-stone: side effect inside expression: ++ ('i' also occurs elsewhere in the expression) [HLP-EFFECT-1]
void fill(std::vector<std::size_t>& v, std::size_t i) { v[i] = i++; }

// help: HLP-EFFECT-1
// rules: STN-20
// expect: not-stone: side effect inside expression: ++ (only a local variable or value parameter of arithmetic type may change inside an expression; 'r' is a reference) [HLP-EFFECT-1]
int bump(int& r) { return ++r + 1; }

struct Item {
  int v;
};
struct Store {
  std::vector<Item> items;
};

// rules: STN-62
// expect: stone: assuming
void update(Store& s, const Item& x) { s.items.push_back(x); }

// help: HLP-ALIAS-1
// rules: STN-62
// expect: not-stone: loans: operands 's' and 's.items[*]' of the call to 'update' may be the same object and one is changed
void update_first(Store& s) {
  if (!s.items.empty()) update(s, s.items[0]);
}

class Sink {
 public:
  virtual ~Sink() = default;
  virtual void put(const std::string& s) = 0;
};

struct Logger {
  Sink& out;
  // rules: STN-53, STN-52
  // expect: stone: assuming
  void log(const std::string& s) { out.put(s); }
};

// help: HLP-REFFIELD-1
// rules: STN-14
// expect: not-stone: local variable 'l' has type Logger (field 'out' of Logger has type Sink & (Sink is polymorphic)) [HLP-REFFIELD-1]
void log_one(Sink& sink) {
  Logger l{sink};
  l.log("x");
}

class Log {
 public:
  virtual ~Log() = default;
  virtual void write(std::string_view line) = 0;
};

// help: HLP-PORT-1
// rules: STN-54, STN-52
// expect: not-stone: loans: calls 'Log::write', which reaches a polymorphic object and may change 'text[*]' while 'text' borrows it and is used later (changed at line 184, used at line 185) [HLP-PORT-1]
bool starts_ok(std::string_view text, Log& log) {
  log.write("checking");
  return text.starts_with("ok");
}

// rules: STN-54
// expect: stone: assuming
bool starts_ok_before(std::string_view text, Log& log) {
  const bool good = text.starts_with("ok");
  log.write("checked");
  return good;
}

class Checker {
 public:
  // rules: STN-53
  // expect: stone
  explicit Checker(Log& log) : log_(log) {}
  // help: HLP-PORT-1
  // rules: STN-54, STN-52
  // expect: not-stone: loans: calls 'Log::write' on 'log_', which reaches a polymorphic object and may change 'text[*]' while 'text' borrows it and is used later (changed at line 205, used at line 206) [HLP-PORT-1]
  bool starts_ok(std::string_view text) {
    log_.write("checking");
    return text.starts_with("ok");
  }

 private:
  Log& log_;
};

struct Node {
  int v;
};

// help: HLP-OWN-1
// rules: STN-106
// The form is outside STN-244's local owners (Node has a pointer field), so
// STN-106's reason stays first, with the local ownership failure after it.
// expect: not-stone: new-expression outside the initializer of an owning field (STN-106); local ownership: requires initialized scalar or simple value object and ordinary global new [HLP-OWN-1]
int node_value() {
  Node* n = new Node{};
  int v = n->v;
  delete n;
  return v;
}

// help: HLP-OWN-1
// rules: STN-24
// The built-in trust list leaves operator new and delete out: the reason
// names the owner types first, then the trust file.
// expect: not-stone: calls 'operator new' with no definition in the analysed sources, which is not trusted: use std::make_unique, std::vector or another owner type, or name 'operator new' and 'operator delete' (or their [] forms) in a trust file (STN-24) [HLP-OWN-1]
int cell_value(int x) {
  int* cell = new int(x);
  int seen = *cell;
  delete cell;
  return seen;
}

// help: HLP-DEPENDS-1
// rules: BRZ-6
// expect: stone: not bronze: the result depends on log_level, which PORK_DEPENDS does not allow [HLP-DEPENDS-1]
// expect-violation
int ratio(int x, int log_level) {
  PORK_PRE(x > 0);
  PORK_DEPENDS_RESULT(x);
  return 100 / x + log_level;
}

// help: HLP-MEMCPY-1
// rules: STN-17
// expect: not-stone: memcpy other than between whole objects
void store_part(std::span<std::uint8_t> out, std::size_t i, std::uint64_t w) {
  std::memcpy(out.data() + i, &w, 4);
}

// rules: STN-255
// expect: stone: assuming std::memcpy, type std::span
void store_at(std::span<std::uint8_t> out, std::size_t i, std::uint64_t w) {
  std::memcpy(out.data() + i, &w, sizeof w);
}

// rules: STN-253
// expect: stone: assuming std::memcpy, type std::span
std::uint64_t load_at(std::span<const std::uint8_t> in, std::size_t i) {
  std::uint64_t w;
  std::memcpy(&w, in.data() + i, sizeof w);
  return w;
}

// help: HLP-MEMCPY-1
// rules: STN-17
// expect: not-stone: memmove other than between whole objects
void move_ints(std::span<const int> src, std::size_t a,
               std::span<int> dst, std::size_t b, std::size_t n) {
  std::memmove(dst.data() + b, src.data() + a, n * sizeof(int));
}

// rules: STN-255
// expect: stone: assuming std::memmove, type std::span
void move_chars(std::span<const char> src, std::size_t a,
                std::span<char> dst, std::size_t b, std::size_t n) {
  std::memmove(dst.data() + b, src.data() + a, n);
}

// rules: STN-77, STN-78
// expect: stone: assuming std::copy_n
void copy_chars(std::span<const char> src, std::size_t a,
                std::span<char> dst, std::size_t b, std::size_t n) {
  std::copy_n(src.begin() + a, n, dst.begin() + b);
}

// rules: STN-77, STN-78
// expect: stone: assuming std::ranges::copy
void copy_checked(std::span<const char> src, std::size_t a,
                  std::span<char> dst, std::size_t b, std::size_t n) {
  if (a > src.size() || n > src.size() - a ||
      b > dst.size() || n > dst.size() - b) return;
  std::span<const char> from = src.subspan(a, n);
  std::span<char> to = dst.subspan(b, n);
  std::ranges::copy(from, to.begin());
}

// A callee's reason passed on names no entry: the callee's line has it.
// help: none
// rules: STN-17
// expect: not-stone: calls non-stone 'sum_walk'
int sum_two(const int* b) { return sum_walk(b, b); }

// Binary files: the "before" forms of HLP-BINARY-1, and the form that is
// Stone.

// help: HLP-BINARY-1
// rules: STN-171
// expect: not-stone: calls 'read' on input stream 'in' (STN-171: only >>, std::getline, close, is_open, clear and the state queries) [HLP-BINARY-1]
long binary_read(const std::string& name) {
  std::ifstream in(name, std::ios::binary);
  std::vector<char> bytes(64);
  in.read(bytes.data(), 64);
  return in.gcount();
}

// help: HLP-BINARY-1
// rules: STN-171
// expect: not-stone: calls 'get' on input stream 'in'
int binary_get(const std::string& name) {
  std::ifstream in(name, std::ios::binary);
  return in.get();
}

// help: HLP-BINARY-1
// rules: STN-171
// expect: not-stone: calls 'seekg' on input stream 'in'
bool binary_seek(const std::string& name) {
  std::ifstream in(name, std::ios::binary);
  in.seekg(0, std::ios::end);
  return in.good();
}

// help: HLP-BINARY-1
// rules: STN-2
// expect: not-stone: local variable 'size' has type pos_type
bool binary_size(const std::string& name) {
  std::ifstream in(name, std::ios::binary | std::ios::ate);
  auto size = in.tellg();
  return size > 0;
}

// help: HLP-BINARY-1
// rules: STN-171
// expect: not-stone: expression of type std::istreambuf_iterator<char> (CXXFunctionalCastExpr) [HLP-BINARY-1]
std::vector<unsigned char> binary_iterators(const std::string& name) {
  std::ifstream in(name, std::ios::binary);
  return std::vector<unsigned char>(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

// help: HLP-BINARY-1
// rules: STN-170
// expect: not-stone: calls 'write' on output stream 'out'
bool binary_write(const std::string& name, const std::string& bytes) {
  std::ofstream out(name, std::ios::binary);
  out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
  return !out.fail();
}

// put(c) writes one byte (STN-170): the form HLP-BINARY-1 suggests.
// rules: STN-170
// expect: stone: assuming output std::ofstream
bool binary_put(const std::string& name, unsigned char b) {
  std::ofstream out(name, std::ios::binary);
  out.put(static_cast<char>(b));
  return !out.fail();
}

// rules: STN-171
// expect: stone: assuming input std::ifstream
std::optional<std::vector<unsigned char>> read_file(const std::string& name, std::size_t limit) {
  std::ifstream in(name, std::ios::binary);
  if (!in.is_open()) return std::nullopt;
  in >> std::noskipws;
  std::vector<unsigned char> out;
  char c = 0;
  while (in >> c) {
    if (out.size() == limit) return std::nullopt;
    out.push_back(static_cast<unsigned char>(c));
  }
  if (!in.eof()) return std::nullopt;
  return out;
}

// rules: STN-170
// expect: stone: assuming output std::ofstream
bool write_file(const std::string& name, std::span<const unsigned char> bytes) {
  std::ofstream out(name, std::ios::binary);
  for (unsigned char b : bytes) out << static_cast<char>(b);
  out.close();
  return !out.fail();
}

template <class D> struct Sized {
  // help: HLP-CRTP-1
  // rules: STN-7
  // expect: not-stone: casts *this to its derived class (every Sized<Box> is a Box (CRTP)), but 'Fake' derives from it
  int size() const { return static_cast<const D&>(*this).width; }
};
struct Box : Sized<Box> {
  int width = 2;
};
struct Fake : Sized<Box> {};

// rules: STN-7
// expect: not-stone: calls non-stone
int box_size() {
  Box b;
  return b.size();
}

struct Animal {
  int legs() const;
};
struct Dog : Animal {
  int count = 4;
};
// help: HLP-CRTP-1
// rules: STN-7
// expect: not-stone: unsupported cast: BaseToDerived of *this (a derived class through its base, as in CRTP)
int Animal::legs() const { return static_cast<const Dog&>(*this).count; }

class ICtorMachine;
class ICtorState {
 public:
  virtual ~ICtorState() = default;
  virtual void enter(ICtorMachine&) = 0;
};
class ICtorMachine {
 public:
  // rules: STN-51
  // expect: stone
  virtual ~ICtorMachine() = default;
  virtual void stop() = 0;
};
class EagerMachine : public ICtorMachine {
 public:
  // help: HLP-CTOR-1
  // rules: STN-115
  // expect: not-stone: passes the object under construction or destruction to the dispatching call 'ICtorState::enter' [HLP-CTOR-1]
  explicit EagerMachine(ICtorState& s) : s_(s) { s_.enter(*this); }
  // rules: STN-51
  // expect: stone
  void stop() override { running_ = false; }

 private:
  ICtorState& s_;
  bool running_{true};
};
// The form the entry suggests.
class StartedMachine : public ICtorMachine {
 public:
  // rules: STN-51
  // expect: stone
  explicit StartedMachine(ICtorState& s) : s_(s) {}
  // rules: STN-51, STN-52
  // expect: stone: assuming dispatch ICtorState::enter
  void start() { s_.enter(*this); }
  // rules: STN-51
  // expect: stone
  void stop() override { running_ = false; }

 private:
  ICtorState& s_;
  bool running_{true};
};

// help: HLP-FILE-1
// rules: STN-112
// expect: not-stone: local variable 'log' has type std::FILE * [HLP-FILE-1]
int first_byte_of_log() {
  std::FILE* log = std::fopen("events.log", "r");
  if (log == nullptr) return -1;
  int c = std::fgetc(log);
  std::fclose(log);
  return c;
}

// help: HLP-FILE-1
// rules: STN-112
// expect: not-stone: parameter 'log' has type std::FILE *
int next_byte(std::FILE* log) { return std::fgetc(log); }

// help: HLP-FILE-1
// rules: STN-112
// expect: not-stone: expression of type FILE * (CallExpr) [HLP-FILE-1]
int first_byte_now() { return std::fgetc(std::fopen("events.log", "r")); }

// The entry's "after": a file stream (STN-170, STN-171).
// help: none
// rules: STN-171
// expect: stone: assuming input std::ifstream
int first_number_of_log() {
  std::ifstream log("events.log");
  int n = 0;
  if (!(log >> n)) return -1;
  return n;
}

// help: HLP-STRSTREAM-1
// rules: STN-170
// expect: not-stone: local variable 'line' has type std::ostrstream (std::ostrstream is polymorphic) [HLP-STRSTREAM-1]
int legacy_line_length(int code) {
  std::ostrstream line;
  line << "code " << code << std::ends;
  return static_cast<int>(line.pcount());
}

// help: HLP-STRSTREAM-1
// rules: STN-170
// expect: not-stone: parameter 'line' has type std::ostrstream & (std::ostrstream has virtual base classes) [HLP-STRSTREAM-1]
void add_code(std::ostrstream& line, int code) { line << "code " << code; }

// The entry's "after": a string stream (STN-170).
// help: none
// rules: STN-170
// expect: stone: assuming
int line_length(int code) {
  std::ostringstream line;
  line << "code " << code;
  return static_cast<int>(line.str().size());
}

// help: HLP-LOCALE-1
// rules: STN-23
// expect: not-stone: calls 'setlocale' with no definition in the analysed sources (trust it with 'std::setlocale' in a trust file) [HLP-LOCALE-1]
int price_in_local_style(int cents) {
  std::setlocale(LC_ALL, "en_US.utf8");
  return cents;
}

// The entry's "after": the Stone code does not touch the locale; the
// program's edge sets it before calling in.
// help: none
// rules: STN-170
// expect: stone: assuming
int price_shown(int cents) {
  std::ostringstream text;
  text << cents / 100 << '.' << cents % 100;
  return static_cast<int>(text.str().size());
}

// help: HLP-MBSTATE-1
// rules: STN-2
// expect: not-stone: local variable 'state' has type std::mbstate_t (__mbstate_t, which holds a union (not supported in Stone; inside it: field '__value' of __mbstate_t)) [HLP-MBSTATE-1]
bool starts_fresh() {
  std::mbstate_t state{};
  return std::mbsinit(&state) != 0;
}

// help: HLP-MBSTATE-1
// rules: STN-2
// expect: not-stone: parameter 'state' has type std::mbstate_t & (
bool still_fresh(std::mbstate_t& state) { return std::mbsinit(&state) != 0; }

// The entry's "after": UTF-8 read byte by byte, without a conversion state.
// help: none
// rules: STN-2
// expect: stone: assuming type std::basic_string_view
int code_points(std::string_view text) {
  int n = 0;
  for (char c : text)
    if ((static_cast<unsigned char>(c) & 0xC0) != 0x80) ++n;
  return n;
}

struct CountingSink : std::streambuf {
  int written = 0;
  // help: HLP-STREAMBUF-1
  // rules: STN-170
  // expect: not-stone: member of non-object type CountingSink (CountingSink has base std::basic_streambuf<char>
  int_type overflow(int_type c) override {
    ++written;
    return c;
  }
};

// The entry's "after": the text goes to a std::ostream& and the caller
// counts what a std::ostringstream holds.
// help: none
// rules: STN-170
// expect: stone: assuming
void write_report(std::ostream& out, int total) { out << "total " << total; }

// help: HLP-VOID-1
// rules: STN-112
// expect: not-stone: parameter 'a' has type const void * [HLP-VOID-1]
int by_value(const void* a, const void* b) {
  const int x = *static_cast<const int*>(a);
  const int y = *static_cast<const int*>(b);
  return (x > y) - (x < y);
}

// The entry's "after": a typed range and a typed comparison.
// help: none
// rules: STN-112
// expect: stone: assuming
void sort_values(std::span<int> values) { std::ranges::sort(values); }

// help: HLP-VOLATILE-1
// rules: STN-3
// expect: not-stone: local variable 'sink' has type volatile int [HLP-VOLATILE-1]
int last_index_kept(int n) {
  volatile int sink = 0;
  for (int i = 0; i < n; ++i) sink = i;
  return n;
}

// help: HLP-VOLATILE-1
// rules: STN-3
// expect: not-stone: local variable 'status' has type const volatile int [HLP-VOLATILE-1]
int read_status() {
  const volatile int status = 0;
  return status;
}

// The entry's "after": the result leaves the function as its value.
// help: none
// rules: STN-1
// expect: stone
int last_index(int n) {
  int last = 0;
  for (int i = 0; i < n; ++i) last = i;
  return last;
}

// help: HLP-FENV-1
// rules: STN-23
// expect: not-stone: calls 'feclearexcept' with no definition in the analysed sources (trust it with 'std::feclearexcept' in a trust file) [HLP-FENV-1]
bool ratio_overflowed(double a, double b) {
  std::feclearexcept(FE_ALL_EXCEPT);
  const double r = a / b;
  return std::fetestexcept(FE_OVERFLOW | FE_DIVBYZERO) != 0 || r != r;
}

// The entry's "after": the operands and the result say it.
// help: none
// rules: STN-23
// expect: stone: assuming std::isfinite
bool ratio_failed(double a, double b) { return b == 0.0 || !std::isfinite(a / b); }
