// std-trust: builtin
// [syserr.errcat.objects]: generic_category(), system_category(),
// iostream_category() and future_category() return std's own category
// objects, which live until the program ends. name() called directly on
// one of those calls is std's override and its text is a known C string
// (STN-170). Any other route to a category is a virtual call.
#include <future>
#include <ios>
#include <iostream>
#include <string>
#include <system_error>

// rules: STN-170
// expect: stone: assuming output std::cout, std::error_category::name, std::generic_category
void print_generic() { std::cout << std::generic_category().name() << '\n'; }

// rules: STN-170
// expect: stone: assuming output std::cout, std::error_category::name, std::system_category
void print_system() { std::cout << std::system_category().name() << '\n'; }

// rules: STN-170
// expect: stone: assuming output std::cerr, std::error_category::name, std::iostream_category
void print_stream() { std::cerr << std::iostream_category().name() << '\n'; }

// rules: STN-170
// expect: stone: assuming output std::cout, std::error_category::name, std::future_category
void print_future() { std::cout << "category " << std::future_category().name() << '\n'; }

// A code's category may be the program's own: its name() is a virtual call.
// rules: STN-170
// expect: not-stone: inserts a value of type const char * into std::cout
void print_category_of(const std::error_code& e) { std::cout << e.category().name() << '\n'; }

// A program category: its name() is the program's code, reached through a
// reference of the polymorphic base.
class AppCategory : public std::error_category {
 public:
  // rules: STN-170
  // expect: stone
  const char* name() const noexcept override { return "app"; }
  // rules: STN-170
  // expect: stone: assuming
  std::string message(int) const override { return "app error"; }
};

// rules: STN-170
// expect: not-stone: return type const std::error_category & (std::error_category is polymorphic)
const std::error_category& app_category() {
  static const AppCategory category;
  return category;
}

// rules: STN-170
// expect: not-stone: inserts a value of type const char * into std::cout
void print_app() { std::cout << app_category().name() << '\n'; }

// A std category object given to a value type.
// rules: STN-170
// expect: stone: assuming std::error_code::error_code, std::generic_category
std::error_code make_code(int value) { return std::error_code(value, std::generic_category()); }
