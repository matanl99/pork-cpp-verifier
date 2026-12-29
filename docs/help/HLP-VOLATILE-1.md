# HLP-VOLATILE-1: a `volatile` object

**When you see it:**

- `not-stone: local variable 'sink' has type volatile int`

The same for `const volatile`, for a parameter (also a pointer or reference to a volatile
type), for an expression of a volatile type (often a global flag or
a benchmark sink), and for a `volatile` member function.

**Why:** every read and write of a volatile object is an observable effect of the
program, just like output ([intro.abstract]/6). It has to happen, as often as written
and in that order. Stone reports what a function does that leaves it: output, input,
the functions it trusts. A volatile access is an effect that Stone does not report.
A caller, a contract or a higher level that took such a function for one without
effects would be wrong. A volatile global is worse. It is not synchronisation:
two threads that touch it without a lock or an atomic are a data race, which is
undefined ([intro.races]). Stone rejects volatile types (STN-3) instead of tracking
these effects.

**Instead:** say what the volatile was for.

- A result that must not be optimised away (a benchmark sink): return it, or print it.
  The value then leaves the function, and nothing can remove the work.
- A flag between threads: `std::atomic<bool>` or a `std::stop_token`, outside the
  Stone code (STN-169).
- A flag set by a signal handler: `volatile std::sig_atomic_t` stays outside the Stone
  code. STN-169 does not check handlers.

```cpp
// before
int last_index_kept(int n) {
  volatile int sink = 0;
  for (int i = 0; i < n; ++i) sink = i;
  return n;
}

// after
int last_index(int n) {
  int last = 0;
  for (int i = 0; i < n; ++i) last = i;
  return last;
}
```

**Not a fix:** `const volatile`, or casting the volatile away (`const_cast`). An access
through a non-volatile glvalue to a volatile object is undefined ([dcl.type.cv]/5).

**Read more:** STN-3 (non-value types) and STN-169 (threads) in `spec/1_stone.txt`.
