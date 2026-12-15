# Equivalence: does the C translation behave as the C++ original?

Silver proves properties of pork's C translation, not of the C++ code itself. A wrong translation
could give a false "silver". Two checks compare the translation with the original, function by
function. Neither is part of a Silver verdict; they test the translator.

| Check | Compares with | Strength | Limit |
|---|---|---|---|
| `tests/check_equivalence.py` | ESBMC, both versions in one C++ harness | every input within the bounds | ESBMC's C++ front end and std models |
| `tests/check_native.py` | gcc (C) and g++ with libstdc++ (C++), sanitizers | the real standard library | random inputs only |

Each DIFFERENT that ESBMC finds is replayed with gcc and g++ on the same inputs, bit-exact. A
difference counts only when it remains in that run.

## What both checks share

- `pork --silver --keep-c` writes the C programs (vector bound 3).
- pork's harness (`pork_harness`) is reused: the same inputs and assumptions (sizes within the
  bound, finite floats, preconditions).
- Each argument is filled over from the C struct to the parameter's C++ type: vector, string,
  optional, variant, span (only natively) and own structs by field name. Methods are called through
  `params<R (C::*)(A...)>`.
- Both versions are called. The result and every `T&` argument are compared afterwards.
- pork's own checks (`__CPROVER_assert`) are assumptions for ESBMC and reject the inputs natively, so
  the comparison holds where the C version is defined. Silver proves those checks separately.
- **Contracts.** A function called through its contract (PORK_POST, invariants) is a stub in the C
  program: an arbitrary result within the postcondition. For the comparison a copy of the C program
  has the stub call the original instead, and the stub's assumptions become checks of the
  original's values. If the original breaks a contract pork proves (the function is silver), that is
  a DIFFERENT. If the contract is not proven, the outcome is `unproved-contract`, which agrees with
  pork's own verdict.
- Functions without a body (trusted std functions, external functions) are an abstraction in C.
  Their callers are `trusted` and not compared. Reachability versions of the C programs are skipped,
  since their marker would end every path.

## ESBMC: `tests/check_equivalence.py`

```
python3 -I tests/check_equivalence.py build/pork corpus/20_silver.cpp ... --timeout 180 --keep <dir>
```

The C program is compiled as C++ (`extern "C"`) next to the original. The outcomes:

| Outcome | Meaning |
|---|---|
| equal | proven equal within the bounds; a second run shows that the end of the comparison is reached |
| DIFFERENT | ESBMC's counterexample, and the difference remains natively (gcc, g++) with the same inputs |
| unconfirmed | ESBMC's counterexample, but natively the same: ESBMC's std model or the harness |
| candidate | a counterexample that could not be replayed (no bit-exact inputs, no gcc/g++, the driver does not build) |
| crashed | the original fails natively (sanitizer, exception) where the C version passes |
| unproved-contract | the original breaks the contract of a callee that pork does not prove |
| bounded | a loop was not unwound completely (`--unwind`) |
| vacuous | no path reaches the end of the comparison: the assumptions exclude every input |
| trusted | the C version calls a function without a body: not compared |
| esbmc | ESBMC reports an error in the original or its std model, not in the comparison |
| harness | the harness does not compile in ESBMC (overloads, types without a conversion) |
| timeout | no answer within `--timeout` |
| error | pork wrote no C programs (compile error, timeout, systemd-run without the user bus) |

The summary starts with `compared N`. The status is 1 on DIFFERENT, candidate or crashed, and 2 when
the generation failed or nothing was compared.

For each DIFFERENT a second ESBMC run copies every input byte for byte (`--no-slice` keeps the
copies in the trace). The values become a line `input <hex>,...`, which `check_native.py --replay`
takes.

## Natively: `tests/check_native.py`

```
python3 -I tests/check_native.py build/pork corpus/20_silver.cpp ... [--samples 2000] [--seed 7813]
python3 -I tests/check_native.py build/pork corpus/22_silver_optional.cpp --only field_of --replay <hex>,...
```

