// std-trust: builtin
// [quoted.manip]: std::quoted(p) of a `const char*` holds p and is used up
// by the insertion, which reads p's text up to its terminator. Allowed when
// Stone knows p as a C string (STN-170), written in the insertion itself.
#include <iomanip>
#include <iostream>
#include <span>
#include <string>

// rules: STN-170
// expect: stone: assuming output std::cout
void quote_name(const std::string& name) { std::cout << std::quoted(name.c_str()) << '\n'; }

// rules: STN-170
// expect: stone: assuming output std::cout
void quote_array() {
  const char label[] = "two words";
  std::cout << std::quoted(label) << '\n';
}

// rules: STN-170
// expect: stone: assuming output std::cout
void quote_with_marks(const std::string& name) { std::cout << std::quoted(name.c_str(), '\'', '/') << '\n'; }

// rules: STN-170
// expect: stone: assuming output std::cerr
void quote_local(const std::string& name) {
  const char* text = name.c_str();
  std::cerr << "name " << std::quoted(text) << '\n';
}

// rules: STN-170
// expect: stone: assuming output std::cout; requires C string 'text'
void quote_param(const char* text) { std::cout << std::quoted(text) << '\n'; }

// rules: STN-170
// expect: stone: assuming output std::cout
void quote_title() { quote_param("title"); }

// The string changes while the pointer into it is still used.
// rules: STN-170
// expect: not-stone: loans: changes 'name' while 'text' borrows 'name[*]' and is used later
void quote_after_change(std::string& name) {
  const char* text = name.c_str();
  name += " jr";
  std::cout << std::quoted(text) << '\n';
}

// A span's data() is not known to be terminated.
// rules: STN-170
// expect: not-stone: inserts a value of type const
void quote_span(std::span<const char> text) { std::cout << std::quoted(text.data()) << '\n'; }

// rules: STN-170
// expect: not-stone: inserts a value of type const
void quote_unterminated() {
  const char letters[3] = {'a', 'b', 'c'};
  std::cout << std::quoted(letters) << '\n';
}

// The result kept in a variable is not inserted from the call.
// rules: STN-170
// expect: not-stone: inserts a value of type const
void quote_stored(const std::string& name) {
  const auto quoted = std::quoted(name.c_str());
  std::cout << quoted << '\n';
}
