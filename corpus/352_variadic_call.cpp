// F-29: ett anrop av en betrodd C-variadisk funktion godtogs. Trust-posten
// gäller argument av de deklarerade typerna; för `...` finns inga, och
// formatsträngen läser pork inte (`std::printf("%s\n", v)` med en int
// kraschar). STN-5 underkänner nu varje sådant anrop, och anroparen följer.
// Variadiska mallar och betrodda funktioner utan `...` påverkas inte.

#include <cstdio>
#include <cstring>

extern "C" void my_log(const char* fmt, ...);

// rules: STN-5
// expect: not-stone: calls the variadic function 'printf' (the arguments for '...' have no declared types)
void bad_s(int v) {
  std::printf("%s\n", v);
}

// rules: STN-5
// expect: not-stone: calls non-stone 'bad_s'
int caller(int v) {
  bad_s(v);
  return v;
}

// rules: STN-5
// expect: not-stone: calls the variadic function 'printf' (the arguments for '...' have no declared types)
void right_format(int v) {
  std::printf("%d\n", v);
}

// rules: STN-5
// expect: not-stone: calls the variadic function 'my_log' (the arguments for '...' have no declared types)
void own(int v) {
  my_log("%d", v);
}

// rules: STN-5
// expect: stone: assuming
int not_variadic() {
  std::puts("x");
  return static_cast<int>(std::strlen("abc"));
}

template <class... Ts>
// rules: STN-5
// expect: stone
int first(int a, Ts...) {
  return a;
}

// rules: STN-5
// expect: stone
int variadic_template() {
  return first(1, 2, 3);
}
