# 🐷 Pork — Verification for modern C++.

Verify memory safety, absence of runtime errors, data dependencies,
functional contracts, implementation equivalence and resource bounds.
Function by function, with every assumption named.

**Version 0.22.0 · Technical Preview** · [Release notes](RELEASE_NOTES.md)

Pork uses Clang to find the functions written in an analyzable subset of
C++ and checks each of them in levels. Each function gets one verdict
line: its level, and the assumptions and preconditions the level rests
on. The level names are inspired by the
[SPARK assurance levels](https://docs.adacore.com/spark2014-docs/html/ug/en/usage_scenarios.html);
the levels themselves are Pork's own, and Pork is not affiliated with
AdaCore. [What a verdict promises](docs/verification-confidence.md)

## Levels

| | Level | Aims for | Example |
|---|---|---|---|
| 🗿 | **Stone** | Every value initialized, side effects visible, no hidden aliasing, no dangling references. Memory safe except for bounds and empty values, which [Silver proves](docs/what_stone_sees.md#what-stone-leaves-to-silver). [Spec](spec/1_stone.txt) | [stone.cpp](examples/showcase/stone.cpp) |
| 🥉 | **Bronze** | Each output depends only on the inputs declared with `PORK_DEPENDS`. [Spec](spec/3_bronze.txt) | [bronze.cpp](examples/showcase/bronze.cpp) |
| 🥈 | **Silver** | For inputs meeting the preconditions, the checked runtime errors are absent and any declared postconditions hold on normal return. [Spec](spec/2_silver.txt) | [silver.cpp](examples/showcase/silver.cpp) |
| 🥇 | **Gold** | Silver plus a `PORK_POST` that rules out an otherwise valid output for at least one allowed input. [Spec](spec/6_gold.txt) | [examples/gold](examples/gold/README.md) |
| 💎 | **Diamond** | A replacement is proved to give the same result as its named reference (`PORK_EQUIVALENT`) for every input. [Spec](spec/4_diamond.txt) | [replacement.cpp](examples/diamond/replacement.cpp) |
| 🛡️ | **Shield** | A built program or static library: every function in it accounted for, and the product gets the lowest level among its own functions. [What counts](docs/shield.md#what-counts) · [Spec](spec/5_shield.txt) | [examples/shield](examples/shield/) |

A failed `PORK_DEPENDS` check blocks Silver. A function without a declared
flow requirement can still reach Silver, but you have no verified Bronze
claim about its dependencies. Shield reports coverage for a whole product.
See [Levels and what they need](docs/levels.md) for tool requirements.

## Quick start

With a built Pork ([Installation](#installation)), save this as
`example.cpp` in the Pork repository:

```cpp
#include <pork/annotations.hpp>

int add(int a, int b) {
  return a + b;
}

int ratio(int x, int log_level) {
  PORK_PRE(x > 0 && x <= 100);
  PORK_DEPENDS_RESULT(x);
  PORK_POST(int r, r >= 1);
  return 100 / x;
}
```

```sh
./build/pork --all example.cpp -- -std=c++23 -Iinclude
```

```
example.cpp:3:5: add: stone: not silver (error): arithmetic overflow on signed + in a + b at example.cpp:4
example.cpp:7:5: ratio: gold
  POST return values per input: multiple
    x = 64
    log_level = 0
    result 1 = 1073741824
    result 2 = 536870912
pork: 2 functions: 2 stone, 1 bronze, 1 silver, 1 gold (1 of them not shown at-most-one), 0 diamond, 0 not-stone
```

The addition in `add` can overflow. For `1 <= x && x <= 100`, Pork proves
that `ratio` is safe, depends only on `x` and returns at least 1. Its
postcondition rules out 0, so it earns Gold. The two positive values in
the report both **satisfy** the postcondition for the same input. They
show that the contract leaves the answer open. The implementation itself
returns 1 for `x = 64`. [Walk through the levels](docs/tutorial.md)

### What the compiler does not see

Save this as `missed.cpp`. Both functions in it compile without a warning under g++ and clang with
`-Wall -Wextra`, and neither GCC's `-fanalyzer`, clang's `-Weverything`
and `--analyze` nor clang-tidy reports them:

```cpp
#include <cstddef>
#include <span>
#include <vector>

struct Window {
  std::span<const int> values;
};

Window make_window(std::size_t n) {
  std::vector<int> data(n);
  return Window{data};
}

int average(int a, int b) {
  return (a + b) / 2;
}
```

```sh
./build/pork --silver missed.cpp -- -std=c++23
```

```
missed.cpp:9:8: make_window: not-stone: loans: returns a loan of 'data[*]', which does not outlive the function (line 11)
missed.cpp:14:5: average: stone: not silver (error): arithmetic overflow on signed + in a + b at missed.cpp:15
pork: 2 functions: 1 stone, 1 not-stone
```

The span in `Window` points into `data`, which is freed when
`make_window` returns. Stone finds that without a prover. `a + b`
overflows for large inputs, the bug of many binary searches; Silver
finds it with CBMC. A `Window` that owns a `std::vector<int>` is Stone,
and `static_cast<int>((static_cast<long long>(a) + b) / 2)` is Silver.

## Writing code for the levels

- [Quick start for new code](docs/quick_start.md): the order of work that
  reaches Stone, Bronze and Silver fastest.
- [Writing code that Silver can prove](docs/provable_code.md): contracts,
  loops and bounds.
- [Help entries](docs/help/README.md): what to write instead, for common
  verdicts.
- [Gold](examples/gold/README.md) and [Diamond](docs/diamond.md).

## Gold

Silver checks the implementation, including its postconditions. Gold
also checks the contract on its own. Can Pork find an allowed input
and an otherwise valid output that violates the postcondition?

* `PORK_POST(int r, true)` accepts every integer. The function stays
  Silver with `not gold: POST excludes no output in the model`.
* `PORK_POST(int r, r >= 0)` excludes −1. The demo's `nonnegative`
  earns Gold even though many results satisfy this clause.

The same preconditions, assumptions and size bounds apply to both checks.

With CBMC installed, run the [Gold demo](examples/gold/README.md) from
the repository root.

```sh
./build/pork --gold --silver-counterexample examples/gold/contracts.cpp -- -std=c++23 -Iinclude
```

`maximum` earns Gold. The same code without a postcondition
(`unchecked_maximum`) earns Silver. `broken_maximum` returns the smaller
argument and violates its postcondition, so it stays Stone.
See the [Gold integration test](tests/check_gold.py).

## Shield

Shield checks a rebuilt executable or static library. The builder
records the linked functions, including those from selected archive
members. Every product function needs a matching
observation. Incomplete coverage or a `not-stone` function leaves the
product without a level. With complete coverage the lowest level wins.

Run the [Shield demo](examples/shield/) from the repository root with
CBMC and the [build tools](docs/shield.md#reproducible-build-profile).

```sh
python3 -I app/shield_build.py shield-demo --build examples/shield/plan.json --pork build/pork
./build/pork --shield=shield-demo --gold
```

Both `main` and `answer` earn Gold. The last line in plain text is
`Shield: gold`. Remove only the `PORK_POST` line from `main` in a copy
of the demo and rebuild into a fresh directory. The same check now gives
these lines from the report.

```text
  unit1.o main: silver (limiting)
  unit2.o answer: gold
pork: 2 functions: 2 stone, 2 bronze, 2 silver, 1 gold, 0 not-stone
Shield: silver
```

The counts include higher levels. Neither function declares a flow
requirement, so `2 bronze` does not mean two dependency claims were
verified. A function that only reaches Stone needs a successful explicit
flow check to move to Bronze. An inconclusive proof earns no upgrade.
A proof restricted to a subset of inputs (`proved for`) counts as Stone.
Size bounds and assumptions stay visible even above the minimum.

Shield lists trusted code, standard library components, external
dependencies and specification-only references separately. They do
not determine the minimum. An all-trusted product has no level. Linking
Pork's optional C runtime caps the level at Silver. Support for shared
libraries is still open. See [Shield](docs/shield.md), the
[coverage rules](spec/5_shield.txt) and the [integration test](tests/check_shield.py).

## Receipts

A library analysed once can ship a receipt: its functions' levels and
contracts. A program that links the library reads the receipt, instead
of trusting the library's functions by name. In
[examples/receipt](examples/receipt/README.md), after building
`build/libgeo.a`:

```sh
../../build/pork --gold --receipt-out=build/libgeo.receipt --receipt-library=build/libgeo.a src/geo.cpp -- -std=c++23 -Iinclude -I../../include
../../build/pork --silver --receipt=build/libgeo.receipt app/main.cpp -- -std=c++23 -Iinclude
```

```
app/main.cpp:3:11: trip: silver: assuming receipt libgeo.a
```

[Receipts in the reference](docs/reference.md#receipts-libraries-analysed-by-pork)

## Keywords

| Annotation | What it says | Level |
|---|---|---|
| `PORK_PRE(c)` | A precondition the caller must meet | Silver |
| `PORK_POST(T r, c)` | A postcondition on the result `r` | Silver, Gold |
| `PORK_OLD(e)` | The value of `e` at entry, in a postcondition | Silver |
| `PORK_UNCHANGED(e)` | `e` is the same after the call | Silver |
| `PORK_INVARIANT(c)` | A type invariant, in the class body | Silver |
| `PORK_LOOP_INVARIANT(c)` | Holds at the start of every round of the loop | Silver |
| `PORK_PROVED_FOR(c)` | The proof holds for the inputs where `c` holds | Silver |
| `PORK_DEPENDS(out, in...)` | `out` depends only on `in...` | Bronze |
| `PORK_DEPENDS_RESULT(in...)` | The result depends only on `in...` | Bronze |
| `PORK_STONE` | The function must be Stone, or the run fails | Stone |
| `PORK_EQUIVALENT(ref)` | The function replaces `ref` with the same results | Diamond |
| `PORK_TRUSTED` | Pork does not analyse the body; whoever delivers it vouches for it | all |
| `PORK_EFFECT(word)` | What a trusted function does, instead of the worst case | Stone |
| `PORK_QUEUE` | An interface whose calls are passed on as messages to another thread or process | Stone |
| `PORK_INTERFACE_CONTRACT` | Contracts for an interface's methods, in a contract file | Silver |

[Annotations in the reference](docs/reference.md#annotations)

## What pork handles

Stone is an allow-list: a construct Pork does not know is refused, with a
reason, never accepted. What each level covers, by kind of error, and what
no level covers: [Coverage](docs/coverage.md). What Stone sees in a
function, and why: [What Stone sees](docs/what_stone_sees.md).

## Help for AI-written code

Start with `pork --ai-output --silver file.cpp -- -std=c++23`. The
[compact report](docs/reference.md#output) shows functions below the
requested level and keeps conditional proofs visible. It groups identical
reasons, shows up to five names per group and counts assumptions in the
summary. Omit `--silver` for Stone and declared Bronze checks.

Use any of these options separately. Explicit settings on the command
line or in `pork.toml` override the compact defaults.

- `--progress=no` hides progress and `--color=never` keeps the text plain.
- `--hints=yes` adds help IDs. Try `pork --explain=HLP-GLOBAL-1` for one.
- `--silver-findings=first` shows the first finding and counts the rest.
- `--assumptions=short` groups trusted members by class. `--summary=yes`
  gives the totals for all reported functions.

To narrow the work, use `--only=src` for a directory or
`--silver-function=ns::parse` with Silver for a function and its proof
dependencies. For the complete data, `--verdicts-out=verdicts.jsonl` and
`--reasons-out=reasons.jsonl` write [verdicts](docs/verdicts.md) and
[reasons for failing Stone](docs/reasons.md) to files. They leave the
text report unchanged.
See [the focused proof workflow](docs/provable_code.md#prove-one-function-at-a-time)
for the next step for each kind of reason.

`PORK_STONE` and `PORK_DEPENDS` turn them into requirements: Pork exits
with status 1 when a marked function is not Stone or breaks its declared
data flow, so an assistant can run Pork after each change and revise the
code until the requirements hold. A passing check means the function meets
Pork's rules, not that its logic is right. Review the trust file, added
`PORK_PRE` lines and removed marks by hand.
[Quick start for new code](docs/quick_start.md)

## Installation

Build the container (about 20 minutes, 5.5 GB; no image is published):

```sh
docker build -f container/Dockerfile -t pork .
docker run --rm -v "$PWD:$PWD" -w "$PWD" pork -p build --silver src/*.cpp
```

For [rootless Podman](container/README.md#rootless-podman), build the same
image with `podman build -f container/Containerfile -t localhost/pork .`.
See [the container guide](container/README.md) for run commands, memory
limits and adding your own libraries.

Or install the following:
- LLVM/Clang 23 with development libraries and CMake package files;
- CMake 3.28 or later, Ninja, a C++23 compiler;
- toml++ 3.3 or later, GoogleTest and Python 3;
- CBMC 6.x and gcc (which CBMC runs as its preprocessor) for Silver and
  above.

Put a `clang` of the same major version on `PATH`. Configuring fails with
another major version of Clang, since verdicts are only tested against
this one; `pork --version` shows the Clang version Pork was built with.

Then build:

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake --build build
./build/pork --version
```

The provers and the tools Pork uses when they are installed are listed in
[Levels and what they need](docs/levels.md).
[Analyze an existing CMake project](docs/reference.md#a-cmake-project).

## More

- [Tutorial](docs/tutorial.md): the levels step by
  step, from today's long quick start.
- [Levels and what they need](docs/levels.md).
- [Reference](docs/reference.md): annotations, trust files, options,
  output, configuration, proof bounds and time budgets.
- [The Silver implementation](docs/silver.md): the translation to C, the
  models and the provers.
- [Verification confidence](docs/verification-confidence.md) and
  [Coverage](docs/coverage.md).
- [Analysis flow](docs/analysis-flow.md),
  [Stone's loan model](docs/stone_model.md),
  [Bronze data flow](docs/bronze.md),
  [Local ownership](docs/local-ownership.md).
- [Gold](examples/gold/README.md) and its
  [corpus measurement](docs/gold-corpus.md),
  [Diamond](docs/diamond.md), [Shield](docs/shield.md).
- [Test corpus](corpus/README.md). Run the tests with
  `ctest --test-dir build --output-on-failure`.

[Mozilla Public License 2.0](LICENSE). Copyright 2026 Mathias Anlér.
Developed with assistance from Codex and Claude.
