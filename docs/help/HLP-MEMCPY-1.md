# HLP-MEMCPY-1: memcpy or memmove on part of a buffer

**When you see it:**

- `not-stone: memcpy other than between whole objects: …`
- `not-stone: memmove other than between whole objects: …`

**Why:** Stone accepts whole-object copies such as
`std::memmove(&x, &y, sizeof x)` for two objects of the same trivially
copyable, pointer-free type. For arrays, use the array names directly.
The count matches the object size and no pointer escapes the call.
A pointer into a buffer and a byte count give no such guarantee.

**Copying between separate buffers:** Use `<algorithm>`. If you already
know both ranges fit, Stone accepts `std::copy_n`. It counts elements,
so for `char` the count is also the number of bytes.

```cpp
// before
void move_chars(std::span<const char> src, std::size_t a,
                std::span<char> dst, std::size_t b, std::size_t n) {
  std::memmove(dst.data() + b, src.data() + a, n);
}

// after, for Stone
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

**Moving within one buffer:** Stone rejects `std::copy_n` when the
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

**Writing a word:** Take the part as a fixed-size `std::span` and copy
through a local array:

```cpp
// before
void store_at(std::span<std::uint8_t> out, std::size_t i, std::uint64_t w) {
  std::memcpy(out.data() + i, &w, sizeof w);
}

// after
void store(std::span<std::uint8_t, 8> part, std::uint64_t w) {
  std::uint8_t a[8] = {};
  std::memcpy(a, &w, sizeof a);
  for (std::size_t k = 0; k < 8; ++k) part[k] = a[k];
}

// in the loop
for (; i + 8 <= n; i += 8) store(out.subspan(i).first<8>(), work(load_at(in, i)));
```

Both are Stone and Silver. With clang and GCC at `-O2`, `store` is a single
8-byte store, as with the `memcpy` at `out.data() + i`. Silver checks the
bound where the part is taken (`first<8>()`: count <= size()), so the loop
states it: `i + 8 <= n`.

`memcpy` gives the machine's byte order. Where a format fixes one, convert with
`std::byteswap` when `std::endian::native` differs.

**Not a fix:** a raw pointer and a length in place of the `std::span`: Stone does not accept
the pointer arithmetic either ([HLP-SPAN-1](HLP-SPAN-1.md)).

**See also:** [Writing code that Silver can prove](../provable_code.md) section 14.
