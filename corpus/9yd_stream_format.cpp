// STN-170: the format manipulators that set or clear flags of the stream,
// std::setbase and std::(re)setiosflags, std::quoted of a string, and a
// std::filesystem::path (written as std::quoted(p.string())).
// std-trust: builtin

#include <filesystem>
#include <iomanip>
#include <iostream>
#include <string>

// rules: STN-170
// expect: stone: assuming output std::cout
void table_row(int x) {
  std::cout << std::left << std::setw(8) << x << std::right << std::showbase << std::hex << x << std::uppercase
            << '\n';
}

// rules: STN-170
// expect: stone: assuming output std::cout
void float_forms(double d) {
  std::cout << std::showpos << std::hexfloat << d << std::defaultfloat << std::noshowpos << std::setbase(16) << 42
            << std::setiosflags(std::ios::showpoint) << d << '\n';
}

// rules: STN-170
// expect: stone: assuming output std::cout
void quote(const std::string& s) {
  std::cout << std::quoted(s) << ' ' << std::quoted("literal") << ' ' << std::quoted(s, '\'', '\\') << '\n';
}

// rules: STN-170, STN-174
// expect: stone: assuming output std::cout
void show_path(const std::filesystem::path& p) { std::cout << p << '\n'; }

// The pointer may lack its terminator.
// rules: STN-170
// expect: not-stone: inserts a value of type const __detail::_Quoted_string<const char *, char> into std::cout
void quote_pointer(const char* s) { std::cout << std::quoted(s) << '\n'; }

// Reading through std::quoted is input, not output (STN-171 does not allow it).
// rules: STN-171
// expect: not-stone: from std::cin
void read_quoted(std::string& s) { std::cin >> std::quoted(s); }
