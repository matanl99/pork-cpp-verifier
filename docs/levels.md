# Levels and what they need

Each function gets one verdict: the highest level it reaches, and the
assumptions and preconditions that level rests on. Each level requires the
one below it. A `PORK_DEPENDS` that does not hold therefore stops Silver
too. Shield is not a step on that ladder: it gives a whole built product
the lowest level among its functions.

| Level | Option | Needs | Specification |
|---|---|---|---|
| Stone | (default) | Pork only | [spec/1_stone.txt](../spec/1_stone.txt) |
| Bronze | (default, for functions with `PORK_DEPENDS`) | Pork only | [spec/3_bronze.txt](../spec/3_bronze.txt) |
| Silver | `--silver` | a prover: CBMC by default | [spec/2_silver.txt](../spec/2_silver.txt) |
| Gold | `--gold` (includes Silver) | as Silver | [examples/gold](../examples/gold/README.md) |
| Diamond | `--diamond`, also spelled `--all` (includes Gold) | as Silver; Bitwuzla helps the comparison | [spec/4_diamond.txt](../spec/4_diamond.txt) |
| Shield | `--shield=DIR` after `app/shield_build.py` | Clang 23 and `ld.lld` for the build; a prover for Silver and above | [spec/5_shield.txt](../spec/5_shield.txt) |

By default, Pork checks Stone and verifies any declared Bronze dependencies
without a prover. Use `--all` to try every applicable level for each function.
It is an alias for `--diamond` and needs CBMC. The same run can report Silver
for an ordinary function, Gold for one with a restrictive postcondition,
and Diamond for a verified replacement.

```sh
pork file.cpp -- -std=c++23 -Iinclude
pork --all file.cpp -- -std=c++23 -Iinclude
```

To make a level the default, set `level = "all"` (or another level) under
`[analysis]` in `pork.toml`: see [configuration](reference.md#configuration).

A Silver proof rests on the translation to C, the
function's preconditions and the assumptions the verdict lists. A proof that
holds only up to a size bound says so in the verdict. Gold inherits that
bound and uses the same input domain for its witness query. Gold may
never introduce a narrower bound.

What each verdict promises, and how that promise is tested:
[Verification confidence](verification-confidence.md). What each level
covers, by kind of error: [Coverage](coverage.md).

## Provers and solvers for Silver

Stone and Bronze run without a prover. For Silver, put the prover executable
on `PATH`.
CBMC runs `gcc` as its preprocessor, so `gcc` must be on `PATH` too.

| Prover | Default solver | Optional solver selection |
|---|---|---|
| [CBMC](https://github.com/diffblue/cbmc) 6.x (default) | CaDiCaL when `cadical` is on `PATH`, otherwise CBMC's built-in MiniSAT, which requires no separate installation. | The default [solver portfolio](reference.md#provers-and-solvers) retries eligible timeouts within the remaining budget. To select a solver directly, use `--silver-solver minisat`, `z3`, or `cvc5` with the corresponding executable on `PATH`. |
| [ESBMC](https://github.com/esbmc/esbmc) (`--silver-prover=esbmc`) | Use an ESBMC build with Bitwuzla support. | Use `--silver-solver z3`, for example, with an ESBMC build that includes Z3 support. |

Two more tools are used when they are on `PATH`. Silver works without
them; they save prover time.

| Tool | What Silver uses it for |
|---|---|
| [Frama-C](https://frama-c.com) with its Eva plug-in (`frama-c`) | Abstract interpretation, tried before the prover. Eva can only prove: what it cannot prove goes to the prover, and its alarms are never findings. `--silver-eva` sets it explicitly. |
| A C compiler (`cc`) | Random reachability runs. Silver also checks that every statement can be reached under the model, so that no proof holds only because code is never entered. That check is compiled and run with random inputs first; when the runs reach every statement, the prover is not needed for it. The runs never look for errors and never show that something cannot be reached. `--silver-fuzz-reach` sets it explicitly. |

## When a tool is missing

A tool that only saves time is left out with a line on stderr, and Silver
runs without it:

```
pork: silver: frama-c not found, running without Eva
pork: silver: cc not found, running without random reachability runs
pork: silver: cadical not found, using minisat
```

`setsid` (util-linux) is used to stop a solver the prover started when a
timeout ends the prover; without it Pork says so:

```
pork: setsid (util-linux) not found: a solver started by the prover may outlive a timeout
```

Without the prover itself, or without `gcc` for CBMC, no function is
proved. Each verdict says so (`prover failed: cbmc: execvp gcc failed: No
such file or directory` without gcc), and the level stays where it was
without Silver. Without CBMC:

```
example.cpp:3:5: add: stone: not silver (no answer): prover failed: cbmc not found (cbmc)
  unchecked: unknown
  limit: proof (cbmc): tool error, not a limit of the model
```

A saved answer from an earlier run is still used: the cache does not need
the prover ([Cache](reference.md#cache)).

## Time

Silver can take several minutes on a larger project. How the time is
spent, and the options that change it, are in
[Running Silver](silver.md#running-silver) and the reference,
[Time, memory and effort](reference.md#time-memory-and-effort).

## The container

[container/Dockerfile](../container/Dockerfile) builds an image with
Clang 23, CBMC, CaDiCaL, Bitwuzla, ESBMC and, unless built with
`--build-arg EVA=no`, Frama-C with Eva, at fixed versions:
[container/README.md](../container/README.md).
