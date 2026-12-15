# Quick start: writing new code for Stone, Bronze and Silver

This page is for a person or an AI assistant who is about to write new C++
code that Pork shall check. It gives the order of work that has been the
fastest way to reach all three levels.

Two other ways work less well:

- **Writing the program first and adding Pork afterwards** gives Stone at a
  modest cost: mostly moving references out of fields and splitting
  statements. Silver afterwards is slow, and the result is often slow too.
  Code bent to fit the prover after the fact tends to take forms the prover
  likes but the processor does not, for example a loop that does fixed work
  where it should stop early.
- **Reading every rule first** costs a lot of reading. Most of it is about
  forms a new program never uses.

What works: write with Pork from the first function, follow the short lists
below, and look up a rule only when a verdict names it. The details are in
[Writing code that Silver can prove](provable_code.md). Read that page once
before the first loop that matters for speed.

## 1. Set up the check before writing code

Pork reads a compilation database. For a CMake project:

```sh
cmake -S . -B build -G Ninja -DCMAKE_EXPORT_COMPILE_COMMANDS=ON
pork -p build src/*.cpp              # Stone and Bronze
pork -p build --silver src/*.cpp     # also Silver
```

Put the command in a small script and run it after every function, not after
every file. Silver runs CBMC and ESBMC, and these can use a lot of memory.
Run them with a memory cap, for example
`systemd-run --user --scope -p MemoryMax=12G`, and with
`--silver-memory=<MiB>` per proof. To check one function alone, use
`--silver-function=<name>`.

Each function gets one line in the output:

```
src/coder.cpp:41:6: put_symbol: silver: assuming std::span
src/coder.cpp:58:6: encode: stone: not silver: precondition of 'put_symbol'
```

The level that was reached comes first. The level that was not reached comes
after `not`, followed by the reason. `assuming` lists what the verdict takes
on trust, mostly std types from the built-in trust list. A reason that
names a rule (`STN-62`, `SLV-125`) points to `spec/1_stone.txt`,
`spec/2_silver.txt` or `spec/3_bronze.txt`. Look the rule up there.

## 2. Decide the shape before the first function

- **A core and an edge.** Put the computation in functions that get
  everything as parameters and return or write their results: no I/O, no
  globals, and no allocation that depends on the size of the input. That
  core is what becomes Silver. File reading, the command line and buffer
  allocation go in a thin edge layer that only needs to be Stone, or not
  even that.
- **Plain value types.** Structs of integers, floats, enums, `std::array`
  and std containers. No virtual functions in the core, no raw owning
  pointers, no unions.
- **Fixed sizes where the problem has them.** A table of 256 entries is a
  `std::array<T, 256>`, not a vector. A fixed size keeps proofs small.
- **A value that may be missing is `std::optional<T>`, not a sentinel.** A
  `-1` or `0` for "not found" looks like a real value: Silver then reports
  the error where the value is used, such as an index out of range, far from
  where it came from. With `std::optional` the signature says where a value
  may be missing, and Silver reports every `*o`, `o->` and `o.value()`
  without a check as `has_value()` at that line
  ([HLP-OPTIONAL-1](help/HLP-OPTIONAL-1.md)).
- **Large inputs as `std::span<const std::uint8_t>`.** A span that the hot
  loop takes in parts is proved for every size. A vector is proved only up
  to `--vector-bound` (provable_code.md, "What does not help yet").

## 3. Stone from the first line

Stone is an allowlist, so anything the rules do not allow is rejected. In
practice, new code stays Stone if it follows these rules:

- **No mutable globals.** Constants (`constexpr`, `const` with a constant
  initializer) are fine. State goes in as parameters.
- **A reference field is a loan.** A class that stores a `T&` to a value type
  (`Recorder(std::vector<int>& out) : out_(out) {}`) can be a local: it holds
  the loan of what it refers to, and the loan model follows it. A reference to
  a port or a stream as a field cannot: pass that to each call instead.
- **Side effects as statements.** `x = f(y);`, `v.push_back(a);` and
  `buf[n++] = x;` with a local counter are fine. An expression that changes a
  variable and also reads it again (`v[i] = i++`, `i++ + i`), or a call that
  changes its argument inside a larger expression (`bump(m) + i++`), is
  rejected. When in doubt, split it into two statements.
- **Never pass the same object twice when one of the two is written.**
  `copy_into(buf, buf)` and `update(s, s.items[0])` are rejected, because the
  callee might see one object through two names.
- **Initialize every variable where it is declared.**
- **Ownership with `std::unique_ptr` and `std::make_unique`, and std
  containers.** No `new` or `delete`.
