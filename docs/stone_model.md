# Stone's loan model

Stone checks loans and aliasing with one general model instead of a rule per
idiom (STN-62). The model always runs, and a function is Stone only when both
the rules in [spec/1_stone.txt](../spec/1_stone.txt) and the model accept it.
`--loans=report` gives the same verdict and also writes both verdicts under
each function (`  loans: ok; local: ok`). The model is implemented in
`adapters/clang/LoanCheck.cpp` and the files it includes.

In C++, prefer `nullptr` for a null pointer. Stone also accepts `p == NULL`
when the header expands `NULL` to GNU `__null`. That extension has integer
type, so it can select a different overload from `nullptr`. In C, `NULL`
is `((void*)0)`, and Stone accepts it as the null pointer, as `0`.

## Why a model

Most of what Stone must check about references, pointers, iterators, spans
and proxies is the same two things in different forms:

- **a value that borrows something**, and
- **a call with an effect**: it reads, writes, or invalidates loans.

When such cases are coded one by one, a combination can be missing without
anyone noticing. With a model, a new idiom needs a **summary** (data), not a
new rule (code), and soundness can be argued from a few guarantees.

## Owning fields and method proofs

An owning pointer field is private. At a method boundary it is either
null or the sole owner of one live allocation. The object behind the
pointer must itself be a value that carries no loans. For example, a
record containing an integer can qualify. A record containing a
`std::string_view` into the caller's string cannot. Allocating that record
does nothing to keep the string alive. The same restriction applies to
nested views, references and observing pointers.

Stone checks each method body against this invariant under
[STN-106](../spec/1_stone.txt). The same check applies when producing
library receipts or analyzing a Shield delivery.

### Array owners

Stone checks the method bodies of an array owner under STN-106.
Silver follows the order of the field initializers and body statements.
It can check conditional destruction, clearing, replacement through a
temporary allocation, swaps and moves with early returns. The model
stores the elements, allocation count and presence together. The public
length of the array remains a separate field.

A standalone `resize(n)` can reach the model limit when `n` is unrestricted.
A caller that requests a specific size within the bound can still be
proved. After shrinking from two elements to one, index zero remains in
range and index one fails the check.

For a component with an eight-element limit, start the constructor
body and the body of `resize(size_t n)` with `PORK_PRE(n <= 8);`.
The equivalent `PORK_PRE(n < 9);` also works. Silver checks the
constructor under that condition, including its initializers. A caller
requesting nine elements violates the precondition. The bound on
the existing storage of a receiver still applies when proving
`resize`. Only state a limit that is part of the component's contract.

A direct `a = std::move(a)` on a local array owner uses the verified
same-object transition. A guard may preserve the contents. A caller
cannot infer that from the assignment syntax alone.

An array owner pairs a pointer with an element count. A successful
`resize` that installs a fresh allocation lets callers use the new
storage. A reference into the old storage cannot be used after that
call. Swapping the two fields with another owner exchanges the occupancy
of the two objects and invalidates outstanding loans into either array.
A non-null pointer alone gives no guarantee that an index is in range.

### Reading and moving a value

Design a custom owner as a value container. Return a copy from a reader
and write through a method such as `set(int)`. A const reader may also
return a const reference into the owned value,
`const int& operator*() const { return *p; }`: the result borrows the
owner, so a use of it after a reset, a move assignment or a move of the
owner is rejected, as for `std::unique_ptr`. A pointer from `get()` could
outlive the allocation after a reset or destruction. Adopting a raw
pointer in a constructor or `reset` could give two objects ownership of
the same allocation. Stone also requires a checked consumer for a
released allocation.

A reader may test presence in a branch: `return p ? *p : fallback;`
reads the owned value, and with a const reference result hands out a
loan of either the owned value or the fallback.

A non-virtual `operator bool() const` whose only statement is
`return p != nullptr;` lets callers write `if (u)` or `u ? *u : 0`.
The test establishes presence for that field alone. Clearing the owner
invalidates the result of the test.

A single-field owner can move an empty value with
`std::exchange(o.p, nullptr)`. The destination inherits the source's
previous state. Check for presence before reading a possibly empty
destination or a moved-from object.

### Instantiating an owner template

