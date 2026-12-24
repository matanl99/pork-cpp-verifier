# Pork Gold on the 0.15.0 corpus

This run used the local 0.15.0 base `57f8095` and CBMC 6.11.0. Of 923
function reports in 80 corpus cases, 259 contained an explicit `PORK_POST`
in the contract prologue. Multiple clauses on a function count once.
The [per-function table](gold-corpus.tsv) gives the source location, level,
Gold result and size bound for all 259.

| Result | Functions | With a reported size bound |
|---|---:|---:|
| Gold, a valid alternative violates the contract | 134 | 23 |
| Silver, no alternative violates the contract in this model | 76 | 15 |
| Silver, the Gold question remains open | 2 | 0 |
| Below Silver, no Gold query | 47 | — |

Of the 210 completed checks, 76 found no restriction on the outputs. A
number of [induction steps](../corpus/568_silver_induction_range_for.cpp)
deliberately use `true`. In [run_some](../corpus/177_silver_invariant_before_pre.cpp)
the object's invariant already guarantees the stated condition. The
measurement concerns the conjunction in its model. It cannot grade the
usefulness of a specification.

For [needs_small and use_block](../corpus/573_silver_induction_in_callees.cpp)
a helper in the precondition calls a function available to the proof only
through its modular contract. This PoC declines to use such a call to
construct a witness. Both rows are `unknown`, separate from the 76
completed negative answers.

## Cost and cache

| Run | CBMC invocations | Of which Gold | Sum of CBMC elapsed seconds | Of which Gold |
|---|---:|---:|---:|---:|
| Gold, empty caches | 2,932 | 210 | 914.04 | 35.02 |
| Gold, same caches | 65 | 0 | 16.22 | 0 |
| Silver, same caches | 65 | 0 | 16.06 | 0 |

The median Gold invocation took 0.15 seconds. The additional queries used
3.8% of the summed CBMC time in the first run. Invocations overlap. This
fraction describes prover time only. It excludes compilation, translation
and reporting. The three phases together took 441 seconds of wall time
under concurrent load.

All 923 structured reports agreed between cold and warm runs. Seven
timeout explanations gained the word `(cached)` in the warm report.
The comparison checks the level, Gold status, function and location,
bound, assumptions, derived facts and Silver answer status. Counting
each Gold as Silver and removing the extra Gold status gave the same
structured results as `--silver`. Both modes used the same Silver cache.

## Reproduction

Run from the root with a new output directory.

```sh
python3 -I tests/measure_gold.py build/pork build/gold-run --workers=3
```

The runner selects cases with a textual `PORK_POST(` occurrence in source
or headers. The translator determines which function reports actually
have a postcondition. The runner keeps the case's trust, contracts,
summaries and model flags. It uses one proof worker per case, a five-second
timeout per prover run and disables Eva, the search pass and random
reachability runs. It records individual reports, time logs, `posts.tsv`
and `summary.json`. Results can vary with CPU load and timeouts.

## Cross-checks

A separate check against the cases' original expectations passed 73 of
80 under the measurement settings. The seven remaining cases passed on
rerun with regular settings or a longer timeout and a different solver.
The measurement above keeps the original results.

- Cases 560 and 670 reported a different failing check with the search
  pass disabled.
- Cases 603, 650 and 706 reached time limits. In particular `fact` did
  not reach Silver in the five-second run.
- In cases 666 and 667 CBMC aborted on large inputs and Pork's retry
  with MiniSat succeeded. The corpus test parser could not read the
  nested parentheses in the diagnostic. The regular runs passed.

The independent exhaustive test matched all 46 baseline rows, including
14 detected violations and two conservative rejections. It found no
false acceptances in the examined inputs.

A further replay with the final binary preserved all 259 POST results.
One function without a postcondition, `large::Frame::invert` in case 666,
lost Silver when the MiniSat retry exceeded five seconds under load.
At 25 seconds both `--silver` and `--gold` reproduced the original verdict
for every function in that case.
