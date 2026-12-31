# Delivery coverage

The rules of Shield, what holds today and what is decided but not built,
are in the [specification](../spec/5_shield.txt) (SHD-n).

## What counts

A product is a built program or a static library. Every function in it
is accounted for, and the product gets the lowest level among its own
functions. Trusted code and the standard library count for none: they
neither raise nor lower the level. A not-stone function gives the product
no level. Header-only and template code counts inside a program or
library that uses it. A header-only library as a product of its own is
planned.

## The inventory

Shield starts with an independent inventory of one identified artifact.
The producer must account for all included code, including inline and
link-time contributions. It must leave the inventory incomplete whenever
it cannot establish that boundary. A list of analyzed files alone cannot
establish completeness.

Each entry identifies the contributing object, its build inputs and
settings, and the function USR. Object identities must distinguish
different contributions even if they have identical file names. Assign
one role per entry. A reference linked into the product has the product
role even if a specification also uses it. List external dependencies
and specification-only references separately so both remain visible.

Coverage requires exactly one matching observation per product entry.
The same USR in another object or build does not count. An empty product,
an unknown role, or an ambiguous inventory prevents coverage. Extra
observations outside the product have no effect.

This internal check assumes the inventory producer has validated its
inputs. It cannot certify a build or issue a command-line verdict alone.

## Deriving a level

An assessment consumes final function verdicts. A missing observation
prevents coverage. A rejected function inside a fully observed product
prevents a level. The assessment retains the affected functions.

A function marked `PORK_TRUSTED` may be part of the product: whoever
delivers the product vouches for it, and Pork does not analyse its body
(SHD-6). It has no level, neither raises nor lowers the product's level,
and is never limiting. The verdict line counts the trust the product
rests on, `Shield: stone, 2 trusted functions, 1 trusted field, 1
declared effect`, and the report names each trusted function and field
and each `PORK_EFFECT` apart. A trusted function is listed with the
SHA-256 of the text of its definition, so a change to its body is seen.
A product whose functions are all trusted has no level.

Under `--silver` or `--gold`, a trusted function's callers need its C
contract, given with `--contracts=FILE` as in an ordinary run (SLV-21).
They are then proved against a postcondition nobody proved: their
verdicts say `assuming the contract of half`, and the product keeps the
level its proofs reach (SHD-13). The verdict line counts the trusted
contracts, `Shield: silver, 1 trusted function, 1 trusted contract`, and
the report names each with its file and the file's SHA-256. Without the
contract the callers stay Stone (`no contract for 'half'`).

For Stone functions, only an explicit successful flow check raises the
level to Bronze. A failed flow requirement leaves Stone. Silver retains
its existing proof requirements. Gold additionally requires a proved
witness. A missing, inconclusive or nonrestricting witness leaves Silver.

A function whose declared exceptional exit (`PORK_THROWS_IF`) Silver
proved keeps its level: the clause is part of its proved contract. Its
row shows it, `count: silver (throws std::runtime_error if n < 0)`
(`"exit": {"type": ..., "guard": ...}` in JSON), and a list of its own,
`declared exits:` (`declared_exits`), names each such function with its
type and guard. In a library, an interface function there passes the
exit to the client, whose call must handle or propagate it unless it
proves the guard false. A declaration Silver did not prove gives no
clause; the function is judged by its verdict. A Silver `main` has proved
that no exception escapes it, since `main` cannot declare an exit
(SHD-18).

The product receives the lowest supported level. All functions at that
level are listed. Preconditions, assumptions and input bounds remain
attached to each function, including functions above the minimum.
Complete coverage can coexist with a proof limited to eight elements.

## Reproducible build profile

