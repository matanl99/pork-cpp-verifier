# Release notes

The rule ids (STN-n, BRZ-n, SLV-n) refer to the specification in
[`spec/`](spec/).

## 0.23.0

Changes since 0.22.0.

### Changes that may change a verdict or stop a run

This release closes no hole found in 0.22.0 and tightens no check that
0.22.0 made. Its verdict changes are gains: scalar unions, vector types,
x86 intrinsics and vector loads and stores, array owners with a literal
length, and some accessor and predicate forms in contracts are
accepted now, so a function that 0.22.0 rejected may get a level. Stack
and heap bounds are new and appear only with their options. Whether a
function allocates is new too: it is reported with `--allocation`,
recorded in receipts, and checked for functions marked `PORK_NO_ALLOC`.

- **Silver: a precondition self-test that stops at a loop limit says so**
  (SLV-20). A `PORK_PRE` whose check runs a loop, such as `std::all_of`
  over more elements than the unwinding limit, was reported as
  `preconditions can never hold (contradiction)` when the search stopped
  at the limit before an input reached the witness. It is now `not
  silver (model limit): loop proof reached the unrolling limit`, for both
  models; a real contradiction is still `not silver (contradiction)`.
- **Silver: a postcondition's lambda that captures a parameter** (SLV-18).
  In `PORK_POST(const R& r, std::all_of(r.begin(), r.end(), [n](int x) {
  return x < n; }))`, the capture is the parameter's value on entry, as
  the parameter is everywhere else in a postcondition, also when the body
  changes `n`. Such a function, and a caller of a function whose
  postcondition calls `std::all_of` with a lambda, got C that did not
  compile; they are now proved or refuted.

### Resource bounds

