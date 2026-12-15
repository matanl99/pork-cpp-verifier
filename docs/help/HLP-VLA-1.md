# HLP-VLA-1: an array whose length is decided at run time

**When you see it:**

- `not-stone: local variable 'buf' of type int[n] is a variable length array (a compiler extension, not C++): …`

**Why:** C++ asks for a constant array bound ([dcl.array]). `int buf[n];` is a variable length
array, an extension in clang and gcc. Its size is decided when execution reaches the
declaration, and it can be zero, negative or too large for the stack, with no way for the
program to check. A bound with a side effect (`int buf[k++];`) also changes a variable in
the middle of a declaration. A variable length array cannot be initialised either
(`int buf[n]{}` does not compile).

**Instead:** use a `std::vector` of that size. If the size has a known upper limit, use a
`std::array` of that limit and a precondition, and pass on only the part that is used.

```cpp
// before
int last_square(int n) {
  int buf[n];
  for (int i = 0; i < n; ++i) buf[i] = i * i;
  return buf[n - 1];
}

// after: the size the program asks for (Silver needs a bound on it too)
int last_square(std::size_t n) {
  PORK_PRE(n <= 16);
  std::vector<int> buf(n);
  for (std::size_t i = 0; i < n; ++i) buf[i] = static_cast<int>(i * i);
  return buf.empty() ? 0 : buf.back();
}

// after: a known upper limit
constexpr std::size_t kMax = 16;
int last_square_small(std::size_t n) {
  PORK_PRE(n >= 1 && n <= kMax);
  std::array<int, kMax> buf{};
  for (std::size_t i = 0; i < n; ++i) buf[i] = static_cast<int>(i * i);
  return buf[n - 1];
}
```

Both are Silver.

**See also:** STN-14, STN-75, [HLP-SPAN-1](HLP-SPAN-1.md) (pass the used part as a
`std::span`).