The first supported profile builds a static x86-64 Linux executable from
trusted, stable local sources. It requires Clang 23, llvm-nm, llvm-objdump
and ld.lld. Use free functions, including an `int main()` with no
arguments; in C++ also inline functions, methods, templates and virtual
functions, as with a standard library. C++ without a standard library is
freestanding: the builder compiles it with `-fno-rtti -fno-exceptions`,
so `throw`, `typeid` and `dynamic_cast` stop the build. Nor does it have
the C++ support library: a pure virtual function (`__cxa_pure_virtual`)
or a virtual destructor (its deleting form calls `operator delete`)
stops the build, named, unless the product defines them. An interface
with a protected non-virtual destructor needs neither. The fixed entry stub calls main and exits
through Linux. It is an explicit external assumption. There is no runtime
startup, constructor runner, standard library link or dynamic loading,
unless the plan names a standard library (below).

Create a plan next to the sources, for example in `plan.json`.

```json
{"sources":["main.cpp","sum.cpp"],"defines":["COUNT=4"],"specification":["ref.cpp"]}
```

Headers outside the sources' own folders are found through
`"includes":["include","../other/include"]`: each a directory, against the
plan's folder, given to the compiler as `-I` with its real path. Their
headers are the project's: the analysis reads their functions, and the
builder's hashes of each unit's preprocessed text bind their content.
(`CPLUS_INCLUDE_PATH` is no substitute: the compiler takes those
directories as system headers, whose functions are not analysed.)

A C product sets `"language":"c11"` or `"language":"c23"`: its sources are
`.c` files built with `clang` in that standard (not the GNU dialects). The
default is `"c++23"`, `.cpp` files built with `clang++`. One product has one
language.

A product that needs `memcpy`, `memmove`, `memset` (clang also calls them
for struct copies and zeroing) or `assert` without a C library sets
`"runtime":true`. Pork then links its own runtime (`app/shield_runtime.c`),
built freestanding, and the builder proves the bodies of `memcpy`,
`memmove` and `memset` with cbmc against the C standard's meaning for
every length: the bytes after the call, nothing else written, the value
returned. `__assert_fail` has no proof. The builder checks the linked
product: the runtime functions make no calls (no loop became a call of
itself), and every path through `__assert_fail`'s own instructions
reaches its trap before it could return. The runtime is not
analysed as product code (it defines reserved names and takes `void*`,
STN-248): it is listed with its proofs and counts as Silver, so it limits a
Gold product. The analysis trusts exactly these names.

The proofs follow `app/contract_proof.py`, a template for an unbounded
proof of a C function with cbmc loop contracts. The proof file
(`app/shield_runtime_proof.c`) gives each function its contract, a harness
`pork_proof_f` that calls it, and a `main`; it includes the source, whose
loop contracts stand under `#ifdef PORK_RT_PROOF` (the template defines
it). "For every index" is written with an arbitrary index `pork_j`, not a
quantifier. The template refuses a harness that does not call the
function, a loop without a contract and a quantifier, all of which make a
proof empty or endless. It then breaks each body in the ways
`app/shield_runtime_mutants.json` lists (a wrong byte, one byte short, the
wrong value returned, a copy in the wrong direction) and requires every
broken body to fail its proof. A further runtime function (`strlen`,
`memcmp`) is its body, its contract and harness, and its mutants.

Run `python3 -I app/shield_build.py out --build plan.json` from the source
tree with a fresh output directory. The executable is `out/product`.
Run `python3 -I app/shield_build.py out` to reproduce the build in scratch
space and check the recorded files. Keep the sources and toolchain in
place. The profile assumes a trusted build environment and inventory,
without concurrent edits. It does not authenticate the producer.

The linker trace determines included objects. Per-function text sections
must reconcile with defined symbols and the linked symbol list. Clang
supplies the correspondence between symbols and USRs in each unit.
The profile disables optimization passes, inlining and LTO. Unsupported
flags, unaccounted sections or missing symbol mappings prevent a level.
The profile does not import arbitrary prebuilt executables.

## The standard library

