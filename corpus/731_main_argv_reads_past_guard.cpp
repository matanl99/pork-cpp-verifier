// STN-187: `if (argc != 2) return 2;` leaves argc == 2: argv[2] is the null
// pointer that ends argv, not a string. Rejected.
// std-trust: builtin
#include <fstream>

// rules: STN-187
// expect: not-stone: main's argc and argv may only be copied
int main(int argc, char** argv) {
  if (argc != 2) return 2;
  std::ifstream in(argv[2]);
  return in.is_open() ? 0 : 1;
}
