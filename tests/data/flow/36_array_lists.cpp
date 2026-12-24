#include <array>

// flow: return <- a
int first_std_array(int a, int b) {
  std::array<int, 2> q{a, b};
  return q[0];
}

// flow: return <- b
int partial_array(int a, int b) {
  int q[3]{a, b};
  return q[1];
}

// flow: return <- nothing
int zero_tail(int a, int b) {
  int q[3]{a, b};
  return q[2];
}