Stone checks each concrete specialization separately. Using
`Box<int>` may instantiate just its constructor and destructor, leaving
other methods unavailable for inspection. Place an explicit instantiation
definition such as `template class Box<int>;` after the class definition
to make those bodies available. A declaration with `extern template`
does not supply the bodies. A proof for `Box<int>` says nothing about
`Box<long>`.

A scalar allocation means `new T` for one object. That object can be a
record such as `struct Point { int x, y; };`. A const reader may copy
the whole value with `const T v = *p;` when the selected copy constructor
is trivial and the record carries no loans. A user-defined copy constructor
could retain a reference to the source.

The usual owner rules still apply. Stone also excludes static data
members and default arguments in owner specializations because their
initializers and expressions can be instantiated later. Silver can translate
a proved single-field specialization over an arithmetic type or a
trivially copyable value aggregate such as `Point`. A standalone reader
can use `PORK_PRE(p != nullptr)` to specify its domain. Without that
precondition Silver also checks the empty input, even if a particular
caller always provides a value.

### Replacing a value

Suppose `p` is an owning `int*` field. The following method allocates
before it releases the old value.

```cpp
void reset(int v) {
    int* next = new int(v);
    delete p;
    p = next;
}
```

If allocation throws, the field still has its entry state. On success
the temporary owns the new integer until the final assignment. Between
deletion and assignment the field is released. Reading it or deleting it
again is invalid.

With `delete p; p = new int(v);` a throw can leave the destructor with a
dangling pointer. Clearing the field before allocating prevents that
double deletion, but a handler may then observe an empty field where the
caller had a value. The method proof requires unchanged
occupancy on every exceptional exit of an ordinary owner method. A failed
constructor has no surviving receiver. Any source object still matters.
Stone makes no promise of leak freedom on those paths.

### Transfers and callers

A null check narrows the possible states. At a join the analysis keeps
both alternatives when either can occur. It checks a transfer between
objects again with the two objects aliased. The source of a move becomes
empty. A swap gives each object the other's old state. A wrapper that
empties a field before a later call throws can expose that intermediate
state to a handler, even if a normal return would restore the value.

A method such as `int* take() { return std::exchange(p, nullptr); }`
transfers ownership. The caller can write `std::unique_ptr<int> b{a.take()};`
or `b.reset(a.take());`. The destination inherits the old state of
`a.p`. A possibly empty source gives no permission to dereference `b`.
The scalar element type and default deleter must match. A caller may
also use `delete a.take();` or initialize a local pointer and delete it in
the very next statement without any other use.

The interpreter handles simple conditionals, early returns, one temporary
owner at a time and independent field transfers in move assignment.
Loops, out-of-class method definitions and arbitrary calls in a transfer
are outside this subset. A method that passes the ownership proof
can still receive `not silver` because its translation is unavailable.
See [the owner tests](../tests/unique_owner/) for complete examples.

### What Silver translates for a single owned value

A class (or class template specialization) with one owning field of an
arithmetic type, proved under STN-106, is translated with the field as a
present flag and a value. The following forms are translated as written:

- a destructor `delete p;`, also as `if (p) delete p;` or
  `if (p != nullptr) delete p;`;
- `reset()` as `delete p; p = nullptr;`;
- a swap of the fields, `std::swap(p, o.p)`, also inside a move
  assignment, and a move assignment with or without a self guard that
  deletes and takes `std::exchange(o.p, nullptr)`; a self move keeps the
  value when the statements do;
- a factory `static T make(int v) { return T(v); }`: the returned prvalue
  is the caller's object, not a temporary;
- a const reference into the owned value, `return *p;`;
- an owner passed by value, `int consume(T t)`: the called function
  destroys the parameter after its locals;
- an owner as a field of a local aggregate, `struct H { T t; }; H h{...};`:
  the fields are destroyed in reverse order;
- a `std::optional<T>` constructed from `std::move(t)`: T's move
  constructor fills it, and its destruction runs T's destructor when it
  holds a value;
- a `std::vector<T>` when T's move constructor is only
  `p(std::exchange(o.p, nullptr))` and its destructor only deletes p:
  `push_back(std::move(t))` and `emplace_back(std::move(t))`, element
  access, `size()` and `empty()`, and its destruction runs T's destructor
  for each element. With those two functions a reallocation changes
  nothing the program sees, so it is not modelled;
