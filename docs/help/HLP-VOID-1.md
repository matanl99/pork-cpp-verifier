# HLP-VOID-1: an untyped pointer (`void*`)

**When you see it:**

- `not-stone: parameter 'a' has type const void *`

The same for a local variable, a return type or an expression of type `void*`, such as an
array passed to `std::qsort`.

**Why:** a `void*` has forgotten what it points to. To use it, the code casts it back
to a typed pointer, and that cast is right only if the object really has that type,
alignment and size and is still alive. Nothing in the type says so. `std::qsort` and
`std::bsearch` hand their comparator two such pointers. `std::malloc` and
`std::realloc` return one to storage with no object in it yet, and `std::realloc` may
move the storage, so every older pointer to it then dangles. Stone would have to carry
the origin, the type and the extent of the storage through every conversion. It rejects
the type instead.

**Instead:** keep the type. A C library call that takes `void*` has a typed standard
counterpart:

```cpp
// before
int by_value(const void* a, const void* b) { ... }
std::qsort(values, n, sizeof values[0], by_value);

// after
void sort_values(std::span<int> values) { std::ranges::sort(values); }
```

- `std::bsearch`: `std::ranges::binary_search` or `std::ranges::lower_bound`.
- `std::malloc`, `std::realloc`, `std::free`: `std::vector<T>` (`resize` in place of
  `realloc`).
- `std::memset(p, 0, n)` through a `void*`: assign the object (`x = {}`), or call
  `std::memset(&x, 0, sizeof x)` on the object itself, as a statement of its own (STN-17).

**Not a fix:** `reinterpret_cast` or a C-style cast in place of the `void*` local.
Stone rejects those casts too.

**Read more:** STN-112 (pointer parameters) and STN-17 in `spec/1_stone.txt`.
