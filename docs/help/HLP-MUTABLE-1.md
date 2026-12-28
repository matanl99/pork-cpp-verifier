# HLP-MUTABLE-1: a lambda that keeps state between calls

**When you see it:**

- `not-stone: mutable lambda (state between calls)`
- `not-stone: mutable lambda converted to std::function: its state would change through a const call operator (STN-199)`

**Why:** a `mutable` lambda changes its own copies of what it captures each time it is
called. Stone reads `const` as "does not change": a call through a `const` object, a
`const&` parameter or a `std::function` (whose call operator is `const`,
[func.wrap.func.inv]) would change the object all the same. Copies of the lambda also
keep separate states, so which copy is called decides the result. As a comparator
(`std::sort`), state that changes the answer breaks the strict weak ordering, and
the sort is undefined.

For a counter that belongs to a generator, Stone accepts a mutable lambda
passed directly to the sequential `std::generate` or `std::generate_n` call.

```cpp
std::generate_n(out.begin(), count, [next = 1u]() mutable { return next++; });
```

All captures must be owned copies. A reference, a borrowed view, a policy
overload or another algorithm falls outside this exception (STN-40).
Algorithms may copy a generator. If one shared sequence is essential, use
an explicit loop.

**Instead:** keep the state where it can be seen. Either in a local that the lambda
captures by reference, or in a small class whose member function is not `const`.

```cpp
// before
std::function<long()> make_counter() {
  long n = 0;
  return [n]() mutable { return ++n; };
}

// after: the state in a local, captured by reference (the lambda lives no
// longer than n, and the loan model checks it)
long count_three() {
  long n = 0;
  std::function<long()> next = [&n] {
    ++n;
    return n;
  };
  next();
  next();
  return next();
}

// after: a class; the write is a non-const member function
struct Counter {
  long n = 0;
  long next() {
    ++n;
    return n;
  }
};
```

Both are Stone.

**Not a fix:** a `const_cast` or a `mutable` field in a class of your own: the change
through a `const` object is the same.

**See also:** STN-40, STN-199, STN-202.