- **The stack one call uses** (SLV-250 to SLV-253). With
  `--stack-usage=<dir>`, Pork reads the `.su` files of a clang
  `-fstack-usage` build of the same sources and puts a line under each
  Silver, Gold or Diamond verdict: `stack <= B bytes (frames from <dir>)`
  (the function's frame plus the largest of the red zone, an inserted
  call and each call: return address plus the callee's bound), or `stack
  unknown (<reason>)` for an indirect call, a dynamic frame, a callee
  without a frame size, or recursion without a proved depth. Recursion
  counts at the depth its proof unrolled. A function the build inlined
  everywhere counts 0, as an assumption the verdict names; in the short
  form the missing standard library frames are one assumption, while the
  project's own functions are named. Library functions without a body
  need a `stack <name> <bytes>` line, and the routines the compiler
  inserts an `inserted <bytes>` line, from `--stack-summary=<file>`. A
  name may be mangled, or as Pork prints it in a reason
  (`std::__throw_logic_error`, `operator new`, which then covers every
  overload). A summary line that no called function uses gets a warning
  on stderr. GCC's `.su` form is refused. A call that the build inlined
  still counts on top of its caller's frame (a `.su` file cannot show
  which calls were inlined), so a bound may be larger than needed, never
  smaller. `--verdicts-out` gets `stack_bound` and `stack_unknown`.
- **Threads** (SLV-256, SLV-257). Each place that starts a thread (a
  std::thread or std::jthread from a function or a lambda, `emplace_back`
  on a vector of std::jthread, `std::async(std::launch::async, ...)` with
  that policy written out) gets `thread at <file>:<line>: stack <= B
  bytes` for the thread's own stack, under every Silver function that
  reaches it; the summary lines `thread`, `async` and `async-caller` give
  the library's part. Any other std::async, and a wait on another future,
  has no bound.
- **A stack limit** (SLV-256). `--stack-limit=<bytes>` (also K or M)
  makes a Silver, Gold or Diamond verdict whose bound is over the limit
  or unknown, or one of whose threads needs more than `--thread-stack`
  (8M by default, named as an assumption), into `not silver (stack
  limit)`, naming every failure. Without `--stack-limit` the stack lines
  are information only. The receipt records neither the bounds nor their
  assumptions.
- **A throw counts the unwinder** (SLV-251). A function that reaches a
  throw expression, or calls a function the summary marks `throws <name>`
  (built in: every `operator new` and `operator new[]`, `__cxa_throw`,
  `__cxa_rethrow`, `std::rethrow_exception` and libstdc++'s
  `std::__throw_*` helpers), adds the unwinder's use from the summary
  line `unwind <bytes>`, named in the verdict as `the unwinder uses <=
  <bytes>`. Pork does not compute that number; without the line the
  bound is unknown (`no bound for the unwinder (a throw at
  <file>:<line>)`).
- **`tools/stack_summary.py` computes a stack summary from shared
  libraries** (SLV-251). It reads x86-64 ELF libraries (by default the
  compiler's libstdc++, libc, libgcc_s and libm) and writes the `stack`,
  `inserted` and `throws` lines it can bound from the machine code: it
  follows `%rsp` along each path, calls through the PLT and GOT, IFUNCs
  by every implementation their resolver can return, computed jumps
  through a table when the index's values are known on every path,
  function pointers passed in registers, and C++ landing pads. Anything
  else (an indirect call or jump it cannot follow, recursion, a stack
  that grows in a loop, an unwind table it cannot read fully) gets no
  line and a reason on stderr. Some lines rest on named assumptions,
  which Pork repeats in the verdict:
  - `-nonfatal`: glibc's fatal-error exits (`abort`, `__libc_fatal`,
    `__stack_chk_fail`, the loader's `_dl_fatal_printf`, libstdc++'s
    `std::terminate` and `__cxa_call_terminate`, and routines that only
    lead into them) are not taken, and `operator new` calls no new
    handler. A routine that may throw is never a fatal-error exit.
    Pork uses a line that rests on the second part only when no unit
    of the program names `std::set_new_handler`.
  - `-depth`: a call cycle the machine code cannot bound (in malloc, or
    the emergency pool of `__cxa_allocate_exception`) is at most as deep
    as the `--depth <routine> <n>` the user gives.
  - `-rtldmalloc`, `-rtldmutex`: a call through the loader's allocator
    hooks (`__rtld_malloc`, `__rtld_calloc`, `__rtld_realloc`,
    `__rtld_free`) or mutex hooks goes to one of the values the loader
    itself stores there.

  The numbers belong to the libraries that were read: compute the file
  again for the machine and toolchain you ship with. Pork has no built-in
  frame sizes.
- **A heap line under Silver verdicts** (SLV-258 to SLV-261, first part).
  With `--heap --silver`, each verdict of Silver or above gets `heap <= 0
  bytes (requested)` when the function allocates nothing, and otherwise
  `heap unknown (...)`, naming the first allocation. Functions whose
  allocations are `new`, `new[]` and `std::make_unique` get a bound from
  separate heap queries (SLV-259, SLV-260): `heap <= 24 bytes
  (requested)`, assuming libstdc++ allocation sizes. A std::vector of
  scalars is counted for `push_back`, `emplace_back` and `reserve`, by
  libstdc++'s growth rule (summaries/heap.txt), and so is a std::string
  the function builds, from libstdc++'s 15-character small string
  (construction from a literal, `push_back`, `reserve`, `append` and
  `+=`). Growing an input string gives `the capacity of input string 's'
  is not known`. Only the delete of a local owner counts as a release so
  far. `--verdicts-out` gets `heap_bound` and `heap_unknown`.
- **Does a function allocate?** (STN-270 to STN-272). With
  `--allocation`, every verdict of Stone or above gets `allocates:
  nothing` or names the first allocation, followed into callees
  (`allocates: std::vector::push_back at a.cpp:13 (in fill)`), and
  `--verdicts-out` gets `allocates`. `new`, `throw`, coroutine calls,
  trusted functions, calls with unknown targets, and library functions
  not listed in `summaries/std-alloc.txt` may allocate. Destructors,
  copies, lambda bodies, implicit special members and calls through a
  function pointer with known targets are followed; Pork's own contract
  macros and unevaluated operands (`sizeof`, `decltype`, ...) call
  nothing. Library operations on elements (`std::optional`'s
  constructors, `std::min`, `find`, `sort`) allocate only when the
  element operations or the comparator they are given do. The list says
  that std::vector's and std::unique_ptr's moves, std::allocator's
  constructors and `delete` of a local owner allocate nothing.
  `PORK_NO_ALLOC` on a function makes allocating, or not being Stone, an
  error with exit status 1; on a trusted function it is believed and
  named as an assumption. Receipts record `allocates nothing`. How much a
  function allocates is not reported here; that is the heap line.

### SIMD

- **Vector types and value intrinsics** (STN-269, SLV-255). GCC and clang
  vector types (`vector_size`, `ext_vector_type`) of 16, 32 or 64 bytes
  with a power of two of integer, float or double lanes, and the x86 types
  the intrinsic headers define that way, are value types. Their
  element-wise operators, scalar broadcasts, compares, the conditional
  operator on a mask, `v[k]`, constant shuffles, conversions and casts
  between vectors of one size are Stone, and so is a call of an intrinsic
  on the list `summaries/intrinsics.txt` that only computes on values.
  Silver writes vectors lane by lane: integer lanes wrap as clang defines
  them; a lane division by zero, a shift count out of range, a float lane
  that does not fit an integer and a lane index out of range are
  findings. An intrinsic is translated from its header body; a builtin it
  calls goes through a model in `summaries/x86_builtins.txt` (packs,
  saturating arithmetic, min and max, pmaddwd, psadbw, pshufb, palignr,
  pmovmskb, permutes, extracts and others), each checked against a
  build, and named in the verdict as an assumption.
- **Vector loads and stores at a position in a buffer** (STN-273,
  SLV-262). The unaligned loads and stores of
  `summaries/intrinsic-memory.txt` (the aligned forms name the unaligned
  one) take a position in a std::span, std::array, std::vector, an array
  or a field named directly (`b.data() + k`, `&b[k]`, `b + k`, `b`, also
  a field of `*this`), under one cast to the intrinsic's pointer type.
  Stone reads or writes the elements as `b[k]` does, and a store is a
  statement of its own. Silver checks `vector load out of range` and
  `vector store out of range`.
- **Diamond: a block step may read its part with one vector load**
  (DIA-8). Loops compared by rounds may read the part through one listed
  load of the whole part (`part.data()` or `&part[0]`, `C * sizeof(T)`
  bytes).

### Stone and Silver

- **Scalar unions** (STN-268, SLV-254). A union of C++ or C whose
  members are scalars, trivial structs of scalars or owned arrays of
  them, without bases, member functions or user-provided special members,
  is a value type: a local, a parameter, a result, an element, a field or
  an anonymous member. Silver tracks the active member: initialisation
  and a store to a whole member make it active, and a read of another
  member is a finding (`read of union member 'm' while 'n' is active`);
  in C it tracks the bytes written. `PORK_ACTIVE(u.m)` names the active
  member in a contract. To the flow, a union and every part of each of
  its members are one place. A union with a pointer, reference,
  bit-field, volatile, atomic, library or non-trivial member stays
  rejected, with the member named.
- **Stone: free functions that read around bad fields** (STN-267,
  STN-12). A non-member function may take a `const C&` to a class that
  only bad fields (a union, a `mutable` field) keep from being an object
  type, when it touches none of them, uses the object only for member
  accesses or passes it on to another such function (also as an operand
  of an infix non-member operator), and writes nothing through it: `int
  length(const Packet& p) { return p.len; }` is Stone, and Silver proves
  it. As for methods (STN-179), no assumption is reported. A copy,
  capture or other use of the whole object, and a class with a thread or
  lock type, stay rejected, with the reason followed by `STN-267: ...`. A
  member function of another class keeps its reason.
- **Stone: methods that read around a user-provided copy or move member**
  (STN-179). A user-provided copy or move constructor or assignment, of
  the class or of a base, now counts as a bad field: a read-only method
  that meets STN-179's conditions is Stone, as
  `int type() const { return m_type; }` in a class whose base copies a
  union member by hand. The method may not copy, move or assign the
  object. A method that writes (STN-180) still needs a real bad field.
- **Contracts about the contents of an array or container** (SLV-48,
  STN-21, STN-156). `std::all_of`, `std::any_of` and `std::none_of` in
  `PORK_PRE` and `PORK_POST` over a std::array, a std::vector or a
  std::span, with `begin()`/`end()` or the ranges form, state a property
  of every element; docs/provable_code.md shows the form. Stone follows
  read-only accessors in contracts as in an assert, also `begin()` on a
  postcondition's result and on a non-const reference parameter, and a
  `std::ranges` predicate over a `std::span<const T>` is a read. Silver
  translates the iterator form over a whole std::span.
- **Array owners with a literal length** (STN-106). A class that
  allocates `new T[4]{}` and stores `n_(4)` is an array owner; `new
  int[4]{}` with `n_(3)` still breaks the invariant.
- **Stone: a position that initializes a local is stored, not written**
  (STN-21). `std::reverse_iterator<int*> x{std::rend(a) - std::size(a)}`
  is accepted.
- **Silver: the result of `s += x` and `s.append(x)` is the string**
  (SLV-35). `(s += "ab").size()` and `(s += 'c')[0]` read the appended
  string; the generated C did not compile.
- **Silver: random reachability runs sample adjacent signed integers**
  (SLV-88), so a pair of small signed inputs such as `-1, 0` is found
  sooner.

### Diamond

- **Library calls that Silver models inline need no body** (DIA-2). A
  replacement that reads a local std::array, or builds a std::string from
  a literal, reaches the equivalence query instead of `missing executable
  body for ...std::array...operator[]`; a library call translated as a
  contract still needs a body.

### Changes to the output

- **An untrusted `operator new` or `delete` names the owner types first**
  (STN-24): `... which is not trusted: use std::make_unique, std::vector
  or another owner type, or name 'operator new' and 'operator delete' (or
  their [] forms) in a trust file (STN-24)`, with the help entry
  HLP-OWN-1. A function that calls both gets the reason of the new.
- **A `new[]` field that is no array owner says why** (STN-106): the
  class is not in the form, it has no private std::size_t length field,
  or the first failure of the array proof, and the reason names
  std::unique_ptr<T[]> and std::vector<T>.

### Documentation

- **README** opens with what Pork verifies.
- **docs/reference.md** explains the stack bound, the summary file and
  its assumptions, and why a `.su` file cannot show inlining.

## 0.22.0

Changes since 0.21.0.

### Changes that may change a verdict or stop a run

This release closes eleven holes. Stone now follows a position made from
an accessor to its use, sees writes through a view passed by value or a
temporary std view inside an expression, follows the loans inside one
argument to any depth (also through arrays, std value wrappers, std
containers and fields passed to helpers), checks an element's operator<
however deeply it is nested, rejects a range bound with more positions
than it follows, and no longer gives up three other checks past a fixed
depth. Silver no longer proves long double values in the x87 format or
builds whose layout or rounding the model does not follow, no longer
misses that two reference fields of one input may share an object, and a
random reachability run stops at a broken model limit. A function that
relied on one of these may lose its level.

Local ownership is now part of Stone, and Stone proves array cursor
loops by intervals. The experimental options `--local-owners` and
`--position-intervals` are gone: pork rejects them as unknown options,
so drop them from scripts.

- **Stone: a position made from an accessor is followed to its use**
  (STN-21). `v[1] + (std::fill_n(std::next(v.begin()), 1, 7) - v.begin())`
  was accepted: v.begin() counted as a read because std::next only
  reads, but fill_n wrote v[1] through the result while the expression
  read v[1]. A position made from an accessor's result (std::next,
  std::prev, std::find, `it + n`, `it - n`) is now followed to its own
  use. `std::fill(std::next(v.begin()), std::prev(v.end()), 7)` as a
  statement stays accepted.

- **Stone: a view passed by value to a function that writes through it**
  (STN-109). `v[1] + put(v)` with `int put(std::span<int> s) { s[1] = 9;
  ... }` was accepted: a function with a by-value span parameter was taken
  to have no effect. A function of the program whose body may write
  through a by-value span, iterator, or class with a reference, pointer or
  span field now has an effect, as with a `T&` parameter. So
  `v[1] + put(v)` is rejected, and `return put(v) + 1` and `if (!put(v))`
  stay accepted. A function that only reads through the view, and
  `std::span<const T>`, have no effect.

- **Stone: a write through a temporary std view is a side effect**
  (STN-109). `v[1] + (std::ranges::fill(std::ranges::subrange(v.begin(),
  v.end()), 7) - v.begin())` and the same with `std::span<int>(v)` were
  accepted: a temporary of a std class was taken to change only itself.
  A std view borrows what it was made from, so a std call that writes it
  writes there. It is now a side effect inside an expression. Reading
  calls (`std::ranges::count(std::span<int>(v), 7)`) and the write as a
  statement stay accepted.

- **Stone: loans inside one argument** (STN-62). An argument holds a loan
  of a container and a loan into its elements, as in
  `f(L5{L4{L3{L2{L1{P{&w, &w[0]}}}}}})`. When the pointer field lay more
  than four value fields or bases deep, this was not seen, so a call that
  appends to `w` and then writes the element was accepted. The whole
  class is now followed, and the call is rejected as at one level. The
  same is true when the pointers lie in an array field (`P a[1]`, also
  `P a[1][1]`) or in a `std::array<P, N>`, whether as the argument or as
  a field. Stone also includes the values in std::optional, std::pair,
  std::tuple, std::variant and std::expected, including when the loans
  were stored after construction. A std container given by value is
  checked through its elements too (`std::vector<P>`, `std::list<P>`,
  `std::vector<std::pair<int, P>>`), and other std classes, such as a
  `std::reference_wrapper` field, through what they hold; only the insert
  iterators, which keep their container in step, stay exempt. Copying
  such a container is no such call. A function that passes a value field
  of its parameter, or the whole parameter, to a helper that writes
  through the pointers now has the helper's effect as well: `forward(box)`,
  where `forward` gives `box.edit` to a function that appends to
  `*edit.target` and writes `*edit.item`, was accepted with both pointers
  into one vector, and is now rejected as the direct call is.

- **Stone: an element's operator< is checked however deeply it is
  nested** (STN-177). The search for the class whose own operator< sorts
  or keys stopped after four levels of std::pair, std::tuple,
  std::optional and std::variant (counting the range's value_type). So
  `std::sort` over
  `std::vector<std::pair<int, std::optional<std::tuple<std::optional<S>>>>>`
  was stone, even when `S::operator<` is `a <= b`. The whole type is now
  followed, so that call is rejected like `std::vector<S>`.

- **Stone: a bound with more than 64 positions is rejected** (STN-191).
  The range check kept the first 64 positions of a bound and dropped the
  rest without a trace. So a reversed range among the dropped ones was
  accepted: `std::find(c == 0 ? &a[0] : ... : c == 63 ? &a[63] : &a[70],
  &a[65], 1)` was stone, although `[70, 65)` is reversed. The range is
  now rejected, as past the node budget: "a range whose bounds have more
  positions than Stone follows".

- **Stone: checks that gave up past a depth** (STN-112, STN-177,
  STN-205). A few searches stopped after a fixed number of levels and
  then accepted:
  - a `dynamic_cast` nested more than 256 levels deep in a constructor
    escaped the [class.cdtor]/6 check;
  - a comparator whose `operator()` or `operator<` was more than eight
    bases up was not checked for a strict weak order;
  - two tasks could get overlapping parts of an array named through more
    than 64 local references.

  These searches, and several others with the same kind of limit (the
  special members of what a task gets, the views, joining threads and
  handler liveness of the flow, arrays of observing pointers in structs),
  now go to any depth.

- **Silver: x87 long double values are unsupported** (SLV-2). The target
  rounds long double to the x87 80-bit format. The C provers used a
  different format and could miss errors when rounding changed a branch.
  `long double half(long double x) { return x / 2; }` was silver; Silver
  now reports `not silver (not supported yet): Silver does not handle
  long double values in the target's x87 80-bit format yet`, also for
  `std::complex<long double>` and for the callers that need such a body.

- **Silver: builds that do not fit the model** (SLV-2). A unit compiled
  with `-fpack-struct` or `-fshort-enums` changes the layout the model
  assumes, and was proved as if it did not. Every function of such a unit,
  and the callers that depend on it, now get `not silver (model limit):
  target ABI does not fit the model with -fshort-enums`. Dynamic rounding
  (`-frounding-math`), fast-math modes that change the arithmetic and
  contraction on a target that can fuse operations limit the proofs that
  use floating-point values (`floating-point arithmetic does not fit the
  model with dynamic rounding (-frounding-math)`); a function with only
  integers is still proved. Receipts record explicit packing, short enums
  and dynamic rounding in their target fingerprint (STN-228).

- **Silver: reference fields that may share an object** (SLV-36).
  `int two_fields(const Double& d) { d.first.value = 2; d.second.value =
  0; return 10 / d.first.value; }`, where `Double` holds two `Part&`, was
  silver, although a caller may bind both references to one Part and the
  division is then by zero. The same held for a reference field that may
  refer into its own object. Silver now declines such an input when the
  function writes through it: `Silver does not handle the reference field
  'first' of 'd' when it may share storage with 'second' yet`. An input
  whose reference is only read is still proved. The reference fields of
  the elements of an array, span or vector input may now refer to one
  object or to separate ones, and each target stays alive for the whole
  proof, so these functions no longer get false `dereference failure: dead
  object` errors.

- **Silver: a broken model limit ends a random reachability run**
  (SLV-88). The provers check a limit of the model and then assume it, so
  a statement after a broken limit is not reachable within the model. The
  random runs only checked it and went on, so they could record a
  statement as reached that the provers would find unreachable, and answer
  that every statement is reached. A broken limit now ends the run as a
  broken assumption does; the statements reached before it stay reached.

- **Stone: a class with a std::atomic field is not a value type**
  (STN-169, STN-265). `struct Counter { std::atomic<unsigned> value; };`
  and a class that holds a `Counter` were value types, so a function that
  took such an object by reference or read one of its other fields was
  Stone. A std::atomic anywhere in a class's fields now makes the class a
  threads type, and those functions are "not-stone: threads are not
  supported (STN-169); an atomic counter is, on its own". An atomic
  counter on its own (a local, a reference parameter, behind a
  std::shared_ptr) is Stone under STN-265, below.

- **Local ownership is part of Stone, and Silver proves it** (STN-244,
  STN-228, SLV-242). Local owners, factories, consumers, local arrays, C
  storage, exclusive chains and trees were checked only with
  `--local-owners`. Stone now checks them in every run, so `int* p = new
  int(x); ... delete p;` in one function is Stone without an option. The
  option is gone.
  - A function whose form the rule does not cover keeps the reason it
    had before, with the local ownership failure after it
    (`new-expression outside the initializer of an owning field
    (STN-106); local ownership: unsupported loop at line 9`); a leak, a
    second release or a use after release in a covered form keeps the
    local ownership reason alone.
  - Receipt output, which the option refused, works: a receipt does not
    record what local ownership requires of the callers, so an exported
    function whose verdict uses it is `not-stone` in the receipt with the
    reason `local ownership (STN-244) is not recorded in a receipt`.
  - A local `int* p = new int[n]{};` could only be read and released.
    Stone now accepts `p[i] = v;` and `p[i] += v;` through the original
    owner, assignments to arithmetic locals, and counted `for` loops
    between the allocation and `delete[]`. It rejects an element write
    while a reference or pointer into the array is still used, and
    indexing through a copy or through `&p[i]`.
  - With the option, Silver reported the model limit `local ownership
    does not fit the model` for every function with a local owner and for
    every proof that needed its body. Silver now translates them: the
    allocation is an object on the heap, the owner and its copies and
    references are pointers to it, and delete runs the destructor and
    frees it. So `int* p = new int(x); set_five(p); int r = divide(p);
    delete p;` is proved with what `set_five` wrote, and a factory, a
    consumer and their callers are proved too. Stone still proves the
    release; Silver checks the run-time errors.
  - A local array of arithmetic elements is proved with bounded storage
    (`silver (up to 16 elements)` for a length that is not a constant).
    Silver reports `array new length out of range` for a negative or too
    large length and `array index out of bounds` for an index outside the
    array. A resettable field and a local array of objects still report
    the model limit.

- **Stone: array cursor loops are proved by intervals** (STN-191). Stone
  accepted one cursor loop over an array, `for (const T* p = a; p != a +
  N; ++p)` reading through p; the other forms needed
  `--position-intervals`. Stone now proves the cursor positions by
  intervals in every run: each cursor stays in [0, N] and each read in
  [0, N). So `p < a + 6`, `a + 6 > p`, `p <= a + 5`, a constant step that
  lands on the end (`p += 2`), a backward loop (`p = a + 5; p > a; --p`),
  two cursors that meet (`p < q; ++p, --q`), a bound named by a constant,
  and `p < v.data() + v.size()` over a vector are accepted. A step that
  may skip the end or leave the array, a read before the first element
  and a cursor changed in the body are rejected; a failed interval check
  rejects the loop. Receipts may be written. Silver translates the
  forward `!=` loop with a unit step; for the others it reports `not
  silver (not supported yet): Silver does not handle interval position
  loop yet`. The option is gone.

- **Silver: the time limit per proof is CPU time** (SLV-240).
  `--silver-timeout` counted the seconds on the clock, so on a loaded
  machine a proof near the limit could time out where it finishes on an
  idle one, and the verdict depended on the load. The limit now counts
  the CPU time of the prover and the solvers it starts, read from /proc.
  A run that stays below the limit in CPU time is still stopped after
  four times the limit on the clock. `--silver-budget` stays clock time.

### Stone and Silver

- **Declared exceptional exits: PORK_THROWS_IF** (SLV-244 to SLV-249,
  BRZ-2, STN-83). `PORK_THROWS_IF(E, guard)` in the contract prologue
  declares that a function may leave by the exception E where the guard
  holds at entry. The declaration has no run-time effect.
  - E is one of the `<stdexcept>` classes of STN-83, and the guard is a pure
    boolean expression over the integer and bool parameters by value and
    constants. The function is a free or static member function that takes
    integer or bool values and returns an integer, bool or void, or a const
    member function that is not virtual, a special member, an operator or
    a template, of a class without bases, unions, bit-fields and mutable,
    volatile or reference fields. A method's guard may also read the
    receiver's integer and bool fields. Stone rejects a second
    declaration, a declaration on main, on a non-throwing function, on a
    non-const method or outside the prologue, and a guard that calls,
    writes or reads anything else, each with a reason that names
    PORK_THROWS_IF. An accepted function is Stone with `assuming throws E`
    when it throws.
  - Bronze follows a try block whose first statement calls such a
    function, when the call is a free function with scalar parameters by
    value, as a statement, a return or the initializer of one scalar
    variable, its arguments call and write nothing, the rest of the block
    calls, constructs and throws nothing, and no handler names its
    exception object. What decides the throw decides between the call and
    the handlers: with `check(bool fail)` declaring
    `PORK_THROWS_IF(std::runtime_error, true)`, a caller that returns 0
    after `check(flag)` and 1 from a handler meets
    `PORK_DEPENDS_RESULT(flag)`, also when check is defined in another
    unit. Any other try block is still `flow not computed: try, catch or
    goto`.
  - Silver does not prove declared exits yet. A function with the
    declaration is `not silver (not supported yet): Silver does not handle
    declared exceptional exits (PORK_THROWS_IF) yet`, and a caller that
    would rely on its exit says that the exceptional contract is missing.
    The proof of both exits, the calls and handlers, the receipt line, the
    question Gold asks of the normal exit (GLD-8), Diamond's comparison by
    outcome (DIA-9) and the clause in the product assessment (SHD-18) are
    specified, and take effect once Silver proves a declared exit.

- **Stone: waiting on a condition variable** (STN-266, STN-238). A
  self-locking class may hold a `std::condition_variable` field, notify it
  with `notify_one()` or `notify_all()`, and wait on it with
  `cv.wait(lock, [this] { return expr; });` in a public method, where
  `lock` is a local `std::unique_lock` of the class's mutex and the
  predicate only reads fields. A loan into a field ends at the wait,
  because other threads may change the field while the lock is released.
  A wait without a predicate, `wait_for`, `wait_until`, a wait in a
  helper and `std::condition_variable_any` are still rejected. Silver
  does not translate condition variables yet.

- **Stone: atomic counters and flags** (STN-265). A `std::atomic<int>`
  (or another integer type, or `bool`) as a local, a reference parameter
  or behind a `std::shared_ptr` is Stone when it is used only through
  `load()`, `store(v)`, `fetch_add(v)` and `fetch_sub(v)` with the
  default order. A task that borrows the counter no longer keeps the
  caller from using it. Other operations, an explicit memory order and
  other atomics are still rejected, and an atomic inside another type is
  now rejected (see "A class with a std::atomic field" above). Silver does
  not translate atomics yet.

- **Stone and Silver: std::function parameters with the unit's targets**
  (STN-264, STN-199, SLV-241, SLV-173). A call through a std::function
  parameter was a dispatching call: Stone followed every conversion to a
  std::function of its signature in the program (`known: not-stone:
  dispatches to non-stone 'unrelated'`), and Silver did not translate the
  parameter ("type `std::function<int (int)>` (trusted type) is not
  supported yet"). When the function has internal linkage, and every call
  in its file gives it a lambda, a function name, a local std::function
  or such a parameter passed on, its targets are known.
  - Stone then checks those callees only (a lambda through the function
    that builds it), and assumes `throws std::bad_function_call` only if a
    caller can give the parameter an empty wrapper.
  - Silver translates the parameter like a local std::function: the
    function is proved for each target, with any value of the lambdas'
    captures, and a caller's proof passes its real captures. So `static
    int apply(const std::function<int(int)>& f, int a) { return f(a); }`
    and its callers can be Silver.
  - With external linkage, or with any other argument, Stone keeps the
    dispatch, and Silver says that the targets are not known, why, and
    which forms are proved: such a parameter, a local std::function given
    its lambdas, or a function pointer parameter of a function with
    internal linkage. A function pointer parameter whose targets are not
    known now points to that last form too.
  - The library's own pointers inside a std::function are no loans of the
    program, so passing one on by value or calling it twice is no longer
    rejected (`changes '_M_object' while 'f' borrows 'f[*]'`).

- **Stone: range-for over views::zip and views::enumerate** (STN-35).
  `for (auto [x, y] : std::views::zip(a, b))` and
  `for (auto [i, x] : std::views::enumerate(v))` (also
  `v | std::views::enumerate`) are accepted when every range is a named
  const std sequence container. The iterators borrow the elements of each
  range while the loop runs, so a change that would invalidate one of
  them, also through an alias, is rejected; an unrelated container may be
  changed. A scalar held by value in the loop's own tuple, such as the
  index of enumerate, belongs to that copy and may be written. Silver does
  not translate these loops yet.

- **Stone: range-for over a view adaptor with an output** (STN-35). `for
  (int k : src | std::views::filter(pred)) out.push_back(k);` was rejected
  with "changes 'out' while the range-for iterator borrows '_M_r[*]'",
  as was any change in the body of a loop over std::views::reverse, take,
  drop, filter or transform. Each adaptor now keeps the loans of its input,
  also through a chain of views, so an unrelated output may change, and
  invalidating the input through another name is still rejected.

- **Stone: std::ranges::size and ssize** (STN-35). `std::ranges::size(v)`
  and `std::ranges::ssize(v)` on a std container were "calls
  '`std::ranges::__access::_Size::operator()<const std::vector<int> &>`'
  with no definition". They are now trusted as the container's size().
  On the program's own class they call its size(), which is checked as
  such. `std::ranges::data` and `cdata` of a const std::vector are
  trusted as its const data().

- **Stone: a copy into std::make_unique through a const owner** (STN-70,
  STN-25). `auto b = std::make_unique<int>(*a);` with `a` a `const
  std::unique_ptr<int>&` was "writable access through a const
  `std::unique_ptr<int>` (its const is shallow; only reads are allowed)".
  A single argument to `std::make_unique<T>` now counts as a read when
  STN-25 treats it as one and its arithmetic type is T, or both are
  built-in integers and T holds every value of the source type
  (`std::make_unique<long>(*a)` from an int, `std::make_unique<long long>`
  from an unsigned). A target that cannot hold every value of the source
  (`std::make_unique<short>` or `std::make_unique<unsigned>` from an int),
  a conversion from int to double and a forwarding that can keep a writable reference
  stay rejected.

- **Stone: std::ranges::iota_view of integers in a variable** (STN-35).
  `auto i = std::ranges::iota_view(1, 5); i.front()` was "no definition"
  or "modifies its arguments". An iota_view whose bounds are integers is
  now a value type. Its constructors, `size`, `empty`, and the inherited
  `front`, `back`, `operator bool` and `operator[]` are trusted, with
  their preconditions as assumptions. They change nothing, so several
  may be in one expression. The same members on any other view, or on an
  iota_view over iterators, stay rejected. So do `begin` and `end` of an
  iota_view in a variable, and `std::views::iota` in a variable.

- **Stone: more accessor results count as reads** (STN-21). On a
  non-const object, `std::cout << std::string_view{b.data(), n}`,
  `std::string_view{a.data()}.size() + a.size()` and
  `std::copy(std::make_reverse_iterator(v.end()),
  std::make_reverse_iterator(v.begin()), out)` are accepted: a std
  constructor taking the result as a pointer to const only reads through
  it, and std::make_reverse_iterator gives a position followed to its use
  as std::next is. A write through that position (std::fill_n) is still
  rejected.

- **Stone: read-only accessors in an assert's condition** (STN-21). A
  std accessor on a non-const object whose result is only read
  (`assert(std::ranges::distance(v.begin(), v.end()) > 2)`,
  `assert(std::accumulate(v.begin(), m, 0) < 10)`) is no side effect in
  the condition of an assert or an assumption, as it is not in a
  statement. std::lexicographical_compare,
  lexicographical_compare_three_way and includes only read their ranges,
  so `!std::lexicographical_compare(a.begin(), a.end(), b.begin(),
  b.end())` is accepted. std::ranges::begin and end on the program's own
  class are no longer taken as reads: they call its own begin() and end().

- **Stone: a global object with no state is no use of static storage**
  (STN-22). A captureless lambda at namespace scope, const or not
  (`auto show = [](int x) { ... };`), `std::placeholders::_1` and any
  other object of a class with no data members, no static data members
  and no virtual functions, with constant initialization, can now be used
  in a Stone function. Its member functions are still checked where they
  are called. Before, only a const captureless lambda was accepted.

- **Stone: handlers for std::system_error and filesystem_error**
  (STN-175). `catch (const std::system_error&)` and
  `catch (const std::filesystem::filesystem_error&)` are accepted as the
  `<stdexcept>` handlers are: the exception is used only in `e.what()`. By
  value, by non-const reference and `e.code()` stay rejected.

- **Stone: deeply nested values may change thread** (STN-250). A task
  argument whose type held values nested more than eight levels deep (a
  struct with a ten-dimensional array of structs) was taken as borrowing
  and rejected. The search now goes to any depth and looks at each class
  once.

- **Stone: types made of many copies of one class** (STN-15, STN-63,
  STN-190). Whether a type is a value type, whether its default
  initialisation sets every field, and whether it carries loans was
  worked out again for each copy of a class in it, which grows
  exponentially with the depth: a type of 16 levels of two fields each
  took 3 s for a copy and an assignment. Each class is now judged once,
  also one that names itself through a CRTP base (`struct S : Tag<S>`),
  and so is whether a value may write elsewhere in the flow.

- **Flow: assignments of deeply nested value types** (BRZ-8). The
  implicit assignment of a struct whose fields nest more than eight levels
  deep was taken as running user code, so the flow kept the old value's
  dependencies (`return <- x, y` where it is `return <- x`) and reported
  no unused writes. The check now goes to any depth.

- **Silver: local std::shared_ptr and std::weak_ptr** (SLV-118). A
  function with a local shared owner was "local variable 'p' of type
  holding a std::shared_ptr (not translated yet)". A local
  `std::shared_ptr<T>` from `std::make_shared` is now a C pointer to the
  object, so copies share it and a write through one owner is read
  through the others. A move empties its source. `reset()`, `swap`, `*p`,
  `p->`, `==` and a test are translated. `w.lock()` and `w.expired()` on a
  local `std::weak_ptr` follow whether a local owner in scope still holds
  the object. A shared owner as a parameter, return value or field, or
  inside a container, is still not translated. T may not run a
  user-provided destructor.

- **Silver: calls through an owner whose type is known** (SLV-190,
  SLV-34, SLV-74). `std::unique_ptr<I> p = std::make_unique<D>(); return
  p->f();` needed an interface contract for `I::f`, even though only
  `D::f` can run. When the owner is a local made by `std::make_unique<D>`
  and only called through and tested, it now keeps the D, and `p->f()`
  calls `D::f` on it. At the end of its scope the proof destroys that D:
  D's own destructor, or its fields in reverse order. Anything else done
  with the owner (a move, an assignment, a reference to it, a use in a
  lambda) keeps the interface contract and the general destructor check.

- **Silver: base initializers and inheriting constructors** (SLV-46,
  SLV-190). A constructor with a base initializer `D(int x, int y) :
  B(x), b(y) {}`, or the one `using B::B;` declares, was "base
  initializer (not translated yet)", and so was every function that made
  such an object. The base part is now built as a B of its own, by B's
  constructor or B's value, and copied into the derived object; a
  virtual call in B's constructor goes to B's own function, as in C++. A
  base without fields whose constructor is user-provided runs that
  constructor too, so its precondition is checked.
  `std::make_unique<D>()` of a class that is not final now runs D's
  constructor and gives an owner of a polymorphic type (SLV-190), whose
  calls use the interface contract.

- **Silver: writable pointer members** (SLV-201). A class with an
  observer pointer `int* p` (STN-172) was "not translated yet" in Silver
  as soon as a function used the member. Such a member is now a pointer
  in C, as `const int*` already was. A write through it is checked as any
  write, and an object made in the function (`Slot s{&a}; *s.p = 3;`) is
  exact. An input is not translated when one of its writable pointer
  members may point to the same object as another pointer or reference
  member of that input, or into the input itself. Stone lets a caller
  lend one object twice there, and the model would miss the aliasing.

- **Silver: a class with a std::function member** (SLV-118). A class with
  a `std::function` field could not be translated at all ("type
  std::function<...> (trusted type) is not supported yet"), so not even
  its accessors were Silver. The field is now a placeholder, as a
  `std::shared_ptr` field is: functions that only read the other members
  are proved. Every use of the field, and every function that creates,
  copies, assigns or destroys such an object (its constructor too), stays
  untranslated: "Silver does not handle a use of the std::function member
  'hook_' yet".

- **Silver: a const method with an unread array of reference wrappers**
  (SLV-98). A class with a `std::array<std::reference_wrapper<T>, N>`
  field was "type `std::reference_wrapper<T>` (trusted type) is not
  supported yet" in every method. A const method that does not read the
  array is now proved; reading it, also through a helper, still needs a
  translation of the wrappers and is declined.

- **Silver: nested invariants that read through a context reference**
  (SLV-19, SLV-36, SLV-98). The checks of a field's own PORK_INVARIANT read the
  fields on the path to it. When the enclosing class's predicate never
  named a reference or pointer field on that path, it was not bound, and
  Silver reported a false `dereference failure: pointer NULL in
  *self.part`. These fields are now bound as the function's own reads
  are.

- **Silver: v.size() in a loop invariant** (SLV-125).
  `PORK_LOOP_INVARIANT(i <= v.size())` was "PORK_LOOP_INVARIANT with a
  side effect". In a condition built from integer variables, literals,
  arithmetic, comparisons, logic and integer conversions, Silver now
  reads `v.size()` of a std::vector variable, or of a path of fields from
  one variable, as its current size. A computed receiver, a size function
  of the program and other side effects are still rejected.

- **Silver: printf, fprintf, puts and putchar statements** (SLV-108). A
  C output call that Stone accepts (STN-170: a literal format whose
  conversions match the arguments, `fprintf` to stdout or stderr) was
  "variadic call", "type struct _IO_FILE * is not supported" or "no
  contract for 'std::puts'" in Silver. As a statement of its own it is
  now translated like `std::println`: each argument is evaluated and
  proved, and `%s` with `s.c_str()` reads `s`. A call whose result is
  used is still not translated, and says so.

- **Silver: std::stoi and the other string-to-number functions**
  (SLV-169). `std::stoi(s)` was "type unsigned long * is not supported"
  because of its default `pos` argument. stoi, stol, stoll, stoul,
  stoull, stof, stod and stold of a std::string now give any value of the
  type, or throw std::invalid_argument or std::out_of_range. A throw that
  no handler catches is a finding, and its text points to
  `std::from_chars`. `&n` as pos gets 1 to `s.size()`, and a base other
  than 0 or 2 to 36 is a finding.

- **Silver: std::chrono durations and time points** (SLV-232). A
  function with a `std::chrono::duration` or `time_point` was "type
  `std::chrono::duration<long>` (trusted type) is not supported yet". The
  count is now translated, and conversions and arithmetic compute as
  libstdc++ does: `duration_cast`, `time_point_cast`, converting
  constructors, `+ - * / %`, comparisons (also `<=>` over integer
  counts), `count()`, `time_since_epoch()`, the compound assignments and
  the literals (`2s + 500ms`). So `duration_cast<milliseconds>(s)` with
  an unknown `s` is an overflow finding. `steady_clock::now()` and
  `system_clock::now()` are any time point. Calendar types, `floor`,
  `ceil`, `round` and floating-point `<=>` are not translated yet.

- **Silver: std::transform and std::copy into std::back_inserter**
  (SLV-230). `std::transform(v.begin(), v.end(), std::back_inserter(r),
  f)` was "std::transform: iterator expression (not translated yet)". It
  is now translated as `std::copy_if` into a back_inserter already was:
  one push_back per element, with the callable proved for each. The same
  holds for the binary form, for `std::copy` and for `std::move`.
  `std::ranges::copy` and `std::ranges::transform` into a back_inserter
  are not translated yet.

- **Silver: std::filesystem queries and std::error_code** (SLV-233,
  SLV-237). `exists`, `is_regular_file`, `is_directory`, `is_symlink` and
  `file_size` of a path were "no contract for 'std::filesystem::exists'".
  They now give any value, or throw `std::filesystem::filesystem_error`.
  A throw that no handler catches is a finding whose text points to the
  `std::error_code` overload. A `catch (const std::exception&)` or
  `catch (const std::runtime_error&)` catches it, and so do
  `catch (const std::system_error&)` and
  `catch (const std::filesystem::filesystem_error&)`. The overloads with
  a `std::error_code&` set the code, which is modelled by its value; on
  an error they return false, or `(uintmax_t)-1` for `file_size`. A
  path's `empty()` and `string()` are exact. `filename()`,
  `extension()`, `stem()`, `parent_path()` and `p / q` give a path of the
  length the standard allows, but not its text.

- **Silver: `<random>` engines, uniform distributions and std::shuffle**
  (SLV-238, SLV-243). `std::mt19937 g(42);
  std::uniform_int_distribution<int> d(1, 6); d(g)` was "type
  std::mersenne_twister_engine<...> (trusted type) is not supported yet".
  An engine is now opaque state whose calls give any value in `[min(),
  max()]`. `uniform_int_distribution`, `uniform_real_distribution` and
  `bernoulli_distribution` check their preconditions (`a <= b`, `0 <= p
  <= 1`) and give any value within their parameters.
  `std::shuffle(first, last, g)` with such an engine, over the ranges and
  element types std::sort takes, gives any permutation of the range: the
  elements stay the elements. Other distributions, `random_device`, a
  generator of the program, `std::ranges::shuffle` and
  `std::random_shuffle` are not translated yet.

- **Silver: range-for over a class that forwards begin() and end()**
  (SLV-234). `for (int x : bag)`, where `Bag::begin()` is
  `return v.begin();`, was "range-for over this expression". The loop now
  goes over the field, as a range-for over a std::vector or std::array
  does, and proves its body. A temporary (`for (int x : make_bag())`) is
  evaluated once and goes over the field of the begin() its call
  selects. `Bag::begin` itself stays unproved, because it returns a
  container iterator.

- **Silver: std::mdspan** (SLV-239). `std::mdspan m(s.data(), 2, 2);
  m[1, 1]` was "type std::mdspan<...> (trusted type) is not supported
  yet". A local mdspan with layout_right or layout_left over `data()` of
  a std::span, std::vector or std::array, or over a C array, is now its
  pointer and extents. The constructor checks that the extents fit in
  the elements from the pointer on, and `m[i, j]` checks each index
  against its extent. An mdspan made before the size is checked is an
  error if the data may be too short. Parameters, layout_stride and
  other accessors are not translated yet.

- **Silver: std::any** (SLV-235). A function with a `std::any` was "type
  std::any (trusted type) is not supported yet". `has_value()` and
  `std::any_cast<T>(a)` by value to an arithmetic or enumeration type are
  now translated. A cast that may throw `std::bad_any_cast` with no
  handler is a finding. A cast that succeeds gives any value of `T`.
  Constructing or changing an any, and the pointer form of any_cast, are
  not translated yet.

- **Silver: std::complex** (SLV-236). A function with a
  `std::complex<double>` was "type `std::complex<double>` (trusted type) is
  not supported yet". Complex values of float and double are now two
  parts. Construction, `real`/`imag`, `+ - *` with complex or scalar
  operands, the compound assignments, `==`, `conj` and `norm` are
  translated, with floating-point overflow and NaN checked on each part.
  So `a * a` for an unknown `a` is an overflow finding. Division, `abs`,
  `arg` and the transcendental functions are not translated yet, and
  `std::complex<long double>` is unsupported with long double (SLV-2).

### Changes to the output

- **Silver: a caught throw in a callee is not an error** (SLV-43).
  Silver does not follow a throw out of a called function, so a caller
  whose handler catches it got `not silver (error): throw
  std::out_of_range is reachable`, as if the caller had a run-time error.
  When every call that can reach the throw, directly or through further
  calls, is in a try block with a handler that catches its class, the
  reason is now `not silver (not supported yet): Silver does not handle a
  throw in 'f' that a handler in this function catches yet`.
  - The same holds for the throws the translation models: `at` of
    `std::vector` and `std::array`, and `value()` of `std::optional`, in
    a called function (`precondition of 'std::vector::at': index <
    size()` before).
  - A throw that some call reaches without such a handler, that would
    leave a `noexcept` function on the way (std::terminate), or that meets
    an unmatched handler, and another check on the same line, are still
    errors. Neither is Silver.
  - The proof event in `--verdicts-out` for such a caller is `no answer`,
    like its verdict, not `error`. The proofs Silver tries again (with a
    container of any size, with inputs above `--vector-bound`, in the
    search for a bound, for an overridden method's contract and a
    comparator's order) count such a throw the same way: never an error,
    and never proved; an order or contract proof that finds only such
    throws leaves the function's own finding as it is.
  - A modeled std throw with no handler now ends its path, as a throw
    statement does, so a finding no longer lists the out-of-bounds read
    that would follow it (`(+1 more)`).

- **--verdicts-out: proof events as the proofs finish.** With `--silver`,
  the file now gets a line as soon as each function's first safety proof
  finishes (`{"event": "proof", "name": ..., "loc": ..., "result": "no
  error"}`, also `error` or `no answer`), in the order the proofs finish
  and flushed at once, so the file can be followed while a long run goes
  on. The final verdict lines still come at the end in report order. They
  now include `exit_type` and `exit_guard`, both empty when there is no
  proved exit. With `--silver-racers` there is one event per function,
  when the race has decided it. A script that reads verdicts skips lines
  with `event` (docs/verdicts.md).

- **Silver distinguishes missing support from exclusions** (SLV-2,
  SLV-149). The former `not silver (not supported): cannot translate to
  C: ...` becomes `not silver (not supported yet): Silver does not handle
  ... yet` or `not silver (outside Silver)` with a reason and rule
  number. Proof levels stay the same. A call whose receipt records Silver
  without a contract names the contract requirement in SLV-21.

- **Silver: what a timed-out proof may spend its time on** (SLV-192). A
  safety proof that times out now also names, with their locations,
  floating-point division and multiplication with two operands that are
  not constants (`possible proof cost from the floating-point ...`,
  HLP-TIMEOUT-4: move the arithmetic to a helper with a contract), and
  the model's work for a local string stream, string concatenation and
  appends, and push_back or emplace_back in a loop (`possible model cost
  from ...`, HLP-TIMEOUT-5: check what the model copies before splitting
  the code). With `--silver-loop-generator`, a timed-out function whose
  loops matched no form and for which no candidate was asked says `no
  loop generator was tried for this function`. Verdicts do not change.

- **Gold: the summary counts what Gold does not fix** (GLD-5). `gold`
  says that the postcondition excludes some result, not that it fixes
  one. The summary's gold line now counts the Gold functions, Diamond
  included, whose return values per input are not shown at-most-one
  (multiple, unknown, unsupported or not asked): `3 gold (2 of them not
  shown at-most-one)`. No level, verdict or `--verdicts-out` field
  changes.

- **Silver: the memory limit is named when cbmc's first error has no
  text** (SLV-99). At the memory limit cbmc can write an error without
  text before its "Out of memory", and the verdict was "prover failed:
  cbmc: " with an empty message, called a tool error. It is now "cbmc ran
  out of memory at N MB (raise --silver-memory)", a memory limit. A SAT
  solver that stops with std::bad_alloc under the same limit, and a retry
  with minisat after a crashed solver that runs out of memory, are
  reported the same way, and an error without text that is not about
  memory gives cbmc's exit code.

### Documentation

- **docs/provable_code.md: prove one function at a time.** A workflow for
  Silver: save a whole-project run, use `--silver-function` after each
  edit, and a table of the verdict reasons (an unproven callee, a timeout
  with or without a hint, a model limit, missing support, a new
  precondition) with the next step for each. It also says to re-prove
  the callers after a contract change and how to count levels from
  `--verdicts-out`. The README points to it.
- **A constant iteration limit with the original exit test**:
  HLP-TIMEOUT-2 and docs/provable_code.md show a loop whose header holds a
  fixed maximum of rounds and whose original stop condition is a `break`
  (Euclid's algorithm, a binary search), and that the bound itself must
  be justified separately.
- **New help entries** HLP-TIMEOUT-4 (floating-point arithmetic in a
  timed-out proof) and HLP-TIMEOUT-5 (the model's work for text and
  growing sequences).
- **docs/quick_start.md**: reading individual command-line arguments
  under a proved index, keeping `main` thin, and a table of file tasks
  (reading and writing text, querying a path, binary data) with what
  Stone accepts.
- **README**: which results Gold excludes, and how Shield combines the
  levels of a product.
- **Rootless Podman** ([guide](container/README.md#rootless-podman)) uses
  the same build instructions as Docker through `container/Containerfile`.
  The guide covers source mounts, file ownership, memory limits and
  SELinux labels.

### Development tools

- **`tools/verdict_diff.py BASE [CASE ...]`**. For a change that must
  not move a verdict, such as a refactoring, it compares pork's verdicts
  at a base commit with those of the current build. It builds the base's
  pork once per commit, from `git archive` into `build/verdict-base/`,
  with ccache, nice and a memory cap. Then it runs both binaries on each
  case as the corpus tests do (`// pork-args:`, `.trust`, `-std`) and
  prints a unified diff of each case that differs. A run that fails
  (timeout, signal, or exit 2 in a case that expects no error) is listed
  as FAILED and is never counted as agreeing. Proving cases are skipped
  unless `--silver` is given. The exit status is 0 when every case
  agrees, 1 when one differs, and 2 when a case failed or none ran.
- **`tools/corpus_oracle.py snapshot OUT` and `compare BASE PATCH`** save
  the verdicts of the corpus cases that do not prove, from separate
  checkouts, and show the cases whose verdicts changed, were added or
  were removed.

## 0.21.0

Changes since 0.20.0.

### Changes that may change a verdict or stop a run

This release closes five holes. Silver now checks floating-point extrema
and binary searches for NaN. Stone no longer takes a test of a view
chosen by `?:` as a test of one of its operands. Stone follows the
program's std::hash and operator== when the library reaches them through
a std::variant key. Stone checks the output length of the transformed
scans. Bronze counts output to a stream parameter as a change of that
parameter. A function that relied on one of these may lose its level.
Silver via PORK_EQUIVALENT is also on by default now (see below).

- **Silver: NaN in floating-point extrema and binary searches** (SLV-210,
  SLV-209, SLV-167). `*std::max_element(v.begin(), v.end())` over a
  `std::vector<double>` holding a quiet NaN was `silver`, and so were
  std::min_element and std::max_element with std::greater or std::less<>,
  although a NaN breaks the strict weak ordering they require. Every
  floating-point element of [first, last) is now checked, the first one
  included: `precondition of 'std::max_element': operator< is a strict weak
  ordering (no NaN)`. std::lower_bound, std::upper_bound and
  std::binary_search with a NaN element or key were `silver` too; they are
  now `not silver (model limit): std::lower_bound with NaN in search
  operands`. An empty range, and a NaN outside the range searched, stay
  Silver.

- **Stone: a test of a view chosen by `?:`** (STN-89, STN-112).
  `if ((pick ? a : b).size() > 0) return *a.begin();` with two
  std::initializer_list parameters, and `(pick ? a : b).empty() ? 0 :
  *a.data()` with two vectors, were Stone, although the test may have been
  of b. A test now shows that a single determinate object is not empty;
  these are "dereferences a pointer, which may be null". A test of a itself
  still counts, also around the choice.

- **Stone: the program's hash and equality behind a std::variant key**
  (STN-67). `keys.contains(k)` on a `std::unordered_set<std::variant<int,
  Key>>`, and a std::optional of such a variant as the key of an unordered
  container, were Stone even when the program's `std::hash<Key>` or
  `Key::operator==` was not (it changed a global, say). The check now
  follows the library's visitor to the calls it instantiates: "calls
  non-stone 'std::hash<Key>::operator()'". The program's std::hash of an
  enum stays a callee as well.

- **Stone: the transformed scans' output length** (STN-191).
  std::transform_inclusive_scan and std::transform_exclusive_scan writing
  into a std::array (or a built-in array through std::begin) shorter than
  their input were not rejected, unlike the plain scans: their summary had
  no reach. A destination too short for the input is now "past the
  array".

- **Bronze: output to a stream parameter changes the parameter** (STN-170,
  BRZ-1). `out << x`, `out << std::setfill(c)` and `std::println(out, ...)`
  with a std::ostream& or std::iostream& parameter were external effects
  only, so `PORK_DEPENDS(out, out)` held although the caller can read x or c
  back (a std::ostringstream, `fill()`). The parameter now depends on itself
  and on every inserted value, as a local stream does.

- **Silver via PORK_EQUIVALENT is on by default** (DIA-8).
  `--silver-via-equivalent` now defaults to on. A loop replacement whose own
  Silver proof holds only up to a size bound, and whose rounds equal its
  reference's by induction, is now `silver (via PORK_EQUIVALENT(ref))` for
  every length.
  - Previously it was `silver (up to N elements)`.
  - Its receipt gets a `via` line.
  - The summary counts the replacement among "N of them via
    PORK_EQUIVALENT".
  - When no function calls the replacement and no Gold is asked for, its
    own proof runs only if the named form fails. A replacement that is
    already Silver for every length on its own is then also reported as
    `silver (via PORK_EQUIVALENT(ref))`, with the `via` receipt line,
    instead of plain `silver`.
  - When the replacement's own proof gives bounded Gold (`--gold`,
    `--diamond`), the verdict and the receipt keep Gold and its bound. If
    the named Silver proof holds as well, the report adds `note: Silver for
    every length via PORK_EQUIVALENT(R) (DIA-8)` under the relation, the
    summary counts it, and `--verdicts-out` names R in `silver_via` next to
    the Gold level and `size_bound`. For this proof only, the two-loop form
    may begin with one PORK_POST that compares the result with an integer
    literal; it is proved at the start and kept by every kind of round.
  - `--receipt-out` warns when a `via` line names a reference with no line
    in the same receipt: "'I' is Silver via PORK_EQUIVALENT('R'), which the
    receipt does not export: clients read 'I' as Stone". The receipt itself
    is unchanged.
  - `--silver-via-equivalent=false` restores the earlier verdicts.
  - Naming the option without Silver is still an error. Leaving it out is
    not.

- **Stone: std::hash of a std::variant** (STN-171).
  `std::hash<std::variant<long, std::string>>{}(v)` was "calls
  'std::__variant_hash<…>::operator()' with no definition". It is now
  trusted as std::hash when every alternative is a
  scalar, std::monostate or a std string, checked on the hasher's type
  rather than the library's helper. A variant with an alternative that has
  the program's own std::hash, or with a nested variant, is rejected with
  a reason that says so.

- **Stone: output of a Filesystem TS path** (STN-170).
  `std::cout << p` with p a `std::experimental::filesystem::path` was
  "inserts a value of type const path". It is now written like a
  std::filesystem::path, as std::quoted(p.string()). The TS's operations on
  the file system (canonical, current_path, ...) stay untrusted.

- **Stone: the names of std's error categories** (STN-170).
  `std::cout << std::generic_category().name()` was "inserts a value of
  type const char *". `name()` called directly on
  `std::generic_category()`, `std::system_category()`,
  `std::iostream_category()` or `std::future_category()` is now a known C
  string: std's object, std's override, text that lives until the program
  ends. The four functions are trusted. `e.category().name()`, a category
  reference and the program's own category stay rejected.

- **Stone: std::quoted of a known C string** (STN-170).
  `std::cout << std::quoted(s.c_str())` was "inserts a value of type
  _Quoted_string<const char *, char>". std::quoted of a `const char*`
  whose source Stone knows as a C string (c_str(), a const char array from
  a literal, a local or parameter given only such sources), with or
  without delimiter and escape, is now inserted as that C string. A
  pointer from std::span::data(), an unterminated array and a stored
  result stay rejected.

- **Stone: a call with a side effect as the whole do-while or for
  condition** (STN-21). `do { ... } while (std::next_permutation(v.begin(),
  v.end()));` and `for (; step(x);)` were rejected as a side effect inside an
  expression, while the same condition of a while was accepted. The
  condition is evaluated whole before the next iteration in all three, so
  the same rule now applies; the loan and range checks are unchanged.

- **Stone: a const captureless lambda at namespace scope** (STN-22).
  `const auto twice = [](int x) { return 2 * x; };` and a call `twice(v)`
  was "uses variable 'twice' with static storage"; constexpr was already
  allowed. A const closure object without captures and with constant
  initialization is now a constant as well. Its body is checked at the call;
  a non-const closure object, and a reference or pointer to one, stay
  rejected.

- **Stone: a range-for over a std::valarray of scalars** (STN-35). It was
  "range-for over std::valarray<int> (expected ...)". The loop goes over
  the valarray's own array through std::begin and std::end; the loan model
  rejects a resize, an assignment or a swap of the valarray while the loop
  borrows it, as for a std::vector. A valarray of pointers stays rejected.

- **Stone: a range-for over a std::flat_map by copies of its value_type**
  (STN-35). `for (std::pair<K, V> kv : m)` over a std::flat_map or
  std::flat_multimap with the standard library's containers was rejected
  as an unsupported range. Its elements are pairs of references made on
  the fly, so only this copying form is allowed; references, structured
  bindings and `auto` copies of the element are rejected with a hint, and
  a resize or other change of the map during the loop stays rejected.

- **Stone: a local changed in one sequenced operand and named in another**
  (STN-20). `(std::cout << ++n), ++n` and `++n > 0 && n < 5` were rejected
  as "'n' also occurs elsewhere in the expression", although the comma,
  `&&`, `||` and `?:` sequence their operands. An occurrence in another
  operand of such an operator on the way up no longer counts; one in an
  unsequenced place (`(++n, 1) + n`, `++n + n`) still does.

- **Stone: the scans and std::adjacent_difference under
  std::execution::seq** (STN-204, STN-77). They were rejected as having no
  roles in summaries/std.txt. The scans may write in place with a policy as
  without one; std::adjacent_difference with a policy needs a result range
  that does not overlap its input, so its in-place form is rejected there.

- **Stone: an overwritten iterator is not a stale one** (STN-62). `it =
  v.begin();` after a change of v kept the old iterator's loan alive up to
  the assignment, so `v.push_back(x); it = v.begin(); v.insert(it, y);` was
  rejected. The defaulted assignment of a standard class now replaces the
  local's value as a built-in assignment does, and `it = v.insert(it, x)`
  (also emplace, insert_range and the range insert) replaces the position
  with the result, as `it = c.erase(it)` already did. A copy kept from
  before, a hint reused without the result, and an iterator into another
  container stay rejected.

- **Stone: a seed converted with a cast** (STN-145). `std::mt19937_64
  gen(static_cast<Seed>(rd()));` was rejected as two calls with side
  effects in one expression, although `gen(rd())` with the same conversion
  implicit was allowed. An explicit conversion between numbers
  (static_cast, functional or C-style) is now looked through as the
  implicit one is; a user-defined conversion is not.

- **Stone: array positions in a lambda's body** (STN-191). `*a = 32`,
  `*(a + 1)` and `for (int* p = a; p != a + 2; ++p)` on an array declared
  in a lambda's body were rejected ("unsupported cast: ArrayToPointerDecay"),
  although the same forms are allowed in a function: the lambda's body was
  checked without the positions STN-191 collects. It now gets them, for its
  own arrays; captured arrays stay rejected.

- **Stone and Bronze: std::locale::classic() and its copies** (STN-170,
  BRZ-2). `auto first = std::locale::classic(); const std::locale
  second(first); return second == first;` was "local variable 'first' has
  type locale", and `std::locale::classic().name()` was "expression of type
  const std::locale". Equality between the classic locale and its local or
  temporary copies, nested to any depth (`L::classic() ==
  L(L(L::classic()))`, also with braces), and name(), which returns an
  owning string, are now Stone; this reads no global locale. Bronze reads
  the operands and writes nothing through the locale. A default-constructed
  or named locale, facets, imbue and a change of the global locale stay
  rejected.

- **Stone: std::getline from a temporary std::istringstream** (STN-171).
  `std::getline(std::istringstream(text), line)` was "reads from a stream
  other than std::cin ...". The temporary from a std::string in the default
  mode is now allowed as a statement or the whole condition; the target
  depends on the text in Bronze, and Silver does not translate it yet. A
  kept result, another open mode and the same string as source and target
  stay rejected.

- **Stone and Silver: a range-for over string literals** (STN-35, STN-62,
  SLV-187). `for (const char* word : {"low", "", "high"}) std::cout <<
  word;` was "range-for over std::initializer_list<const char *> (expected
  std::vector, ...)". A braced list of ordinary string literals, or an
  empty list, is now a range. The loop variable may copy the pointer or bind
  it by const reference, and is read only as the text of a supported std
  call or stream insertion; a std::string loop variable copies the text.
  Silver visits the literals in order.
  - A std::filesystem::path made from the pointer
    (`std::filesystem::path(p)`), or a `const std::filesystem::path` loop
    variable, is Stone with std's constructor and the default format, which
    copies the characters into the path.
  - std::string_view's remove_prefix and remove_suffix are now `self` in
    summaries/std.txt ([string.view.modifiers]), so a function that
    shortens its own by-value view may be called with the loop variable.
  - Writing through or keeping the pointer ("a pointer from a list of
    literals must only be read"), another path format, a user conversion
    and a kept reference to the temporary path's storage stay rejected.

- **Stone: the same lvalue twice as emplace arguments** (STN-168).
  `m.emplace_hint(m.end(), k, k)`, `m.emplace(k, k)`, `m.try_emplace(k, k)`
  and `v.emplace(v.end(), k, k)` were rejected as "may be the same object
  and one is changed" (HLP-ALIAS-1). The element is built only from builtin
  types and std templates, so the forwarded lvalues are only copied from,
  and these calls are now accepted. An element of a class of the program,
  or the same object once moved, stays rejected.

- **Silver: a std::initializer_list named in PORK_DEPENDS_RESULT**
  (SLV-187). `PORK_DEPENDS_RESULT(xs)` on an initializer_list parameter
  made Silver refuse the function as "std::initializer_list used other
  than through size, begin, end or a range-for". The annotation is not
  run, so it is no longer counted as a use. The same holds for
  PORK_DEPENDS.

- **Stone: output of a std::filesystem::directory_entry** (STN-170).
  `std::cout << entry` was "inserts a value of type const directory_entry".
  [fs.dir.entry.io] writes the entry as its path(), without a file system
  query, so the entry is now insertable like a path.

- **Silver: printing through a const base reference** (SLV-42): writing to
  std::cout (or another standard stream) no longer counts as a possible
  change to the object a `const Base&` local refers to, so
  `std::cout << b.area() << b.perimeter()` is translated. It was "const
  reference 'b' to a base would be a copy in C, and 'operator<<' may change
  what it refers to while it is used later".

- **Stone and Silver: a local pointer assigned before every read**
  (STN-17, SLV-50). `int* p; if (left) p = &a; else p = &b; return *p;` was
  "local variable 'p' is not initialized", in C and in C++. A plain local
  pointer to an object of a supported type (not an array, not a pointer)
  now follows the rule for scalars: it must be assigned on every path
  before it is read. Writing `*p` reads p, and its loans and null values
  merge as usual. Silver translates such a pointer. Taking `&p` before the
  assignment, a capture by a lambda, arrays of pointers and pointer fields
  stay rejected.

### Stone and Silver

- **Stone and Silver: a local array filled or generated before use**
  (STN-17, SLV-97, SLV-217). `std::array<int, 4> a; a.fill(7);` was "local
  variable 'a' is not initialized".
  - A local std::array of scalars (also of std::arrays of scalars) without
    initialiser now counts as written by a call that fills all of it:
    `a.fill(v)`, `std::fill(a.begin(), a.end(), v)` or
    `std::ranges::fill(a, v)`.
  - `std::generate(a.begin(), a.end(), g)`, `std::ranges::generate(a, g)`,
    and `std::generate_n` / `std::fill_n` / `std::ranges::generate_n` from
    the start of a with exactly its length (`a.size()`, `std::size(a)` or
    the constant N) write a whole local array or std::array without
    initialiser.
  - A read or an element write before the call, a partial fill, a shorter
    or longer count, another start, a fill or generator that reads the
    array, and a call in a try block whose handler reads it stay rejected.
  - std::ranges::generate and std::ranges::generate_n are now trusted,
    with the roles of the std:: forms. They were "calls
    'std::ranges::__generate_fn::operator()<...>' with no definition".
  - Silver starts such an array from an arbitrary value. It translates a
    discarded std::generate or std::generate_n, also the std::ranges
    forms, over scalar elements of arrays and sequences: it checks the
    destination (for the counted form, the room left) and calls the
    generator once per position, in order. The generator is a nullary
    function, a known function pointer or a lambda. The algorithm may copy
    a mutable lambda that STN-40 admits, so each call may start from any
    earlier state. A used result, an execution policy and a non-scalar
    result are not translated.

- **Stone: generate and fill on a bounded part of an array** (STN-191).
  `std::fill_n(row + 5, 4, 17)` on an `int (&)[9]` parameter was "pointer
  arithmetic or ordering: +", `std::generate_n(v, 4, g)` on a local `int
  v[4]` was "unsupported cast: ArrayToPointerDecay", and
  `std::fill(packet.data(), packet.data() + 4, -1)` was "pointer arithmetic
  or ordering: +". std::fill_n and std::generate_n may now start at a
  position in an array of known bound when the nonnegative constant count
  fits what is left; the result must be discarded or kept only as a
  position for std::distance from the start. std::fill and std::generate
  may take `[c.data(), c.data() + k)` of a vector or span for a constant k
  when the size is known to be at least k: from the declaration just
  before (a vector with a constant size or a braced list, a span of a
  built-in array), or from a test of the same c (`if (c.size() < k)
  return;`, or the first statement under `c.size() >= k`), with no change
  of the size in between.

- **Stone: a std::fstream& parameter** (STN-171). A non-const
  `std::fstream&` parameter was "not supported here". It is now followed as
  a std::iostream& parameter: reads and writes with the direction rule (a
  seek or flush first, as the caller's last direction is unknown), and
  none of std::fstream's own members (open, close, is_open, swap, rdbuf).

- **Stone and Bronze: std::initializer_list locals and const& parameters**
  (STN-71, BRZ-2, SLV-187).
  - `auto xs = {x, 7};` and `std::initializer_list<int> xs{x, 7};` were
    "local variable 'xs' has type std::initializer_list<int>
    (std::initializer_list is only allowed as a parameter), or as a const
    local initialised by a braced list". A directly braced local list need
    no longer be const if it is used only for size, begin, end, a range-for
    and copying. A direct local copy reads the same array under the same
    rules, and a pointer from begin() or end() keeps its bounds. Any other
    local list is now "std::initializer_list requires a read-only local".
    Silver translates these locals.
  - `int add_items(const std::initializer_list<int>& xs)` was "parameter
    'xs' has type const Numbers & (field '_M_array' of
    std::initializer_list<int> has type iterator)". A const lvalue
    reference to a list of non-volatile arithmetic elements now borrows the
    caller's list and its array. The array made for a braced argument lives
    to the end of the full-expression, so a pointer kept from it "borrows a
    temporary", and `*xs.begin()` on a list not known to be nonempty "may
    be null".
  - In Bronze, an element of a list parameter read in a range-for, by value
    or const reference, and `*xs.begin()` depend on the list. They were
    "flow not computed: read through a pointer".

- **Stone and Silver: a static constexpr list in a function** (STN-71,
  STN-22, STN-64, SLV-187). `static constexpr auto points = {6, -2, 8};
  for (int point : points) total += point;` was "local variable 'points'
  has static storage". Such a list of const arithmetic values, whose own
  braced initializer gives its array static storage, may now be read by
  size() and by a range-for by value. Bronze counts no input for it, and
  Silver uses an array of its values. On a nonempty list, `constexpr auto
  pair = std::ranges::minmax(data);` (also std::ranges::minmax_element)
  may feed static_assert and nothing else; Silver leaves it out. A copy of
  the list, its address or an element's, and thread_local stay rejected.

- **Stone: an immediately called lambda that borrows a parameter**
  (STN-147). `return [&input] { return input.volts(); }();` with a `const
  Sensor&` parameter of a polymorphic class was "lambda captures 'input' of
  type const Sensor & (Sensor is polymorphic)", and `[&] { return code[5];
  }()` with a `const int (&)[6]` parameter was "lambda captures 'code' of
  type const int (&)[6]". For an immediate call only, a capture by
  reference may now name a port reference parameter (STN-54), a reference
  to a built-in array of known bound (STN-75) or a by-value
  std::initializer_list parameter (STN-71). A stored lambda, a lambda
  passed to another function and a capture by copy get no such permission.

- **Stone: a size used as a condition** (STN-89, STN-112).
  `data.size() ? *data.begin() : 0` and `if (!data.size()) return -1;` on
  an initializer_list, and `std::size(v) ? *v.data() : 0` (also
  std::ranges::size), were "dereferences a pointer, which may be null". A
  size used directly as a condition now tests non-emptiness, as
  `size() > 0` does.

- **Stone: std::as_bytes** (STN-41). `auto bytes = std::as_bytes(data);`
  of a std::span was "calls 'std::as_bytes<...>' with no definition". It
  is now trusted: the read-only byte view borrows what the span borrows,
  with the same lifetime and invalidation. std::as_writable_bytes stays
  untrusted.

- **Stone: std::experimental::source_location** (STN-215).
  `unsigned line(Location at = Location::current())` with the Library
  Fundamentals TS type was "parameter 'at' has type Location (field
  '_M_file' of std::experimental::source_location has type const char *)".
  Where the library provides it, it is now allowed as std::source_location
  is: by value or const reference, current() as a default argument, line()
  and column() as numbers, file_name() and function_name() as terminated
  text that borrows the object. current() with explicit arguments is
  rejected.

- **Stone: the intersection of two std::filesystem::perms** (STN-174).
  `(mask & perms::owner_read) != perms::none` was "calls
  'std::filesystem::operator&' with no definition". The built-in trust has
  `std::filesystem::operator&(perms,perms)`, which reads two enum values
  and no file system state. Another operator& of the same name is not
  covered.

- **Stone: a bounded std::counted_iterator** (STN-35).
  `std::counted_iterator it(values.begin(), 3); while (it !=
  std::default_sentinel) { sum += *it; ++it; }` was "calls
  'std::counted_iterator<...>::counted_iterator' with no definition". A
  local counted_iterator may now follow a local std::vector or std::list
  with a known number of elements from braces. It starts at begin() or
  cbegin(), optionally moved by a constant, with a count that fits. A
  dereference needs an element left. A loop against std::default_sentinel
  may advance once per iteration. Other uses of the iterator, or of its
  container in that block, are "bounded std::counted_iterator ...".

- **Stone and Silver: `__func__` as text** (STN-170, SLV-45). `std::cout <<
  __func__` was "inserts a value of type const char * into std::cout", and
  `const char* label = (__func__);` was "unsupported cast:
  ArrayToPointerDecay". `__func__` is now a terminated C string with static
  storage. Silver gives each function its own array, the name followed by
  a NUL.

- **Stone and Silver: the name of a std::type_index** (STN-212, SLV-45).
  `std::cout << std::type_index(typeid(double)).name();` was "inserts a
  value of type const char *", and `const char* text =
  std::type_index{typeid(x)}.name();` was "expression of type const
  std::type_index". A temporary std::type_index made directly from a typeid
  expression may now give its name(), text that outlives the index. Its
  constructor and name() are trusted. Silver evaluates a potentially
  evaluated typeid operand once and reports the text as
  `std::type_index name of size <= N`. A stored index stays rejected.

- **Stone and Silver: a conditional choice of output** (STN-170, SLV-138).
  `ready ? std::cout << "count " << count : std::cout << "pending";` and
  `ok ? (std::cout << 'y') : (std::cerr << 'n');` were "expression of type
  basic_ostream<char, std::char_traits<char>> (ConditionalOperator)". Each
  branch is now checked as an insertion chain of its own, on a standard
  stream or a std::ostream& parameter, and only the chosen one runs. Silver
  evaluates the condition once and runs the chosen chain. Keeping or
  passing on the stream the expression gives stays rejected.

- **Bronze and Silver: output in comma statements and for steps** (BRZ-2,
  SLV-138, SLV-108). `std::cout << a, std::cout << (n = x);` and an
  insertion as the step of a for loop were Stone, but Bronze gave "flow not
  computed: call of 'std::basic_ostream<char>::operator<<' changes an
  object that is not a known place". Bronze now gives each insertion chain
  its effect on the stream before the next operand. Silver translates an
  insertion chain or a conditional insertion in a discarded comma
  statement, in order, and as a for step, which runs on fallthrough and
  continue and not on break; it was "cannot translate to C: call to
  trusted member function 'std::basic_ostream<char>::operator<<'". An
  overloaded comma is still a call.

- **Stone and Silver: a flag update in a literal separator** (STN-20,
  STN-170, SLV-108). `std::cout << (first ? (first = false, ":") : "|")`
  was "inserts a value of type const char *". A standard narrow stream or a
  std::ostream& parameter may now receive such a separator: the condition
  reads a bool, one arm assigns false, true, 0 or 1 to a local bool or bool
  value parameter with a built-in comma before its literal, and both arms
  end in string literals. Not in a try block, and not for a captured or
  borrowed flag ("side effect in a literal separator").

- **Stone: a local char array as a separator** (STN-170). `char
  tag[]{0, ':', 0}; std::cout << tag;` was "inserts a value of type const
  char *". A local plain char array with a braced list of character and
  integer literals, whose last byte is zero, may now be inserted directly.
  It may also be read at a constant index and assigned at a constant index
  before the last byte; `*tag` is `tag[0]`. Captures and escaping aliases
  stay rejected.

- **Stone: a literal suffix chosen by a bool** (STN-170, STN-39).
  `std::cout << ("+42" + hide)`, `std::puts("." + skip)` and the same as a
  `%s` argument, with a bool hide or skip, were "inserts a value of type
  const char *", "'puts' of a C string whose text is not known to end" and
  "argument 2 of 'printf' has type const char *". A nonempty ordinary
  literal plus a bool points into the same literal, at most to its
  terminating zero, and is now allowed at the output. An integer offset, a
  user conversion, a further step and keeping the pointer stay rejected.

- **Stone: std::min of string literals by their first character**
  (STN-170). `std::cout << std::min({"peach", "fig", "plum"}, [](const
  char* a, const char* b) { return *a < *b; });` was "inserts a value of
  type const char *". The initializer_list overload with exactly this
  comparator over a nonempty list of ordinary literals now gives a pointer
  to static text; the verdict names `strict weak order 'lambda at line N'`.
  The reference-returning overload stays rejected.

- **Stone and Bronze: output on a temporary std::ofstream** (STN-170,
  BRZ-2). `std::ofstream{"sample.log"}.put(value);` was "expression of type
  __ostream_type (CXXMemberCallExpr)", and `std::ofstream("sample.log");`
  was "expression of type std::ofstream (CXXFunctionalCastExpr)". A
  temporary std::ofstream, default-constructed or opened on an ordinary
  literal path in the default mode, may now be discarded in the same
  statement, alone, after one put(c), or after insertions of arithmetic
  values and string literals. The verdict carries `output std::ofstream`.
  Opening and writing may fail; no successful write is assumed. Bronze
  records the output as an external effect that reads its arguments.

- **Stone, Bronze and Silver: std::random_device** (STN-171, STN-21,
  BRZ-2, SLV-152). `return std::random_device{}();` was "expression of type
  std::random_device (MaterializeTemporaryExpr)", `rd.entropy()` on a local
  device was "expression of type const std::random_device", and
  `std::random_device source("default");` was "'source' borrows a temporary
  ... '"default"'".
  - A default-constructed temporary device drawn at once is one input
    effect, and its result may seed an engine (STN-145).
  - entropy() of a local device is allowed, and a local device may take a
    string literal as its token.
  - Both carry `input std::random_device`. In Bronze the result of a draw
    depends on no parameter and keeps the input assumption.
  - Silver gives each draw an arbitrary unsigned int; two draws may differ.
    entropy() is a double from 0 to the number of bits of unsigned int.
  - A token that is not a literal, and a draw in an expression with
    another side effect, stay rejected.

- **Stone and Silver: an empty std::array without initialiser** (STN-15,
  SLV-79). `std::array<unsigned, 0> codes;` was "local variable 'codes' is
  not initialized". A std::array of zero elements has nothing to
  initialise ([array.zero]). Reading an element is still rejected, or is a
  failed precondition in Silver (`std::array::front`: !empty()).

- **Stone: a local std::regex and std::smatch** (STN-171).
  `std::regex pattern("a(b)(cd)"); return pattern.mark_count();` was "local
  variable 'pattern' has type std::regex (template argument
  std::regex_traits<char> of std::basic_regex<char> is not a value type
  ...)".
  - A local std::regex may be default-constructed or built from an ordinary
    literal with the default syntax, when the pattern is ASCII letters and
    digits with balanced, unnested groups. mark_count() is allowed. The
    verdict carries `input std::locale` and `throws std::regex_error`.
  - In a straight-line function, std::regex_search or std::regex_match may
    fill a local std::smatch from a const local std::string made from a
    literal. ready(), empty(), size(), prefix(), suffix(), a submatch at a
    literal index and str() as an owning string may be read; each match
    borrows the source string. No match is assumed.
  - Copies of the regex, other patterns or flags, and results that escape
    stay rejected.

- **Stone and Bronze: the fields of a local std::tm** (STN-14, BRZ-2,
  BRZ-7). `const std::tm stamp{}; return stamp.tm_hour;` was "local
  variable 'stamp' has type const std::tm (field 'tm_zone' of tm has type
  const char *)". A local std::tm initialised with empty braces may now be
  used for direct reads and plain assignments of its standard int fields
  (tm_sec to tm_isdst). Bronze follows each field on its own, the empty
  braces read no input, and they are not reported as having no effect when
  a standard field is used. Copies, aliases, the pointer fields and the
  time conversion functions stay rejected.

- **Stone and Bronze: a local std::stacktrace** (STN-171, BRZ-2).
  `const auto trace = std::stacktrace::current(); return trace.size();` was
  "local variable 'trace' has type const basic_stacktrace<...> (... is not
  a trusted type ...)". Where available, a local std::stacktrace may be
  default-constructed or made by current() (`input
  std::stacktrace::current`). size(), empty(), and an entry from `at(k)`
  with a literal k (`throws std::out_of_range`) or the const reference of
  a range-for, read as bool or by source_line(), are allowed. Bronze
  follows such entries in a range-for. A change of the trace and escaping
  entries or iterators stay rejected.

- **Stone: identical branches of a feature test** (STN-131).
  `#if __cpp_lib_x` / `return x ^ 3;` / `#else` / `return x ^ 3;` /
  `#endif` in a function body was "is written in code under a condition on
  __cpp_lib_x". A test of one `__cpp_` macro whose two arms hold the same
  single-line return of an integer expression (literals, local integers,
  built-in operators, no assignment) now gives the same tokens either way
  and is checked as usual. Other directives, macros, calls and other
  macro names stay rejected.

- **Stone: element loans across a swap of local vectors** (STN-95,
  SLV-177, BRZ-3). `auto i = std::next(left.begin()); int& a =
  left.front(); left.swap(right); return *i ^ a;` was "changes 'left'
  while 'i' borrows 'left[*]'". After a member swap of two distinct local
  vectors of arithmetic elements (not bool), a reference from front() or
  back(), or a saved begin() iterator (also moved by a constant std::next)
  that is only dereferenced, now follows its element to the other vector,
  with that vector's changes and lifetime. The end position and other loans
  are checked as before. Silver does not translate such a swap ("vector
  swap with a saved element"), and Bronze gives "flow not computed".

- **Bronze: `*a` of a local array is `a[0]`** (BRZ-2). `char a[]{0, 0}; *a
  = x; return a[0];` was "flow not computed: assignment to something that
  is not a known place". A direct dereference of a nonempty local array of
  fixed size now names its first element, for reads and writes.

- **Silver: an unreachable diagnostic output** (SLV-70). Under
  `PORK_PRE(level <= 40)`, `if (level <= 40) return level;
  std::puts("level too high"); return 0;` was "not silver (model limit):
  line N is never reached in the proof". A discarded output call of
  STN-170 with constant
  arguments (literal text, a checked literal format, a standard stream,
  scalar literals or constexpr values that fit) now counts as a constant
  return does: the warning `this statement is never reached (dead code)`.
  Output of a variable, or a call of the program's code, still makes the
  function not Silver.

### Changes to the output

- **std::system** (STN-23). Its rejection was "calls 'system' with no
  definition in the analysed sources (trust it with 'std::system' in a
  trust file)". It now gives the effects instead of suggesting a trust
  entry: "(a null argument queries command processor availability, other
  arguments may execute external commands)".

- **Bronze: fewer "has no effect" warnings for outputs** (BRZ-7, BRZ-8).
  `out = 0; out = next_value(4);` with an `int&` parameter gave "warning:
  the assignment to 'out' has no effect", although a caller that catches an
  exception from the call can see the first store. A store to an output, a
  field or `*this` is no longer reported when a call that may throw (a
  function of the program without noexcept, std::make_unique) comes before
  the next overwrite. The verdict and the flow are unchanged.

### Documentation

- **New help entries**, named by the rejections they explain:
  HLP-FILE-1 (`FILE*` from std::fopen; use file streams), HLP-STRSTREAM-1
  (std::strstream; use the string streams), HLP-LOCALE-1 (std::setlocale;
  set the locale once in main), HLP-MBSTATE-1 (std::mbstate_t; decode UTF-8
  over a std::string_view), HLP-STREAMBUF-1 (a class derived from
  std::streambuf; take a std::ostream& parameter), HLP-VOID-1 (`void*`, as
  for std::qsort and std::malloc; use the typed counterparts),
  HLP-VOLATILE-1 (a volatile object; return the result, or std::atomic
  outside Stone code) and HLP-FENV-1 (the `<cfenv>` functions; check the
  operands or std::isfinite of the result).

- **docs/reasons.md**: a section on a missing definition and the trust
  name pork suggests: what to check before adding a trust line.

- **Why some forms stay rejected**: spec/1_stone.txt now explains, with
  corpus cases, a std::vector of std::thread joined at the end (STN-169),
  direct lock(), try_lock() and unlock() calls (STN-238), the program's
  monetary facets (STN-7) and a std::ostringstream field (STN-230).

## 0.20.0

### Changes that may change a verdict or stop a run

- **Stone: a std::ranges algorithm writes through a span** (STN-117).
  `std::ranges::fill(s, p)`, `std::ranges::replace(s, nullptr, p)` and
  `std::ranges::replace_if(s, pred, p)` with s a `std::span<int*>` and p
  the address of a local were Stone, though the caller's elements then
  point to the local after the function returns. The iterator form
  (`std::ranges::fill(s.begin(), s.end(), p)`) was already rejected. A
  view given as a range by reference to a std function or a std::ranges
  algorithm now gives the elements it refers to what the value holds, as
  the iterator form does.

- **Stone: a std::ranges algorithm on a span borrows no value argument**
  (STN-117). `std::ranges::fill(s, 1)`, `std::ranges::replace(s, 0, 1)`
  and `std::ranges::replace_if(s, pred, 1)` with s a std::span made s
  "borrow a temporary". `auto e = std::ranges::fill(v, 3)` and
  `auto e = std::ranges::fill(v.begin(), v.end(), 3)` did the same for e.
  The span keeps what it refers to, and the result of std::ranges::fill
  is a position in its range (summaries/std.txt).

- **Stone: std::fill of a pointer into elements of pointer type**
  (STN-117). `std::fill(v.begin(), v.end(), &x)` and
  `std::fill_n(s.begin(), 1, p)`, with v a `std::vector<int*>&` or s a
  `std::span<int*>` parameter and x a local (p = &x), were Stone. The
  pointer value was taken as an iterator to int, so the loan of x was
  lost, and the caller's elements then pointed to x after it was gone. A
  value of the element's own type is now a value.

- **Stone: a comparator or predicate over pointer elements** (STN-117).
  `std::sort(s.begin(), s.end(), [&k](int* a, int* b) { … })`,
  `std::ranges::sort(v, …)`, `std::stable_sort` and
  `std::replace_if(…, [&k](int* a) { … }, nullptr)` over elements of type
  int* with a lambda that captures a local by reference were "may store a
  loan of 'k'". These algorithms never store the callable in an element.
  A callable whose calls give no loans, std::identity, std's comparison
  objects and nullptr now add nothing to the elements. The std::ranges
  iterator forms (`std::ranges::sort(s.begin(), s.end())`) are treated
  as the free functions are.

- **Stone: std::fill of a pointer the caller gave** (STN-117).
  `std::fill(v.begin(), v.end(), p)`, `std::ranges::fill(v, p)`,
  `std::fill_n` and `std::replace` with v a `std::vector<int*>&` (or a
  span) and p an int* parameter were refused ("changes 'p[*]'", "may
  store a loan of 'p[*]'"). An algorithm that only copies elements assigns
  copies of p. It writes neither through p nor through what the old
  elements point to.

- **Stone and Silver: the exceptions of the vocabulary types** (STN-175,
  SLV-43). A handler for std::bad_optional_access, std::bad_variant_access,
  std::bad_expected_access<E>, std::bad_any_cast or std::bad_cast was
  rejected; they are now allowed. In Silver, std::optional::value() and
  std::get of a variant now throw, as [optional.observe] and [variant.get]
  say, so an enclosing handler catches them; their findings read
  `std::optional::value throws std::bad_optional_access: !has_value()` and
  `std::get throws std::bad_variant_access: !holds_alternative` (they were
  preconditions). operator* keeps its precondition.
- **Stone and Silver: a reference to what emplace returns** (STN-59).
  `auto& r = o.emplace(4);` of a std::optional, std::variant or
  std::expected was "local reference 'r' may refer to more than one
  object". It now borrows the object, and a later change of the object ends
  the loan; Silver binds it to the new value.

- **Stone: two C arrays in one std call** (STN-191).
  `std::includes(c, c + 4, d, d + 3)` and `std::set_union(c, c + 4, d,
  d + 3, o.begin())` over two built-in arrays were "unsupported cast:
  ArrayToPointerDecay", while one C array and a vector were accepted.
  One range of each of two distinct arrays now counts as the arrays'
  positions. Two ranges of the same array, an array reached through a
  reference, an output into a C array and a reversed range are still
  refused; a returned position into either array is still the loan
  model's.

- **Stone: `std::not_fn(f)` as a predicate** (STN-262).
  `std::partition(b, e, std::not_fn(odd))` with a function `odd` that
  reads its parameters was "expression of type _Not_fn<...>". It is now
  allowed as the predicate argument of a std function or a std::ranges
  algorithm, and odd is a callee as when given directly. Not as a
  comparator (the negation of a strict weak ordering is none), nor as
  the equivalence predicate of unique, unique_copy, is_permutation or
  list::unique, not in a
  local, not of a lambda, and not with an execution policy.

- **Silver: a std::visit instance for an alternative the variant never
  holds is not required to be reached** (SLV-70). `std::visit([](auto a)
  { return int(a) * 10; }, v)` over a local `std::variant<int, long>`
  holding an int was "line 4 is never reached in the proof", from the
  instance for long that [variant.visit] makes the compiler generate.
  Without bounds, an instance the proof never enters is now left out; an
  instance it enters keeps every statement's check.

- **Stone: list::splice and forward_list::splice_after from an iterator
  of the other list** (STN-74). `c.splice(c.begin(), d, d.begin())` and the
  range form were refused as "operands 'd' and 'd[*]' ... may be the same
  object", though [list.ops] requires those iterators to point into d.
  summaries/std.txt now gives them that role (positionIn).

- **Stone: std::merge, inplace_merge, is_heap and is_heap_until with an
  execution policy** (STN-204). They were refused for any policy but seq.
  The comparison is now checked like the function of std::for_each with a
  policy: a lambda or a function name, not mutable, writing nothing it
  shares, calling nothing with shared state or I/O; the elements are objects
  of their own. Without a comparison, only scalar elements are allowed.

- **Silver: the heap operations** (SLV-206). make_heap, push_heap,
  pop_heap, sort_heap and is_heap over scalars, with operator<, std::less
  or std::greater, are translated by their postconditions: the range
  becomes any permutation that is a heap (or sorted, for sort_heap), so
  the layout the standard leaves open is not fixed. Their preconditions
  are checked: a heap before pop_heap and sort_heap, a nonempty range.

- **Silver: == and != of sequences** (SLV-207). `c == std::vector<int>{1,
  2, 3, 4}` had "no contract for 'std::operator=='". Two std::vector,
  inplace_vector, deque or list of one type now compare by size and
  elements in order.

- **Silver: partial_sort, nth_element and is_sorted** (SLV-208). Over
  scalars with operator<, std::less or std::greater they are translated by
  their postconditions, as the heap operations: the sorted head of
  partial_sort and the element at nth are proved, the order the standard
  leaves open is not.

- **Silver: std::lower_bound and std::upper_bound** (SLV-209). Over a
  vector (or other sequence) of numbers without a comparator they give the
  first position where the test flips, after checking that the range is
  partitioned (not necessarily sorted) as [alg.binary.search] requires.

- **Silver: min_element and max_element with a comparator** (SLV-210).
  A lambda or function object of the program is called as for std::sort and
  checked to be a strict weak ordering, also over class elements;
  std::less and std::greater over numbers work as the built-in order. The
  first of equivalent extremes is returned.

- **Silver: find and count over class elements** (SLV-211), compared with
  the program's operator== (defaulted field by field, or its own, called).
- **Silver: NAN and quiet_NaN()** (SLV-212) are NaN values instead of calls
  without a contract, so claims about -0.0, 0.0 and NaN data can be proved.

- **Silver: adjacent_find and std::equal** (SLV-213) over vector (and other
  sequence) iterators, with == or a predicate of the program; the form of
  std::equal without last2 checks that the second range is long enough.

- **Silver: `[](T a, T b) { return a + b; }` in std::reduce is std::plus**
  (SLV-214), so the most common reduction lambda over ints is proved with
  the bounds of its sum. An operation whose laws are not shown is now
  reported as not supported instead of as an error.

- **Silver: next_permutation, prev_permutation and is_permutation**
  (SLV-215) over vectors (and other sequences) of integers without a
  comparator: the next or previous order and its bool, and whether two
  ranges hold the same elements.

- **Stone: std::lower_bound and std::upper_bound accept a non-strict
  comparator** (STN-177). [alg.binary.search] asks them only for a
  partitioned range; equal_range, binary_search and the std::ranges forms
  still refuse it, and their reason now cites [alg.binary.search].

- **Silver: std::advance on a std::array iterator** (SLV-216) is `it += n`,
  so a run-time step is checked to stay in [begin(), end()] instead of being
  "not supported".

- **Silver: std::fill_n and std::copy_n over arrays** (SLV-217): with a
  std::array or built-in array position and a run-time count or offset,
  Silver checks that the n places exist instead of "not supported".

- **Silver: std::copy between arrays** (SLV-218): from positions in a
  std::array or built-in array into another std::array with a run-time
  offset, Silver checks that the destination holds the range.

- **Silver: std::equal, std::swap_ranges and std::iter_swap over arrays**
  (SLV-219): with run-time offsets into std::arrays or built-in arrays,
  Silver checks the reach instead of "not supported".

- **Silver: std::copy_backward and std::reverse_copy between arrays**
  (SLV-220): with a run-time destination in a std::array, Silver checks
  that it holds the range.

- **Silver: replace_copy, remove_copy and rotate_copy between arrays**
  (SLV-222, also the _if forms): with a run-time destination in a
  std::array, Silver checks that it has room instead of "not supported".

- **Silver: an SMT solver's error is visible** (SLV-221): when pork picked
  bitwuzla or z3 itself and it failed with an error, the SAT answer that
  follows now says so in the verdict ("z3 gave ERROR (...); proved with SAT
  (minisat)"). An SMT solver chosen with --silver-solver is no longer
  retried with minisat after a crash: its error is the answer.

- **Silver: the modifying algorithms over arrays** (SLV-223): std::move,
  std::copy_if, std::replace(_if), std::remove(_if), std::unique and
  std::rotate over std::arrays or built-in arrays with integer elements are
  translated instead of "not supported".

- **Silver: replace, remove, unique and rotate over vectors and deques**
  (SLV-224), and std::move of a range, which now names itself in its
  checks.

- **Stone: the filtering copies into a shorter array** (STN-191):
  copy_if, remove_copy, remove_copy_if and unique_copy write only the kept
  elements, so a constant destination shorter than the source is no longer
  refused; Silver checks the room. copy and copy_n are refused as before.

- **Silver: copy_if, copy_backward, move_backward and swap_ranges over
  vectors and deques** (SLV-225), with their results.

- **Silver: the results of remove, remove_if, unique and rotate over
  vectors and deques** (SLV-226).

- **Silver: std::ranges::fill and std::ranges::reverse** (SLV-227), over a
  whole vector, deque, array or span or a pair of iterators.

- **Silver: std::ranges::replace, replace_if, remove, remove_if, unique and
  rotate** (SLV-228), over a whole vector, deque or span or a pair of
  iterators.

- **Silver: std::ranges::copy_if and std::ranges::copy_backward** (SLV-229),
  and copy_if, remove_copy_if and unique_copy from a deque or span, into a
  deque, or through std::back_inserter (SLV-230).

- **Silver: std::ranges::swap_ranges** (SLV-231), which swaps as many
  elements as the shorter range has.

- **Stone: the results of swap_ranges** (STN-62): std::ranges::swap_ranges'
  {in1, in2} borrows each range on its own, and std::swap_ranges' result
  the second range, so comparing them with their own range's end is Stone.

### Stone and Silver
- **Stone and Silver: std::visit over more than one variant** (STN-40,
  SLV-25). `std::visit(f, v, w)` was "std::visit with more than one
  variant". With a lambda (or a local lambda variable), each combination of
  alternatives is now a call, checked in Stone and translated in Silver.
  Up to 64 combinations; an overload set still takes one variant only.

- **Stone: std::any_cast of a pointer** (STN-4). `std::any_cast<int>(&a)`
  was "calls std::any_cast with a pointer". It is now a pointer that may be
  null, as std::get_if: it is read only after a test, and its loan of a
  ends when a changes.

- **Silver: std::inplace_merge** (SLV-205). inplace_merge(first, middle,
  last[, comp]) over a std::vector, a std::array or an array is translated
  as a stable sort of the range, after checking that both halves are
  sorted and that middle lies in the range. Before, it was "not translated
  yet".

- **Stone: std::ranges::begin and std::ranges::end read a container
  inside an expression** (STN-78). `assert(r != std::ranges::end(c));` on
  a non-const std container or built-in array was rejected as a call that
  "modifies its arguments", though `assert(r != c.end());` was accepted.
  std::ranges::begin, end, cbegin, cend, rbegin, rend, crbegin and crend of
  a std class or a built-in array now read it, as `c.end()`; the free
  forms are in the std summary. On a class of the program they still call
  its own begin()/end().

- **Stone: the difference of two iterators reads them** (STN-74,
  STN-123). `assert(r - c.begin() == 2);` on a non-const vector was a side
  effect of c.begin(), though `assert(r == c.begin() + 2);` was accepted,
  and `r - c.begin()` with `const auto r` was "may copy it or write through
  it". A std operator- that gives an integer now only reads both
  iterators, as a comparison does, and so does `it <= v.end()` through
  operator<=>. The loan model still requires both to point into the same
  object.

- **Stone: std::lexicographical_compare_three_way** (STN-77). It was
  "no definition in the analysed sources", and with a trust file its
  iterator arguments had no roles. It is now in the built-in std trust and
  reads its two ranges as std::lexicographical_compare does. Silver does
  not translate it yet.

- **Stone: the partition algorithms** (STN-77, STN-87). std::is_partitioned
  and std::partition_copy were "no definition in the analysed sources" or
  had no iterator roles, and the std::ranges forms of partition,
  stable_partition, is_partitioned, partition_copy and partition_point
  were not trusted. They are now in the built-in std trust:
  is_partitioned reads its range, partition_copy reads its range and
  writes each output as far as the range, and std::ranges::partition and
  stable_partition return a subrange that borrows the range.

- **Stone: std::minmax and std::ranges::min, max, clamp and
  lexicographical_compare** (STN-23, STN-77). They were "no definition in
  the analysed sources" under the built-in std trust, though std::min,
  std::max, std::clamp and std::lexicographical_compare were trusted. They
  are now trusted as those are; a result reference still borrows its
  arguments, and the iterator form of std::ranges::lexicographical_compare
  has the roles of the std:: one. Silver does not translate them yet.

- **Stone: the members of a std::ranges algorithm's result** (STN-62).
  `auto r = std::ranges::copy(c, o.begin()); r.out == o.begin() + 4` was
  "compares 'c[*]' with 'o[*]', which are not known to be the same
  object": every member of the in_out_result borrowed every range. The
  results of the std::ranges copy, move, transform, merge, set
  operations, remove_copy, replace_copy, reverse_copy, rotate_copy,
  unique_copy, copy_n and swap_ranges now give each member the loans of
  the range or output it is a position in (`resultInEach`, as for
  std::mismatch), so `r.out` compares with positions of the output and a
  change of the output while `r.out` is used is still rejected.

- **Stone: a local holding std::minmax(a, b), and the members of
  std::minmax_element over arrays** (STN-39). `const auto r =
  std::minmax(a, b);` (also std::ranges::minmax) was "template argument
  const int & ... is not a value type"; it is now a loan value with the
  loans of a and b, so a temporary argument is still rejected. `*r.first`
  of std::minmax_element over a std::array or a built-in array known not
  to be empty was "may be null"; it is an element now, as min_element's
  result is. The flow is not computed for such a local.

- **Stone: a position std::find returns over pointers may be dereferenced**
  (STN-39, STN-77). `assert(r != a.end()); return *r;` after
  `std::find(a.begin(), a.end(), x)` on a std::array was "dereferences
  'r', which may be null or one past the end", while the same with a
  std::vector is Stone. A position a std algorithm returns in a range of
  pointers (std::find, lower_bound, remove ..., also the std::ranges form)
  is now treated as a class iterator's: it is null only when the range's
  first may be (a std::array<T, 0>), and whether it is the end is
  Silver's. A note at the dereference says so: `the position a std
  algorithm returned may be the end of its range: Stone leaves that to
  Silver`. Silver does not translate pointer iterators yet, so these
  functions stay Stone.

- **Stone: raw-storage algorithms are rejected with a named reason**
  (STN-263). std::uninitialized_*, destroy, destroy_n, destroy_at and
  construct_at (std and std::ranges) were "the iterator arguments ... have
  no roles in summaries/std.txt" or "no definition in the analysed
  sources (trust it ...)". They stay rejected, since trusting them would
  need a model of object lifetimes, and the reason now says so and points
  to a container (std::vector, std::optional).

- **Stone: the middle position of partial_sort, nth_element,
  inplace_merge and rotate over a built-in array, std::ranges::next, and
  std::ranges::is_sorted_until** (STN-191, STN-39).
  `std::partial_sort(c, c + 2, c + 4)` and `std::nth_element(c,
  std::next(c, 2), std::end(c))` on an int[N] were "unsupported cast:
  ArrayToPointerDecay": three positions of one array, first <= middle <=
  last with constant offsets, are now taken as the range with its middle.
  std::ranges::next (also with a bound, which must be in the same range)
  and std::ranges::is_sorted_until are in the built-in trust. A middle
  with a variable offset stays rejected.

- **Stone: a moved-from std::optional may be tested and re-initialised**
  (STN-101). After `o = std::move(p)`, `p.has_value()`, `if (p)`,
  `p.reset()` and `p.emplace(...)` were "'p' is used after std::move(p)".
  A moved-from optional keeps whether it has a value, so the test is
  allowed, and reset() and emplace() make p definite again, as an
  assignment does. Reading the value (`*p`, `p->m`, `p.value()`,
  `value_or`) is still rejected.

- **Stone: std::equal over two ranges of one object** (STN-77).
  `std::equal(a.begin(), a.begin() + 2, a.begin() + 2)` with non-const
  iterators was "iterator arguments 1 and 3 of 'std::equal' may point into
  the same object ... The algorithm may write through one of them", though
  std::equal writes nothing; std::mismatch was already accepted. std::equal
  and std::ranges::equal now read their ranges in the std summary.
  std::swap_ranges, which writes both, is unchanged.

- **Silver via PORK_EQUIVALENT, behind `--silver-via-equivalent`** (DIA-8).
  A replacement whose own Silver proof holds only up to a size bound (a
  round that reads 16 elements, say) is `silver (via PORK_EQUIVALENT(ref))`
  for every length when its loops equal the reference's by induction over
  rounds, the reference is Silver for every length, and separate loop-free
  queries prove its start, its rounds and its loop control free of
  run-time errors. Otherwise its own proof decides, and when a round has an
  error for some accumulator a note says so. The summary counts these
  functions, --verdicts-out has `silver_via`, and a receipt has a `via`
  line that the reading program checks. The function's own proof still
  runs; skipping it is not part of this change.

  line that the reading program checks. A replacement that nothing else
  calls and whose Gold is not asked for skips its own proof when the named
  form holds; that proof runs only when it does not (on the Silver
  corpus file of the rule, 40 s became 21 s).

- **Stone: the end pointer as a bound of a std::ranges algorithm** (STN-39).
  `std::ranges::fold_left(v.data(), v.data() + v.size(), 0, f)` and
  `std::ranges::for_each(v.data() + v.size(), v.data() + v.size(), f)` were
  "the end pointer ... may be one past the end", although the std functions
  of the same name took it. A std::ranges algorithm object now counts as the
  function it names. The end pointer elsewhere in the call stays rejected.

- **Stone: std::ranges::contains with iterators** (STN-77).
  `std::ranges::contains(v.begin() + 1, v.end(), 5)` was "the iterator
  arguments of 'std::ranges::contains' have no roles". The pair is now one
  read-only interval, as for std::ranges::count: the iterators must be in
  the same object, and the bool result borrows nothing.

- **Stone: a port argument the callee never uses** (STN-54) no longer
  makes the call a side effect, so `high(g) + low(g)` is Stone when both
  ignore g.

- **Stone: a mutable generator in std::generate and std::generate_n**
  (STN-20, STN-40). `std::generate(b, e, [n = 0]() mutable { return n++; })`
  was refused as a mutable lambda. A lambda written directly as the last
  argument of std::generate or std::generate_n may now be mutable if it
  captures at least one variable, each by copy and of a value type that
  borrows nothing. Execution policies, the ranges forms and stored
  closures are still refused. std::generate_n's output reaches as far as
  its count, and its result is a position in the output.

- **Stone: the results of std::equal_range** (STN-87, STN-123). Both
  iterators of std::equal_range and the ends of the
  std::ranges::equal_range subrange borrow the input range; the value
  searched for lends nothing. The two-pointer forms of std::distance and
  std::ranges::distance only read their arguments, as a pointer
  difference does.

- **Silver: std::begin, std::cbegin, std::end and std::cend on a
  sequence** (SLV-48) give the same positions as `c.begin()` and
  `c.end()` instead of "not supported".

- **Silver: an empty range at the end of data()** (SLV-131). The range from
  `c.data() + c.size()` to itself is empty even when c is not, and is no
  longer read as a range from the start.

- **Silver: the std::ranges folds** (SLV-95). fold_left, fold_right,
  fold_left_first, fold_right_last, fold_left_with_iter and
  fold_left_first_with_iter over a sequence, span or array consume the
  elements in order, with one arithmetic type and the operations of
  std::accumulate. A local result of the _with_iter forms is translated
  over sequence iterators only.

- **Silver: std::ranges::for_each and for_each_n** (SLV-157). With the
  default projection and a discarded result, std::ranges::for_each over a
  whole range or two positions applies the operation as std::for_each
  does. std::ranges::for_each_n over sequence iterators uses the
  nonnegative part of the count and checks the end of the range.

- **Silver: the partition queries** (SLV-95). std::partition and
  std::stable_partition take a predicate that is a lambda capturing values
  by copy, a function, or a const function object with scalar fields,
  over sequences, array ranges and spans. is_partitioned, partition_point
  and partition_copy are translated, and so are their ranges forms
  without projections.

- **Silver: the ordered set operations** (SLV-95). std::includes,
  set_intersection, set_union, set_difference and set_symmetric_difference
  check that both inputs are sorted under the same comparison, including
  a comparator of the program (SLV-203), and keep the elements the
  standard says each operation takes from runs of equivalent elements.
  The ranges forms are translated without projections.

- **Silver: projected searches** (SLV-48). std::ranges::find and its
  relatives take a field or lambda projection, a named function or a
  const function object as predicate, and iterator pairs as well as whole
  ranges. find_last, find_last_if and find_last_if_not give the subrange
  from the last match.

- **Silver: min, max, minmax and clamp** (SLV-95) compare with the
  element's own order or the given comparator, checked as in SLV-203. Of
  equivalent elements the first wins, except for the maximum of minmax,
  which is the last. A braced list or a whole range must be nonempty, and
  clamp's upper bound shall not precede its lower one.

- **Silver: sorting class elements and with a lambda projection**
  (SLV-202, SLV-203). std::ranges::sort and stable_sort with a captureless
  lambda projection returning an integer compare the projected keys. A
  trivially copyable class ordered by its own operator< or operator<=> is
  sorted with that operator, which is checked to be a strict weak
  ordering.

- **Silver: associative container results and sequence edits** (SLV-58,
  SLV-84). The iterator of an insert's result, find on a multiset or
  multimap (any of the equivalent keys), erase at an iterator of an
  unordered container and distance over an ordered one are translated.
  So are insert(pos, count, value) and assign from a braced list on
  vector, deque and list, list::remove_if and list::sort.

- **Silver: the numeric operations** (SLV-95, SLV-112, SLV-171,
  SLV-175). std::gcd and std::lcm check that both magnitudes and the
  result fit the common type. std::midpoint of finite doubles and of two
  positions in one std::array is translated. partial_sum,
  adjacent_difference, inclusive_scan and exclusive_scan may write in
  place. reduce and transform_reduce with std::minus or std::multiplies
  are checked in every order the standard allows.

- **Silver: lexicographical comparison** (SLV-95, SLV-60).
  std::lexicographical_compare and its ranges form, without a
  projection, compare two ranges of one non-bool integer element type
  over sequences, arrays and spans, with the default order, std::less,
  std::greater or a comparator of the program (SLV-203). A proper prefix
  precedes the longer range even with std::greater.
  std::lexicographical_compare_three_way takes the first nonzero
  comparison, then the lengths; its comparator returns
  std::strong_ordering or std::weak_ordering.

### Changes to the output

- **`--ai-output`**: a compact report for AI-assisted work. It shows
  each function below the requested level, folds identical reasons, keeps
  conditional proofs (a size bound, a restricted domain, assumptions)
  visible and counts assumptions by kind. Exit codes and JSON are
  unchanged; `[output]` in the TOML file sets the same options. See
  docs/reference.md and the README.

### Documentation

- **docs/loops.md**: which loop forms Silver proves, with the measured
  cost of 34 forms (`tools/loop_bench.py`).

## 0.19.0

Changes since 0.18.0.

### Changes that may change a verdict or stop a run

Several holes are closed, so code that was Stone or Silver in 0.18.0 may
now be refused. Three false Silver proofs are closed: a defaulted
comparison of two unnamed parameters, std::sort of floating-point
elements fixing the order of equivalent ones, and the exact count and
order of the calls find_if, any_of, all_of and none_of make. In Stone, a
std algorithm or a constant position that reaches past a std::array, the
position std::find returns read without a test, the second position of
std::mismatch after its range changes, a test against the end of another
object, std::ranges::begin and end of a string_view, std::next and
std::advance from the end, and one argument that holds a loan of a
container and of its element are now refused, and so are a predicate of
std::unique or std::is_permutation that is never an equivalence relation
and a middle or nth iterator of another range. In C, a dereference on
the branch where a bare pointer condition says null is refused; it was
Stone with a requirement on the caller. Read this section before
upgrading a project that is checked in a build.

- **Silver: a defaulted comparison of two unnamed parameters reads both**
  (SLV-2). With `friend bool operator==(const P&, const P&) = default;`,
  the C translation compared the first parameter with itself, so
  `assert(a == b)` was proved silver for any two values of P (a false
  proof). Each unnamed parameter is now named by its own place in the
  body too. A member `operator==(const P&) const = default` was not
  affected.

- **Silver: std::sort of floating-point elements no longer fixes the
  order of equivalent ones** (SLV-95). The model sorted stably, so a
  proof could rely on -0.0 staying before 0.0 (`assert(std::signbit(a[1]))`
  after sorting `{0.0, -0.0, ...}`), which libstdc++ breaks. Equivalent
  floating-point elements now come out in any order; integers keep the
  exact model.

- **Silver: the predicate of find_if, find_if_not, any_of, all_of and
  none_of is applied as the standard promises, no more** (SLV-48). The
  standard promises "at most last - first applications"
  ([alg.find], [alg.all.of], [alg.any.of], [alg.none.of]), and neither
  the order of the calls nor which element is tested first.
  - An exact count of the calls, which libstdc++ gives, is now a finding.
    So is a predicate that is unsafe on an element after the one that
    decides the answer, such as a division by zero there.
  - A predicate with a capture by reference (or of this, a pointer or a
    view) could prove an order no implementation must follow: `if (first
    < 0) first = x;` then `assert(first == 1)` was silver. Such
    predicates are now applied to any elements in any order, up to last -
    first times, and the result must be one the calls justify. A claim
    about the order is a finding.
  - The result, and a count up to last - first, are still proved.
    Predicates without state run in order, as before, at the same cost.
    count_if is exact, as before.

- **Stone: a std algorithm that reaches past a std::array** (STN-191,
  STN-39). A std::array's iterator is a pointer, and calls such as
  `std::fill_n(a.begin(), 5, 1)` on a `std::array<int, 4>`, `std::copy`
  into `b.begin() + 1` of an array too short for the input, `std::equal`
  and `std::swap_ranges` with a short second array,
  `std::iter_swap(a.end(), b.begin())`, `std::set_union` of two
  `std::array<int, 2>` into a `std::array<int, 3>`, and
  `std::for_each_n(c.begin(), 5, f)` on a `std::array<int, 4>` were
  Stone, while Silver does not translate the pointer. Where the count or
  range is a constant and the pointer's position is known, a reach past
  the array is now rejected (`calls std::fill_n so that it may reach 5
  positions from 'a.begin()', which has 4 elements from it on in its
  array of 4: past the array`).
  - The same holds for `std::begin` of a built-in array, `a.data()` and
    the std::ranges forms, and for std::merge, std::set_symmetric_difference
    and std::partition_copy, which have roles now (see below).
  - summaries/std.txt has the new modifiers reach, reachBack, reachCount
    and reachOne, reachSum (merge, set_union and set_symmetric_difference
    reach both input lengths together) and reachMin (set_intersection and
    the two-range `std::ranges::transform` reach the shorter one);
    set_difference reaches the first, each output of partition_copy its
    input, and for_each_n its count. The std::ranges forms and std::merge
    with std::execution::seq are covered too.
  - A std::span of static extent, and a std::span or
    std::ranges::subrange built in the argument from a whole array, from
    two known positions of one array, or (a span) from a pointer and a
    constant count, have that length as a range argument:
    `std::ranges::copy(std::ranges::subrange(a.begin(), a.end()),
    b.begin() + 1)` and the same with `std::span<int, 3>(a)` were Stone
    and are rejected the same way. A span of dynamic extent from
    elsewhere stays Silver's question.
  - Run-time counts and positions are unchanged: Silver's question.

- **Stone: a constant position at or past the end of a std::array**
  (STN-39, STN-191). `*(a.begin() + 3)` of a `std::array<int, 3>` read
  past it and was Stone. It is now rejected (`dereferences position 3 of
  a std::array of 3`), and so is `*std::next(a.begin(), 3)`. A constant
  step out of the array, `a.begin() + 5` or `std::next(a.begin(), 5)` of
  a `std::array<int, 3>`, was Stone and is rejected where it is written,
  and a local initialised past the last element is one past the end. A
  variable stepped with ++, += or std::advance is still Silver's
  question.

- **Stone: the position std::find returns in an array may be its end**
  (STN-77, STN-89). `*std::find(a, a + 4, 9)` on an `int a[4]`, or on a
  std::array, was Stone and reads one past the end when 9 is missing. The
  same held for std::lower_bound, std::upper_bound, std::remove and the
  other algorithms that return a position of [first, last] over
  pointers. Such a result is now an element only when the range's last
  is one; otherwise it needs a test first, `r != std::end(a)` (now
  understood for an owned array too) or `r != a.end()`. min_element and
  max_element return last only for an empty range ([alg.min.max]), so
  over known positions of one array with first before last
  (`*std::min_element(c, c + 4)` over an `int[4]`,
  `*std::max_element(c.begin(), c.end())` over a `std::array<int, 4>`),
  or a range argument of nonzero length in its type
  (`std::ranges::min_element(c)`), their result is still an element. An
  `assert(r != c.end())` does not narrow (STN-130).

- **Stone: in the result of `std::mismatch` and `std::ranges::mismatch`,
  the second position borrows the second range** (STN-62). Before, the
  whole result borrowed only the first, so changing the second range
  (`d.clear()`) and then reading through `r.second` (after a test against
  `c.end()`) was Stone, a use after free. Each member now borrows its own
  range: `r.first != c.end()` together with `r.second != d.end()` is
  Stone, and `r.second != c.end()` is rejected.

- **Stone: a test against an end of another object** (STN-89).
  `auto it = a.end(); return it == b.end() ? 0 : *it;` on two std::arrays
  (and the same with two std::string_views) was Stone and read one past
  the end: every end was taken as the model's null, whatever object it
  belongs to. A test against an end now says something only of a pointer
  whose loans are all into that end's object.

- **Stone: std::ranges::begin and end of a string_view** (STN-89).
  `auto it = std::ranges::begin(s); return *it;` on a `std::string_view`
  or a `std::initializer_list` that may be empty was Stone, and so was
  `*it` or `*(it - 1)` after `std::ranges::end(s)`. They are now rejected
  as `s.begin()` and `s.end()` are: begin may be null unless the view is
  known not to be empty, and end is one past the end.

- **Stone: std::next, std::prev and std::advance are the steps of an
  iterator that is a pointer** (STN-39). On std::array,
  std::string_view and std::initializer_list, std::next, std::prev and
  std::advance (and std::ranges::next, prev and advance) are the steps
  `it + n`, `it - n` and `it += n`. The step itself is now checked as
  `it + 1` is: `std::next(a.end())` and `std::advance(it, 1)` from the
  end were accepted and are refused. In turn `*std::next(a.begin())`,
  `*std::prev(a.end())` and `std::advance(it, 1); *it` are Stone as their
  operator forms are, and `it = std::next(it)` keeps an iterator one
  (STN-167).

- **Stone: one argument that holds a loan of a container and a loan into
  its elements** is refused at a call that can change the container
  through it (STN-62): `auto& e = w[0]; f(H{w, e});` with `struct H {
  std::vector<int>& a; int& e; }` was Stone, and f could append to w and
  then write the freed element. It is checked as two such arguments are.
  A const reference to the container, a callee that only reads, and a
  different container stay Stone.

- **C: a bare pointer as the condition is a null test** (STN-260). C
  compares a condition with 0 without a conversion to bool in the tree
  (C17 6.8.4.1; the operand of !, 6.5.3.3; of && and ||, 6.5.13, 6.5.14;
  the first operand of ?:, 6.5.15), so `if (!r.p) return 0; return
  r.p->n;` was refused (the test was not seen) and `if (!p)` on a
  parameter left a precondition. A pointer standing as the condition is
  now the test `p != 0`, as the PointerToBoolean conversion is in C++. A
  dereference on the branch where the test says null is refused, as in
  C++: `if (p) return 0; return p->n;` and `p || p->n > 0` were Stone
  with `requires non-null 'p'` and are now `dereferences 'p', which may
  be null`.

- **Stone: the predicate of std::unique, is_permutation and list::unique
  shall be an equivalence relation** (STN-177). `std::unique(b, e, lt)`
  with `lt` returning `a < b` was Stone, though [alg.unique] makes it
  undefined. A predicate that is never an equivalence relation (`<`, `>`,
  `<=`, `>=`, `!=` between the parameters, also negated as in
  `!(a == b)`, `false`, std::less, std::greater, std::less_equal,
  std::greater_equal, std::not_equal_to) is now rejected; any other
  predicate of the program is named as an assumption (`equivalence
  relation 'same'`). The same holds for unique_copy, the std::ranges
  forms and forward_list::unique.

- **Stone: the comparator form check reads any number of `!`** (STN-177).
  `std::sort` with a lambda `return !!(a <= b);` or `!(a != b)` was
  assumed a strict weak order, though `a <= b` and `a == b` are refused;
  likewise unique's `!!(a < b)`. Each `!` now negates the comparison, and
  the result is checked as the plain form is.

- **Stone: a middle or nth iterator must point into its range**
  (STN-87). `std::ranges::rotate(v, w.begin())`,
  `std::ranges::nth_element(v, w.begin())` and the like were Stone,
  though an iterator outside the range is undefined. A position argument
  that summaries/std.txt marks positionIn is now checked against its
  range argument (for a std::span, what it holds). Rows of a container
  of containers (`m[0]`, `m[1].begin()`) and a local std::ranges::subrange
  are not told apart, and are rejected.

### C

- **An array of observing pointers in a struct of C** (STN-260, SLV-201).
  A field `const T *p[N]` was refused as "an array of pointers (not
  yet)". Its elements are now one place p[*] of the struct: a read
  through `r.p[k]` needs every element known non-null, by a braced
  initializer that gives them all, or by the caller (`requires non-empty
  'r.p[*]'`); a test of one element does not count.
  - A caller meets that requirement only with a place p[*] known
    non-null, or one from its own entry, which it then requires in turn.
    A null element in a local, a compound literal or a call's result
    passed by value is refused at the call, and the elements of an array
    of structs or of a container may be null (`struct Pair v[1] =
    {{{NULL, &i}, 1}}; first(v[0]);` is refused).
  - A copy takes the source's states, as a by-value argument does:
    `struct Pair q = r;`, and in C++ `Pair q = r;` and `q = r;`, and an
    assignment of a whole struct gives p[*] its source's states.
  - In C++, an aggregate that is a struct of C (no user-provided
    constructor or assignment, no bases, nothing virtual, no default
    member initializer) follows the same rule: `struct A { const E
    *p[2]; int k; };` was rejected (`field 'p' of A has type const E
    *[2]`). A read through `r.p[k]` of a parameter or of `*this` is a
    requirement on the caller, and a by-value argument copies the states
    (a lambda's copy does not).
  - Silver translates such a struct: each element of an input is null or
    an object of its own, an index is checked, and a read through an
    element is checked not to be null, since the model does not assume
    Stone's requirement on the caller.

- **Silver: a handle field of a struct of C is a placeholder, as in C++**
  (SLV-117, STN-181). `struct H { const struct E *h; int k; }; int
  handle(struct H h) { return h.k; }` with E only declared was proved
  Silver in C++ but not translated in C (`pointer member 'h' of type
  const struct E * (not translated yet)`). Such a field now gets the
  placeholder a class gets (it knows only whether the pointer is null), so
  a function that passes the struct on, tests the handle against null or
  reads the other fields is proved in C as in C++, and every other use of
  the handle is still not translated (`incomplete type struct E`).

- **Stone: a C++ aggregate that is a struct of C is written field by
  field as in C** (STN-17, STN-260). `Q q; whole(&q, p);` with a callee
  that writes `out->in = p; out->z = 3;`, `Ref r; set(&r, &v);` with an
  observing pointer field, and `o.in = In{a, 2}; o.k = 3;` were Stone in
  a .c file and "local variable 'q' is not initialized" in a .cpp file.
  They are now Stone in both, for an aggregate with no bases, nothing
  virtual, no default member initializers and trivial default
  construction and copies; reads before the writes stay refused, with
  the same reasons as in C.

- **Stone: an array field filled by a counting loop** (STN-17, STN-260).
  `for (i = 0; i < N; ++i) b->data[i] = 0;` through an out pointer, and
  `x.f[i] = e` in a local struct or through a `T&` out parameter, now
  count as that field written, as the same loop does for a local array.
  `struct buf b; buf_init(&b);` is Stone when buf_init fills every field.
  A struct of C++ may hold arrays of scalars among its fields for this.
  An element written alone gives `writes single elements of 'b->data'`.

### Stone and Silver

- **Stone: a range of pointers into a C array, with a function
  comparator or given to a std::ranges algorithm** (STN-191).
  `std::ranges::sort(c, c + 4)` and `std::sort(a, a + 4, less_int)` on a
  C array were rejected (`unsupported cast: ArrayToPointerDecay`); the
  function pointer counted as a third pointer argument, and it no longer
  does. Such a range now counts as the array's when the call's result is
  no position: discarded, a bool (`const bool r =
  std::next_permutation(c, c + 3, less_int)`), or a
  std::ranges::in_found_result of which only `found` is read (`auto r =
  std::ranges::next_permutation(c, c + 3); return r.found;`). A returned
  position (std::find_if, min_element with a function comparator, or
  `r.in`) is still refused: it may be the end.

- **Stone: `auto& r = v.emplace_back(x)` on a std::vector, and
  `std::stack::top()` inside an assert** (STN-36, STN-21). The reference
  std::vector's emplace_back returns refers into the vector only, as on
  a deque or a list; it was "may refer to more than one object". A
  later insertion still ends it, and what the arguments lend is still
  stored in the vector. `assert(s.top() == 2)` on a std::stack was a
  side effect; top() returns a reference and changes nothing.

- **Stone: `std::iter_swap` and `std::ranges::iter_swap` of two positions
  in one object, and the results of `fill_n` and the ranges `replace`
  forms** (STN-77, STN-62).
  - `std::iter_swap(v.begin(), v.end() - 1)` was "may point into the same
    object". It is allowed now for iterators of class type when the
    element type is trivially copyable and the instance calls only std,
    where a swap with itself is defined, as for std::swap. Pointer
    iterators (std::array) and elements with a swap of the program stay
    rejected.
  - std::ranges::iter_swap was refused as an untrusted call. It is
    trusted now and follows the same rule, when every call it makes,
    followed through std::ranges::swap, goes to std. A program swap found
    by argument-dependent lookup is still refused for two positions of
    one object.
  - `auto r = std::fill_n(c.begin(), 3, 4)` and the results of
    `std::ranges::replace` and `replace_if` were "'r' borrows a temporary
    ... '4'". They are positions in their first argument now.

- **Stone: std algorithms with `std::execution::seq`** (STN-79, STN-204).
  Under seq the element access functions run in the calling thread, one
  at a time, as without the policy, so a lambda is allowed there as
  without it.
  - `std::merge`, `std::inplace_merge`, `std::is_heap` and
    `std::is_heap_until` have policy lines in summaries/std.txt, so
    `std::inplace_merge(std::execution::seq, b, m, e, cmp)` is Stone.
  - Another policy (par, unseq, par_unseq) with an algorithm that STN-204
    does not check is refused by name: "calls std::sort with an execution
    policy other than std::execution::seq ... (STN-204)". It was refused
    before through its missing roles, which a policy line would have
    lifted.

- **Stone: std::begin, std::end, std::cbegin, std::cend, std::data and
  the std::ranges access objects answer as the members** (STN-89,
  STN-78, STN-191).
  - After `if (s.empty()) return 0;`, `*std::ranges::begin(s)`,
    `*std::begin(s)`, `*std::data(s)` and `*std::ranges::data(s)` on a
    `std::string_view` or a `std::span` were rejected (the call counted
    as a change of `s`, or the function was not trusted), while
    `*s.begin()` and `*s.data()` were Stone. On a std class whose member
    of that name is only const, these calls now read the object as the
    member does, and std::data, std::ranges::data and cdata are trusted
    there. On std::vector and std::string only std::data changes (see
    below), and on a class of the program's own nothing changes.
  - `*std::begin(a)` and `*(std::end(a) - 1)` on a std::array<T, N>,
    `*(std::end(s) - 1)` and `it == std::end(s)` on a string_view after a
    test, and std::begin, std::end and std::data of an initializer_list
    known not to be empty were rejected where `a.begin()`, `s.end() - 1`
    and `l.begin()` are Stone. std::data of an initializer_list is
    trusted.
  - std::data(c) of a std::vector or a std::basic_string runs c.data()
    ([iterator.range]). It was trusted on neither a const nor a
    non-const object, and on a non-const one it counted as a call that
    modifies its argument: `static_cast<int>(v.size()) + *std::data(v)`
    after an emptiness test was refused. It is now trusted, reads its
    argument as the member does, takes the member's loan rule, and is
    null as c.data() is: for an empty vector unless a test says
    otherwise, never for a string. A write through the result stays the
    enclosing expression's.
  - `std::ranges::begin`, `end`, `cbegin` and `cend` of an array are
    positions in it, as `std::begin` and `std::end` are:
    `*(std::ranges::end(a) - 1)` on a C array and
    `*(std::ranges::cend(a) - 1)` on a std::array were refused as pointer
    arithmetic, and are Stone now. A step outside the array is still
    refused.

- **Stone: more tests of emptiness** (STN-89).
  - A comparison of `c.size()` (or `std::size`, `std::ranges::size`) with
    any constant k >= 0 is a test of emptiness. The branch on which the
    size is at least 1 makes c not empty: `if (s.size() < 2) return 0;
    return *s.data();` is Stone, as `if (s.empty()) return 0;` already
    was. It used to take only a comparison with 0.
  - A test of emptiness holds across `std::as_const`: after
    `if (s.empty()) return 0;`, `*std::as_const(s).data()` is Stone, as
    `*s.data()` was. std::as_const changes nothing in its argument
    ([utility.as.const]), and the call no longer makes Stone forget what
    is known of it.

- **Stone: a struct `T&` out parameter written whole** with `out = e` (an
  implicit trivial copy or move assignment, `out = S{1, 2}`, `out =
  other`, `out = {}`) now gives the caller's local a value, as the spec
  says and as `*out = e` through an out pointer already does (STN-17). It
  used to count as a read of `out`.

- **Stone: a scalar local without initializer may be bound to a
  reference** (`const int& r = x`, a `const T&` argument) where it is
  assigned on every path there: by `=`, by a memset or memcpy of the
  whole, or as an out argument (STN-17). It used to be refused at every
  binding. Binding before the assignment, or where only some paths assign
  it, stays refused.

- **Stone: an out parameter is checked per part** (STN-17). A struct or
  array local without initializer, given to one out-argument call (a
  `T&` parameter, or `&x` to a `T *` one), needed the callee to write
  all of it on every return, also when the caller then reads only the
  fields the callee writes: `S x; writes_a(x); return x.a + v;` with
  `void writes_a(S& out) { out.a = 1; }` was refused (`which may return
  without writing all of 'out'`). The callee's summary now names the
  parts it writes on every normal return, and the call is accepted when
  those are the parts the caller needs from it. An array part written
  element by element does not count as written. A local given to two
  such calls, and a scalar, keep the rule that the callee writes all of
  it.

- **Stone: the trivial assignment of a class with an array field is one
  copy** (STN-17). `*out = A{}` with `struct A { int d[4]; int n; }` was
  refused (`G1: '__builtin_memcpy' runs here (control-flow graph) but no
  rule accounted for it`): clang's implicit operator= copies the array
  field with __builtin_memcpy. An implicit trivial copy or move
  assignment copies the object representation and runs no code of the
  program ([class.copy.assign]/12), so it is taken whole, as for a class
  without an array.

- **Stone: std::exchange(obj, v) of an owner**, a std::unique_ptr or an
  optional or struct holding one, gives the result obj's old states and
  obj v's (STN-141). `auto old = std::exchange(p,
  std::make_unique<int>(2)); return *p + *old;` and `**x` after
  `std::exchange(x, std::optional(std::make_unique<int>(3)))` were refused as
  maybe empty.

- **Stone: the owner inside an optional has the state of its source**
  (STN-175). `std::optional<std::unique_ptr<int>> x(std::make_unique<int>(3));
  return **x;` was refused (`dereferences 'x[*]', which may be empty`).
  The optional's converting constructor and its assignment from a
  unique_ptr make the contained owner from that value ([optional.ctor],
  [optional.assign]), and a std move assignment from another such
  optional gives x the other's states; x[*] now has the source's state. A
  moved-from optional stays engaged with an empty pointer, so a move of x
  or *x, a reset and `x = std::nullopt` still leave x[*] empty. The
  optional's own engagement stays Silver's.

- **Stone: std::get_if is non-null where the variant is known to hold the
  alternative** (STN-112). `if (!std::holds_alternative<int>(x)) return
  0; return *std::get_if<int>(&x);` was refused (`dereferences a pointer,
  which may be null`). std::get_if<T>(&v) is null exactly when v does not
  hold T ([variant.get]); Stone now keeps, per variant place, the
  alternative a test said it holds (holds_alternative<T>(v), `v.index() ==
  I`, `get_if<T>(&v) != nullptr`) or that emplace<T> or an assignment of
  exactly one alternative's type gave it, and forgets it like the other
  emptiness facts: any change of the place, a call that may reach it, a
  join where one path does not know it, an assert, a new declaration. One
  place only: a test through one of several aliases says nothing.

- **Stone: std::make_optional is trusted** (STN-25, STN-62).
  `std::make_optional(Point{1, 2})` was "calls 'std::make_optional<Point>'
  with no definition". It is now in the built-in trust, as make_pair,
  make_tuple and make_any are, and builds its result from its arguments
  as the constructor does ([optional.specalg]): an argument counts as a
  read unless code of the program it reaches may write it (a constructor
  taking `int&`), and what a view argument borrows goes into the result.

- **Stone: a made object holds what a copied argument holds, not the
  argument** (STN-25). `auto u = std::make_unique<V>(V{slot}); return
  u->s.n;` was refused (`'u' borrows a temporary that is destroyed at the
  end of the full-expression: 'V{slot}'`), and so was `auto h =
  std::make_pair(r, 2);` (`... '2'`): the result was given a loan of the
  argument. The same held for make_shared, make_optional, make_tuple and
  a std::variant's `h = t` and `h.emplace<T>(t)`. When the argument's own
  type is the made element's and it is a number, an enumerator, or a class
  whose copies and moves are the compiler's all the way down (no
  user-provided copy or move constructor in it, its bases or its members'
  classes, and a const copy parameter), the result holds what the
  argument holds, and an lvalue such argument is only read. A user copy or
  move constructor keeps the old rule.

- **Stone: an accessor in an aggregate initializer hands out the
  element** (STN-21). `write_both(v, Hold{w[0]})` with `struct Hold { int&
  r; }` was refused as two calls with side effects, while `write_both(v,
  w[0])` with an `int&` parameter was allowed; so was `Two t{v[0],
  w[0]};`. An aggregate initialization ([dcl.init.aggr]) only binds a
  reference member to the element or copies it into a member, and runs no
  code of its own, so an accessor whose result initializes an element of
  it, as an argument or as the whole initializer, is an accessor handed to
  the call or the variable. This holds only beside numbers and
  enumerators copied into a member, or, when the accessor itself gives a
  number, numbers bound to reference members. A container reference next
  to a reference to its element (`f(H{w, w[0]})`) stays rejected.

- **Stone: a destructor forgets only what its summary says it writes**
  (STN-172). `if (slot.p == nullptr) return 0; { Count w{slot}; } return
  *slot.p;` with `~Count() { s.n = s.n + 1; }` and a member `Slot& s` was
  refused (`dereferences a pointer, which may be null`): the death of w
  forgot everything under what w borrows. When every destructor of program
  code the death runs (the object's own, its bases', its fields', the
  elements' of a standard type) has a known summary with no shared writes,
  no stored loans and no virtual base, only the places those summaries
  write are forgotten, in each object the dying one borrows exclusively. A
  destructor that may null the pointer still forgets the test.

- **Stone: a lambda that writes only loan-free places stores no capture**
  (STN-139). `[&] { if (!o) return 0; if (c) s.kill_reset(); return o ?
  *o : 0; }()` with a member `std::unique_ptr<int>& o` that kill_reset
  resets was refused (`may store a loan of 'c', which does not outlive the
  function`): any write through a reference field in the lambda's summary
  counted as a possible store into what it captures by reference. A write
  to a place reached by fields only whose type carries no loans (an int, a
  std::unique_ptr<int>) cannot store one and no longer counts. A write to
  a pointer field through the reference still does.

- **Stone: `[*this]` captures a copy of the object** (STN-40, STN-199).
  `[*this] { return v[0] + n; }` was refused (`lambda captures 'this'`),
  though it captures a copy of the current object
  ([expr.prim.lambda.capture]), which the closure owns as it owns `[c =
  *this]`. It is now allowed when the class is a value type; a closure
  whose captures are only copies is a value type also with it, so
  std::function and a returned closure take it as for an init-capture, and
  a loan into the copy is a loan of the closure. Silver refuses such a
  lambda where it would translate it (its C form has no place for the copy
  yet).

- **Stone: std::any_cast<T>(a) of a non-const std::any reads it** (STN-4).
  `std::any_cast<int>(a) + std::any_cast<int>(a)` was "side effect inside
  expression: call to 'std::any_cast<int>' modifies its arguments" when a
  was not const, though it copies the held value and changes nothing
  ([any.nonmembers]). It now
  reads a; any_cast<int&>(a) gives access into a, and the loan model ends
  that loan when a changes.

- **Stone: `std::transform_inclusive_scan`, `std::transform_exclusive_scan`
  and `std::ranges::iota` are trusted** (STN-4, STN-62). The two scans
  were "calls ... with no definition"; they now have the loan roles of
  `std::inclusive_scan`: the output may be the input's first position,
  any other position in the input is refused. `std::ranges::iota`, over a
  range or two iterators, is trusted as `std::iota`; its result's `out`
  borrows the range.

- **Stone: the std::ranges folds are trusted** (STN-4, STN-62).
  `fold_left`, `fold_left_first`, `fold_right`, `fold_right_last`,
  `fold_left_with_iter` and `fold_left_first_with_iter` were "calls ...
  with no definition". They are trusted now, over a range or over first and
  last, which must be in one object. The `in` member of a `_with_iter`
  result borrows the range. Silver does not translate them yet.

- **Stone: merge, `std::set_symmetric_difference`, the std::ranges set
  operations and `std::ranges::includes` are trusted and have roles**
  (STN-4, STN-62). Every merge, `std::set_symmetric_difference` and the
  std::ranges iterator forms of the set operations were "the iterator
  arguments ... have no roles"; with a comparator or a projection the
  std::ranges set operations were "calls ... with no definition". The
  inputs are now intervals, each in one object; the two inputs of a merge
  may be the same range. An output that points into an input is refused,
  as for `std::set_union` ([alg.merge], [alg.set.operations]).
  std::merge's result is a position in the output.

- **Stone: `std::sort_heap`, `std::is_heap` and the std::ranges heap
  operations' iterator forms have roles** (STN-4, STN-62). They were "the
  iterator arguments ... have no roles". `[first, last)` is now an
  interval in one object, and the std::ranges forms return a position in
  it ([alg.heap.operations], [is.heap]). `std::is_heap(std::begin(a),
  std::end(a))` over a C array is accepted with them.

- **Stone: the copying, moving and shifting algorithms have roles and
  trust** (STN-4, STN-62).
  - **std:: forms:** `std::remove_copy`, `replace_copy`, `replace_copy_if`,
    `reverse_copy`, `rotate_copy`, `sample`, `shift_left` and
    `shift_right` were "the iterator arguments ... have no roles". Their
    input is now an interval in one object, an output into it is refused,
    and the result is a position in the output (in the range for the
    shifts).
  - **std::ranges forms:** the iterator forms of the copying algorithms,
    `sample`, `shuffle` and the shifts get the same roles.
  - **Newly trusted std::ranges forms:** `move`, `move_backward`,
    `copy_backward`, `copy_n`, `fill_n`, `swap_ranges`, `shuffle`,
    `sample`, the shifts and the `_copy` forms. They were "calls ...
    with no definition".

- **Silver: comparisons of std::optional and std::variant** (SLV-23,
  SLV-25, SLV-139).
  - The comparison of an optional with a value, or of two optionals,
    holding a class was written as C `==` on a struct, which does not
    compile (`not silver (no answer): ... the generated C does not
    compile`). It now calls the class's own operator==, as a container's
    key does, so `assert(o == P{3, 30})` is proved and `assert(o == P{3,
    31})` is an error. Comparing two optionals of a class was refused
    before; it is now translated the same way.
  - `<`, `>`, `<=` and `>=` of an optional (with another, a value or
    std::nullopt), and all six comparisons of two variants, had no
    contract. They now order as the standard says: an empty optional
    first, and a variant by index and then by its alternative.

- **Silver: member swap of std::optional and std::variant** (SLV-177).
  `o.swap(p)` and `v.swap(w)` were "not supported" while std::swap was
  proved. They are now translated as std::swap.

- **Silver: std::get_if and std::variant::emplace** (SLV-25).
  `std::get_if<int>(&v) != nullptr` was "type std::variant<...> * is not
  supported". Against nullptr, or as a bool, it is now
  holds_alternative. `*std::get_if<A>(&v)` and `std::get_if<A>(&v)->m`
  outside a pointer declaration, and std::variant::emplace<A>(x) with an
  argument of the alternative's type, are translated too; they were "not
  silver (not supported)" where Stone accepts them after a test or an
  emplace.

- **Silver: std::variant's in_place and converting constructors**
  (SLV-25). `std::variant<int, long> v{std::in_place_index<1>, 5}`, the
  in_place_type form and `std::variant<long, double> v{3}` were "not
  supported". They now make the alternative named, or the one overload
  resolution chooses.

- **Silver: std::expected's tag constructors, comparisons and emplace**
  (SLV-113). `{std::unexpect, e}`, which stopped most error-state cases,
  and `{std::in_place, v}` were "not supported", and so was `==` with
  another expected, a value or a std::unexpected. They are now translated
  as [expected.object.cons] and [expected.object.eq] say, for scalar
  values and errors. std::expected::emplace(v) with a value of the type,
  and emplace() of a std::expected<void, E>, are translated as
  std::optional::emplace is: they were "not silver (not supported)".
  After it the object holds a value, so `error()` is a finding.

- **Silver: the monadic members of std::optional and std::expected**
  (SLV-23, SLV-113). and_then, transform and or_else, and expected's
  transform_error and error_or, with a lambda, were "not supported". f now
  runs on the one path where the standard calls it, and its own checks
  hold there.

- **Silver: std::variant::valueless_by_exception** (SLV-25) is false for a
  variant whose alternatives are all scalars. Other variants are still not
  translated.

- **Silver: std::sort, std::stable_sort, std::ranges::sort and
  std::ranges::stable_sort in more forms** (SLV-95, SLV-131, SLV-167,
  SLV-203, SLV-204).
  - A lambda or a function given as the comparator was "not translated
    yet", and so was a function object of the program
    (`std::sort(c.begin(), c.end(), Less{})`, also with a template call
    operator). Silver now calls it on the elements, also elements of
    class type, and checks before the sort, on the elements, that it is
    a strict weak ordering. A NaN among the elements of `a < b` and an
    overflow in the comparator are findings. Equal elements may end in
    any order with std::sort. A lambda comparator no longer keeps the
    caller from silver for lack of an SLV-110 proof. The message for a
    comparator that is not an ordering is the sort's precondition,
    `precondition of 'std::sort': the comparator is a strict weak
    ordering ([alg.sorting]): ...`, in place of SLV-110's `the comparator
    'f' is not shown to be a strict weak order: ...`.
  - std::stable_sort and std::ranges::stable_sort were not translated.
    They now take every form std::sort and std::ranges::sort take (a
    vector, a string, a whole span, two positions of an array, a
    std::array or a C array, std::less or std::greater, a comparator of
    the program) with an insertion sort, which keeps equivalent elements
    in order.
  - `std::ranges::sort(v.begin(), v.end())` and `std::ranges::sort(s)`
    with a std::span were not translated, though std::sort over the same
    elements was. `std::ranges::sort(a)` on a `std::array<int, 4>` or an
    `int a[3]` was "not silver (not supported)", and
    `std::ranges::sort(v, std::ranges::greater{})` "not translated yet".
    They are now the model of std::sort over the two ends, with
    std::ranges::less and std::ranges::greater as std::less and
    std::greater, NaN check included.

- **Stone and Silver: std::ranges::sort by a field** (STN-261, SLV-202).
  `std::ranges::sort(v, {}, &P::k)` was rejected (`expression of type int
  P::* (UnaryOperator)`). A pointer to a data member of arithmetic or enum
  type is now allowed as the projection of a std::ranges algorithm, and
  nowhere else. Silver sorts by that field, and lets elements with equal
  keys end in any order (the sort is not stable). Over a vector or a
  std::array of a class with its own `operator<` or `operator<=>`, the
  projection compares the field, so that ordering need not be proved a
  strict weak order. A vector of structs at the default bound of 16 may
  get no answer in the quick level; a size test before the sort helps.
  Without a projection, a C array of such a class now has its ordering
  checked as a vector or std::array of it has (STN-177, SLV-110).

- Silver translates the iterators of an empty `std::array<T, 0>`: `std::sort`,
  `std::stable_sort`, `std::fill` and `std::accumulate` over its
  `[begin(), end())` are proved; they were "not silver (not supported):
  iterator of a std::array of size 0" (SLV-134).

- Silver translates the reverse iterators of a std::array, a
  std::string_view and an array of the program's own, and std::rbegin,
  std::rend, std::crbegin and std::crend and their std::ranges objects
  (SLV-181). `*a.rbegin()`, `*std::rbegin(s)` and
  `for (auto it = std::rbegin(a); it != std::rend(a); ++it)` were "not
  silver (not supported)". The read is now checked: `*a.rbegin()` on a
  std::array<T, 0>, or on a view that may be empty, is a Silver error,
  `it != rend()`.

- Silver answers std::size, std::ssize and std::empty, and
  std::ranges::size and std::ranges::empty, as the members c.size() and
  c.empty(), and as the length of an array (SLV-24). A guard
  `if (std::empty(v)) return 0;` before `v.front()` was "not silver (not
  supported): no contract for 'std::empty'"; it is now proved, and a read
  the guard does not cover is found.

- Silver translates rvalue reference parameters (`void keep(T&& t)`) as
  pointers, a temporary argument to one as a C object of the caller, and
  std::exchange(obj, v) with a temporary or scalar new value (SLV-76).
  Before, such functions were "not silver (not supported)".

- **Silver: more counted loops are proved by induction** (SLV-125). A
  counted loop whose round is statements was proved by induction only as
  a for loop with k < E (or k + C <= E) and a std::size_t counter; other
  spellings of the same loop were unrolled and Silver only up to the
  vector bound. Now also the while form with the step last, k != E and
  E - k > 0 from 0 by 1, k < E with a signed counter from a constant of
  at least 0 by 1, the loop down `for (T k = E; k > 0; --k)` (also as a
  while loop), and the do-while forms. Signed k + C <= E and k != E keep
  the bounded proof. Diamond runs these loops as written in the
  comparison, as before (DIA-4).

- **Silver: a sequence of any size goes to z3 first** (`--silver-solver=auto`,
  `z3` on PATH). The proof in model B, where a span or vector has any
  size, writes at a symbolic index into an object of symbolic size; MiniSAT
  needed 11 to 42 seconds for a one-line write loop such as
  `for (int i = 0; n - i > 0; ++i) s[i] = 0;`, so with the default 10
  seconds the function was Silver only up to 16 elements. Such a query now
  goes to z3 for at most 3 seconds (well under a second for these loops)
  and on to SAT as before without an answer. More functions can be Silver
  for every size, and the configuration, so the Silver cache, changes.

### Diamond

- **A loop split at a const `v.size() / C`** (DIA-4). Diamond compares a
  replacement that splits its loop over the span there (`for (k = 0; k <
  h; ++k) ...; for (k = h; k < v.size(); ++k) ...`). It was "not silver
  (model limit): normal return requires an assumption-free body".

- **A replacement with a line its proof never reaches** (DIA-2). Diamond
  compares it and reports a difference with its counterexample. Before,
  such a pair was only "not silver (model limit): line N is never
  reached", even when one element told the two apart.

- **More loops compared by rounds** (DIA-8): a plain replacement loop (one
  element a round), loops that step `k += 1`, inline rounds with `x < acc
  ? x : acc`, and inline rounds whose locals call a step. Such pairs were
  `gold (up to 16 elements)` and are now diamond for every length.

### Changes to the output

- **Silver: the line named for an unreached statement of a generic
  lambda** (SLV-52). With `std::visit` over a generic lambda, the reason
  named the line of an `if constexpr` that runs in one instantiation
  but not in the other. It now names a line that no instantiation
  reaches (the branch of an alternative the variant never holds). The
  verdict is unchanged: every instantiation's statements must be
  reached.

- **Silver: an SMT solver's undecided property names the solver**
  (SLV-89). With `--silver-solver=z3`, `cvc5` or `bitwuzla`, a property
  left at status ERROR said "solver error?". The reason now names the
  solver and what it printed, or says that it printed nothing. When the
  solver rejects a bit-vector where a floating-point value is expected,
  the reason says the limit is cbmc's SMT output: cbmc writes a float
  read out of a union as its bits, and the SAT solvers take the program.

- **Stone: `memset(out, 0, sizeof *out)` through a `T *out` out
  parameter** is still rejected, but the reason now names the form that
  is followed and writes the same zeros, where one exists: `*out = T{}`
  for a trivial C++ class or a C++ enum, `*out = (T){0}` for a struct of
  C, `*out = 0` for an arithmetic type (STN-17).

### Documentation

- **Gold has a specification of its own,**
  [spec/6_gold.txt](spec/6_gold.txt) (GLD-n). It gathers what Gold
  requires, what the witness question asks, what each `not gold:` reason
  means, the size bound, the uniqueness report, and how a trusted
  contract, a PORK_EQUIVALENT relation and Shield relate to Gold. The
  behaviour is unchanged. The corpus has a `--gold` case.

- **The README levels table** says what Gold and Diamond give, instead of
  starting from the level below, and links the Gold specification. The
  Shield cell is shorter; what counts in a product is in
  [docs/shield.md](docs/shield.md#what-counts).

## 0.18.0

Changes since 0.17.0.

### Changes that may change a verdict or stop a run

Two holes are closed, so code that was Stone in 0.17.0 may now be
refused: a destructor that writes through what its object borrows, and a
std::any that holds a borrowing value. Structs of C are value types now,
and Diamond compares an unrolled loop for every length. Read this
section before upgrading a project that is checked in a build.

- **A destructor that writes through a reference member forgets what was
  tested** (STN-172). After `if (c.r != nullptr) { { W w{c}; } ... }`
  with `~W() { c.r = nullptr; }`, the read `c.r->k` was Stone; the
  destructor that runs at the end of the inner scope was not seen as a
  write. Now a local, a temporary or a lifetime-extended temporary whose
  destructor runs program code, and which holds a reference or pointer
  to non-const, makes what it borrows may-be-null where it is destroyed:
  the read is rejected as `dereferences a pointer, which may be null`.
  A destructor of an object that holds only const references changes
  nothing.

- **std::any no longer holds a class that borrows** (STN-4). A value of a
  class with a reference or pointer member (`struct B { const int& r; };`)
  could be put into a std::any (`std::any(B{x})`, `a = B{x}`,
  `a.emplace<B>(x)`, `std::make_any<B>(x)`), and its loan left with it: a
  function could return a std::any that refers to a dead local, and a
  destructor of the held value could write through its reference unseen.
  Only views and pointers were refused. Now every borrowing value is
  rejected as `std::any with B, which borrows`.

- **`__builtin_memset`, `__builtin_memcpy` and `__builtin_memmove` are
  judged as `std::memset`, `std::memcpy` and `std::memmove`** (STN-17).
  The builtins are allowed in the same forms, with the same conditions,
  and count as the library function (`assuming std::memset`). Before,
  `__builtin_memset(&x, 0, sizeof x)` did not count as a write of `x`,
  and a read of `x` after it was refused as uninitialized. The unit must
  declare the library function (`<cstring>`).

### C

- **Structs of C are value types** (STN-260, SLV-200). In C, a complete
  struct whose fields are value types, structs of C or fixed arrays of
  them may be a parameter, a return value, a local and a pointer
  parameter, and Silver translates it. Braced and designated initializers
  and compound literals are allowed; a local without an initializer is
  written field by field first. Bit-fields, flexible array members,
  anonymous members, packed structs, `_Atomic`, `volatile` and union
  fields stay rejected, each with a reason that names the field, as do
  `memcmp` over a struct and reading its bytes. Before, every struct of
  C was rejected (`a struct in C: Stone checks a struct as a value type
  (STN-2) only in C++ so far`). `const struct E *` for a struct the unit
  only declares is now Stone (STN-181), not Silver.

- **A struct of C may hold `const T *` fields** (STN-260, STN-172). A
  field `const T *`, T a value type, is an observing pointer, as in a C++
  class: the struct borrows what the pointer points to, every copy too,
  and is rejected where it would outlive it (returned or stored with a
  loan of a local). The field may be null: a read through it needs a test
  on that path. Assigning a whole struct (`r = *z;`, `*r = ...`,
  `r = (struct Ref){NULL, 2};`) forgets what was known of its fields; a
  braced or compound-literal value gives them what its elements give
  (`r = (struct Ref){&v, 2};` is non-null). A field `const struct E *` to
  a struct the unit only declares is a handle (STN-181). Other pointer
  fields stay rejected with a reason that names the field (`T *` without
  const, `void *`, pointers to pointers, function pointers, a list or
  graph). Silver translates the observing fields, see below. A compound
  literal now holds the loans of its list.

- **`NULL` in C is the null pointer** (STN-18). `p != NULL`,
  `return NULL;` and `const int *q = NULL;` were refused in C
  (`unsupported cast: BitCast`, `expression of type void *`), since C's
  `NULL` is `((void*)0)`; only `0` was accepted. Only that spelling is
  taken; any other conversion from `void*` stays refused.

- **`int x; init(&x);` and `struct S s; init(&s);` are Stone** (STN-17,
  STN-260). A local without an initializer given as `&x` to a `T *out`
  parameter counts as assigned after the call when the callee writes all
  of `*out` (`*out = e`, or every field with `out->f = e`) on every
  normal return path before reading it, and uses `out` only as `*out`
  and `out->f`: it does not store, pass on, compare or offset it. It is
  the `T&` form of STN-17 for pointers, also across translation units,
  in C and C++; Silver follows the writes. A callee that writes only
  some fields, or only on some paths, is named as the reason (`which may
  return without writing all of 'out'`) instead of `takes the address of
  local variable 'x' without initializer before it is assigned`.

### Stone and Silver

- **An assert before the write of an out parameter** (STN-17). A callee
  that asserts and then writes its `T&` or `T *out` parameter
  (`assert(a >= 0); e = a;`) wrote it on every return, but its callers
  were refused with `which may return without writing all of 'e'`: the
  failed assert's path was counted as a return. A path that ends in a
  call that does not return (`__assert_fail`, a trusted `abort`, a
  `[[noreturn]]` function) is now no return path, so the local counts as
  assigned after the call.

- **A `?:` whose branch computes, with ESBMC** (SLV-31).
  `p != nullptr && p->n != 0 ? 100 / p->n : 0` is now Silver with
  `--silver-prover=esbmc`, as with CBMC; before, it was not Silver there
  (`dereference failure: pointer NULL`). Only in a run with
  `--silver-prover=esbmc` is such a `?:` translated as an `if` into a
  temporary; with CBMC the C is the same as before.

- **Silver translates observing pointer fields** (SLV-201). A field
  `const T *` of a class (STN-172) or of a struct of C (STN-260) is a
  pointer in C: an input's field is null or points to an object of its
  own with any valid value, so `r.p->n / r.k` is checked (`division by
  zero`) instead of `pointer member 'p' of type const V * (not
  translated yet)` or `member access through pointer`. The field may be
  given null, `&x`, another such field or a pointer parameter; a
  constructor such as `Holder(const V& v) : p(&v)` takes `v` as a
  pointer in C. Two such pointers compared, a `std::get_if` result
  stored in one, and handle fields (`const struct E *`) stay not
  translated, each with its reason.

- **An observing pointer field is non-null after more tests** (STN-172).
  A test through a pointer parameter that the function never changes
  (`r->p != nullptr`) now counts, as the same test through a reference
  did, and `&v` in a braced initializer of a local (`Ref r{&v, 1};`, in a
  nested struct too) counts as the assignment `r.p = &v;` did. Before,
  both reads were rejected as `dereferences a pointer, which may be
  null`.

- **A field reached through a parameter's one observing field**
  (STN-172). `c.r != nullptr && c.r->p != nullptr ? c.r->p->n : 0` is now
  Stone when the parameter's object holds exactly one pointer, `r`, and
  no other loan, by value, by reference or behind a pointer parameter
  the function never changes, in C and C++. What `r` points to is then
  one object while `r` is not changed: an assignment to it or to a place
  that holds it, any call, and a destructor that may write through what
  its object holds, forget the test.

- **A for loop without an init, its counter declared right before it.**
  `std::size_t i = 0; for (; i + 4 <= v.size(); i += 4) ...` is proved by
  induction as the while form is (SLV-125), with `i` keeping its last
  value after the loop; a loop by hand four at a time followed by a loop
  over the rest is then Silver for every size instead of up to
  --vector-bound.

- **`std::midpoint` of integers has a contract** (SLV-21). A call of
  `std::midpoint(a, b)` with integer arguments was not translated (`no
  contract for 'std::midpoint'`); Silver now knows its value: half the
  sum, rounded towards `a`, with no precondition and no overflow. A
  function that averages with it is Silver where `(a + b) / 2` overflows.
  The floating-point overload still has no contract.

### Diamond

- **Loops compared by rounds** (DIA-8). A replacement that folds C
  elements a round, then the rest one by one, against a reference that
  folds one element a round, is compared for every length of its span,
  not only up to `--vector-bound`. Three facts without a loop are proved
  over every value: the same start, one round of the replacement as C
  rounds of the reference, and the same step for the rest. The relation
  then says `by induction over rounds (4 against 1)`. The round may be a
  call of a step function or the loop body itself, `acc += (v[k] +
  v[k + 1]) + (v[k + 2] + v[k + 3]);` against `acc += x;`, and the body
  may name its partial sums in locals (`unsigned a = v[k] + v[k + 2];`),
  each declared there with an initializer of the round's kind and written
  only there. A difference the bounded comparison finds still stands.

- **Diamond compares a loop by blocks over the span.** A replacement
  with `for (...; i + 4 <= v.size(); i += 4)` (any positive constant) is
  compared on its executable loop, as one with `i < v.size()` is. Before,
  the induction proof of such a loop made the comparison refuse the body
  (`normal return requires an assumption-free body`), with the counter
  declared in the for or right before it.

- **A function the pair only calls may take any parameter Silver
  translates** (DIA-2). A step taking `std::span<const T, C>` made the
  whole pair `not silver (model limit): ... unsupported replacement
  parameter`. Now only the pair's own signatures are checked, and a
  called function contributes its body.

- **`--diamond-bitwuzla` tries every equality query with Bitwuzla
  first** (DIA-4), off by default. Without it only a comparison with
  constant division, variable divisors or unsigned products does. It
  applies with `--diamond` and the default solver, or with
  `--silver-solver=auto`, when `bitwuzla` is on PATH.
  One round of an unrolled loop against the rounds it replaces
  (reassociated sums, a polynomial hash with folded constants) had no
  answer within 120 s with SAT. It is now Diamond in seconds, and a
  wrong round is refuted with the input and both results. A Bitwuzla
  timeout or failure gives the query to the usual SAT solver, so no
  verdict of today's run is lost; such a query can then take up to twice
  the timeout. The queries of the comparison by rounds go to Bitwuzla
  first too; under SAT they may time out, and the pair keeps the bounded
  comparison and its wording. Without Bitwuzla, or without the option,
  nothing changes. A new summary line counts the answers: `pork: diamond:
  Bitwuzla answered N of M equality queries`.

### Changes to the output

- **A refused C struct without a tag or a typedef is named.** The reason
  for a field of `struct Outer { struct { int *p; } in; }` said `field
  'p' of  is a pointer`, with the name left empty. It now says `field 'p'
  of the unnamed struct`, after the type has been given with its place
  (STN-260).

- **A refused C union says why.** In C, a function that returns a union
  or takes one was refused with only the type (`return type union U`);
  the reason now names it as a union (`U is a union`). No verdict
  changes. (Structs of C are value types now, see above.)

- **A PORK_EQUIVALENT counterexample comes after the assumptions.** When
  a replacement differed and its verdict had assumptions (a span
  parameter: `assuming std::span`), the `; assuming ...` part was
  printed on a line of its own after the counterexample. It is now on
  the verdict line, and the counterexample follows it. No verdict
  changes.

- **A receipt names the library's source relative to itself.** The C
  contract of a silver function in a receipt (`--receipt-out` with
  `--silver`) placed its lines with the absolute path of the source it
  was analysed from (`#line 5 "/home/.../src/geo.cpp"`), so the same
  library built in two directories gave two receipts, and every receipt
  showed the directory it was built in. The path is now relative to the
  receipt, as a `--receipt-header` is (`#line 5 "../src/geo.cpp"`), and
  a client resolves it from the receipt's directory. Findings at a call
  name the same place as before (STN-228). Write receipts again: one
  written before still reads, with its absolute paths.

### Documentation

- **A shorter README.** The front page now covers the levels, a short
  quick start, Shield, receipts, the annotations, what Pork handles, the
  use with an AI assistant, and the installation, with an example per
  level. The long walk-through moved to the new
  [docs/tutorial.md](docs/tutorial.md), and the provers, solvers and
  optional tools to the new [docs/levels.md](docs/levels.md). The output
  marks, the summary, the generated files, the time budget, the solver
  and induction examples, proof bounds and analysing a CMake project
  moved to the [reference](docs/reference.md). Silver's run time and why
  it translates to C moved to [docs/silver.md](docs/silver.md). A new
  example, [examples/receipt](examples/receipt/README.md), shows a
  library and its receipt.

- **README: the Shield section describes Shield as it is.** The 0.17.0
  README said that Diamond does not raise a product's level, and spoke
  of one executable without a C runtime. A product function proved
  equal to its reference is Diamond under `--shield --diamond`. A
  product may be a static archive or a library on its own, and may
  link glibc or libstdc++. Trusted functions are counted on the verdict
  line, and a library gets a receipt.

## 0.17.0

Changes since 0.16.0.

### Changes that may change a verdict or stop a run

A proof that found no fault above the vector bound may now find one, std
code in a dependency's system headers is analysed, and a receipt or a
Shield delivery made by 0.16.0 has to be made again. Read this section
before upgrading a project that is checked in a build.

- **The proof above the vector bound has a time of its own.**
  A bounded Silver proof is repeated with twice the bound to find a
  fault just above it (SLV-119). That second proof had only what the
  function's budget left after the steps before it, often a few seconds,
  so on a machine where those steps took a little longer it gave no
  answer, and a function with a fault there stayed `silver (up to 16
  elements; no answer ...)`. It now has the prover's time per program
  (--silver-timeout) of its own; it can only take a verdict back.

- **A specialization of a std template in an `-isystem` header is
  analysed.** pork took code in namespace std from any system header for
  the standard library's. A `std::less<Mine>` in a header included with
  `-isystem`, as CMake does for a `SYSTEM` include directory, was
  trusted unseen: a comparator that writes a global or is no strict
  weak order left its caller Stone. Code in std's namespaces is now the
  library's only in the directories the compiler driver adds itself
  (`-internal-isystem`), and the same header gives the verdicts it gives
  with `-I` however it is made a system header (STN-67). A dependency's
  std specializations in a `SYSTEM` directory are now analysed, and a
  build that names the C++ library's directory itself (`-nostdinc++
  -isystem /usr/include/c++/16`) has all of the library analysed as its
  own code: more functions are not-stone there.

- **A proof over the contract of a trusted function says so (SLV-21).**
  When a Silver or Gold proof calls the contract a `--contracts` file
  gives a trusted function, the verdict reads `assuming the contract of
  half`, not `assuming half`, and `--verdicts-out` gives the assumption
  the kind `contract`, not `trusted`. The summary counts such verdicts
  (`1 silver (1 of them assuming a trusted contract)`). The contracts of
  `contracts/std.c` keep the std function's name. A receipt carries the
  new assumption, and a client accepts it only when it trusts the
  function, as before. A check that matches `assuming f` for such a
  verdict has to match `assuming the contract of f`.

- **A receipt's function lines say gold.** A function whose postcondition
  was proved over Silver is `gold` in a receipt, and the reader checks a
  Shield line against the lowest of the function lines: a receipt that
  claims Gold over a Silver function is refused. The format is
  `pork-receipt 2`; a receipt of format 1 is refused with "regenerate the
  receipt with this pork".

- **Diamond in receipts and Shield.** Under `--diamond` a function whose
  equivalence with its reference was proved for every input is `diamond`
  in a receipt's function line, in Shield's rows and as Shield's level;
  `--shield=DIR` takes `--diamond`. The Shield line of a receipt is
  checked against the function lines as before: Diamond over a gold line
  is refused. A level is the function's only when the run asks for it,
  as in the report: a receipt or Shield run under `--silver` no longer
  says gold for a function whose equivalence witness proved its
  postcondition. A restricted proof still says stone.

- **A Shield delivery built by an older Pork says so.** `inventory.json`
  has a format number. Verifying a directory of another format gives
  "built by another inventory format (N, this pork reads M): rebuild the
  directory", where it said the build inputs or the inventory changed;
  rebuild such a directory with `--build`. A missing, unknown or mistyped
  key gives no level and names the key. The format is described in
  docs/shield.md.
  This release's format is 4: a delivery built by 0.16.0 has to be
  rebuilt.

- **The Shield report reads `🛡️ Shield: <level>`, has marks and a
  summary, and ends with its verdict.** The line was `Pork Shield:
  <level>` (and `Pork Shield unavailable: <reason>`). It is now
  `🛡️ Shield: <level>` with marks and `Shield: <level>` without them,
  and it stands both first and last. Each function line starts with the
  mark of its level, and the summary of the product's functions
  (`🐷 2 functions:` and one level a line) comes before the last line.
  `--shield=DIR` takes `--color` for the marks, with the same rule as an
  ordinary run. A script that reads `Pork Shield:` has to read
  `Shield:` instead; `--shield-json` is unchanged.

- **A specialization in namespace std is the product's code in Shield.**
  Code a product defines in namespace std, such as `std::less<Mine>` or
  `std::hash<Mine>`, passed as the standard library's and was neither
  listed nor counted. It is now code of the project outside the
  inventory, as the same comparator written as a member
  `Mine::operator<` is, and the function that reaches it gets no level,
  with the specialization named in the reason (SHD-15).

### Shield: what can be a product

A Shield product was a program without a library. It can now be a static
archive with a receipt for its clients, link the C library or libstdc++,
and hold trusted code that is counted and named.

- **A static archive may be a Shield product on its own.** A plan with
  `"product": "library"` builds the archive of its sources without a
  client and without `main`. Every function of every member counts, the
  functions with external linkage are the interface (`(interface)` in
  the report, `"interface"` on each row of `--shield-json`, which also
  has `"product": "library"`), and the artifact is the archive's
  SHA-256. A reference outside the archive needs `"stdlib"` in the plan.

- **The receipt of a Shield library says Shield.** `--shield=DIR
  --receipt-out=FILE` writes the receipt of a library product, with a
  `shield` line (the level and the counts of the verdict line) and a
  line for each trusted name and library function. A receipt whose
  Shield line disagrees with its function lines is refused when read.

- **A Shield library product can name its archive**: `"archive":
  "libgeo.a"` in the plan. The receipt and the client's assumptions name
  it (`assuming receipt libgeo.a`), so two libraries are told apart.
  The default stays `product.a`. The JSON result has `"archive"`.

- **A client of a Shield library matches its receipt with the host's
  default target.** The receipt recorded `x86_64-unknown-linux-gnu`, and a
  client built for the default `x86_64-pc-linux-gnu` got "receipt
  mismatch for 'target'" on every call. The vendor of a Linux triple is
  now recorded as `unknown`. A type mismatch where the client cannot
  include `<pork/annotations.hpp>` now says so.

- **A Shield product may link the C library, and libstdc++.** A plan
  with `"stdlib": "glibc"` or `"stdlib": "libstdc++"` links the library
  statically with the C library's startup. A call of a product function
  into the library counts when the analysis saw it and the function is
  Stone or higher; another call gives no level, named in the report.
  The line counts the library functions and names the library, as in
  `Shield: stone, 1 library function, assuming glibc 2.44`;
  `--shield-json` has a new `std` object, `trust_files` and, on a row
  with a call that is not covered, `uncovered`. `--shield=DIR` now takes
  `--trust=FILE`. Instances of std templates in the product's own
  objects (`std::string`, `std::vector`) are covered by the library
  function that reaches them and counted (`std.implementation`); an
  inline function of the project gives no level (`unlisted` on the row).

- **C++ without a standard library can be a Shield product.** Without
  `"stdlib"` in the plan, every inline function (a method written in its
  class, an inline function in a header, a template instance) stopped
  the build with "unaccounted code or unsupported inline definitions".
  The builder now walks such code as it does with a library, and links
  no library. A C++ product without one is freestanding, compiled with
  `-fno-rtti -fno-exceptions`. A reference to the C++ support library
  (`__cxa_pure_virtual`, `operator delete`) that the product does not
  define stops the build, named.

- **A Shield library names what the compiler emits for it.** A library
  without `"stdlib"` may call `memcpy`, `memset`, `memmove` or the
  128-bit division helpers, which the compiler emits for struct copies
  and wide arithmetic, and which the client's link supplies. They passed
  unnamed. The report and the result's `external` now name them, and
  the receipt lists each as `shield-compiler-support`.

- **A Shield library product whose members share data builds.** A
  virtual table or a constant table defined in one member and used in
  another stopped the build as a dependency outside the library; it is
  the library's own.

- **A Shield plan may name include directories.** `"includes":
  ["include"]` gives each directory, against the plan's folder, to the
  compiler as `-I`; its headers are the project's and are analysed. A
  project with headers outside the sources' folders could not be built
  before.

- **Trusted code may be part of a Shield product.** A `PORK_TRUSTED`
  function inside the product no longer prevents a level: it has no
  level, neither raises nor lowers the product's, and is not limiting.
  With trust, the verdict line counts it, as in `Shield: stone, 2 trusted
  functions, 1 trusted field, 1 declared effect`, and the report names
  each trusted function and field and each `PORK_EFFECT`. A trusted
  function is shown with the SHA-256 of its definition's text.
  `--shield-json` has a new `trusted` object, and a trusted function's
  row has `body_sha256` and `declared_effect`. A product of trusted
  functions only still has no level. A script that reads the level from
  the line has to allow the counts after it.

- **Shield takes `--contracts`, and a product keeps the level its
  proofs reach over a trusted contract (SHD-13).** A trusted function's
  callers in a product are Silver or Gold when its contract is given;
  the verdict line counts the trusted contracts (`Shield: silver, 1
  trusted function, 1 trusted contract`), the report names each with its
  file and the file's SHA-256, and `--shield-json` lists them under
  `trusted` as `contracts`.

- **A Shield specification is analysed.** The plan's `specification`
  sources (a Diamond reference not linked in) were listed but not given
  to the analysis, so a product function with `PORK_EQUIVALENT` against
  one stayed Stone under every level ("missing executable body"). They
  are now analysed with the product, count for no level, and are bound
  in the inventory by the digest of their text: a changed reference is a
  changed build input.

- **A Shield delivery has its symbol table.** `symbols.json` lists each
  global name the product's objects define or refer to, with the objects
  that define it and refer to it, whether it is exported, and the named
  library file (or `start.o`, `runtime.o`) that provides it, so a reader
  can see why `strlen` counted as glibc's.

### Shield: the code a product reaches

Code the compiler emits beside the functions a product writes is matched
to the function whose verdict covers it, or named as a gap.

- **Inline code of the project counts in a Shield product when the
  analysis found it Stone.** A constructor written in its class, an
  inline member or free function, a template instance and a
  specialization in namespace std (`std::less<Mine>`) that the product's
  code reaches now have a row of their own and count for the level,
  where they gave no level before. One that is not Stone gives no level,
  as any product function. One inline function in several objects is
  one row. A member function defined outside its
  class is matched the same way, also without a standard library, where
  it gave no level before.

- **The special members the compiler writes for a project type count in
  a Shield product.** An implicit or defaulted copy, move, destructor or
  default constructor of a type with a std::string member, reached from
  the product's code, now has a row of its own, Stone when its members'
  are, where it gave no level before ("code of the project that is no
  product function"). Plain runs are unchanged.

- **A constructor or destructor defined outside its class no longer stops
  a Shield build.** Clang emits the complete-object constructor as an
  alias of the base-object one, and the builder stopped with
  "unaccounted code or unsupported inline definitions". It now compiles
  them as two functions, which are one row (SHD-2). A library function
  called in a constructor's member initializers counts as a call the
  analysis saw, as one in its body does. A virtual destructor's deleting
  form joins its row when it only runs the destructor and operator
  delete.

- **A class that implements two interfaces can be a Shield product.** The
  thunk the compiler emits for the second base, which adjusts `this` and
  jumps to the override, gave no level ("no verdict of its own"). It now
  joins the override's row when its machine code does only that. A
  covariant return thunk is still a gap.

- **Code a virtual table alone refers to no longer stops a Shield
  build.** The project's virtual tables are roots of the builder's walk:
  a virtual destructor only its table names has a row of its own when the
  analysis has a verdict for it, and is a gap with its name when it has
  none (an implicit one).

- **Code no product function reaches gives no level instead of stopping
  the build.** A Shield build with a standard library stopped with "code
  no product function reaches in unitN.o: ..." or "the virtual table ...
  names library code: ..."; the build now succeeds, and `--shield` gives
  no level with the same reason. The inventory
  holds each object's symbols and relocations, and Pork draws
  the classes of SHD-15 from them; the results are otherwise unchanged.

- **A lambda passed to a std algorithm no longer costs a Shield product
  its level.** The lambda's call operator, which std code calls, gave
  "no verdict of its own". It now joins the row of the function that
  writes it, whose analysis read the lambda's body. That row is Stone at
  most. A generic lambda and a lambda converted to a function pointer
  still give no level.

- **A lambda that stays in its function keeps that function's Shield
  level.** A lambda called right where it is written, or a local lambda
  that is only called, can be reached by no other code, and the
  function's Silver or Gold proof checks it at each of its calls. Such a
  row is no longer capped at Stone. One lambda that leaves the function,
  such as one given to std code, keeps the cap.

- **A function with two lambdas, one given to std code, no longer costs
  a Shield product its level.** The compiler numbers a function's
  lambdas in the order it first names them, and the analysis numbered
  them differently. The std call with the lambda was then "a call the
  analysis did not see". Calls are now matched with the lambda's number
  left out. The name still says which function's lambda it is.

### Changes to the output

- **Each assumption in `--verdicts-out` says where it comes from.** Every
  entry of `assuming` has a `source` beside its `kind`: `analysis`,
  `attribute` (`PORK_TRUSTED`, a trusted field), `trust list`, `contract`
  or `receipt`. The report text is unchanged.

- **An inherited constructor is named as the constructor it is.** With
  `using Base::Base;` in `Derived`, the constructor was named
  `Derived::Base` in verdicts, callers' reasons and Shield rows, which
  reads like a member called `Base`. It is now `Derived::Derived
  (inherited from Base::Base)`.

- **Shield rows that read the same are told apart.** Two constructors
  of one class, or overloads, were both shown as `Row::Row`. Such rows
  now carry their parameter types, `Row::Row(int)` and
  `Row::Row(const Row &)`, in the report and the JSON form.

- **A function that is not Stone no longer lists the library calls the
  analysis saw as unseen.** Every library call of such a function was
  shown as `calls ..., which the analysis of fill did not see`. It had
  no level for its verdict's reason. Only a call the analysis did not
  see is listed now.

- **Every level word comes from one table** (`core/Levels.hpp`): the
  report, the JSON output, receipts and Shield print the same words. A
  reason from the Shield builder is no longer printed with its prefix
  twice (`Shield unavailable: Shield unavailable: ...`).

### Fixes

- **The prover's memory limit is set on the prover, not on a copy of
  pork.** The limit was set in the forked copy of pork just before it
  became the prover, and that copy still allocates. In a sanitizer build,
  whose reserved memory is far above any limit, that allocation now and
  then failed, and a function got "no answer" with the sanitizer's "out of
  memory". When prlimit is installed it now sets the limit for the program
  it starts; the limit itself is unchanged.

- **The Shield builder checks that `__assert_fail` itself traps.** It
  looked for a `ud2` anywhere in the linked runtime, so one in `memset`
  would have passed an `__assert_fail` that returns. It now follows
  `__assert_fail`'s own instructions from its entry: every path must
  reach the trap before a return or a jump out of it (SHD-7).

- **A static lambda is not a mutable lambda.** A C++23 lambda with a
  `static` call operator (`[](int y) static { ... }`) was refused as
  "mutable lambda (state between calls)", since such an operator is not
  const. It captures nothing and has no state, and is now judged as the
  same lambda without `static`, also as a task, a std::function and an
  algorithm's argument (STN-40).

- **A lambda called through a closure made from its type is translated.**
  `decltype(f){}(x)`, and `F{}(x)` in a template instantiated with a
  lambda's type, gave C that did not compile ("an error in pork's
  translation"), so the function was Stone. Only a lambda that captures
  nothing can be made that way, and the call is now its function of the
  arguments; its body is proved as at any call (SLV-199). A call through
  another closure object (one a function returns, a member) is refused
  with that reason.

### Corrections to the 0.16.0 notes

- **The proved runtime for Shield**: the notes said the builder "proves
  each body" of the runtime. It proves `memcpy`, `memmove` and `memset`.
  The assert handler has no proof: the builder checks in the linked
  product that it makes no call and, as of this release, that every path
  through it reaches its trap. The Shield document and
  SHD-7 now say so.

### Building and testing pork

- **pork's own code compiles without warnings** under `-Wall -Wextra
  -Wpedantic`. The CMake option `-DPORK_WERROR=ON` makes a warning an
  error; it is off by default.
- **The test suite runs where ESBMC is not installed.** The self-test of
  the standalone Silver tests and its simulated fault groups failed
  without it; they need no prover and now pass. The tests that run ESBMC
  are skipped, as before.
- **Two tests no longer depend on how busy the machine is.** The
  ThreadSanitizer test of the runtime oracle saw one of its two races
  only on some schedules, and two corpus proofs that take most of the
  default time limit have a longer one. The limit itself is still wall
  time: a Silver proof that finishes close to `--silver-timeout` can get
  another answer on a busy or slower machine.
- **The container notes say what differs with Podman** (the base image's
  full name, `--user`, the SELinux mount option). They have not been
  tried with Podman.

## 0.16.0

Changes since 0.15.0.

### Changes that may change a verdict or stop a run

Stone rejects more than it did, compiler warnings are no longer shown by
default, and a receipt carries less on its own word. Read this section
before upgrading a project that is checked in a build.

- Silver with CBMC now defaults to `--silver-auto`. Use
  `--silver-auto=false` for the previous strategy. Silver queries for
  one function share an active time budget of 30 seconds at quick effort.
  `--silver-budget=N` sets seconds and zero removes this shared limit.
  `--silver-timeout` still limits each attempt.

- A `--contracts` file that defines a function which `contracts/std.c`,
  another `--contracts` file or a receipt also defines stops the run:
  `--contracts: 'std__round__double' has a contract in both ... and ...`.
  Both files went to the prover, which used one of the two definitions
  without saying which. A contract of your own for a function that pork has since got a
  contract for has to be removed.

- **A range whose end lies before its start is not Stone (STN-191).**
  `std::find(std::end(a), std::begin(a), x)` on an array whose length is
  in its type is undefined whatever the elements are, and was Stone. Every
  call of a std function, member or constructor now checks the ranges it
  takes: two positions of one array with the first after the last are a
  reason that names the array and both elements. The check sees a
  built-in array, a `std::array` and a class derived from one, and every
  spelling of a position: `std::begin`/`std::end` and the `c` forms, the
  members, `a.data() + k`, `&a[k]`, `&a.at(k)`, `&std::get<k>(a)`,
  `std::addressof`, `std::next`/`std::prev` and their `std::ranges`
  forms, a local pointer that holds one of these (also assigned in a
  branch or a loop), and each arm of `c ? x : y`. A bound with more
  possible positions than Stone follows is rejected too. A range whose
  length is known only at run time (`v.end(), v.begin()` on a
  `std::vector`) is wrong only for a non-empty container and stays
  Silver's. To go backwards, use `rbegin()`/`rend()` or
  `std::views::reverse`.

- **An attribute or pragma that Stone does not know rejects the function
  (STN-251).** An attribute or pragma can change what the code means, so
  one that is not on the list in `summaries/attributes.txt` makes the
  function not Stone, with its name in the reason (`attribute
  'gnu::flatten' on the function 'flat'`). The list holds the attributes
  and pragmas whose meaning the rules account for; an addition is one
  line there. An attribute that the compiler ignores on a
  declaration counts for each declarator it applies to, also for a local
  declaration of a function defined in another unit.

- **A write through a pointer argument is a side effect (STN-21).** A
  call that may write through a pointer it is given
  (`std::stoi(s, &n)`) is a call with a side effect, so
  `std::stoi(s, &n) + static_cast<int>(n)` is rejected as an unsequenced
  read and write. Write the call as its own statement. A std function
  that only reads through its pointer or its range (`std::string(p, q)`,
  `std::find(a.data(), a.data() + n, x)`, `std::get_if<T>(&v)`) is no
  such write.

- **`*s.begin()` needs a test of emptiness where the iterator is a
  pointer (STN-89).** `begin()` of a `std::string_view` or a
  `std::initializer_list` is `data()`: null when the object may be empty.
  Reading through it, or through `end() - 1`, is rejected unless the
  object is known not to be empty: after `if (s.empty()) return;`, a
  test of `size()`, `std::empty`, `begin() != end()`, or for a constant
  local built from a list with elements. The same now holds for
  `std::ranges::data`, `std::ranges::begin` and `std::ranges::end`, which
  answer as the members they stand for, and a pointer stepped with
  `std::ranges::next` or `std::ranges::prev` may be null as one stepped
  with `std::next` is. A range-for and the algorithms are unchanged.

- **A C function declared with different types in two units is not
  Stone (STN-94).** `double f(int);` in one unit and `int f(int)` defined
  in another link without a diagnostic and are undefined. Each unit now
  records the type it declares for every function with C linkage; where
  two units differ, the function and every function that reaches it are
  rejected.

- **A pork mark where no rule reads it is an error (STN-259).**
  `PORK_TRUSTED` on a variable, `PORK_STONE` on a type alias, a mark on a
  lambda and a misspelled `pork::` annotation were accepted without
  effect. Each is now an analysis error at the mark.

- **A receipt's trusted functions, operators and fields need the
  client's trust (STN-228).** See "Receipts for libraries" below.

- **A `std::length_error` from a size that is not known to fit is an
  exit in Bronze (BRZ-2).** See "Bronze" below.

### Changes to the output

- **The compiler's own warnings are hidden (`--compiler-warnings`).** The
  flags in `compile_commands.json` (`-Wall`, `-Wextra`) made the compiler
  print its warnings in the middle of the report, where they read like
  findings. Pork now passes `-w` unless `--compiler-warnings` is given.
  Compile errors are shown as before, and Pork's own warnings are not
  compiler diagnostics.

- **A reachability query that runs out of budget says which phase
  stopped.** With ESBMC, an interrupted query gave advice about dead
  code. The report now names the phase that ran out, in the text and in
  `--verdicts-out`, and keeps the limits of the answer.

- `--verdicts-out` has the findings of a function as fields: a list
  `findings` with the file, line, text, kind and tip of each (all of them,
  with either value of `--silver-findings`), `not_silver` (the kind in
  parentheses), `unchecked`, `help` and, with `--silver-counterexample`,
  `model_inputs`. A script no longer has to read them out of the verdict
  text (docs/verdicts.md).

- `--silver-counterexample` shows the size of a `std::string`,
  `std::vector`, `std::string_view` or `std::span` input
  (`a.size() = 0`) and names the inputs it has no value for on a last
  line, `(inputs not shown: this, b)`. A finding whose inputs were all
  objects showed nothing, as if the option had no effect.

- The `limit:` line under a `std::span` whose fixed extent is above the
  model's sizes, and under a string built from more characters than the
  model holds, now names the size and the option that fits it
  (`rerun with ... --vector-bound=48`). Before, it said `--vector-bound=0`
  (SLV-188).

### Trusted code and handles of other libraries

- **A trusted field holds a library's handle (STN-257).** A class that
  keeps a C library's handle (a `void*`, a pointer to an opaque struct, a
  file descriptor) in a field could not be used by any checked function.
  `PORK_TRUSTED` on the field leaves it out of the type rules when the
  class keeps it to itself: the field is private and not mutable, the
  class has no friends, only `PORK_TRUSTED` member functions name it,
  each constructor is trusted or the field has an initializer, copy and
  move are deleted or trusted, and a written destructor is trusted. The
  verdicts that rely on it say `assuming trusted field C::f`, and the
  summary counts the trusted fields. When a condition fails the type is
  rejected with that condition, so the mark is never without effect.

- **`PORK_EFFECT`: a trusted function declares its effect (STN-258).** A
  call of a trusted function is checked against the worst case: every
  argument may be written and a loan of each kept. `PORK_EFFECT(reads)`
  and `PORK_EFFECT(self)` beside `PORK_TRUSTED` tell the loan model what
  the function does, in the words of the std summaries, and every
  caller's verdict names what was declared. A call with the class named
  (`b.Base::f(v)`) uses the effect of exactly that function. The
  reference says why the claim is easier to get wrong than
  `PORK_TRUSTED`.

- **A `std::unique_ptr` with a deleter of the program owns an opaque
  handle (STN-89).** `std::unique_ptr<T, D>` with a `T` the program never
  defines and a deleter class `D` of its own is a type of Stone, with no
  mark: checked code cannot read or write through it, and destroying it
  calls `D`, which is checked where it runs.

### Experimental levels

- **`--silver-auto`: one option for the optional Silver strategies.**
  It turns on the extra induction forms, `--silver-solver=auto` and
  `--silver-find-bound` together. It is on by default for Silver with
  CBMC; `--silver-auto=false` gives the previous chain. An option given
  explicitly wins over the preset, and a suggested bound never raises a
  level. Each attempt keeps its own time
  limit, so a run takes longer. See the
  [reference](docs/reference.md#combined-silver-preset).
- **Automatic solver selection for Diamond arithmetic.** With
  `--silver-solver=auto`, CBMC prefers an installed Bitwuzla for equality
  queries involving variable integer divisors or unsigned products of
  two nonconstant operands. See the [solver rules](docs/reference.md#provers-and-solvers).

- **Pork Gold (`--gold`).** Silver, and one more question per function
  with an explicit `PORK_POST`: can an allowed input and another result
  break it? A proved witness gives `gold`; a postcondition that rules out
  no result gives `silver: not gold: POST excludes no output in the
  model`. Gold keeps Silver's assumptions and size bound and never
  changes a Silver verdict. [Pork Gold](examples/gold/README.md)
- **Gold reports whether the postcondition fixes the result.** For a
  function with a scalar result and no other output to vary, `--gold`
  asks one more question: can two different return values satisfy every
  `PORK_POST` for the same input? The report has a line under the verdict,
  `POST return values per input: at-most-one` or `multiple` with the two
  results, and `--verdicts-out` has the field `return_uniqueness`. It
  covers integers, enums and float and double compared by their bits,
  and it never changes the level. [Pork Gold](examples/gold/README.md)
- **Pork Diamond (`--diamond`).** `PORK_EQUIVALENT(reference)` before a
  function declares that it replaces the reference. Silver proves that
  both return the same observable result for every input the reference
  allows, and a difference keeps the function from Silver; with
  `--diamond`, such a relation with a Gold witness and no size bound gives
  `diamond`. The detail line names where the relation was declared as
  `file:line:column`. [Pork Diamond](docs/diamond.md)
- **Diamond for more receivers and for a buffer given two ways.** A
  member function is compared with its reference when the class is
  trivially copyable and standard-layout with only plain integer fields,
  private ones too (DIA-4). A free function taking `const T*` and
  `std::size_t` is compared with a reference taking a
  `std::span<const T>` over the same integer elements, and a difference
  names the index and value of each element (DIA-1, DIA-3).
  [Pork Diamond](docs/diamond.md)
- **Diamond with division or remainder by a constant.** A comparison of
  two bodies that divide or take a remainder by a constant that is not a
  power of two, as in `x % 100 + y % 100`, ran into the time limit with
  the SAT solver although the bodies compute the same. For such a
  comparison the default solver and `--silver-solver=auto` now use
  Bitwuzla through CBMC when it is on `PATH`. The inputs, the overflow
  checks and the equality assertion are the same. A solver named
  explicitly and a conflict limit keep their behaviour, and without
  Bitwuzla the usual solver is used.
- **Diamond compares functions that read the same array or span.** Two
  free functions with the same integer result and a like read-only
  buffer, a `std::span<const T>` or a `const std::array<T, N>&` over
  integer elements, are compared on the same arbitrary elements. A
  difference, or an input the replacement does not allow, shows every
  element of the common input in index order (DIA-1, DIA-3, DIA-6).
  A writable buffer and more than one buffer are not compared.
- **Diamond says first when the reference is not Stone.** When the
  reference of a `PORK_EQUIVALENT` is not Stone, the comparison names the
  reference and its reason, in the text and in `--verdicts-out`, before
  any limit of the replacement's own body. What a proof needs is the
  same. [Pork Diamond](docs/diamond.md)
- **Diamond compares loops over the input span.** A range-for or an
  indexed loop up to `v.size()` straight over a span parameter no longer
  leaves the comparison `unknown`: Diamond runs the loop bodies
  themselves in a copy of the program, without induction assumptions,
  and checks the whole body again. A search loop, or an assumption left
  in the body, still blocks the comparison. [Pork Diamond](docs/diamond.md)
- **Experimental induction and a solver portfolio in Silver, off by
  default.** Four options, with CBMC:
  `--silver-accumulator-induction` checks an inferred bound for an
  integer count or shifted sum in a loop with a fixed number of rounds;
  `--silver-slice-induction` proves guarded slices, prefixes, table fills
  and loops over a whole vector by induction, for any size;
  `--silver-loop-generator=builtin|eldarica|golem|spacer` searches for a
  loop invariant and checks it apart;
  `--silver-solver=auto` runs the same generated C once more with the
  built-in MiniSAT after a timeout. A proof that does not hold falls back
  to the ordinary model, and none of them changes a verdict when it is
  not given. [Reference](docs/reference.md)
- **Pork Shield (`--shield=DIR`).** The level of one built executable: a
  builder (`app/shield_build.py`) records every object and function the
  linker put into it, Pork analyses the reproduced build, and the
  executable gets the lowest level among its functions, or none while one
  is unobserved, trusted or rejected. The first profile is small static
  x86-64 Linux programs built with Clang 23. [Pork Shield](docs/shield.md)
- **Local ownership (`--local-owners`).** `new` and `delete` of a scalar
  within one function, handed to and from functions whose ownership can be
  followed (STN-244). [Local ownership](docs/local-ownership.md)
- **`--silver-small-witness`: a one-element try for witnesses.** For a
  `std::vector` of records among the inputs, the questions that only
  need one input, a witness for the preconditions and the reachability
  markers, are first tried with one element and a short limit. When that
  does not answer, the original question runs. The safety proof always
  uses the whole model. Off by default and not part of `--silver-auto`.
- **`--silver-prepass=off|samples|interval|quick`: an optional stage
  before the Silver proof chain.** With CBMC, `samples` first asks an
  extra, short question with the floating-point inputs restricted to
  simple values. A finding counts only when the ordinary chain reports
  the same file, line and diagnostic, so the verdicts are those of the
  ordinary chain. Off by default and not part of `--silver-auto`. See
  [Experimental Silver prepass](docs/reference.md#experimental-silver-prepass).
- **More sample values in `--silver-prepass=samples`.** `float` and
  `double` inputs are tried with small integers, both zeros, tenths, the
  finite extremes, subnormal numbers, and the numeric literals of the
  program with their nearest neighbours. The selection is limited and
  can miss a case, which the ordinary chain then decides.
- **`--silver-prepass=interval` proves closed floating-point
  arithmetic by intervals.** A proof program that is one pure expression
  over a finite `float` or `double` range is proved with directed
  rounding in the source type. Anything else, including a possible
  division by zero or overflow, goes on to the ordinary chain.
  `quick` tries samples and then intervals.
- **Short strings in `--silver-prepass=samples`.** Direct
  `std::string` and `std::string_view` inputs are sampled within the
  size limits of the original model, over the first positions and the
  last byte, with embedded NUL and high bytes among the values.
- **Byte values for string samples follow the program.** The sampled
  bytes are split at the integer constants that the translated
  conditions compare with, and at the sign bit, keeping both sides of
  each boundary. This only guides the search.
- **`--silver-prepass=interval` tries induction for string scans.** A
  loop of the form `while (i < s.size() && predicate) ++i;` over a
  `std::string` or `std::string_view`, with a read-only predicate, is
  checked for an arbitrary index at the root of the proof. Callers and
  reachability use the ordinary loop, and a failed induction is retried
  with unrolling.
- **`--silver-racers=a,b`: two CBMC solvers race on each selected
  function.** Each participant runs a complete Silver proof with the
  same input bounds, and the first complete verdict or finding stops the
  others. A model limit or a missing answer allows a second round with
  more working space (`--silver-retry-growth`) and a longer deadline.
  Off unless the option is given. See
  [Parallel Silver portfolio](docs/reference.md#parallel-silver-portfolio-experimental).
- **The race remembers which solver and working space answered.** A
  later run of the same function starts with that choice. The
  preference only orders the attempts and never replaces a proof: the
  proof cache validates programs, versions and options as before.
- **The race coordinates dependencies.** A program with a
  `PORK_EQUIVALENT` replacement is analysed jointly with the first
  solver, each model gets its own imported step contracts, and saved
  answers of functions that were not selected are read per model and
  participant without starting a solver. A function with
  `PORK_PROVED_FOR` keeps time in the second round for the bounded proof.
- **`--silver-gpu=hunt`: a proof of concept of an OpenCL search for
  counterexamples.** In a build configured with `PORK_OPENCL=ON`, a
  helper program searches for failing inputs on a graphics card, and
  CBMC checks every candidate before it is reported. With
  `--silver-racers` the search is a shared precheck of the race. Off by
  default; a build without the option, or a machine without a device,
  uses the ordinary search.

- `--silver-racers` accepts `esbmc-cpp-native` beside its CBMC solvers
  (experimental). For a function in the standalone integer domain, the
  standalone ESBMC C++ proof then competes for Silver in both rounds. Only
  a complete proof can win. It is saved with the standalone proofs, apart
  from the answers of the CBMC solvers. The default Silver run does not use it.

- `--silver-induction-stats` shows loop matches and retries by unrolling.
  The experimental induction options enable this report automatically.

- The OpenCL search (`--silver-gpu=hunt`) runs programs with a string
  literal used as a value, a temporary in a full expression, a `long
  double`, a pointer parameter that may be null, a call through an
  interface that gives nothing back, a `try` block with its handlers, an
  output statement (`std::cout << x`), a vector or a span whose storage
  has the size an input says, `memcpy` and `memset` of bytes between
  objects of different types, and arrays of more than 256 elements (with
  their first 256). A finding in a program whose harness has a free value
  that is not an input no longer turns the search off for the rest of the
  run. With `PORK_GPU_WHY=1` every reason for
  a program outside the search says what the program has; many said only
  where in the helper it was refused.

- The OpenCL search (`--silver-gpu=hunt`) runs a program that calls a
  function it only declares, as a trusted function without a contract
  (`std::exp`), when the arguments and the result are numbers: the result
  is sampled. Such a program was `unsupported`.

- The OpenCL search (`--silver-gpu=hunt`) runs programs that read the bits
  of a floating-point value (`std::bit_cast`, and the contracts of
  `std::signbit`, `std::copysign` and `std::pow`) and programs with an
  infinity as a value; they were `unsupported`. `PORK_GPU_WHY=1` now shows
  the reason for an unsupported program when the helper runs under `pork`,
  with the name of the function; the line never arrived.

- **Shield builds a C product.** The build plan takes
  `"language": "c11"`, `"c23"` or `"c++23"` (the default). A C product
  has `.c` sources, built and preprocessed in that standard; the GNU
  dialects are not accepted. One product has one language.

- **A proved runtime for Shield.** A Shield product links no C library,
  but a struct copy or a zeroing calls `memcpy` or `memset`, and
  `<assert.h>` calls `__assert_fail`. With `"runtime": true` in the plan
  the builder links Pork's own `memcpy`, `memmove`, `memset` and assert
  handler, built freestanding, and proves each body for every length
  against the C standard's meaning. After linking it checks that the
  runtime functions in the product make no calls.

- **A template for unbounded contract proofs.** `app/contract_proof.py`
  runs the proof of a function against its contract and refuses the ways
  such a proof passes while proving nothing: a harness that does not call
  the function, a loop without a contract, a quantifier. It then breaks
  the body in the ways a mutants file lists and requires each broken body
  to fail. The Shield runtime is proved through it.

### Receipts for libraries

- **A Silver receipt names the contract files it was proved with.** A
  receipt written with `--silver` has a comment for `std.c` and for each
  `--contracts` file, in order, with the file name and the SHA-256 of
  its contents: `# contract std.c sha256 …`. The lines are information to
  compare by hand: Pork does not check them when it reads a receipt, and
  it reads older receipts without them (STN-228).

- **A receipt holds only the functions the library defines.**
  `--receipt-out` listed every exported function the analysis read, also
  those the library file does not link in. Pork now reads the symbols the
  `--receipt-library` file defines (an archive, an object file or a
  shared library) and keeps a function only when one of its linker names
  is among them; the others are left out with a note.

- **Trust named in a receipt is the client's to give.** A verdict in a
  receipt that rests on a trusted function, a trusted conversion
  operator or a trusted field of the library is used only when the
  client's own trust file names it (`C::f`, or a pattern). An assumption
  of a kind the client's Pork does not know is rejected.

- **One contract per function, also across receipts.** A receipt's
  contract is compared with `contracts/std.c` also when no `--contracts`
  file is given, and two receipts with different contracts for one
  function, or with contracts of two functions under one C name, stop
  `--silver`. The same receipt twice, and one library analysed in two
  directories, are accepted. `--receipt-out` stops before it writes a
  receipt with a contract under a name `std.c` defines. The check reads
  the files as each prover that will use them does, with plain `char`
  signed and unsigned; a contract file the prover cannot read stops the
  run with CBMC and is named in a warning with another prover. The
  readings are saved with the Silver cache.

### Tools

- **`tools/contract_mutations.py`.** Runs a hand-written plan of edits
  to function bodies, one edit per temporary copy, and records for each
  whether the function's `PORK_POST` or another check stops it or the
  edit survives. The whole plan is validated before the first proof.
  [Which changes does a contract detect?](docs/contract-mutations.md)

- **`tests/check_corpus.py --only`** runs single corpus cases, and fails
  when none of the named cases ran.

### Documentation

- The README, the reference, the quick start, the coverage page, the
  analysis flow and the verification confidence page describe Gold,
  Diamond and Shield, and the README's examples show the current output.
- Two more showcases: `examples/showcase/gold.cpp`, a postcondition that
  promises nothing, and `examples/showcase/diamond.cpp`, a fast version of
  a function that differs from its reference at one input. A test runs
  every showcase file.
- The quick start explains when a local scalar needs an initializer and
  when an assignment on every path is enough.
- The quick start explains how Bronze appears in the verdicts and in the
  totals of a `--silver` run.

- "Writing code that Silver can prove" shows a bound that follows from the
  preconditions but gets no answer (a share `amount * part / whole` with
  `part <= whole`), and the guard that makes it provable, with what was
  measured. New example `examples/guard_quotient.cpp`.

- "Writing code that Silver can prove" says more about helpers with
  contracts: state what the helper guarantees and not a rounded
  intermediate value, expect the helper itself to stay expensive, start
  with the function a chain relies on, and how to check what the split
  costs at run time. New example `examples/guaranteed_contract.cpp`.

- A view read after a call on a port: the loan error for a port held as a
  field now says the same as for a port passed as a parameter, and names the
  field (`calls 'Log::write' on 'log_', which reaches a polymorphic object
  and may change 'text[*]' while 'text' borrows it and is used later`). Both
  name the new help entry HLP-PORT-1. The new page
  [What Stone sees](docs/what_stone_sees.md) explains the verdict with a
  program where the read goes wrong, and says what to write instead. No
  verdict changes.

### Stone

- **`--stone-strict`: implicit conversions that may lose a value
  (STN-19).** An option, off by default. It checks implicit numeric
  conversions against the range of the target type, with exact values
  for constants: in returns, arguments, initializers, comparisons,
  assignments (also compound ones) and lambdas. A written cast and a
  test of truth are not such a conversion.

- **`argv[k]` wherever the flow shows `k < argc`.** `main` could read
  `argv[k]` only after one guard `if (argc < n) return ...;`. The bounds
  now come from every comparison of `argc` with a constant that is a
  branch, so `if (argc > 1) name = std::string(argv[1]);`,
  `argc > 2 && std::string(argv[2]) == "-v"` and
  `for (int i = 1; i < argc; ++i)` are accepted. The text may also be
  printed with `<<`.

- **A private accessor of a port array (STN-51).** A private,
  non-virtual member function that returns `I&` and whose body is
  `return ports_[i];` is Stone, and a call of it is that element at the
  caller. Before, `ports_[i].get()` had to be written at each call.

- **A `T&&` parameter.** `void set(std::string&& s)`, a sink and a
  forwarding reference with `std::forward` are analysed as a `T&`
  parameter; `std::move` from it follows the rules of a move source.
  Silver does not translate these parameters yet and says so.

- **Built-in arrays of types with code of their own (STN-75).** A
  built-in array of `std::string`, `std::vector` or a struct with its
  own destructor is an owned array, as a `std::array` of it is.

- **Streams.** A standard `<<` returns the stream and keeps no loan of
  what it writes, and a function may return its `std::ostream&`
  parameter (STN-170). A read that is a statement
  (`std::cin >> a; if (!std::cin) return 0;`) assigns its target on the
  path where the stream has not failed, as `if (in >> a)` does.

- **A call given as a value runs before the call that takes it.**
  `std::mt19937 gen(rd())` was rejected as two calls with side effects in
  one expression. A call given by value or as `const T&` to a free
  function or a constructor runs to its end first.

- **Views called as functions (STN-35).** A range-for over
  `std::views::reverse(a)`, `std::views::take(v, n)` and the other
  adaptors in their call form is the same view as the one written with
  `|`, with the same checks, over a built-in array as over a
  `std::array`.

- **More of std is known.** `std::ranges::find_last`, `find_last_if`
  and `find_last_if_not`, with a range and with two iterators;
  `std::as_const` of a built-in array is the same array; `std::data` of
  a built-in array or a `std::array` is a borrowed start position;
  `std::make_pair` and `std::make_tuple` as an argument change nothing;
  `NULL` is accepted where it is converted to a pointer (STN-18).

- **Positions that are known not to be null.** `std::prev(std::end(a), k)`
  with a constant `k` within the array is a step back into it, also with
  `std::ranges::prev`, and `std::next`/`std::prev` that land on an
  element give a pointer that is not null. `std::data(v)` and
  `std::ranges::data(v)` follow a test of emptiness as `v.data()` does
  (STN-112), and `v.data()` is not null right after `push_back` or
  `emplace_back`. A write through `std::begin(a)` belongs to the
  expression around it, as `a[0] = 5` does.

- **A call that runs one analysed body uses its summary (STN-62).** A
  call with the class named (`b.Base::h(v)`) or of a non-virtual member
  on a polymorphic object was checked as a dispatching call. It now uses
  the summary of the body it runs.

- **The iterator roles of thirteen more algorithms (STN-77), and loans
  of inserted elements (STN-117).**

- **An incomplete erase-remove call is explained (STN-85).** The reason
  for `v.erase(std::remove(...))` without the end says what is missing.

- **A borrower that is not read later** is not live where its scope and
  the scope of what it borrows end together.

- **Constants that point into string literals.** A constant with static
  storage whose every address points into a string literal is a constant:
  `constexpr std::string_view name = "pork";`, an array of them, a class
  with such a field, and `constexpr const char* text = "text";`, also as
  static locals. A view of a buffer or of a constant array stays rejected,
  and the reason names the variable (STN-22).
- **Reasons that name the state outside the function.** A use of `errno`,
  a lock guard of a mutex that is no field of a self-locking class, and a
  non-const call on the reference returned by a call without arguments,
  as in `Registry::instance().add(v)`, are rejected as before, with
  reasons that say what the state is (STN-22, STN-238, STN-26).
- **Self-locking objects with static storage (experiment).** An object of
  a self-locking class may be a global, a static data member or a static
  local handed out by a function, as in
  `static Registry& instance() { static Registry r; return r; }`, when it
  has constant initialization or is built at the first call by code of
  the library alone, with the compiler's guard. The verdict names it:
  `stone: assuming shared state Registry::instance()::r`. Bronze does not
  compute the flow where it is used. Only within one translation unit
  (STN-238).

- **A stepped iterator of a std::array.** `src.begin() + from` on an
  array that is not const was rejected as a side effect inside an
  expression, since the iterator is a pointer. A built-in step of a
  container's own pointer iterator is now followed back to `begin()` as
  the step of an iterator class is, so
  `std::copy_n(src.begin() + from, 4, out.begin())` is Stone. Overlap is
  still checked, and `data() + n` stays pointer arithmetic (STN-39,
  STN-78).

- **A writer with one span copies from an array passed by reference.**
  A class with a single writable span of arithmetic elements, and
  otherwise only numbers and enums, may copy into it from another object
  taken by reference: `std::copy_n(src.begin(), n, out_.begin())` in a
  member function is Stone. The separation is checked where the function
  is called: a caller that passes the buffer the span points into is
  rejected, `the span held by the receiver of 'Writer::put' may point
  into the buffer 'a'`. Storage behind a shared owner, or moved into the
  same call, gives no separation (STN-239).
- **The reason for iterator arguments that may overlap.** When two
  iterator arguments of an algorithm may point into the same object, the
  reason names both places and says what to do: `may point into the same
  object ('src[*]' and 'what *this holds[*]'). The algorithm may write through
  one of them. Use iterators into separate objects`. The verdicts are the
  same (STN-77).

- **A span copied into a string more than once.** `s.append_range(part)`
  with a named span of characters left a loan of the string in the span,
  so a second `append_range` or `assign_range` from the same span was
  rejected as overlapping the string. The call copies the characters and
  stores nothing in the span. Overlap with the string, and a span whose
  storage the call has changed, are still rejected (STN-93).

- **Help for a `memmove` between parts of buffers.** The reason for a
  `std::memmove` that is not between whole objects now points to
  HLP-MEMCPY-1, as `std::memcpy` does. The entry shows the copy between
  two spans with `std::copy_n`, the form with named subspans and
  `std::ranges::copy` that Silver proves, and what to write for a move
  inside one buffer. The verdicts are the same (STN-17).
- **`--summary=units` names the field that blocks most methods of a
  class.** When the first reason of more than half of a class's reported
  methods is the type of the same field, the summary says so once, with
  the count when it is not all of them.
- **Returning a value field of a borrowed result.** A method that returns
  `at_index(i).x`, where `at_index` returns a const reference into the
  object it was called on, is accepted as `return at_index(i);` already
  was. A local or a temporary as the source is still rejected (STN-10).
- **The reason for a range-for over a field of a call result says what
  the call returned.** When the call returns a reference and not a
  temporary, the reason no longer speaks of a temporary and shows how to
  bind the result before the loop. The loop is rejected as before
  (STN-98).
- **Reading a `std::optional` beside a call with an effect.** A trivial
  copy of `*opt` or `opt.value()` and a read of `opt->field` count as
  reads of the optional, and constructing a `std::optional<T>` directly
  from a call that returns a fresh, trivially copyable `T` keeps the call
  whole. Conversions and writes are checked as before (STN-21).
- **A cursor that holds a string view is not described as possibly
  empty.** For a struct with one `std::string_view` and arithmetic or
  enum fields, the reason for a call that may alias names the viewed
  characters by field instead of saying that what the struct holds may be
  empty. The alias check itself is unchanged.
  [HLP-ALIAS-1](docs/help/HLP-ALIAS-1.md)
- **Reading a pointer field of a const local.** A pointer read from a
  const object, as the `ptr` of a `std::to_chars_result`, may be used in
  a pointer difference (STN-136) and as an endpoint of the source range
  of a std constructor or `std::string::append` (STN-39) without being
  taken as a write through the pointer.
- **Moving out of two different fields of an optional's value.** After
  `std::move(p->name)` on a local or value parameter of type
  `std::optional<T>`, a use of another direct field, `p->value`, is no
  longer a use after move. The whole optional and the moved field are
  still checked for overlap.
- **Moving a field in an `&&`-qualified method.** A non-const method
  qualified with `&&` may move a field of its object, or the value of an
  optional field, out. Later uses of the object and of local aliases are
  followed, and a live loan that overlaps the moved field is rejected
  while a sibling field stays usable (STN-57).
- **More ways to move out of a local `std::optional`.**
  `std::move(*opt)`, `std::move(opt).value()` and `*std::move(opt)` are
  followed like `std::move(opt.value())` was. A live loan of the optional
  or of its value is rejected at the move (STN-57).
- **`std::exchange(opt, std::nullopt)` on an optional that may be
  empty.** The exchange hands over whether the optional had a value
  without reading the value, so it no longer requires a non-empty
  optional. The optional is empty afterwards (STN-175).
- **An exception class of your own may initialize `std::exception`.**
  The constructors and the destructor of the `std::exception` base are in
  the built-in trust list, so no trust file is needed for them (STN-83).
- **An explicitly defaulted move assignment is accepted like the
  implicit one.** `T& operator=(T&&) = default;` was rejected where the
  same class without the line was accepted (STN-72).
- **The reason for a lambda that needs a non-empty pointer names the
  lambda.** When a lambda passed to a generic function dereferences a
  `std::unique_ptr` argument, the reason gives the lambda's location and
  suggests checking the pointer there, besides the call in the generic
  function (STN-89).
- **The reason for an owner of unknown origin says how far it reaches.**
  One place that gives a container a raw pointer affects every function
  using that owner type in the program; the reason now says so and keeps
  the function and location where it happened (STN-186).

- A pointer or reference to a moved local may be used again once the local
  is assigned as a whole (`const auto* p = &v; auto x = std::move(v);
  v = "new"; return *p;`). The assignment has to come before every later
  use of the pointer, on every path, including the paths an exception takes
  to a handler (STN-96).

### Bronze

- **A `std::length_error` from a size that is not known to fit is an
  exit (BRZ-2).** A std call that takes a size (a constructor, `resize`,
  `reserve`, `assign`, `append`, `insert`, `replace`, `rehash`) throws
  `std::length_error` when the size passes `max_size()`. It was taken as
  ending the program, so a caller that catches it saw outputs decided by
  a size the flow did not follow. Such a call is now an exit decided by
  its arguments unless every size is known to fit: a constant within
  `max_size()`, an unsigned value of at most 32 bits, a default
  argument, or `size()` or `length()` of a std object within the
  target's `max_size()`. A count that adds to a size fits only in the
  room above it. The classes and members are data
  (`summaries/std-throws.txt`). `std::bad_alloc` stays an assumption.

### Silver

- **A loop bound taken from a precondition.** For
  `for (int i = 0; i < n; ++i)` with a leading `PORK_PRE(n <= 64)`,
  Silver raises the loop's budget to what the bound needs, up to
  `--max-array-unwind`, so a loop of exactly 64 rounds is proved with the
  default `--unwind`. The bound may be on a parameter or a field, alone
  or in a conjunction, and also serves `while (n > 0 && ...)` with one
  decrement of n. It is never assumed at the loop: the condition, the
  counter and the prover's own unwinding check stay. A larger derived
  bound costs memory and time (SLV-81).
- **The loop limit is reported in steps.** The finding `loop may need
  more than 64 iterations` is now `loop proof reached the unrolling
  limit of 64 steps`: the number is the budget of the proof, a condition
  check included, not how often the loop runs. In `--verdicts-out` the
  unit of such a limit is `steps`. The Silver cache has a new format, so
  earlier entries are proved again.
- **128-bit integers.** `__int128` and `unsigned __int128` are
  translated, with the assumption `target supports __int128` in the
  verdict. Constants, conversion checks, shift distances and indexes keep
  the high bits, a conversion to or from a floating type is checked at
  the limits of the 128-bit type, and Gold and Diamond compare the result
  as one integer (SLV-2, SLV-9, SLV-11).
- **`std::signbit` and `std::copysign`.** Silver has exact models of both
  for `float` and `double`, on the bits, so the sign of a zero and of a
  NaN is kept and a postcondition can say it:
  `PORK_POST(double r, std::signbit(r) == negative)`. No precondition is
  added. Both arguments of `copysign` have the same type (SLV-69).
- **A slice of a span as the range of a range member.** `append_range`,
  `assign_range`, `insert_range`, `prepend_range` and `push_range` are
  translated when the argument is `first`, `last` or `subspan` of a span
  written in the call, as in `v.append_range(in.first(n))`, with the
  slice evaluated once before the destination changes. `std::string`'s
  range members take a span, and `std::inplace_vector` is among the
  containers. Another temporary range gets the advice to name it in a
  local first (SLV-183).

- **`--no-silver-cache` saves what it proves.** The option still reads no
  saved result and proves everything again, but a proof or a finding from
  such a run is now saved and replaces a saved timeout. A timeout from such
  a run is not saved, and a saved proof is never replaced by a timeout. A
  function whose proof is close to the limit no longer stays at a saved
  timeout from one slow run. To leave the saved results untouched, give
  `--silver-cache` an empty directory. (SLV-191)

- **A timeout names products of two values.** When a proof times out and
  the function multiplies two values that the inputs choose, the reason
  names the lines and says that a precondition bounding one of them makes
  the proof smaller. Such products are what the provers handle worst:
  that a product computed in halves equals the whole product is not proved
  in minutes even for two 16-bit values. A few listed values or a small
  bound are proved at once.
  A factor that takes few values is not named: a remainder by a small
  constant, a choice between two constants. The advice on products, loops
  and recursion also names a called function whose body the proof runs
  through, with the file when it is another one.
  [HLP-TIMEOUT-3](docs/help/HLP-TIMEOUT-3.md) (SLV-192)
- **Character classification and number conversions with a base or a
  format.** `std::isspace`, `std::isalpha`, `std::isdigit` and
  `std::isxdigit` have contracts: the argument must be EOF or
  representable as `unsigned char`. `std::from_chars` and `std::to_chars`
  are translated with an explicit base from 2 to 36, and with
  `std::chars_format` where supported. A default-constructed string view
  field is empty, and a constant table may hold views of whole string
  literals.
- **`PORK_PROVED_FOR` when the check of the preconditions times out.**
  The check that some input satisfies the preconditions could run into
  the limit before the bounded proof was tried. A witness already
  verified for the range, which assumes every precondition, is now
  reused in the same model. The safety and reachability checks are kept.
- **Sizes in `PORK_PROVED_FOR`.** The condition may read the size of a
  standard container or view that is a parameter, as in
  `PORK_PROVED_FOR(v.size() <= 8)`. A caller is still checked with the
  body outside the range.
- **`PORK_PROVED_FOR` on the fields of the receiver.** In a method, the
  condition may read the size of a field of the object, also through
  nested fields, as in `PORK_PROVED_FOR(items_.size() <= 4)`.
  `--silver-find-bound` tries such bounds on sequence fields of the
  receiver and suggests one only when it has a witness and a proof.
- **A `PORK_PROVED_FOR` condition that cannot be modelled gives a
  warning.** A condition that calls a method of the program, for
  example, is reported and left out, and the function is analysed as if
  the annotation were absent. A misplaced or repeated annotation is
  still an error.

- `PORK_PROVED_FOR` lets Pork retry a proof within a specified input range
  after a resource limit. Restricted verdicts show the condition in text and
  in the `proved_for` JSON field. See [proof bounds](docs/reference.md#proof-bounds).

- When a restricted proof hits a limit, Pork shows the attempted condition.
  The summary lists restricted proofs. In `--verdicts-out`, compare
  `declared_proved_for` with `proved_for` to see which bounds were needed.

- `--silver-find-bound` can suggest a checked `PORK_PROVED_FOR` after a
  Silver timeout or conflict limit. Errors found during the search are reported.
  After a range that holds, larger ranges are tried within the same budget;
  the largest confirmed one is suggested and the first unconfirmed one is named.
  When the search is skipped or confirms nothing, the reason says why or
  lists the ranges that were tried.

- `std::lround` and `std::llround` have Silver contracts, exact ones: the
  value is known, so `table[std::lround(x)]` is proved from the range of
  `x`. A value that rounds outside `long` (or a NaN) is a finding,
  `precondition of 'std::lround': the rounded value fits in long`.

- `std::pow` has a Silver contract. A function that called it was `not
  silver (not supported): no contract for 'std::pow'`. A NaN result, a
  pole and an overflow are findings (`precondition of 'std::pow': ...`);
  the bound on the overflow is sufficient and not exact, so state a range
  for the arguments with `PORK_PRE`. Of the result Silver knows that it is
  finite and on which side of 1 it is, not its value.

- `std::sin`, `std::cos` and `std::tan` have Silver contracts. A function
  that called one was `not silver (not supported): no contract for
  'std::cos'`. Silver knows that the result is finite, that `sin` and `cos`
  lie in [-1, 1], that `cos` is never zero and that `tan` does not
  overflow, so `1.0 / std::cos(x)` and `std::sin(x) / std::cos(x)` are
  proved; it does not know the value. An infinity as the argument is a
  finding (`precondition of 'std::sin': x is not an infinity`).

- `std::numeric_limits<T>::infinity()` for `float` and `double`, and the
  macros `INFINITY` and `HUGE_VAL`, are translated for Silver as the value.
  A function that started a search for the least value from infinity was
  `not silver (not supported): no contract for
  'std::numeric_limits::infinity'`.

- `std::min`, `std::max` and `std::clamp` have Silver contracts for every
  standard integer type. Before, a call with `unsigned`, `short`, a
  character type or `long long` arguments gave `no contract for 'std::min'`
  (SLV-21).

- Silver translates `std::optional::emplace(v)` with a value of the
  optional's type, and assignment, `reset` and `emplace` on an optional
  inside an element of a `std::array` (`a[i].field = v`). Before, such a
  function was `not silver: cannot translate to C: std::optional::operator=
  is not supported`.

- A type invariant that calls a method of its object is now proved when
  the object holds other objects with invariants. Before, the invariant was
  reported as an error (`invariant of 'T' inside '*this' on entry to ...`).
  Proofs of functions that take such an object with a `std::array` or
  `std::vector` inside are several times smaller: the invariants inside a
  const object are no longer checked again at every return.

- When a line is never reached under a size bound and only inputs that
  break an invariant would reach it within the bound, the reason now says
  so and names the invariant. For a check like `if (!p.sane()) return
  false;` over a `std::vector` of a type with `PORK_INVARIANT(sane())` it
  adds that a check that only repeats the invariant can be removed. The
  verdict and the advice on `--vector-bound` are unchanged.

- **More algorithms on vectors (SLV-95).** Comparing two ranges, with
  the sorted inputs of `std::includes` checked; filtered copies, output
  positions and `std::back_inserter`; the set operations on sorted
  integer vectors; `std::partition`, with every order within a group,
  and `std::stable_partition`.

- **The erase-remove idiom.**
  `a.erase(std::remove(a.begin(), a.end(), x), a.end());`, also with
  `std::remove_if`, is translated as `std::erase` and `std::erase_if`
  when it is a statement on a `std::vector` or `std::string`.

### Fixes

- **The contract files are found from where the binary is.** A source
  tree that was moved kept a binary that looked in the old place, and
  every Silver proof failed as an error in the translation. Pork now looks
  first at the place the build gave the contracts directory relative to
  the binary, then in the directory it was built from. `--version` names
  the directory in use, and `--silver` with no contract files in either
  place stops with one error before any verdict.
- **A vector of elements with an invariant no longer makes small proofs
  slow.** The check of every element's invariant ran as a loop over a
  size the prover does not know, which it expanded up to `--unwind`. The
  loop now carries the bound of the container model, and a sequence
  larger than the bound does not satisfy the check, so a checked prefix
  never stands for the whole sequence. Every live element is still
  checked, also after the container has grown.
- **ESBMC proves a loop that writes a span of any size.** With
  `--silver-prover=esbmc`, a loop that writes the elements of a span was
  proved only up to `--vector-bound`, where CBMC proves it for any size:
  the proof gave the elements arbitrary values through `memcpy`, which
  ESBMC unrolls as a loop. ESBMC now gets the values through its own
  operation for a whole object, used only when the span covers the whole
  object, so that what lies beside the span keeps its values (SLV-68,
  SLV-130).
- **A finding of an induction proof that the unrolled loop does not
  confirm.** When a proof by induction failed and the proof with the loop
  unrolled ran out of time or stopped at a bound of the model, the
  induction proof's finding was reported as an error, although induction
  can start from a state the loop never reaches. The unrolled proof now
  decides: without its answer the verdict is `not silver (no answer)`
  or the model limit, and a finding it confirms stays an error
  (SLV-125).
- **A range-for over a span that the body rebinds.** The translation
  read the span's data and size again on every round, while C++ takes
  `begin()` and `end()` once. A body that assigned the span, as in
  `v = {};`, then ended the loop early in the model. The data and size
  are now taken at the entry of the loop; an indexed loop still reads
  the size on every round.
- **A Diamond comparison that was not run is a model limit, not an
  error.** A `PORK_EQUIVALENT` whose comparison Pork could not set up, as
  when the reference is not Stone, was reported as `not silver (error)`,
  the kind that stands for a counterexample. It is now `not silver (model
  limit)`, counted as such in the summary, with the reference and its
  reason kept. A difference that was found stays an error, and a time
  limit stays no answer (SLV-149).
- **A marker after the definition was dropped without a word.**
  `PORK_EQUIVALENT`, `PORK_STONE`, `PORK_TRUSTED`,
  `PORK_INTERFACE_CONTRACT` or `PORK_QUEUE` on a declaration that follows
  the definition is discarded by Clang, so a false `PORK_EQUIVALENT`
  there left the function `silver`. The analysis now stops with an error
  and exit code 2, also with `-w`. Put the marker on the first
  declaration or on the definition, and declare the reference ahead when
  it is defined later. This needs the current `pork/annotations.hpp`; a
  hand-written attribute is not covered (DIA-1).
- **A hole in Stone.** A constant with static storage built by a library
  call that was handed a function of the program, as in
  `const std::vector<int> table = std::invoke(make_table);`, was accepted
  as a constant, also through a constexpr pointer to the function. The
  library may call what it is handed, so such a constant is now rejected
  as one built by the program is (STN-22).
- **A view of an object's own storage stored by a std call was
  accepted.** Storing a view of one field in another field of the same
  object was rejected for an assignment but not through a call such as
  `views_.push_back(v)`, `emplace_back`, `insert` or `assign`, with `v` a
  view of `buffer_`. A copy of such an object holds views of the
  original's storage, which dangle when the original is gone. These
  calls are now rejected. `insert_or_assign` of a map also stored its
  arguments without any check of what they borrow, a view of a local
  included; it is now followed as the other inserting calls (STN-92).
- **A read through a saved pointer after a move was accepted.** After
  `std::move` of a local or a value parameter, a pointer or reference
  saved before the move could still be read through, also when it was
  saved in a local object, taken to an enclosing object or bound by a
  structured binding. The move is now rejected while such a loan of the
  moved value is live; a loan of a sibling field stays valid (STN-57).
  The exemption for an object that reads a vector through a reference
  field applies only to that reference field (STN-158).
- **NaN sign and payload in byte copies with ESBMC.** A program that
  copies the bytes of a `float` or `double`, or asks for the sign of
  one, is now proved with ESBMC's bit-precise floating-point encoding,
  so the sign bit and the payload of a NaN survive the copy. Earlier
  such a proof could fail on a correct program. Other programs keep the
  default encoding, and proofs with CBMC are unchanged (SLV-101).
- **Stopping CBMC at its deadline is a timeout, not a solver crash.**
  When Pork stops CBMC, the SAT solver can end on a closed pipe. That
  was read as a crash of the solver and could start an extra try with
  another solver. It now counts as a timeout and follows the retry
  policy for timeouts. A separate failure of the solver still
  invalidates the answer.

- A zero times an infinity is found in either order. With cbmc, `x * s`
  with `x` possibly zero and `s` an infinity (from `std::bit_cast`, say)
  was `silver` although the product is a NaN; only `s * x` was a finding.
  The proof program now has its own check, and the finding is `NaN on * in
  x * s`. The text of every proof program with a floating-point product of
  two values that are not constants changes, so their cached answers are
  not reused.

- The `unchecked:` line no longer names lines past the end of the file. A
  function with a `std::vector&` parameter that grows had checks of the
  translation's own first statements on lines of the C program
  (`pointer (lines 20, 23, 26)` in a file of 22 lines); they are on the
  function's line.

- A source file with a quote or a backslash in its name (`a "b".cpp`) gets
  a Silver answer from cbmc. Every function of such a file was `not silver
  (no answer)`; the proof program now names the file by an alias, and the
  answer gets the name back.

- Silver lists and counts a finding once when the proof reports the same
  text at the same line several times. A statement such as
  `out << a << b << c`, where each value is checked against the room of
  the stream, gave three identical `finding:` lines with
  `--silver-findings=all` and was counted three times in `(+n more)`.

- Silver reports a finding in `s << a << b << c` on a local string stream
  at the line of the statement. Before, the line was counted once per
  value, so a finding in the fourth value was reported three lines below
  the statement, sometimes inside the next function.

- **A call without a contract names the contract.** With a receipt, a
  call of a function the receipt gives Stone but not Silver was `the
  generated C does not compile`. The reason now says that the function
  has no contract.

- **A first attempt with arrays as functions that stops is no answer
  (SLV-59).** For a harness input of 64 KiB or more, a first attempt that
  stopped without a result left a note of a retry in the verdict. The
  usual way now follows with the same solver, and the verdict has no
  note. No verdict changes.

- **A `?:` of char arrays read as a string.**
  `std::string s(c ? "cd" : "ab")` is translated with the array taken in
  each branch.

- **With ESBMC, an error comes before a model limit when the full
  listing times out.** ESBMC lists every finding in a second run. When
  that run hit the time limit, the reason was the one counterexample of
  the first run, which could be where the model ends (`raise
  --vector-growth`) although the program has an error. One more run then
  takes the limit as an assumption, and the errors it finds come first.
  It cannot turn a verdict into `silver`.

- **An unknown attribute on a lambda in a build with assertions.** A
  build of Pork with assertions on stopped at such a lambda. A build
  without them gave the right verdict. No verdict changes.

## 0.15.0

Changes since 0.14.0.

### Changes that may stop code from compiling

- **`PORK_PRE` converts its condition to `bool` implicitly in an ordinary
  build too**, as in the analysis and as `PORK_POST` already did. A
  condition of a type with only an `explicit operator bool` (`std::optional`,
  `std::unique_ptr`, `std::function`, a type of your own) used to compile
  and then stop Pork; it is now a compile error whose message says what to
  write: `PORK_PRE(o.has_value())`, `PORK_PRE(p != nullptr)` or
  `static_cast<bool>(x)`.

### Changes to the output

- **`--verdicts-out=FILE`** writes one JSON object per reported function:
  name, place, level, the verdict text, the size bound of a bounded proof,
  whether the prover gave no answer, and every assumption in full with its
  kind: trusted, io, bound, derived or unknown. `docs/verdicts.md`
  describes the file.
- **A loop count that comes from the code is no assumption.** A loop over
  an array of extent K, or a for loop over constants whose body only reads
  its counter, keeps its counter in the proof, so a longer run would be a
  finding. The verdict no longer says `assuming loop at line L: K
  iterations`; `--verdicts-out` lists it as `derived` (SLV-81).
- **Files that cannot be read or written are errors (exit 2).** A trust
  file or a summaries file that is a directory or fails to read, a report
  that cannot be written to standard output (a full disk, or a closed
  pipe, which no longer ends pork by SIGPIPE), and a `--verdicts-out` file
  that fails to write now stop with the reason instead of exit 0.
  `--reasons-out` and `--receipt-out` no longer abort with exit 1 after
  reporting such an error.
- A line of a summaries file with a parameter shape that is not closed
  (`free std::sort(iterator,iterator : reads`) is an error with its line;
  it used to match nothing, without a word.
- `--reasons-out` groups every reason of the thread rules as `threads`.
- With `PORK_PROOF_TIMES=FILE` every run of cbmc or esbmc appends its
  function, kind of pass, wall and CPU time, peak memory and exit code.
  `tests/proof_times.py` lists the proofs near the time limit.
- When a proof gets no answer, the reason names only the loops and
  recursive calls whose bodies run in the proof, the function's own first,
  in line order.

### Receipts for libraries

- **A library analysed by pork can come with a receipt** (STN-228).
  `--receipt-out=FILE --receipt-library=LIB` writes, for each function
  with external linkage defined in the library, its name, type, level, the
  verdict's assumptions, its loan summary, its derived flow and the
  virtual methods it may dispatch to, tied to the library file by its
  SHA-256. `--receipt=FILE` reads it when a program that links the library
  is analysed: a call of a function the receipt gives Stone or better is
  accepted with the assumption `receipt LIB`, and the loan model and the
  flow use the library's summaries, as with the library's sources.
  `--receipt-header=FILE` ties a public header to the receipt as well; a
  changed library file or header is an error (exit 2). The run must trust
  what the library's verdicts trust.
- A receipt written with `--silver` carries the C contract of each free
  function the library proved silver, so Silver checks the precondition
  at the call and assumes the postcondition. A function without a carried
  contract is named with the reason: not silver in the library, or silver
  but its contract cannot be carried.
- **CMake.** `cmake/Pork.cmake` adds `pork_receipt(<library> [SILVER]
  [HEADERS ...])`, which writes `<library file>.receipt` after each build
  of the library or change of a listed header, and
  `pork_analyse(<target>)`, a target `<target>_pork` that analyses the
  target with the receipts of every library it links, directly, through
  other libraries or through generator expressions. Sources are chosen by
  the language CMake compiles them as, read when the configuration ends
  (also `target_sources` added later and `INTERFACE_SOURCES`), and each
  configuration of a multi-config generator gets its own compile commands
  and report. Not Stone is a result; a stale receipt or another error of
  pork stops the build.

### Container

- `container/Dockerfile` builds an image with pork, Clang 23 and the
  libstdc++ that `summaries/std.txt` is written against, CBMC 6.11.0 with
  CaDiCaL 3.0.1, ESBMC with Bitwuzla and Z3, and Frama-C 33.0 with Eva,
  each from a fixed release, so verdicts match the corpus. `EVA=no` leaves
  out Frama-C. The image carries the licence texts of every tool. No image
  is published; `container/README.md` says how to build one and add a
  project's libraries on top.

### Threads and tasks

Stone code may now start threads and tasks in more forms, and Silver
proves them. Everything else that starts a thread is still rejected
(STN-169).

- **Parallel algorithms.** `std::for_each`, `std::for_each_n` and
  `std::transform` with an execution policy are Stone when each call of
  the function writes only its own element and reads nothing another call
  writes (STN-204). Silver proves them as the call without the policy
  (SLV-157).
- **Tasks that write.** A `std::async` task may get `std::ref(x)` to write
  (STN-208), a constant part of an array (`s.first(k)`, `s.last(k)`,
  `s.subspan(k, m)`, parts that do not overlap, STN-205), or a lambda that
  captures locals by reference (STN-209). While the task may write, the
  function does not touch what it lent. `get()` or `wait()` right on the
  call is allowed, and `wait()` ends the task's loans as `get()` does
  (STN-192).
- **A local `std::jthread`**, used only by `join()`, `joinable()` and
  `request_stop()`, with the same arguments as a task (STN-206). Its loans
  end at `join()`, on a branch where `joinable()` is false, or at the end
  of its block. A function whose first parameter is a `std::stop_token`
  gets the thread's token (STN-211). For `std::thread` the reason now
  points to `std::jthread`.
- **Vectors of tasks and threads.** A local `std::vector<std::jthread>`
  filled with `emplace_back(f, args...)` and joined in one loop
  (STN-210). A local vector of futures may hold its tasks' read loans and
  may `reserve(n)` (STN-190, STN-192).
- **Queue ports.** An interface marked `PORK_QUEUE`, or `queue C` in a
  trust file, passes messages to another thread or process. Stone checks
  that what goes through it shares no writable memory, and reports the
  call as the assumption `queue C` (STN-207).
- **Silver translates tasks and threads** (SLV-158, SLV-159): a task or
  thread is the call of its function where it starts. A task with
  `std::launch::deferred` runs only if `get()` or `wait()` fetches it.
  `join()` on a `std::jthread` that is not joinable is a finding, and a
  `std::stop_token` query gives an unknown value. Vectors of futures and
  threads are translated too. A function in a form Silver does not
  translate yet gets a reason that names it.
- The runtime oracle runs the corpus cases that start threads under
  ThreadSanitizer.

### Documentation

- **Threads and tasks** are described in
  [What each level covers](docs/coverage.md#threads-and-tasks), in the
  [reference](docs/reference.md) (`PORK_QUEUE` and Stone's thread forms),
  in [the Silver implementation](docs/silver.md) and in the
  [quick start](docs/quick_start.md), with an example that is checked in
  the corpus. STN-169 now says that its assumption is about threads that
  the analysed code does not start.

- **A reference in English**, [docs/reference.md](docs/reference.md):
  the output and exit status, every annotation (also `PORK_TRUSTED`,
  `assert` and interface contracts), the trust file format, and the Silver
  options for provers, limits, the cache and findings. It replaces the
  Swedish `docs/reference.sv.md`, whose measurements were from earlier
  versions.
- [Stone's loan model](docs/stone_model.md) is in English and describes the
  model as it is: the guarantee, the check, summaries of own code and of
  std, how the std summaries are tested, and the principles for trust. The
  build history and old measurements are left out.
- [Bronze data flow](docs/bronze.md) is in English, with the derived flow,
  statements without effect, where requirements may stand, and the
  dependency oracle.
- [The Silver implementation](docs/silver.md) and the
  [corpus README](corpus/README.md) are in English, and so are the comments
  in `summaries/std.txt` and `summaries/std.trust`, which
  `--print-std-trust` shows. The documentation is now English throughout.
- The comments in `include/pork/annotations.hpp`, the header that analysed
  code includes, are in English and now also show `PORK_DEPENDS`.
- `docs/verdicts.md` describes the file `--verdicts-out` writes, and
  `container/README.md` the container image.
- New help entry: HLP-MUTABLE-1 (a lambda that keeps state between
  calls).

### Stone

- **Function pointers.** A local function pointer that is given only the
  names of the program's functions and is otherwise only called; its
  targets are callees (STN-203). It may also be the callable of a std
  algorithm that calls it before it returns (STN-79). A function pointer
  parameter of a function with internal linkage takes its targets from the
  calls in the unit (STN-223). With external linkage the parameter is
  allowed with the requirement that every target is a Stone function that
  does not throw, `requires 'op' is a Stone function that does not throw`,
  checked at every call pork sees (STN-234); Bronze and Silver do not
  follow such a parameter yet. The signature has only value types.
- **`std::function` that borrows.** A local `std::function` holding a
  lambda that captures by reference may be called, tested, given to the
  program's own `std::function` parameters, or to a std function that
  calls it before it returns (STN-202). A function may return a lambda, or
  a `std::function` of it, that only reads what it captures (STN-225). A
  mutable lambda converted to `std::function` has a reason of its own and
  a help entry, HLP-MUTABLE-1.
- **Lambdas.** Init captures by copy (`[n = last + 1]`, `[w =
  std::move(v)]`, STN-219); explicit object parameters (`[](this auto
  self, int k)`) when nothing is captured by reference (STN-218); a
  capture by reference of a local reference (`[&r]`, STN-146).
- **New forms.** `typeid` compared with `==`, `!=` and `before()`
  (STN-212); requires-expressions and `noexcept(e)` in a body (STN-213);
  the `operator==` of a defaulted `operator<=>` (STN-214);
  `std::source_location` (STN-215); a final polymorphic class as a value
  type (STN-216); constructors inherited with `using Base::Base` (STN-217);
  a throw-expression as a branch of `?:` (STN-220); `[[assume(e)]]` with a
  pure condition (STN-221); a range-for over a class whose `begin()` and
  `end()` forward to a std container field (STN-222).
- **Library types.** `std::reference_wrapper`, `std::ref` and `std::cref`
  as loan values (STN-224); node handles from `extract` as owners
  (STN-241); the iterators of `std::vector<bool>` and its bit proxy
  (STN-242); `std::mdspan` with the default accessor as a view (STN-243);
  the tested result of `std::inplace_vector::try_push_back` and
  `try_emplace_back` (STN-240); `insert_range`, `replace_with_range`,
  `insert_range_after` and `splice_after` with their positions (STN-62,
  STN-150); `std::string::resize_and_overwrite` with a lambda that cannot
  throw (STN-235); `std::transform_reduce` over one or two ranges, and the
  binary `std::transform` reading one range twice (STN-77);
  `std::inclusive_scan` and `std::exclusive_scan`; `std::format`,
  `std::print` and `std::println` only read their arguments.
- **Strings and streams.** Wide, UTF-8, UTF-16 and UTF-32 literals given
  to std strings and views (STN-229); `str(s)`, `str()` and `view()` on a
  local string stream (STN-230); `clear()` on a local stream (STN-231);
  `p[0]` and `p[k]` with a constant k on `c_str()` or `data()` of a
  `std::string` (STN-18); `s.copy(a + i, k, pos)` into an owned array
  (STN-191); a formatted read into a local without a value, used only
  where the read succeeded, with the assumption `std::num_get` (STN-171).
  `main` may read `argv[k]` with a constant k after a guard on `argc`, as
  the text argument of a std::string or file stream constructor (STN-187).
- **Loans.** `push_back` while a local vector's size is below a known
  `reserve(n)` keeps references to its elements (STN-227); a std container
  built from a braced list holds what its elements hold (STN-160); a call
  that forwards a `const T&` may be returned (STN-10); `&v[0]` and a span
  of a `std::array` are access, not a change (STN-21); a loan field read
  from a temporary aggregate (STN-158); a local `const Base&` bound to a
  variable dispatches as a parameter does (STN-50); what a parameter holds
  through pointers is an object of the types they refer to, so a write
  through `v[0].get()` no longer ends a loan into an unrelated type
  (STN-239); a call of a `std::function` may stand inside an expression,
  as a virtual call does (STN-21); a choice between two accessors read as
  a whole reads each (STN-37); `emplace_back` with a constructor template
  takes the emptiness of the specialization that runs (STN-89).
- **Shared owners.** Writes through a `std::shared_ptr<T>` that is not
  const, with the object behind every owner of one T as one place
  (STN-236); shared owners given to tasks and threads (STN-237); and
  self-locking classes, with one `std::mutex` taken by every public member
  function and no nested locks, which may be written from several threads
  (STN-238).
- A group under a condition on the compiler that only includes headers
  included again right after it is no longer code chosen by the compiler
  (STN-131).
- A coroutine is rejected as a coroutine (STN-13), not for reaching the
  end of the function.
- The rest of the thread library (`std::shared_future`, `std::promise`,
  `std::packaged_task`, atomics, latches, barriers, semaphores) gets the
  reason of STN-169 instead of a hint to trust it. `std::count_if`,
  `std::fill`, `std::count` and `std::reduce` with an execution policy
  join the parallel algorithms (STN-204).

### Bronze

- **Throws.** A noexcept function has no exits through exceptions, and a
  throw in it ends the program, so neither a call that may throw nor `if
  (c) throw ...` is a condition for later writes there; the condition of
  the throw keeps its effect (BRZ-2, BRZ-7). Outside noexcept, a write
  after a call that may throw depends only on what decides whether the
  call throws, for a method the fields it reads for that, not on all its
  arguments (BRZ-2).
- **Flow through calls of unknown targets.** Calls through local function
  pointers and function pointer parameters with the unit's targets (BRZ-9),
  and through a local `std::function` whose values are all seen in the
  function (BRZ-10), go to each target by its own flow.
- **More flows computed.** Local string views with known targets (BRZ-11);
  reads through std iterators, `*s.begin()` and `s.end() != s.begin()`
  (BRZ-12); local iterators from `begin()`, `find` or `std::find` that are
  only read (BRZ-13); a local `std::span` of a whole local container
  (BRZ-14); comparisons of iterators, member calls on a local
  `std::valarray` or `std::initializer_list`, and `begin()`/`end()` of a
  local `std::list` given to a std algorithm (BRZ-3). A receipt carries
  each library function's flow.
- **Summaries callees first.** Flow summaries are computed per strongly
  connected component of the call graph, callees first. A long chain of
  calls in name order no longer fails to converge, which took the flow of
  every function in the program; a component that does not converge loses
  its flow alone (BRZ-5).
- Post-dominators are computed on bit sets, nearest the exit first: a
  function with 4000 branches takes 1.5 s instead of 16 s.
- Clearing a vector of `std::jthread` is no assignment without effect.

### Silver

- **Library types translated.** `std::bitset` up to 4096 bits (SLV-184);
  a local `std::valarray` with its members and `+`, `-` and `*`
  (SLV-185); `std::flat_map` and `std::flat_set` and their multi forms,
  without iterators, and a range-for over a flat set (SLV-186);
  `std::initializer_list` as a local and as a parameter (SLV-187);
  `std::stack` and `std::queue` (SLV-168); `std::multiset` and
  `std::multimap`, sets and maps from a brace list, and a range-for over
  unordered containers in every order (SLV-58); `std::allocator`.
- **Algorithms.** `std::for_each` and `std::for_each_n` (SLV-157);
  `std::transform` over arrays, with two inputs, with a function object
  or a capture it only reads (SLV-112); `std::partial_sum`,
  `std::inclusive_scan` and `std::exclusive_scan` (SLV-112, SLV-175);
  `std::reduce` and `std::transform_reduce`, where every grouping of the
  terms must fit and an own operation must be commutative and associative
  (SLV-171); `std::accumulate` with a lambda, `std::plus` or a named
  function (SLV-95); `std::iota`, `std::binary_search`, and `std::sort`
  with `std::less` or `std::greater` (SLV-167); `std::all_of`, `any_of`
  and `none_of` over arrays (SLV-48). Function names and local function
  pointers as the callable (SLV-172).
- **Containers.** `swap` of two containers (SLV-177); `emplace` at a
  position (SLV-178); `capacity`, `max_size` and `shrink_to_fit`, with the
  capacity followed through `reserve` until the vector may reallocate
  (SLV-179); `lower_bound`, `upper_bound` and `equal_range` on ordered
  containers (SLV-180); reverse iterators (SLV-181); the bucket interface
  of unordered containers (SLV-182); `append_range`, `prepend_range`,
  `assign_range`, `insert_range` and `push_range` (SLV-183);
  `try_push_back` and `try_emplace_back` of `std::inplace_vector`
  (SLV-147).
- **Strings and streams.** Local string streams whose text is followed,
  with formatted reads and writes, `std::getline`, `str`, `view`, `clear`
  and the state queries (SLV-176); local file and string streams with
  `close`, `flush`, `put` and `is_open` (SLV-155); `std::to_string` of an
  integer (SLV-169); functions that return only string literals (SLV-28);
  `append`, `assign`, `assign_range`, `append_range`, `swap`, capacity
  members, `string_view` iterators and reverse string iterators (SLV-35,
  SLV-48); a span of char from a std::string; a string or view from a
  literal and a count (SLV-45).
- **Program forms.** Local function pointers, function pointer parameters
  and local `std::function`s (SLV-160, SLV-173, SLV-174); local
  enumerations, aliases and classes (SLV-161); aggregates with reference
  fields (SLV-162); user-provided copy constructors and copy assignment
  (SLV-40); places returned by reference (SLV-163); CRTP base member
  functions (SLV-164); `dynamic_cast` tested for null (SLV-165); a
  range-for over `iota`, `filter` and `transform` views (SLV-166); lambda
  init captures; throw-expressions in `?:`; `[[assume(e)]]`, proved as an
  assert; the init-statement of a range-for (SLV-124).
- **Command loops** that read until the input ends and pick a step by what
  they read are proved by induction, with the steps' preconditions as the
  invariant (SLV-156).
- **Plain char.** Where plain char is unsigned (`-funsigned-char`, Arm)
  the provers, the C check and Eva are told so (SLV-2). A proof that would
  join units, or a receipt's contract, built with different plain char is
  refused.
- **Generated C is checked first.** Every proof program is compiled with
  `cc -fsyntax-only` before it is proved (`--silver-check-c`, on when cc
  is found); a program that does not compile gets no answer, as an error
  in pork's translation.
- A lambda that the proof never calls, such as the predicate of
  `std::all_of` over an empty vector, is proved on its own (SLV-52).
- A type invariant covers the objects a reference field reaches and a
  pointer parameter's target, and is kept across port calls and contracts
  (SLV-19). A function that relies on an invariant or a contract that is
  not Stone names it.
- Names of the program that clash with the translation's own, and locals
  that hide a parameter or another local, get names of their own in C.

### Fixes

- **Holes in Stone.** A borrowing callback kept by a constructor was
  accepted. An execution-policy overload took the roles of the overload
  without it, so a range from two objects was not checked. `s.copy(p, n)`
  of a view into the string it views was accepted. A throwing lambda was
  accepted by `resize_and_overwrite`. A `noexcept(e)` operand whose call
  set a local without an initializer counted as its first write. A
  queue message could hold a writable `std::shared_ptr`, `std::any` or a
  function wrapper inside it. A task's loan of a field missed uses through
  `this`, a function's summary left out what its tasks write, a task did
  not change what it may write when it starts, and a local reference to
  an array counted as another array for disjoint parts. A `pork::stone` or
  `pork::trusted` mark on a declaration in one unit did not hold for the
  definition in another (STN-45).
- **Holes in Silver.** Plain char was taken as signed where it is
  unsigned, so `12 / (255 - x)` was proved. A std algorithm over a
  `std::array` stopped at the vector model's capacity. A default member
  initializer that reads an earlier field read the wrong object. A
  deferred task was taken to run even when never fetched. `valid()` on an
  element of a vector of futures stayed true after `get()`. A local that
  hides a parameter or another local could take its place in a check or a
  capture. The object of a static member was not evaluated.
  `std::bitset` and `std::valarray` members evaluated their object more
  than once. Two functions with internal linkage in files of the same
  name, or in a header included by several units, were one function. The
  Silver cache reused an answer after a change of a contract header named
  by a macro.
- **Bronze.** A statement in parentheses, `(x = y);`, was dropped from the
  flow, and the value of a return in parentheses was counted twice.
- Code with many library types holding unions overflowed the stack
  looking for the way to the union.
- A class deriving from a base templated on itself (CRTP) counted as one
  that may borrow (STN-109).
- A thread joined without a stop request could see a stop, and a stop
  once requested could be seen as not requested.

## 0.14.0

Changes since 0.13.0.

### Changes to the output

- **A `not silver` verdict says what kind of answer it is**, `not silver
  (error): …`, with error, contradiction, model limit, no answer, not
  supported or callee, and stderr counts them after the summary
  (SLV-149). Scripts that read `not silver: ` read `not silver (kind): `.
- **What was not checked.** A function that is not silver as no answer,
  model limit or not supported gets a line under its verdict,
  `  unchecked: …`, with the checks of its own code that were not made,
  by kind and line (SLV-150). Scripts that read the report strictly may
  need to skip the line.
- A run without `--silver` says once, last on stderr, what Stone leaves to
  Silver: values such as indexes, overflow, division by zero and std
  preconditions (STN-198).
- `--silver-findings=all` lists every finding of a function that is not
  silver under its verdict, `  finding: file:line: …`, not only the first
  and `(+n more)`. The default, `first`, keeps the output as before
  (SLV-145).
- The silver line of the summary counts proved functions only, and is
  left out when none is proved. Functions without an answer are counted
  at the level they reached; the 🚨 line on stderr counts and names them
  (SLV-89).
- Loan reasons name both lines: a change while the borrower is used later
  says `(changed at line 5, used at line 7)`, or the use in the next round
  of a loop, and a target that goes out of scope says where the scope ends
  and where the borrower is used next (STN-62).
- A timeout in a loop or recursion that runs as often as its inputs say
  (Euclid's gcd without a precondition) names the loop and points to a
  precondition, not to a higher `--silver-timeout` (SLV-16).
- A library type rejected for a union inside it names the library type
  first (`std::fpos` holds a union), with the way there after it.

### Documentation and examples

- **`examples/showcase`** has three short files, one bug per level with the
  fix next to it: a reference that dangles after `push_back` (Stone), a
  login delay that depends on the password (Bronze, `PORK_DEPENDS`) and an
  index out of bounds with its counterexample (Silver). Silver proves each
  fix, free of undefined behaviour too. The README links to them.
- `docs/quick_start.md` has an appendix of forms that work, each a case in
  corpus 649 and 650, and the run time of the span form, of vectors of
  bytes and of deques for large arrays, measured on 1 MiB.
- `docs/provable_code.md`: large arrays in Silver, the loops a 64 KiB
  array needs, and buffers proved for every size when the step reads
  anywhere.
- New help entries: HLP-VLA-1 (variable length arrays), HLP-WHOLE-SPAN-1
  (a span passed whole to an induction step), HLP-BINARY-1 (reading and
  writing a binary file), HLP-RECURSIVE-1 (a type that contains itself:
  the nodes in one `std::vector`, linked by index, which Silver proves,
  SLV-24), HLP-UARRAY-1
  (`std::unique_ptr<T[]>` parameters), HLP-MEMCPY-1 (a `memcpy` into or
  out of part of a buffer: a fixed-size `std::span` part copied through a
  local array), and HLP-CRTP-1 (an explicit object parameter instead of
  a cast of `*this` to a derived class).
- The README describes pork as a tool for verifying C++.
- **The equivalence check** between pork's C translation and the C++
  original is stricter and runs natively too: calls in bodies decide what
  is trusted, a comparison that compares nothing says so, each ESBMC
  counterexample is replayed bit-exact with gcc and g++ (DIFFERENT,
  unconfirmed, crashed, candidate), and callers of a function with a
  contract are compared by calling the original. `tests/check_native.py`
  runs the translation built with gcc against the original built with g++
  and sanitizers on random inputs. `docs/equivalence.md` has the new
  numbers; the earlier table is marked as no longer valid.
- A new test, `exhaustive`, compares Silver's verdicts with exhaustive
  runs of small programs with contracts under sanitizers; a proof that an
  allowed input breaks is reported with its witness.

### Stone

- **Loan summaries cross translation units.** A call of a function
  defined in another analysed unit uses its summary instead of assuming it
  changes everything it reaches and requires everything non-empty, also
  for explicit template instantiations (STN-62, corpus 159, 379 and 531).
  A function that calls itself gets its summary as a fixpoint, so a
  recursive call in a loop no longer sees its own worst-case effects from
  the round before (STN-62).
- **Writable results.** A function may return a writable reference or
  `T*` into one of its parameters, into one of several reference
  parameters, or from what a parameter holds; the caller's loan follows
  the argument it came from. `int& r = pick(a, b, c);` with several
  writable results is Stone: writes through r write each of them (STN-10,
  STN-11, corpus 658, 659, 664 and 665).
- **C++26 types:** `std::inplace_vector` as a sequence with a fixed
  capacity (STN-195); `std::indirect<T>`, a trusted value type and an
  owner like `std::unique_ptr`, valueless only after a move from it
  (STN-196); `std::polymorphic<T>`, followed as `std::indirect`, with
  virtual calls through it dispatched as through `std::unique_ptr<T>`
  (STN-197). An element that a std container constructs in place of these
  types owns its object.
- **`std::function` that holds no loans** is a trusted value type: a
  callable may be converted to it when it borrows nothing (a lambda that
  captures copies and is not mutable, a function name, or a value object
  with const call operators), and a call dispatches as a virtual call
  does, to every callable converted to a `std::function` of the same
  signature. A `std::function` may be given to a std function that calls
  it before it returns: as a comparator, each conversion to its signature
  passes the strict weak ordering checks (STN-201, corpus 695). Given to
  any other std function it is rejected, since std may keep it. `target`
  and `target_type` stay
  untrusted. Silver does not translate it yet (STN-199, corpus 685).
  A lambda that captures by reference may be passed as a temporary
  `std::function` argument to a `std::function` parameter of the
  program's own function, when no function along its way keeps it; its
  captures count as arguments of the call (STN-200, corpus 691).
- **Explicit object parameters (C++23 deducing this).** A member function
  `int run(this const auto& self)` is checked as a free function whose
  first parameter is the object, so the loan model sees aliasing with the
  other arguments; a template one is checked per instance, so a base
  class reaches the derived class without a cast (STN-7, corpus 684).
- **CRTP.** In a base `B = Base<D>`, `static_cast<const D&>(*this)` (also
  `D&`, `const D*` and `D*`) is accepted with the assumption `every B is a
  D (CRTP)`, which the whole program checks: anything in any translation
  unit that may make a B that is not the base of a D rejects the function
  and is named. The help entry HLP-CRTP-1 covers the rejected forms
  (STN-7, corpus 689).
- **C strings in char arrays.** A char array initialised from a string
  literal, or a `const char (&)[N]` parameter given such text, may decay to
  a pointer that std's string functions or the program's own `const char*`
  parameters read up to the terminator (STN-170, corpus 679). Corpus 526
  now accepts this form.
- A std class can be assigned through a call that is a path, such as
  `entry(m, k) = "one";` (STN-76, corpus 660), and a path call can be the
  writable argument of another call (STN-145, corpus 661).
- A writable pointer taken from what a const parameter holds counts as a
  write for the aliasing rule when a call writes through it, so `h(*q, q)`
  is rejected as `h(x, &x)` is (STN-93, corpus 662).
- A contract (PORK_DEPENDS, PORK_POST) borrows none of the places it
  names, so the same body gets the same Stone verdict with and without it
  (STN-21, corpus 656).
- `for (auto& [key, value] : m) value += 1;` over a `std::map` is Stone:
  the key is const in the element, so the reference writes only the value
  (STN-35).
- `std::memcpy` and `std::bit_cast` between bytes and a struct of integers
  are Stone (STN-39).
- `std::make_unique<T>(T{..., nullptr})` is Stone, as the same object made
  and then filled is, and an element that std builds from arguments
  (`emplace_back(args...)`) takes the emptiness of the constructors std
  actually runs (STN-89).
- A function that hands the object under construction to a function in
  another translation unit is followed there, so a constructor is no
  longer rejected only for that; a pure virtual call it reaches is named
  (STN-115).
- A class with member functions and reference fields to value types is a
  value type that bears loans: a local `Recorder r(v); r.add(1);` is
  Stone (STN-158).
- An object built by a constructor of the project holds what the
  constructor's summary stores in `*this`, not every part of every
  argument (STN-93, STN-193).
- A view taken from an object that only holds views, scalars and
  non-owning pointers, such as a `std::span` member, stays valid when that
  object or another of its fields changes (STN-193).
- In its own body, a function sees the target of an observing pointer
  field as distinct from its reference parameters and `*this` (STN-172).
- `data()` of a local `std::vector` or `std::deque` built from a
  non-empty initializer list is non-null (STN-112), and the elements of a
  local `std::vector`, `std::deque` or `std::list` of pointers are known
  non-null while only `push_back`/`emplace_back` of non-null pointers
  changed it since it was declared empty or cleared (STN-160).
- A range-for over `*p`, with p a pointer variable, is Stone: p must be
  non-null where the loop starts and the container stays unchanged in the
  loop (STN-151).
- `auto end = s.data() + s.size();` used as an end (`from_chars`, `!=`,
  `-`) is the same end as the expression written in place (STN-39).
- `std::next(it, k)` and `std::prev(it, k)` with a constant k count as
  positions in an overlapping `std::copy`/`std::move`, as `it + k` and
  `it - k` do (STN-157).
- A function-try-block on a function that is not a constructor or a
  destructor, such as `int main() try { ... } catch (...) { ... }`, is
  checked as a try block around the body (STN-175), and
  `std::vector<std::string> args(argv, argv + argc);` at the top of such a
  `main` is accepted (STN-187). A local assigned as a whole statement
  before a `try` has a value in the handler (STN-175).
- `#if defined(_MSC_VER) || defined(_WIN32)` is a condition on the
  platform, not on the compiler (STN-194).
- `sizeof...(Ts)` is a constant like `sizeof(T)` (STN-18, corpus 680),
  and Silver translates it as its value (corpus 681).
- `std::visit` with an overload set of lambdas written in the call,
  `std::visit(Overloaded{[](const Circle&) {...}, [](const Rect&) {...}}, v)`,
  is Stone: every call operator of every lambda is checked as a call with
  the variant. Silver does not translate such a call yet (STN-40, corpus
  686).
- A builder chain on a temporary, `Builder{}.width(3).height(4).area()`,
  writes only the temporary (STN-73, corpus 688).
- A lambda with an explicit object parameter (`[](this auto self, int n)`)
  is rejected for what it is, like an explicit object member function,
  not as a mutable lambda (STN-40, corpus 682).
- A variable length array names the form and the way out (STN-14).
- Output streams: `good()`, `fail()`, `bad()`, `eof()`, `!s` and the
  conversion to bool on `std::cout`, `std::cerr`, `std::clog` and a
  `std::ostream&` parameter, `flush()` as a statement, and `put(c)` on
  these and on a local `std::ofstream` or `std::ostringstream` are allowed
  with the stream's output assumption, so a program can report a failed
  write (STN-170, STN-171, corpus 701 and 702). The loan rules no longer
  reject the state queries of `std::cin` and a `std::istream&` parameter.

### Bronze

- A misplaced PORK_DEPENDS (after a statement, in a lambda, a constructor
  initializer, a template or sizeof) gives `stone: not bronze: PORK_DEPENDS
  must come before all other statements`, and its callers are not affected
  (BRZ-1).
- The outputs where a function throws are part of its flow, so a write
  before a throw counts in PORK_DEPENDS (BRZ-2).
- The condition of a leading `assert`, like PORK_PRE, is no dependency of
  the flow, so the verdict is the same with and without NDEBUG (BRZ-2).
- Bronze follows a `const T*` returned by a function of the program to the
  objects it may point into, so `pass = as_pass(b)` no longer gives "not
  computed" (BRZ-2).
- `std::pair`, `std::tuple`, `std::optional`, `std::variant` and
  `std::expected` built from lvalues read their arguments, where the flow
  was not computed before (BRZ-3).
- No flow is computed where it would depend on what other owners do:
  `use_count`, `expired` and `lock`, a `std::shared_ptr` built from a
  `std::weak_ptr`, and a read through a local iterator or `std::cref` into
  const elements after the element is written. Before, such changes were
  missed (BRZ-3, corpus 644).
- Only a std view, iterator or `std::reference_wrapper` itself is read at
  its target; a class of the program that holds one keeps its flow and its
  "no effect" warnings.
- `switch (k) { default: ... }` warns that the condition has no effect
  (BRZ-7).

### Silver

- **Induction covers many more loops** (SLV-125). Besides loops up over a
  whole span or vector, induction now proves for every size:
  - loops with a fixed bound: a constant, an unwritten local or
    parameter, its `size()`, or arithmetic of these, so loops over the
    first n elements, rows, half an array, a C array and stencils
    (corpus 668);
  - loops that count down, `for (std::size_t k = E; k-- > 0;)` (corpus
    672);
  - fields of a variable or of `*this` as data and bound, and a
    non-virtual method on `*this` as the step (corpus 670);
  - a step that gets the loop's span whole, or a part of another span at a
    position from the state, so output that moves by a varying amount
    (escaping, run lengths) (corpus 674);
  - a step defined in another translation unit: the unit with the loop is
    translated again with what the step's contract says (corpus 675).
- **Model B covers more containers** (SLV-130): `std::span<const T>`
  parameters of integers used in place, a `std::vector` written through a
  `std::span` (SLV-68, corpus 669), `std::vector` fields (corpus 671),
  a `std::deque` of integers used in place, with push and pop (corpus
  673), and a range-for over a `std::vector` or `std::deque`, translated
  by index (corpus 676). Some functions that were silver up to 16 elements
  now show their error for larger sizes, as corpus 568 and 570 do.
- **Model B keeps a callee's bound.** A caller is no longer proved for
  every size when a function it relies on is itself silver only up to a
  bound: such a function keeps model A's verdict with the larger bound,
  along chains of contracts too (SLV-130, corpus 677).
- **Large arrays.** An input of the harness of at least 1 KiB is a static
  variable, which halves the memory of proofs over large arrays; a
  `const T&` to such an object, and `*this` in a const method of such a
  class, is translated as a pointer, except with esbmc, where the copy is
  faster (SLV-59, corpus 667). An input of at least 64 KiB is proved by
  cbmc with arrays as functions and its built-in solver, so a step over
  256 KiB takes seconds instead of timing out (SLV-59, corpus 678). A
  `std::span` over an owned array larger than the vector bound can be
  passed to a function with PORK_POST (SLV-68, corpus 663), and the
  self-tests and dependency oracles run cbmc without a counterexample per
  failed property (SLV-52).
- **Input.** A chain `in >> a >> b`, `std::getline` and the stream state
  queries on `std::cin` or a `std::istream&` parameter are translated
  without modelling the characters: a successful read gives every target
  an unknown valid value, a failed one may leave each as it was, so a
  proof holds for any input, with the assumption `input std::cin`
  (SLV-152, corpus 698).
  Loops that read until the input ends, `while (in >> x)` and
  `while (std::getline(in, s))`, are proved by induction over the step's
  contract (SLV-154, corpus 700).
- **`main` with its arguments** copied as STN-187 allows
  (`std::vector<std::string> args(argv, argv + argc);`) is translated with
  the copy as its only parameter, with the assumption `input argv`. An
  index into the arguments that nothing checks is now a finding (SLV-151,
  corpus 692, 693 and 694).
- **String literals** are translated as constant arrays with their
  terminator and static storage, so a view or pointer into one stays
  valid after its block, and a char array read as a C string by std is a
  pointer to its first element. Functions that compare a string to a pack
  of literals, take views of literals or keep local arrays from literals
  can now be proved (SLV-45, corpus 690).
- **`std::indirect<T>`** is translated as `{has, v}` with copies, moves,
  swap and `==`/`!=` (SLV-148), and `std::inplace_vector` as a sequence
  with a fixed capacity (SLV-147). `std::polymorphic<T>` is not
  translated yet.
- `std::unique_ptr<T[]>` is translated: `std::make_unique<T[]>(n)` makes n
  elements, and `buf[i]` is proved to have an array and an index below n
  (SLV-146).
- A loop whose bound pork cannot see but that ends within the model's
  sizes, such as `while (take(' ') || take('\t'))` over a `std::string`
  field, is first proved with the model's largest size + 1 rounds instead
  of unrolled to `--unwind`, with cbmc and esbmc (SLV-81).
- When cbmc stops with "too many addressed objects", Silver proves the
  same program once more with room for 4096 objects (`--object-bits 12`)
  (SLV-144).
- A limit of the model (a vector that may grow past `--vector-growth`) no
  longer hides a real error later in the function: the full proof runs and
  reports it (SLV-145).
- A precondition that only the model's size bound rules out
  (`PORK_PRE(v.size() >= 54)`) is proved in the model of any size when the
  function fits it, and otherwise says that the bound is the reason
  (SLV-20, SLV-130).
- When two parameters of one type have different size assumptions, each
  assumption names its parameters (SLV-128).
- Newly translated: `std::copy` and the range algorithms between whole
  `std::span`s (SLV-95); a range-for over `*p`, for a sequence or an
  ordered map or set (SLV-50); function-try-blocks with their handlers
  (STN-175); `std::nullptr_t` and `std::monostate`, also as `std::variant`
  alternatives (SLV-25); a derived object passed as a non-const base
  (SLV-46); `std::string_view s{p}` with `p` a `const char*`, and a view
  into a local const reference to a call's result, and a `const char*`
  read by `std::string(p)` or as an operand of a std::string's
  comparisons, `+`, `+=` and `=`, as a C string (SLV-45, corpus 683);
  `s.replace(..., t.c_str())` and `s.replace(..., t.data(), n)` (SLV-82).
- The checks pork adds inside an assumed postcondition (an implicit
  conversion, a signed operand compared with unsigned) are assumed in the
  caller, not asserted, so `c == '0' + n` with a char c no longer gives
  `integer conversion out of range` at every call (SLV-18, corpus 697).
  Its integer arithmetic is guarded too: each signed operation first
  assumes that it is defined, so `PORK_POST(int r, r + r <= x)` no longer
  gives `arithmetic overflow` at every call (SLV-18, corpus 699).
- **`<bit>`** has exact contracts: `std::popcount`, `countl_zero`,
  `countr_zero`, `countl_one`, `countr_one`, `bit_width`,
  `has_single_bit`, `bit_floor`, `bit_ceil`, `rotl` and `rotr` for every
  unsigned type (SLV-21, corpus 696). A call without a contract gives any
  result, so the missing contract is now the reason before any other
  finding (SLV-153).
- `assert(o)` on a class with a conversion to bool (`std::optional`,
  `std::unique_ptr` or an own type) is a precondition and a check like any
  other condition; it used to end in "prover failed" (SLV-32, SLV-33).

### Fixes

- **Stone did not check the arguments of the members allowed on a
  stream** (`put`'s character, `seekg`'s and `seekp`'s position,
  `clear`'s state): a variable with static storage there was accepted.
  They are now read as any expression (STN-171, corpus 702).
- **Stone accepted a call on a borrowing temporary inside an
  expression.** `v[0] + Ctx{v}.add(1)`, with `add` growing v, may read
  `v[0]` after the reallocation; it was accepted while the same call on a
  variable was rejected. Such a call is now a side effect (STN-109,
  corpus 687).
- A debug build no longer stops on an assertion for an operator or a
  conversion function in a name check, or for an operator called by name
  such as `operator<<(std::cout, "...")`.
- `PORK_POST` with a named result that the condition does not use no
  longer gives a `-Wunused-parameter` warning, with clang or gcc.

## 0.13.0

Changes since 0.12.0.

### Report and documentation

- **The summary counts each level with the ones above it**: a function
  counted as silver is also counted as bronze and stone. Each count in
  parentheses says what it is part of, `(31 of them only up to a size
  bound; no answer for 9 more)`, and the functions without an answer
  stand on the silver line. Not-stone is always shown, also `0
  not-stone`. Stone, trusted and not-stone together are all functions.
- **Help entries.** A reason that an entry in `docs/help/` explains names
  it last on the line, `[HLP-SPAN-1]`, and in `--reasons-out` as
  `"help"`; `pork --explain HLP-n` writes the entry. Ten entries for
  common verdicts, and entries for the new tips and notes.
- README: what each level aims for, the real output, and a legend of the
  marks. New `docs/quick_start.md`, the way to write new code for Stone,
  Bronze and Silver; `docs/provable_code.md` on induction and search
  loops, speed and preconditions.
- `docs/help/HLP-OPTIONAL-1.md`: a value that may be missing is a
  `std::optional`, not a reserved value. The `has_value()` precondition
  of `*o`, `o->` and `o.value()` names it.

### Stone

- A `std::span` member may take part in a self-assignment: `w = w` for a
  struct of a span and a size is Stone (STN-92).
- A cast or a braced initializer to a std iterator type is judged by its
  operand: `static_cast<It>(&x)` is no position in a container
  (STN-167).
- An iterator over `std::array<D, N>` converted to an iterator over
  `std::array<B, N>`, B a base of D, is no position: stepping it is
  undefined (STN-167).
- A step on a std iterator pointer that may be null is rejected, as a
  dereference is: `It it{}; ++it;`, and `++` from `begin()` of a
  `std::array<T, 0>`. A stepped parameter is required non-null (STN-39,
  STN-89).
- **`std::async` that shares nothing with its task.** A call of
  `std::async` is Stone when the task gets only copies of value types
  that borrow nothing, and the task itself touches no shared state: no
  input or output, no virtual call, no hidden state in std functions.
  The future must stay alone (STN-190).
- A local `std::vector` of futures may collect the tasks: built empty,
  filled only with `push_back` or `emplace_back` of `std::async`, and
  emptied by one range-for over `auto&`, after which the vector is not
  named again. Each element is then a future of its own (STN-190).
- `std::async` may lend its task what only reads: `std::cref(x)`,
  `std::span<const T>`, `std::string_view` and `const T*` of a value
  type. The local future that the call initializes holds those loans
  until `get()` returns or the future ends, and nothing may write to
  what they borrow meanwhile (STN-192).
- **Positions in an owned array** that Stone sees stay inside it: a
  constant position read through (`*(a + k)` with k < N), one range of
  one array given to a std function (`std::sort(a, a + 4)`), and the loop
  `for (T* p = a; p != a + N; ++p)` that only reads through p. Other
  pointers into an array stay rejected, and the reason names the
  permitted forms. `std::end(a)` is one past the end: it may bound a
  range or a loop, but is not read through (STN-191).
- `c.data()` is a position as well: of a `std::array` as the array's
  own decay, and of a `std::vector`, string or `std::span` as the start
  of a range or of the loop `for (T* p = v.data(); p != v.data() +
  v.size(); ++p)`. The pointer borrows the container as an iterator does
  (STN-191).
- `a.end()` of a `std::array` is one past the end: `*a.end()`, or
  passing it to a function that dereferences it, is no longer Stone.
  `a.end() - k` with a constant 1 <= k <= N, and `--it` from the end,
  give an element (STN-191).
- A `static_cast` or functional cast between pointer types keeps its
  operand's null state: `static_cast<B*>(&d)` and the cast of `begin()`
  are not null, the cast of `nullptr` is (STN-89).
- The elements of a `std::tuple` or `std::variant` are seen one by one in
  the type checks: a mutex or thread in a tuple field marks the class as
  shared between threads (STN-179), and Bronze follows the old value
  through a tuple assignment whose element has its own `operator=`
  (BRZ-8).
- A `std::thread` or `std::jthread` as an element of a container or as a
  field is rejected: clearing a `std::vector<std::thread>` with a
  joinable thread ends in `std::terminate` (STN-169).
- A std iterator of class type made with no position (`It it;`,
  `It{}`) is rejected where it is made. Iterators whose default value is
  an end, such as stream, regex and directory iterators, are not
  affected (STN-89).
- `std::sort(a.data(), a.data() + 4)` on a `std::array` that is not
  const is Stone: `a.data() + k` reads the array as `a.data() +
  a.size()` did (STN-191).
- A comparator written mirrored, `return y >= x;`, is named by its order
  in the reason: (a <= b) (STN-177).

### Silver

- **Writable `std::span<T>`.** A write through the span writes its source,
  and a function's contract gives the elements of its `std::span<T>`
  parameters new values, as for a `T&`. In an induction loop a round may
  write a `std::span<T>` part of the data, so a function that writes its
  whole output part by part is proved for every size (SLV-129).
- **A `std::vector` of any size.** Where every `std::vector` in a proof is
  a reference parameter used in place, and none is made, copied or
  resized, a bounded proof is proved again with the vector's data as an
  object of its own size. Proved there, the verdict has no size bound; an
  error found there is reported "(with a std::vector of any size)"
  (SLV-130).
- **Positions in an array** that Stone permits (STN-191) are translated
  as indexes: `*(a + k)`, the loop `for (T* p = a; p != a + N; ++p)`, and
  a range given to `std::sort`, `std::fill`, `std::reverse` or
  `std::accumulate` (SLV-131).
- When an index into a container with `at()` is not proved, the reason
  ends with a tip: prove it, or use `at()` to throw `std::out_of_range`
  instead (SLV-132).
- When a division may fail and the function divides by its own integer
  parameters, Silver tries `!= 0` and then `> 0` on them as a
  precondition; if one proves the function, the reason ends with it:
  "(with PORK_PRE(parts > 0) the proof holds)" (SLV-133).
- A local iterator of a `std::array` is an index into the array: each
  step is proved to stay within [begin(), end()], and `*it`, `it->m` and
  passing it on are proved to be before end(). `std::sort`, `std::fill`,
  `std::reverse` and `std::accumulate` over two such positions of one
  array are translated too (SLV-134).
- The `PORK_PRE` tip after a failed division is not given when it would
  contradict an existing precondition and leave the proof no input, nor
  when it would name an element of a parameter pack by its C name
  (SLV-133).
- A parameter or variable whose name is a keyword in C, such as
  `restrict` or `typeof`, can be proved, and the reasons show its C++
  name (SLV-107).
- The `PORK_PRE` tip after a failed division also knows an overflow,
  `INT_MIN / -1` or `INT_MIN % -1`: it tries `d != -1` last, with
  `d != 0` before it when a division by zero is also possible (SLV-133).
- A line that no vector within `--vector-bound` reaches, such as
  `if (v.size() >= 64) return v[64];`, is decided in the model where a
  vector has any size, in the function itself or in a function it calls:
  the error there is the reason, or the function is silver with no size
  bound. Before, the reason was that the line is never reached (SLV-130).
- A reason names a call by its C++ name, `100 / zero_of(...)`, not by
  the name of its value in the C program (SLV-107).
- `std::to_chars` into a local `std::array<char, N>` is translated, for
  integers, `float` and `double`: the result's `ec` and `ptr`, the
  digits as a `std::string(b.data(), ptr)`, and an exact proof that N is
  large enough (SLV-135). `std::from_chars` also reads a `float` or
  `double` (SLV-111).
- A `std::string_view` or `std::span` of const elements inside an input
  (an element of a `std::vector`, a member of a `std::pair`, a field)
  gets data of its own in the proof, as a view parameter does:
  `w[6].front()` after a check of `empty()` is no longer a false null
  dereference (SLV-45).
- `o->m(args)` on a `std::optional` is translated as `(*o).m(args)`,
  also for a call that writes to the value (`o->push_back(x)`) (SLV-23).
- The summary counts the functions the prover gave no answer for apart
  at their level: `5 stone (2 without an answer)` (SLV-89).
- `std::numeric_limits<T>::max()`, `min()`, `lowest()`, `epsilon()` and
  the other members for an arithmetic T are constants in a proof: an
  overflow check `a <= std::numeric_limits<int>::max() - b` is proved as
  with a literal (SLV-137).
- **Output through `std::ostream&`.** A function with a `std::ostream&`
  parameter, a user inserter (`operator<<` that returns its stream), and
  `std::println` to such a parameter are proved as the values they
  write (SLV-138).
- A call of `std::hash<T>` for a scalar or a string is translated, and
  a `std::unordered_map` or `std::unordered_set` whose key is a class of
  the program, with `operator==` and the program's `std::hash`
  specialization, is modelled as a string key is; a run-time error in
  the hash is found where the container is used (SLV-139).
- A `PORK_PRE` part `a + c <= b` with unsigned values, which wraps
  around, is tried as `a <= b && b - a >= c`; when that proves the
  function, the reason says so (SLV-136).
- When a caller's proof fails with a called function's `PORK_POST`, and
  holds with its body instead, the reason says the postcondition says too
  little (SLV-143).
- A note on stderr for a loop whose step does nothing once a flag is
  set but still runs every round: `if (!step(...)) break;` may be faster.
  A note changes no verdict; `--hints=no` leaves it out (SLV-142).
- The `operator==` of a class key of an unordered container may be a
  hidden friend or a function in the key's namespace (SLV-139).
- A local `std::map`, `std::set`, `std::unordered_map` or
  `std::unordered_set` constructed empty is translated (SLV-58).
- **Invariants inside inputs.** The `PORK_INVARIANT` of an object in a
  field, an element of a `std::array` or `std::vector`, or the value of a
  `std::optional` is assumed on entry and checked on return, as for a
  parameter (SLV-19).

## 0.12.0

Changes since 0.11.0.

### Stone

- **Ownership and loans:**
  - Where a `std::unique_ptr` gets its object (STN-186).
  - `std::shared_ptr` and `std::weak_ptr` as shared owners with read
    access only (STN-88).
  - `release()`, custom deleters and `std::unique_ptr<T[]>`.
  - Owners that may be empty, owners in built-in arrays, and loans through
    iterators and the flat containers.
- **Composition roots:** a local service may borrow local adapters as its
  ports (STN-188).
- **Comparators:** a comparator that is only `a <= b`, or that changes what
  it compares, is rejected (STN-177).
- **Wider std trust:**
  - `<chrono>`, `<random>`, `<cmath>` and `<cctype>`.
  - `std::complex`, `std::valarray` and `std::bitset`.
  - `std::multimap`, `std::multiset`, the unordered containers, the flat
    containers, `std::hash` and `std::any`.
  - The ranges algorithms and the numeric algorithms.
- **Output:** streams, the `printf` family with a literal format,
  manipulators, wide streams, and C strings that are known to be
  null-terminated (STN-170).
- **Polymorphism:** the program's own polymorphic classes as values,
  `dynamic_cast`, and the program's own exception classes, thrown and
  caught (STN-50, STN-83).
- **Side effects:** more forms are accepted, for example `&&`, `||` and
  `?:` with one place per operand, std accessors that only read, and copies
  that only read (STN-20, STN-21).
- **Classes:** methods that read or write around bad fields (STN-179,
  STN-180), and what a Stone verdict says about a class (STN-178).
- **Compiler-dependent code:** macros, attributes and conditional
  declarations (STN-131, STN-182, STN-184).
- **Self-assignment:** a trivial assignment may assign an object to itself
  (STN-86).
- **Callables** that shall only read the elements they are given
  (STN-189).

### Bronze

- **Flows** are computed for `std::string_view` parameters, `std::move`
  arguments, `->` on a `std::optional`, the streams returned by
  `std::getline` and `>>`, and empty destructors (BRZ-3).
- **File system:** a call in `std::filesystem` depends on the file system,
  so its flow is not computed (BRZ-2, BRZ-3).

### Silver

- **Loops proved by induction.** A loop whose round is one call of a step
  function with a contract is proved for every size. This covers for,
  while and range-for loops, nested loops, counting fields, rounds that
  write state or leave the loop early, and rounds that write the
  container of the condition or a `std::array`. Where induction does not
  apply, pork falls back to unrolling (SLV-125). See
  [docs/provable_code.md](docs/provable_code.md).
- **Search loops** are proved as one round at any position (SLV-127).
- **The size bound is stated in the verdict** (SLV-128). A second proof
  runs with twice the bound (SLV-119), and loops over a container stop
  after N + G + 1 rounds (SLV-124).
- **More std types:**
  - `std::list` and `std::forward_list`, `std::deque`, and sequences built
    from ranges, `assign` and arrays (SLV-84, SLV-122, SLV-123, SLV-126).
  - Parts of a large array as `std::span` (SLV-120).
  - `std::expected` and `std::unexpected` (SLV-113), and `std::from_chars`
    for integers (SLV-111).
  - `std::format` as an unknown string, `std::filesystem::path` as its
    text, `std::transform`, `std::tolower` and `std::toupper`, and
    `find_first_of` with its relatives.
  - `std::copy` from a whole `std::array` (SLV-95).
  - Pointer members and `std::shared_ptr` members as placeholders
    (SLV-117, SLV-118).
- **Exceptions:** try and catch blocks are translated, as are the
  program's own exception classes and `e.what()` in a handler (SLV-43).
- **Integer conversions:** implicit conversions are checked without
  `--silver-strict` (SLV-121), and so is the signed operand of a
  comparison with an unsigned value (SLV-115).
- **Strict weak ordering:** Silver proves a comparator's ordering, which
  Stone takes as an assumption (SLV-110).
- **Assignment:** the right side is evaluated before the left side
  (SLV-109).
- **Invariants** of class templates and their specializations (SLV-19).
- **ESBMC** tries a single query first.

### Other

- `--reasons-out` writes every reason for each function as JSON lines.
- `--summary=units` shows the classes and files that are wholly Stone, and
  the three most common reasons for not-stone.
- Progress is shown on a terminal. The emoji starts each verdict line, the
  summary gives one level per line, and clang's warnings are printed on
  lines of their own.
- The corpus tests share one pork pass and are split into test groups.
  Silver tests run at pork's default level.
- The release and debug builds compile without warnings.
