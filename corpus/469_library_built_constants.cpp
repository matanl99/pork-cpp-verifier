// STN-22, STN-99: a const variable of a value type with static storage whose
// initializer runs only the library's code (constructors and literals, no
// function of the program's own and no other global) never changes. At
// namespace scope the caller gets the assumption "initialized global": a
// read during the dynamic initialization of a variable in another
// translation unit could come before it, which the analysis cannot see. A
// static local is built on first use, once.
// std-trust: builtin

#include <functional>
#include <map>
#include <string>
#include <vector>

const std::string separators = " ,;";
const std::vector<int> small_primes = {2, 3, 5, 7, 11};
const std::map<int, std::string> digit_names = {{0, "zero"}, {1, "one"}};

// rules: STN-22
// expect: stone: assuming initialized global separators
std::size_t first_word_end(const std::string& text) { return text.find_first_of(separators); }

// rules: STN-22
// expect: stone: assuming initialized global small_primes
int prime_sum() {
  int total = 0;
  for (int p : small_primes) total += p;
  return total;
}

// rules: STN-22
// expect: stone: assuming initialized global digit_names
std::string digit_name(int d) {
  auto it = digit_names.find(d);
  return it == digit_names.end() ? std::string("?") : it->second;
}

// rules: STN-99
// expect: stone: assuming
int weekday_length(int day) {
  static const std::vector<int> lengths = {6, 7, 9, 8, 6, 8, 6};
  return day >= 0 && day < 7 ? lengths[static_cast<std::size_t>(day)] : 0;
}

// rules: STN-22
// expect: stone: assuming
std::vector<int> make_table() { return {1, 2}; }
const std::vector<int> built_by_program = make_table();
const std::vector<int> invoked_by_library = std::invoke(make_table);
constexpr auto maker = &make_table;
const std::vector<int> invoked_by_pointer = std::invoke(maker);
const std::vector<int> copied_global = small_primes;
std::vector<int> changing = {1, 2};

// The initializer runs a function of the program's own.
// rules: STN-22
// expect: not-stone: with static storage
int built_size() { return static_cast<int>(built_by_program.size()); }

// A library call can run a program function passed as an argument.
// rules: STN-22
// expect: not-stone: with static storage
int invoked_size() { return static_cast<int>(invoked_by_library.size()); }

// rules: STN-22
// expect: not-stone: with static storage
int pointer_size() { return static_cast<int>(invoked_by_pointer.size()); }

// The initializer reads another global: their order is not known.
// rules: STN-22
// expect: not-stone: with static storage
int copied_size() { return static_cast<int>(copied_global.size()); }

// Not const.
// rules: STN-22
// expect: not-stone: with static storage
int changing_size() { return static_cast<int>(changing.size()); }

// A static local built by a function of the program's own could come back
// to this function while it is being built.
// rules: STN-99
// expect: not-stone: has static storage
int local_built() {
  static const std::vector<int> table = make_table();
  return static_cast<int>(table.size());
}

// A reference to the global leaves the function.
// rules: STN-22
// expect: not-stone
const int& first_prime() { return small_primes[0]; }