- a release, `int* release() { return std::exchange(p, nullptr); }`, whose
  result is taken over at once: `delete o.release();` or
  `std::unique_ptr<int> u{o.release()};`.

Not translated: a non-const reference result (`int& operator*()`), a
released pointer kept in a local or passed on, a temporary of the owner
type that is not one of the forms above, any other member of a
`std::vector<T>` over the owner (`pop_back`, `clear`, `insert`, `resize`,
assignment), and other standard containers over it. A `delete p; p = new int(v);`
replacement is rejected already by Stone (see "Replacing a value").

## The guarantee

A Stone function meets:

- **G1 Known code.** All code that can run is analysed or covered by a
  summary, reported as an assumption.
- **G2 No dead loans.** No access through a loan after the borrowed object
  has died or the loan has been invalidated.
- **G3 No hidden alias at a call.** Two operands of the same call (the
  object, the arguments, and what lambdas and reference members reach) cannot
  be the same object if one of them is changed.
- **G4 Visible effects.** A function reads and writes only what its
  signature shows: parameters, `*this` and what they reach. No globals.

G3 applies at calls, not to local aliases inside a function. Two live
mutable references to the same container in one function are allowed: the
alias is memory safe (G2 holds), and Silver sees both names and models the
alias. Only at a call does the alias become invisible, because the callee
assumes that its parameters are distinct.

A change is counted cautiously. `std::set::insert` during iteration is
defined in C++ (nodes do not move), but without a summary that says so it
invalidates the loans.

Every rule in the specification should be justified by one of G1–G4. A rule
that cannot be is either a limitation of the analysis, to be documented as
one, or wrong.

## The model

### Places

A place is a path: a root (local variable, parameter, `*this`) plus fields.
An element of a container is an **open** path (`v[*]`): Pork does not know
which element, so two open paths into the same container may overlap. A step
`[*]` is **owned storage**: elements of a container, the alternative of a
variant, what an iterator points to. Owned storage can disappear when its
owner changes. Fields are inline and survive.

### Loans and loan values

A loan has a place and a kind: **shared** (read only) or **exclusive** (read
and write). A loan value is a value whose type carries loans: references,
pointers, iterators, `std::span`, `std::string_view`,
`vector<bool>::reference`, lambdas that capture by reference, and classes
that contain one of these. Pork decides this without name lists: clang
marks most std types as `[[gsl::Pointer]]` (borrows) or `[[gsl::Owner]]`
(owns). An owner (container, `optional`, `variant`, `string`) carries loans
only if its element type does.

A type that would be a value type if it did not carry loans is a **loan
value** in the Stone rules (STN-39): pointers to object types, std types
marked `[[gsl::Pointer]]`, and std templates that are not owners with at
least one loan value among their arguments. A container of loan values
(`vector<int*>`) is not one. The rules let loan values through as locals,
expressions and discarded results, and the model follows their loans.

### Lifetime

A loan lives until the last use of the value that carries it, or of an
alias of that value, computed with clang's liveness analysis over the CFG.
A loan that is never used dies at once.

### The check

- **A change of X** (assignment, non-const call, `T&` argument,
  `std::move`): a live loan of something in owned storage under X is an
  error (G2). A loan of X itself, or of a field of X, survives: a reference
  to an object is still valid after the object gets a new value.
- **X dies** (end of scope): a live loan of X or of something in X is an
  error. A variable that borrows a temporary and is used after the statement
  is an error.
- **A call**: two operands that may reach the same object, where one is
  changed, are an error (G3). Two iterators or views may overlap (an iterator
  pair). Two iterators that are compared must point into the same object,
  otherwise the comparison is undefined.
- **Return and storage**: a loan of a local variable, value parameter or
  temporary may not be returned or stored anywhere but in a local variable.
- **Outer objects**: the targets of the parameters and `*this` are distinct
  (the caller has checked G3). The target of a reference member is an
  unknown outer object that may be the same as any other outer object of a
  type that reaches it. A call that reaches a polymorphic object (a port) may
  change everything outside the function. [What Stone sees](what_stone_sees.md) shows
  this with a small program.
