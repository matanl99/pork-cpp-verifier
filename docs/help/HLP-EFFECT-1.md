# HLP-EFFECT-1: a change inside an expression

**When you see it:**

- `not-stone: side effect inside expression: ++ ('i' also occurs elsewhere in the expression)`
- `not-stone: side effect inside expression: … (only a local variable or value parameter of
  arithmetic type may change inside an expression; …)`

**Why:** when a variable is changed and read in the same expression, the order is easy to get
wrong, and some forms are undefined behaviour (STN-20).

**Instead:** split it into statements.

```cpp
// before
v[i] = i++;

// after
v[i] = i;
i += 1;
```

`buf[n++] = x;` is allowed: the counter is a local that occurs once in the expression.

## Erase-remove (STN-85)

In `v.erase(std::remove(v.begin(), v.end(), x))` the algorithm returns the
new logical end. The one-argument erase removes just one element and is
invalid if the iterator equals `v.end()`. Pass the end of the same container
as the second argument. Stone recognizes the full range.

```cpp
v.erase(std::remove(v.begin(), v.end(), x), v.end());
// Equivalent C++20 alternative
std::erase(v, x);
```

For a predicate use `std::erase_if(v, pred)`. For adjacent duplicates use
`v.erase(std::unique(v.begin(), v.end()), v.end())`.

**Not a fix:** a trust entry for the function.

**See also:** STN-20, STN-21, [quick start](../quick_start.md) section 3.
