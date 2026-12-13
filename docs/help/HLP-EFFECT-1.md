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

**Not a fix:** a trust entry for the function.

**See also:** STN-20, STN-21, [quick start](../quick_start.md) section 3.