A plan with `"stdlib": "glibc"` (C or C++) or `"stdlib": "libstdc++"`
(C++) links that library statically, with the C library's startup in
place of the fixed stub: crt1.o, crti.o, crtbeginT.o, crtend.o and
crtn.o, which run the library's own initialisation, call `main` and run
the `atexit` handlers. That startup and the library's archive members
(about 440 for a small C program) are listed in the result and not
analysed; the SHA-256 of each library file is part of the build
identity. The product's own objects may still run nothing before `main`.
Such a product is built with the always-inliner on, which libstdc++
needs to link.

```json
{"sources":["main.c"],"language":"c11","stdlib":"glibc"}
```

The analysis decides which library calls are covered (SHD-15 in the
[specification](../spec/5_shield.txt)): a call of a product function to
the library is covered when the analysis saw it and the function is
Stone or higher, so it rests on the built-in std trust list or the trust
file given with `--trust=FILE`. What the compiler emits for the language
(operator new and delete, the exception runtime, `memcpy`, `memmove` and
`memset` for copies, 128-bit division) is covered as the library's
runtime. Any other call gives no level:

```text
Shield: unavailable
  ...
  unit1.o widen: stone (limiting)
    calls __fixdfti, which the analysis of widen did not see (SHD-15)
```

With a level, the line counts the library functions and names the
library: `Shield: stone, 1 library function, assuming glibc 2.44`. The
JSON has them under `std`, and `trust_files` names each trust file with
its SHA-256.

The instances of std templates compiled into the product's own objects
(`std::vector<Row>::push_back`, the members of `std::string`) are no
product functions. One the product function calls is a library function
as above; the std code it reaches in turn, also through a virtual table
such as the control block of `std::make_shared`, is covered with it and
counted in the report (`std.implementation` in the JSON).

The project's own inline code is product code when the analysis gives
it a verdict: a constructor written in its class, an inline member or
free function, a template instance, or a specialization such as
`std::less<Mine>` that the product's code reaches, also from std code
(the copy constructor `std::vector::push_back` calls). Each has a row of
its own and counts for the level:

```text
  unit1.o fill: stone (limiting)
  unit1.o Row::Row: stone (limiting)
```

One inline function in several objects is one row. A lambda's call
operator has no verdict of its own (the analysis reads it as part of the
function that writes it): its code joins that function's row, which is
then Stone at most, since a proof of the function covers only its own
calls of the lambda. A generic lambda (`[](auto x) …`) or a lambda
converted to a function pointer has no row to join, so the product has
no level; pass a lambda with typed parameters, or a named function
object, which also keeps a higher level.

## Static archives

Add `"archives":[["get.cpp","unused.cpp"]]` to the build plan. Supply
`--pork /path/to/pork` to the builder and verifier for archive receipts.
Each nested list builds one deterministic archive in link order. Use the
same build settings across the delivery. Keep all member sources available.

Replay checks the archive bytes and regenerates the export receipt with
the same tool. The linker trace selects the participating members.
Unselected members are listed separately. Every selected member is
analyzed again alongside the client, including internal functions.
This preserves dependencies and proof details that an export receipt
alone cannot supply. A receipt without reproducible sources is insufficient.

## A library on its own

A plan with `"product": "library"` delivers the archive of its sources,
without a client and without `main`:

```json
{"sources":["bits.c","count.c"],"language":"c11","product":"library"}
```

The archive (`product.a`) is the product. Nothing is linked, so every
function of every member counts, also one no other member calls. The
functions with external linkage are the interface, marked in the report
with their preconditions, which are the client's to meet:

```text
Shield: stone
  library: product.a, 3 interface functions, linked by its clients
  unit1.o low: stone (limiting)
  unit1.o bits_first: stone (limiting) (interface)
    requires from < 32
```

A library that calls into the standard library names it in the plan
(`"stdlib": "glibc"` or `"libstdc++"`); the calls are then decided as
for a program, and the library is not linked but named, for the client
to link. A reference the library's files do not define (a function the
client is to supply) stops the build. Without it, a reference outside the archive stops the build,
except what the compiler emits for the language (`memcpy` for a struct
copy, `__divti3` for a 128-bit division). Those are named, in the
report and the result's `external`, and in the receipt as
`shield-compiler-support memcpy`: the client's link supplies them. The
specification is SHD-17.

