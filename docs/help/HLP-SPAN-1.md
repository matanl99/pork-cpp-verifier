# HLP-SPAN-1: a pointer used as an array

**When you see it:**

- `not-stone: unsupported expression: ArraySubscriptExpr on a pointer` on `p[i]` with a pointer `p`
- `not-stone: pointer arithmetic or ordering: ++` (or `+`, `-`, `<`) on a pointer

**Why:** a pointer does not carry its length, so pork cannot tell whether `p[i]` or `++p`
stays inside the array (STN-3, STN-39).

**Instead:** take a `std::span`, which carries its length.

```cpp
// before
int sum(const int* p, std::size_t n) {
  int s = 0;
  for (std::size_t i = 0; i < n; ++i) s += p[i];
  return s;
}

// after
int sum(std::span<const int> a) {
  int s = 0;
  for (int x : a) s += x;
  return s;
}
```

A caller passes a `std::vector`, a `std::array` or a C array as it is (`sum(v)`). A part is
`a.subspan(k, n)`. Use `std::span<T>` when the function writes the elements.

**In C:** there is no `std::span`. Give the length first and a pointer to an array of that
length (STN-254); the caller passes `&a` for an array `a`.

```c
// before
int sum(const int* p, size_t n) { ... p[i] ... }

// after
int sum(size_t n, const int (*a)[n]) {
  int s = 0;
  for (size_t i = 0; i < n; ++i) s += (*a)[i];
  return s;
}

int caller(void) {
  int a[4] = {1, 2, 3, 4};
  return sum(4, &a);
}
```

Silver proves that the call's length is the array's and above 0. For a fixed length, `const int
(*a)[4]` (STN-252).

**Not a fix:** a trust entry for the function; a `PORK_PRE` on `n` (the pointer still has no
length).

**See also:** STN-41, [quick start](../quick_start.md) section 2.
