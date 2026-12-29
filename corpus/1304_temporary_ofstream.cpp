// std-trust: builtin
#include <fstream>

// rules: STN-170
// expect: stone: assuming output std::ofstream
void open_only() { std::ofstream("sample.log"); }

// rules: STN-170
// expect: stone: assuming output std::ofstream
void one_byte(char value) { std::ofstream{"sample.log"}.put(value); }

// rules: STN-170
// expect: stone: assuming output std::ofstream
void record(int number) {
  std::ofstream("sample.log") << "record " << number << '\n';
}

// No assumption that the empty path opens successfully.
// rules: STN-170
// expect: stone: assuming output std::ofstream
void failed_open() { std::ofstream("").put('!'); }

// rules: STN-170
// expect: stone: assuming output std::ofstream
void named(char c) {
  std::ofstream file("sample.log");
  file.put(c);
}

// rules: STN-170
// expect: not-stone
void dangling() {
  auto& out = std::ofstream("sample.log").put('x');
  out.put('y');
}

// rules: STN-170
// expect: not-stone
void reference() {
  auto&& out = std::ofstream("sample.log") << 5;
  out << 6;
}

// rules: STN-170
// expect: not-stone
void exceptions_enabled() {
  std::ofstream("").exceptions(std::ios::failbit);
}

// rules: STN-170
// expect: not-stone
void unsafe_path(const char* path) {
  std::ofstream{path}.put('a');
}

struct Token {};
std::ostream& operator<<(std::ostream&, const Token&);

// The rvalue stream overload can forward to the program's inserter.
// rules: STN-170
// expect: not-stone
void forwarded() { std::ofstream("sample.log") << Token{}; }

struct Traits : std::char_traits<char> {};

// rules: STN-170
// expect: not-stone
void other_traits() { std::basic_ofstream<char, Traits>("sample.log").put('b'); }

// rules: STN-170, STN-20
// expect: not-stone
void side_effect(int n) { std::ofstream("sample.log") << ++n; }
