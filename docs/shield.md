# Delivery coverage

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
prevents coverage. A trusted or rejected function inside a fully observed
product prevents a level. The assessment retains the affected functions.

For Stone functions, only an explicit successful flow check raises the
level to Bronze. A failed flow requirement leaves Stone. Silver retains
its existing proof requirements. Gold additionally requires a proved
witness. A missing, inconclusive or nonrestricting witness leaves Silver.

The product receives the lowest supported level. All functions at that
level are listed. Preconditions, assumptions and input bounds remain
attached to each function, including functions above the minimum.
Complete coverage can coexist with a proof limited to eight elements.

## Reproducible build profile

The first supported profile builds a static x86-64 Linux executable from
trusted, stable local sources. It requires Clang 23, llvm-nm, llvm-objdump
and ld.lld. Use ordinary non-inline free functions, including an
`int main()` with no arguments. The fixed entry stub calls main and exits
through Linux. It is an explicit external assumption. There is no runtime
startup, constructor runner, standard library link or dynamic loading.

Create a plan next to the sources, for example in `plan.json`.

```json
{"sources":["main.cpp","sum.cpp"],"defines":["COUNT=4"],"specification":["ref.cpp"]}
```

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
