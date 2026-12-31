# Help entries

Each entry explains one common verdict: when you see it, why pork says it, what to write
instead, what is not a fix, and where to read more. The ids are stable: an entry is never
renumbered, and a removed entry stays as "(removed)".

pork names the entry last on the verdict's line (` [HLP-SPAN-1]`), and in the `help` field of
[`--reasons-out`](../reasons.md). `pork --explain HLP-SPAN-1` writes an entry, and
`--hints=no` leaves the names out. A reason that more than one case can give names no entry:
none rather than the wrong one. A hint that is not about a reason, such as a loop that does
more work than it needs, is a `note:` on stderr that names its entry.

| Id | When you see it | Instead |
|---|---|---|
| [HLP-SPAN-1](HLP-SPAN-1.md) | a pointer used as an array: `ArraySubscriptExpr on a pointer`, pointer arithmetic | `std::span` |
| [HLP-MEMCPY-1](HLP-MEMCPY-1.md) | `memcpy` or `memmove` on part of a buffer | `std::copy_n` or `std::ranges::copy` between separate buffers, or a local array for a word |
| [HLP-GNU-ASSERT-1](HLP-GNU-ASSERT-1.md) | `assert` in GNU C: `cannot follow the loans of StmtExpr, the GNU form of assert` | `-std=c11` or `-std=c23` |
| [HLP-GLOBAL-1](HLP-GLOBAL-1.md) | a variable with static storage | the state as a parameter, constants as `constexpr` |
| [HLP-EFFECT-1](HLP-EFFECT-1.md) | a side effect inside an expression | separate statements |
| [HLP-ALIAS-1](HLP-ALIAS-1.md) | two operands of a call may be the same object | a local copy, or two separate objects |
| [HLP-CRTP-1](HLP-CRTP-1.md) | `static_cast<const D&>(*this)` in a base class where the CRTP closed world does not hold | remove what breaks it, or an explicit object parameter, `this const auto& self` |
| [HLP-PORT-1](HLP-PORT-1.md) | a view (`std::string_view`, `std::span`, a reference into a container) read after a call on a port | read before the call, or a copy of one's own |
| [HLP-REFFIELD-1](HLP-REFFIELD-1.md) | a reference to a port or stream as a field | the port as a parameter of each call |
| [HLP-CTOR-1](HLP-CTOR-1.md) | the object under construction or destruction handed to a dispatching call | a `start()` member called after construction |
| [HLP-OWN-1](HLP-OWN-1.md) | `new` outside an owning field | `std::make_unique`, a container |
| [HLP-DEPENDS-1](HLP-DEPENDS-1.md) | an output depends on more than `PORK_DEPENDS` allows | remove the dependence, or widen the declaration on purpose |
| [HLP-RELIES-1](HLP-RELIES-1.md) | relies on an unproven postcondition | fix the called function first |
| [HLP-LOOPINV-1](HLP-LOOPINV-1.md) | the loop invariant of an induction loop does not hold | state the bound in terms of the loop counter |
| [HLP-POST-1](HLP-POST-1.md) | a postcondition that says too little for its caller | say more in `PORK_POST` or `PORK_UNCHANGED` |
| [HLP-PRE-WRAP-1](HLP-PRE-WRAP-1.md) | a precondition `a + c <= b` that wraps around | `a <= b && b - a >= c` |
| [HLP-FAST-BREAK-1](HLP-FAST-BREAK-1.md) | a note: a loop that runs on once its step does nothing | `if (!step(...)) break;` |
| [HLP-WHOLE-SPAN-1](HLP-WHOLE-SPAN-1.md) | a note: a writable span passed whole keeps a loop from induction | loop over that span, or pass a part |
| [HLP-KEPT-SIZE-1](HLP-KEPT-SIZE-1.md) | a note: a step that may resize the loop's container keeps a loop from induction | `PORK_UNCHANGED(d.size())` in the step |
| [HLP-OPTIONAL-1](HLP-OPTIONAL-1.md) | `has_value()` on `*o`, `o->` or `o.value()` | check first, or `value_or`; never a sentinel |
| [HLP-UARRAY-1](HLP-UARRAY-1.md) | `buf[i]` on a `std::unique_ptr<T[]>` | the count next to the array; from a caller, `std::span` or `std::vector` |
| [HLP-MUTABLE-1](HLP-MUTABLE-1.md) | a `mutable` lambda, alone or in a `std::function` | the state in a local captured by reference, or a class with a non-const member function |
| [HLP-VLA-1](HLP-VLA-1.md) | `int buf[n]`: an array whose length is decided at run time | `std::vector`, or `std::array` with a bound and a precondition |
| [HLP-TIMEOUT-1](HLP-TIMEOUT-1.md) | the prover timed out | a smaller proof: one loop per function, contracts, induction form |
| [HLP-TIMEOUT-2](HLP-TIMEOUT-2.md) | the prover timed out on a loop or recursion that runs as often as the inputs say | a precondition that bounds the inputs to what the callers need |
| [HLP-TIMEOUT-3](HLP-TIMEOUT-3.md) | the prover timed out on a function that multiplies two values the inputs choose | a precondition that bounds one of them to what the callers pass |
| [HLP-TIMEOUT-4](HLP-TIMEOUT-4.md) | the timed-out proof contains floating-point division or multiplication with nonconstant operands | isolate the arithmetic in a helper with a contract |
| [HLP-TIMEOUT-5](HLP-TIMEOUT-5.md) | a timed-out proof models text or grows a sequence in a loop | check what the model copies before splitting the code |
| [HLP-RECURSIVE-1](HLP-RECURSIVE-1.md) | `recursive type Node (not translated yet)`: a type holding a container of itself | a table of nodes linked by index |
| [HLP-BINARY-1](HLP-BINARY-1.md) | `read`, `write`, `tellg` or a stream iterator on a file | `>>` and `<<` a byte at a time, after `std::noskipws` |
| [HLP-FILE-1](HLP-FILE-1.md) | a `FILE*` from `std::fopen` or `std::tmpfile` | `std::ifstream` and `std::ofstream` |
| [HLP-STRSTREAM-1](HLP-STRSTREAM-1.md) | `std::strstream`, `std::istrstream` or `std::ostrstream` | `std::ostringstream`, `std::istringstream` |
| [HLP-LOCALE-1](HLP-LOCALE-1.md) | `std::setlocale` | the locale set once in `main`, outside the Stone code |
| [HLP-MBSTATE-1](HLP-MBSTATE-1.md) | `std::mbstate_t` with `std::mbrtowc` and the other restartable conversions | UTF-8 decoded over a `std::string_view` |
| [HLP-STREAMBUF-1](HLP-STREAMBUF-1.md) | a class derived from `std::streambuf`, `std::stringbuf` or `std::filebuf` | a `std::ostream&` parameter, with a `std::ostringstream` from the caller |
| [HLP-VOID-1](HLP-VOID-1.md) | `void*`: `std::qsort`, `std::bsearch`, `std::malloc`/`std::realloc`/`std::free` | `std::ranges::sort`, `std::ranges::binary_search`, `std::vector` |
| [HLP-VOLATILE-1](HLP-VOLATILE-1.md) | a `volatile` object, often a benchmark sink or a flag between threads | the result returned; `std::atomic` for a flag |
| [HLP-FENV-1](HLP-FENV-1.md) | the floating-point environment: `std::feclearexcept`, `std::fetestexcept`, `std::fesetround` | a check of the operands or of the result (`std::isfinite`) |

For the order of work when writing new code, see the [quick start](../quick_start.md). For
Silver in depth, see [Writing code that Silver can prove](../provable_code.md).
