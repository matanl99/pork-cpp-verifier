# Pork reference

Annotations, trust files and options, with what each one does. For the
order of work when writing new code, see the [quick start](quick_start.md).
For the rules themselves, see the specifications:
[Stone](../spec/1_stone.txt), [Silver](../spec/2_silver.txt) and
[Bronze](../spec/3_bronze.txt); for the levels above them,
[Gold](../examples/gold/README.md), [Diamond](diamond.md) and
[Shield](shield.md). `pork --help`
lists every option.

## Configuration

For source analysis, Pork reads `$XDG_CONFIG_HOME/pork/config.toml`
(normally `~/.config/pork/config.toml`) and then `pork.toml` in the current
working directory. Each project setting overrides the corresponding user
setting. Neither file is required. With no settings, Pork checks Stone and
declared Bronze dependencies without running a prover.

```toml
[analysis]
level = "all"
jobs = 8

[silver]
timeout = 15
budget = 60
```

Command-line options take precedence, including options read from an
`@file`. A level flag replaces the configured level, so `--silver` selects
Silver even when the file requests `all`. Use `--silver=false` for the
default Stone and Bronze checks while keeping the configured job count.

```sh
pork file.cpp -- -std=c++23
pork --silver --silver-timeout=20 file.cpp -- -std=c++23
pork --config=ci.toml file.cpp -- -std=c++23
pork --no-config file.cpp -- -std=c++23
```

`--config=FILE` loads only the named file. `--no-config` skips both files.
Choose at most one of these flags. To run test scripts directly, set
`PORK_NO_CONFIG=1` to skip automatic discovery. An explicit `--config=FILE`
still works. CTest sets this variable for the suite. The corpus tests also
pass `--no-config` so cached results are independent of local settings.
Shield uses its own explicit options.
An unreadable file, invalid TOML, unknown key or wrong value type stops
analysis with exit code 2. See the [example file](../examples/pork.toml).

| Table | Keys | Meaning |
|---|---|---|
| `[analysis]` | `level` | `"bronze"`, `"silver"`, `"gold"`, `"diamond"` or `"all"`. Bronze includes Stone. |
| `[analysis]` | `jobs` | Number of translation units in parallel. Zero selects the automatic limit. |
| `[silver]` | `prover`, `effort` | Strings accepted by `--silver-prover` and `--silver-effort`. Gold and Diamond require CBMC. |
| `[silver]` | `jobs`, `memory`, `timeout`, `budget`, `hunt` | Integers for the corresponding `--silver-*` options. Times are in seconds and memory is in MB. |
| `[silver]` | `eva`, `fuzz_reach`, `strict`, `counterexample` | Booleans for `--silver-eva`, `--silver-fuzz-reach`, `--silver-strict` and `--silver-counterexample`. |
| `[output]` | `ai_output` | Boolean for `--ai-output`. |
| `[output]` | `progress`, `color`, `hints`, `silver_findings`, `summary`, `assumptions` | Strings accepted by the corresponding options, e.g. `summary = "no"`. |

Pork validates all three tables and applies the Silver settings only when
Silver or higher is selected. Omit `eva` and `fuzz_reach` to let Pork detect
the tools. An explicit `false` disables the step. Use `budget = 0` to
disable the shared time limit even when Silver auto is enabled.

## Output

Use `pork --ai-output --silver file.cpp -- -std=c++23` to see which
functions still need work. Pork shows each function below the requested
level, including trusted bodies and unmet Bronze dependencies. The default
target is Stone with any declared Bronze dependencies. A proof with a size
bound, a restricted domain, assumptions or entry requirements stays visible
even when it reaches the target.

The compact report groups identical verdicts with the same reason and
shows the first five locations and names with the total count. The final
summary still covers all functions. It counts assumptions by kind across
the full verdicts, once per function and assumption as in `--verdicts-out`,
before grouping trusted names. Use `--explain=HLP-…` for help or rerun
without `--ai-output` for traces and all names. Exit codes and JSON output
are unchanged.

The defaults are `--progress=no`, `--color=never`, `--hints=yes`,
`--silver-findings=first`, `--summary=yes` and `--assumptions=short`.
An explicit setting in `[output]` overrides these defaults and a command-line
option overrides both, in either order. The compact view omits routine
warnings, cache reports and automatic induction statistics. Errors and
violated requirements still go to stderr.

By default Pork writes one line per function on stdout, sorted by file and line:

```
file:line:col: name: diamond[: assuming a, b]
file:line:col: name: gold[: assuming a, b]
file:line:col: name: silver: not gold: <reason>
file:line:col: name: silver[: assuming a, b]
file:line:col: name: bronze[: assuming a, b]
file:line:col: name: stone[: assuming a, b]
file:line:col: name: stone: not silver (<kind>): <finding> at file:line
file:line:col: name: stone: not silver (error): PORK_EQUIVALENT: <difference>
file:line:col: name: stone: not bronze: <output> depends on <input>, which PORK_DEPENDS does not allow
file:line:col: name: trusted
file:line:col: name: not-stone: <reason> [HLP-…]
```

The `<kind>` of a function that is not silver is one of `error` (a finding),
`contradiction` (the preconditions can never hold), `model limit`,
`not supported yet` (missing implementation), `outside Silver` (a named
rule excludes the form), `not supported` (for example a missing contract),
`callee` (it relies on a function that is not proved) or
`no answer` (the prover gave no answer within the limits). Only `error` and
`contradiction` are answers about the code. The others mean that the
function was not checked, and a line under the verdict names what was left
unchecked.

A reason may end with a help entry such as `[HLP-SPAN-1]`.
`pork --explain=HLP-SPAN-1` prints it (see the [help entries](help/README.md)).
`--hints=no` leaves them out.

