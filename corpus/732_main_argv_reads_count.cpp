// STN-187: std::string(argv[1], 3) reads three characters, which may pass
// the end of a shorter argument. Only the text alone is copied.
// std-trust: builtin
#include <string>

// rules: STN-187
// expect: not-stone: main's argc and argv may only be copied
int main(int argc, char** argv) {
  if (argc < 2) return 2;
  std::string head(argv[1], 3);
  return head.empty() ? 1 : 0;
}
