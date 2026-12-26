# Bronze: data flow

Bronze checks declared data flow: `PORK_DEPENDS` states what an output may
depend on, and Pork checks it against the flow it derives from the code. The
rules are in [spec/3_bronze.txt](../spec/3_bronze.txt). How to write the
requirements is in the [reference](reference.md#pork_depends-data-flow-bronze).

## The levels are cumulative: Stone ⊆ Bronze ⊆ Silver

As in SPARK, a Silver function is also Bronze, and a Bronze function is also
Stone. A function that breaks a declared flow requirement never gets the
verdict silver, even when it is proved free of run-time errors.

SPARK puts flow analysis below proof because proof rests on three things
that flow analysis guarantees:

1. **Initialization.** The prover does not model uninitialized values.
2. **No aliasing.** SPARK's aliasing rules are checked by flow analysis.
   Without them the proofs are unsound.
3. **Frame conditions (`Global`).** After a call, the proof must know what
   may have changed.

The fourth, `Depends` (what depends on what), is not used by proof. That it
sits below Silver is a choice: the levels are a staircase, not only a
technical dependency. Pork makes the same choice, so that "silver" also means
that the flow holds.

## Pork's Stone already does SPARK's Bronze without contracts

| SPARK Bronze | Pork |
|---|---|
| Initialization before reading | Stone: a read before assignment is rejected |
| No aliasing | Stone, G3 (the [loan model](stone_model.md), STN-62) |
| Frame conditions (`Global`) | Stone: no globals, and the signature is the frame condition. Only non-const reference parameters can change, and G4 makes sure the signature does not lie |
| `out` parameters | As SPARK's `out`: an uninitialized local may be passed to a `T&` or `T *` parameter when the callee writes all of it on every normal return path before reading it (STN-17). A partial write is refused. Narrower in what it covers: a scalar or a struct of scalar fields, and a non-virtual callee whose body is analysed |
| `Depends` | Pork's Bronze, below |

So Pork's levels do not match SPARK's exactly: Pork's Stone is roughly
SPARK's Stone plus most of its Bronze without contracts.

## What the verdict bronze means

- **Without declared requirements:** the same as Stone. No function loses
  Silver for lacking flow requirements.
- **With requirements** (`PORK_DEPENDS`, `PORK_DEPENDS_RESULT`): every
  requirement holds against the derived flow. A broken requirement fails
  Bronze, and with it Silver.
- **The derived flow** is information, not a verdict. `--flow` shows it.

## The derived flow

For each Stone function, for normal return (as in SPARK, a loop that never
ends and an exception do not count):

- for each output (the result, each non-const reference parameter and its
  fields, `*this` in a non-const method): which inputs it may depend on,
  including control dependencies (conditions that decide which value reaches
  the output), and its own value on entry when a write may not happen;
- which places are written **possibly** and which **always** (on every
  normal return path).

```
quote: bronze
  flow: return <- d, price
  flow: audit <- price (always written)
```

The adapter (`adapters/clang/FlowBuild.cpp`) turns the body into a flow
graph. The core (`core/Flow.cpp`) computes dependencies, control
dependencies (post-dominators) and sure writes, and combines summaries
across calls and translation units. It handles callees first and uses a
fixpoint only within a group of functions that call each other. It builds
on the loan model's places and paths.

After Stone classification, [Bronze](../core/Bronze.cpp) checks each
declared requirement against the inferred flow. It also requests flow
summaries for warnings, `--flow` and receipt generation. Requesting a
summary alone leaves the function's declaration status unchanged.
[Analyse](../core/Analyse.cpp) passes the verdicts to Silver and reuses
the summaries for reporting, receipts and the flow oracle.

Trusted code without flow data is conservative: every output depends on
every input and on its own value on entry, and no write is sure. Only data
may make this narrower, never a guess.

### Lambdas

A lambda passed straight as an argument (`std::visit`, `std::ranges::sort`)
or a local lambda (`auto f = [..]{..}; f(x)`) reaches the outside only
through its captures: by value it is read (for a local lambda, the value
when it was created), by reference it may be written, and the call is
unknown code. The same holds for a `const` local lambda and a lambda called
directly (`[a] { .. }()`).

A call of a local lambda whose body can be followed uses the body's own flow
instead: captures by reference are output parameters, captures by value and
the lambda's parameters are inputs. What the body writes on every path is
then written in full, and the result depends only on what the body reads.
This does not apply to `mutable` lambdas, `[this]`, init captures, a
captured local reference, two captures of the same place, or an argument
that is a captured place.

### Reads through pointers

A read through a `const T*` (`*p`, `p->f`, `p->g()`) depends on the
pointer's value and on what it may point to when the read happens. A pointer
parameter that is never assigned points to the parameter itself, like a
reference parameter. A local points to the union of what it is assigned
(`&place`, `nullptr`, `c ? x : y`, such a parameter). The pointer's own value
is only *which* object (what chose it: the index in `&a[i]`, the condition in
`c ? &x : &y`), not the target's value when the address was taken:
`int x = a; const int* q = &x; x = b; return *q;` depends on `b`. Where the
pointer's value is passed on (argument, copy, return), the values of its
targets at that moment go with it, so `rd(q)` after `x = b` depends on `b`.
A pointer with any other target (a call, another local pointer, `p[i]`), or
one used other than by reading and assignment, gives
`not computed: read through a pointer`.

### Local string views

A local `std::string_view` is followed like such a pointer (BRZ-11) when it
is only read, shortened (`remove_prefix`, `remove_suffix`) or assigned, and
each value it gets views a string literal, a local or parameter
`std::string`, a `std::string_view` parameter or another such view (also
`v.substr(i)`). A read of the view reads the view and those strings as they
are then: `std::string_view v = o; o[0] = 'X'; return v[0];` depends on the
write. A view of a literal depends only on what moved it. A view that is
swapped, moved, captured, bound to a non-const reference, iterated with a
range for or returned gives `not computed: read of a local view or
iterator, whose target is not a known place`.

### Local iterators

A local iterator of the standard library that is only read (`*it`,
`it->second`, `it == c.end()`, `it - c.begin()`) is followed the same way
(BRZ-13) when it comes from `c.begin()`, `c.find(k)` and the like on a
container that holds its elements and is a known place, or from a standard
algorithm over such containers:

```cpp
const auto it = std::find(v.begin(), v.end(), x);
return it == v.end() ? 0 : 1;   // depends on v and x
```

A read of the iterator reads its position (what its initializer read) and
the container as it is then. An iterator that is stepped (`++it`),
assigned, or points into a view such as `std::span` is not followed.

### Tasks

The task of `std::async` and of a `std::jthread` (BRZ-15) is a call of
the function it runs, where it starts, with copies of the arguments;
`std::ref(x)` passes x itself:

```cpp
int out = 0;
{
  std::jthread t(put_if, std::ref(out), x, on);
}
return out;   // depends on x and on
```

A `std::async` task may be deferred and never run, so what it writes
through `std::ref` is only maybe written: the old value still counts.

### Throws

A path that ends in `throw` (STN-83) does not lead to the normal exit. The
condition before the throw counts as a control dependency for what follows,
which is an overestimate. Outputs where a function throws still count: the
throw, and every call of an own function that may throw, are exits whose
state is merged with the exit's (BRZ-2). A write after such a call depends
on the call's arguments, as after `if (c) throw`. The same holds for a std
call, unless the function is `noexcept` or BRZ-2's list says that it throws
only for resources: `v[i]`, `v.push_back(x)`, `o.value_or(d)`, `std::sort`
and `std::println("{}", n)` are on it, `v.at(i)`, `o.value()`,
`std::get<T>(var)`, `s.substr(p)`, `std::string(s, p)` and `std::stoi(s)`
are not, and neither is any std function the list does not name. A write
after `v.at(i)` depends on `v` and `i`, and an output not written yet may
keep its entry value. A call on the list is an exit again when it runs code
of the program that may throw: an element's copy, an `operator<` that
`std::sort` or a `std::map` uses, a lambda passed to an algorithm. Calls in
a `noexcept` function are no such exits. std::bad_alloc is taken as
ending the program: the flow does not follow it. std::length_error from a
size is followed unless the size is known to fit: `v.resize(n)`,
`v.reserve(n)`, `std::vector<int> v(n)` and `s.append(n, c)` are exits that
`n` decides when `n` is a parameter (an `int` may be negative, a
`std::size_t` may be past `max_size()`) or arithmetic (`s.size() + 1`),
and are not when `n` is a constant, a `std::uint32_t` or narrower, or
`w.size()` of an existing container, unless the elements are so large that
`max_size()` is below what memory can hold (`std::vector<Huge>` resized to
a string's size is an exit).

### When the flow is not computed

`not computed: <why>` is given where a write does not show as a place:

- iterators, pointers or views written through
  (`std::sort(v.begin(), v.end())`, `*s.begin() = c`). Reading through a
  standard iterator only reads (BRZ-12): `*s.begin()`, `*s.rbegin()` and
  `s.end() != s.begin()` depend on `s`, as with `cbegin()`;
- destructors with user code. An implicit or `= default` destructor is
  followed into bases and fields, and a standard library template into its
  type arguments, so a struct with a `std::vector<int>` has no user code but
  `std::optional<Guard>` with its own `~Guard` has;
- base initializers;
- a lambda used as a value;
- reads through pointers other than those above.

A flow that is not computed meets no requirement.

## Statements without effect (BRZ-7)

`PORK_DEPENDS` is an upper bound: an output may depend only on what is
listed. A function that depends on too little always meets it, for example
`if (valid);` (the empty statement is the whole body of the if) or
`static_cast<void>(round_is_open(answer));` (the check is discarded). So the
flow also lists statements and conditions whose value reaches no output,
like SPARK's "ineffective statement":

```
count_vote: stone
  flow: return <- count
  flow: no effect: the condition at line 5
```

Also without requirements and without `--flow`, each such finding is a
warning on stderr, once per place (the instances of a template share it),
without changing the verdict or the exit status. `--no-warnings` turns it
off:

```
empty_guard_case.cpp:5:9: warning: the condition has no effect
```

A function with requirements and such a statement is not bronze. Reaching an
output means that the value, directly or through later statements,
conditions and calls, reaches the result, an output parameter at return or
where the function throws, or a call of unknown or trusted code (or of a
function with such an effect, or one that may throw). It is computed with a
marker per statement and condition in the same analysis as the dependencies,
after the fixpoint. A const method of a class with reference or pointer
fields changes `*this` like a non-const method (`game_.x = 1` writes through
the reference), also at the call.

Reported are: the initialization of a local (not a range-for variable), an
assignment, a call that is the whole statement, and the condition of `if`,
`while`, `for`, `do` and `switch`. The operands of `a && b` and `c ? x : y`
are parts of one value. Code that is never reached is not reported.

## Requirements

The form was chosen from real requirements (a scoring module, an invoice, a
ratio, a choice of source, a job status, a ten-level call chain). All of
them needed the same form: an allowlist per output,
`PORK_DEPENDS(output, allowed...)` and `PORK_DEPENDS_RESULT(allowed...)`,
first in the body. Sure writes were not needed: when a write may not happen,
the output's value on entry becomes a dependency, and it is not in the list.

- A dependency outside the list, an overestimate, or `not computed` fails the
  requirement. Pork cannot tell an overestimate from a real dependency.
- A broken requirement gives `stone: not bronze: ...` even when the proof
  holds, and `error: 'f' does not meet PORK_DEPENDS: ...` on stderr with exit
  status 1, like `PORK_STONE` (BRZ-6). This also applies to a requirement in
  a function that is not Stone or whose body is trusted.
- `PORK_DEPENDS(out)` with no allowed places: the output is a constant.
- `PORK_PRE` is an assumption, not a dependency, as in SPARK.
- Bronze is decided before Silver's fixpoint: a function whose requirements
  do not hold is still proved (the oracle checks it), but it is lowered
  before callers are checked against its postcondition, so they fail too.
- Not yet: requirements on the element at a given index.

### Where a requirement may stand

The requirements stand in the leading part of the body, which is the same
rule for Stone, the translator and the flow: `PORK_PRE`, `PORK_POST`, leading
`assert` (also when disabled by `NDEBUG`) and `PORK_DEPENDS`, in any order. A
requirement in a local class belongs to the method, not to the enclosing
function.

- A requirement anywhere else in a body (constructor initializer, lambda,
  `sizeof`) is an error:
  `error: PORK_DEPENDS in the body of 'f' must come before all other statements`.
- A requirement outside every function body (a field initializer, the
  initializer of a global, static member or enum constant, a default
  argument, `static_assert`, ...) belongs to no function, not even one that
  uses the initializer or the default argument:
  `error: PORK_DEPENDS in the initializer of field 'Cfg::b' is outside a function body`,
  exit status 1.
- Placement is checked in the source, also in a template that is never
  instantiated. An instance where an `if constexpr` branch is discarded does
  not remove the error. The flow itself is checked only on instances.

## The dependency oracle (`--flow-oracle`)

A test oracle for the derived flow, hidden from `--help` and requiring
`--flow --silver`. For a Silver function and each part of an output (field,
element, size, the result), the function runs twice in the same C program:
the parts of the input that the flow says the output part depends on are
assumed equal, the rest is arbitrary, and the prover shows that the output
part comes out equal. A counterexample is `flow oracle: HOLE`. It checks
every value within the bounds, not a sample, and reuses Silver's harness.

- **Sure writes** are checked by the same thing: "always written" means that
  the output does not depend on its own value on entry, so rewriting the same
  value counts correctly.
- **Normal return:** the preconditions are assumed, Silver has shown that no
  run-time error and no throw is reached, and a throw ends the path.
- **Not checked:** functions that are not Silver; functions that reach a
  contract (`std::fabs`, a `PORK_POST` contract), since a contract gives
  arbitrary values and two runs may differ without the inputs differing;
  context references, constructors and lambdas.
- **Parts** are tied to the flow's places: `v[*]` and `v` belong together
  both ways, since a fixed set of elements also fixes the size.
- **Self-test** (`--flow-oracle-selftest`): Pork drops one dependency per
  output (with its parts) before the check, and the holes must then show.
- With `--flow-oracle`, the flow is checked before the verdict. A function
  whose requirements hold but whose flow the oracle could not check gets the
  line "the flow requirements rest on a flow the oracle did not check".

## Tests

- `tests/data/flow/` with `tests/check_flow.py`: black-box cases with the
  expected flow, including sound cases for writes through loans (`v[i] = x`
  and `*it = x` are weak updates), returned references, lambdas with
  reference captures, whole structs against fields, std algorithms, pointer
  reads, throws and destructors.
- `tests/data/flow/09_matrix/`: reads and writes the same element in every
  way it can be reached: directly, through a local reference (also with the
  index changed afterwards), a helper with `const T&` and `T&`, two levels,
  another translation unit, a field, const and non-const receivers, nested
  fields, range-for, a call that writes the index variable, statements with
  temporaries, control dependencies and sure writes. Every case is marked
  `// flow oracle: ok`.
- ctest `flow_oracle`, `flow_oracle_esbmc` and `flow_oracle_selftest` run the
  oracle on the flow tests. The corpus expects every warning with
  `// expect-warning: <message>` on the line above.