Use `--gold` for [Gold](#gold) or `--diamond` (also spelled `--all`) for
both Gold and [Diamond](#diamond). The last line on stdout counts the
functions reaching each level or higher
(`pork: 5 functions: 4 stone, 1 bronze, 1 silver, 1 not-stone`; with
`--gold` also `0 gold` or more, with `--diamond` also `0 diamond` or
more).
`--summary=no` leaves it out, and `--summary=units` also lists the classes
and files with their Stone counts. When the same field is the first reason
for rejection for more than half the methods of a class, its line names
the field, the rule and the number of methods affected.
`--reasons-out=<file>` writes
every reason per function as JSON ([reasons.md](reasons.md)), and
`--verdicts-out=<file>` every verdict with its assumptions and their kinds
(trusted, input/output, model bound, derived; [verdicts.md](verdicts.md)),
after a proof event line per Silver proof as it finishes.
`--dump-loan-summary=<function>` prints the loan summary of that function
and of the lambdas in it to stderr ([stone_model.md](stone_model.md#own-code)).

`--stack-usage=<dir>` reads the `.su` files that clang's `-fstack-usage`
wrote for a build of the same sources (any depth under `<dir>`), and puts
under each Silver, Gold or Diamond verdict a line
`stack <= B bytes (frames from <dir>)`: the stack one call uses, its frame
and everything below it, recursion counted at the depth its proof
unrolled (SLV-250 to SLV-253). Otherwise the line is
`stack unknown (<reason>)`: an indirect call, a callee without a body or a
stack size, a dynamic frame, recursion without a proved depth. A
function the build inlined everywhere counts 0, as an assumption the
verdict names. Library functions without a body and the routines the
compiler inserts need sizes from `--stack-summary=<file>`, with lines
`stack <name> <bytes>` and `inserted <bytes>`. The name is the mangled
one (a single signature) or the qualified name Pork prints in its
reasons, such as `std::__throw_logic_error` or `operator new`, copied as
it is: that line covers every overload, and a mangled line for the same
function wins over it. A line whose name no called function without a
body has changes nothing, and Pork warns about it on stderr
(`stack summary name '...' matches no called function without a body`).
Pork has none built in,
so without an `inserted` line every bound is unknown.
`tools/stack_summary.py` computes such a file from the installed shared
libraries (x86-64 ELF: by default the compiler's libstdc++, libc, libgcc_s
and libm; `--lib` to name others): for each function, the largest of the
stack it has taken at each instruction a path from its entry reaches,
plus the red zone there or the bound of what it calls or jumps to, through
the PLT and GOT, function pointers passed in argument registers
(`lea f(%rip)`, followed to every function they may hold), static functions found by their
unwind entries, an IFUNC by the largest of the implementations its resolver
can return. A name is the default version a program links against
(`memcpy` is `memcpy@@GLIBC_2.14`); `name@VERSION` names another. A
function the walk cannot bound (an indirect call or jump, other than a
jump to `base + (index & m) << s` built in straight-line code, or through
a register whose values the walk knows on every path to it (functions,
or addresses computed from a mask, shifts, `lea` and `add`, each an
instruction of the function), recursion, a dynamic frame, a write of `%rsp`
it does not know, `%rsp` restored from an `%rbp` that is not the
function's frame pointer, paths that meet with different stack offsets,
a stack that grows in a loop, a ret with stack still taken, an IFUNC resolver
that reads a table or other data than glibc's CPU features) is left out,
with the reason on stderr, and the exit code is 1. A helper that pops its
frame and jumps back is a loop, not recursion, and the code after a call
that cannot return is not that call's path. A landing pad (from the
function's exception table) is a path too, from the call that throws. Calls into the routines
that only end the program (abort, glibc's fatal-error exits,
libstdc++'s `std::terminate` and `__cxa_call_terminate`, whose terminate
handler is not followed, and the functions that cannot return and whose
every path leads into one of them without calling anything that may
throw) are left out: the
line then reads `stack-nonfatal` or `inserted-nonfatal`, and pork adds
the assumption `the fatal-error path is not taken` to the verdict
(`--count-fatal-paths` walks them instead). In `operator new`, the call of
the new handler is left out too, and the line reads `stack-...-nohandler`:
pork uses it only when the program never names `std::set_new_handler`.
`--depth ROUTINE N` bounds the call cycles through one routine (an
exported name, or `libc.so.6+0x...` as the reasons print it) to N
activations of it at once: the file gets `depth ROUTINE N`, the lines
that rely on it get `-depth`, and pork names the assumption `the call
cycle through ROUTINE is at most N deep`. Nothing is assumed without it.
A `depth` line written by hand may name the routine as a `stack` line
does: a linker name, `name@VERSION`, a qualified name such as
`tally::bump` or `operator delete[]`, or `libc.so.6+0x...`.
On a current glibc, malloc, free, `operator new` and `delete` need it:
`_int_malloc` and the per-thread cache set-up call each other (the
reasons name the set-up by its address). In glibc's source the set-up
marks the thread's cache as being set up before it allocates the cache,
so the allocation inside it does not set up again; that is one level
(`--depth <set-up> 1`). That reading of the source is help for choosing N,
not a promise: check it for the glibc you ship with. The throw helpers
also meet a cycle in libstdc++ (`__cxa_allocate_exception`, whose
emergency pool throws when its lock fails), and then the slow path of
`__tls_get_addr` in the dynamic loader, which calls through a pointer;
the assert helper calls through pointers in stdio. The tool follows the
loader's allocator pointers (`__rtld_malloc`, `__rtld_calloc`,
`__rtld_realloc`, `__rtld_free`) to the two values rtld stores into each
(its minimal allocator and libc's function of that name): such lines get
`-rtldmalloc`, and pork names the assumption `rtld's allocator hooks hold
only what rtld stores into them by name: its minimal allocator or libc's
malloc, calloc, realloc and free`. The tool checks that nothing else in
the loader names a hook's address,
but a store through a pointer to a neighbouring object is not seen: that
is part of the assumption. The same slow path calls rtld's
mutex lock and unlock through pointers; the tool follows them to the
values rtld stores there (its no-op stub, and libc's
`pthread_mutex_lock` and `pthread_mutex_unlock`, which it looks up by
name): such lines get `-rtldmutex`, and pork names the assumption
`rtld's mutex hooks hold only what rtld stores into them by name: its
no-op stub or libc's pthread_mutex_lock and pthread_mutex_unlock`, with
the same checks of the slots' address. Past them, on a current glibc,
the slow path calls `__rtld_realloc` through a pointer, so these helpers
stay unknown; give those by hand if you have better knowledge. The numbers are those of the libraries read: compute the
file again on the machine and toolchain you ship with. The frames
are those of the build that wrote them: build with the flags and
optimisation you ship. GCC's `.su` form is refused.

A throw runs the unwinder on top of the stack at the throw. A function
that reaches a throw expression, or a call of a function marked `throws
<name>` in the summary data (the built-in data marks every `operator new`
and `operator new[]`, also the nothrow forms, which catch a throw inside, `__cxa_throw`,
`__cxa_rethrow`, `std::rethrow_exception` and libstdc++'s `std::__throw_*`
helpers), adds the line `unwind <bytes>`: the stack `_Unwind_RaiseException`
and the personality routines use. The verdict names it (`the unwinder uses
<= <bytes>`). Without that line such a bound is unknown. Pork and
`tools/stack_summary.py` do not compute the number: measure it for your
toolchain and give it in your `--stack-summary` file. A `stack` line you
give for a function that may throw, without a `throws` line for it, is
taken to include the unwinder: add `throws <name>` unless it does.
`tools/stack_summary.py` does not walk into the unwinder
(`_Unwind_RaiseException`, `_Unwind_Resume`, `_Unwind_Resume_or_Rethrow`,
`_Unwind_ForcedUnwind`): a call of one counts its return address, and a
function whose walk reaches one, also through a landing pad, gets a
`throws <name>` line next to its `stack` line. An inserted routine that
reaches one makes the `inserted` line unknown.

Inlining can make the bound conservative. Pork gets calls from Clang's
syntax tree. A `.su` file lists frame sizes without saying which calls
the compiler inlined. If the build emits a separate copy of a function
and also inlines it into a caller, Pork still counts the call on top of
the caller's frame. For example, two functions with 16 KiB frames may
reuse the same stack space after inlining or need both frames at once.
Pork keeps the larger bound, which can exceed `--stack-limit`.

Each place in such a function that starts a thread (a local std::thread
joined right after, a local std::jthread, `emplace_back` on a vector of
std::jthread) gets a line `thread at <file>:<line>: stack <= B bytes`
for the thread's own stack: the entry function's bound plus the start
routine's use, the summary line `thread <bytes>`. A caller gets the lines
of every place it reaches, too, as `thread at <file>:<line> (in F)`.
`std::async(std::launch::async, f, ...)`, with that policy written out, is
such a place too, with the summary line `async <bytes>` for the library's
start routine; on the caller, the call and the get(), wait() and
destruction of its future (a local used only that way, or the call
itself) take the line `async-caller <bytes>`. A function that reaches any
other std::async, or a get() or wait() of another future, has no bound: a
deferred task may run on its stack.

`--stack-limit=<bytes>` (also `K` or `M`) makes a Silver, Gold or Diamond
verdict whose bound is over the limit, or unknown, or one of whose threads
needs more than `--thread-stack=<bytes>` (8M by default), into
`not silver (stack limit)`, naming every failure; the stack lines stay.
Each function is checked by its own bound (SLV-256, SLV-257).

`--heap` (with `--silver`) puts under each Silver, Gold or Diamond verdict
a line about the heap one call uses, in bytes requested from the
allocator (SLV-258 to SLV-261). A function that allocates nothing (as
`--allocation` would say) gets `heap <= 0 bytes (requested)`. A function
whose allocations are `new`, `new[]` and `std::make_unique` gets a bound
from separate proofs that count them (`heap <= 24 bytes (requested)`,
with `assuming libstdc++ allocation sizes`); releases are counted only
at the `delete` of a local owner so far, so a bound can be larger than
needed, never smaller. A `std::vector` of scalars is counted for
`push_back`, `emplace_back` and `reserve`, by libstdc++'s growth rule. So
is a `std::string` the function builds, for construction from a literal,
`push_back`, `reserve`, `append` and `+=`, from libstdc++'s 15-character
small string; growing an input string gives `heap unknown (the capacity of
input string 's' is not known)`. Anything else (the other vector and
string operations, which are planned, a throw, a trusted call) gives `heap unknown (...)` with the
reason. The line is information, not a condition of the level, and the
extra proofs never change a verdict.

Diagnostics and broken requirements go to stderr.

**Exit status:** 0 when no requirement is broken, 1 when at least one is
(`PORK_STONE` or `PORK_DEPENDS`), and 2 when the analysis could not run (a
compile error, a missing trust file).

### Marks, summary and progress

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
read it.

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

With `--stack-usage`, the short form groups missing standard library
frames by count. For example, `su has every frame (16 missing std frames
counted as 0)` assumes the build's files are complete. A callee may
have been inlined everywhere. Only its own frame counts as zero, and
its calls still contribute to the bound. Project functions, including
specializations in `std`, keep their names. Use `--assumptions=full` or
`--verdicts-out` for the individual library names.

### Generated files

| When | Files | How they are used |
|---|---|---|
| Configure and build Pork | `build/pork`, `build/pork_unit_tests`, and `build/compile_commands.json` | Run `pork` to analyze code and use CTest to run the test suite. The compilation database records the compiler flags for Pork's own sources. To analyze another project, use that project's database. |
| Configure Pork | `build/generated/std.txt` and `build/generated/StdSummaries.cpp` | CMake copies the standard-library loan summaries and embeds their contents in the executable through the generated C++ source. Edit `summaries/std.txt` to change the build input. |
| Run Silver | Temporary C programs and prover output | Pork passes the generated C to CBMC or ESBMC and reads the prover's result before cleaning up the temporary files. ESBMC also receives a temporary compatibility header. |
| Run Silver with caching enabled | JSON files under `$XDG_CACHE_HOME/pork/silver`, or `~/.cache/pork/silver` by default | Pork reuses stored prover results for matching inputs and settings. Use `--no-silver-cache` to prove everything again: nothing is read, and only proofs and findings are saved. |

Pork prints analysis verdicts to standard output and diagnostics to standard
error. To inspect the exact C input sent to the prover, run a file with `--keep-c`:

```sh
./build/pork --silver --keep-c build/proof-inputs example.cpp -- -std=c++20 -Iinclude
```

This keeps numbered files such as `build/proof-inputs/silver_1.c`. Use them
to inspect the translation or investigate a Silver finding. With
`--keep-c`, Pork bypasses the cache so the C files are actually generated.
Use a fresh output directory to retain files from multiple runs.

## A CMake project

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
`pork --help` for more options.

## Annotations

Include `<pork/annotations.hpp>` (C: `<pork/annotations.h>`, [below](#in-c)). In an ordinary build every annotation
compiles to nothing: conditions are type-checked but never run. When Pork
analyses the code it defines `PORK_ANALYSIS`, and the annotations become
calls Pork recognises. Contracts stand first in the function body, before
any other statement. Pork recognises only the contract functions that its
own header declares: a project function annotated `"pork::pre"` or with
another contract annotation is an ordinary function (STN-256).

Put `PORK_STONE`, `PORK_TRUSTED`, `PORK_INTERFACE_CONTRACT` and
`PORK_EQUIVALENT` on the first declaration or on the definition. For
`PORK_QUEUE`, put the marker after the class key, as in `class PORK_QUEUE Q`.
If Clang discards a marker on a redeclaration after the definition,
Pork stops with an analysis error (exit 2) before reporting verdicts.

### In C

C code includes `<pork/annotations.h>` (C11 or C23). It has `PORK_PRE`,
`PORK_LOOP_INVARIANT`, `PORK_ACTIVE`, `PORK_EQUIVALENT`, `PORK_STONE` and
`PORK_TRUSTED`, which work as in C++. Compiled as C++, the header includes
`<pork/annotations.hpp>`.

```c
#include <pork/annotations.h>

int half(int a) {
  PORK_PRE(a >= 0);
  return a / 2;
}

unsigned bits(unsigned v, unsigned lo, unsigned hi);  /* one bit at a time */
PORK_EQUIVALENT(bits) unsigned bits_masked(unsigned v, unsigned lo, unsigned hi);
```

`PORK_POST`, `PORK_OLD`, `PORK_UNCHANGED`, `PORK_DEPENDS` and
`PORK_INVARIANT` are C++ only: their forms need lambdas, templates or
member functions. In C, state what a function computes with a reference
function and `PORK_EQUIVALENT` ([Diamond](diamond.md)). An `assert` first
in the body is also a precondition in C (see below). Other compilers than
Clang see empty attributes; `PORK_PRE` and `PORK_LOOP_INVARIANT` check the
condition's type without evaluating it.

A struct of C is a value type when its fields are value types, structs of
C or fixed arrays of them (STN-260). It may be a parameter, a return value,
a local and a `const struct S *` or `struct S *` parameter, and Silver
translates it as itself (SLV-200). Braced and designated initializers and
compound literals `(struct S){...}` are allowed; a local without an
initializer is written field by field before it is read, a nested struct
field as a whole. Still rejected, each with a reason that names the
field: bit-fields, flexible array members, anonymous members, packed
structs, `_Atomic`, `volatile`, union fields, unions, the address of a
compound literal, `memcmp` over a struct (compare the fields), and
pointer fields other than two. A `const T *` field is an observing
pointer, borrowed as in C++ (STN-172): null until tested, and the struct
never outlives what it points to. A `const struct E *` field to a struct
the unit only declares is a handle (STN-181). Silver translates a
`const T *` field as a pointer and checks reads through it (SLV-201); a
struct with a handle field is Stone but not Silver yet. `struct S s; init(&s);` is accepted when `init` writes every
field of `*out` before it reads one and uses `out` only as `*out` and
`out->f` (the out-pointer form of STN-17, as `int x; init(&x);`). A
`const struct E *` to a struct the unit only declares is Stone
(STN-181) but not Silver, as in C++.

### `PORK_STONE`: a requirement

```cpp
PORK_STONE int scale(int v);
```

The function must be Stone. Assumptions are allowed. Otherwise Pork writes a
compiler-style error on stderr and exits with status 1:

```
a.cpp:8:16: error: 'req' is marked pork::stone but is not-stone: uses variable 'g' with static storage
```

It works on a declaration in a header (it applies to the definition) and on
a template (it applies to every instance). Use it in CI to keep code from
falling out of Stone.

### `PORK_NO_ALLOC` and `--allocation`: allocates nothing

```cpp
PORK_NO_ALLOC int caller(std::vector<int>& v);
```

With `--allocation`, every verdict of Stone or above gets a line saying
whether the function, or anything it calls at any depth, may allocate
(STN-270):

```
a.cpp:12:6: fill: stone: assuming std::vector
  allocates: std::vector::push_back at a.cpp:13 (in fill)
a.cpp:15:5: caller: stone: assuming std::vector
  allocates: std::vector::push_back at a.cpp:13 (in fill)
a.cpp:7:5: sum: stone: assuming std::vector
  allocates: nothing
```

The line names the first allocation in source order, followed into the
functions called, and says which function it is in. A call the source does
not write as a call, such as a copy or a destructor, is named with its
signature and marked `implicit` (`std::basic_string::basic_string(const
std::basic_string<char> &) at a.cpp:4 (implicit, in f)`). An operand that
is not evaluated, as in `sizeof(std::string("abc"))`, and pork's contract
macros call nothing.
The answer goes by name, not by path: `push_back` after `reserve` still
counts. These may allocate:
- `new` (not placement `new`), `operator new` and the C allocators;
- `throw`, since the exception object is allocated;
- calling a coroutine;
- a library function that is not listed as allocating nothing in
  `summaries/std-alloc.txt`. A listed function that may throw, such as
  `std::vector::at`, still allocates its exception. A listed operation
  on values of other types (`std::optional`'s constructors, `std::min`,
  `std::find`, `std::sort`) allocates when what it does to them does: a
  comparator or an element's copy constructor that allocates is
  followed, and an element of a std class that is not listed (such as
  `std::string`) allocates;
- a trusted function, a function whose body is not in the run, and a
  call whose targets are not all known: a dispatching call, unless the
  class is in an unnamed namespace (then every override is followed), or
  a function pointer whose targets the unit does not know;
- a `static` or `thread_local` local whose destructor is not trivial.

Destructors, copy constructors and the bodies of lambdas are followed like
any other call. Freeing memory (`delete`, `free`) is not allocation.

`PORK_NO_ALLOC` makes the answer a requirement, as `PORK_STONE` makes Stone
one (STN-272). It is checked with `--allocation` or without it, also on a
declaration in a header:

```
a.cpp:15:19: error: 'caller' is marked PORK_NO_ALLOC but allocates: std::vector::push_back at a.cpp:13 (in fill)
```

A function below Stone with the mark is an error too (`... but is not
Stone`). On a `PORK_TRUSTED` function the mark is believed. Callers then
count the call as allocating nothing, and say so: `allocates: nothing
(assuming no allocation in f)`.

### `PORK_TRUSTED`: trust without analysis

On a declaration or definition. A definition gets the verdict `trusted`,
and its body is not analysed. Callers carry the assumption by name:
`stone: assuming sensor`. Silver needs a C contract for it (see
[Calls and contracts](#calls-and-contracts)).

On a private field it marks a C library's handle (a `void*`, a pointer to
an opaque struct, a file descriptor) that the class keeps to itself
(STN-257). The class is then a type for its users, and their verdicts say
`assuming trusted field Channel::handle_`; the summary line counts the
trusted fields with the trusted functions:

```cpp
class Channel {
 public:
  PORK_TRUSTED static std::optional<Channel> open(std::string_view endpoint);
  PORK_TRUSTED Channel(Channel&&) noexcept;
  PORK_TRUSTED ~Channel();
  Channel(const Channel&) = delete;
  Channel& operator=(const Channel&) = delete;
  PORK_TRUSTED int send(std::string_view text);

 private:
  PORK_TRUSTED void* handle_ = nullptr;
};
```

Only trusted member functions may name the field (not a lambda or local
class inside them); the class has no friends; each constructor is trusted
or the field has an initializer; copy and move are deleted or trusted; a
written destructor is trusted. Otherwise the type is rejected with the
condition that fails. A moved-from object is used after `std::move` as any
other.

### `PORK_EFFECT`: what a trusted function touches

A call of a trusted function is checked against the worst case: it may
write through every argument and keep a loan of each. A caller that passes
a borrowed argument may then be rejected although the function only reads
it (`s.sent += s.out.send(line);`: "operands 'handle_' and 'line[*]' ...
may be the same object"). Next to `PORK_TRUSTED`, `PORK_EFFECT(word)` says
what the function does instead, in the words of the std summaries
(STN-258):

```cpp
  PORK_TRUSTED PORK_EFFECT(self) int send(std::string_view text);  // changes only *this
  PORK_TRUSTED PORK_EFFECT(reads) int pending() const;             // writes nothing
```

- `reads`: reads its arguments and the object, writes nothing, keeps no
  loan of any of them.
- `self`: as `reads`, and changes the object itself (the handle), not
  through what it holds. A view into the object does not survive the call.

The mark is all the function does: a call of it is not a call that may
reach a polymorphic object, also when the object is one. A virtual
function's mark applies to a call by qualified name (`r.Reader::count(v)`),
which runs that function; a call through the object may run an override
and keeps the worst case.

The loan model uses it as the function's summary, in the same form as a
summary from a receipt, and every caller's verdict says what was declared:
`assuming Channel::send (changes only the object, reads its arguments,
keeps no loan)`. Without the mark the worst case applies, as before. The
mark is an error on a function Pork analyses (Pork derives its effects),
with a word that is not one of the summaries' words, with a word not
supported here yet, with `self` on a function without an object, on a
function whose result is not void or a number, and on one with a pointer
parameter.

The mark is easier to get wrong than `PORK_TRUSTED`, and the error does
not show in the callers' code: a wrong word makes a caller Stone that
should not be. "Keeps no loan" is false for ZeroMQ when a message is sent
without copying (`zmq_msg_init_data`): the library keeps the pointer to the
buffer until it has sent it, so the caller may not change or free the
buffer meanwhile. Such a wrapper must not be `PORK_EFFECT(self)` or
`reads`; leave the mark out, so the worst case applies.

### Where a mark may stand

Each mark stands where a rule reads it (STN-259): `PORK_TRUSTED` on a
function or a field, `PORK_QUEUE` on a class, the other marks on a
function. Anywhere else, or with a misspelled `pork::...` annotation, the
analysis stops with an error at the mark, for example
`error: pork: PORK_TRUSTED on a variable has no effect: it marks a function
or a field (STN-259)`, so a mark is never accepted without effect.

### `PORK_PRE`: preconditions

```cpp
int ratio(int x) {
  PORK_PRE(x > 0);
  return 100 / x;
}
```

The condition is a pure expression under the Stone rules. Calls of Stone
functions are allowed. Several `PORK_PRE` may follow each other. Silver
assumes the precondition inside the function and checks it at every call.

The condition converts to `bool` implicitly, in an ordinary build as in
the analysis (as `PORK_POST`'s does). A type with only an `explicit
operator bool`, such as `std::optional`, `std::unique_ptr` and
`std::function`, does not compile there; write what the condition means:

```cpp
int first(const std::optional<int>& o, const std::unique_ptr<int>& p) {
  PORK_PRE(o.has_value());  // not PORK_PRE(o)
  PORK_PRE(p != nullptr);   // not PORK_PRE(p)
  return *o + *p;
}
```

`static_cast<bool>(x)` also works, but says less about what is required.

### `assert`

`assert(c)` from `<cassert>` or `<assert.h>` works without Pork's
annotations, also in C.

- **First in the body** (before or among the contracts) it is a
  precondition, like `PORK_PRE`.
- **Further down** it is a check that Silver must prove
  (`not silver (error): assertion 'c' at file:line`).
- With `NDEBUG` there is no assert left. Pork analyses the build that the
  compilation database describes.

The condition must be a pure expression. The rest of the macro's expansion
belongs to libc and is not checked.

### Proof bounds

Use one `PORK_PROVED_FOR` with the opening contract annotations. For example,
with two 32-bit unsigned parameters you can limit both operands and their product.

```cpp
PORK_PROVED_FOR(x <= 4000 && y <= 4000 && x * y <= 160000);
```

Write a pure expression on entry parameters. You can read `.size()` on
a modeled standard container or view passed as a parameter or reached
through its fields. In an ordinary method the same size read can start
at a field of the receiver, as in `PORK_PROVED_FOR(items_.size() <= 4)`
or `PORK_PROVED_FOR(this->team.players.size() <= 8)`. For example, use `PORK_PROVED_FOR(line.size() <= 4)`
for a `std::string_view` or `PORK_PROVED_FOR(world.players.size() <= 8)`
for a vector field. This condition applies only to the fallback proof.
It does not change the model capacity or impose a size limit on callers.
Other calls, including a user-defined `size()`, local variables, other uses of `this`
and side effects are unsupported. Pork warns and ignores such a condition
in the opening annotations. It supplies no assumption or fallback domain.
The function and its callers still undergo their usual checks. Errors in
a supported expression, such as possible division by zero, still require
a proof of safety. The return value is available only in
`PORK_POST`.
You can combine `+`, `-`, `*`, `/` and `%` with comparisons and Boolean operators.
C++ types and promotions apply. Unsigned arithmetic can wrap. Put guards
first so the expression itself is defined for every legal input. For example,
`y != 0 && x / y <= 100 && x % y == 0` works for unsigned values. For signed
division and remainder also exclude the minimum value divided by minus one.
An empty range or undefined arithmetic in the annotation fails validation.

Pork tries the full proof under the real preconditions first. A resource
limit can trigger a separate bounded attempt, which can cost another timeout.
A finding remains visible even outside the range. Pork checks that the range
admits an input and reports when the full proof made the annotation redundant.
Cached full proofs take precedence over bounded ones.

If the ordinary precondition check times out or reaches its conflict limit,
a confirmed input satisfying both the preconditions and the range also
establishes that the preconditions can hold in that model. The safety
query and reachability checks still have to succeed.

A restricted proof gives **no guarantee outside the printed range**. The
full attempt and the search for errors can both miss a defect there. For
example, `silver (proved for ticks <= 4)` leaves ticks 5 through 600
unproved when the precondition allows 0 through 600. The summary lists the
functions whose proofs used a range, with their locations and conditions.

If a retry hits a limit, the diagnostic names the attempted condition.
If a proof up to a size bound succeeded, a note reports the failed retry
for all sizes. The original size bound still applies.
Consider a narrower range only if it still covers the intended inputs.
The [JSON report](verdicts.md) separates the declared condition from the
range the proof actually used. Use the `pork/annotations.hpp` supplied
with the Pork executable you run. Pork recognizes its header by its text:
an older or edited copy under a project's own include directory is project
code, and its conditions on `PORK_ANALYSIS` reject the functions of the
translation unit (STN-128).

The annotation imposes no runtime check or obligation on callers. Pork checks
direct callers against the implementation, which can take longer than using
a contract. A restricted equivalence check earns at most Gold. Receipts and
Shield report the restriction and cap the exported level at Stone. Under
`--diamond` an unrestricted one is `diamond` in a receipt's function line
and in Shield (`--shield=DIR --diamond`). Receipts
omit the restricted contract.

In [the multiplication example](../examples/proved_for.cpp),
`PORK_PROVED_FOR(y <= 10)` lets Pork retry a hard proof for small values
of `y`. Calls with larger values remain legal.

```sh
./build/pork --gold --silver-timeout=3 examples/proved_for.cpp -- -std=c++23 -Iinclude
```

A complete proof gets the usual verdict. If only the retry succeeds, expect
a label such as `gold (proved for y <= 10)`. A counterexample at any input
allowed by the contract still counts as a finding.

A restricted proof gives no guarantee for inputs outside its range. Check
the summary for the functions and ranges affected. If you keep a local
copy of `pork/annotations.hpp`, update it with the Pork executable.

### Finding a proof bound

With CBMC, auto enables `--silver-find-bound`. It searches after a Silver safety
query hits its time or conflict limit. The usual hunt, Eva and proof stages run first. A timeout gives no
information about which input values the solver covered. Pork tries fresh
queries. Each successful step requires both a legal input and a proof of
the restricted safety query. Pork widens the first successful 1024 candidate
within the remaining budget and reports the largest verified step for that
candidate. A suggestion leaves the
verdict, `no_answer` and `proved_for` unchanged. If a probe finds an error,
Pork reports it as a finding and clears `no_answer`. Every input in the
restricted query is also a legal input to the original function.

The search considers named integer value parameters of free functions and methods, and
direct arithmetic on two such parameters (`+`, `-`, `*`, `/`, `%`). It tries
1024 first and falls back to 16, with symmetric intervals for signed
parameters. After a successful 1024 probe Pork tries 4096 and 16384, then
65536, 1048576 and 16777216 for individual parameters if their type permits.
Arithmetic candidates stop at 16384 to keep even guarded products in range.
Pork reports the largest verified step and the first larger step left
unconfirmed, if any. An inconclusive query does not disprove that step. A suggestion describes the complete printed condition.
A suggested range can exclude entire branches. For example, `x <= 1024`
excludes any path requiring `x > 5000`. Check that the range covers the
inputs you care about. It does not specify the largest provable range or
impose a precondition on callers.

There are at most six candidates per function and 24 per run. Each costs
up to two additional queries with the ordinary solver limits and cache.
The search runs sequentially after the main batch, even with `--silver-jobs`.
Budget for up to 48 extra queries, each with its own timeout. To reduce
variation from machine load, use `--silver-solver=cadical` with
`--silver-conflicts`. The same conflict limit applies to each search query.
No search runs on a finding or memory limit, or for a function with an explicit
`PORK_PROVED_FOR`. For ordinary methods it can also try
`this->items.size() <= 4` and `<= 1` on direct sequence fields below
the model capacity. In size-bounded models only these receiver suggestions
are tried and the reported proof retains the model bound.
The search skips templates, constructors, destructors,
unconfirmed reachability and proofs relying on other call contracts.
With the flag enabled, a Silver proof timeout or conflict limit shows
`bound search skipped` and the reason if no candidate could be tried.
`bound search inconclusive` lists the conditions actually tried when none
yielded both a witness and a proof. A failed search leaves the original
limit in place. A call contract can admit results the implementation never
returns, so a failed probe under that assumption could report a spurious
counterexample. The search therefore keeps this exclusion.
It does not search for Gold witnesses or Diamond equivalence bounds.

Try it on [an example with two integer parameters](../examples/find_bound.cpp):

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
machine.

### `PORK_POST`: postconditions and modular proof

```cpp
float length(Vec2 v) {
  PORK_PRE(is_vector(v));
  PORK_POST(float r, r >= 0.0F && r <= 2.0F * coord_limit);
  return std::hypot(v.x, v.y);
}

void bump(int& x) {
  PORK_PRE(x < 100);
  PORK_POST(void, x <= 100);  // void function: no result
  x = x + 1;
}
```

- `r` has the function's return type. The condition is a pure expression
  over `r`, the parameters and `*this`.
- A value or `const&` parameter in the condition is its value on entry. A
  `T&` parameter, and `*this` in a non-const method, is its value on exit.
- **In the function**, Silver proves the postcondition at every `return` and
  at the end of a void function (`postcondition of 'f'`).
- **At a call**, the function is used through its contract, not its code:
  the caller proves the precondition and then gets an arbitrary result that
  meets the postcondition. `T&` parameters and `*this` get arbitrary new
  values. What the caller needs to know must therefore be in the
  postcondition. Functions without `PORK_POST` are proved together with
  their callers.
- A caller is Silver only if the postconditions it relies on are proved,
  otherwise `relies on the unproven postcondition of 'f'`.
- With `--gold`, a proved postcondition that rules out some result the
  function could otherwise return makes the function Gold. One that holds
  for every result (`r == r`, `r >= 0 || r <= 100`) leaves it at Silver; see
  [Gold](#gold).

### `PORK_EQUIVALENT`: a replacement of a reference

```cpp
int clamp_byte(int x) { return x < 0 ? 0 : x > 255 ? 255 : x; }

PORK_EQUIVALENT(clamp_byte)
int clamp_byte_fast(int x) { /* without branches */ }
```

- Put the marker on the first declaration or on the definition of the
  replacement. It names a reference function with the same signature,
  except for the [read-only pointer and count form](diamond.md#replacing-a-pointer-and-count).
  If the reference body comes later, forward-declare the reference first
  (for example, `int clamp_byte(int);`). The marker adds no runtime call.
- Silver proves that for every input the reference allows, the function
  returns normally with the same result and the same values in its output
  parameters and receiver. A difference, an input the reference allows but
  the function excludes, or no answer, keeps the function from Silver,
  also without `--diamond`.
- Both functions and the project functions they call must reach Silver.
  The reference must do so on its own. A loop replacement may instead
  reach it through the reference (below). Neither may call the other.
- With `--diamond`, a relation that holds gives `diamond`; see
  [Diamond](#diamond).
- A loop replacement whose own proof holds only up to a size bound can be
  Silver for every length through its reference:
  `silver (via PORK_EQUIVALENT(ref))`. This needs a reference that is
  Silver for every length, rounds that are equal by induction, and rounds
  and loop control that are free of run-time errors on their own (DIA-8).
  It is on by default.
- When no other function calls the replacement and no Gold is asked for,
  the named form is tried before the replacement's own proof. The own
  proof runs only when the named form fails. A replacement that would also
  be Silver for every length on its own is then reported as
  `silver (via PORK_EQUIVALENT(ref))`, not as plain `silver`.
- `--silver-via-equivalent=false` keeps the replacement's own verdict. Its
  receipt then has no `via` line, and the replacement no longer depends on
  the reference in a receipt.
- A library's receipt keeps a via verdict only when the reference is
  exported in the same receipt. Otherwise clients read the replacement as
  Stone, and `--receipt-out` warns: "'I' is Silver via PORK_EQUIVALENT('R'),
  which the receipt does not export".

### `PORK_UNCHANGED` and `PORK_OLD`

```cpp
void tire(Team& t) {
  PORK_UNCHANGED(t.stamina.size());  // same value at every return as on entry
  for (int& s : t.stamina) s = s > 0 ? s - 1 : 0;
}

void record(std::vector<int>& path, int x) {
  PORK_POST(void, path.size() <= PORK_OLD(path.size()) + 1);  // grew by at most one
  if (path.size() < 8) path.push_back(x);
}
```

- `PORK_OLD(e)` inside a `PORK_POST` is the value `e` had on entry.
  `PORK_UNCHANGED(e)` means `PORK_POST(void, e == PORK_OLD(e))`. Prefer
  `PORK_UNCHANGED` when it says enough: it is harder to get wrong.
- `e` is an integer, a `bool` or an enum: a pure expression over the
  parameters and `*this`, not the result. Not in constructors or
  destructors, and `PORK_OLD` is not available in interface contracts yet.
- After a call, the caller knows that `e` has the same value as before.

### `PORK_LOOP_INVARIANT`

```cpp
int floor = 1;
for (int cmd : commands) {
  PORK_LOOP_INVARIANT(floor >= 1 && floor <= 8);  // at the start of every round
  if (cmd == 1 && floor < 8) ++floor;
  if (cmd == -1 && floor > 1) --floor;
}
```

- Only as the first statement of a loop body; elsewhere Silver does not
  translate the function. The condition has no side effect; in a range-for
  it does not read the loop variable.
- Silver checks it at the start of every round, and in a loop proved by
  induction (SLV-125) also assumes it where a later round starts: the loop
  is then proved for any length. It is never assumed without that check.
- Nothing at run time: like the other macros it compiles to nothing.

### `PORK_ACTIVE`: the active member of a union

```cpp
class Num {
  enum class Tag : unsigned char { i, d } tag_;
  union U { int i; double d; } u_;
 public:
  int as_int() const { return tag_ == Tag::i ? u_.i : 0; }
  PORK_INVARIANT(tag_ == Tag::i ? PORK_ACTIVE(u_.i) : PORK_ACTIVE(u_.d));
};
```

- `PORK_ACTIVE(u.m)` is true when `m` is the active member of the scalar
  union `u` (SLV-254). It reads no value. Use it in `PORK_PRE`,
  `PORK_POST`, `PORK_INVARIANT` and `PORK_LOOP_INVARIANT`.
- Silver keeps the active member of every union: initialisation and a
  store to a whole member set it. In C++ a read, a read-modify-write or a
  reference to a member needs that member active, and so does a store to
  a part of it (`u.p.x = 1`). In C another member may be read: every byte
  read shall have been written, and a `_Bool` read shall be 0 or 1.
- An input union has any member active. Without a contract that says
  which, a read of one member is a finding.
- Only a contract: in the program it is `true`, so `pork_invariant()`
  called by a test does not check it. Elsewhere Silver does not translate
  the function.

### `PORK_INVARIANT`: type invariants

```cpp
struct Range {
  int lo;
  int hi;
  PORK_INVARIANT(lo <= hi);
};
```

- It becomes the method `bool pork_invariant() const`, which ordinary code
  and tests can call too.
- Silver adds it at function boundaries, by type: as a precondition for a
  parameter of the type (value, `const&` or `&`) and for `*this`; as a
  postcondition for a `T&` parameter, `*this` in a non-const method and a
  result of the type.
- Inside a function the invariant may be broken for a while. It holds on
  entry and exit: `invariant of 'T' on entry to 'f'` (the caller broke it)
  or `on exit from 'f'`.
- Functions that the invariant itself calls, transitively, are exempt.
- It does not apply to elements of a `std::vector<T>` or to fields of the
  type inside another struct. The outer type's invariant can say that.

### Preconditions that can never hold

Preconditions that contradict each other (`PORK_PRE(x > 5 && x < 3)`, two
`PORK_PRE` that rule each other out, a contradictory `PORK_INVARIANT`) would
make every proof empty. Silver checks in a separate small program that at
least one input meets them, otherwise
`not silver (contradiction): preconditions can never hold`.

### `PORK_DEPENDS`: data flow (Bronze)

```cpp
int invoice(int price, bool discount, int& audit) {
  PORK_DEPENDS(audit, price);            // audit may depend only on price
  PORK_DEPENDS_RESULT(price, discount);  // the result
  audit = price;
  return discount ? price / 2 : price;
}
```

The places are ordinary expressions (parameters, field paths, fields of
`*this`), so the compiler checks the names. A place covers its parts. An
output that may keep its value depends on its value on entry, which must
then be listed. When the requirements hold the verdict is `bronze` (or
`silver`). Otherwise the verdict is `stone: not bronze: ...`, an error goes
to stderr, the exit status is 1, and the function cannot be silver. A flow
that is `not computed` meets no requirement. Without requirements Bronze
changes nothing. `PORK_DEPENDS` uses `__VA_OPT__`, so the analysed code must
be C++20 or later. See [Bronze](bronze.md).

### `PORK_INTERFACE_CONTRACT`: contracts for an interface

Contracts for an interface stand in a contract file of their own, a C++
file analysed together with the others. Each method gets a free function
with the same name, the interface as first parameter (`const I&` for a
const method, otherwise `I&`) and then the method's parameters, with only
contracts in the body:

```cpp
#include <pork/annotations.hpp>
#include "IClock.hpp"
#pragma clang diagnostic ignored "-Wreturn-type"
PORK_INTERFACE_CONTRACT int now(const IClock& self) { PORK_POST(int r, r >= 0 && r < 1000); }
PORK_INTERFACE_CONTRACT void advance(IClock& self, int& t) { PORK_PRE(t >= 0 && t < 100); PORK_POST(void, t < 200); }
```

- A dispatching call proves the precondition and uses the postcondition,
  never an implementation's code. After the call, everything outside the
  function that an implementation can reach (`*this`, context references,
  reference parameters) has arbitrary values. Without a contract:
  `no contract for 'I::f (interface contract)'`.
- Every known implementation inherits the precondition and is proved to meet
  the contract: `does not satisfy the contract of 'I::f': ...`. A caller is
  Silver only if every known implementation is.

### `PORK_QUEUE`: queue ports

A queue port is an interface whose implementation passes each call on as a
message to another thread or process, as a message queue does (STN-207).
Mark the interface, or name it in a trust file with `queue C`:

```cpp
#include <pork/annotations.hpp>
#include <string_view>

class PORK_QUEUE IDataOut {
 public:
  virtual ~IDataOut() = default;
  virtual void publish(std::string_view data) = 0;
};
```

- The interface has no bases and no fields, a virtual destructor, and only
  pure virtual functions.
- Each parameter is a value type that borrows nothing (by value, `const&`
  or `&&`), a `std::basic_string_view` or `std::span<const T>` read during
  the call, a `std::unique_ptr<T>` moved in, or a `std::shared_ptr<const T>`.
  A `T&`, a pointer, a callback or a type that may share writable memory is
  rejected. Each result is `void` or a new value.
- A call through the port is reported as the assumption `queue C`. Pork
  does not check the implementation: it is trusted to copy what it reads
  before it returns and to be called from one thread at a time. An
  implementation in the analysed sources keeps no loan of a parameter
  after the call.

Code that talks to other threads only through queue ports needs no thread
of its own in the analysed code. For the threads Stone code may start, see
[What each level covers](coverage.md#threads-and-tasks).

## Trust and assumptions

Pork trusts some code without analysing it and reports this as an
**assumption** in every verdict that depends on it. Assumptions spread to
callers transitively. `--assumptions=full` lists every trusted name instead
of grouping members by class.

- **The built-in std trust list** (`summaries/std.trust`, built into the
  binary) applies without a flag: containers, `std::string`,
  `std::optional`, `std::expected`, iterators, common algorithms and more.
  `--print-std-trust` prints it, and `--no-std-trust` turns it off.
- **`--trust <file>`**, repeatable and added to the built-in list. One entry
  per line, `#` starts a comment:

  | Entry | Means |
  |---|---|
  | `std::fabs`, `lib::lookup` | A function, by qualified name without template arguments. Members of class templates are named after the template (`std::optional::reset`). |
  | `std::optional::*` | Every member of the class (constructors, operators, ...). |
  | `type std::optional` | A trusted value type: an instance is a value type when all its type arguments are. |
  | `arguments lib::lookup` | A trusted function that writes only through its arguments, like a std function (STN-152). Without it, a trusted function outside std is assumed to be able to write through a hidden reference, so calling it inside an expression is a side effect (STN-109). |
  | `fields lib::Table` | A method of `lib::Table` that does not touch the class's unsafe fields may write its other fields (STN-180). |
  | `view U S` | The project's class `U` is a loan value of the same kind as `S`, which is `std::basic_string_view` or `std::span`, when Pork finds that `U` has the shape of one (STN-173). |
  | `queue net::IDataOut` | The interface is a queue port, as if marked `PORK_QUEUE`: what goes through it is checked not to be shared with another thread (STN-207). |

  Function entries apply only to functions **without a definition** in the
  analysed sources. A function with a definition is analysed anyway.
  The built-in list leaves `operator new` and `operator delete` out on
  purpose: the reason for a raw `new` or `delete` names `std::make_unique`,
  `std::vector` or another owner type first, and a trust file that names
  them is a choice to own objects by hand ([HLP-OWN-1](help/HLP-OWN-1.md)).
- **`PORK_TRUSTED`** on a function of your own (see above).
- **A receipt** of a library that Pork analysed (see below), instead of
  trusting the library's functions.

### Receipts: libraries analysed by Pork

A program that links a library, here `libgeo.a`, often has only the
library's headers. Instead of trusting the library's functions in a trust
file, the library can come with a **receipt**: what Pork found for each of
its exported functions when the library was built.

```sh
# building the library: after libgeo.a is made
pork --receipt-out=build/libgeo.receipt --receipt-library=build/libgeo.a src/geo.cpp
# analysing the program that links it
pork --receipt=build/libgeo.receipt app/main.cpp
```

The receipt is a text file next to the library file. For each function with
external linkage whose body is in the library (not inline, not a template
instance) it gives the full name, the type, the level (`gold`, `silver`,
`bronze`, `stone`, `trusted` or `not-stone`, with the reason), the verdict's
assumptions, and the virtual methods the function may call through a
dispatching call (`dispatch`), except those of a class in an unnamed
namespace, which no program that links the library can override. A function
that allocates nothing, without believing a `PORK_NO_ALLOC` mark, gets
`allocates nothing`; a program's `--allocation` counts a call of a function
the receipt names as allocating unless the receipt says so. The format is described in `core/Receipt.hpp`;
its first line names it (`pork-receipt 2`), and pork refuses a receipt of
another format with what to do: regenerate it with this pork.

Pork reads the library file's symbols: a function the analysis saw but the
library does not define as a function (a file of references or specifications analysed
beside the library's sources) is left out of the receipt, with a note
(`'f' is not defined in --receipt-library=...: left out of the receipt`).
A program that calls it then gets no verdict for it from the receipt. The
library file must be an archive, an object file or a shared library.

With `--silver`, the receipt lists `std.c` followed by each `--contracts`
file in command-line order. Each comment gives the file name without its
directory and the SHA-256 of its contents (`# contract std.c sha256 …`).
You can compare these hashes by hand. Pork ignores them when reading a
receipt and accepts older receipts without them.

When a public header is named (`--receipt-header`), the receipt records its
path relative to the receipt (`../include/geo.hpp`) and its SHA-256, so a
copy of the tree is checked against its own headers. It also records
externally linked function definitions from that header. Regenerate older header receipts
without a body inventory. Matching header bytes alone cannot detect
different macro expansions in inline functions.

Each function also records the target data model and its interface types.
Pork checks those entries against the definitions visible to the caller.
For example, a macro may change the layout of `geo::P` without changing
the header file. A mismatch rejects calls using that interface. Regenerate
receipts that lack these entries before using them with this check.

When the program is analysed:

- A call of a function the receipt gives Stone or better is accepted, and
  the caller's verdict carries `receipt libgeo.a` and the library's own
  assumptions (`std::vector`, `dispatch geo::Sink::put`).
- A call of a function the receipt gives `not-stone` is a reason, with the
  library's reason: `calls 'geo::remember', which the receipt of libgeo.a
  gives not-stone (uses variable 'geo::kept' with static storage)`. A
  trust line does not change that.
- The library's verdict of a function that dispatches assumed that every
  override is Stone. Every override in the program is checked against it:
  `calls 'geo::forward_keep' of libgeo.a, which may call 'Log::put', not
  stone`.
- The call itself is checked as any call of a function in another unit:
  arguments that may be the same object, a null pointer, a loan. The
  receipt carries the loan summary of each function (what it changes, what
  it keeps, what its result borrows, what it requires), so the check is as
  precise as with the library's sources.
- A receipt does not widen what the program trusts: a library function
  whose verdict assumes something the program's run does not trust (a std
  function with `--no-std-trust`, a line of a trust file the program does
  not use) is a reason: `calls 'tally::sum_to', whose receipt from
  libtally.a assumes 'std::array::operator[]', which is not trusted here`.
  An assumption the run cannot classify (a receipt from a pork that wrote
  it in another form) is a reason as well: `... which is of no kind this
  run knows`. Write the receipt again with the pork the program uses.
  For example, a library that joins a local thread under a
  `joinable()` guard can require these entries in the client's trust file.

  ```text
  type std::thread
  std::thread::join
  std::thread::joinable
  ```
- The receipt carries each function's derived flow, so Bronze judges a
  caller as it would with the library's sources: `PORK_DEPENDS` and
  statements without effect (`int hi = 0;` before a call that always
  writes `hi`).

The receipt is tied to one build of the library: the SHA-256 of the library
file in the receipt shall match the file next to it, and the receipt shall
be written by the same version of Pork. The library's public headers can
be tied to it too (`--receipt-header=include/geo.hpp`, repeatable): the
receipt names each by its path relative to the receipt and its SHA-256,
and a header that has changed since is an error as well. Otherwise the
analysis stops with an error (exit 2) that says to write the receipt again.

Silver needs a C contract for each function of the library a proof calls.
A receipt written with `--silver` carries one for each free function the
library proved silver: its precondition is checked at the call, its
postcondition is assumed, and nothing else of its body is known (a
function without `PORK_POST` gives any result). So `div_by(a, 0)` is an
error in the caller and `if (b != 0) return div_by(a, b);` is silver, as
with the library's sources. A function that is Stone but not Silver in the
library, or a member function, has no contract (`no contract for
'geo::bump'`); give one with `--contracts` as for a trusted function.

In a CMake build, `cmake/Pork.cmake` writes and finds the receipts. The
library calls `pork_receipt` (when the consumer has included the module),
which (in the target `<library>_receipt`, part of `all`) analyses the
library's sources after each link and after a change of a header in
`HEADERS`, and writes the receipt next to the library file, named after
the whole file (`libclear.a.receipt`, so a static and a shared library of
the same name do not share one); the program calls `pork_analyse`, which
adds a target `<target>_pork` that analyses it with the receipts of every
library it links, directly or through other targets, after they are
written. A library that links another with a receipt gets it too when its
own receipt is written, and a link in a generator expression
(`$<$<CONFIG:Debug>:leaf>`) gives the receipt, and builds the library for
it, only in the configurations where it holds (with Ninja; another
generator builds it in every configuration); the order of the calls does
not matter, since the module resolves the links at the end of the
configuration. Pork analyses the sources CMake compiles as C or C++ into
the target, also those a linked target gives through `INTERFACE_SOURCES`
and those added after the call: by the source's `LANGUAGE` property, or by
the extensions CMake knows (`.C` among them); a source given by a
generator expression (other than `$<BUILD_INTERFACE:...>`) gets a warning
and is not analysed:

```cmake
# the library's CMakeLists.txt (fetched with FetchContent, say)
if(COMMAND pork_receipt)
  pork_receipt(clear HEADERS include/clear.hpp)   # SILVER for contracts
endif()

# the program's CMakeLists.txt
list(APPEND CMAKE_MODULE_PATH /path/to/pork/cmake)
include(Pork)              # before the targets: compile_commands.json
include(FetchContent)
FetchContent_Declare(clear GIT_REPOSITORY ...)
FetchContent_MakeAvailable(clear)
add_executable(app main.cpp)
target_link_libraries(app PRIVATE clear)
pork_analyse(app)          # cmake --build build --target app_pork
```

The report is `app.pork.txt` in the build directory. Each build directory
has its own library file and receipt, so two configurations with different
flags each get the verdicts of their own build, and a change of the library
gives a new receipt with its next link, as does a change of a header it
is tied to. A verdict of not-stone does not
stop the build; a receipt that does not match its library does.

With a generator that has several configurations in one build directory
(`-G "Ninja Multi-Config"`, `cmake --build build --config Release`), each
configuration's receipt lies next to its own library file
(`Release/libclear.a.receipt`) and its report is `Release/app.pork.txt`.
`compile_commands.json` holds the commands of every configuration, so the
module gives Pork only those of the configuration built (a database in
`build/pork/<config>/`): code under `#ifdef NDEBUG` is judged as that
configuration compiles it, instead of not-stone for a function defined
differently by two commands. An `OUTPUT` of `pork_analyse` should then
name `$<CONFIG>`. Visual Studio and Xcode write no `compile_commands.json`,
so Pork cannot run in their builds.

A receipt says what the library does when its callers keep the rules at the
call. The library cannot know that its callers are checked; a program that
calls it without Pork, or from code that is not Stone, has no such promise.

Trusting something is a decision. `std::hypot`, for example, may set
`errno`, a global, and is pure only under `-fno-math-errno`. Stone does not
check the preconditions of trusted functions: a `std::sort` comparator that
is not a strict weak ordering is still Stone. See
[What each level covers](coverage.md#conditions-on-every-verdict).

## Stone

Stone is an allowlist: everything that is not explicitly allowed gives
`not-stone: unsupported ...`. A wrong no is only irritating, a wrong yes
would break the idea. The rules are in [spec/1_stone.txt](../spec/1_stone.txt),
with the test corpus as executable examples ([corpus/README.md](../corpus/README.md)).

**`--stone-strict`** requires an explicit conversion when an implicit
numeric conversion could change the value (STN-19). The check uses the
target's type ranges and precision, including the signedness of `char`.
It accepts constants that fit exactly. For example, `bool b = 1;` passes
and `bool b = 2;` fails. Pointers also need an explicit conversion to
store or return a bool. Conditions such as `if (p)` remain valid.

```cpp
using Byte = unsigned char;
Byte narrow(int n) { return n; }  // not-stone with --stone-strict
Byte checked(int n) {
  if (n < 0 || n > 255) return 0;
  return static_cast<Byte>(n);
}
```

The check applies at calls, in mixed expressions and when a compound
assignment converts its result back to the destination type. It accepts
`static_cast<Byte>(n)`, `Byte(n)` and `(Byte)n`. A range guard alone does
not change the source type. Use `--silver --silver-strict` to check the
range of explicit integer conversions as well. The two strict options
can be used independently.

A few points that are easy to miss:

- **Templates are judged per instance**, like generics in SPARK:
  `identity<int>` and `identity<Holder>` get a verdict each. Instances used
  in the code are judged, and an explicit instantiation
  (`template double twice<double>(double);`) forces one. A template that is
  never instantiated gets no verdict.
- **Calls** are Stone only when the called function is Stone or trusted.
  This is computed as a greatest fixpoint over the call graph, across
  translation units, so mutual recursion is allowed.
- **Dispatching calls** (virtual, not `Base::f()`, not final) are Stone only
  if every implementation in the sources is. For implementations outside
  the sources the verdict carries `dispatch I::f`.
- **Pointer parameters** (`T*`, `const T*`) are loans. A function that
  dereferences one before checking it gets `stone: requires non-null 'n'`,
  and every caller is checked against that. The same holds for
  `std::unique_ptr` and owning fields (`requires non-empty 'this->p_'`).
- **`throw`** of a `<stdexcept>` type or of the program's own exception
  class ends the function and adds the assumption `throws E` (STN-83).
  Silver must prove that the throw cannot be reached under the
  preconditions, and a Silver verdict does not carry the assumption.
- **The loan model** checks loans and aliasing in general, with one model
  instead of a rule per idiom (STN-62, [Stone's loan model](stone_model.md)).
  It always runs, and Stone needs both it and the rules.
  `--loans=report` gives the same verdict and also writes both verdicts
  under each function (`  loans: ok; local: ok`). Functions of your own
  are summarised from their bodies. The effects of std functions are data in
  [`summaries/std.txt`](../summaries/std.txt), one rule per line with the
  paragraph of the standard. It is built into the binary, and
  `--summaries <file>` adds or replaces rules (format in
  `core/LoanSummaries.hpp`). A missing rule gives the cautious default,
  never a yes.

- **Threads** are rejected (`threads are not supported (STN-169)`) except
  in the forms Stone checks: `std::async` with a local `std::future`, a
  local `std::jthread`, local vectors of either, and `std::for_each`,
  `std::for_each_n` and `std::transform` with an execution policy
  (STN-190, STN-204 to STN-211). Within them no two threads access the
  same object when one of them writes it, and no task outlives what it
  borrows. What a task gets is checked by two properties of its type
  (STN-250): whether it may change thread (a copy, a move, or a loan to
  write) and whether it may be shared (a loan to read, given to several
  tasks at once); a reason names the one that is missing. Code outside the analysis that calls Stone functions from
  several threads is not checked. See
  [What each level covers](coverage.md#threads-and-tasks).

Stone says nothing about values: overflow, division by zero, index bounds
and termination are Silver's. A run without `--silver` says so on its last
line on stderr.

## Bronze

`--flow` writes, for each Stone function, what every output can depend on
and whether it is written on every normal return path:

```
quote: bronze
  flow: return <- d, price
  flow: audit <- price (always written)
```

A name on the right is the value on entry. Control dependencies count. A
call uses the callee's summary, also from another translation unit, and
trusted code without a definition is taken as conservative: everything
depends on everything, and nothing is surely written. Constructs where a
write does not show as a place give `not computed: <why>`. `--flow` itself
changes no verdict; `PORK_DEPENDS` does.

See [Bronze](bronze.md) for the model, and [analysis-flow.md](analysis-flow.md)
for where flow sits in a run.

## Silver

Silver translates each Stone function, with everything it calls, to C and
asks a bounded model checker to prove that no run-time error can happen for
inputs that meet the preconditions. See [the Silver implementation](silver.md)
for the translation, and
[why it goes through C](silver.md#why-c).

### What is checked

Signed overflow, division by zero (integer and floating point), undefined
shifts, floating-point overflow (±inf) and NaN, floating-point to integer
conversions that do not fit, index bounds, preconditions at every call,
contracts, reachable throws, `join()` on a `std::jthread` that is not
joinable, and that loops finish within `--unwind`
iterations (default 64). A loop with a constant count in the code (a
range-for over `std::array<T, K>` or `T[K]`, a counted `for`) gets the bound
K instead, up to `--max-array-unwind` (default 1024). A loop over a vector
gets the vector's bound.

**`--silver-strict`** also rejects unsigned wraparound and integer
conversions that lose the value (`char r = c + 1`, `(short)x`, a negative
`int` to `unsigned`). They are defined in C++, but nearly always wrong
(CWE-190, CWE-197). Intended wraparound, as in hash functions and random
number generators, is then not Silver.

**Declared exceptional exits are not proved yet.** Stone checks a
`PORK_THROWS_IF(E, c)` declaration: its place in the contract prologue,
the exception class and the condition (SLV-244). A declaration that
breaks these rules gives not-stone, for example `only one PORK_THROWS_IF
per function`. Silver does not prove a declared exit yet: such a
function stays `stone: not silver (not supported yet): Silver does not
handle declared exceptional exits (PORK_THROWS_IF) yet`. The declaration
adds no assumption: a function whose body has a `throw` has the
assumption `throws E` from that throw (STN-83), as without a declaration.
The forms that use a proved exit (Gold, Diamond,
receipts and Shield, below) apply once Silver proves it.

### Inputs and bounds

Inputs are arbitrary, but floating-point inputs are assumed finite, and an
enum without a fixed underlying type is assumed to be within its range. A
`std::vector` input has at most `--vector-bound` elements (default 16) and
may grow by `--vector-growth` (default 8). A proof that holds only up to the
bound says so: `silver (up to 16 elements)`. A vector of integers that the
function only uses in place is proved a second time without the bound, and
when that holds the verdict has no parenthesis. `silver` without a
parenthesis holds for every input the types allow.

### Calls and contracts

Everything a function calls is included in its proof, so an error in a
callee is an error in the caller, unless the callee has a `PORK_POST` (see
above). Trusted functions need a C contract: `contracts/std.c` for common
std functions, or your own files with `--contracts <file.c>`. The contract's
name is the qualified name with `::` replaced by `__` and the parameter types
without `const` or `&` appended: `std::hypot(float, float)` becomes
`std__hypot__float__float`, and a function without parameters gets `__void`
(`read_sensor()` becomes `read_sensor__void`), so that a contract never takes
the name of a libc function the prover models itself. Without a contract:
`not silver (not supported): no contract for 'f'`.

### Additional C++ proof for integer expressions (experimental)

```sh
pork --silver --silver-cpp-prove example.cpp -- -std=c++23
```

This opt-in mode requires two successful checks for each selected Silver
function. The ordinary CBMC pipeline runs first and retains its findings.
For each candidate, Pork emits a standalone C++23 function from the typed
Clang expression. ESBMC with Bitwuzla must establish safety and separately
witness every modeled path to a return. These queries share an additional time budget equal
to the prover timeout, capped by the function budget when specified.
Ordinary proof results may come from cache. C++ checks run fresh.

The supported fragment includes free functions, static methods and public
methods in the main file. Nested `if` statements, early returns and ordinary
assignments to integer fields are supported. Each conditional path needs
a witness, including branches that rejoin before the return. The limit is
eight paths, 32 statements per block and 128 expanded control-flow nodes.

```cpp
struct Ratio {
  int numerator, denominator;
  int value() const {
    if (denominator <= 0) return 0;
    return numerator / denominator;
  }
};
```

Each argument and directly read field becomes a separate unconstrained
input. Repeated reads reuse the same input. This covers values beyond
those produced by constructors. A C++ return witness alone need not
represent a reachable object. The ordinary proof retains its own
invariants, size limits and reachability requirements.

- Use one to sixteen inputs including at most eight parameters. Types
  include `bool`, explicitly signed or unsigned characters, and signed or
  unsigned `short`, `int`, `long` and `long long` on LP64 targets.
- Supported expressions use integer and Boolean literals, implicit integer
  conversions, parentheses, comparisons, arithmetic (`+ - * / %`), bitwise
  operators (`& | ^ ~`), logical negation and right shifts by an in-range
  literal. Strict mode adds unsigned overflow checks.
- A direct call to a free helper with a single return expression can use
  the same integer operations. The helper cannot call another function.
- A mutating method can use a simple annotated class invariant. The C++
  check assumes it on entry and verifies it again on each exit.
- For direct `std::vector` fields, the additional check models lengths only.
  It supports `size()`, `clear()` and assigning a Boolean literal to
  `std::vector<bool>` with the count taken from a vector's `size()`.
  The last operation requires both zero and nonzero count witnesses.
  Initial witness lengths respect `--vector-bound`. The additional proof
  omits storage, element contents and allocation. The ordinary Silver
  model retains its own checks and limits.
- Unsupported cases include loops, compound assignment, explicit casts,
  templates, reading mutable fields, bit-fields, inheritance and polymorphism.
  A failed or missing second proof leaves the function without Silver.

Custom C++ headers, observers, racing, replacement proofs, receipt output
and higher grades are incompatible with this option.

### Standalone Silver with ESBMC C++ (experimental)

Install ESBMC with Bitwuzla on PATH. With `int half(int x) { return x / 2; }`
in `example.cpp`, run

```sh
pork --silver --silver-prover=esbmc-cpp-native --silver-function=half example.cpp -- -std=c++23
```

Pork checks Stone first. The Clang adapter accepts a free function defined
in the main file on x86-64 Linux, compiled as C++23 with standard signed
overflow semantics. It must take one to eight 32-bit `int` arguments,
return `int` and contain a single return statement. The supported expression
uses parameters, int literals, parentheses, unary minus and binary
`+ - * / % & | ^` with int operands. Calls, contracts, macros inside the
definition, preprocessing directives within the function, templates, type aliases, attributes and mixed arithmetic are outside this subset.

Pork generates C++ from the typed expression with checks for each
intermediate result. ESBMC must prove safety over unrestricted inputs
and produce a separate witness reaching the only return. A suspected
finding is unconfirmed and leaves the function without Silver. See
`limit.kind` in `--verdicts-out` for the reason.

The runs share the smaller positive limit from `--silver-timeout`
(default 10 seconds at quick effort) and `--silver-budget`. Set
`--silver-memory` to limit each process. This mode works serially,
without CBMC, Eva, fuzzing, racing or fallback.
Use plain `--silver` for the default portfolio.

A complete proof is saved below `standalone-cpp/proofs/` in the Silver
cache directory, and the next run with the same question and the same
tool reuses it without starting ESBMC. Nothing else in the cache
directory is read as a standalone proof: answers saved by the ordinary
prover, by a C++ observer or by an additional proof are stored
elsewhere and in another format. Only the proof is saved. A suspected
finding, a limit, a tool error and an interrupted run are asked again
every time.

The key covers the generated program, the accepted subset and its
version, the target, the language mode, the obligations, the solver,
every check and argument ESBMC is given, and the tool: its own version
line and the size and modification time of the executable on PATH. The
time and memory limits are left out, since a proof holds whatever they
were. ESBMC must therefore be installed for a saved proof to be used,
and a wrapper script is identified as the wrapper. A file that is cut
off or belongs to another question is ignored and replaced by the next
proof. The summary line counts reused and asked questions:

```text
pork: silver: 1 of 1 standalone proofs from cache (/home/me/.cache/pork/silver)
```

`--no-silver-cache` reads no saved proof, proves again and saves the
proof. `--silver-cache <dir>` selects the directory as for ordinary
proofs.

Each new proof also leaves a preference below `standalone-cpp/winners/`,
keyed by source path and function, naming the participant that gave it.
It is kept apart from the preferences of the ordinary race and is never
a proof. This mode has a single participant and does not read it.

### Native ESBMC C++ diagnostics (experimental)

Install ESBMC with Bitwuzla on PATH. Select a function to avoid launching
one process per eligible function.

```sh
pork --silver --silver-prover=esbmc-cpp --silver-function=foo example.cpp -- -std=c++23
pork --silver --silver-racers=minisat,esbmc-cpp example.cpp -- -std=c++23
```

Pork generates a typed call from the Clang AST and includes the original
source in a temporary C++23 file. The call uses unconstrained scalar inputs.
The observer targets definitions in the main file with a built-in integer,
floating-point or void result. It supports free functions and public static,
mutable and const methods. For example, try
`--silver-function=Counter::read` with `--silver-prover=esbmc-cpp`.

For the receiver and object parameters the diagnostic describes the input domain.

- `aggregate` supplies independent values for all named scalar fields,
  overriding any default field initializers.
- `default state only` constructs one object with `{}`. This covers no prior
  calls or other constructor arguments.
- `distinct reference objects` means each lvalue reference binds to its own
  local variable. Aliasing between arguments or with the receiver is untested.

Unsupported cases include virtual and ref-qualified methods, inheritance,
templates, anonymous namespaces, raw pointer and rvalue reference parameters,
and aggregates with nested objects or bit-fields. ESBMC may reject otherwise
valid C++ source, including unavailable constructors or destructors.
Only ordinary `-I` and `-D` options are forwarded, excluding Pork's analysis
macro. Other build options, linked translation units and Pork preconditions
are not reproduced. A counterexample may be outside the intended domain.

A bounded pass requires a separate run witnessing at least one return
from the call under the same time budget. This detects some empty paths,
but cannot establish that all inputs or branches are modeled.
Read the experimental lines on stderr separately from Pork's verdicts.
A bounded pass, unconfirmed counterexample, unwind limit or tool failure
does not change grades, exit status, proof cache or winner preferences.
Standalone mode runs the ordinary Stone analysis plus these diagnostics.
Use `--silver-prover=esbmc` for the established ESBMC path on Pork's C model.

To get an independent Silver verdict and a native diagnostic together, run

```sh
pork --silver --silver-prover=esbmc --silver-cpp-observer --silver-cpp-slice \
  --silver-function=Counter::read example.cpp -- -std=c++23
```

The ordinary prover checks Pork's full model first. Its verdict and cache
remain independent of the additional diagnostic, which has its own time
budget. The optional `--silver-cpp-slice` requires explicit function selection.
For selected out-of-class methods it can omit unreferenced sibling definitions
from the native input. Headers and referenced helpers remain. Check the
reported omission count. Include lookup, macros and implicit calls may differ
in the temporary file. The result is experimental even with a return witness.

To test a local ESBMC model, pass `--silver-cpp-model=header.hpp`.
Pork preincludes this file in both native queries and labels the diagnostic
with the resolved path. The file may change the meaning of the entire
translation unit. Use only a trusted model. The ordinary Silver prover
and its cache receive no additional header.

#### How an ESBMC C++ answer is read

One question about a function is a series of runs of ESBMC on the same
program: a safety run, then one witness run for each return path the
question requires, and before those an input witness run when the program
marks where its inputs are admitted. All runs share one time budget, and a
cancellation stops whichever is running.

Each run has its own entry function and its own assertion, the marker. Both
names hold an identity computed from the program, the flags, the unwinding
bound, the return paths and the expected properties. Pork reads the list of
properties that ESBMC prints, never the exit code or the words
`VERIFICATION SUCCESSFUL` alone. A run is one of:

| Answer | Required |
|---|---|
| safety proof | Exit code 0, exactly one final status, the submitted file as the parsed program, one list of properties whose summary matches its rows, every row passed, the marker of this question passed in its entry, and every property the question expects in the list. |
| verified witness | Exit code 1, exactly one final status, and one violated property: the marker of this run, at the entry of the question, with the counterexample naming the same marker. |
| suspected finding | The safety run reports a violated property of the program. It is not confirmed against the source. |
| model limit | An unwinding bound was reached, or a called function has no body. |
| missing witness | A witness run found no execution that reaches its marker, or never reached it. |
| tool error | Anything else: no, several or unknown final statuses, a status that contradicts the exit code or the list, a property that is not checked or has an unknown status, a missing or foreign marker, an error line, an unrecognised warning, an answer about another file, a crash, or a missing tool. |
| interrupted | The time limit, the function budget, the memory limit or a cancellation ended the run. |

The question is proved only when the safety run is a safety proof and
every witness run is a verified witness, and each run states the same tool
version. The first run that is anything else decides the answer, and the
remaining runs are not made. Only `-I`, `-D`, `--include-file` and
`--unsigned-overflow-check` are passed on to ESBMC for such a question. Any
other flag is refused before a run.

The experimental lines and the additional C++ proof use these answers. Their
text is `bounded pass` for a proved question, `unconfirmed counterexample`
for a suspected finding, `unwind limit` or `model limit (...)`, and
`inconclusive (...)` for a missing witness or a tool error.

In a race include at least one CBMC solver. The observer counts as a job,
uses the round timeout and stops when the portfolio reaches a decision.
It cannot stop another solver. The unwind depth is 20 standalone or in
round one and 80 on retry. An explicit `--unwind` overrides both depths.
`--silver-timeout` controls standalone time and `--silver-memory` applies
per process.

Standalone mode issues no Silver verdicts. Use `--silver-function`, `--unwind`,
`--silver-effort`, `--silver-timeout`, `--silver-budget` and `--silver-memory`
to configure it. Options for ordinary proofs, including the Silver cache,
jobs, vector bounds, strict arithmetic, Eva and Hunt, are rejected.

### Parallel Silver portfolio (experimental)

Run two CBMC solvers on each selected function with

```sh
pork --silver --silver-racers=minisat,cadical example.cpp -- -std=c++23
```

The portfolio runs plain Silver only: not with `--gold` or `--diamond`,
another `--silver-prover` than cbmc, `--silver-solver`, `--silver-conflicts`,
`--keep-c`, `--flow-oracle`, `--receipt-out` or a `--silver-eva-order` other
than `first`. pork names each of these it finds on the command line.

Choose distinct names from `minisat`, `minisat-raw`, `cadical`, `z3`,
`bitwuzla` and `cvc5`. External solvers must be installed. The standalone
participant `esbmc-cpp-native` is described below. The list
replaces solver selection. Leave out `--silver-solver`. Functions run
one at a time. Each solver can start a prover process with its own
`--silver-memory` limit. Set `--silver-jobs` to at least the number of
participants if specifying it explicitly.

The first round has a shared three-second deadline
(`--silver-first-timeout`) and uses `--vector-growth` (8 by default).
The first complete Silver verdict or finding stops competing processes.
A model limit or missing answer allows a second round with
`--silver-retry-growth` (80) and a 30-second deadline. Explicit
`--silver-timeout` or `--silver-effort` sets the second deadline unless
you set `--silver-retry-timeout` separately. For a root with
`PORK_PROVED_FOR`, each solver attempt in round two gets at most half
that round (rounded down to whole seconds, minimum one). This leaves
room for a witness and a restricted proof after an inconclusive full
attempt. Earlier checks also consume time, so a retry may still run out
of time. An actual finding ends the race even outside the declared range.
Both deadlines must be positive. The active `--silver-budget` spans both
rounds. Additional working space leaves the input bound unchanged.
Identical prechecks including Hunt, Eva and random reachability are
shared within each round. Each participant must complete all necessary
queries using its own solver or validated cache entries.

With `--silver-gpu=hunt` the OpenCL search is one of the shared
prechecks. It runs once per round and model size, before any solver
starts. CBMC with the first solver in the list replays a sampled input
within the first round's deadline, and a confirmed finding ends the
race. A miss or a program outside the search leaves the race as it is.

After Silver, Pork records the winning CBMC solver and growth under
`winners/` in the Silver cache. The preference is keyed by source path
and function identity. If the solver and growth are still configured,
that participant tries its winning growth first and the other growth
on retry. Other participants keep their order of model sizes. The usual
proof keys still validate every answer. A finding, timeout or solver
fallback leaves the preference unchanged. `--no-silver-cache` bypasses
both preference and proof reads and still allows writes.

#### Standalone ESBMC C++ participant

Add `esbmc-cpp-native` to the list to let the standalone integer proof
compete for Silver beside the CBMC solvers:

```sh
pork --silver --silver-racers=minisat,cadical,esbmc-cpp-native example.cpp -- -std=c++23
```

It takes part only when named here. The default Silver run and its solver
selection do not use it. Include at least one CBMC solver. It counts as a
participant for `--silver-jobs` and gets its own `--silver-memory` limit.

The participant starts only for a function inside the standalone domain: a
function without contracts, callees or trusted parts whose body is in the
first integer domain (see the standalone mode above). For any other function
the race runs as without it, and no line names it. The domain has no loops,
so the participant does not use `--unwind`, vector bounds or growth.

| Step | What happens |
|---|---|
| Start | Each round starts every CBMC solver and the participant together, after printing one `stage=` line each. Hunt, Eva and random reachability stay shared prechecks of the CBMC solvers, as configured. |
| Round one | The shared deadline is `--silver-first-timeout` (3 s). |
| Round two | Runs when round one decided nothing, with `--silver-retry-timeout` (30 s). The participant joins it only after a time limit or a cancellation in round one. |
| Budget | `--silver-budget` spans both rounds and all participants of a function. |

The first complete Silver verdict or confirmed finding stops the other
process groups. A standalone proof is complete when the safety run is a
safety proof and the return witness is verified (the table of answers
above). Then the function is Silver with the note
`ESBMC C++ native (Bitwuzla), safety proved and return witnessed`, and the
log says `winner=esbmc-cpp-native`. A confirmed finding from CBMC that is
present when the round ends is the verdict even if a proof arrived first,
and it rules out round two.

The participant never decides in any other way. A suspected finding, a
model limit, a missing witness, a tool error and a memory limit print
`no proof: ...` and end its part for that function. A time limit or a
cancellation prints the same line and allows round two. None of them
changes the verdict that the CBMC solvers reach.

```text
pork: silver: half stage=1 cbmc:minisat growth=8 budget=3s
pork: silver: half stage=1 esbmc-cpp-native budget=3s
pork: silver: half winner=esbmc-cpp-native
example.cpp:1:5: half: silver (ESBMC C++ native (Bitwuzla), safety proved and return witnessed)
```

A complete standalone proof is saved in the cache of standalone proofs
(`standalone-cpp/` below the Silver cache directory, see the standalone mode
above), never among the answers of the CBMC solvers. In the next run it
answers without a run of the tool, and the summary counts it:
`1 of 1 standalone proofs from cache`. A saved CBMC answer is never taken
for a standalone proof, and a solver cannot use a standalone proof.

Pork also records who decided Silver, as `esbmc-cpp-native:bitwuzla` or
`cbmc:<solver>`, beside those proofs. When the record names the standalone
participant, the next run prints `preferred=esbmc-cpp-native` and starts
it before the solvers. Otherwise the solvers start first, in their own
order. The record decides the starting order only. It is separate from the
solver and growth preference under `winners/`, which a standalone win leaves
unchanged. `--no-silver-cache` reads neither proofs nor records and still
saves both. When `esbmc` is not installed, Pork says
`esbmc not found, racing without esbmc-cpp-native` and races the CBMC
solvers alone.

This mode currently targets ordinary Silver with Eva first or disabled.
Gold, Diamond, conflict limits, receipt output, the flow oracle and
`--keep-c` require the regular mode. When a translation contains
`PORK_EQUIVALENT`, Pork announces a joint analysis with the first
configured solver so that a failed equivalence also invalidates callers.
With `--silver-function`, unselected functions can recover verdicts from
cached queries for a single model and participant. Only selected functions
and their required dependencies start new proofs. Step contracts imported
from other translation units use the matching growth for each model.

### Combined Silver preset

With CBMC, `--silver` and `--silver --silver-auto` enable the same
options. This also applies to the Silver phase requested by Gold or
Diamond. Use `--silver-auto=false` to restore the previous strategy.
ESBMC retains its own defaults. Small witnesses remain opt-in.

```sh
--silver-loop-generator=builtin --silver-accumulator-induction --silver-slice-induction --silver-solver=auto --silver-find-bound
```

1. During translation Pork checks whether a loop fits a supported induction
   form. Matching a form does not establish a proof.
2. On uncached queries the usual early passes remain available. Random runs
   check reachability, Hunt looks for errors and Eva can prove safety before
   CBMC. Each pass applies only to eligible queries.
3. For CBMC, the solver portfolio can retry a timed-out query with
   `minisat-raw`. A query in model B (a sequence of any size) first goes
   to z3 for at most 3 seconds when `z3` is on PATH: there a write at a
   symbolic index into an object of symbolic size is array theory for z3
   and millions of clauses for MiniSAT. Without an answer from z3 the
   query goes on to SAT as before. The usual unrolled fallback remains available for
   eligible induction attempts. See [induction statistics](#induction-statistics).
4. After the main batch, [bound search](#finding-a-proof-bound) can try
   narrower inputs for unresolved functions. A suggestion leaves the
   original proof level unchanged.

Explicit settings win in any argument order. For example,
`--silver-solver=cadical` disables the portfolio while keeping induction
and bound search. A nonzero `--silver-conflicts` suppresses the implicit
portfolio and keeps the existing CaDiCaL requirement. Explicitly combining
that limit with `--silver-solver=auto` remains an error.

`--silver-timeout` applies per attempt. A retry can consume another full
timeout, including during bound search. Use `--silver-find-bound=false` to
skip the extra search and `--silver-induction-stats=false` to hide the
induction summary. All Silver attempts share the [function budget](#time-memory-and-effort).

### Induction statistics

Add `--silver-induction-stats` to a Silver run to see how many loops fit
the enabled forms. The option is on automatically with accumulator
induction, slice induction or a loop generator other than `off`.
Use `--silver-induction-stats=false` to turn it off. Solver selection
alone does not enable these statistics.

The summary on stderr counts source loops in the functions selected for
Silver safety queries. Each function contributes its own loops once, even
if it also appears inside other proofs. Saved results count. A function
without a translated proof query contributes nothing. Extra checks for
reachability, larger containers and contracts do not add loops.

A match means the translator generated a one-step proof, including
built-in induction and search forms. It does not mean that the solver
proved the function. Of the matched loops, Pork separately counts those
in functions that reached Silver or higher without retrying the root by
unrolling, and those whose function was retried by unrolling, regardless
of that retry's outcome. The counts need not add up to all matches.
An unrolled retry can succeed. Check the verdict for coverage limits.

On a safety timeout, an unmatched loop can prompt a suggestion to
[extract a helper](provable_code.md#one-expensive-operation-per-function).
The loop may be only one of several costs in the query.
When a loop generator is enabled, the verdict says when no loop in the
function matched a form and the translator never requested a candidate.
`--summary=no` hides the counts and `--hints=no` hides the suggestion.

Run the same input with the combined preset off and with it on. The
second command also tries accumulator and slice induction and the built-in
generator:

```sh
./build/release/pork --silver --silver-auto=false --silver-induction-stats examples/one_operation.cpp -- -std=c++23 -Iinclude
./build/release/pork --silver examples/one_operation.cpp -- -std=c++23 -Iinclude
```

A loop can reach Silver by unrolling even when no form matches.

### Provers and solvers

| Option | Default | |
|---|---|---|
| `--silver-prover` | `cbmc` | `esbmc` proves the same C program with the same contracts. `esbmc-cpp` runs experimental diagnostics on C++. |
| `--silver-induction-stats` | automatic | [Report loop matches and unrolled retries](#induction-statistics). Can be enabled without changing the proof strategy. |
| `--silver-auto` | on with CBMC | [Combined Silver preset](#combined-silver-preset) for CBMC. Explicit options take precedence. |
| `--silver-small-witness` | off | Experimental CBMC option, separate from `--silver-auto`. Try one element per eligible input vector of records before ordinary precondition and reachability queries. Each probe gets up to two seconds of solver time or the shorter configured timeout. Missing witnesses or incomplete reachability trigger the full query and can increase total time. Safety and `PORK_PROVED_FOR` validation always keep the full input bounds. |
| `--silver-accumulator-induction` | on with CBMC | Experimental with CBMC. Check an inferred bound for an integer count or shifted sum in a fixed-trip loop. |
| `--silver-slice-induction` | on with CBMC | Experimental with CBMC. Check guarded slices, prefixes, table fills and full-vector loops with prepared nested tables by induction. Allow independent byte loads in model B. |
| `--silver-loop-generator` | `builtin` with CBMC | Experimental CBMC search and guarded store induction. All enabled modes also accept stateless int searches with ++ and a constant inclusive bound below INT_MAX. Choose `builtin`, `eldarica`, `golem` or `spacer`. |
| `--silver-solver` | `auto` with CBMC unless a conflict limit is set | CBMC accepts `auto` for the sequential portfolio. `minisat-raw` runs built-in MiniSAT without SAT preprocessing (experimental), another DIMACS SAT solver by name or path, or `z3`, `cvc5`, `bitwuzla`. esbmc: `bitwuzla` (default), `z3`, ... |

For Diamond equality queries, the default and `--silver-solver=auto` prefer
Bitwuzla through CBMC when it is on PATH and either body uses integer
division or remainder by a constant other than zero or a power of two in
magnitude. This can avoid timeouts comparing expressions such as
`x % 100 + y % 100`. The inputs, overflow checks and equality assertion
are unchanged. Explicit solver names and a nonzero conflict limit keep
their usual behavior. Without Bitwuzla the normal SAT solver is used.

The default CBMC portfolio (`--silver-solver=auto`) also prefers Bitwuzla for a
Diamond equality check when either compared function has one of these
integer operations, including the corresponding compound assignments.

- Division or remainder with a divisor that is not an integer constant expression.
- Multiplication with an unsigned computation type when neither operand is
  an integer constant expression. C++ integer promotions apply.

This extra rule applies only to auto. With auto, both arithmetic rules
apply to `PORK_EQUIVALENT` even under `--silver` or `--gold`. Without
auto, the constant-divisor preference requires `--diamond`.
A named solver disables automatic
selection. When Bitwuzla is missing, the usual solver is CaDiCaL if
installed, otherwise built-in MiniSAT. The summary counts uncached
Bitwuzla attempts for the extra rule. The constant-divisor rule takes
precedence when both apply.

With `--diamond-bitwuzla` (off by default), every other Diamond equality
check also goes to Bitwuzla first, under the same conditions as the
constant-divisor rule. This covers reassociated
sums and folded polynomial constants, such as one round of an unrolled
loop against the rounds it replaces. CBMC's SAT back end often times out
there. When Bitwuzla gives no answer within the timeout, or fails, the same
query runs with the usual SAT solver. Its answer and wording are then the
ones Pork gives without Bitwuzla, and the query can take up to twice the
timeout. A difference found by Bitwuzla is
reported with the same inputs and both results. The summary line `pork:
diamond: Bitwuzla answered N of M equality queries` counts these
attempts.

The default order for an uncached query depends on what Pork is checking.

1. For reachability, random runs can supply witnesses when a C compiler
   is available. Remaining reachability questions go to the prover.
2. For ordinary proof programs, Hunt searches for errors first. Eva can
   then prove supported queries if installed and enabled. A completed
   answer ends the query.
3. CBMC runs the selected solver for remaining work. Diamond checks
   reference-domain nonemptiness and coverage before comparing outputs.
   Only the output comparison uses the arithmetic rules above.

Loop generators are selected separately by `--silver-loop-generator`
and supply candidates for checked induction. The Silver preset selects
`builtin`. The solver flag alone leaves the generator unchanged.

For ordinary queries, `--silver-solver=auto` starts with CaDiCaL if
installed and CBMC’s built-in MiniSAT otherwise.
If time remains after a timeout, it retries the same generated C once with built-in MiniSAT
and `--no-sat-preprocessor`. A timeout on the short pass goes directly to
the full unwind for this retry. Each process has its own `--silver-timeout`
and `--silver-memory` limit. A second attempt can therefore add another
timeout interval if the function budget permits. No additional parallel jobs are started.

The portfolio keeps every completed result, including failures and
reachability markers. Two timeouts leave the query unanswered. The
summary counts answered retries, including counterexamples. Auto has a
separate cache configuration. The hunt pass is unchanged. ESBMC and
nonzero `--silver-conflicts` are incompatible with this option.

Only a property with status SUCCESS counts as proved. When the solver or
cbmc crashes, the same program is run again with MiniSAT, and the verdict
says so: `silver (cadical crashed (SIGABRT), proved with minisat)`. Such an
answer is not cached. If Pork stops CBMC at its deadline, the solver can
receive SIGPIPE when CBMC closes its pipe. Pork counts this as a timeout
and follows the timeout retry policy. A separate solver failure still
invalidates the answer. Every prover runs in its own process group, which is
killed when it ends, so no solver is left running.

To try the solver selection, run the same example at two levels and then
select Bitwuzla directly, if it is installed:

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
selection rules and retry order above.

### Time, memory and effort

| Option | Default | |
|---|---|---|
| `--silver-effort` | `quick` | `quick`, `normal` or `thorough`: sets the timeout, Eva and the random reachability runs. An option given explicitly wins. |
| `--silver-timeout` | from the effort (quick: 10 s) | Seconds per prover attempt. Zero removes this limit. |
| `--silver-budget` | 30 s at quick effort with auto | Shared active seconds per Silver function. Zero disables the shared limit. |
| `--silver-memory` | 4096 | MB per prover run, 0 = no limit. |
| `--silver-jobs` | cores, at most 3/4 of RAM / `--silver-memory` | Prover runs in parallel. Timing can affect which queries finish. |
| `--silver-find-bound` | on with CBMC | [Suggest a verified input range](#finding-a-proof-bound) after a Silver timeout or conflict limit. |
| `--silver-conflicts` | 0 (no limit) | Conflicts per solver call (cbmc with CaDiCaL only). Unlike a timeout, the result does not depend on machine load. |
| `--silver-gpu=hunt` | off | Experimental OpenCL search for counterexamples. CBMC checks every candidate. |
| `--silver-hunt`, `--silver-hunt-timeout` | 4 iterations, 3 s | A short search pass for errors before the proof. Finding nothing says nothing. 0 turns it off. |
| `--silver-eva`, `--silver-fuzz-reach` | on when found, by effort | Frama-C/Eva first, and random runs for the reachability check. See [Levels and what they need](levels.md#provers-and-solvers-for-silver). |

Try the default, give one function more time, or turn the combined
preset off:

```sh
./build/release/pork --silver examples/find_bound.cpp -- -std=c++23 -Iinclude
./build/release/pork --silver --silver-function=split_product --silver-budget=60 --silver-timeout=15 examples/find_bound.cpp -- -std=c++23 -Iinclude
./build/release/pork --silver --silver-auto=false examples/find_bound.cpp -- -std=c++23 -Iinclude
```

With auto, the shared limit is three times the per-attempt timeout, at
least 30 seconds. Quick, normal and thorough therefore give 30, 90 and
360 seconds. With `--silver-timeout=0` or `--silver-auto=false` there
is no implicit shared limit. An explicit `--silver-budget` always wins.

The clock runs while at least one worker handles a Silver query for this
function, including checks of the generated C, early passes, preconditions,
reachability, solver retries, model variants and range search. Overlapping
queries count once. Time waiting in the queue between batches is free.
Each root has its own budget. Translation, other roots and subsequent
Gold and Diamond queries have separate costs. Process polling and cleanup
can add a little time. This limit does not bound the whole command.

A function that reaches a limit is `not silver (no answer)`: neither proved
nor refuted. The report ends with the functions that had no answer and the
command that proves one of them alone with more time or memory, for example
`--silver-function=solve --silver-effort=thorough`.

If the function budget expires, raise `--silver-budget` for a targeted
run. A longer per-attempt timeout alone cannot extend an explicit budget.
An optional search can run out of time after the main verdict is known.
A completed proof retains its original scope.

### Cache

Answers are saved under `~/.cache/pork/silver` (`$XDG_CACHE_HOME` is
honoured, `--silver-cache <dir>` sets another). The key is a SHA-256 of the
whole C program (the function, what it calls, types, contracts, `#line`) and
of the prover configuration (version, options, `--unwind`, the contents of
contract files). Only what changed is proved again. Moving a function in its
file changes its `#line`, so it is proved again.

Pork never saves exhaustion of a shared function budget as a query timeout.
Time and memory limits are not part of the key: an answer holds whatever the
limit. A timeout, an out-of-memory result and a solver that gave up are
saved with their limit and reused only while the new limit is not larger, so
raising the limit retries only those functions. `--silver-slow` retries them
even with the same limit. `--keep-c <dir>` bypasses the cache, so that the C
files are written.

`--no-silver-cache` proves everything again: it reads no saved result. A
proof or a finding from such a run is still saved, because it holds whatever
the limit and the load of the machine, and it replaces a saved timeout. A
timeout from such a run is not saved, so a run on a busy machine never makes
the saved results worse. A function whose proof is close to the limit can
have a saved timeout from an unlucky run: one run with `--no-silver-cache`
or `--silver-slow` that proves it puts the proof in its place. To leave the
saved results untouched, give `--silver-cache` an empty directory.

### Findings

- `--silver-findings=all` writes each finding of a proof on a line of its
  own under the verdict, instead of the first one and `(+2 more)`.
- `--silver-counterexample` shows the scalar inputs of the first finding
  (cbmc), with the C++ parameter names. A `std::string`, `std::vector`,
  `std::string_view` or `std::span` parameter is shown with its size in the
  model (`a.size() = 0`), not its elements. Other object parameters and
  `this` have no value and are named on a last line,
  `(inputs not shown: this, b)`. Values chosen inside contracts are not
  shown.
- `--keep-c <dir>` keeps the generated C programs.

When Silver cannot prove an index to `operator[]` on a container that has
`at()`, the reason suggests proving it or using `at()`. When a proof fails
on a division by the function's own integer parameters, Silver tries again
with `!= 0` and then `> 0` assumed on them, and names the precondition that
makes the proof hold. These hints do not change the verdict.

## Gold

`--gold` runs Silver and then asks a question per Silver function
with an explicit `PORK_POST`: can an allowed input and some other result
make the postcondition false? A proved witness gives `gold`. The question
never calls the implementation and cannot change a Silver verdict.

```
file.cpp:4:5: maximum: gold
  POST return values per input: at-most-one
file.cpp:11:5: weak: silver: not gold: POST excludes no output in the model
```

For a scalar result with no other outputs to vary, a separate query checks
whether two different values can satisfy all the clauses for the same
input. `at-most-one` establishes uniqueness within the model. It does not
establish existence for each input or agreement with the intended behaviour.
`multiple` gives a counterexample when available. Neither answer changes
the level. The summary counts the Gold functions that are not shown
`at-most-one`, which includes those where the query was not asked:
`3 gold (2 of them not shown at-most-one)`. See
[the report fields](verdicts.md) for the limits.

A function with a declared exit (`PORK_THROWS_IF`) does not reach Gold
yet, because Silver does not prove the exit yet ([Silver](#silver)).
Once it does (GLD-8), Gold asks the same question about the normal exit,
and **Gold will not promise which exit is taken**: the exception clause
permits the throw where the guard holds, it does not require it, and a
normal return there must still meet the postcondition.

A function without `PORK_POST`, or with only `PORK_UNCHANGED`, stays at
Silver, as does one whose question got no answer. Gold keeps Silver's
assumptions and size bound (`gold (up to 8 elements)`). In
`--verdicts-out`, the `gold` field says `proved`, `nonrestricting`,
`unknown`, `no-post`, `not-silver` or `not-run`
([verdicts.md](verdicts.md)). Gold says that the contract restricts the
result, not that it is the contract callers need: that is for a reviewer.
[Examples and limits](../examples/gold/README.md) ·
[Corpus measurement](gold-corpus.md) ·
[Try changes to a function body](contract-mutations.md)

## Diamond

`--all` is an alias for `--diamond`. Both enable Silver and Gold and require
`--silver-prover=cbmc` (the default). If CBMC is missing, a check that
needs it reports a prover failure. Use the per-function verdicts to see
which levels were proved.

`--diamond` checks each `PORK_EQUIVALENT` relation. The
function and its reference run on copies of the same input, and their
results are compared. A relation that holds on every input the reference
allows, with no size bound, and a Gold witness give `diamond`.

```
file.cpp:24:5: clamp_byte_fast: diamond
  equivalent to clamp_byte [c:@F@clamp_byte#I#] at file.cpp:23:1, domain covered, equal
file.cpp:19:5: clamp_byte_mask: stone: not silver (error): PORK_EQUIVALENT: different observable results
    input 0 = -1
    implementation = 255
    reference = 0
```

The line under the verdict names the reference and where the relation was
declared, then the domain (`covered`, `uncovered`, `empty`) and the result
(`equal`, `different`, `unknown`). A relation that holds only up to a size
bound is not Diamond. Integer values, trivial aggregates of integers, one
reference or receiver, `void` functions and IEEE floating copies are
supported. The receiver can also be a standard-layout, trivially copyable
class with private integer fields and user-defined constructors.
Pointer results, external functions and recursion are unsupported.

A relation needs Silver evidence for both functions, so a function with
a declared exit (`PORK_THROWS_IF`) is not compared yet: Silver does not
prove a declared exit yet ([Silver](#silver)). Once it does (DIA-9), a
pair with a proved declared exit is compared by outcome, an exception of
the same exact type or equal results. In
`--verdicts-out`, the `diamond` field holds the same
([verdicts.md](verdicts.md)). Diamond says that the two functions agree,
not that the reference is right; a shared helper can carry a mistake into
both. [Supported forms and limits](diamond.md) ·
[Specification](../spec/4_diamond.txt)

## Shield

Shield checks one built executable instead of the files named on the
command line. A builder records the objects and functions the linker put
into it; Pork analyses the reproduced build and gives the executable the
lowest level among those functions, if every one was observed. Its
levels go up to Gold; a Diamond relation does not raise them.

```sh
python3 -I app/shield_build.py out --build plan.json --pork build/pork
pork --shield=out [--silver | --gold] [--shield-json]
```

`--shield=DIR` must come first. The sources and compiler options come
from the delivery, so other files and filters are not given. Besides
`--silver` and `--gold`, it takes `--jobs`, `--silver-jobs`,
`--no-silver-cache`, `--vector-bound`, `--contracts`, `--trust`,
`--receipt-out` (for a library product, with its Shield line, SHD-11) and
`--color`. With a standard library in the plan the line also counts the
library functions and names the library (`Shield: stone, 1 library
function, assuming glibc 2.44`). The first line is `🛡️ Shield: <level>`
(`Shield: <level>` without marks), with the counts of trusted functions,
trusted fields, declared effects and trusted contracts when there are
any (`Shield: stone, 2 trusted functions, 1 declared effect`), followed by each
function's mark, object, level and whether it limits the level, the
summary of the product's functions, and the verdict line again last. `--shield-json` writes the same as one JSON
object. Exit status: 0 when a level was established, 1 when none was
(missing coverage, a failed reproduction), 2 for a usage or analysis
error. [Inventory, build profile and JSON fields](shield.md)

## Test corpus

The corpus is the specification in executable form. How a case is written
(`// expect:`, `// rules:`, trust and contract files per case) is described
in [corpus/README.md](../corpus/README.md).

### Experimental Silver prepass

With CBMC, `--silver-prepass=off|samples|interval|quick` selects an optional
stage before hunt, Eva and the full proof. The default is off, including
with `--silver-auto`. Samples restricts scalar floating inputs to simple
values for an extra CBMC query (one second per eligible program). Only the
original chain's result is reported. A matching source file, line and
diagnostic counts as confirmation. This may cost more than ordinary hunt.
Interval forwards unsupported programs. Quick tries samples then interval.
Keep the usual time and model limits for the ordinary chain.

Counts are for proof program executions, including retries, not functions.
Confirmed, proved and forwarded are disjoint. Probes counts extra queries.
Reachability, small witnesses and cache hits are separate. Each enabled
mode has a separate cache identity. A successful sample cannot prove safety.

Samples uses equalities in the original type, including both zeros,
small integers, tenths, the smallest subnormals, finite extremes and
neighbours of numeric literals in the entry. The solver chooses among
them subject to the original preconditions. A bounded list can miss a
value. There is no arithmetic rounding pass.

Interval recognizes a single finite float or double argument with an
inclusive literal range (`x >= lo && x <= hi`), a pure return expression
in that type using +, -, *, / and simple conditional expressions guarded
by `x > k` or `x >= k`. It matches the entire generated program. LLVM
APFloat rounds each endpoint outward in the source type, retaining
subnormals. Both signed zeros block division. Non-finite results, extra
checks (including postconditions), uncertain dependencies or unfamiliar
translations go to the usual chain. Domain witnesses and reachability
remain mandatory. Quick skips interval after a candidate failure.

For direct string and string_view harness inputs, samples tries lengths
0, 1, 2, 4 and 8 and neighbours of literal size comparisons within the
existing model. The first two bytes and the last byte independently
range over whitespace, digits, delimiters, NUL and high bytes. A view
keeps its original backing storage. No terminator is added. Only the
ordinary model's findings are reported, even on a probe timeout.

Samples splits the byte alphabet at integer constants and their
successors, retaining both edges of each interval. This is a bounded
heuristic over the translation. A byte 255 is distinct from an EOF
argument. The program still performs its own promotions and locale
dependent classification. Neither search nor interval proofs infer that
two members of a class are interchangeable.

Interval and quick also try root-only induction for a string or string_view
scan of the form `while (i < s.size() && predicate) ++i;` with a size_t
index (unsigned long). Only read-only predicates in a restricted subset,
including calls to the standard isspace, are recognized. An arbitrary
index is checked between the initial position and size, including a
possible initial position past the end. Every original index operation
is checked, including lookahead. A false guard continues after the loop.
Callers and reachability use the ordinary loop. Failed induction retries
with unrolling. See the separate induction statistics for these matches.