- **Use the std library freely.** The common containers, algorithms,
  `<cmath>`, streams and `<chrono>` are in the built-in trust list and show
  up under `assuming`.

Mark the functions that must stay Stone with `PORK_STONE` (from
`<pork/annotations.hpp>`). Pork then exits with status 1 if one of them falls
below Stone, so the requirement can be enforced in CI.

## 4. Bronze where data flow matters

Bronze checks a declared data flow. It costs one line when the function is
written:

```cpp
int price(const Order& o, int discount, int log_level) {
  PORK_DEPENDS_RESULT(o, discount);   // log_level must not affect the result
  ...
}
```

`PORK_DEPENDS(out, a, b)` says the same about an output parameter. Add it
where a mix-up would be a real bug: secrets, units, a parameter that is only
for logging. A function without these lines is Bronze as soon as it is
Stone. A broken flow requirement takes Silver away as well, because the
levels are cumulative.

## 5. Silver while writing, leaves first

Write the contract together with the function, starting from the functions
that call nothing:

```cpp
std::uint32_t word_at(std::span<const std::uint8_t> in, std::size_t k) {
  PORK_PRE(k <= in.size() && in.size() - k >= 4);
  PORK_POST(std::uint32_t, true);
  ...
}
```

1. **Every function that is called gets `PORK_PRE` and `PORK_POST`.** A
   caller only knows what the contract says, never the body. That includes
   what stays the same: `PORK_UNCHANGED(v.size())`, or `PORK_OLD(e)` in
   `PORK_POST` for how a value changed.
2. **Preconditions that cannot wrap.** Write `k <= n && n - k >= 4`, not
   `k + 4 <= n`.
3. **Hot loops in induction form.** Each round is one call of a step
   function, and the loop stops with `break` when the step returns false:

   ```cpp
   for (std::size_t k = 0; k + 4 <= in.size(); k += 4)
     if (!step(k, in.subspan(k).first<4>(), state)) break;
   ```

   The step's precondition is the loop invariant. Its postcondition says how
   far the state has moved in terms of `k`, so that it gives the
   precondition for the next round. See provable_code.md, section 12.
4. **One loop per function.** A loop body that computes something goes into
   its own function with a contract.
5. **Cheap contracts.** Compare with constants. Use shifts rather than
   products of two variables. No guards against unsigned wraparound: it is
   defined, and Silver does not report it.
6. **Run `--silver` after each function.** A finding usually names a line
   and a check (`index < size()`, `arithmetic overflow`, `precondition of
   'f'`). A timeout means the function is too large for the prover, not that
   it is wrong. Split it before raising any limit.

## 6. When a verdict says no

For the common verdicts, the [help entries](help/README.md) show what to
write instead, with code before and after.

- **Fix the code or the contract, never the check.** Do not add trust
  entries to silence a finding. Do not add a `PORK_PRE` that the caller
  cannot meet. Do not remove `PORK_STONE` or `PORK_DEPENDS`. Do not raise
  `--unwind`, `--vector-bound` or the timeouts without asking. Each of these
  turns a finding into an unstated assumption.
- **A verdict names the first finding of a proof.** `(+2 more)` counts
  the others; `--silver-findings=all` lists each on a line of its own under
  the verdict. Fix them together: a precondition that rules out one often
  rules out the next.
- **A finding in a caller may come from a weak contract in the callee.**
  `precondition of 'f'` after a call of `g` usually means that `g`'s
  postcondition says too little. Strengthen it there.
- **`relies on the unproven postcondition of 'f'`** means: fix `f` first.
- **Lengths and offsets from the input are checked at both ends.** A
  length that is only checked from above lets a negative value through
  ([provable_code.md, section 16](provable_code.md#16-lengths-from-data-you-do-not-trust)).
- **A real error is a real error.** Unproved preconditions with wraparound,
  overflow on `a + b` and an index one past the end have all been found this
  way in code that passed its tests.

## 7. Speed

Silver does not have to cost speed. A Huffman coder written in this order
ran as fast as an unproved version of the same algorithm, and faster with
clang. The cost appears when the code is bent to fit the prover after the
fact. Keep the plain version of each hot loop. Measure the provable one
against it, and treat any remaining difference as a decision, not an
accident (provable_code.md, section 14).

## 8. What the levels promise

- **Stone:** the function stays within the analysable subset: no hidden
  state, no aliasing that cannot be seen, no reads of uninitialized values,
  no lifetime errors.
- **Bronze:** the declared data flow holds.
- **Silver:** no run-time errors (overflow, out-of-bounds access, division
  by zero, broken contracts) for inputs that meet the preconditions, under
  the assumptions in the verdict.

None of them says that the function computes the right thing. Tests are
still needed.
