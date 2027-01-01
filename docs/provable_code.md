# Writing code that Silver can prove

Silver hands each Stone function, with everything it calls, to a bounded model
checker (CBMC or ESBMC). The checker unrolls loops up to `--unwind` iterations
(a loop in the forms of sections 12 and 13 is proved without unrolling) and
turns the program into one formula. Arithmetic, especially floating point,
is encoded bit by bit, so the cost of that formula depends on how the code is
written, not just on what it computes. Two functions that do the same thing can
differ by minutes in proof time, or one can run out of memory.

For the order of work when writing new code, start with
[the quick start](quick_start.md). This page lists what has worked on real
code, most effective first. The
advice comes from making the loops in the simulation core of a rugby game
provable (an unpublished project):
the game moves its players and the ball forward one tick at a time.

The opening measurements use a small example written in the same
shape, [corpus/175_silver_loop_bodies.cpp](../corpus/175_silver_loop_bodies.cpp):
a ball with a position `x` on the field and a speed `v`. `tick` advances it one
tick; `run` plays 60 ticks.

## 1. Put a contract on every function that is called

A caller whose callee has a proved `PORK_POST` uses the postcondition instead of
the body (SLV-4, SLV-18). The callee is proved once, and every call costs one
assumption. Without a contract, the callee's whole body is inlined at each
call, and the formula grows with every level of the call tree.

```cpp
Ball tick(Ball b) {
  PORK_PRE(b.x >= -1000.0F && b.x <= 1000.0F && b.v >= -10.0F && b.v <= 10.0F);
  PORK_POST(Ball r, r.x >= -1000.0F && r.x <= 1000.0F && r.v >= -10.0F && r.v <= 10.0F);
  ...
}
```

Start at the leaves. A function high in the call tree usually becomes provable
only once everything below it has a contract.

## 2. One loop per function, with an expensive loop body in its own function

Each iteration of a loop is a copy of its body in the formula. If the body
does floating-point work, extract it into a function with a contract:

```cpp
Ball run(Ball b) {
  PORK_PRE(...);
  for (int t = 0; t < 60; ++t) b = tick(b);  // 60 assumptions
  return b;
}
```

The same loop with `tick`'s body written directly inside it, measured with CBMC
and CaDiCaL:

| iterations | 2 | 4 | 8 | 16 | 32 | 60 |
|---|---|---|---|---|---|---|
| body inline | 1.2 s | 2.7 s | 10 s | 24 s | 166 s | > 300 s |
| body as `tick` with contract | | | | | | 0.9 s |

When the postcondition repeats the precondition, as above, the next iteration
can call the function again: the contract is a loop invariant written as a
function.

### Why the difference is so large

The checker unrolls the loop and turns the program into one formula over bits.
Each floating-point `*`, `/` and `+` becomes a circuit, and each check
(overflow, NaN, division by zero, a precondition) becomes a question: is there
an input that makes it false?

With the body inline, the overflow check in iteration 30 depends on the value
computed in iteration 29, which depends on 28, and so on back to the input. Every
value stays small (the clamp on `x`, the damping of `v`), but the solver has no
notion of ranges: it has
to rule out counterexamples through the whole chain of circuits. Each extra
iteration makes every later check harder, which is why the time grows faster
than the number of iterations.

With the contract, the call is replaced by: check the precondition, take an
arbitrary result, assume the postcondition. The generated C for the call is,
in essence:

```c
struct Ball f_tick(struct Ball b) {
  __CPROVER_assert(b.x >= -1000 && b.x <= 1000 && b.v >= -10 && b.v <= 10, "precondition of 'tick'");
  struct Ball pork_result = __VERIFIER_nondet_pork_struct_Ball();   // any value
  __CPROVER_assume(pork_result.x >= -1000 && pork_result.x <= 1000 && ...);
  return pork_result;
}
```

`run` then contains no floating-point arithmetic, only comparisons with
constants, and the precondition check in iteration 30 follows from what was
assumed one step back. `tick` itself is proved once, as a single body with
bounded inputs. CBMC's own statistics for the three proofs:

| proof | checks | variables | clauses | solver time |
|---|---|---|---|---|
| body inline, 16 iterations | 128 | 150,412 | 649,965 | 30.3 s |
| `run` with contract, 60 iterations | 60 | 47,623 | 119,453 | 0.15 s |
| `tick` alone | 9 | 10,420 | 42,482 | 0.05 s |

The formula per iteration is about 20 times smaller (2,000 clauses per call
against 41,000 per inline iteration), but most of the difference in time comes
from how far back each check has to reason.

This is sound: `tick` is proved for every input that satisfies its
precondition, so each real result is one of the values `pork_result` can take,
and the proof of `run` covers the real program (SLV-18). The cost is
information: `run` knows only that the result is within the ranges. That is
enough to rule out runtime errors here, but a claim such as "x increases on
every iteration" could not be proved, because the contract does not say it.
This loop is still unrolled: 600 iterations would be 600 cheap steps. A loop
over a container in the form of section 12 is proved by induction instead,
for any number of rounds.

A function with two loops pays for both in one formula. Split it so that each
proof contains one loop.

### The same one level up: a long loop in chunks