`--receipt-out=FILE` with `--shield` writes the receipt of the library's
interface for its clients (see receipts in the reference), with the
Shield verdict in it when the library has a level:

```text
shield stone trusted-functions 1 trusted-fields 0 declared-effects 0 trusted-contracts 0 library-functions 0
shield-trusted-function raw_peek
```

Name the archive in the plan, `"archive": "libgeo.a"` (`lib`, a name of
letters, digits, `_`, `-` and `+`, and `.a`); without it the archive is
`product.a`. The receipt names the archive by that file name, and the
client's assumptions say `assuming receipt libgeo.a`. Install the
archive and its receipt in one directory, the receipt next to the file
it names: with distinct names, the receipts of several libraries share
one directory.

A client compiles with pork's include directory (`-I<pork>/include`), as
the Shield builder compiles the library: a header that tests for
`<pork/annotations.hpp>` with `__has_include` otherwise defines its
types differently, and every call into the library is refused
(`receipt mismatch for 'struct Pt' (a Shield library is compiled with
pork's include directory, this program is not ...)`). The client needs
no `--target`: the builder compiles for `x86_64-unknown-linux-gnu`, and
the host's default `x86_64-pc-linux-gnu` matches it.

Put the receipt next to the archive. A client that reads it with
`--receipt` refuses it when the Shield line disagrees with the function
lines (a count, a trusted function it does not name, a function below
the level: the lines bound the level, so a Gold receipt needs gold or
diamond lines, a Diamond receipt diamond lines). The specification is SHD-11.

## Checking a delivery

Use the same checkout and toolchain to build, reproduce and analyze the
delivery. The directory option goes first. For example, from the checkout
with Pork in `build/pork` and a plan as above, run

```sh
python3 -I app/shield_build.py out --build plan.json --pork build/pork
build/pork --shield=out
build/pork --shield=out --gold --vector-bound=8 --shield-json
```

