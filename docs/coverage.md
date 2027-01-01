# What each Pork level covers

The specifications ([Stone](../spec/1_stone.txt), [Bronze](../spec/3_bronze.txt),
[Silver](../spec/2_silver.txt)) are ordered by rule. This page is ordered by
kind of error: for each area it says which level rules it out, under which
conditions, and what no level covers. How each guarantee is tested is in
[Verification confidence](verification-confidence.md).

Levels are cumulative. A Silver function is also Bronze and Stone, and a
Stone verdict means the function and everything it calls is Stone or
trusted (STN-23). A function defined in several translation units (an inline
function in a header) gets one verdict; if the definitions differ after
preprocessing it is rejected (STN-94).

Gold and Diamond sit on top. [Gold](../examples/gold/README.md)
requires Silver and covers no further kind of error: it shows that a
proved `PORK_POST` restricts the result (see Functional correctness
below). [Diamond](diamond.md) requires Gold and adds one property: the
function returns what a named reference returns (see Functional
correctness). [Shield](shield.md) is not a level of a function but of one built
executable: it covers code that a function verdict cannot see, namely
whether every function linked into the executable was analysed (see
[What has a verdict](#conditions-on-every-verdict)).

Legend:

- **Ruled out:** the level rejects every function where the error can occur.
- **Checked:** the level proves the error unreachable for admissible inputs,
  or the function does not get the verdict.
- **Assumed:** the level relies on it without checking it. The verdict
  reports the assumption, or it follows from the conditions below.
- **—:** the level says nothing about it.

## Memory and lifetime

| Area | Stone | Bronze | Silver | Not covered, assumptions | Rules |
|---|---|---|---|---|---|
| Dangling references, use after free, invalidated iterators | Ruled out (loan model) | — | Relies on Stone | Library operations follow `summaries/std.txt`. Owned-array and vector indices are assumed in bounds by the loan model and checked by Silver (see out-of-bounds access). A loan stored in a parameter or `*this` counts as used until the function returns, and an object outside the function never stores a loan of its own storage. A local struct with span, iterator or pointer fields holds one set of loans for the whole object (the origin grows when a field is assigned), and a function that stores a loan in a parameter says so in its summary. An object that borrows from its own storage is not moved, also when a std container or std::swap would move it (STN-110). A view taken from a span or string_view member stays valid when the object changes, if the object only holds views and scalars (STN-193). What a parameter holds through pointers, references and `std::reference_wrapper` (`std::vector<Item*>&`) is an object of those types: a write through it does not end a loan into an object of a type that neither lies in it nor holds it (STN-239). | STN-31–36, STN-39, STN-62, STN-74, STN-92, STN-93, STN-110, STN-193, STN-239 |
| Aliasing between arguments, `*this` and hidden references | Ruled out | — | Relies on Stone | Calls through ports count as side effects, and calls through context references unless the called function (transitively, over all translation units) does not write through a hidden reference. Calls from outside the analysis are not checked: such a caller can pass the same object twice. | STN-20, STN-21, STN-26, STN-53–55, STN-62, STN-109 |
| Raw pointers and ownership | Ruled out, except loan values (`get_if`, iterators, span, observing pointer parameters), `unique_ptr` without raw-pointer transfer, and owning fields (RAII) | — | — | `std::unique_ptr` is a trusted type. `p.get()` is a loan of the owned object (a use after `p.reset()` or a move of `p` is rejected); `p.release()` and construction or `reset` from a raw pointer are rejected, except `std::unique_ptr<T> t{o.release()}` and `t.reset(o.release())` with the same type. A `unique_ptr` may be moved out of a field or an element and checked afterwards (STN-90). A reference to what a `unique_ptr` element owns survives `push_back`, `insert` and `reserve` (STN-91). `std::shared_ptr` and `std::weak_ptr` of a value type are shared owners: two copies may be the same object, so the loan model sees the object behind every owner of one T as one place, and a write through one owner ends the loans through the others (STN-236). Writes go through an owner that is not const, to a T that holds no owner of its own (STN-88, STN-236). A task or thread that gets a shared owner borrows the object until it is waited for: to write when its function writes it, to read otherwise (STN-237); a queue port carries one only of a T that no function writes through shared ownership. For a private scalar `T*` field, Stone checks that each method preserves exclusive ownership or leaves the field empty. The allocated value must carry no loans. A method can replace, swap or transfer ownership under the [field rules](stone_model.md#owning-fields-and-method-proofs). Explicit destructor calls are rejected. | STN-3, STN-12, STN-19, STN-39, STN-69, STN-88, STN-90, STN-91, STN-106, STN-107, STN-112, STN-236, STN-237 |
| Null dereference | `std::unique_ptr` and owning fields (`*p`, `p->`) and local pointers from `get()` or `nullptr` | — | Checked (`get_if`, nullable return) | Stone: an empty `std::unique_ptr` is not dereferenced (after `reset()`, `= nullptr`, a move, default construction or `{nullptr}`; a check `if (p)` or an assignment from `make_unique` makes it non-empty). Parameters and `*this` are assumed non-empty and the caller is checked; a call without a summary (in the translation unit, or from the analysed unit that defines the function) may empty what it can change. Observing pointer parameters (`T*`, `const T*`) may be null: a dereference before a check becomes the requirement `requires non-null 'p'` in the verdict, and callers are checked against it; `std::get_if` and own pointer returns may be null. Pointer forms Silver does not translate give `not silver`. Silver translates `std::unique_ptr<T>` and `std::unique_ptr<T[]>`: `*p`, `p->` and `buf[i]` on an empty one are findings. | STN-89, STN-112, SLV-12, SLV-27, SLV-50, SLV-57, SLV-146 |
| Out-of-bounds access: `std::vector`, `std::span`, `std::string` | Not checked | — | Checked | Proved up to `--vector-bound` elements, reported as `silver (up to N elements)`; a vector of integers taken by reference and used in place is proved for every size (SLV-130). Growing past the bound is a finding. Iterators of `std::vector` and `std::string` are indices: `*it` at `end()` is a finding; steps, arithmetic, `find`, `any_of`, `count` and the like are translated; other algorithms not yet (`not silver`). | SLV-13, SLV-15, SLV-22, SLV-24, SLV-35, SLV-48, SLV-130 |
| Out-of-bounds access: owned C arrays, `std::array` and `std::unique_ptr<T[]>` | Not checked | Index assumed in bounds | Checked: every subscript, `std::array::operator[]` and `at`, and `buf[i]` against the number of elements, which the model of `std::unique_ptr<T[]>` carries | Pointers in the forms Stone permits (`*(a + k)`, the loop to `a + N`, a range given to sort, fill, reverse, accumulate; the same over `data()`) are indexes into the array. A local iterator of a `std::array` is an index: every step is checked to stay in [begin(), end()], and `*it`, `it->m` and passing it to a function are checked not to be end(). Not translated yet: elements built by a user-provided constructor, `std::array<T, 0>`, iterator parameters and return values, other algorithms over pointers, and free functions on `std::array` (`not silver`). | STN-75, STN-191, SLV-44, SLV-131, SLV-134, SLV-146 |
| `std::optional` without a value | Not checked | — | Checked | | SLV-14 |
| Reads of uninitialized values | Ruled out | — | Relies on Stone | Scalars without initializer use clang's uninitialized-values analysis. | STN-15–17, STN-2, STN-66 |

## Arithmetic

| Area | Stone | Bronze | Silver | Not covered, assumptions | Rules |
|---|---|---|---|---|---|
| Signed integer overflow | — | — | Checked | | SLV-5 |
| Division and remainder by zero (integer and floating point) | — | — | Checked | | SLV-6, SLV-7 |
| Shifts out of range | — | — | Checked | | SLV-8 |
| Floating-point overflow to ±inf, NaN results | — | — | Checked, also in a narrowing conversion (`double` to `float`) | Inputs are assumed finite. A caller outside the analysis can still pass NaN or inf. | SLV-9, SLV-10, SLV-22 |
| Float to integer conversion that does not fit | — | — | Checked | | SLV-11 |
| Enum values | A switch with a case for every enumerator can take no case | Same path as Stone | A conversion outside the range of an enum without a fixed type is checked | An enum with a fixed type can hold any value of that type. Silver assumes inputs only within the enum's range. | STN-13, SLV-11, SLV-22 |
| Unsigned wraparound, lossy integer conversions | — | — | Checked only with `--silver-strict` | Both are defined behaviour in C++, so plain Silver allows them. | SLV-29, SLV-30 |
| Floating-point rounding and accuracy | — | — | — | Not covered. Write a `PORK_POST` with a bound to state an accuracy requirement. | |
| Vector types and x86 intrinsics (SIMD) | Value types: `vector_size` and `ext_vector_type` of 16, 32 or 64 bytes with a power of two of integer, float or double lanes, `__m128` to `__m512`; element-wise operators, `v[k]`, shuffles, conversions; the intrinsics that are value operations (`summaries/intrinsics.txt`) | A vector is one value: writing a lane makes it depend on what was written | Checked per lane: integer lanes wrap; division by a lane that is 0 or the minimum by -1, shift counts, float lanes, float-to-integer conversions and element indices are findings. Intrinsics are translated from their header bodies; a builtin they call needs a model (`summaries/x86_builtins.txt`), which the verdict assumes; one without a model is `not silver (not supported yet)` | Unaligned loads and stores at a position in a std::span, std::array, std::vector or array, also a field (`_mm_loadu_si128((const __m128i*)(s.data() + i))`, `_mm_storeu_si128((__m128i*)a.data(), v)`), in range by Silver (STN-273, SLV-262). Rejected: aligned and masked loads and stores, gathers, processor state (`_mm_getcsr`), undefined lanes (`_mm_undefined_ps`, shuffle lane -1), other lane counts and sizes, bool lanes, NEON and SVE, `std::simd`. | STN-269 |

## Hidden state, effects and code that runs

| Area | Stone | Bronze | Silver | Not covered, assumptions | Rules |
|---|---|---|---|---|---|
| Mutable globals, `static` and `thread_local` locals | Ruled out (constants allowed) | — | — | | STN-14, STN-22 |
| Side effects inside expressions, unsequenced writes | Ruled out | — | — | | STN-20, STN-21 |
| Code that runs implicitly: destructors, copies, user code inside std | Accounted for (each runs code that must be Stone) | — | User destructors and copy/move functions give `not silver` | | STN-67, STN-68, STN-72, STN-82, SLV-40 |
| Type punning: unions, `reinterpret_cast`, `const_cast` | Scalar unions in Stone; the rest ruled out | — | — | `std::variant` is a trusted type. A scalar union (scalar members only) is a value type in Stone, which allows writes and reads. Silver keeps its active member: in C++ a read (also a read-modify-write or a binding) and a store to a part need the member active; in C another member may be read when every byte read is written, and a `_Bool` read is 0 or 1. Contracts name the active member with `PORK_ACTIVE(u.m)`. | STN-2, STN-19, STN-268, SLV-254 |
| Virtual dispatch | Allowed when every known implementation is Stone | — | Only through an interface contract, with Liskov checks | Implementations outside the analysed sources are reported as the assumption `dispatch I::f`. | STN-50–56, SLV-34, SLV-37, SLV-38 |

## Data flow

| Area | Stone | Bronze | Silver | Not covered, assumptions | Rules |
|---|---|---|---|---|---|
| An output depends on an input it should not | — | Checked where `PORK_DEPENDS` is declared | Requires Bronze | Without a requirement nothing is promised. An allowed port covers everything its implementations can reach, also other arguments they hold references to. A requirement can be widened or removed; the verdict does not show that it changed. Only normal return is described. Overestimates count as dependencies. | BRZ-1–6 |
| Flow that cannot be computed (pointers, views, lambdas as values) | — | No Bronze for a function with a requirement | — | | BRZ-3 |

## Control flow and contracts

| Area | Stone | Bronze | Silver | Not covered, assumptions | Rules |
|---|---|---|---|---|---|
| Non-termination | — | — | Checked: every loop and recursion ends within `--unwind` | A function that needs more iterations is not Silver, so Silver means bounded. A function whose contracts lead back to itself is not Silver. | SLV-16, SLV-18 |
| Exceptions | Only `throw` of a `<stdexcept>` type with a literal; `try` with handlers `catch (...)` or `catch (const E&)` for std's exceptions, the handler reached from every point of the try block | Normal return only; a function with `try` is not computed | Checked: no reachable `throw`; a function with `try` is not translated | Exceptions from the library itself (for example allocation failure) are not modelled outside a `try` block. | STN-13, STN-83, STN-175, SLV-43 |
| Preconditions at calls | Placement, and a pure condition | — | Checked at every analysed call | Callers outside the analysis are not checked. | STN-42, SLV-17, SLV-20, SLV-32 |
| Functional correctness | — | Dependencies only | As far as `PORK_POST`, `PORK_INVARIANT` and `assert` state it | Nothing beyond what the contracts say. An invariant is assumed and checked also for objects inside a value: in a field, a `std::array` or `std::vector` element and an engaged `std::optional`; not in maps, `std::deque` or `std::list`. | SLV-18, SLV-19, SLV-33 |
| A postcondition that promises nothing | — | — | — (Gold, with `--gold`: proved to rule out some result) | Gold says that a `PORK_POST` restricts the result, not that it is the one callers need. A postcondition that rules out one unusual result is Gold. | [Gold](../examples/gold/README.md) |
| A replacement that differs from the function it replaces | — | — | Checked when `PORK_EQUIVALENT` names a reference: every input the reference allows, every observable result (Diamond, with `--diamond`) | Diamond says that the two functions agree, not that the reference is right; a helper both call can carry a mistake into both. Pointer results, external functions and recursion are not supported. | [Diamond](diamond.md), DIA-1 to DIA-6 |

## Threads and tasks

Stone code may start tasks and threads in a few forms. Within them Stone
rules out data races and a task that outlives what it borrows. Silver
translates the supported forms below as calls in one thread. Everything else that
starts a thread or shares memory with one is rejected.

| Area | Stone | Bronze | Silver | Not covered, assumptions | Rules |
|---|---|---|---|---|---|
| `std::async` with a local `std::future` | Allowed when the task gets copies of values, loans that only read (`std::cref`, `std::span<const T>`, `const T*`), `std::ref(x)` to write, a constant part of an array (`s.first(k)`, `s.last(k)`, `s.subspan(k, m)`) or a lambda that captures locals by reference; the future is a local waited for with `get()` or `wait()`, or the call is waited for right away. What the task calls is Stone and has no I/O, no virtual call and no hidden shared state. While the task holds a loan, the function does not touch what the task may write and does not change what it reads. | — | Translated: the task is the call where it starts; a task with `std::launch::deferred` runs only if `get()` or `wait()` fetches it, and with no policy it may be either. `get()` and `wait()` require `valid()`. | `std::async` and `std::future::get` are assumptions: the thread can be started, and `get()` rethrows the task's exception. Silver needs the task's function to be proved not to throw. | STN-190, STN-192, STN-205, STN-208, STN-209, SLV-159 |
| A local `std::jthread` | Allowed with the same arguments as `std::async`, used only by `join()`, `joinable()` and `request_stop()`. Its loans end at `join()`, on a branch where `joinable()` is false, or at the end of its block. It may also be a local of a lambda's body, such as the task of another thread, where it ends before the lambda returns. | — | Translated in the same way. `join()` on a thread that is not joinable is a finding. A thread started inside the task of another is translated when the tasks are named functions, not yet when the outer task is a lambda. | `join()` is assumed to throw `std::system_error` when the thread was joined already. An exception that leaves the thread's function calls `std::terminate`. | STN-206, SLV-159 |
| A function that takes a `std::stop_token` first | Allowed in a `std::jthread`; only `stop_requested()` and `stop_possible()` | — | Each query gives an unknown value | | STN-211, SLV-158 |
| Vectors of tasks and threads | A local `std::vector<std::future<R>>` filled with `push_back(std::async(...))`, emptied by one range-for with `get()`, and a local `std::vector<std::jthread>` filled with `emplace_back(f, args...)` and joined by `for (std::jthread& t : v) t.join();` with optional independent scalar work | — | Without extra work in the join loop, translated as a vector of the results, or of whether each thread is joinable | | STN-190, STN-192, STN-210, SLV-159 |
| Parallel algorithms | `std::for_each`, `std::for_each_n` and `std::transform` with an execution policy, when each call of the function writes only its own element and reads nothing another call writes | — | Translated as the call without the policy | An exception that leaves the function calls `std::terminate`. Other algorithms with a policy are rejected. | STN-204, SLV-157 |
| Messages to other threads or processes | An interface marked `PORK_QUEUE` (or `queue C` in a trust file) is a queue port: what goes through it is a value, a view read during the call, a `std::unique_ptr` moved in or a `std::shared_ptr<const T>` of a T that no function writes through shared ownership (STN-236) | — | Like any call through an interface | The implementation is trusted to copy what it reads before it returns and to be called from one thread at a time, and is reported as the assumption `queue C`. | STN-207 |
| A self-locking class | A class with private fields, no bases and no friends, and one `std::mutex` field (it may be `mutable`). Instance methods access fields under a local `std::scoped_lock`, `std::lock_guard` or `std::unique_lock` on the receiver's mutex. A private helper uses its caller's lock and may return an internal reference for use under that lock. Construction and destruction have exclusive access to the receiver. A copied value may leave the block. Loans into protected state end before unlocking. Under the lock it reaches only the fields of `*this`, calls no unknown target, and starts or waits for no thread. It may be written through a `std::shared_ptr` from several threads. Deadlock, step 1: while it holds its lock, nothing it calls takes another lock or the same one again. | — | — | The lock is an assumption (`std::scoped_lock`). Two locks at once (a lock order) are not supported yet. | STN-238 |
| An atomic counter or flag | `std::atomic<T>` with `T` an integer type or `bool`, as a local, a reference parameter or the object behind a `std::shared_ptr` (on the terms of a self-locking class), used only through `load()`, `store(v)`, `fetch_add(v)` and `fetch_sub(v)` with the default order. A task that borrows it does not keep the caller from using it. Other operations (`exchange`, `compare_exchange_*`, `++`, the conversion), an order written out, other atomics and an atomic inside another type are rejected. | — | Not translated yet (`Silver does not handle type std::atomic<int>`) | Two operations are two accesses: Stone proves there is no data race, not that `load()` after `fetch_add()` sees no other thread's change. | STN-265 |
| Waiting on a condition variable | A `std::condition_variable` field of a self-locking class, notified with `notify_one()` or `notify_all()` (with or without the lock), and waited on only by the statement `cv.wait(lock, [this] { return expr; });` in a public instance method, with `lock` a local `std::unique_lock` of the class's mutex used for nothing else and a predicate that only reads fields through const members. Every loan into a field ends at the wait; a value copied out before it stays usable. A wait without a predicate, `wait_for`, `wait_until`, a wait in a helper or a lambda, `std::condition_variable_any` and a condition variable outside a self-locking class are rejected. | — | Not translated yet | Stone proves the waiting thread does not race; not that a notify ever comes (a wait no notify ends blocks for ever), and a notify is not kept for a later waiter. | STN-266, STN-238 |
| A local `std::thread` | Every path to destruction must join exactly once. Stone tracks `joinable()`, branches, loops, exceptions and outstanding loans. | — | Translated as a `std::jthread` only for an immediate join with no other uses | `type std::thread` and `std::thread::join` are assumptions | STN-249, SLV-159 |
| Everything else: other uses of `std::thread`, `detach()`, `std::shared_future`, `wait_for`, mutexes, atomics, condition variables, latches, semaphores, `thread_local`, OpenMP | Rejected. `std::thread`, `wait_for` and other uses of `std::thread`, `std::jthread`, `std::async` and `std::future` that no rule above covers, and every use of `std::shared_future`, `std::promise`, `std::packaged_task`, atomics other than the counters of STN-265, latches, barriers and semaphores, give `threads are not supported (STN-169)`, or the reason of the rule whose form they miss (`detach()`: STN-206); mutexes and condition variables outside a self-locking class (STN-266) are rejected as types that hold a union. | — | — | A trust file can still cover one of them, and the verdict then carries it as an assumption, but Pork does not check what such code shares with other threads, so the reason does not suggest it. | STN-13, STN-14, STN-169 |

## Outside every level

These are not covered by any verdict.

- **Threads that the analysed code does not start.** Stone assumes that
  no thread outside the analysis reads or writes what a Stone function
  reaches while it runs (STN-169). Code outside the analysis that calls
  Stone functions from several threads, or from a signal handler, is not
  checked: two threads that call them with the same `T&` can race. The
  threads that Stone code starts itself are checked; see
  [Threads and tasks](#threads-and-tasks).
- **Deadlock, starvation and progress.** A task or thread that never ends
  makes the `get()`, `join()` or destructor that waits for it wait forever.
  Silver proves that the task's own function ends within `--unwind`, but
  not how long the program waits for a thread to be scheduled. Two
  self-locking classes do not wait for each other: while one holds its
  lock, nothing it calls takes a lock (STN-238).
- **Stack depth.** Recursion is bounded by `--unwind`, but stack size is not
  checked by default. With `--stack-usage=DIR` and the frame sizes of
  clang's `-fstack-usage`, a Silver verdict reports a bound on the stack one
  call uses, or why it is unknown (SLV-250 to SLV-253). It is a number, not a
  check against a limit, and it needs the sizes of library functions and
  compiler-inserted routines from `--stack-summary`. `--stack-limit=N` makes
  a bound over N, or an unknown one, `not silver (stack limit)`, and each
  place that starts a std::thread or std::jthread gets the bound of the
  thread's stack, checked against `--thread-stack` (SLV-256, SLV-257).
- **Resource exhaustion.** Allocation failure and other out-of-memory
  conditions are not modelled. Whether a function may allocate at all is
  reported with `--allocation` (STN-270), but not how much it allocates.
- **I/O, the operating system, time.** These are reachable only through
  trusted functions and contracts, so their behaviour is assumed.
- **Timing and side channels.**

## Conditions on every verdict

A verdict holds only under these conditions. They apply to every row
above.

- **The analysed build.** The verdict is for the source and compiler flags
  that Pork analysed. Annotations have no effect at run time. Code built
  with other flags, macros or `NDEBUG` settings, or code changed after the
  analysis, is not covered. Code that the compiler chooses (`#if` on
  `__clang__`, `__GNUC__`, `_MSC_VER` and the like) is not Stone, since
  another compiler may see other code (STN-131). An attribute or pragma
  that Pork does not know (`summaries/attributes.txt`) makes the function
  not Stone, also one the compiler ignores (STN-251).
  Silver also checks that the build fits its proof model (SLV-2).
  An incompatible target ABI, `-fpack-struct` or `-fshort-enums`
  limits proofs for the affected translation unit and callers that
  depend on it. For floating-point proofs, Silver also refuses dynamic
  rounding (`-frounding-math`), fast-math modes that change arithmetic
  semantics, and contraction on targets that can fuse operations.
  Local floating-point pragma overrides are unsupported.
- **Trusted code.** Trusted functions and types (trust file,
  `pork::trusted`, the standard library) are assumed correct and are
  reported as assumptions. Silver also assumes that their C contracts are
  correct (SLV-21). Stone does not check the preconditions of trusted
  functions: `std::sort` with a comparator that is not a strict weak
  ordering is Stone and can overflow a buffer inside the library.
- **Library effects.** The loan model takes the effects of std functions
  from `summaries/std.txt`. A wrong line there is a wrong guarantee.
- **The Silver model.** Silver proves the generated C (SLV-2). It assumes
  that the translation preserves the C++ behaviour, as well as the input
  assumptions of SLV-22 and the bounds `--vector-bound` and `--unwind`.
  Every statement of the function must be reachable under the model, so
  that no proof holds only because code is never entered (SLV-52). A program
  without loops may be proved by Frama-C/Eva instead of the prover (SLV-87);
  its proof is then trusted in the same way.
- **What has a verdict.** Templates that are never instantiated and code
  with compile errors get no verdict. Lambda bodies are judged as part of
  the enclosing function. A function verdict says nothing about code that
  was not analysed but is linked into the program; [Shield](shield.md)
  checks that for one built executable, in its first build profile.
