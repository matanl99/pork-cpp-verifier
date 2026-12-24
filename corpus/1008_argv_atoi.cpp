// STN-187: argv[k] handed to std::atoi is rejected even below argc: its
// result is undefined when the value does not fit. std::stoi on a
// std::string is the form.

// std-trust: builtin

#include <cstdlib>

// rules: STN-187
// expect: not-stone: main's argc and argv may only be copied
int main(int argc, char* argv[]) {
  int n = 10;
  if (argc > 1) n = std::atoi(argv[1]);
  return n;
}
