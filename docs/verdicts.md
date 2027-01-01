# Every verdict with its assumptions (`--verdicts-out`)

A verdict such as `silver: assuming std::vector size <= 16, input std::cin`
holds only as far as its assumptions do. Some of them are trusted code, some
are input and output outside the program, and some are bounds of Silver's
model, above which inputs are not proved. `--verdicts-out=FILE` writes each
function's verdict with every assumption and its kind, one JSON object per
line, so that what limits a proof can be counted and compared between two
versions of pork or of the code. The report and the exit status are the same
with and without the flag (`tests/check_verdicts.py`), except when the
file cannot be written: then pork says so and exits with 2, as for
`--reasons-out` and `--receipt-out`.

## Proof events (Silver)

With `--silver`, a line is written as soon as a function's first safety
proof finishes, in the order the proofs finish, so the file can be read
while the run goes on (`tail -f`). Such a line has `event` and is not a
verdict:

```json
{"event": "proof", "name": "parse", "loc": "src/parse.cpp:12:6", "result": "no error"}
```

`result` is `no error` (the prover found no run-time error in the
function's own proof), `error` (it found one) or `no answer` (a timeout, a
limit or a prover error). A proof whose only failures are throws in called
functions that a handler of the function catches (SLV-43) is `no answer`
too: its verdict is `not supported yet`, not an error. The verdict can still differ: retries, the
functions it calls, bounds and contracts are settled only after every
proof, and the verdict lines come then, in the report's order. A script
that reads the verdicts skips lines with `event`. A proof answered from the
Silver cache is an event too; a function that is not proved has none.
With `--silver-racers` the event comes when the race has decided the
function, one per function: `no error` when it is Silver, `error` when the
race found one, `no answer` otherwise. The solvers that were stopped write
none.

## A line

```json
{"name": "parse", "loc": "src/parse.cpp:12:6", "level": "silver",
 "verdict": "silver (up to 16 elements): assuming std::vector::size, std::vector size <= 16, type std::vector",
 "size_bound": 16, "declared_proved_for": "", "proved_for": "", "exit_type": "", "exit_guard": "",
 "no_answer": false,
 "assuming": [{"text": "std::vector size <= 16", "kind": "bound", "source": "analysis"},
              {"text": "std::vector::size", "kind": "trusted", "source": "trust list"},
              {"text": "type std::vector", "kind": "trusted", "source": "trust list"}],
 "derived": [], "findings": [], "unchecked": [], "help": []}
```

- **`name`, `loc`**: as in the report. The file has a line for every function
  the report shows, in the same order, after the proof events.
- **`level`** gives the first word of the verdict. The possible levels are
  `diamond` (with `--diamond`), `gold` (with `--gold`), `silver`, `bronze`, `stone`, `trusted` and `not-stone`.
- **`gold`** appears only with `--gold`. A successful witness gives `proved`.
  A completed query excluding any witness gives `nonrestricting`. An
  inconclusive query gives `unknown`. Other functions have `no-post` (no
  explicit postcondition in the prologue), `not-silver` (a postcondition
  but no Silver verdict), or `not-run` (no saved answer for an unselected
  query). See [Gold](../examples/gold/README.md).
- **`return_uniqueness`** accompanies `gold`. It is `at-most-one` if no
  allowed input admits two different return values, `multiple` if one does,
  `unknown` for an inconclusive check, `unsupported` for unsupported outputs,
  or `not-run` when no check ran. The same assumptions and size bound apply.
  The optional `return_witness` string records the available scalar inputs
  and two results. When some inputs are omitted, the trace names them.
  The text report omits the unsupported and not-run statuses.
