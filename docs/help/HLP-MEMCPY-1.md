# HLP-MEMCPY-1: memcpy into or out of part of a buffer

**When you see it:**

- `not-stone: memcpy other than between whole objects: …`

**Why:** Stone accepts `std::memcpy` only between whole objects: `&x` and `&y` (or arrays
`x` and `y`), with the size `sizeof` of one of them. Then the size cannot be wrong and no
pointer is left after the call. A copy at `in.data() + i` goes into or out of part of a
buffer, and Stone cannot see that the bytes from `i` on are inside it.

**Instead:** take the part as a `std::span` of fixed size, and copy it through a local
array. To read or write a word of eight bytes at a time:

```cpp
// before
std::uint64_t load_at(std::span<const std::uint8_t> in, std::size_t i) {
  std::uint64_t w = 0;
  std::memcpy(&w, in.data() + i, sizeof w);
  return w;
}

// after
std::uint64_t load(std::span<const std::uint8_t, 8> part) {
  std::uint8_t a[8] = {};
  for (std::size_t k = 0; k < 8; ++k) a[k] = part[k];
  std::uint64_t w;
  std::memcpy(&w, a, sizeof w);
  return w;
}

void store(std::span<std::uint8_t, 8> part, std::uint64_t w) {
  std::uint8_t a[8] = {};
  std::memcpy(a, &w, sizeof a);
  for (std::size_t k = 0; k < 8; ++k) part[k] = a[k];
}

// in the loop
for (; i + 8 <= n; i += 8) {
  std::uint64_t w = load(in.subspan(i).first<8>());
  store(out.subspan(i).first<8>(), work(w));
}
```

Both are Stone and Silver. With clang and GCC at `-O2`, `load` is a single 8-byte load
and `store` a single 8-byte store, as with the `memcpy` at `in.data() + i`. Silver checks
the bound where the part is taken (`first<8>()`: count <= size()), so the loop states it:
`i + 8 <= n`.

`memcpy` gives the machine's byte order. Where a format fixes one, convert with
`std::byteswap` when `std::endian::native` differs.

**Not a fix:** a raw pointer and a length in place of the `std::span`: Stone does not accept
the pointer arithmetic either ([HLP-SPAN-1](HLP-SPAN-1.md)).

**See also:** [Writing code that Silver can prove](../provable_code.md) section 14.
