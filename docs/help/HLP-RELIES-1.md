# HLP-RELIES-1: a caller relies on an unproven postcondition

**When you see it:**

- `not silver: relies on the unproven postcondition of 'clamp'`

**Why:** the caller's proof uses the postcondition of `clamp` (SLV-18). The postcondition is
not proved, so the caller's proof does not hold either. The function named has its own
verdict, which says why.

**Instead:** fix the called function first: make its body meet its postcondition, or make the
postcondition say what the body does.

```cpp
// before: the body returns up to 1000
int clamp(int x) {
  PORK_PRE(x >= 0 && x <= 1000);
  PORK_POST(int r, r >= 0 && r <= 100);
  return x;
}

// after
int clamp(int x) {
  PORK_PRE(x >= 0 && x <= 1000);
  PORK_POST(int r, r >= 0 && r <= 100);
  return x > 100 ? 100 : x;
}
```

The caller then becomes Silver without a change. When several functions name the same
function here, start with that one: they follow together.

**Not a fix:** a weaker postcondition that the caller can no longer use; a trust entry for
the called function.

**See also:** SLV-18, [Writing code that Silver can prove](../provable_code.md) section 3 and
[one expensive operation per function](../provable_code.md#one-expensive-operation-per-function).