Extracting the body is not enough when every call returns a large state. Each
contract call gives a new arbitrary value for everything the callee may change,
and checks and assumes the type invariants of all of it. In the rugby game a
turn is 120 ticks, and each `advance(world)` returns a whole new `World` (up to
16 players in the model, the ball, the referee's whistle). With 120 calls in one proof the
checker ran out of memory, with or without a constant loop bound.

Running the turn in chunks fixes it: a function `run_ticks` with the same
contract as `advance` does 12 ticks, and the turn calls it 10 times. Each proof
then carries 10 or 12 calls instead of 120, and simulating the turn becomes
Silver (recording the players' paths on the way does not yet, see below).

### One expensive operation per function

When a proof times out, isolate the expensive step and give it a contract
that states what the caller needs. The caller can then use the result
range without repeating the calculation in its own proof. This often
helps with floating-point division and `hypot`, integer division or
remainder with a variable divisor, products of two input values and loops
that accumulate a result. Counting operators alone cannot tell you which
part of a proof is expensive.

**Scaling two coordinates.** A velocity calculation computed the distance
to a target, checked that it exceeded a small positive threshold, then
returned both coordinates scaled by `speed / length`. Its postcondition
bounded each result by twice the speed. With CBMC and a 10 s limit the
combined proof timed out. In a scratch copy, removing just the
postcondition let the run-time checks pass. That experiment asks a weaker
question. Restore the postcondition before using the result.

Keep the distance calculation and zero check in the caller. Replace
`return {x * (speed / length), y * (speed / length)};` with two calls.

```cpp
float scaled_part(float x, float length, float speed) {
  PORK_PRE(length > 0.001F && length <= 2.0e6F && x >= -length && x <= length &&
           speed >= 0.0F && speed <= 20.0F);
  PORK_POST(float r, r >= -2.0F * speed && r <= 2.0F * speed);
  return x * (speed / length);
}

// In the caller, after establishing the helper's preconditions
return {scaled_part(x, length, speed), scaled_part(y, length, speed)};
```

The helper and the original velocity calculation with both calls reached
Silver at 10 s. In the same experiment a helper for both coordinates timed
out. The important relation is that the magnitude of each coordinate is at
most the distance. Check that the caller can establish it for the actual
floating-point implementation.

**Reading decimal digits.** A parser that looked up a field in a map,
handled a sign, accumulated digits and built error messages in one
function timed out. Move just the digit loop into a helper taking a
`std::string_view`. Keep the lookup and error messages in the caller.

```cpp
// Before calling magnitude, strip any sign and reject more than 18 digits.
const auto value = magnitude(digits);
if (value < 0) return invalid_field(key);
return negative ? -value : value;
```

The helper checks every character before computing
`value = value * 10 + (c - '0');`. Even 18 nines fit in a signed 64-bit
integer. The extracted loop with `PORK_PRE(s.size() <= 18)` reached
`silver (up to 16 elements)` at the default size bound and Silver with
`--vector-bound=18`. No loop invariant was required. This measurement
covers the helper alone. The caller still needs its own proof.

**Multiplying in halves.** A function that multiplies two 16-bit values in
parts and checks the result against `static_cast<unsigned>(x) * y` timed
out at 10 s. Keep the product check. If a partial proof is useful, add
`PORK_PROVED_FOR(y <= 10)` to the function. The restricted check passed
in the measured case. This leaves larger values unproved. Use
`PORK_PRE(y <= 10)` only if that is a real requirement on callers.

**State what the helper guarantees.** A contract on a rounded intermediate
value is hard for the caller to meet. Moving a coordinate part of the way
towards a target was first split like this:

```cpp
float between_strict(float from, float step, float part) {
  PORK_PRE(from >= -1.0e4F && from <= 1.0e4F && part >= 0.0F && part < 1.0F);
  PORK_PRE(from + step >= -1.0e4F && from + step <= 1.0e4F);
  ...
  return from + step * part;
}

return between_strict(from, to - from, part);  // precondition of 'between_strict'
```

The call fails although `from` and `to` are both within the limit: the
caller passes `to - from`, which is rounded, and `from + (to - from)` can
land one unit in the last place outside. Pork reported `from = 7647.99902`
and `to = -1.0E+4`. The code was not wrong. The contract asked for more
than the calculation needs. Give the helper the values the guarantee is
about and let it compute the difference itself:

```cpp
float between(float from, float to, float part) {
  PORK_PRE(from >= -1.0e4F && from <= 1.0e4F && to >= -1.0e4F && to <= 1.0e4F &&
           part >= 0.0F && part < 1.0F);
  PORK_POST(float r, r >= -1.0e4F && r <= 1.0e4F);
  return from + (to - from) * part;
}
```

When a call fails a helper's precondition, check the contract before you
change the code. A precondition on the original inputs is one the caller
can show. The [example](../examples/guaranteed_contract.cpp) has the
division in a helper of its own (`fraction`, with a result in `[0, 1)`)
and a caller that uses both.

**The cost moves, it does not vanish.** In that example the caller was
proved in under a second, and each helper took about 15 s of solver time,
more than the default limit of 10 s:

```sh
./build/release/pork --silver --silver-timeout=30 examples/guaranteed_contract.cpp -- -std=c++23 -Iinclude
```

The gain is that the expensive question is asked once, not in every
function that uses the result, and that a timeout now names the one
operation that is hard. Prove such a helper once with a higher
`--silver-timeout`; the saved answer is reused while the helper is
unchanged.

**Start where a chain hangs.** When several functions have the reason
`relies on the unproven postcondition of 'f'` with the same `f`, work on
`f` first. In the measured project one such function held seven others back:
they all became Silver in the run where it did, without a change of their
own.

**What it costs at run time: measure it.** In an ordinary build `PORK_PRE`
is an unevaluated `sizeof` and `PORK_POST` a lambda that is never called.
Whether the helper costs a call depends on the compiler, its options and
the code around it. For the
example, clang 23.1 and GCC 16.2 with `-O2` and `-O3` emitted one function,
`toward`, with no call in it; with `-O0` both kept `fraction` and `between`
as functions of their own. The helpers there are in an unnamed namespace
in the same file. A helper defined in another source file was not
measured; it is normally a real call unless the program is built with
link-time optimization. The `inline` keyword is a separate matter: a
helper in a header needs it for the one-definition rule (without it, two
source files that include the header fail to link), and it does not
decide whether the compiler inlines the call.

To see what your compiler does, list the functions in the object file:

```sh
c++ -std=c++23 -O2 -Iinclude -c examples/guaranteed_contract.cpp -o /tmp/example.o && nm -C /tmp/example.o
```

The helper performs the same operations in the same order as the
unsplit code. Whether the results are identical bit for bit, and whether
the split changes the running time of your program, was not measured:
check both where they matter. Options such as `-ffast-math` let a
compiler reorder floating-point code in either form.

Try the [standalone examples](../examples/one_operation.cpp) from the
repository root. Times and the ranges a solver can prove vary by machine.

```sh
./build/release/pork --silver examples/one_operation.cpp -- -std=c++23 -Iinclude
./build/release/pork --silver --vector-bound=18 examples/one_operation.cpp -- -std=c++23 -Iinclude
```

## 3. Postconditions that can actually be proved

Every call of a contracted function gives a new, arbitrary result that only
satisfies the postcondition. A relation between two results is lost. If a check
compares `reach` with `speed * t` and the speed comes from a different function,
the prover sees two unrelated numbers. Compute related values in the same
function, from the same inputs, and let the postcondition state the relation
the caller needs.

A postcondition that states only a range is easy to prove, but `return 0;`
may also satisfy it. Silver proves the absence of runtime errors and the
contracts you write, not that the function does what its name says. State the
relation between the result and the inputs when it matters.

## 4. Constant loop bounds

A bound that is a function result is only known through its postcondition:

```cpp
int ticks() { PORK_POST(int r, r >= 1 && r <= 600); return 84; }
for (int t = 0; t < ticks(); ++t) ...   // the prover must allow 600 iterations
```

Use a `constexpr` constant instead. The loop then runs exactly 84 times, and
`--unwind` must cover 84, not 600.

When the inputs determine when the loop finishes but the algorithm gives a
fixed maximum, put the maximum in the loop header and keep the original
stop condition as a `break`. In one comparison, the input-dependent forms
of Euclid's algorithm and a binary search over 1024 elements hit the time
limit. With caps of 48 and 11 rounds respectively and early exits, Eva
proved both. See the [Euclid example](help/HLP-TIMEOUT-2.md).

The input range stays the same. Silver
checks the bounded loop as written. Establish separately that the cap is
enough if the result depends on reaching the original exit condition.

## 5. Bound the inputs

A loop over a `std::vector` parameter runs up to `--vector-bound` +
`--vector-growth` times (pork adds `i < N + G` to the loop; inputs have at most
N elements, and a function may grow a vector by G more). Over other inputs it is unrolled up to `--unwind`.
A precondition that bounds the input, for example
`PORK_PRE(commands.size() <= 16)`, keeps the unrolling small and also states
the limit the caller has to respect.

The bound does not apply to an induction loop over parts of a `std::span`
(section 12): such a span has any size, and the verdict says
`assuming std::span size <= PTRDIFF_MAX / element size` instead of a small
bound. Section 15 lists which buffers are proved for every size today.

## 6. Bounds the prover cannot see: contract first, guard last

Sometimes a proof fails because a bound that holds is not visible to the
prover. The usual reason is a contract: a callee's postcondition that says
less than the caller needs (a `length` whose contract has no useful upper
limit). In order of preference:

1. **Try without anything first.** If the bound follows from the
   preconditions, the prover derives it. In
   [corpus 175](../corpus/175_silver_loop_bodies.cpp), `|v| <= 9.9` follows
   from the bounds on `b`, and `tick` proves just as fast with and without a
   `std::clamp` on `v` (0.9 s either way).
2. **Strengthen the contract that lost the bound.** Put the bound in the
   postcondition of the function that computes the value. It costs only proof
   time, nothing at run time, and every caller gets it.
3. **`assert` when the bound should follow but you want it stated.** Silver
   proves it, and with `NDEBUG` it is gone at run time. It does not help when
   the prover cannot derive the bound: then the assert itself fails.
4. **A guard, as a last resort.** `std::clamp` on the value, or
   `if (!q.valid()) return std::nullopt;` after a rounding step, gives the
   prover a bound it has no way to derive. It never changes a value at run
   time, but it is not free: it adds instructions on the critical path.

What such a guard cost on `tick` (`-O2`, the same loop with and without a clamp
on `v` that never fires), in the two ways a game runs a step function: one
object followed through its ticks, and many objects moved one tick at a time:

| | clang | gcc |
|---|---|---|
| one object, 60 ticks in a row: each tick waits for the previous (per tick) | 5.64 → 6.04 ns (+7 %) | 5.48 → 6.36 ns (+16 %) |
| 4096 objects moved together, each tick independent and vectorized (per object and tick) | 0.85 → 1.00 ns (+18 %) | 0.47 → 0.69 ns (+47 %) |

Both compilers generate the clamp without branches (`minss`/`maxss`, or
compare and blend), so the cost is a few instructions, not mispredictions. In
most code that is negligible; in a hot loop it is measurable, and it is paid
on every run for the sake of the proof. Prefer 2 when the code is hot.

**A bound through a product and a quotient.** Some bounds follow from the
preconditions and still get no answer. A share of an amount, with 16-bit
inputs:

```cpp
std::uint32_t share_proved(std::uint16_t amount, std::uint16_t part, std::uint16_t whole) {
  PORK_PRE(whole > 0 && part <= whole);
  PORK_POST(std::uint32_t r, r <= amount);
  return static_cast<std::uint32_t>(amount) * part / whole;
}
```

The result is at most `amount` because `part <= whole`, but that is a fact
about a product and a quotient together, and the provers work on the bits
of each. Measured on one machine: no answer within 60 s from CBMC with
CaDiCaL, from CBMC with Bitwuzla, or from ESBMC, and none within 10 s with
Z3. Without the postcondition the function was Silver in 2 s, and with
8-bit inputs the original form was Silver in 6 s. With a guard the promise
follows from one comparison, and the function was Silver in 2 s:

```cpp
  const std::uint32_t q = static_cast<std::uint32_t>(amount) * part / whole;
  return q <= amount ? q : amount;
```

The guard never fires. It is the last resort of the list above, used here
because points 1 to 3 gave no proof. Both forms are in the
[example](../examples/guard_quotient.cpp). Other sizes and other
expressions of this kind were not measured.

## 7. Cheap and expensive comparisons

Comparing a value with a constant is cheap. Comparing two floating-point sums,
such as `r <= std::abs(x) + std::abs(y)` in a postcondition, can take a minute
on its own. Prefer bounds in terms of constants, and keep sums out of
contracts unless the caller needs them.

The same holds for integers. A multiplication of two 64-bit values is a large
circuit, a shift by a constant is almost free. The step in section 12 with
`s.total <= k * 255` in its contract timed out after 10 s; with
`s.total <= (k << 8)` it is proved at once. A slightly weaker bound that is
cheap to compute is usually enough.

## 8. assert and PORK_PRE

`assert(c)` at the start of a function is a precondition; later in the body it
is a check that Silver proves (`__CPROVER_assert`). Use an assert to state a
fact in the middle of a computation that you expect to hold. If the proof
fails there, the counterexample is local, which is easier to read than a failed
postcondition at the end.

## 9. Say in the contract what stays the same

When a call is replaced by its contract, the caller knows only what the
postcondition says. Everything else about the objects the callee may change is
forgotten, also facts that obviously hold, such as "the number of players is the
same". [Corpus 178](../corpus/178_silver_unchanged.cpp):

```cpp
void tire(Team& t) {
  PORK_PRE(t.stamina.size() <= 8);
  PORK_POST(void, t.stamina.size() <= 8);   // a bound, not "unchanged"
  for (int& s : t.stamina) s = s > 0 ? s - 1 : 0;
}

int last_player_stamina(Team& t) {
  PORK_PRE(t.stamina.size() >= 1 && t.stamina.size() <= 8);
  const std::size_t n = t.stamina.size();
  tire(t);
  return t.stamina[n - 1];   // not silver: index < size()
}
```

`tire` never changes the size, and it is Silver. But the prover checks the
caller with `tire` replaced by its contract: after the call `t.stamina` is any
vector with at most 8 elements, possibly shorter than before, so `n - 1` may be
out of range. The finding is correct for the contract as written.

The contract has to say that the size is unchanged. For a `T&` parameter
`PORK_POST` sees only the value at the end, so it cannot say that.
`PORK_UNCHANGED` can ([corpus 179](../corpus/179_silver_pork_unchanged.cpp)):

```cpp
void tire(Team& t) {
  PORK_PRE(t.stamina.size() <= 8);
  PORK_UNCHANGED(t.stamina.size());   // the same value at every return
  for (int& s : t.stamina) s = s > 0 ? s - 1 : 0;
}
```

Silver proves in `tire` that the size is the same at every return as on entry,
and the caller knows it after the call, so `t.stamina[n - 1]` is Silver. The
value is an integer, a bool or an enum. If the function breaks the promise on
some path, the function is not Silver (`unchanged value of 'f'`), and its
callers are not either.

Without `PORK_UNCHANGED`, a value parameter does the same job, since in
`PORK_POST` it is its value on entry: `tire_keeping(Team& t, std::size_t n)`
with `PORK_PRE(t.stamina.size() == n)` and `PORK_POST(void, t.stamina.size() == n)`
(corpus 178).

When the value does change, but in a known way, `PORK_OLD(e)` in a
`PORK_POST` is its value on entry ([corpus 182](../corpus/182_silver_pork_old.cpp)):

```cpp
void record(std::vector<int>& path, int x) {
  PORK_POST(void, path.size() <= PORK_OLD(path.size()) + 1);   // grew by at most one
  if (path.size() < 8) path.push_back(x);
}
```

After three calls on an empty vector the caller knows the size is at most 3.
`PORK_UNCHANGED(e)` is the special case `e == PORK_OLD(e)`; use it when it is
enough, since it is harder to get wrong.

The same applies to every fact a caller relies on after the call: sizes,
counts, identifiers, which element is active. If the contract does not say it,
it does not hold for the caller.

Silver looks for this itself (SLV-143): when a caller's proof fails, it tries
again with the body of a called function in place of its contract. When that
holds, the reason ends with `(with the body of 'record' in place of its
contract the proof holds: its postcondition says too little)`
([HLP-POST-1](help/HLP-POST-1.md)).

### Contracts about the contents

A contract can also say something about every element, not only about the
size. Write it with `std::all_of`, `std::any_of` or `std::none_of` over the
elements ([corpus 1479](../corpus/1479_silver_contracts_about_contents.cpp)):

```cpp
static bool in_table(int x) { return x >= 0 && x < 16; }

Codes make_codes(int seed) {
  PORK_POST(const Codes& r, std::all_of(r.begin(), r.end(), in_table));
  ...
}

int lookup_code(int seed, const Codes& table) {
  Codes c = make_codes(seed);
  return table[static_cast<unsigned>(c[3])];   // proved by the postcondition
}
```

The postcondition is proved for every element, and the caller uses it to
prove the index. In a precondition it is checked at every call: a caller
whose array may hold a 16 gets `precondition of 'sum_lookup'`. In a
contract, take a result as `const T&` and use `cbegin()`/`cend()` on a
non-const reference parameter: there a call of the non-const `begin()`
counts as a side effect. For a postcondition, a named predicate such as
`in_table` is the form that works at every caller; a lambda there is not
translated at the call yet.

## 10. Type invariants are checked at every call

A `PORK_INVARIANT` is assumed and checked like a precondition and a
postcondition at every call of a function that takes the type. An invariant
that loops over a container (`World::sane()` checks every player) adds that
loop to the formula once per call. Keep invariants to what every caller needs,
and put expensive properties in the contracts of the few functions that rely
on them. Fewer, larger calls (chunks, section 2) also mean fewer copies.

## 11. Find first, prove later

A failed proof is often much faster than a successful one: the checker stops at
the first counterexample, but a proof has to rule out every input. On the rugby
turn, a version with an index error failed after 56 s; the corrected version
did not finish in 600 s. A first pass with a short `--silver-timeout` finds most
errors cheaply; the cache keeps the results, and a second pass with a higher
limit retries only the functions that timed out.

## 12. Hot loops: proof by induction

Compare [loop forms and measured proof costs](loops.md#catalogue).

A loop over a container whose body is one call of a step function is proved
by induction over the step's contract, not unrolled (SLV-125). The cost of the
proof no longer depends on the number of rounds, and the loop is proved for
every size of the data, not just up to a bound. This is the form to use for
the loops where a program spends its time.

```cpp
struct Sum {
  std::uint64_t total;
};

// One round: the four bytes at k. Returns false at a zero byte.
bool add_block(std::size_t k, std::span<const std::uint8_t, 4> block, Sum& s) {
  PORK_PRE(k <= kMax && s.total <= (k << 8));
  PORK_POST(bool, s.total <= ((k + 4) << 8));
  for (std::uint8_t b : block) {
    if (b == 0) return false;
    s.total += b;
  }
  return true;
}

std::uint64_t sum_blocks(std::span<const std::uint8_t> in) {
  PORK_PRE(in.size() <= kMax);
  Sum s{0};
  for (std::size_t k = 0; k + 4 <= in.size(); k += 4)
    if (!add_block(k, in.subspan(k).first<4>(), s)) break;
  return s.total;
}
```

Both are Silver; `sum_blocks` with `assuming std::span size <= PTRDIFF_MAX /
element size`, so for every input. The rules of the form (the full text is
SLV-125 in `spec/2_silver.txt`):

- **The loop:** `for (std::size_t k = K0; k + M <= data.size(); k += M)` or
  `k < data.size()` with `++k`, the same as a `while` loop, or a range-for
  over `data` (also over a member, `for (auto b : bytes_)`). `data` is a
  local variable or parameter: a span, string_view,
  array, vector, string or deque. The bound may also be fixed: a constant,
  an integer variable the loop does not write, `x.size()` of one or of a
  member (`pixels_.size()`), or `+ - * /` of these (`k < n`, `k < kN`,
  `k < a.size() / 2`), and
  `k + C <= E` may have a C other than the step (`k + 2 <= n` with `++k`).
  Backwards: `for (std::size_t k = E; k-- > 0;)` or `while (k-- > 0)` after
  `std::size_t k = E;`, with E of the same forms; E is read once.
- **The round:** `st = step(args);`, `step(args);`, or
  `if (!step(args)) return e;` or `break;`. Nothing else in the body.
  A counted `for` loop whose body is other statements is proved by induction
  too, with nothing known of what earlier rounds wrote: a round starts from
  any `k` and any value of the locals the body writes. That proves loops
  whose safety does not depend on earlier rounds (`if (v[k] > best) best =
  v[k];`); when it does, that proof fails and the function is proved with
  the loop unrolled, as before, up to the size bound. The body may write only
  locals of the function that hold no pointer, reference or view, and not
  `k` or the bound; a constant number of rounds is unrolled whole.
  When such a body calls steps with the locals it writes (as in command
  loops), their preconditions are what earlier rounds kept: assumed where a
  round starts, checked when it goes on. A range-for over a `std::vector`,
  `std::span` or `std::string_view` goes the same way, with the element by
  value or `const&`; `for (int& x : v)` and a body that writes `v` stay
  unrolled.
  When what the body keeps is not a step's precondition, say it with
  `PORK_LOOP_INVARIANT(c)` as the first statement of the body. pork checks
  `c` when the first round starts and whenever a round goes on, and assumes
  it where a round starts by a jump; after the loop, what follows from it
  is known for any length:
  ```cpp
  int floor = 1;
  for (int cmd : commands) {
    PORK_LOOP_INVARIANT(floor >= 1 && floor <= 8);
    if (cmd == 1 && floor < 8) ++floor;
    if (cmd == -1 && floor > 1) --floor;
  }
  ```
  A wrong start value, a branch that breaks it, or an invariant that never
  holds is a finding at the macro. In a loop of another form it is checked
  at the start of each unrolled round.
- **The step:** a free function with a `PORK_POST`, in the same file or
  another one (pork reads its contract there), or a
  method of the class called on `*this` (`halve_at(k)` in `halve()`). It
  gets `k` (or the element), the state as a value or through `T&`, a member
  or a field of a parameter through `T&` (`invert_at(pixels_, k)`), other
  values, a part `s.subspan(e).first<M>()` of another span at a position
  `e` the state keeps (`out.subspan(w.pos).first<2>()`, for output that
  moves by a varying amount), and at most one part `data.subspan(k).first<M>()` or `data.subspan(k, M)`
  of a span parameter.
- **The step's precondition is the loop invariant.** It must hold at `K0`,
  and the step's postcondition, with `k` moved on, must give it back. When it
  does not, the finding is `loop invariant: the postcondition of 'step' keeps
  its precondition`.

Three things decide whether the invariant holds:

1. **Say how far the state moves, in terms of k.** In `add_block`, the bound
   on `total` grows with `k`, so the postcondition for `k` is the
   precondition for `k + 4`. A postcondition that says only `s.total <= kMax
   << 8` would hold, but the next precondition could not be proved from it.
   The same goes for a position in the output: a contract that says the
   writer is at most `8 * (k + M)` bytes in carries through the loop. A
   postcondition such as `r.f == st.f + C` with a constant `C` gives the
   invariant `f == f0 + C * rounds` for free (`loop invariant: 'f' counts the
   rounds`, [corpus 570](../corpus/570_silver_induction_counting.cpp)).
2. **Write the container of the condition only if the size stays.** A round
   may write elements of `data` itself (`out[k] = ...`) when the step's
   contract has `PORK_UNCHANGED(d.size())` or `d.size() ==
   PORK_OLD(d.size())`; otherwise `k < data.size()` is lost after the first
   round ([corpus 574](../corpus/574_silver_induction_fill.cpp)). A
   `std::array` keeps its size by its type and needs no such contract
   ([corpus 578](../corpus/578_silver_induction_std_array.cpp)).
3. **Stop with the return value, not with a flag.** `if (!step(...)) break;`
   is part of the form ([corpus 567](../corpus/567_silver_induction_rounds.cpp)).
   See section 14 for why a flag is slow.

When the proof by induction fails, pork tries again with the loop unrolled,
inside the usual bounds. The retry decides the verdict. If it times out
or hits a model bound, pork reports that limit. An earlier finding might
depend on a state that no iteration can reach. A loop of any other form
is unrolled as before.
More examples: [corpus 564](../corpus/564_silver_induction_loops.cpp) (span
parts), [568](../corpus/568_silver_induction_range_for.cpp) (range-for),
[569](../corpus/569_silver_induction_while.cpp) (while),
[571](../corpus/571_silver_induction_nested.cpp) (nested).

## 13. Search loops: one round anywhere

See the [search and early-exit cases](loops.md#when-a-small-edit-changes-the-proof).

A loop whose rounds carry nothing to the next round, and leave with `return`
or `break` when they find something, is a search loop (SLV-127): the loop
over an array or a span, or `for (T k = K0; k < E; ++k)`, where a round writes
nothing declared outside it except in a block that leaves the loop. Silver
proves one round at an arbitrary position, not every round.
[Corpus 572](../corpus/572_silver_search_loops.cpp) has the forms. A search
loop needs no step function and no contract, but the model is used only in
the function's own proof: where the function is called in another proof,
the loop is unrolled there.

## 14. Fast and provable

See [measured time and memory by loop form](loops.md#measurements).

A form that the prover accepts is not always a form the processor likes. In
the cases measured so far, the cost of Silver in a hot loop came from the
form of the code, not from the guarantee: written with the points below, a
Huffman coder proved Silver ran as fast as, and with clang faster than,
an unproved version of the same algorithm. Written without them, the same
algorithm became several times slower.

- **Do not turn a search into fixed work.** A loop that goes through all
  elements, with a step that does nothing once it has found what it looks
  for, is easy to prove but does the full work every time. In one Huffman
  decoder, a walk over all 512 nodes of the tree for every symbol made
  decoding 6 to 14 times slower than the walk that stops. Use
  `if (!step(...)) break;` (section 12) or a search loop (section 13).
- **Keep the state of a hot loop in local variables.** Pass a local copy to
  the step by `T&` and write it back after the loop, rather than writing
  fields of an object reached through a reference. A store of a
  `std::uint8_t` may alias any object, so the compiler otherwise reloads the
  state from memory after every byte it writes. The local copy also gives
  the prover a simpler program.
- **Read and write a word at a time through a fixed-size part.** To work
  on eight bytes at once, take the part as `in.subspan(i).first<8>()` (a
  `std::span<const std::uint8_t, 8>`), copy it into a local
  `std::uint8_t a[8]` and `std::memcpy` that into a `std::uint64_t`; back
  the same way. With clang and GCC at `-O2` that is one 8-byte load and
  one 8-byte store, and both helpers are Silver. A `std::memcpy` at
  `in.data() + i` is not Stone (STN-17), and building the word with shifts
  per byte is Stone but leaves the merging of the bytes to the optimizer.
  The entry [HLP-MEMCPY-1](help/HLP-MEMCPY-1.md) has the helpers, and
  [corpus 615](../corpus/615_silver_many_objects.cpp) a loop that uses
  them.
- **No guards for unsigned wraparound.** Unsigned arithmetic that wraps is
  defined in C++ and is not a finding in Silver (only with
  `--silver-strict`, SLV-29). `freq[b] += 1` on a `std::uint32_t` counter is
  Silver as it is; a check `if (freq[b] < UINT32_MAX)` costs a comparison per
  byte for nothing. Signed overflow, indices and division are still checked.
- **Measure against an unproved version.** Write the hot loop the plain way
  first, keep it, and measure the provable version against it. Every
  difference that remains is either a guard the proof needs (section 6) or
  something pork cannot prove yet; it should be a decision, not an accident.

## 15. Preconditions that cannot wrap around

A precondition is an ordinary C++ expression, and unsigned arithmetic in it
wraps. `k + 4 <= v.size()` also holds for `k` close to `SIZE_MAX`, where
`k + 4` wraps to a small number:

```cpp
std::uint32_t word_at(const std::vector<std::uint8_t>& v, std::size_t k) {
  PORK_PRE(k + 4 <= v.size());              // not silver: index < size()
  PORK_POST(std::uint32_t, true);
  return v[k] | (std::uint32_t{v[k + 3]} << 24);
}
```

Silver finds the index error. Write the bound so that nothing can wrap:
`PORK_PRE(k <= v.size() && v.size() - k >= 4)`, and the function is Silver.
The finding is real: a caller that computes `k` from untrusted data can pass
such a value. Silver tries that form itself (SLV-136): when it proves the
function, the reason ends with `(with PORK_PRE(k <= v.size() && v.size() - k
>= 4) in place of k + 4 <= v.size(), which wraps around, the proof holds)`.

## 16. Lengths from data you do not trust

A parser reads a length from its input and then takes that many bytes. A
check that only looks from above lets a negative length through, and the
cast to `std::size_t` turns it into a huge count. Save this as `fields.cpp`:

```cpp
#include <pork/annotations.hpp>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

struct Cursor {
  std::span<const std::byte> bytes;
  std::size_t at = 0;
};

std::optional<std::span<const std::byte>> take(Cursor& c, std::int32_t len) {
  PORK_PRE(c.at <= c.bytes.size() && c.bytes.size() <= 1000);
  if (len > static_cast<std::int32_t>(c.bytes.size() - c.at)) return std::nullopt;
  auto field = c.bytes.subspan(c.at, static_cast<std::size_t>(len));
  c.at += static_cast<std::size_t>(len);
  return field;
}
```

`pork --silver --silver-counterexample fields.cpp` finds it and shows the
input:

```
fields.cpp:12:43: take: stone: not silver: precondition of 'std::span::subspan':
     offset <= size() && count <= size() - offset at fields.cpp:15;
     assuming std::optional, std::span
  counterexample (scalar inputs in Silver's model):
    len = -2147483648
    (inputs not shown: c)
```

The cursor is an object, so it has no value here; the last line names it.

Check both ends, and the function is Silver (up to the model's size of the
span):

```cpp
  if (len < 0 || len > static_cast<std::int32_t>(c.bytes.size() - c.at)) return std::nullopt;
```

Return `std::optional` for a malformed input rather than throwing: a `throw`
that the input can reach is not Silver. The cursor may move on while
`field` lives: `field` borrows the bytes, not the cursor (STN-193).

## What does not help yet

- **Loops of other forms** still unroll completely. In the rugby turn,
  recording each player's path (15 samples for up to 16 players) did not
  finish in 600 s, also in chunks; that was measured before sections 12 and
  13 existed and has not been tried in those forms.
- **Which buffers are proved for every size** (measured
  2026-12-12, the whole vector 2026-12-15):

  | buffer | proved |
  |---|---|
  | `std::span<const T>`, the step gets `subspan(k, M)` or `.first<M>()` | for every size |
  | `std::span<T>` written, the step gets `subspan(k, M)` or `.first<M>()` | for every size |
  | `std::array` read in an induction loop | for every size, also 64 KiB |
  | a `std::span<T>` or `std::span<const T>` of integers, or a `const std::vector<T>&`, used in place (SLV-130) | for every size |
  | another span or vector passed whole to the step | up to `--vector-bound` |
  | a `std::vector` written in place, its size kept | up to `--vector-bound` |
  | a `std::array` written in an induction loop | for every size |
  | a large `std::array` given as a `std::span` to a function with `PORK_POST` that is proved for every size | for every size (SLV-68) |

  An owned array is still a fixed object in the model: a step that gets the
  whole array has all of it in its proof (about 0.5 GB at 64 KiB, 2 to 3 GB
  at 256 KiB, out of memory at 1 MiB). A step that gets a part of a span
  does not: pass the array to a function that takes a `std::span`, and it
  is proved for any size. The quick start's
  [Large arrays in Silver](quick_start.md#large-arrays-in-silver) shows how
  to write the loops a 64 KiB array needs (a length, rows and columns,
  backwards, a stencil, a member array) in this form.

  So read large inputs as `std::span<const std::uint8_t>` and give the step
  parts. When the step has to read the input at a position it computes (a
  rotation, a mirror, a lookup), so that no part fits, take the input as a
  `const std::vector<T>&` instead of a span, and give the step the output
  as parts: both are then proved for every size
  ([corpus 638](../corpus/638_silver_induction_random_read.cpp)). The
  verdict `silver` is the same word in both cases; only the assumption
  `std::vector size <= N` or `std::span size <= N` in the verdict shows the
  bound.
  A caller with the data in a large `std::array` (a 64 KiB image) passes
  it whole as a span to such a function; the function needs `PORK_POST`,
  so that the caller's proof takes its contract and not its loop. A span
  of integers written there gets new values, any size; a span of `bool` or
  of structs above the bound is not translated
  ([corpus 658](../corpus/663_silver_large_array_span_contract.cpp)).
- `--unwind` is global. Raising it for one function makes every proof more
  expensive, and it is part of the cache key. The time and memory limits are
  not: a slow but provable function can be proved alone with
  `--silver-function=<name> --silver-effort=thorough` (or a higher
  `--silver-timeout` or `--silver-memory`), and a later run at the default
  quick level reuses the result from `~/.cache/pork/silver`.

## Prove one function at a time

Run Silver on the project once and save the verdicts. While working, add
`--silver-function` to focus on one function and the proofs it depends on.
For example, run the showcase from the repository root.

```sh
pork --silver --verdicts-out=silver.jsonl examples/showcase/silver.cpp -- -std=c++23 -Iinclude
pork --silver --silver-function=average_fixed examples/showcase/silver.cpp -- -std=c++23 -Iinclude
```

Read the reason after the verdict and any `limit:` line below it.

| Reason | What it means | Next step |
|---|---|---|
| `relies on the unproven postcondition of 'f'` | The caller's proof relies on the guarantee from `f`. | Prove `f`, then rerun the caller. |
| `timed out` with a loop or arithmetic hint | The hint points to a possible source of proof cost. | Follow the help ID with `pork --explain=HLP-…` and check the named location. |
| `timed out` with only time advice | The prover gave no answer within the limit. | Try one focused run with a higher time limit or budget before rewriting. |
| `model limit` | The proof reached a boundary of the model. | Read the `limit:` line. Use its suggested options when they cover the scope you need. |
| `not supported` or `not supported yet` | Something the proof needs is missing, such as a contract or a translation. | Read the named reason and address that form. |
| `precondition of 'f'` after editing a contract | The prover found a call for which the new requirement can fail. | Check whether the new requirement matches the caller's valid inputs before changing the call. |

After changing a contract, re-prove its callers as well. A stronger
precondition can reject existing calls. A weaker postcondition can remove
a guarantee a caller needs. Rerun the whole project to find affected
callers. The cache reuses proofs whose generated programs and prover
settings still match. A saved timeout can appear with `(cached)` on a
repeat run. A larger time or memory limit retries cached
failures that reached the old limit. Use `--silver-slow` to retry them
with the same limit. [Cache](reference.md#cache)

When counting results from the text report, use lines that start with a
source location. Progress and summary lines also contain the word
`silver`. Use `--verdicts-out` for JSONL verdicts and proof limits, and
`--reasons-out` for structured Stone reasons. [Verdict fields](verdicts.md)

## For a code generator

The same rules, short enough to give to a language model that writes code for
Pork to prove:

1. Every function that another function calls has `PORK_PRE` and `PORK_POST`.
   The postcondition is strong enough for every caller, and provable from the
   precondition.
2. At most one loop per function. If the loop body does arithmetic, move it to
   a function with a contract whose postcondition implies its precondition.
3. Loop bounds are `constexpr` constants or bounded by a precondition, never
   the result of a function call.
4. Values that are compared with each other are computed in the same function.
5. When a proof needs a bound it cannot see, add it to the postcondition of
   the function that computes the value. Add a clamp that never fires only if
   no contract can carry the bound, and say in a comment that it is there for
   the proof, since it costs run time.
6. Contracts compare values with constants, not sums with sums.
7. Save a whole-project Silver run, then use `--silver-function` after each
   edit. Read the reason and follow its help or limit advice. If the caller
   relies on an unproved callee, work on the callee first. A timeout leaves the
   proof unanswered. Re-prove callers after any contract change. Count levels
   from the verdict records.
8. A contract states everything a caller relies on afterwards, including what
   stays the same: `PORK_UNCHANGED(t.items.size())` for a size or count of a
   `T&` parameter or `*this`, and `PORK_OLD(e)` in `PORK_POST` for how it
   changed.
9. A loop that calls a function returning a large state many times runs in
   chunks: a function with a contract does a fixed number of calls, and the
   loop calls that function.
10. Type invariants are cheap: no loops over containers unless every caller
    needs them.
11. Hot loops have the induction form: `for (std::size_t k = 0; k + M <=
    data.size(); k += M) if (!step(k, data.subspan(k).first<M>(), state))
    break;`, with the step a free function with `PORK_PRE` and `PORK_POST`.
    The step's precondition is the loop invariant; its postcondition says how
    far the state moves in terms of `k`, so that it gives the precondition
    for the next `k`.
12. A loop stops with `break` or `return` when it is done. Never a step that
    does nothing after a flag is set.
13. Preconditions cannot wrap: `k <= n && n - k >= 4`, not `k + 4 <= n`.
14. No guards against unsigned wraparound; it is not a finding. Contracts use
    shifts and additions with constants, not products of two variables.
15. State of a hot loop lives in local variables, passed to the step by
    `T&`, not in fields reached through a reference. Large inputs are
    `std::span<const std::uint8_t>`.
16. Never weaken a check to make a proof pass: no trust files to silence a
    finding, no preconditions the caller cannot meet, no raised bounds
    without asking.
    A Silver verdict means no run-time errors for inputs that meet the
    preconditions, not that the function computes the right thing; it still
    needs tests.
