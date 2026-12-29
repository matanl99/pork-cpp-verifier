# HLP-MBSTATE-1: a multibyte conversion state (`std::mbstate_t`)

**When you see it:**

- `not-stone: local variable … has type std::mbstate_t (__mbstate_t, which holds a union …)`

The same for a parameter of that type, a reference or a pointer to it, and for
`expression of type mbstate_t *`, the null
state that `std::mbrlen(s, n, nullptr)` passes.

**Why:** `std::mbstate_t` is the hidden state of `std::mbrtowc`, `std::wcrtomb`,
`std::mbrtoc32` and the other restartable conversions. Its layout belongs to the C
library, and in glibc it holds a union. A state that one of these functions has changed
may be used only with the same character sequence, in the same direction and under the
same `LC_CTYPE` locale. Anything else is undefined (C 7.29.6/3). Stone does not follow
which sequence a state belongs to. With a null state argument, the function uses a
static state of its own, which every caller and thread shares. Every conversion also
takes a raw pointer and a length rather than a `std::span`. Stone rejects the type
rather than model it.

**Instead:** decode the text yourself over a `std::string_view` or a
`std::span<const char>`, without a conversion state. UTF-8 is defined by its bytes, so
the result also no longer depends on the locale:

```cpp
// before
std::mbstate_t state{};
std::size_t n = std::mbrlen(text.data(), text.size(), &state);

// after: count UTF-8 code points, one per byte that is not a continuation byte
int code_points(std::string_view text) {
  int n = 0;
  for (char c : text)
    if ((static_cast<unsigned char>(c) & 0xC0) != 0x80) ++n;
  return n;
}
```

**Not a fix:** passing `nullptr` for the state. The function then uses its own hidden
static state, which is shared and is not thread-safe ([c.mb.wcs]).

**Read more:** STN-2 (value types) in `spec/1_stone.txt`.
