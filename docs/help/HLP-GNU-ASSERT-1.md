# HLP-GNU-ASSERT-1: assert in GNU C

**When you see it:**

- `not-stone: loans: cannot follow the loans of StmtExpr, the GNU form of assert`

**Why:** in GNU C (`-std=gnu11`, `-std=gnu23`, the default of gcc and
clang, and of CMake unless `CMAKE_C_EXTENSIONS` is off) glibc writes
`assert(e)` as a statement expression, `({ if (e) ; else __assert_fail(...); })`.
Pork checks standard C, and a statement expression is a GNU extension
that Stone does not follow.

**Instead:** compile as standard C, `-std=c11` or `-std=c23`. Then glibc's
`assert` is an ordinary conditional expression, and Stone treats it as an
assert (STN-20): its condition is checked to be free of side effects, and
Silver proves that it holds.

In CMake:

```cmake
set(CMAKE_C_STANDARD 11)      # or 23
set(CMAKE_C_EXTENSIONS OFF)   # otherwise CMake adds -std=gnu11
```

For one run, without changing the build: `pork --extra-arg=-std=c11 ...`.

**Not a fix:** `-DNDEBUG` for the analysis only. The verdict is then for a
build without the asserts, and the asserts in the real build are not
checked.
