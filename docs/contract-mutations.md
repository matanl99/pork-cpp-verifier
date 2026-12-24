# Which changes does a contract detect?

Use `tools/contract_mutations.py` for a small, reviewed list of changes to
function bodies. Each entry names a source file, the exact function name
from Pork's report and edits of the form [one-based line, old text, new
text]. Each edit starts from the original source. For example, save this
as `bit.cpp`:

```cpp
#include <pork/annotations.hpp>
int bit(int x) {
  PORK_POST(int r, r == 0 || r == 1);
  return x & 1;
}
```

Save this as `plan.json`:

```json
[{"source":"bit.cpp", "function":"bit",
  "edits":[[4, "& 1", "& 3"], [4, "& 1", "& 0"]]}]
```

```sh
python3 tools/contract_mutations.py build/release/pork plan.json -- -std=c++23 -Iinclude
```

Run from the directory that the paths in the plan refer to. Supply
`--trust FILE` before the executable if needed. Use a single translation
unit per entry. The tool checks the original with Gold and each edited
copy with Silver, selecting the named function. It runs without a proof
cache and writes one JSON object per function. It never writes to the
original file. Before starting any proof, the tool checks all edits against snapshots
of the sources. Edits must match once on the selected line. Use function
names that identify exactly one row in the report. Overloads with the
same displayed name cannot be selected separately. Check that they
are in the intended body, outside contracts, macros and comments. The tool
rejects lines containing `PORK_` but does not parse C++.

In this example the first edit allows 2 and 3, which the postcondition
rejects. The second always returns zero and still passes. The score is
one half. Inspect each surviving edit before treating it as a gap. It may
have identical observable behaviour under the precondition.

`post_fraction` divides the number rejected by the target postcondition by
that count plus the number still proved. It is null if neither occurs.
Equivalence failures, other errors such as invalid shifts, failures of
Stone, undecided checks and failed runs are listed separately. They do
not enter this fraction. Only the reported verdict is classified. A
runtime error can hide a second fault, and an inconclusive proof cannot
show that an edit survives. Check size bounds and assumptions in the
details. Scores depend on the chosen edits and carry no guarantee about
untried changes.
