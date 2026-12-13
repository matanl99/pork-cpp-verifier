# HLP-DEPENDS-1: an output depends on more than declared

**When you see it:**

- `not bronze: the result depends on log_level, which PORK_DEPENDS does not allow`
- on stderr: `error: 'ratio' does not meet PORK_DEPENDS: …`, and pork exits with status 1

**Why:** `PORK_DEPENDS` (or `PORK_DEPENDS_RESULT`) states which inputs an output may depend on.
The code reads more than that (BRZ-2, BRZ-6).

**Instead:** remove the dependence if it is a mistake.

```cpp
// before
int ratio(int x, int log_level) {
  PORK_PRE(x > 0);
  PORK_DEPENDS_RESULT(x);
  return 100 / x + log_level;
}

// after
int ratio(int x) {
  PORK_PRE(x > 0);
  PORK_DEPENDS_RESULT(x);
  return 100 / x;
}
```

If the flow is intended, widen the declaration (`PORK_DEPENDS_RESULT(x, log_level)`), and
review that change like any change of a requirement.

**Not a fix:** removing `PORK_DEPENDS` to make the error go away; it is the requirement.

**See also:** BRZ-1, BRZ-2, BRZ-6, [Bronze data flow](../bronze.md),
[quick start](../quick_start.md) section 4.
