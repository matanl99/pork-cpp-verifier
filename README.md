# 🐷 pork

**Version 0.17.0 · Technical Preview** · [Release notes](RELEASE_NOTES.md)

Pork is an experimental tool for verifying C++. It uses Clang
to identify functions in an analyzable subset of C++, check declared data
dependencies, and prove the absence of selected runtime errors. The level
names are inspired by the
[SPARK assurance levels](https://docs.adacore.com/spark2014-docs/html/ug/en/usage_scenarios.html).
The levels themselves are Pork's own, defined below and in the
specifications. Pork is not affiliated with AdaCore or the SPARK project.

| | Level | Aims for |
|---|---|---|
| 🗿 | **Stone** | Code you can reason about: every value initialized, side effects visible, no hidden aliasing, no dangling references. Memory safe except for bounds, which Silver proves. [Specification](spec/1_stone.txt) |
| 🥉 | **Bronze** | Each output depends only on the inputs declared with `PORK_DEPENDS`. [Specification](spec/3_bronze.txt) |
| 🥈 | **Silver** | For inputs meeting the preconditions, the checked runtime errors are absent and declared postconditions hold within the proof's assumptions. [Specification](spec/2_silver.txt) |
| 🥇 | **Gold** | Silver and a proved `PORK_POST` that rules out at least one otherwise valid output for some allowed input. [Try the demo](examples/gold/README.md) |
| 💎 | **Diamond** | Gold for a function that replaces a named reference (`PORK_EQUIVALENT`): for every input the reference allows, both return the same observable result. [How it works](docs/diamond.md) |
| 🛡️ | **Shield** | One built executable, not single functions: every function linked into it is accounted for, and the executable gets the lowest level among them (Stone, Bronze, Silver or Gold). [How it works](docs/shield.md) |

Bronze and Silver require Stone, and a `PORK_DEPENDS` that does not hold
prevents Silver too. A Silver proof rests on the translation to C, the
function's preconditions and the assumptions the verdict lists. A proof that
holds only up to a size bound says so in the verdict. Gold inherits that
bound and uses the same input domain for its witness query. Gold may
never introduce a narrower bound.

By default, Pork checks Stone and verifies any declared Bronze dependencies
without a prover. Use `--all` to try every applicable level for each function.
It is an alias for `--diamond` and needs CBMC. The same run can report Silver
for an ordinary function, Gold for one with a restrictive postcondition,
and Diamond for a verified replacement.

```sh
pork file.cpp -- -std=c++23 -Iinclude
pork --all file.cpp -- -std=c++23 -Iinclude
```

To share defaults, copy [examples/pork.toml](examples/pork.toml) to
`pork.toml` in the directory where you run Pork. For example, set
`level = "all"` under `[analysis]` to try every level by default.
Command-line options override project settings, which override your
personal settings in `~/.config/pork/config.toml`. Use `--no-config` to
ignore both files. See [configuration](docs/reference.md#configuration).

For examples of errors caught by Stone, Bronze, Silver, Gold and Diamond,
run the five short files in [examples/showcase](examples/showcase/).

What each verdict promises, and how that promise is tested, is described in
[Verification confidence](docs/verification-confidence.md).

## Build

You need CMake 3.28 or later, Ninja for the commands below, a C++23 compiler,
and LLVM/Clang 23 with development libraries and CMake package files. Put a
matching `clang` on `PATH`. Configuring fails with another major version of
Clang, since verdicts are only tested against this one; `pork --version`
shows the Clang version it was built with. Install toml++ 3.3 or later
with its CMake package (`tomlplusplus` on Arch). CMake also requires GoogleTest and Python 3
because the build configures the test suite.

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake --build build
./build/pork --version
```

### Container

Instead of installing Clang 23 and the provers, build an image with
everything pork uses (about 20 minutes, 5.5 GB; no image is published):

```sh
docker build -f container/Dockerfile -t pork .
docker run --rm -v "$PWD:$PWD" -w "$PWD" pork -p build --silver src/*.cpp
```

[container/README.md](container/README.md) covers the build options, your
own project's libraries, and what the verdicts assume.

### Silver provers and solvers

Stone and Bronze run without a prover. For Silver, put the prover executable
on `PATH`.

| Prover | Default solver | Optional solver selection |
|---|---|---|
| [CBMC](https://github.com/diffblue/cbmc) 6.x (default) | CaDiCaL when `cadical` is on `PATH`, otherwise CBMC's built-in MiniSAT, which requires no separate installation. | The default [solver portfolio](docs/reference.md#provers-and-solvers) retries eligible timeouts within the remaining budget. To select a solver directly, use `--silver-solver minisat`, `z3`, or `cvc5` with the corresponding executable on `PATH`. |
| [ESBMC](https://github.com/esbmc/esbmc) (`--silver-prover=esbmc`) | Use an ESBMC build with Bitwuzla support. | Use `--silver-solver z3`, for example, with an ESBMC build that includes Z3 support. |

Two more tools are used when they are on `PATH`. Silver works without
them; they save prover time.

| Tool | What Silver uses it for |
|---|---|
| [Frama-C](https://frama-c.com) with its Eva plug-in (`frama-c`) | Abstract interpretation, tried before the prover. Eva can only prove: what it cannot prove goes to the prover, and its alarms are never findings. `--silver-eva` sets it explicitly. |
| A C compiler (`cc`) | Random reachability runs. Silver also checks that every statement can be reached under the model, so that no proof holds only because code is never entered. That check is compiled and run with random inputs first; when the runs reach every statement, the prover is not needed for it. The runs never look for errors and never show that something cannot be reached. `--silver-fuzz-reach` sets it explicitly. |

### Choose a Silver time budget

With CBMC, `--silver` now uses [auto](docs/reference.md#combined-silver-preset).
It keeps the early reachability, Hunt and Eva passes, adds induction rules,
retries eligible timeouts with another solver and looks for verified input
ranges. Try the default, give one function more time, or select the previous
strategy.

```sh
./build/release/pork --silver examples/find_bound.cpp -- -std=c++23 -Iinclude
./build/release/pork --silver --silver-function=split_product --silver-budget=60 --silver-timeout=15 examples/find_bound.cpp -- -std=c++23 -Iinclude
./build/release/pork --silver --silver-auto=false examples/find_bound.cpp -- -std=c++23 -Iinclude
```

By default a CBMC attempt has 10 seconds. All Silver attempts for one
function share 30 seconds of active time. Parallel attempts share one
clock. Use `--silver-budget=0` to remove the shared limit or
`--silver-find-bound=false` to skip the search for input ranges.

For [standalone Silver with ESBMC C++](docs/reference.md#standalone-silver-with-esbmc-c-experimental),
use `--silver --silver-prover=esbmc-cpp-native`. This experiment covers a
single return expression over signed 32-bit integers. It runs without CBMC
and saves its proofs apart from other Silver results.

To require an [additional ESBMC C++ proof for integer expressions, branches and simple methods](docs/reference.md#additional-c-proof-for-integer-expressions-experimental),
use `--silver --silver-cpp-prove`. Both checks must pass for Silver.

To run [experimental native C++ diagnostics](docs/reference.md#native-esbmc-c-diagnostics-experimental)
for free functions and public methods, use `--silver --silver-prover=esbmc-cpp` or add an observer with
`--silver --silver-racers=minisat,esbmc-cpp`. For a Silver verdict alongside the native diagnostic use
`--silver --silver-prover=esbmc --silver-cpp-observer`. The observer cannot award Silver or save a winner.

For vectors of records, try `--silver --silver-small-witness` with CBMC.
This separate experiment looks for precondition and reachability witnesses
with one element first. Safety checks still cover the full model.

### Try automatic solver selection

From the repository root with a release build, run the same example at
two levels and then select Bitwuzla explicitly if installed.

```sh
./build/release/pork --silver --silver-solver=auto examples/diamond/arithmetic.cpp -- -std=c++23 -Iinclude
./build/release/pork --diamond --silver-solver=auto examples/diamond/arithmetic.cpp -- -std=c++23 -Iinclude
./build/release/pork --silver --silver-solver=bitwuzla examples/diamond/arithmetic.cpp -- -std=c++23 -Iinclude
```

Silver checks both functions and the declared equivalence. Diamond also
reports the level for the proved relation. The last command selects
Bitwuzla directly. For the equality check, the default
`auto` mode selects Bitwuzla if `bitwuzla` is on PATH. The summary counts
these selections on uncached queries. Without Bitwuzla, CBMC uses its
usual SAT solver and the comparison may time out. See the
[selection rules and retry order](docs/reference.md#provers-and-solvers).

### Check whether induction applies

Run the same input with the previous strategy and with auto. The second
command also tries accumulator and slice induction and the built-in generator.

```sh
./build/release/pork --silver --silver-auto=false --silver-induction-stats examples/one_operation.cpp -- -std=c++23 -Iinclude
./build/release/pork --silver examples/one_operation.cpp -- -std=c++23 -Iinclude
```

A loop can reach Silver by unrolling even when no form matches. See
[how the counters work](docs/reference.md#induction-statistics).

### Silver runtime

Silver can take several minutes on a larger project, especially with an
empty cache or when the prover has to unwind many loop iterations.
By default Silver runs at `--silver-effort=quick`: 10 seconds and 4 GB per
proof attempt (and Frama-C/Eva and random reachability runs when they are
found). A proof that hits a limit is inconclusive, never Silver, and the
report ends with the functions that had no answer and the command that
proves one of them alone with more time or memory, for example
`--silver-function=solve --silver-effort=thorough` (120 s) or a higher
`--silver-timeout` or `--silver-memory`. Completed proofs and findings can be reused. A depleted
function budget is never saved as a per-attempt timeout.

Before Eva and the proof, Silver runs a short search pass with cbmc: 4
iterations of every loop (also loops with a known count), 3 seconds per
program. An error it finds is a real execution and becomes the verdict at
once, so an error early in a long loop no longer costs a timeout. Finding
nothing says nothing: the proof runs as before and only it (or Eva) gives
Silver. `--silver-hunt=N` sets the iterations (0 turns the pass off) and
`--silver-hunt-timeout` its time. With `--silver-prover=esbmc` there is no
search pass.

A verdict names the first finding of a proof and counts the others,
`(+2 more)`. `--silver-findings=all` writes each one on a line of its own
under the verdict (`  finding: cache.cpp:30: division by zero in …`).

A vector or string built with a constant size larger than the model
(`std::vector<int> v(256)` with the default 16 + 8 elements) is declined
without running the prover, with the `--vector-bound` that would fit it.
[Options for time, memory and the cache](docs/reference.md#time-memory-and-effort)

## Quick start

Save this as `example.cpp` in the Pork repository:

```cpp
#include <pork/annotations.hpp>

int add(int a, int b) {
  return a + b;
}

int ratio(int x, int log_level) {
  PORK_PRE(x > 0);
  PORK_DEPENDS_RESULT(x);
  return 100 / x;
}
```

```sh
./build/pork example.cpp -- -std=c++20 -Iinclude
./build/pork --silver example.cpp -- -std=c++20 -Iinclude
```

The first command reports:

```
🗿 example.cpp:3:5: add: stone
🥉 example.cpp:7:5: ratio: bronze
🐷 2 functions:
🗿 2 stone
🥉 1 bronze
👺 0 not-stone
```

Both functions are Stone, and the result of `ratio` depends only on `x`, as
`PORK_DEPENDS_RESULT` requires. The second command reports:

```
🗿 example.cpp:3:5: add: stone: not silver (error): arithmetic overflow on signed + in a + b at example.cpp:4
🥈 example.cpp:7:5: ratio: silver
🐷 2 functions:
🗿 2 stone
🥉 1 bronze
🥈 1 silver
👺 0 not-stone
```

The precondition rules out division by zero in `ratio`, but nothing limits
the inputs of `add`. The exit status is still 0: a verdict only fails the
run when the function carries a requirement such as `PORK_STONE` or
`PORK_DEPENDS`.

[Writing code that Silver can prove](docs/provable_code.md) shows how to
write code that Silver proves, and proves fast: contracts, loops and bounds.

Silver proves that `ratio` has no runtime error, but not what it returns.
Add a postcondition after `PORK_DEPENDS_RESULT(x);`:

```cpp
  PORK_POST(int r, r >= 1 && r <= 100);
```

and run with `--gold`, which includes Silver:

```sh
./build/pork --gold example.cpp -- -std=c++20 -Iinclude
```

```
🥉 example.cpp:7:5: ratio: bronze: not silver (error): postcondition of 'ratio' at example.cpp:11
```

For `x` above 100 the result is 0, so the promise does not hold; the
finding names the return that breaks it. With
`r >= 0 && r <= 100` it does, and Gold also proves that the postcondition
rules out a result the function could otherwise give, such as 101:

```
🗿 example.cpp:3:5: add: stone: not silver (error): arithmetic overflow on signed + in a + b at example.cpp:4
🥇 example.cpp:7:5: ratio: gold
🐷 2 functions:
🗿 2 stone
🥉 1 bronze
🥈 1 silver
🥇 1 gold
👺 0 not-stone
```

A postcondition that holds for every result, such as `r == r` or
`r >= 0 || r <= 100`, stays at Silver:
`ratio: silver: not gold: POST excludes no output in the model`. A
reviewer still decides whether the postcondition says what callers need.
[More on Gold](examples/gold/README.md)

Diamond goes one step further when a function replaces another: a faster
version of a function that is easy to review. Put
`PORK_EQUIVALENT(reference)` before the new function and run with
`--diamond`, which includes Gold. [examples/showcase/diamond.cpp](examples/showcase/diamond.cpp)
compares two versions of `clamp_byte` without branches:

```
🗿 diamond.cpp:19:5: clamp_byte_mask: stone: not silver (error): PORK_EQUIVALENT: different observable results
    input 0 = -1
    implementation = 255
    reference = 0

  equivalent to clamp_byte [c:@F@clamp_byte#I#] at diamond.cpp:18:1, domain covered, different
💎 diamond.cpp:24:5: clamp_byte_fast: diamond
  equivalent to clamp_byte [c:@F@clamp_byte#I#] at diamond.cpp:23:1, domain covered, equal
```

A difference is an error even with plain `--silver`. Diamond says that the
two functions agree, not that the reference is right: a reviewer still
reads the reference. [More on Diamond](docs/diamond.md)

Change the return statement in `ratio` to `return 100 / x + log_level;` and
run the first command again:

```
🗿 example.cpp:7:5: ratio: stone: not bronze: the result depends on log_level, which PORK_DEPENDS does not allow [HLP-DEPENDS-1]
```

Pork exits with status 1.

Stone also stops dangling references and pointers. Save this as
`dangling.cpp`:

```cpp
#include <pork/annotations.hpp>
#include <vector>

int first_then_grow(std::vector<int>& v) {
  const int& first = v[0];
  v.push_back(42);        // may reallocate: first dangles
  return first;
}

int first_then_grow_safe(std::vector<int>& v) {
  PORK_PRE(!v.empty());
  const int first = v[0]; // a copy
  v.push_back(42);
  return first;
}

int read_after_scope(bool c) {
  const int* p = nullptr;
  {
    int x = c ? 1 : 2;
    p = &x;
  }
  return *p;              // x is gone
}
```

```sh
./build/pork --silver dangling.cpp -- -std=c++20 -Iinclude
```

```
👺 dangling.cpp:4:5: first_then_grow: not-stone: loans: changes 'v' while 'first' borrows
     'v[*]' and is used later (changed at line 6, used at line 7)
🥈 dangling.cpp:10:5: first_then_grow_safe: silver (up to 16 elements):
     assuming std::vector size <= 16, std::vector
👺 dangling.cpp:17:5: read_after_scope: not-stone: loans: 'p' borrows 'x', which goes
     out of scope at line 22 while 'p' is used at line 23
🐷 3 functions:
🗿 1 stone
🥉 1 bronze
🥈 1 silver (1 of them only up to a size bound)
👺 2 not-stone
```

The copy in `first_then_grow_safe` borrows nothing, and its precondition
rules out `v[0]` on an empty vector, which Silver found as well.

The mark first on each line shows what the function reached:

| Mark | Means |
|---|---|
| 🗿 🥉 🥈 🥇 💎 | the highest level reached, Stone, Bronze, Silver, Gold or Diamond (green) |
| 👺 | not Stone (red) |
| 📦 | trusted: the body is not analysed (yellow) |
| ⏳ | after the first mark: the prover gave no answer (timeout, out of memory) |
| 🛑 🔶 💥 | on stderr: an error, a warning, pork itself stopped |
| 🚨 | on stderr: the functions Silver got no answer for, listed last |
| 🐷 | pork's own mark, before the summary |
| 🛡️ | before the Shield verdict of a built executable (`🛡️ Shield: gold`), not before a function |

A level that fell after the one reached is bold (`🗿 … f: stone: not
bronze: …`). `--verdict=emoji` leaves out the verdict word, `--verdict=word`
leaves out the marks, and `--verdict=both` (default) shows both.
`--color=never` turns colour and marks off and `--color=always` turns them on
also when the output is not a terminal; stdout and stderr are decided each on
its own. Setting `NO_COLOR` ([no-color.org](https://no-color.org)) has the
same effect as `never` unless `--color=always` is given. Redirected to a file
or a pipe, the output is plain text whatever `--verdict` says, so scripts can
read it as before.

The last line on stdout counts, for each level, the functions that reached
it or a higher one: a silver function is also bronze and stone, so
`pork: 4 functions: 3 stone, 2 bronze, 1 silver, 1 not-stone` means three
of the four are stone, two of those at least bronze, one silver. Trusted and
not-stone are counted apart, so stone, trusted and not-stone add up to all
the functions. The words are coloured as in the verdicts. A level no
function reached is left out, except not-stone, which always stands there:
`0 not-stone` is the news, gold with `--gold` and diamond with
`--diamond` or `--all`. A silver proof that holds only for inputs up to
`--vector-bound` elements says `silver (up to 16 elements)`, and the summary
says how many of the silver ones that is: `2 silver (1 of them only up to a
size bound)` (SLV-128). A
`std::vector` of integers that the proof only takes by reference and uses in
place is proved for every size (SLV-130). With emojis it is one level a line under
🐷, pork's own mark (as in `--version` and the overview in `--help`), each
with its emoji first:

```
🐷 4 functions:
🗿 3 stone
🥉 2 bronze
🥈 1 silver
👺 1 not-stone
```

`--summary=no` leaves the summary out. It never starts with
`file:line:column:`, so a script that reads the verdict lines does not see
it. A function Silver got no answer for is not proved either way: it
counts at the level it reached, and the silver count is the proved
functions only. Those without an answer are counted and named last on
stderr, out of all the functions (`21 of the 60 functions got no answer
within the limits: …`), with 🚨 first when emojis are on, and each of
their verdict lines has ⏳.

Stone does not check values (index bounds, overflow, division by zero and
the like); Silver does. A run without `--silver` says so once, last on
stderr, whenever a function is Stone: `pork: stone checks lifetimes, loans
and ownership, not values: index bounds, overflow, division by zero and
other run-time errors are checked by --silver` (STN-198). `--summary=no`
leaves that line in place.
A function that Silver gave no answer for, or whose proof stopped at a
bound of the model or at a form that is not translated, has a line under
its verdict with the checks of its own code that are not done, as the
prover lists them before it proves anything: `unchecked: precondition of
'std::span::operator[]' (lines 6, 7), overflow (line 9)`, `unchecked
beyond the model: …` after a bound, `unchecked: unknown` when there is no
program to list them from (SLV-150).

On a terminal pork shows how far it has come on one line of stderr
(`pork: [3/9] files analysed, last src/a.cpp`, then the Silver proofs:
they are counted as programs, and one function can need several), written over in
place and erased before the verdicts. `--progress=no` turns it off and
`--progress=yes` on; by default it is on when stderr is a terminal that may
get escape sequences (not with `--color=never` or `NO_COLOR`). Piped or
redirected, the output is byte for byte the same as without it.

`--summary=units` writes, before that line, the classes and the files whose
functions all reached Stone (or a higher level), each with the union of what
they assume; a unit that lacks a single function names it:

```
pork: classes: 1 of 2 wholly stone
pork:  stone 3/3  ns::Ring; assuming std::array
pork:        1/2  ns::Parser; all but ns::Parser::feed
pork: files: 0 of 1 wholly stone
pork:        4/5  ring.cpp; all but ns::Parser::feed
pork: reasons: 1 own not-stone reason
pork:  1  global (STN-22): uses variable '…' with static storage
pork: 5 functions: 4 stone, 1 not-stone
```

With emojis 🗿 marks a wholly Stone unit. A class template counts all its
analysed instances together; a trusted function is not Stone (its body is
not analysed). After the files come the three most common kinds of
not-stone reason (the kinds of `--reasons-out`), counting only the functions'
own reasons: `calls non-stone 'f'` only passes one on. Each kind shows its
most common text with the names left out (`'…'`) and without the
explanation in parentheses. These lines start with `pork:` too.

A line starts with the file path as it was given on the command line, as in
compiler diagnostics. Assumptions are written per class: trusted members of
`std::basic_string<char>` become `std::string`, and `std::allocator` or
`std::char_traits` are left out when a type that owns them is in the list
(`assuming output std::cout, std::string, std::vector`). Other kinds of
assumption, such as `output std::cout` or `throws E`, come first.
`--assumptions=full` lists every trusted name as it stands in the trust files
(`std::basic_string::size, type std::allocator`).

A reason that has a [help entry](docs/help/README.md), saying what to write
instead, names it last on the line:

```
src/sum.cpp:4:5: sum: not-stone: pointer arithmetic or ordering: ++ [HLP-SPAN-1]
```

`pork --explain HLP-SPAN-1` writes the entry (it needs no source files), and
`--hints=no` leaves the names out. A reason that more than one case can give
names no entry, rather than a wrong one.

Flags after `--` apply to the source being analyzed. Use the C++ standard
your source actually builds with. In particular, `PORK_DEPENDS` uses
`__VA_OPT__`, which was standardized in C++20.

### Give the prover a fallback range

In [the multiplication example](examples/proved_for.cpp),
`PORK_PROVED_FOR(y <= 10)` lets Pork retry a hard proof for small values
of `y`. Calls with larger values remain legal. A range can also use
`PORK_PROVED_FOR(line.size() <= 4)` for a `std::string_view` parameter
or `PORK_PROVED_FOR(world.players.size() <= 8)` for a vector field.

```sh
./build/pork --gold --silver-timeout=3 examples/proved_for.cpp -- -std=c++23 -Iinclude
```

A complete proof gets the usual verdict. If only the retry succeeds, expect
a label such as `gold (proved for y <= 10)`. A counterexample at any input
allowed by the contract still counts as a finding.
See [proof bounds](docs/reference.md#proof-bounds) for arithmetic and callers.

A restricted proof gives no guarantee for inputs outside its range. Check
the summary for the functions and ranges affected. If you keep a local
copy of `pork/annotations.hpp`, update it with the Pork executable.

### Ask Pork to suggest a proof bound

If a Silver safety proof hits a time or conflict limit, see how auto searches for a useful range on
[an example with two integer parameters](examples/find_bound.cpp).

```sh
./build/release/pork --silver --silver-find-bound --silver-timeout=2 examples/find_bound.cpp -- -std=c++23 -Iinclude
```

A line such as `with PORK_PROVED_FOR(x <= 16384) the Silver proof holds`
means Pork checked that condition separately.
After a successful first probe Pork tries larger ranges within the search budget.
Pork explains skipped searches and lists the conditions tried when the
search is inconclusive. A suggestion leaves the original verdict in place.
If the search finds an error, Pork reports the error.
Review the range, add the annotation if useful and rerun. The search
costs extra solver calls and may yield a different suggestion on another
machine. See [search limits](docs/reference.md#finding-a-proof-bound).

## Analyze an existing project

For a CMake project using Ninja, generate a compilation database and run
Pork from the target project's root:

```sh
cmake -S . -B build -G Ninja -DCMAKE_EXPORT_COMPILE_COMMANDS=ON
/path/to/pork/build/pork -p build src/main.cpp src/core/*.cpp
```

`-p build` points to the directory containing `compile_commands.json`.
The file arguments select the translation units to analyze. Include all
relevant source files to cover the whole project. Add `--flow` to show
inferred dependencies or `--silver` to check for runtime errors. Pork also
warns about statements and conditions in Stone functions that have no effect,
such as `if (valid);` or a check whose result is discarded (`--no-warnings`
turns this off). The compiler's own warnings from the project's flags
(`-Wall` and the like) are not shown, as they are not Pork's findings;
`--compiler-warnings` shows them. Compile errors are always shown. Run
`./build/pork --help` from the Pork repository for more options.

## Check a built product (Shield)

Function verdicts say nothing about code they did not see. Shield
starts from a built product instead: a builder records every object and
function that the linker put into it, and Pork checks each of them. The
product is a static executable, a static archive linked into one, or a
library on its own (`"product": "library"`), built for x86-64 Linux with
Clang 23 and without stack protection. By default nothing of the C
runtime is linked. A plan that names `"stdlib": "glibc"` or `"libstdc++"`
links that library: its members are listed with the library's version,
not analysed, and each call into it is covered by the analysis.

The product gets the lowest level among its functions, and only when
every linked function was observed. With `--diamond` a product function
proved equal to a reference (`PORK_EQUIVALENT`) for every input is
Diamond, and the product is Diamond when all of its functions are. The
reference goes in the plan's `specification`, which is analysed with the
product but not linked. A `PORK_TRUSTED` function has
no level and is counted on the verdict line (`Shield: stone, 1 trusted
function`). `--receipt-out=FILE` writes a library's receipt for its
clients.

```sh
python3 -I app/shield_build.py shield-demo --build examples/shield/plan.json --pork build/pork
./build/pork --shield=shield-demo --gold
```

```
🛡️ Shield: gold
  artifact: 538a6582…
  external: start.o (_start, Linux exit)
  🥇 unit1.o main: gold (limiting)
  🥇 unit2.o answer: gold (limiting)
🐷 2 functions:
🗿 2 stone
🥉 2 bronze
🥈 2 silver
🥇 2 gold
👺 0 not-stone
🛡️ Shield: gold
```

The verdict stands first and again last, after the summary of the
product's functions. The marks follow `--color` as in an ordinary run.

Without `--gold` the same delivery is `stone`, and with `--silver` it is
`silver`. `--shield-json` writes the result as JSON, with each function's
preconditions, assumptions and size bound. Exit status 0 means a level was
established. [Shield: the inventory, the build profile, archives,
libraries, the standard library and the options](docs/shield.md)

## Use as a check for AI-generated code

Pork can serve as a rule-based check for code written by an AI coding
assistant. Its verdicts are machine-readable, one line per function with a
reason, and `PORK_STONE` and `PORK_DEPENDS` turn them into requirements: Pork
exits with status 1 when a marked function is not Stone or breaks its
declared data flow. An assistant can run Pork after each change and revise
the code until the requirements hold. Because Stone is an allowlist,
constructs Pork does not know are rejected rather than accepted.

A passing check means the function meets Pork's rules, not that its logic
is correct. Stone covers initialization, side effects, aliasing, and
lifetimes; Bronze covers declared data flow; Silver covers selected runtime
errors. An assistant can also make a check pass by weakening it, for
example by adding entries to the trust file, adding `PORK_PRE`
preconditions, or removing `PORK_STONE` and `PORK_DEPENDS`. Pork reports
assumptions in every verdict, but the trust file and the annotations should
be reviewed by a person and protected in CI. With `--gold`, a
postcondition weakened until it promises nothing shows as `silver: not
gold`. When an assistant rewrites a function for speed, keep the old one as
the reference with `PORK_EQUIVALENT` and run `--diamond`: any input where
the two differ is an error. The assumptions can come from
the built-in std trust list (`summaries/std.trust`, shown by
`pork --print-std-trust`), which applies without a flag; `--trust` files add
to it and `--no-std-trust` turns it off.

## Why Silver translates C++ to C

Clang resolves C++ types, overloads, template instantiations, and implicit
conversions. [`CTranslate.cpp`](adapters/clang/CTranslate.cpp) uses that
typed AST to express supported operations as C. ESBMC can also analyze C++
directly through its own Clang frontend. Silver uses the generated C
with either prover so that CBMC and ESBMC check the same model, including
Pork's contracts and library bounds. Some constructs in the Stone subset
still lack a Silver translation.
In those cases Pork reports why the translation could not be made.

For example, a writable `T&` parameter becomes a C pointer, and a supported
`std::optional<T>` becomes a struct with a presence flag and a value field.
A proof harness supplies arbitrary inputs subject to the function's
preconditions and the model's bounds. At analyzed calls those preconditions
are checked. Source locations in the generated C let Pork report findings
against the original C++.

A Silver verdict relies on the translation preserving the behavior relevant
to the checks. Use `--keep-c` to inspect the prover's input.

Two checks run separately from Silver and compare the translation with
the original, function by function: [check_equivalence.py](tests/check_equivalence.py)
with ESBMC over every input within the bounds, and
[check_native.py](tests/check_native.py) with the C version built by gcc and
the original by g++ against libstdc++, on random inputs. Each ESBMC
counterexample is replayed natively before it counts as a difference.

[Silver guide](docs/silver.md) · [Equivalence notes](docs/equivalence.md)

## Generated files

| When | Files | How they are used |
|---|---|---|
| Configure and build Pork | `build/pork`, `build/pork_unit_tests`, and `build/compile_commands.json` | Run `pork` to analyze code and use CTest to run the test suite. The compilation database records the compiler flags for Pork's own sources. To analyze another project, use that project's database. |
| Configure Pork | `build/generated/std.txt` and `build/generated/StdSummaries.cpp` | CMake copies the standard-library loan summaries and embeds their contents in the executable through the generated C++ source. Edit `summaries/std.txt` to change the build input. |
| Run Silver | Temporary C programs and prover output | Pork passes the generated C to CBMC or ESBMC and reads the prover's result before cleaning up the temporary files. ESBMC also receives a temporary compatibility header. |
| Run Silver with caching enabled | JSON files under `$XDG_CACHE_HOME/pork/silver`, or `~/.cache/pork/silver` by default | Pork reuses stored prover results for matching inputs and settings. Use `--no-silver-cache` to prove everything again: nothing is read, and only proofs and findings are saved. |

Pork prints analysis verdicts to standard output and diagnostics to standard
error. To inspect the exact C input sent to the prover, run the quick-start
example with `--keep-c`:

```sh
./build/pork --silver --keep-c build/proof-inputs example.cpp -- -std=c++20 -Iinclude
```

This keeps numbered files such as `build/proof-inputs/silver_1.c`. Use them
to inspect the translation or investigate a Silver finding. With
`--keep-c`, Pork bypasses the cache so the C files are actually generated.
Use a fresh output directory to retain files from multiple runs.

## Documentation and tests

- [Release notes](RELEASE_NOTES.md): what changed in each version.
- [Analysis flow diagram](docs/analysis-flow.md): from source to verdict, with the steps of Silver.
- [Verification confidence matrices](docs/verification-confidence.md), covering
  what each level promises, how it is tested, and where the evidence ends.
- [What each level covers](docs/coverage.md), by kind of error, including
  what no level covers.
- [How Pork checks rules from the Clang AST](docs/verification-confidence.md#how-pork-checks-rules-from-the-clang-ast),
  with examples for Stone, Bronze, and Silver.
- [Quick start for new code](docs/quick_start.md): the order of work that
  reaches Stone, Bronze and Silver fastest, for a person or an AI assistant.
- [Help entries](docs/help/README.md): what to write instead, for common verdicts.
- [Writing code that Silver can prove](docs/provable_code.md): contracts,
  loops and bounds that keep proofs fast, hot loops proved by induction
  without losing speed, preconditions that cannot wrap around, lengths from
  data you do not trust, also as rules for a code generator.
- [Reference](docs/reference.md): annotations, trust files, output and
  options.
- [What Stone sees](docs/what_stone_sees.md): why a view read after a call on a port is rejected,
  with a program where it goes wrong, and what to write instead.
- [Stone's loan model](docs/stone_model.md): the guarantee, the model, the
  summaries and the principles for trust.
- [Bronze data flow](docs/bronze.md): what the levels mean together, the
  derived flow, requirements and the dependency oracle.
- [The Silver implementation](docs/silver.md): how C++ is translated to C,
  the models of the std types, and the provers.
- [Gold](examples/gold/README.md): what the extra question proves, with
  examples, and the [corpus measurement](docs/gold-corpus.md).
- [Diamond](docs/diamond.md): a replacement proved to return what a
  named reference returns, and its limits.
- [Shield](docs/shield.md): coverage of a built executable, the build
  profile and how a delivery is checked.
- [Local ownership](docs/local-ownership.md): the experimental
  `--local-owners` checks for `new` and `delete` within a function.
- [Test corpus](corpus/README.md), with examples tied to specification rules.

Run the test suite with `ctest --test-dir build --output-on-failure` from
the Pork repository.

## License

[Mozilla Public License 2.0](LICENSE). Copyright 2026 Mathias Anlér.

## Author

Mathias Anlér

Developed with assistance from Codex and Claude.
