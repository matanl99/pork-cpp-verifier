// a `const char*` parameter written out as text. The function needs
// a C string there, which every caller must give from a source Stone
// knows (a literal, c_str(), what(), ...): the requirement shows in the
// verdict, and a parameter handed on to such a parameter passes the need
// to its own callers. Only where Stone sees every call: not a virtual
// function, not a lambda, and the parameter is only read.
// std-trust: builtin

#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

// rules: STN-170
// expect: stone: assuming output std::cout; requires C string 'heading'
void print_heading(const char* heading) { std::cout << "== " << heading << " ==\n"; }

// Handed on: the need is this function's too.
// rules: STN-170
// expect: stone: assuming output std::cout; requires C string 'name'
void print_section(const char* name, int count) {
  print_heading(name);
  std::cout << count << '\n';
}

// rules: STN-170
// expect: stone: assuming output std::cout
void report(const std::string& owner) {
  print_section("totals", 3);
  print_heading(owner.c_str());
}

// rules: STN-170
// expect: stone: assuming output std::cout, std::vector
void tagged(auto tag, const std::vector<int>& xs) { std::cout << tag << xs.size() << '\n'; }

// rules: STN-170
// expect: stone: assuming output std::cout, std::vector
void tagged_sizes(const std::vector<int>& xs) { tagged("n=", xs); }

// rules: STN-170, STN-175
// expect: stone: assuming dispatch std::exception::what
void report_error(const std::exception& e) { print_heading(e.what()); }

// A null check does not make the text terminated or alive: the need stays,
// and nullptr is no C string.
// rules: STN-170
// expect: stone: assuming output std::cout; requires C string 'note'
void maybe_note(const char* note) {
  if (note) std::cout << note << '\n';
}

// rules: STN-170
// expect: not-stone: argument 1 of the call to 'maybe_note' must be a C string
void no_note() { maybe_note(nullptr); }

// The bytes of a vector have no terminator that Stone knows.
// rules: STN-170
// expect: not-stone: argument 1 of the call to 'print_heading' must be a C string
void raw_heading(const std::vector<char>& bytes) { print_heading(bytes.data()); }

// A parameter that changes is not what the caller gave.
// rules: STN-170
// expect: not-stone: inserts a value of type const char *
void retitled(const char* title) {
  title = "untitled";
  std::cout << title;
}

// A call through the base would not check the argument.
struct Printer {
  // rules: STN-170
  // expect: not-stone: inserts a value of type const char *
  virtual void put(const char* text) const { std::cout << text; }
  virtual ~Printer() = default;
};

// rules: STN-170
// expect: not-stone: in lambda 'say': inserts a value of type const char *
void lambda_text() {
  auto say = [](const char* text) { std::cout << text; };
  say("hi");
}
