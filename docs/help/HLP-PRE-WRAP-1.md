# HLP-PRE-WRAP-1: a precondition that wraps around

**When you see it:**

- `not silver: … (with PORK_PRE(off <= s.size() && s.size() - off >= len) in place of off + len
  <= s.size(), which wraps around, the proof holds)`

**Why:** with unsigned values, `off + len <= s.size()` also holds when `off + len` wraps around
past the largest value to a small one: `off` near `SIZE_MAX` and `len` small. The
precondition then lets in an `off` far outside the span, and the finding is real (SLV-136).
pork has proved the function again with the form named in the reason, and it holds.

**Instead:** write the bound so that nothing wraps: first that the start is inside, then that
what is left is long enough.

```cpp
// before
int last_of(std::span<const int> s, std::size_t off, std::size_t len) {
  PORK_PRE(len > 0 && off + len <= s.size());
  return s[off + len - 1];
}

// after
int last_of(std::span<const int> s, std::size_t off, std::size_t len) {
  PORK_PRE(len > 0 && off <= s.size() && s.size() - off >= len);
  return s[off + len - 1];
}
```

The callers need no change: every `off` and `len` that met the old precondition without
wrapping meets the new one.

**Not a fix:** an upper bound on `off` that the callers cannot meet; a signed type for `off`
(the addition's overflow is then a finding of its own).

**See also:** SLV-136, SLV-133 (the same kind of tip for a divisor),
[Writing code that Silver can prove](../provable_code.md) section 15.
