# Every reason per function (`--reasons-out`)

The report names one reason per function: the first obstacle pork meets. A
function in real code often has several, so the report does not show what a
change of one rule would give. `--reasons-out=FILE` writes every reason it can
find, one JSON object per line, for measuring that. The report, the verdicts and
the exit status are the same with and without the flag (`tests/check_reasons.py`).
The file is the same in every run, with and without `--jobs`: where several
loans break a rule, the loan model names the one first in the source, not the
one first in memory.
Only Stone: the file says nothing about Bronze or Silver.

## A line

```json
{"name": "Cache::get", "loc": "src/cache.cpp:17:7", "verdict": "not-stone",
 "reasons": [
   {"rule": "STN-7", "kind": "field-type",
    "text": "member of non-object type Cache (field 'hits' of Cache is mutable)",
    "field": "hits", "class": "Cache", "inner_field": "hits", "inner_class": "Cache"},
   {"rule": "STN-39", "kind": "pointer-arithmetic", "text": "pointer arithmetic or ordering: +",
    "help": "HLP-SPAN-1"},
   {"rule": "STN-22", "kind": "global", "text": "uses variable 'counter' with static storage",
    "help": "HLP-GLOBAL-1"},
   {"rule": "STN-62", "kind": "loans", "text": "loans: ..."},
   {"rule": "?", "kind": "not-analysed", "text": "checks between functions not run: ..."}],
 "callees": ["bump@src/cache.cpp:31:5"],
 "id": "Cache::get@src/cache.cpp:17:7"}
```

- **`name`, `loc`**: as in the report. **`id`**: `name@loc`, unique in the file:
  further functions shown with the same name and place (lambdas, template
  instances that print alike) get `#2`, `#3` ... in the order of the file.
  The file has a line for every analysed function, also those that the report
  leaves out (`--only`).
- **`verdict`**: `stone` (also for a function that is Bronze or Silver),
  `not-stone` or `trusted`. Stone and trusted functions have empty `reasons` and
  `callees`.
- **`reasons`**: the function's own obstacles, in this order:
  1. the reason in the report, unless it is a call (see `callees`);
  2. the preprocessor (STN-131): every condition and macro, not only the first;
  3. the rules: the signature (the class of a method, the return type, each
     parameter), then every statement of the body, then the checks over the whole
     function;
  4. the loan model (STN-62), which always runs;
  5. calls that are obstacles in themselves: a function with no definition that
     is not trusted, threads (STN-169), STN-128, STN-174;
  6. `not-analysed` when the function has reasons of its own: the checks between
     functions (STN-17, STN-55, STN-109, STN-89) only run for a function without.

  Within a statement only the first reason is found: a statement with two
  problems gives one. The same text twice is listed once. The accounting check
  (`G1: ... no rule accounted for it`) only runs for a function without other
  reasons: after a reason, the rest of that statement was never looked at.
- **`callees`**: the called functions (by `id`) that are not Stone, also each
  implementation of a dispatching call that is not Stone. Their own lines say
  why. When the report says `calls non-stone 'g'` or `dispatches to non-stone
  'g'`, g is the first. A call is never a reason in `reasons`.

## A reason

- **`text`**: the text as in the report.
- **`kind`**: a short key for grouping: `preprocessor`, `field-type`,
  `parameter-type`, `return-type`, `local-type`, `expression-type`, `global`,
  `pointer-arithmetic`, `side-effect`, `variadic`, `exception`, `unsupported`,
  `loans`, `no-definition`, `threads`, `hidden-code`, `error-category`, `odr`,
  `not-analysed`, `other`. The key comes from the text (`core/Reasons.cpp`); a new
  message falls under `other` until it gets one. `threads` is every reason of
  the thread rules: STN-169 and the rules for the tasks and threads Stone code
  starts (STN-190, STN-192, STN-204 to STN-211), the atomic counters
  (STN-265) and the condition variable wait (STN-266), also when the text
  begins with `loans:`.
- **`rule`**: the rule id in the text, otherwise the rule that the kind's check
  enforces (`field-type`: STN-7, `parameter-type`: STN-12, `return-type`: STN-9,
  `local-type`: STN-14, `expression-type`: STN-18, `global`: STN-22,
  `pointer-arithmetic`: STN-39, `side-effect`: STN-20, `variadic`: STN-5, `loans`:
  STN-62, `preprocessor`: STN-131, ...), otherwise `?`.
- **`field`, `class`**: in a type reason, the first field the text names and its
  class (for a method: the field of its own class that leads to the problem).
  **`inner_field`, `inner_class`**: the last one, the field that is not a value
  type.
- **`macro`**: in a preprocessor reason, the macro of the condition (`under a
  condition on X`, `the compiler macro 'X'`).
- **`help`**: the [help entry](help/README.md) for the reason, as the report
  writes it last on the line (` [HLP-SPAN-1]`); left out when no entry fits
  that text for certain. `pork --explain HLP-SPAN-1` writes the entry.

## Counting what a change would give

A function becomes Stone when all its reasons are accepted and all its callees
become Stone (the greatest fixpoint, as pork computes Stone). A script can try
"accept every reason of kind K" by removing those reasons and iterating over
`callees`. Two limits:

- **Follow-on reasons.** Going on after an obstacle can give reasons that the
  first one causes: a parameter of a class that is not a value type gives
  `parameter-type`, and each use of it in the body can then give
  `expression-type` for the same class. Accepting the first without the second
  undercounts.
- **What pork cannot see past.** A statement is checked only up to its first
  reason, and the checks between functions do not run for a function with own
  reasons (`not-analysed`). Accepting a kind can uncover a reason the file does
  not list, so the count is an upper bound for the functions it names.

## A missing definition and a suggested trust name

The suggestion identifies a lookup key. Several overloads, template
specialisations or generated calls can share it. Before adding a line,
locate the selected declaration and any definition in the translation
units. For project code, include the definition. For a standard operation,
check its public signature and the implementation selected for these
arguments. An internal helper name can change between library versions.

Check which arguments the call may modify or retain, what the result
borrows, and what must hold before the call. Include callbacks, conversions,
exceptional exits, external effects and shared state. For example, a
by-value integer conversion may be independent of storage while creating
its argument calls an operator supplied by the program. Trusting the
conversion does not discharge that operator.

Compare the verdict with and without a narrowly scoped test trust file.
Use `--assumptions=full` to see the individual names and `--flow` to
check the dependencies. Check Silver separately. An assumption used to
admit a call in Stone supplies no proof of the returned value.