- **A writer with a span field** (STN-239). A writer can take its output
  span in the constructor and copy from an array passed by reference.
  For `Writer w(out); w.put(src);` the caller checks that the span cannot
  point into `src`. A wrapper taking `Writer&` and the array by reference
  passes the same obligation to its caller. After `w.reset(other)` may
  store another loan, the original separation no longer suffices. This
  rule covers a single writable span and arithmetic or enum fields.
  The source object must hold no loans or shared owners. Two different
  owners can share the same source array, even through nested fields.
  The caller also checks where the actual buffers live. A local copy of
  a shared pointer still points into shared storage, as does a pointer
  obtained from `weak_ptr::lock()`. These cases remain excluded.
  A moved vector or unique owner can bring the original allocation into
  a local variable. The rule therefore accepts a local array of characters
  as separate storage but makes no such inference for a local vector.
  A class passed by value must be trivially copyable for the function to
  assume separation at entry.
- **Unknown**: an expression that carries loans and that the model does not
  understand (pointer arithmetic) is a no.

The model is an allowlist of its own, not only together with the rules.
Every element of the CFG is either a kind the model handles (declaration,
assignment, `++`/`--`, call, construction, `return`, initializer, end of
scope) or a kind that explicitly has no loan effect (literals, reads,
arithmetic, comparisons, casts that do not change a pointer, `sizeof`,
lambda expressions). Everything else (asm, `new`/`delete`,
`reinterpret_cast`, `const_cast`, GNU extensions) gives
`cannot follow the loans of <node>`. A reference without a binding on some
path, and a static local that stores a local loan, are also a no. An unknown
way of writing to memory must never pass silently.

That is the whole check. The rest is summaries.

## Summaries

### Own code

A function of your own is summarised from its body by the same check that
judges it. The summary has two sets:

- **changes**: places relative to `*this` (place 0) and the parameters
  (place i+1), for example `0: players` or `1: [*].wind`, where a leading
  `[*]` is what a pointer, iterator or lambda points to; plus absolute places (the target
  of a reference member or pointer field, something unknown outside). For
  each changed place, the summary also keeps what holds for *all* changes
  there: the elements keep their values (STN-91), or they do not move at all
  (STN-95). A single other change of the place (`clear`, `erase`, another
  branch) makes it an ordinary change.
- **the return borrows**: places of the same kind, exclusive or shared.

At the call, the places are translated to the caller's operands. So
`reset_team(t)`, which changes only `t.wind`, does not invalidate references
into `t.players`. All changes in the body go through the same code that the
check uses, so a summary cannot miss an effect that the model sees.

`--dump-loan-summary=f` prints the summary of `f` (its name or qualified
name), and of the lambdas written in it, to stderr: each change with what
it keeps, absolute changes (a lambda's change to what it captures by
reference), loans returned and stored, and what is assumed full or may be
empty. It shows the summary callers use, after recursion has settled, and
changes no verdict:

    loan summary of 'lambda in with_lambda' at dump.cpp:13
      captures: v (by reference)
      verdict: accepted
      summary: known
      absolute write: v (captured by reference) (keeps pointees, addresses, positions)

A loan returned or stored from what `*this` or a parameter holds is kept as
such (STN-93): at the caller it becomes the loans that the operand holds. A
local container holds one set of loans for all its elements, and insertion
adds what the arguments can give an element.

A function gets no summary of its own, and calls of it get the cautious
default, when it is in std or a system header, is virtual or a template,
has no body in the unit, is recursive, is rejected by the model, stores a
loan, calls a port, changes or returns through a pointer field, or reaches
a captured variable. Calls between translation units use the cautious
default, with one exception for `std::unique_ptr<T>&` arguments that are
kept, checked against the callee's own summary.

### The standard library, as data

The effects of std functions are data in
[`summaries/std.txt`](../summaries/std.txt), one rule per line with the
paragraph of the standard in a comment. The file is built into the binary,
and `--summaries <file>` adds or replaces rules. The format is described in
`core/LoanSummaries.hpp`. A call is matched by category (`owner`, `pointer`
or `free`, from the gsl marking), qualified template name, name, which
parameters are iterators, and whether the method is const. The most specific
rule wins.

Most rules follow from a category:

