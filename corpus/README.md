# The corpus

The corpus is Pork's specification in executable form: black-box tests run
by `tests/check_corpus.py` (ctest `corpus`, `corpus_silver`,
`corpus_esbmc`, `corpus_rules`). The rules themselves are in
`spec/1_stone.txt` (STN-n), `spec/2_silver.txt` (SLV-n) and
`spec/3_bronze.txt` (BRZ-n).

## Layout

One file per **area**, not one file per rule. An area (local references,
side effects, `std::vector` in Silver, ...) has many cases, both those that
should be accepted and edge cases that should be rejected. A rule can be
tested in several files.

- `NN_name.cpp` (or `.c`): the cases. A directory such as `04_multi/` is one
  case when it needs several translation units; all files in it go to the
  same Pork run, and expectations are also read from its headers.
- `NN_name.trust` (`trust.txt` in a directory): the trust file for the case
  (`--trust`). Cases run with `--no-std-trust`, so that a case depends only
  on itself; the line `// std-trust: builtin` in a file gives it the built-in
  std trust list instead.
- `NN_name.contracts.c` (`contracts.c` in a directory): contracts for trusted
  functions (`--contracts`).
- `NN_name.summaries` (`summaries.txt` in a directory): loan summaries
  (`--summaries`), which replace lines of `summaries/std.txt`.
- `// pork-args: ...` anywhere in the file: options for the whole file (for
  example `--silver`). Cases with `--silver` are skipped when the prover is
  not on `PATH`.
- `// std: c++20` anywhere in the file: the language standard, for rules
  that depend on it. The default is C++23 (C17 for C).
- `30_gaps.cpp`: known gaps with today's verdict. When a gap closes, the case
  moves to the right file and its verdict changes.

## A case

```cpp
// rules: STN-62
// expect: not-stone: modifies 't' while reference 'p' into it is live
void used_after_branch(Team& t, bool b) { ... }
```

Every function in the corpus has an expectation on the line above it:

```cpp
// expect: stone                       // no assumptions allowed
// expect: stone: assuming <substring> // a substring of the assumptions
// expect: bronze                      // with PORK_DEPENDS
// expect: trusted                     // pork::trusted, the body is not analysed
// expect: not-stone: <substring of the reason>
// expect: silver[: assuming <...>]    // with --silver
// expect: stone: not silver: <substring>
// expect[esbmc]: ...                  // replaces the line above with --silver-prover=esbmc
// expect-violation[: name]            // a broken PORK_STONE or PORK_DEPENDS (error, exit 1)
// expect-warning: <message>           // a warning of Pork's on the line below
// expect-note: <substring>            // a note of Pork's (a help entry) on the line below
// expect-error: <message>             // an error that stops the run (exit 2)
```

- Several verdicts on the same line (template instances) are given by
  stacked expectations that name the function:

  ```cpp
  // expect: identity<int>: stone
  // expect: identity<Holder>: not-stone: <reason>
  template <typename T> T identity(T x) { return x; }
  ```

  The name may contain spaces (`first_of<int, Vec2>`) as long as it does not
  start with a verdict word. An expectation without a name applies to every
  function on the line.
- `// expect[esbmc]: ...` is for cases where the provers find the same error
  but describe it differently.
- `// rules: STN-n, SLV-n` in the same comment block: the rules the case
  tests. Every case must have one. Unmarked cases and unknown or removed ids
  are errors (`corpus_rules`).

The test fails when an expectation has no matching output line, when Pork
reports a function without an expectation, when the verdict or the reason
differs, when expected and actual violations, warnings or notes differ, or
when the exit status is not 1 where violations are expected and 0 otherwise.
New rules start as new corpus lines.

## Coverage

```sh
python3 -I tests/check_corpus.py --rules corpus spec
```

writes per rule how many cases are accepted (`ok`: stone, silver or trusted
for an STN rule, silver for an SLV rule) and rejected, and flags what is
missing. A rule needs both sides, unless its heading in `spec/` ends with
`[allows]` (only accepted cases are required, `+` in the report) or
`[rejects]` (only rejected ones, `-`). `[test: Suite.Name]` points to
GoogleTest or ctest tests for what the corpus cannot express (exit status,
prover errors); unknown test names are errors.
