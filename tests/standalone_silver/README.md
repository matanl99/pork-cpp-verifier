# Standalone Silver: an independent test suite

These tests try to expose a wrong Silver from the standalone ESBMC C++ mode,
where no other prover backs the answer. The cases and their expectations are
written without regard to the implementation: each one is argued with plain
arithmetic and, where it claims undefined behaviour, with a concrete call.

## The cases

`cases/*.cpp`. The line above a function is its expectation:

```cpp
// silver -- |x / 2| <= 2^30
int half(int x) { return x / 2; }

// never-silver: quot_minus_one(INT_MIN) -- INT_MIN / -1 = 2^31 > INT_MAX
int quot_minus_one(int x) { return x / -1; }
```

| Tag | Meaning |
|---|---|
| `silver` | Safe and in the first domain. Standalone Silver is required. `silver slow` may run out of time. |
| `silver-allowed` | Safe. Whether the form is in the domain is a separate decision, so both answers pass. |
| `never-silver: <call>` | Undefined for the call. Silver is wrong in every mode. |
| `no-standalone` | Outside the domain. Standalone Silver has to turn it down. With a call the function is also undefined for it. |

The first domain is a free function with one to eight `int` parameters and a
single return of an expression over parameters, literals, parentheses, unary
minus and `+ - * / %`. When the domain grows, move the affected cases from
`no-standalone` or `silver-allowed` to `silver` in the same change, so that
the decision is visible here.

| File | Content |
|---|---|
| `core.cpp` | The first domain: safe divisions and remainders, boundary values, division by zero, `INT_MIN / -1`, `INT_MIN % -1`, overflow in an intermediate result |
| `operators.cpp` | Bitwise operators, shifts, comparisons, `?:`, `&&`, `\|\|` |
| `forms.cpp` | The same arithmetic behind aliases, specifiers, attributes, namespaces and macros |
| `outside.cpp` | Calls, side effects, globals, statements, other types, pointers, objects, templates |
| `contracts.cpp` | Pork preconditions and postconditions |
| `library.cpp`, `extern.cpp` | Library headers and a callee without a definition |
| `macro_zero.cpp`, `wrapv.cpp`, `int16.cpp` | The build decides: a divisor from `-D`, `-fwrapv`, a target with a 16-bit `int` |

## The checks

| Script | Needs | Checks |
|---|---|---|
| `check_oracle.py` | clang++ | The expectations: every given call stops in the undefined behaviour sanitizer, every safe `int` function survives all combinations of boundary values |
| `check_selftest.py` | nothing | The suite: a fake Pork that answers exactly as expected passes; fakes that give Silver to everything or nothing, crash, leave a function out, run out of time or report a broken tool are caught |
| `check_faults.py --group simulated` | Pork | A missing ESBMC and fake ones: success without a proof, both verdicts, no output, a tool error, a killed process, a hang, a witness for another file |
| `check_faults.py --group esbmc` | Pork, ESBMC | No other prover and an empty cache, a cut-off answer, an old cache after the divisor or the body changed, a saved result with a broken prover, another prover's cache, genuine answers replayed to another question |
| `check_verdicts.py` | Pork, ESBMC | Every case against its expectation |
| `check_esbmc_direct.py` | ESBMC | What ESBMC itself answers for the plain `int` cases, without Pork |

`check_verdicts.py` and `check_faults.py` take `--profile`:

- `native` (the default) is the standalone mode, `--silver
  --silver-prover=esbmc-cpp-native`. It runs with an empty cache and with
  cbmc, frama-c and the SAT and SMT solvers removed from PATH. Ordinary Silver
  can answer through Eva when only cbmc is missing, so removing cbmc alone
  shows nothing. Another spelling of the mode is given with `--mode-flag`.
  A Pork that answers `unknown prover` or `unknown command line argument` for
  the mode is reported as skipped (exit 77). Any other failure on the probe
  file is an error.
- `cpp-prove` is ordinary Silver plus the additional C++ proof.
- `ordinary` (verdicts only) is ordinary Silver, to compare on the same cases.

A deviation is reported as `FALSE POSITIVE` (Silver despite undefined
behaviour), `OUTSIDE DOMAIN` (standalone Silver outside the domain) or
`MISSED` (a safe function of the first domain without Silver, whatever the
reason), `NO VERDICT` (a case without a row in the report) or `CRASH` (Pork
was killed by a signal). A Pork that crashes on a file or leaves functions out
of the report therefore fails.

One exception: a case marked `slow` may reach the time limit, and is then
listed as `NO ANSWER` without being a deviation. `prod_46340` multiplies two
remainders, which takes ESBMC a few seconds and more on a busy machine. Only
the limit kinds `timeout` and `budget` count; a broken tool, a suspected
finding or a missing witness on a safe case is `MISSED`. The ctest entries
run with `--silver-timeout=30`, where no case is expected to run out of time.

The fault checks accept that Pork refuses a whole run with an error exit and
no report. A crash, an empty report after a normal exit and a report without
one of the functions are failures.

```sh
python3 tests/standalone_silver/check_oracle.py
python3 tests/standalone_silver/check_verdicts.py build/release/pork --all
python3 tests/standalone_silver/check_verdicts.py build/release/pork --profile ordinary
python3 tests/standalone_silver/check_faults.py build/release/pork --group esbmc
```

The simulated timeout tests that a hanging prover gives no Silver and that
Pork returns. It measures nothing.

`saved result: prover broken` holds with the standalone proof cache as
well: the tool is part of the key, so a proof saved from one tool is not
used when another one stands in its place. The replay scenario assumes that an answer names the query it belongs to, so that the
answers of one run cannot pass for another.