| Category | Effect |
|---|---|
| methods of a std `gsl::Pointer` | `==`, `!=`, `<` read; `*`, `->`, `[]` borrow; `++`, `--`, `=` change only the iterator |
| methods of a std `gsl::Owner` | `begin`, `end`, `find`, `at`, `front`, `[]` borrow owned storage without a change; `size`, `empty`, `count` read |
| free std functions | comparisons read; `get_if`, `get` borrow; `move`, `forward`, `as_const` are the argument |
| search algorithms (`find_if`, `lower_bound`, also `std::ranges`) | the result borrows the first range |

And a few effects and modifiers say more:

| | Meaning | Used for |
|---|---|---|
| effect `insert` | writes the object (G3), but existing elements and iterators stay valid | `map`, `set`, `multi*`: `insert`, `emplace`, `try_emplace`, `operator[]`; `list`: `push_*`, `emplace_*`, `insert` |
| `insert invalidatesIterators` | elements do not move, so references and pointers stay valid, but iterators die | the ends of a `deque`, `unordered_*` insertion (rehash) |
| `position` | the first argument may point into the object (G3 exempts the pair) | `insert(p, ...)`, `emplace(p, ...)`, `emplace_hint`, `erase(p)` |
| `range` | all iterator arguments may point into the object | `erase(first, last)` |
| `consumes` | the iterator in the first argument dies; allowed only when the result is assigned straight back to the same variable | `it = c.erase(it)` |
| form `(iterator)`, `(iterator,iterator)`, `(iterator,...)` | chooses an overload by its parameters | `erase(it)` against `erase(key)` |

Without a rule a call gets the **cautious default**: every non-const object
and `T&` argument is changed, exclusive loans may be written through, and
the result borrows owned storage in every operand. That is sound but
imprecise. Precision comes from better summaries, not from code in the
checker. `vector` and `string` insertion (reallocation) and insertion in the
middle of a `deque` deliberately have no rule.

A line of `std.txt` describes only the library's own effect on the container
and `*this`. What happens to an argument that reaches user code (a
conversion, a constructor, a predicate) is decided by the analysis of that
code, as for `operator<` in STN-67.

### Testing the summaries against execution

The std summaries cannot be proved, since libstdc++ is never analysed, so
they are part of what Pork trusts. They are data that can be reviewed and
tested. `tests/check_summaries.py` (ctest `summaries_runtime`, label
`runtime`) generates programs of the form "borrow an element, do an
operation, use the loan" for ten containers and their common operations,
judges each with Pork, and runs it with `-D_GLIBCXX_DEBUG`,
`-D_GLIBCXX_SANITIZE_VECTOR`, ASan and UBSan. Growing operations run many
times, so that reallocation and rehashing happen.

| Pork | Run | Means |
|---|---|---|
| ok | alarm | **unsound**: a line in `std.txt` or the checker is wrong; the test fails |
| rejects | alarm | confirmed |
| rejects | clean | cautious (precision, not an error) |
| ok | clean | agreement |

A self-test with a deliberately wrong rule
(`tests/data/override.summaries`) must make the script find unsound cases.
A clean run is no proof: `std::string` has no checked iterators in debug
mode, so a wrong rule for strings would only show when reallocation happens.

## What the rules check and the model does not

The model covers loans and aliasing. The rules keep:

- the allowlist of AST nodes: unknown nodes are not-stone;
- the type rules (value types, object types, ports);
- side effects only at statement level (STN-20, STN-21): a question of order
  inside an expression, not of loans;
- initialization (STN-16, STN-17) and constructors;
- two reference members of one class that may point to the same object
  (STN-53);
- that a loan cannot be stored in a container or a field through a call
  (`v.push_back(&x)`), which the type rules forbid;
- transitivity and trust, and contracts.

Two former loan rules remain as rules: STN-38 (the `vector<bool>` proxy is
the element, not a loan) and STN-57 (`std::move`: Silver translates a move
as a copy). `tests/check_loans.py build/pork corpus --list` shows where the
rules and the model disagree.

## Trust without erosion