The C program is built with gcc as pork's fuzz pass builds it (`contracts/pork_fuzz.h`). The original
is built with g++ against libstdc++ with UBSan, ASan and `_GLIBCXX_ASSERTIONS`. A driver draws inputs
with the harness's own declarations and assumptions, from random bytes in the modes of
`pork_fuzz_rt.c`. Bool fields are made 0 or 1, and sequences of more than 4096 elements are rejected.
It calls the C version first and then the original.

The outcomes are `same`, `DIFFERENT` (with the inputs printed for `--replay`), `crashed` (the original
fails where the C version passes), `unproved-contract`, `no-input` (every input was rejected), `unbuilt`,
`trusted` and `error`.

## Tests

- `equivalence_selftest` (label silver; skipped without esbmc). It covers positive and negative
  cases:
  - `x + 1` is equal and is counted once.
  - The translation changed to `x + 2` is DIFFERENT, and the difference is confirmed natively.
  - A check that never holds is vacuous.
  - A call through a postcondition is equal, while one through an unproven postcondition is
    `unproved-contract`.
  - A proven contract that the original breaks is DIFFERENT.
  - A trusted function called through a macro is trusted.
  - A source that does not compile is an error.
  - The native run of plus_one is the same for 2000 inputs, and the printed inputs replay the
    mutant's difference.
- `equivalence_native` (label slow) runs the native check over corpus 20–29 and 38.

## Results

Measured 2026-12-15 with a release build of pork from that day and the checks as described here. Settings: corpus
20–29 and 38, vector bound 3, `--unwind 6`, `--timeout 180`, ESBMC 8.6.0, gcc/g++ 16.2.1, 2000 native
inputs per function, seed 7813.

| ESBMC | Count |
|---|---:|
| compared | 161 |
| equal | 93 |
| bounded | 57 |
| unconfirmed | 8 |
| candidate | 2 |
| unproved-contract | 1 |
| DIFFERENT | 0 |
| trusted | 6 |
| harness | 25 |
| esbmc | 4 |
| vacuous | 4 |

| Natively | Count |
|---|---:|
| compared | 188 |
| same | 187 |
| unproved-contract | 1 |
| DIFFERENT, crashed | 0 |
| no-input | 4 |
| unbuilt | 2 |
| trusted | 6 |

Most functions have two C programs (the second proof with a wider bound), so they are counted twice.

- **No confirmed difference.** The 8 unconfirmed are 22 `field_of` and, in 38, `capitalise`,
  `first_checked`, `is_idle` and `length_of`. Natively they give the same result on ESBMC's own
  inputs. The trace shows the cause in `field_of`: ESBMC's `std::optional` model stores the float as
  `(signed int)`. In 38 the cause is ESBMC's `std::string` model with negative `char`.
- **The 2 candidates** are 38 `first` and `join_checked`: the second ESBMC run gave an ESBMC error
  and a timeout. Both are the same natively for 2000 random inputs.
- **unproved-contract:** 26 `use_lies` through `lies`, whose postcondition does not hold. pork
  reports `lies` as stone.
- **vacuous / no-input:** the four functions in 28, whose preconditions contradict each other on
  purpose.
- **harness:** 25 (`optional<variant>` returned by value), 29 (ESBMC has no `std::span`; natively
  all 10 are compared) and 38 `rename` (overloaded).
- **bounded:** 57 functions with loops longer than `--unwind 6`. Natively they are all compared.

**Earlier figures are not valid.** Until 2026-12-15 the check classified pork_harness's input functions
(`__VERIFIER_nondet_*`) as trusted calls, so every function was skipped as "trusted". It also counted
the reachability versions as "equal" without comparing them, and ended with status 0 when generation
failed. The table that stood here before ("155 equal, 13 DIFFERENT unconfirmed") is not reproducible
and should not be used.

## Open

- **bounded** (57): raise `--unwind` per function, or rely on the native run for those loops.
- **harness:** `optional<variant>` by value (25), overloaded functions (choose the overload by the
  parameter types), and span in ESBMC.
- **Contracts:** only stubs whose parameters are values or pointers, and whose lines have the known
  form, call the original. Dispatch and other forms stay trusted.
- **Native inputs:** random bytes reach some assumptions rarely (many rejected inputs in 26 and 29).
  Inputs derived from the assumptions would cover more.
