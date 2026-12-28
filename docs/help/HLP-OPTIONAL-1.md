# HLP-OPTIONAL-1: a value that may be missing

**When you see it:**

- `not silver: precondition of 'std::optional::operator*': has_value()`
- `not silver: precondition of 'std::optional::operator->': has_value()`
- `not silver: std::optional::value throws std::bad_optional_access: !has_value()`

**Why:** the `std::optional` may be empty at that line, and reading an empty one is an
error. Silver checks every access to the value.

**Instead:** check before reading, or give a value for the missing case. A
`value()` inside a try block with a handler for std::bad_optional_access (or
std::exception) is not a finding: the empty case leaves for the handler.

```cpp
std::optional<std::size_t> find(std::span<const int> a, int x);

// before
int use(const std::array<int, 4>& a, int x) { return a[*find(a, x)]; }

// after: check
int use(const std::array<int, 4>& a, int x) {
  const std::optional<std::size_t> i = find(a, x);
  if (!i) return 0;
  return a[*i];
}

// after: a value for the missing case
int use(const std::array<int, 4>& a, int x) { return a[find(a, x).value_or(0)]; }
```

A function that always needs a value takes `T`; one that copes with a missing value takes
`std::optional<T>`. Then the check happens once, where the value may be missing.

**Not a fix:** going back to a sentinel such as `-1`. The finding does not go away: it
moves to where the value is used (`index < size()` on `a[-1]`) and no longer says why.
`o.value()` is not a check either: it has the same precondition.

**See also:** [quick start](../quick_start.md) section 2.