Pork needs trust: libstdc++ is never analysed, and real code has boundaries
(I/O, its own memory management) that never become Stone. But every form of
trust is also a way to erode what the levels mean. Two holes found earlier
show how. Trusting `std::vector::emplace_back` in practice meant trusting
the user's constructor that it runs, and `std::map` and `std::find` hid the
user's `operator<` and `operator==` (now STN-67). `std::unique_ptr` has
shallow const: writing through a `const unique_ptr&` was possible, while
Stone relied on C++ to stop writes through const (now STN-70). Neither
showed in the report. A verdict that looks the same but means less is
erosion. These principles apply to Stone and Silver:

**P1 A verdict never changes meaning, only conditions.** `stone` means G1–G4.
`stone: assuming X` means G1–G4 *given X*. Trust may never change or turn
off a rule, only add a named assumption. An assumption that affects the
verdict but does not show on its line is a bug in Pork.

**P2 Trust is narrow and has an exact meaning.** Every kind of trust says
what is assumed and what is still checked (table below). What trust does not
explicitly cover is checked, even when it lies "behind" the trusted code:
user code that a trusted function runs is a call (STN-67), and properties of
trusted types that break Stone's assumptions are checked where they are
used (STN-70).

**P3 A checked obligation before plain trust.** Where Pork can check what it
trusts, it should, so that what really is trust stays as small as possible:
the std summaries are tested against execution, the summaries of your own
code are derived from the body, and interface contracts are proved against
their implementations.

**P4 The kinds can be told apart.**

| Kind | What is trusted | Examples |
|---|---|---|
| **library** | code Pork never sees (std, libc) | `std::hypot`, `type std::vector`, `std.txt`, `contracts/std.c` |
| **own** | own code excluded from the analysis | `pork::trusted` |
| **boundary** | code on the other side of a deliberate boundary | `dispatch I::f` |
| **model** | a limit of Silver's model | `std::vector size <= 16` |

A run should be able to say which kinds it allows, so that "Stone in CI"
means something definite for a project and a line cannot turn green through
a silent change in the trust file. Pork does not yet report or restrict the
kinds separately.

**P5 Trust is visible as a whole.** It should be possible to see between two
runs whether trust grows.

### The kinds of trust that exist

| Mechanism | Kind | Assumed | Still checked | Shown as |
|---|---|---|---|---|
| trust file: function (`std::hypot`, `X::*`) | library | the function is Stone, and in Silver its C contract holds | only functions without a definition; user code it runs (STN-67); arguments, aliases and loans at the call | `assuming std::hypot` |
| trust file: `type X` | library | an instance with value types as arguments is a value type | the type arguments; shallow const (STN-70); ownership from a raw pointer (STN-69) | `assuming type std::vector` |
| std summaries (`summaries/std.txt`) | library | the loan effects of std functions | that a line exists (a missing line gives the cautious default); the lines are tested against execution | part of the assumption about the function |
| C contracts (`contracts/std.c`) | library | the trusted function's behaviour in Silver | that the contract exists (SLV-21); the preconditions at the call | part of the assumption about the function |
| `pork::trusted` | own | the marked function | the calls of it | `trusted` / `assuming f` |
| `dispatch I::f` | boundary | implementations outside the analysed sources | known implementations must be Stone; aliases and loans at the call (STN-54, STN-55) | `assuming dispatch I::f` |
| `--vector-bound` | model | vectors have at most N elements | everything else in the proof | `assuming std::vector size <= N` |

### Before a new kind of trust is built

A new mechanism answers these in the specification before it is built:

1. **Which kind** (P4), and what is the assumption called on the line?
2. **What exactly is assumed?** One sentence, without "everything to do
   with X".
3. **What is still checked**, at the caller and, where possible, in the
   trusted code (P3)?
4. **Which of G1–G4** becomes conditional on the assumption, and how?
5. **What could misuse turn green**, and does it show in the report?
6. **Corpus cases** for both what is let through and what is still
   rejected.

## General rules instead of fixes

Holes in Stone are rarely in one rule. They sit where a new construct (a
base class, `consteval`, a forwarding argument, a nested list) meets a check
written before the construct existed. A specific fix covers one such
crossing. These principles are meant to cover the whole row, and a fix is
phrased per principle, not per finding: a fix that closes only the exact case
a review wrote is specific, not general.

