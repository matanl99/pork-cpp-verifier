# Tutorial: the levels step by step

This walk-through takes one small file through Stone, Bronze, Silver, Gold
and Diamond, and then shows what Stone does with dangling references. Run
the commands from the Pork repository after [building Pork](../README.md#installation).
Silver and the levels above it need CBMC: see
[Levels and what they need](levels.md).

## Stone and Bronze

Save this as `example.cpp` in the Pork repository:

```cpp
#include <pork/annotations.hpp>

int add(int a, int b) {
  return a + b;
}

int ratio(int x, int log_level) {
  PORK_PRE(x > 0);
  PORK_DEPENDS_RESULT(x);
  return 100 / x;
}
```

```sh
./build/pork example.cpp -- -std=c++20 -Iinclude
./build/pork --silver example.cpp -- -std=c++20 -Iinclude
```

The first command reports:

```
🗿 example.cpp:3:5: add: stone
🥉 example.cpp:7:5: ratio: bronze
🐷 2 functions:
🗿 2 stone
🥉 1 bronze
👺 0 not-stone
```

Both functions are Stone, and the result of `ratio` depends only on `x`, as
`PORK_DEPENDS_RESULT` requires. The second command reports:

```
🗿 example.cpp:3:5: add: stone: not silver (error): arithmetic overflow on signed + in a + b at example.cpp:4
🥈 example.cpp:7:5: ratio: silver
🐷 2 functions:
🗿 2 stone
🥉 1 bronze
🥈 1 silver
👺 0 not-stone
```

The precondition rules out division by zero in `ratio`, but nothing limits
the inputs of `add`. The exit status is still 0: a verdict only fails the
run when the function carries a requirement such as `PORK_STONE` or
`PORK_DEPENDS`.

[Writing code that Silver can prove](provable_code.md) shows how to
write code that Silver proves, and proves fast: contracts, loops and bounds.

## Gold

Silver proves that `ratio` has no runtime error, but not what it returns.
Add a postcondition after `PORK_DEPENDS_RESULT(x);`:

```cpp
  PORK_POST(int r, r >= 1 && r <= 100);
```

and run with `--gold`, which includes Silver:

```sh
./build/pork --gold example.cpp -- -std=c++20 -Iinclude
```

```
🥉 example.cpp:7:5: ratio: bronze: not silver (error): postcondition of 'ratio' at example.cpp:11
```

For `x` above 100 the result is 0, so the promise does not hold; the
finding names the return that breaks it. With
`r >= 0 && r <= 100` it does, and Gold also proves that the postcondition
rules out a result the function could otherwise give. The lines under the
verdict are the witness: for one input, a result the postcondition allows
and another one the function's type would allow without it:

```
🗿 example.cpp:3:5: add: stone: not silver (error): arithmetic overflow on signed + in a + b at example.cpp:4
🥇 example.cpp:7:5: ratio: gold
  POST return values per input: multiple
    x = 1073741824
    log_level = 0
    result 1 = 0
    result 2 = 64
🐷 2 functions:
🗿 2 stone
🥉 1 bronze
🥈 1 silver
🥇 1 gold (1 of them not shown at-most-one)
👺 0 not-stone
```

A postcondition that holds for every result, such as `r == r` or
`r >= 0 || r <= 100`, stays at Silver:
`ratio: silver: not gold: POST excludes no output in the model`. A
reviewer still decides whether the postcondition says what callers need.
[More on Gold](../examples/gold/README.md)

## Diamond

Diamond goes one step further when a function replaces another: a faster
version of a function that is easy to review. Put
`PORK_EQUIVALENT(reference)` before the new function and run with
`--diamond`, which includes Gold. [examples/showcase/diamond.cpp](../examples/showcase/diamond.cpp)
compares two versions of `clamp_byte` without branches:

```
🗿 diamond.cpp:19:5: clamp_byte_mask: stone: not silver (error): PORK_EQUIVALENT: different observable results
    input 0 = -1
    implementation = 255
    reference = 0

  equivalent to clamp_byte [c:@F@clamp_byte#I#] at diamond.cpp:18:1, domain covered, different
💎 diamond.cpp:24:5: clamp_byte_fast: diamond
  equivalent to clamp_byte [c:@F@clamp_byte#I#] at diamond.cpp:23:1, domain covered, equal
```

A difference is an error even with plain `--silver`. Diamond says that the
two functions agree, not that the reference is right: a reviewer still
reads the reference. [More on Diamond](diamond.md)

## A requirement that breaks

Change the return statement in `ratio` to `return 100 / x + log_level;` and
run the first command again:

```
🗿 example.cpp:7:5: ratio: stone: not bronze: the result depends on log_level, which PORK_DEPENDS does not allow [HLP-DEPENDS-1]
```

Pork exits with status 1.

## Dangling references

Stone also stops dangling references and pointers. Save this as
`dangling.cpp`:

```cpp
#include <pork/annotations.hpp>
#include <vector>

int first_then_grow(std::vector<int>& v) {
  const int& first = v[0];
  v.push_back(42);        // may reallocate: first dangles
  return first;
}

int first_then_grow_safe(std::vector<int>& v) {
  PORK_PRE(!v.empty());
  const int first = v[0]; // a copy
  v.push_back(42);
  return first;
}

int read_after_scope(bool c) {
  const int* p = nullptr;
  {
    int x = c ? 1 : 2;
    p = &x;
  }
  return *p;              // x is gone
}
```

```sh
./build/pork --silver dangling.cpp -- -std=c++20 -Iinclude
```

```
👺 dangling.cpp:4:5: first_then_grow: not-stone: loans: changes 'v' while 'first' borrows
     'v[*]' and is used later (changed at line 6, used at line 7)
🥈 dangling.cpp:10:5: first_then_grow_safe: silver (up to 16 elements):
     assuming std::vector size <= 16, std::vector
👺 dangling.cpp:17:5: read_after_scope: not-stone: loans: 'p' borrows 'x', which goes
     out of scope at line 22 while 'p' is used at line 23
🐷 3 functions:
🗿 1 stone
🥉 1 bronze
🥈 1 silver (1 of them only up to a size bound)
👺 2 not-stone
```

The copy in `first_then_grow_safe` borrows nothing, and its precondition
rules out `v[0]` on an empty vector, which Silver found as well.

## Reading the output

The mark first on each line, the summary, and the other lines Pork writes
are described in the reference: [Output](reference.md#output) and
[Marks, summary and progress](reference.md#marks-summary-and-progress).

Flags after `--` apply to the source being analyzed. Use the C++ standard
your source actually builds with. In particular, `PORK_DEPENDS` uses
`__VA_OPT__`, which was standardized in C++20.

## Next

- [Quick start for new code](quick_start.md): the order of work for new
  code.
- [Writing code that Silver can prove](provable_code.md).
- [Proof bounds](reference.md#proof-bounds) and
  [finding a proof bound](reference.md#finding-a-proof-bound), for a Silver
  proof that does not finish.
