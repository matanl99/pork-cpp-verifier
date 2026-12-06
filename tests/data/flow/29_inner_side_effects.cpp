// STN-20, andra stycket: `++`, `--`, `=` och `op=` inne i ett uttryck, på en
// lokal skalär som inget annat i uttrycket nämner. Samma flöde som den
// omskrivna formen med egna satser. En skrivning efter && eller || eller i en
// gren av ?: kanske inte sker: x kan behålla sitt gamla värde.
#include <array>

// flow: return <- n
int post_increment(int n) {
  int i = n;
  const int old = i++;
  return old + i;
}

// flow: return <- n, x
int fill(int n, int x) {
  std::array<int, 4> buf{};
  int k = n & 1;
  buf[k++] = x;
  return buf[0] + k;
}

// flow: return <- a, b
int compound(int a, int b) {
  int s = a;
  int i = b;
  const int t = (s += i++);
  return t + i;
}

// flow: return <- n
int chain(int n) {
  int a;
  int b;
  a = b = n;
  return a + b;
}

// flow: return <- a, c, n
int and_assign(int a, int n, bool c) {
  int x = a;
  if (c && (x = n) > 0) return x + 1;
  return x;
}

// flow: return <- a, c, n
int conditional_assign(int a, int n, bool c) {
  int x = a;
  const int r = c ? (x = n) : 1;
  return r + x;
}

// flow: return <- n
int while_post(int n) {
  int k = 0;
  while (k++ < n) {
  }
  return k;
}
