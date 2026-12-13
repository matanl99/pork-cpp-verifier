# HLP-UARRAY-1: an array in a std::unique_ptr

**When you see it:**

- `not silver: precondition of 'std::unique_ptr<T[]>::operator[]': get() != nullptr`
- `not silver: precondition of 'std::unique_ptr<T[]>::operator[]': index < number of elements`

**Why:** `std::unique_ptr<T[]>` owns an array but does not know how many elements it has.
`buf[i]` is only correct when `buf` holds an array and `i` is less than the `n` it was
made with. Silver keeps track of `n` from `std::make_unique<T[]>(n)` to each `buf[i]` (SLV-146).
A function that gets the array from its caller has no `n` to check against, and no
precondition can name it.

**Instead:** in the function that makes the array, check `i` against the `n` you passed. When
the array goes to another function or into a class, use a type that knows its size:
`std::vector<T>` to own the elements, `std::span<T>` to pass them on.

```cpp
// before
struct Samples {
  std::unique_ptr<int[]> data;
  std::size_t count = 0;
  int at(std::size_t i) const {
    PORK_PRE(i < count);
    return data[i];
  }
};

// after
struct Samples {
  std::vector<int> data;
  int at(std::size_t i) const {
    PORK_PRE(i < data.size());
    return data[i];
  }
};
```

A function that only reads the elements takes `std::span<const int>`.

**Not a fix:** `if (!data) return 0;` before `data[i]`. It removes the first finding but not
the second: `count` and the array's length are two separate things, and nothing in the type ties
them together.

**See also:** SLV-146, [HLP-SPAN-1](HLP-SPAN-1.md), [HLP-OWN-1](HLP-OWN-1.md).
