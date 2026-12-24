# Pork Gold proof of concept

From the repository root, with CBMC installed, run

```sh
./build/pork --gold --silver-counterexample examples/gold/contracts.cpp -- -std=c++23 -Iinclude
```

| Function | Highest level | Reason |
|---|---|---|
| `maximum` | Gold | Its two clauses together specify the larger argument. |
| `unchecked_maximum` | Silver | It has no explicit postcondition. |
| `broken_maximum` | Stone | For unequal inputs it returns the smaller argument and breaks its contract. |
| `withdraw` | Gold | Its postcondition constrains the new balance using the saved entry value. |
| `nonnegative` | Gold | The result must be at least zero. |

The summary counts four Silver functions, including three Gold functions.
A failed or unproved postcondition blocks Silver in either mode and also
blocks a caller that needs that contract. A receipt still records the
ordinary Silver guarantee.

## What the extra check proves

`--gold` includes Silver. After Silver has checked the implementation and
its dependencies, Pork asks CBMC one more question per eligible function.
Can an allowed input and a valid alternative output make the conjunction
of the explicit postconditions false?

Silver has already proved that the function satisfies its contract on
normal return. The second program uses the same input model and the
contract's arbitrary outputs. It never calls the implementation. It saves
`PORK_OLD` values before varying the return value, writable arguments and
object state. Type invariants and `PORK_UNCHANGED` still apply. The model
guards the evaluation of the postconditions, for example against division
by zero. A witness must fail only the dedicated Gold assertion in a
completed CBMC check.

| Contract or outcome | Effect when Silver holds |
|---|---|
| `PORK_POST(int r, true)` or `PORK_POST(int r, r == r)` | Silver. Every valid result satisfies the clause. |
| `PORK_POST(float r, r == r)` | Silver. This model already excludes NaN and infinities from arbitrary floating-point results. |
| `PORK_POST(int r, x != 7 \|\| r == 0)` | Gold if 7 is an allowed input. The guarantee may be weak. |
| Only `PORK_UNCHANGED` | Silver. This experiment requires an explicit `PORK_POST`. |
| Timeout, another failed check or a contract helper available only as a modular stub | Silver. The extra question is unresolved. |

A reviewer still decides whether the specification captures the intended
behaviour. For example, a function returning zero can earn Gold for
promising a value between zero and one hundred.

Gold inherits Silver's assumptions and size bound. The witness query must
use the same domain and may never narrow it. A verdict of
`gold (up to 8 elements)` uses that input bound for the witness too.
See [machine-readable verdicts](../../docs/verdicts.md) for the distinction
between a nonrestricting contract and an unanswered question.

## Implementation and tests

[Analyse](../../core/Analyse.cpp) calls [Stone](../../core/Stone.cpp),
[Bronze](../../core/Bronze.cpp), [Silver](../../core/Silver.cpp) and
[Gold](../../core/Gold.cpp) in that order. The translator emits the
alternative query alongside the ordinary contract. Silver supplies the
declarations, concrete contract helpers, final input model and function
selection. Both stages use [the same prover runner](../../core/ProofBatch.cpp)
and cache. The Gold result cannot change a Silver decision.

Run the end-to-end checks with
`ctest --test-dir build -R '^pork_gold$' --output-on-failure`.
The [corpus measurement](../../docs/gold-corpus.md) uses the same CLI.
