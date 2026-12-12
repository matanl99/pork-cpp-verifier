// STN-190: setlocale may race with every function that reads the locale,
// in any thread ([clocale.data.races]). When the program changes the locale
// anywhere (here through a trusted std::setlocale), no std::async call is
// Stone, also one whose task reads nothing of the locale.
// std-trust: builtin
#include <cctype>
#include <clocale>
#include <future>

// rules: STN-190
// expect: stone: assuming std::toupper
long upper(int c) { return std::toupper(c); }
// rules: STN-190
// expect: stone
long twice(int c) { return 2L * c; }
// rules: STN-190
// expect: not-stone: calls std::async while 'set_c_locale' (
long upper_in_task() {
  auto f = std::async(upper, 'a');
  return f.get();
}
// rules: STN-190
// expect: not-stone: changes the locale with std::setlocale, which every thread reads ([clocale.data.races]) (STN-190)
long twice_in_task() {
  auto f = std::async(twice, 3);
  return f.get();
}
// rules: STN-190
// expect: stone: assuming std::setlocale
void set_c_locale() { std::setlocale(LC_ALL, "C"); }
