// STN-187: argv[1] kept as a pointer instead of copied by a std
// constructor. Rejected.
// std-trust: builtin

// rules: STN-187
// expect: not-stone: main's argc and argv may only be copied
int main(int argc, char** argv) {
  if (argc != 2) return 2;
  const char* path = argv[1];
  return path[0] == '-' ? 1 : 0;
}
