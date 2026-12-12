// std-trust: builtin
//
// STN-174: message(), category() och jämförelser med en error_condition kör
// std::error_category:s virtuella metoder. Med en egen kategori i programmet
// kan det vara programmets kod: underkänns. value() och bool kör ingen.

#include <string>
#include <system_error>

class MyCategory : public std::error_category {
 public:
  // Returning a string literal as const char* is allowed.
  // rules: STN-170
  // expect: stone
  const char* name() const noexcept override { return "my"; }
  // rules: STN-174
  // expect: stone: assuming std::allocator::allocator, std::basic_string::basic_string, type std::allocator, type std::basic_string, type std::char_traits
  std::string message(int) const override { return "my error"; }
};

// rules: STN-174
// expect: not-stone: calls 'std::error_code::message', which may run 'MyCategory::message', the program's own std::error_category
std::string describe(const std::error_code& ec) { return ec.message(); }

// rules: STN-174
// expect: not-stone: the program's own std::error_category
bool is_missing(const std::error_code& ec) { return ec == std::errc::no_such_file_or_directory; }

// rules: STN-174
// expect: stone: assuming std::error_code::operator bool, std::error_code::value, type std::error_code
bool failed(const std::error_code& ec) { return static_cast<bool>(ec) && ec.value() != 0; }

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"failed", [] { return !failed(std::error_code()) && failed(std::make_error_code(std::errc::invalid_argument)) ? 0 : 1; }})
#endif
