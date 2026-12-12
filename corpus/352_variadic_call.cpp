// Ett anrop av en betrodd C-variadisk funktion godtogs. Trust-posten
// gäller argument av de deklarerade typerna; för `...` finns inga, och
// formatsträngen läser pork inte (`std::printf("%s\n", v)` med en int
// kraschar). STN-5 underkänner nu varje sådant anrop, och anroparen följer.
// Variadiska mallar och betrodda funktioner utan `...` påverkas inte.

#include <cstdio>
#include <cstring>

extern "C" void my_log(const char* fmt, ...);

// printf reads its format with clang's format analysis; %s with an
// int does not match.
// rules: STN-5, STN-170
// expect: not-stone: argument 2 of 'printf' has type int, which its conversion does not take
void bad_s(int v) {
  std::printf("%s\n", v);
}

// rules: STN-5
// expect: not-stone: calls non-stone 'bad_s'
int caller(int v) {
  bad_s(v);
  return v;
}

// a literal format whose conversions match their arguments.
// rules: STN-5, STN-170
// expect: stone: assuming output printf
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
