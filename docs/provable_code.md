# Writing code that Silver can prove

Silver hands each Stone function, with everything it calls, to a bounded model
checker (CBMC or ESBMC). The checker unrolls loops up to `--unwind` iterations
and turns the program into one formula. Arithmetic, especially floating point,
is encoded bit by bit, so the cost of that formula depends on how the code is
written, not just on what it computes. Two functions that do the same thing can
differ by minutes in proof time, or one can run out of memory.

This page lists what has worked on real code, most effective first. The
example is [corpus/175_silver_loop_bodies.cpp](../corpus/175_silver_loop_bodies.cpp).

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
| body inline | 1.1 s | 2.9 s | 10 s | 30 s | 171 s | > 300 s |
| body as `tick` with contract | | | | | | 0.9 s |

When the postcondition repeats the precondition, as above, the next iteration
can call the function again: the contract is a loop invariant written as a
function.

A function with two loops pays for both in one formula. Split it so that each
proof contains one loop.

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

A loop over a `std::vector` parameter runs up to `--vector-bound` times (pork
adds `i < N` to the loop). Over other inputs it is unrolled up to `--unwind`.
A precondition that bounds the input, for example
`PORK_PRE(commands.size() <= 16)`, keeps the unrolling small and also states
the limit the caller has to respect.

## 6. Guards that never fire

A check that is never true at run time can still give the prover the bound it
needs: `std::clamp` on an intermediate value whose contract has no useful upper
limit, or `if (!q.valid()) return std::nullopt;` after a rounding step. It costs
one comparison at run time and can remove a nonlinear sub-formula from the
proof.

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

## What does not help yet

- A loop whose body is cheap per iteration but runs many times and grows a
  container (`push_back` in a loop of 120) still unrolls completely. Contracts
  on the callees do not help, because the cost is the loop itself. Pork has no
  loop invariants yet.
- `--unwind` and `--silver-timeout` are global. Raising them for one function
  makes every proof more expensive. A slow but provable function can be proved
  once with a higher `--silver-timeout`: the time limit is not part of the
  cache key (`~/.cache/pork/silver`), so a later run with the default limit
  reuses the result. `--unwind` is part of the key.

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
5. Clamp intermediate values whose range the prover cannot see, even if the
   clamp never changes them at run time.
6. Contracts compare values with constants, not sums with sums.
7. Run Silver after each function, not after the whole file. A timeout means
   the function is too large for the prover, not that it is wrong. Split it
   before raising the limits.
