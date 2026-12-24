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

## A line

```json
{"name": "parse", "loc": "src/parse.cpp:12:6", "level": "silver",
 "verdict": "silver (up to 16 elements): assuming std::vector::size, std::vector size <= 16, type std::vector",
 "size_bound": 16, "declared_proved_for": "", "proved_for": "", "no_answer": false,
 "assuming": [{"text": "std::vector size <= 16", "kind": "bound"},
              {"text": "std::vector::size", "kind": "trusted"},
              {"text": "type std::vector", "kind": "trusted"}],
 "derived": []}
```

- **`name`, `loc`**: as in the report. The file has a line for every function
  the report shows, in the same order.
- **`level`** gives the first word of the verdict. The possible levels are
  `diamond` (with `--diamond`), `gold` (with `--gold`), `silver`, `bronze`, `stone`, `trusted` and `not-stone`.
- **`gold`** appears only with `--gold`. A successful witness gives `proved`.
  A completed query excluding any witness gives `nonrestricting`. An
  inconclusive query gives `unknown`. Other functions have `no-post` (no
  explicit postcondition in the prologue), `not-silver` (a postcondition
  but no Silver verdict), or `not-run` (no saved answer for an unselected
  query). See [Pork Gold](../examples/gold/README.md).
- **`return_uniqueness`** accompanies `gold`. It is `at-most-one` if no
  allowed input admits two different return values, `multiple` if one does,
  `unknown` for an inconclusive check, `unsupported` for unsupported outputs,
  or `not-run` when no check ran. The same assumptions and size bound apply.
  The optional `return_witness` string records the available scalar inputs
  and two results. When some inputs are omitted, the trace names them.
  The text report omits the unsupported and not-run statuses.
- **`diamond`** appears for a function with `PORK_EQUIVALENT`, also without
  `--diamond`: `reference` and `usr` name the reference, `location` is where
  the relation was declared, `domain` is `covered`, `uncovered`, `nonempty`,
  `empty` or `unchecked`, `status` is `equal`, `different`, `unknown`,
  `timeout` or `interrupted`, `proved` is true when the relation earns
  Diamond, `detail` holds the finding and `shared` the project helpers both
  functions call. See [Pork Diamond](diamond.md).
- **`verdict`**: the text after `name: ` on the report's line, with the
  assumptions in their full form (`--assumptions=full`) and without help
  entries.
- **`declared_proved_for`** gives the condition read from `PORK_PROVED_FOR`
  during Silver translation. It is empty if no condition was translated.
  A declaration alone does not mean the retry ran or succeeded. If both
  attempts time out, this field retains the condition, `proved_for` is
  empty and `no_answer` is true. When the full proof succeeds,
  `proved_for` is also empty, so check the level.
- **`proved_for`** gives the entry condition restricting the proof, or an empty
  string for no value restriction. Check both this field and `size_bound`.
- **`size_bound`** is N for a Silver or Gold verdict up to N elements and 0 otherwise.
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
  - `unknown`: a form pork does not classify yet. The corpus test fails on
    one, so a new form of assumption gets its kind (`core/Assumptions.cpp`).
- **`limit`** appears only on a verdict that is not silver for want of an
  answer, at a bound of the model, or for a form that is not translated
  (SLV-188). It says what stopped Silver, as the `limit:` line under the
  verdict does:
  `{"phase": "proof", "tool": "cbmc", "kind": "time", "value": 10, "unit": "s",
  "option": "--silver-timeout", "rerun": "--silver-function=f --silver-effort=thorough"}`.
  - `phase`: `translation`, `proof`, `reachability`, `self-test` or
    `selection` (not chosen by `--silver-function`);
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
- **`derived`**: bounds the proof checks itself and that are therefore not
  assumptions: a loop whose constant count comes from the code
  (`loop at line 9: 64 iterations`, SLV-81). The counter in the proof
  stays, so a wrong count is a finding, never a proof. They are not on the
  report's line.
