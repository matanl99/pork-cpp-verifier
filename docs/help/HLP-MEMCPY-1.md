# HLP-MEMCPY-1: memcpy or memmove on part of a buffer

**When you see it:**

- `not-stone: memcpy other than between whole objects: …`
- `not-stone: memmove other than between whole objects: …`

**Why:** Stone accepts whole-object copies such as
`std::memmove(&x, &y, sizeof x)` for two objects of the same trivially
copyable, pointer-free type. For arrays, use the array names directly.
The count matches the object size and no pointer escapes the call.
A pointer into a buffer and a byte count give no such guarantee.

**Buffers of bytes:** a `std::span` of `char`, `unsigned char`,
`signed char` or `std::byte` carries its size, so Stone accepts `memcpy`,
`memmove` and `memset` at `s.data() + k` with any count, and Silver
proves the bytes are inside (STN-253, STN-255):
`std::memmove(dst.data() + b, src.data() + a, n)` is Stone for two such
spans. `memcpy` between them shall not copy between overlapping bytes,
which Silver checks as well.

**Copying between other buffers:** Use `<algorithm>`. If you already
know both ranges fit, Stone accepts `std::copy_n`. It counts elements,
not bytes.

```cpp
// before
void move_ints(std::span<const int> src, std::size_t a,
               std::span<int> dst, std::size_t b, std::size_t n) {
  std::memmove(dst.data() + b, src.data() + a, n * sizeof(int));
}

// after, for Stone (shown for char, measured below; the same for int)
void copy_chars(std::span<const char> src, std::size_t a,
                std::span<char> dst, std::size_t b, std::size_t n) {
  std::copy_n(src.begin() + a, n, dst.begin() + b);
}
```

Silver cannot yet translate the span iterator offsets in this
`std::copy_n` call. For Silver, check the bounds before subtracting,
name both subspans and use `std::ranges::copy`. This version leaves
the destination unchanged if either range is out of bounds.

```cpp
void copy_checked(std::span<const char> src, std::size_t a,
                  std::span<char> dst, std::size_t b, std::size_t n) {
  if (a > src.size() || n > src.size() - a ||
      b > dst.size() || n > dst.size() - b) return;
  std::span<const char> from = src.subspan(a, n);
  std::span<char> to = dst.subspan(b, n);
  std::ranges::copy(from, to.begin());
}
```

Silver proves `copy_checked` for spans of up to 16 elements. With GCC
and Clang at `-O2` on x86-64 Linux, both algorithms compiled to a
`memmove` call for the copy.

**Moving within one buffer:** for bytes, `std::memmove(b.data() + i,
b.data() + j, n)` (STN-255). Otherwise Stone rejects `std::copy_n` when the
iterators may point into the same object. For overlapping ranges,
use an indexed loop. Copy backwards if the destination starts after
the source, forwards if it starts before it. If the starts coincide,
there is nothing to move.

**Reading a word:** Stone accepts `std::memcpy(&w, in.data() + i, sizeof w)`
when `in` is a `std::span` of bytes (`char`, `unsigned char`, `signed char`
or `std::byte`) named directly and `w` a whole local (STN-253). Silver proves
`i + sizeof w <= in.size()`, so state it before the copy:

```cpp
std::uint64_t load_at(std::span<const std::uint8_t> in, std::size_t i) {
  PORK_PRE(i <= in.size() && in.size() - i >= sizeof(std::uint64_t));
  std::uint64_t w;
  std::memcpy(&w, in.data() + i, sizeof w);
  return w;
}
```

**Writing a word:** Stone accepts `std::memcpy(out.data() + i, &w, sizeof w)`
when `out` is a `std::span` of bytes whose elements are not const (STN-255),
and `std::memset` and `std::memmove` on such positions. Silver proves the
bytes are inside the span, and that a `memcpy` between two buffers does not
copy between overlapping bytes:

```cpp
void store_at(std::span<std::uint8_t> out, std::size_t i, std::uint64_t w) {
  PORK_PRE(i <= out.size() && out.size() - i >= sizeof w);
  std::memcpy(out.data() + i, &w, sizeof w);
}
```

In C the buffer is a pointer to an array of variable length,
`size_t n, unsigned char (*b)[n]`, and the position `*b + i` (STN-254).

`memcpy` gives the machine's byte order. Where a format fixes one, convert with
`std::byteswap` when `std::endian::native` differs.

**Not a fix:** a raw pointer and a length in place of the `std::span`: Stone does not accept
the pointer arithmetic either ([HLP-SPAN-1](HLP-SPAN-1.md)).

**See also:** [Writing code that Silver can prove](../provable_code.md) section 14.
