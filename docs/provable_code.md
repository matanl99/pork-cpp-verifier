# Writing code that Silver can prove

Silver hands each Stone function, with everything it calls, to a bounded model
checker (CBMC or ESBMC). The checker unrolls loops up to `--unwind` iterations
and turns the program into one formula. Arithmetic, especially floating point,
is encoded bit by bit, so the cost of that formula depends on how the code is
written, not just on what it computes. Two functions that do the same thing can
differ by minutes in proof time, or one can run out of memory.

This page lists what has worked on real code, most effective first. The
advice comes from making the loops in the simulation core of a rugby game
provable (an unpublished project, see
[Mätning mot riktig kod](reference.sv.md#mätning-mot-riktig-kod-rugby-srccorecpp)):
the game moves its players and the ball forward one tick at a time.

The measurements on this page are made on a small example written in the same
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
The loop is still unrolled: 600 iterations would be 600 cheap steps, not an
induction proof.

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

## 5. Bound the inputs

A loop over a `std::vector` parameter runs up to `--vector-bound` +
`--vector-growth` times (pork adds `i < N + G` to the loop; inputs have at most
N elements, and a function may grow a vector by G more). Over other inputs it is unrolled up to `--unwind`.
A precondition that bounds the input, for example
`PORK_PRE(commands.size() <= 16)`, keeps the unrolling small and also states
the limit the caller has to respect.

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

## 7. Cheap and expensive comparisons

Comparing a value with a constant is cheap. Comparing two floating-point sums,
such as `r <= std::abs(x) + std::abs(y)` in a postcondition, can take a minute
on its own. Prefer bounds in terms of constants, and keep sums out of
contracts unless the caller needs them.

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

## What does not help yet

- A loop that grows several containers on every iteration still unrolls
  completely. In the rugby turn, recording each player's path (15 samples for
  up to 16 players) did not finish in 600 s, also in chunks. Pork has no loop
  invariants yet. `PORK_OLD` (section 9) lets a per-sample function say "grew
  by at most one", but the loop around it still unrolls.
- `--unwind` is global. Raising it for one function makes every proof more
  expensive, and it is part of the cache key. The time and memory limits are
  not: a slow but provable function can be proved alone with
  `--silver-function=<name> --silver-effort=thorough` (or a higher
  `--silver-timeout` or `--silver-memory`), and a later run at the default
  quick level reuses the result from `~/.cache/pork/silver`.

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
7. Run Silver after each function, not after the whole file. A timeout means
   the function is too large for the prover, not that it is wrong. Split it
   before raising the limits.
8. A contract states everything a caller relies on afterwards, including what
   stays the same: `PORK_UNCHANGED(t.items.size())` for a size or count of a
   `T&` parameter or `*this`, and `PORK_OLD(e)` in `PORK_POST` for how it
   changed.
9. A loop that calls a function returning a large state many times runs in
   chunks: a function with a contract does a fixed number of calls, and the
   loop calls that function.
10. Type invariants are cheap: no loops over containers unless every caller
    needs them.