- **`exit_guard_restricts`** and **`exit_guard_never`** are for a Silver
  function with a proved declared exit (`PORK_THROWS_IF`, GLD-8). Silver
  does not prove a declared exit yet
  ([reference](reference.md#silver)), so they do not appear yet.
- **`diamond`** appears for a function with `PORK_EQUIVALENT`, also without
  `--diamond`: `reference` and `usr` name the reference, `location` is where
  the relation was declared, `domain` is `covered`, `uncovered`, `nonempty`,
  `empty` or `unchecked`, `status` is `equal`, `different`, `unknown`,
  `timeout` or `interrupted`, `proved` is true when the relation earns
  Diamond, `detail` holds the finding and `shared` the project helpers both
  functions call. See [Diamond](diamond.md).
- **`verdict`**: the text after `name: ` on the report's line, with the
  assumptions in their full form (`--assumptions=full`) and without help
  entries.
- **`declared_proved_for`** gives the condition read from `PORK_PROVED_FOR`
  during Silver translation. It is empty if no condition was translated.
  A declaration alone does not mean the retry ran or succeeded. If both
  attempts time out, this field retains the condition, `proved_for` is
  empty and `no_answer` is true. When the full proof succeeds,
  `proved_for` is also empty, so check the level.
- **`exit_type`** and **`exit_guard`** are for a declared exceptional exit
  (`PORK_THROWS_IF`) that Silver proved (SLV-249). Silver does not prove a
  declared exit yet ([reference](reference.md#silver)), so both are empty.
  The declaration adds nothing to `assuming`; a `throw` in the body adds
  `throws E` there (STN-83), as without a declaration.
- **`allocates`** and **`allocates_assuming`** appear only with
  `--allocation`, for a verdict of Stone or above (STN-270). `allocates` is
  `nothing` or the first allocation as the text line gives it.
  `allocates_assuming` lists the believed `PORK_NO_ALLOC` marks of trusted
  functions (`no allocation in f`).
- **`proved_for`** gives the entry condition restricting the proof, or an empty
  string for no value restriction. Check both this field and `size_bound`.
- **`size_bound`** is N for a Silver or Gold verdict up to N elements and 0 otherwise.
- **`stack_bound`** and **`stack_unknown`**, only with `--stack-usage`: the
  stack bound in bytes and null, or null and why there is none, for a
  Silver verdict and above and for one that only `--stack-limit` made
  `not silver (stack limit)`; both null below Silver otherwise (SLV-253,
  SLV-256).
- **`threads`**, only with `--stack-usage`: one object per place in the
  function, or in what it reaches, that starts a thread, with `location`,
  `function` (null for the function's own places), `stack_bound` and
  `stack_unknown` as above, for the thread's own stack; empty where the
  stack fields are null (SLV-257).
- **`heap_bound`** and **`heap_unknown`**, only with `--heap`: the heap
  bound in requested bytes and null, or null and why there is none, for a
  Silver verdict and above; both null below Silver (SLV-261).
- **`no_answer`**: the prover gave no answer (`not silver (no answer)`).
- **`assuming`**: every assumption in its full form, as the trust files name
  them, each with its kind:
  - `trusted`: a trusted function or type the verdict rests on, a trust-file
    line (`dispatch`, `view`, `fields`, `every ... (CRTP)`), a precondition of
    a trusted function, or a property of the platform (`iec559 double`);
  - `io`: input and output outside the program (`input std::cin`,
    `output std::ofstream`, `filesystem: no race`);
  - `bound`: a bound of the model (`std::vector size <= 16`,
    `std::span size <= 16 for 'src'`); inputs above it are not proved;
  - `derived`: a bound every run keeps (`std::span size <= PTRDIFF_MAX /
    element size`, which no object can exceed);
  - `contract`: the contract of a trusted function from a `--contracts`
    file (`the contract of half`): the proof assumed its postcondition,
    which nobody proved (SLV-21). A trusted function without one is
    `trusted`; the contracts of `contracts/std.c` stay under the std
    function's name;
  - `unknown`: a form pork does not classify yet. The corpus test fails on
    one, so a new form of assumption gets its kind (`core/Assumptions.cpp`).

  and with where it comes from, its `source`, who vouches for it:
  - `analysis`: pork's own model (a bound, input and output, a derived
    bound);
  - `attribute`: the source says so: a `PORK_TRUSTED` body or
    declaration, a trusted field;
  - `trust list`: a trust list names it (`--trust`, or pork's data for the
    standard library);
  - `contract`: a `--contracts` file promises it (`the contract of half`);
  - `receipt`: another library's receipt (`receipt libgeo.a`, and what
    that library's verdict assumed).

  An assumption reached through two sources is listed once, with the
  first.
- **`limit`** appears only on a verdict that is not silver for want of an
  answer, at a bound of the model, or for a form that is not translated
  (SLV-188). It says what stopped Silver, as the `limit:` line under the
  verdict does:
  `{"phase": "proof", "tool": "cbmc", "kind": "time", "value": 10, "unit": "s",
  "option": "--silver-timeout", "rerun": "--silver-function=f --silver-effort=thorough"}`.
  - `phase`: `translation`, `proof`, `reachability`, `self-test` (the
    precondition and `PORK_PROVED_FOR` self-tests) or `selection` (not
    chosen by `--silver-function`). For a prover that stopped, the phase,
    the tool and the limit come from the query and the prover, not from
    the wording of the message;
  - `tool`: `pork` or the prover (`cbmc`, `esbmc`);
  - `kind`: `time`, `memory`, `conflicts`, `iterations`, `elements`,
    `characters`, `bounds`, `not translated`, `not run`, or `tool error` (the
    prover failed without reaching a limit: more time or memory is not the
    advice);
  - `value` and `unit`: the limit that was reached (`10` `s`, `64`
    `iterations`), `0` and `""` when the reason does not give one;
  - `option`: the option that moves the limit, `""` when none does;
  - `rerun`: options that prove the function again past the limit, `""`
    when pork has none to suggest.
- **`not_silver`** appears only on a verdict that is Stone but not silver:
  the kind in parentheses on the line (`error`, `model limit`, `no answer`,
  `not supported`, `callee`, `contradiction`).
- **`findings`**: every finding of the proof that gave the answer, in the
  prover's order, also without `--silver-findings=all`. The verdict names
  the first one to report and counts the rest (`(+1 more)`); here each has
  - `file` and `line`: where it is (`""` and `0` when the finding has no
    place, as a call with no contract);
  - `text`: the finding, without the tip;
  - `kind`: the kind the text has as a reason, so a finding of the model
    (`model limit`) can be told from an error in the code;
  - `advice`: the tip in parentheses on the report's line, when there is one;
  - `help`: the help entry of the finding (`--explain`), when there is one.

  ```json
  "not_silver": "error",
  "findings": [
    {"file": "a.cpp", "line": 17, "text": "std::ostringstream may grow beyond 24 characters (raise --vector-growth)",
     "kind": "model limit"},
    {"file": "a.cpp", "line": 19, "text": "precondition of 'std::string::operator[]': index <= size()",
     "kind": "error", "advice": "prove it, or use at() to throw std::out_of_range instead"}]
  ```

  The list is empty for a verdict with no finding: a function that is
  silver, and a reason that is not a finding (a time limit, a contract).
- **`unchecked`**: the checks of the `unchecked:` line under the verdict,
  each with its lines (`"pointer (line 19)"`). With `not_silver` equal to
  `model limit` they are unchecked beyond the model, otherwise not checked
  at all.
- **`help`**: the help entries of the verdict line (`["HLP-TIMEOUT-1"]`),
  which `verdict` leaves out.
- **`model_inputs`** appears only with `--silver-counterexample` on a
  verdict that has a counterexample: its lines (`["len = -2147483648"]`).
- **`derived`**: bounds the proof checks itself and that are therefore not
  assumptions: a loop whose constant count comes from the code
  (`loop at line 9: 64 iterations`, SLV-81). The counter in the proof
  stays, so a wrong count is a finding, never a proof. They are not on the
  report's line.
