// std-trust: builtin
// STN-191: positions in an array declared in a lambda's body are allowed
// in the same forms as in a function's body.
#include <iostream>

// rules: STN-191
// expect: stone: assuming output std::cout
void print_space() {
  auto print = [] {
    char text[]{0, 0};
    *text = 32;
    std::cout << text;
  };
  print();
}

// rules: STN-191
// expect: stone
int second_set(int value) {
  auto set = [](int v) {
    int pair[]{1, 2};
    *(pair + 1) = v;
    return pair[0] + pair[1];
  };
  return set(value % 1000);
}

// A generic lambda.
// rules: STN-191
// expect: stone: assuming output std::cout
void print_generic() {
  auto print = [](auto) {
    char text[]{0, 0};
    *text = 33;
    std::cout << text;
  };
  print(0);
}

// rules: STN-191
// expect: stone
int summed() {
  auto sum = [] {
    int values[]{1, 2, 3};
    int s = 0;
    for (int* p = values; p != values + 3; ++p) s += *p;
    return s;
  };
  return sum();
}

// --- Rejected ---

// Past the array.
// rules: STN-191
// expect: not-stone: in lambda 'set': pointer arithmetic or ordering: +
int past_end() {
  auto set = [] {
    int pair[]{1, 2};
    *(pair + 2) = 3;
    return pair[0];
  };
  return set();
}

// A captured array stays rejected.
// rules: STN-191
// expect: not-stone: lambda captures 'pair' of type int[2]
int captured() {
  int pair[]{1, 2};
  auto set = [&pair] { *pair = 3; };
  set();
  return pair[0];
}