The default checks Stone and declared Bronze requirements. Use `--silver`,
`--gold` or `--diamond` for additional proofs. Under `--diamond` a product
function proved equivalent to a reference (`PORK_EQUIVALENT`) for every
input is Diamond: put the reference in the plan's `specification`, which
is analysed with the product but not linked, so the product can be
Diamond while its reference counts for nothing. Other supported options are `--jobs=N`,
`--silver-jobs=N`, `--no-silver-cache`, `--vector-bound=N`,
`--contracts=FILE` (the contracts of trusted functions, SHD-13),
`--trust=FILE` (named with its SHA-256 in the result), `--receipt-out=FILE`
(a library's receipt) and
`--color=auto|always|never`, which turns the marks on and off as in an
ordinary run. Sources and compiler options come from the reproduced
delivery. No filters apply.

The text report starts with the verdict (`🛡️ Shield: gold`, or
`Shield: gold` without marks), lists each function with the mark of its
level, ends with the summary of the product's functions that an ordinary
run has (`🐷 2 functions:` and one level a line), and repeats the verdict
as its last line. pork's runtime functions are listed but not counted in
the summary. `--shield-json` is unchanged.

The JSON object on stdout identifies the artifact by its SHA-256. A null
`level` means no Shield. Check `reason` on verification failure and `gaps`
for coverage problems. With complete coverage, `functions` lists each
function's level, object, build identity, preconditions, assumptions and
size bound. A zero bound means no additional input size restriction.
`limiting` identifies the lowest level or the functions preventing a
level. `trusted` names the trusted functions, the trusted fields the
verdicts rest on, the declared effects and the trusted contracts the
proofs assumed (`functions`, `fields`, `effects`, and `contracts` with
`name`, `file` and `sha256`); a trusted function's row in `functions` has `body_sha256` and
`declared_effect`. External startup code, specification inputs and
unselected archive members appear in separate lists. Diagnostics go to
stderr.

Exit 0 means a level was established, which can be lower than the requested
proof effort. Exit 1 means no level, including a failed reproduction.
Exit 2 indicates a usage or analysis error.

The fixed startup has no TLS initialization. The profile explicitly uses
`-fno-stack-protector` for both compilation and analysis. Stack protection
is absent in this experimental executable. The static link must resolve
every reference within the delivery, including weak references. Use this
experimental profile only for small compatible programs. A production
build with other settings requires its own inventory and verification.

## The inventory

The builder writes `inventory.json` into the delivery directory, and
`--shield` reads the copy verification reproduces, never the file
itself. Its `format` is a number, 4 today. A key added, removed or given
another meaning is a new number. An inventory of another format, or of
none (one an older Pork built), gives `Shield: unavailable` with "built
by another inventory format (N, this pork reads M): rebuild the
directory". Pork reads the inventory in one place,
`app/ShieldInventory.cpp`: a key that is missing, unknown or of another
type gives no level, with the key named.

Format 4 has these keys. Names of functions are linker names.

- `format`, `plan` (the plan's path), `compiler` (its version line),
  `product` (`program` or `library`); a library also has `archive`, its
  archive's file name, and `support`, what the compiler emits for its
  language that the client's link supplies (SHD-17).
- `flags`, `link` and `trace`: the compiler options, the link command and
  what the linker took.
- `linked_weak`, a program's: without a standard library, the weak
  definitions its link took, inline code a walk of one of its objects
  must have reached.
- `files`: each delivery file with its SHA-256; `product`, or the
  library's `archive`, is the artifact, and `symbols.json` the product's
  symbol table (below).
- `archives`: each archive of the plan with the members it gives;
  `unused`: the objects the link left out; `specification`: the
  specification-only sources, each with the digest of its text (they are
  analysed with the product); `external`: the startup code outside the
  inventory.
- `units`: per object, its `source`, `build` identity, `command` and
  `symbols` (its functions); `interface`, the functions a library
  exports; `graph`, the object's code as the linker sees it: `symbols`,
  each defined symbol with its `section` and whether it is `code`, and
  `relocations`, per section the names its relocations refer to; and
  `thunks`, each this-adjusting thunk that only forwards, with the
  function it forwards to.
- `std`, with a standard library: its `library`, `versions`, `files` with
  their SHA-256, and the archive `members` the link took.
- `runtime`, with pork's runtime: its `object`, `build`, `command`,
  `prover`, `functions` (each with what it does) and `not_stone`.

Every key is written, empty or not, except `std` and `runtime`.

`symbols.json` is the product's symbol table, for a reader who wants to
see why a name counted as the library's: each global name a product
object defines or refers to (without defining it), with the objects
that define it (`defined_in`), those that refer to it (`referenced_by`),
whether a library product exports it (`exported`), and what outside the
product's objects provides it (`provided_by`: a named library's file
such as `libc.a`, or `start.o` and `runtime.o`). A call inside one
object is resolved there and is no reference. The builder reads each
object's and the product's symbols once.

The inventory holds facts, not classes. With a standard library, Pork
draws the classes of SHD-15 from each object's graph
(`core/ShieldClasses.cpp`): from each product function, through data
such as virtual tables, the library functions it refers to, the project
code outside the inventory and the code named in std's namespaces it
reaches, and the std code that code reaches in turn. Code of an object
no product function reaches gives no level.

## Small working example

The [example plan](../examples/shield/plan.json) links a client with a
static archive. With the Gold prover installed, both functions prove
that their result must be zero. The first and the last line read
`🛡️ Shield: gold` (`Shield: gold` without marks).

```sh
python3 -I app/shield_build.py shield-demo --build examples/shield/plan.json --pork build/pork
build/pork --shield=shield-demo --gold --silver-jobs=1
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
established.


Shield rejects project conditionals controlled by `PORK_ANALYSIS`,
including whole functions that ordinary analysis can leave outside its
scope. The annotation header and system headers are exempt. A conditional
can change behavior without changing the product symbol list.