**P-a. "May" and "must" are different questions.** A question about places
has a direction. *May be the same* (alias, invalidation): lost precision
gives *yes*. *Must be the same* (ranges, compared iterators, positions,
STN-77): lost precision gives *no*. Every abstraction that merges objects is
listed (index to `[*]`, base to the whole object, inner list to `in[*]`), and
each one turns a must-question into unknown. `m[0]` and `m[1]` are therefore
not the same object, and `std::array<std::array<int, 4>, 2>` works without
new code. Not yet done: the answer types `Yes/No/Unknown`, so that a
may-question cannot be used as a must-question by mistake. Today that is
kept by names and review. A repeated base with fields is rejected (STN-2)
rather than merged into an unknown.

**P-b. G1 is derived from the CFG, not per construct.** Clang's CFG lists
every constructor, destructor and temporary destruction that actually runs.
Every call and every destructor in it is accounted for: analysed, or covered
by an assumption (STN-82). An exception (`consteval`, trivial functions) may
only remove elements that the CFG does not contain, never hide one that it
does. The same rule covers implicit code nobody has thought of yet: default
member initializers, defaulted comparisons, temporaries in range-for.
Default arguments and default initializers are leaves of the CFG, so the
check follows their expressions itself.

**P-c. One walk over subobjects.** One function returns bases and fields in
initialization order and is used for everything about initialization, value
types, destructors and user code. A loop over `fields()` elsewhere is a
warning sign that grep can find, and the next extension (virtual bases,
anonymous structs) is a change in one place.

**P-d. A summary speaks only about its own code.** A line in `std.txt`
describes the library's effect on the container and `*this` (see above). A
forwarding argument to a std constructor counts as read only when the user
code it reaches cannot write. Not yet done: a mechanical check in
`check_summaries.py` against `reads` or `access` on a function with a
forwarded `U&&` argument, so that a new line cannot make the same mistake.

**P-e. The crossings are the test matrix.** The corpus is ordered by rule,
but holes lie in the crossings between rules. Three oracles look for them
without anyone reading the code: the Stone cases in the corpus with a `main`
run under ASan, MSan and `_GLIBCXX_DEBUG`, and those that start threads also
under TSan (`tests/check_runtime.py`, ctest `corpus_runtime`, runs under
`#ifdef PORK_RUN`); the compiler evaluates the
same runs as `constexpr`, which must reject undefined behaviour in the core
language, also what ASan does not see (`tests/check_constexpr.py`); and
Clang Static Analyzer warnings whose path goes only through accepted
functions are candidate holes (`tests/check_analyzer.py`, ctest
`corpus_analyzer`). Overflow and out-of-range indexes are Silver's and do
not count. Not yet done: a matrix that crosses every new construct with
every check (initialization, alias, same object, side effect in an
expression, destructor, loan), and a test that equivalent spellings
(`v.begin()` and `std::begin(v)`, a subexpression moved to a local, `if` and
`?:`) give the same verdict.

## Compared with clang's LifetimeSafety

Clang 23 has a loan analysis in the style of Polonius
(`clang/Analysis/Analyses/LifetimeSafety/`), used by `-Wlifetime-safety`.
Tried on unsafe variants of six loan idioms
(`-Wlifetime-safety-strict -Xclang -flifetime-safety-inference`):

| Unsafe case | clang | Pork |
|---|---|---|
| `get_if` pointer used after `v = 2.0` | misses | rejects (G3) |
| `const T*` from an own function, temporary argument | finds (with inference) | rejects |
| `map::at` reference after `clear()` | finds | rejects |
| `find` iterator after `clear()` | finds | rejects |
| element reference after `push_back` | finds | rejects |
| `set::insert` during iteration | silent (not undefined) | rejects (G3) |
| element reference, then `grow(v)` (own function that calls `push_back`) | misses | rejects |
| element reference, then `b.add(2)` (method that calls `push_back`) | misses | rejects |
| element reference, then `push_back` through a local alias | finds | rejects |

Clang assumes that unknown calls invalidate nothing, so its analysis alone
cannot decide Stone. Its vocabulary (loans, origins, gsl Owner and Pointer,
`[[clang::lifetimebound]]`, `[[clang::lifetime_capture_by]]`) matches the
model's, and the cases are in `corpus/51_loan_model.cpp`.
