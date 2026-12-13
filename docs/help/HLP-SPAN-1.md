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

**Not a fix:** a trust entry for the function; a `PORK_PRE` on `n` (the pointer still has no
length).

**See also:** STN-41, [quick start](../quick_start.md) section 2.
