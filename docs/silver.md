# Silver: from C++ to C

[Loop catalogue, proof methods and measured costs](loops.md)

Pork translates each Stone function to C and lets a prover (CBMC by
default, or ESBMC) prove the C program. Clang has already resolved types,
overloads, template instances and implicit conversions, so the translation
works on the typed AST. Both provers get the same C model, with the same
contracts and bounds. The options are in the [reference](reference.md#silver),
and the rules in [spec/2_silver.txt](../spec/2_silver.txt). The
[Gold](../examples/gold/README.md) check (`--gold`) reuses
this translation, its input model and its cache for one more question per
function with an explicit `PORK_POST`, and [Diamond](diamond.md)
(`--diamond`) for a comparison of a function with its `PORK_EQUIVALENT`
reference.

## Why C

Clang resolves C++ types, overloads, template instantiations, and implicit
conversions. [`CTranslate.cpp`](../adapters/clang/CTranslate.cpp) uses that
typed AST to express supported operations as C. ESBMC can also analyze C++
directly through its own Clang frontend. Silver uses the generated C
with either prover so that CBMC and ESBMC check the same model, including
Pork's contracts and library bounds. Some constructs in the Stone subset
still lack a Silver translation.
In those cases Pork reports why the translation could not be made.

For example, a writable `T&` parameter becomes a C pointer, and a supported
`std::optional<T>` becomes a struct with a presence flag and a value field.
A proof harness supplies arbitrary inputs subject to the function's
preconditions and the model's bounds. At analyzed calls those preconditions
are checked. Source locations in the generated C let Pork report findings
against the original C++.

A Silver verdict relies on the translation preserving the behavior relevant
to the checks. Use `--keep-c` to inspect the prover's input.

Two checks run separately from Silver and compare the translation with
the original, function by function: [check_equivalence.py](../tests/check_equivalence.py)
with ESBMC over every input within the bounds, and
[check_native.py](../tests/check_native.py) with the C version built by gcc and
the original by g++ against libstdc++, on random inputs. Each ESBMC
counterexample is replayed natively before it counts as a difference.

More in the [equivalence notes](equivalence.md).

## The translation (`adapters/clang/CTranslate.cpp`)

The translation starts from clang's AST, not from the source text: types,
implicit conversions and which overload is called are already decided. This
works because Stone has restricted the language to something with a direct
counterpart in C. Missing support gives `not silver (not supported yet)`.
An explicit exclusion gives `not silver (outside Silver)` with the reason
and the rule that sets the limit.

| C++ | C |
|---|---|
| function, method, template instance | `f_<qualified name>_<hash of USR>`: unique per overload and instance, the same in every translation unit |
| value struct | `struct s_<name>_<hash> { fields }`, declared after the types it uses |
| `__int128`, `unsigned __int128` | the same 128-bit integer type, assuming `target supports __int128` |
| `bool`, enum | `_Bool`, the enum's underlying integer type |
| `std::optional<T>` (trusted type) | `struct { _Bool has; T v; }`, with the operations modelled directly (below) |
| integer conversion that may lose the value (only `--silver-strict`) | `pork_<from>_to_<to>_checked(x)`: assert that the value fits, then the C cast |
| string literal to a trusted `const char*` parameter | the C literal (octal escapes); the contract's parameter is called `const_char_ptr` |
| `const T&` parameter | a value (Stone guarantees that nothing else changes the object during the call) |
| `T&` parameter | `T *`, uses become `(*p)` |
| `std::span<const T>` parameter | `struct { unsigned long size; const T *data; }`; from a vector `{v.size, v.data}`, in the harness an array of its own with N elements and `size <= N`; `s[i]`, `front` and `back` check the index |
| `this` | `self`: a value in const methods, a pointer otherwise; `n` becomes `self.n` or `self->n` |
| local reference to a path | a pointer; to a temporary: an ordinary local |
| implicit conversions (`CK_IntegralCast` and others) | explicit C casts, so promotion and arithmetic are as in C++ |
| floating point to integer | a helper that checks that the value fits (undefined otherwise) |
| `{a.x + b.x, ...}` | `(struct T){...}`; default member initializers (`float x{0.0F}`) are already filled in by clang |
| `constexpr`, enum values | literals, computed by clang |
| call of an analysed function | its C name |
| call of a trusted function | a contract: `std::hypot(float, float)` becomes `std__hypot__float__float` (`contracts/std.c`) |
| `PORK_PRE(c)` | `__CPROVER_assert(c, "precondition of 'f'")`; in `f__entry`, `__CPROVER_assume(c)` instead |
| every statement | is preceded by `#line N "file.cpp"`, so findings point into the C++ source |

Every function is written twice: the ordinary one (the precondition is
checked at every call) and `__entry` (the precondition is assumed), which
only the harness calls:

```c
int __VERIFIER_nondet_pork_int(void);      // no body = arbitrary value
float __VERIFIER_nondet_pork_float(void);
void pork_harness(void) {
  int pork_a0 = __VERIFIER_nondet_pork_int();
  float pork_a1 = __VERIFIER_nondet_pork_float();
  __CPROVER_assume(!__CPROVER_isnanf(pork_a1) && !__CPROVER_isinff(pork_a1));
  f_example_1234abcd__entry(pork_a0, pork_a1);
}
```

Inputs come from functions without a body whose names start with
`__VERIFIER_nondet_`. CBMC and ESBMC give an arbitrary value of their own per
call, fixed between reads, without the "no body" warning, and the program is
well-defined C. Inputs are never declared uninitialized: reading an
uninitialized local is undefined in C (C11 6.3.2.1p2). The same applies to
the objects behind context references, the new values after a call, and the
result of a call that is replaced by its contract.

Example (`corpus/20_silver.cpp`, `#line` removed):

```cpp
struct Counter { int n;
  void inc_pre() { PORK_PRE(n < 1000); n = n + 1; }
  int get() const { return n; } };
int count_twice(int start) { PORK_PRE(start >= 0 && start < 100);
  Counter c{start}; c.inc_pre(); c.inc_pre(); return c.get(); }
```
```c
struct s_Counter_22d84325 { int n; };
void f_Counter__inc_pre_8cab4bda(struct s_Counter_22d84325 *self) {
  __CPROVER_assert((self->n < 1000), "precondition of 'Counter::inc_pre'");
  (self->n = (self->n + 1)); }
int f_Counter__get_6a9ff3f3(struct s_Counter_22d84325 self) { return self.n; }
int f_count_twice_9e792503__entry(int start) {
  __CPROVER_assume(((start >= 0) && (start < 100)));
  struct s_Counter_22d84325 c = (struct s_Counter_22d84325){start};
  f_Counter__inc_pre_8cab4bda(&c); f_Counter__inc_pre_8cab4bda(&c);
  return f_Counter__get_6a9ff3f3(c); }
```

The core (`core/Silver.cpp`) assembles the program for one function: each
type once, all prototypes, the definitions of everything called
transitively, and last the root's `__entry` with the harness.
`adapters/cbmc/` runs `cbmc` as a process and reads `--json-ui`.
`--keep-c <dir>` keeps the programs.

Not mapped back yet: the expression text in CBMC's messages is C
(`self->n + 1`).

## Wide integers

On targets with `__int128`, widening before a calculation preserves the
high bits. For example, `(static_cast<unsigned __int128>(a) * b) >> 64`
gives the high half of the product of two unsigned 64-bit inputs.
CBMC and ESBMC support these arithmetic operations. When Eva cannot parse
the extension, the selected prover handles the proof. Gold checks return
uniqueness and Diamond compares results over all 128 bits as a single
integer. Large multiplication equivalence checks can still time out.

## Signed zero

For `float` and `double`, `std::signbit` reads the sign bit and
`std::copysign(x, s)` replaces just that bit of `x` with the sign of `s`.
For example, `PORK_POST(double r, r == 0.0 && std::signbit(r) == sign)`
distinguishes the two zeros. To specify the entire representation of a
binary64 result, use `std::bit_cast<std::uint64_t>(r)`. Pork passes
`--fp2bv` to ESBMC when the generated C program contains a floating-point
type and `memcpy` (including `std::bit_cast`), or uses the `std::signbit`
or `std::copysign` contracts. This preserves the sign and payload of a
NaN during a bitwise copy. It makes no promise about the payload chosen
by floating-point arithmetic.

## Which std types are translated

Trusted std types are translated to models of their own instead of being
analysed. The models are part of what is trusted and are reported as
assumptions (`assuming std::optional::...`, `std::vector size <= 16`). The
sections below describe the main ones. The full list, with every operation,
is in [spec/2_silver.txt](../spec/2_silver.txt), for example SLV-35
(`std::string`), SLV-26 (`std::span`), SLV-58 (`std::map`, `std::set` and the
unordered containers) and SLV-138 (`std::ostream&` parameters). A trusted
type without a model gives `Silver does not handle type X (trusted type) yet`.

## `std::optional<T>`

Trusted type (`type std::optional` and `std::optional::*`):

| C++ | C |
|---|---|
| `std::optional<T> o;`, `std::nullopt`, `{}` | `{0}` (has = 0) |
| `std::optional<T> o = x;`, `return x;` | `{1, x}` |
| `o = x`, `o = std::nullopt`, `o.reset()` | assignment of `{1, x}` or `{0}` |
| `if (o)`, `o.has_value()` | `o.has` |
| `*o`, `o.value()` | `o.v` after `assert(o.has)` ("precondition of 'std::optional::operator*'") |
| `o.value_or(d)` | `o.has ? o.v : d` |

## `std::vector<T>`

Trusted type (`type std::vector`, `type std::allocator`, `std::vector::*`).
The model is bounded: `struct { unsigned long size; T data[N + G]; }` with
N = `--vector-bound` (default 16) and G = `--vector-growth` (default 8,
SLV-85). The harness assumes `size <= N` for inputs, and a proof is reported
as `assuming std::vector size <= N`. Assumptions are placed only on fields
the program can read (SLV-98): a getter that only reads `version` gets no
assumptions about the class's vectors, and a vector whose elements are not
read gets only `size <= N`. The function may grow a vector to N + G
elements; more is a finding. This is the same kind of bound as `--unwind`,
which should be at least N + G when loops run over a vector that has grown.

| C++ | C |
|---|---|
| `std::vector<T> v{}`, copy, `v = w` | `{0}`, struct copy, assignment |
| `v.size()`, `v.empty()` | `v.size`, `v.size == 0` |
| `v[i]`, `v.at(i)` | `v.data[i]` after `assert(i < v.size)` |
| `v.front()`, `v.back()` | `v.data[0]` or `v.data[v.size - 1]` after `assert(v.size > 0)` |
| `v.push_back(x)` | `assert(v.size < N + G)` ("may grow beyond N + G elements"), then `data[size++] = x` |
| `v.pop_back()`, `v.clear()` | `assert(v.size > 0)` and `size - 1`; `size = 0` |
| `v.assign(n, x)` | `assert(n <= N + G)`, then the helper `<type>__assign`: `data[0..n) = x`, `size = n`. Count and value only, not iterators or an initializer list |
| `v.resize(n)`, `v.resize(n, x)` | `assert(n <= N + G)`, then the helper `<type>__resize`: `data[size..n) = x`, `size = n` (shrinking changes only `size`). Without `x` the element is value-initialized: default member initializers, otherwise zero |
| `Player& p = v[i];` | `assert(i < v.size); struct Player *p = &v.data[i];` |

Local references to elements (also `*o` in an optional) become pointers.
Stone's loan rules guarantee that the vector does not change while the
reference lives, so the pointer stays valid.

A vector of integers that the function only uses in place is proved a second
time in a model without the bound, where the data is an object of its own
with exactly `size` elements (SLV-130). When that proof holds, the verdict
has no size bound.

`std::string` is translated as a `std::vector<char>` with the same bound.

## Owned arrays (SLV-44)

An owned array `T[N]` (STN-75) becomes `struct pork_arr_<T>_<N>ul { T v[N]; }`,
the same struct as the span data in the harness. It is then a value as in
C++: a struct with an array field is copied with it, and an array can be a
field, a parameter, and input from a nondet function (C cannot return a bare
array). No bound is needed: the size is in the type.

| C++ | C |
|---|---|
| `const int (&a)[4]` | `struct pork_arr_int_4ul a` (a value, like other `const T&`) |
| `int (&a)[3]` | `struct pork_arr_int_3ul *a` |
| `struct Board { int cells[9]; }` | the field `struct pork_arr_int_9ul cells` |
| `a[i]`, `m[r][c]` | `a.v[({ T pork_ix = i; assert(0 <= pork_ix < N); pork_ix; })]` |

The check is Pork's own, in a GNU statement expression at the use: through a
pointer parameter the prover does not know N, the finding gets the line of
the indexing, and ESBMC gives the same verdict (with its own text, "array
bounds violated", which comes first). CBMC's `--pointer-check` sees the same
read, hence "(+1 more)". Inputs are valid elements (finite floating point,
enums within their range). A `const` on an array sits on the element type,
so the target of a reference is tested with `isConstant(ctx)`, not
`isConstQualified()`.

Initializers: `{1, 2}` for `int[3]` becomes `(struct pork_arr_int_3ul){{1, 2}}`.
Missing elements come from the `array_filler`. When the filler is value
initialization, C's own zero fill is enough; otherwise (an element with
default member initializers) every element is written out. `D d[3];` with an
implicit default constructor gives the default value per element. A constant
table (`static const int t[4] = {...}`, also a static local) is its value
(`APValue` as an array or struct) at every use, and the declaration is not
written out. The corpus cases have `assert`s on the values, so the proof
also checks that the C model has the right contents. An `assert` directly
after `PORK_PRE` is a precondition, so they stand after a statement.

A range-for over an owned array becomes an index loop to N from the type,
without `--vector-bound`: `for (int x : a)` gives `x = a.v[x__i]`, and
`for (int& x : a)` a pointer to the element. This applies to variables,
parameters, fields (also `cells` in a method), constant tables and the rows
of a nested array (`for (const auto& row : m) for (int x : row)`).

The dependency oracle (`--flow-oracle`) splits an array into leaves `a[*]`
with "for all k < N", like a sequence, so that the names are the flow's.

Local references to elements (`int& r = a[i]`) become pointers, with the
check in the index. ESBMC then reports the address computation ("pointer
arithmetic out of bounds").

**`std::array<T, N>`** (N > 0) is the same struct as `T[N]`, so inputs,
copies, fields, assumptions, the dependency oracle and range-for are the
same. The initializer `std::array<int, 3>{1, 2}` is an outer list with an
inner `int[3]` list (the field `_M_elems`): the inner one is the struct. A
constant table (`static constexpr std::array`) is its only field. The
methods:

| C++ | C |
|---|---|
| `a[i]`, `a.at(i)` | `a.v[i]` with the check `i < N` ("precondition of 'std::array::operator[]': index < size()") |
| `a.front()`, `a.back()` | `a.v[0]`, `a.v[N - 1]` |
| `a.size()`, `a.max_size()`, `a.empty()` | `N`, `N`, `0` |
| `a.fill(x)` | a loop over `v[0..N)` |

The model is reported as the assumptions about `std::array` from the trust
list, as for `std::vector`.

Not yet: elements built by a constructor of your own, `std::array<T, 0>`,
iterators and `data()`, and free functions (`==`, `std::get`, `std::swap`:
"no contract for ...").

## `std::string_view` (SLV-45)

Trusted type (`type std::basic_string_view`, `std::basic_string_view::*`). A
view is `struct { unsigned long size; const char *data; }` pointing into its
source, like `std::span<const char>`. A view from the harness gets an array
of its own with N characters and the assumption
`std::string_view size <= N`.

| C++ | C |
|---|---|
| `std::string_view v = s;` (s a path) | `{s.size, s.data}` |
| `"abc"` as a view | `{3, pork_lit_<hash>_3}`, a static array; longer than N is a finding |
| `v.size()`, `v.length()`, `v.empty()`, `v == w` | `v.size`, `v.size == 0`, `<type>__eq(v, w)` |
| `v[i]`, `v.front()`, `v.back()` | `v.data[i]` after `assert(i < v.size)` or `assert(v.size > 0)` |
| `v.substr(pos, n)` | `assert(pos <= v.size)` (it throws otherwise), `{min(n, size - pos), data + pos}` |
| `v.remove_prefix(n)`, `v.remove_suffix(n)` | `assert(n <= v.size)`, then `data += n` or `size -= n` |
| `for (char c : v)` | as for a vector, `i < v.size && i < N` |
| `std::string(v)` | the characters are copied, `assert(v.size <= N)` |

The source must have the same storage in C as in C++. A
`const std::string&` parameter and `*this` in a const method are values
(copies) in C, so a view into them would point into the copy and dangle when
the function returned. They are declined ("std::string_view into a const
std::string& parameter"). The loans themselves are checked by Stone
(STN-62). A write to an element while a view lives (`o[0] = 'X'`) shows in
the view, in C as in C++.

Not yet: views into `const std::string&` parameters (this needs the
parameter to be a pointer in C), `find`, `starts_with`, `compare`, `data()`,
and comparisons between `std::string` and a view.

## Access through accessors, range-for, default constructor

| C++ | C |
|---|---|
| `v[i]` (a path) | `(*(__CPROVER_assert(i < v.size, ...), &v.data[i]))` (an lvalue: it can be written) |
| `*o`, `o.value()` (a path) | `(*(__CPROVER_assert(o.has, ...), &o.v))` |
| `o->f` | `(*(__CPROVER_assert(o.has, "...operator->..."), &o.v)).f` |
| `o = p` (optional = optional) | `o = p` |
| `for (T& x : v) body` | `for (x__i = 0; x__i < v.size; x__i++) { T *x = &v.data[x__i]; body }` |
| `for (T x : v) body` | the same, with `T x = v.data[x__i];` |
| `(void)f(x)` | `((void)f(x))` |
| `World w;` (implicit constructor) | `(struct World){default member initializers..., {0} for optional and vector}` |

Stone guarantees that `v` does not change in the loop (the loan), so
`v.size` is fixed.

## std::variant, get_if and lambdas

| C++ | C |
|---|---|
| `std::variant<A, B>` | `struct { unsigned long index; union { A a0; B a1; } u; }` |
| `v.index()`, `holds_alternative<B>(v)` | `v.index`, `(v.index == 1ul)` |
| `std::get<B>(v)` | `(*(__CPROVER_assert(v.index == 1ul, ...), &v.u.a1))` |
| `Command c = PassTo{...}` | `(struct ...){1ul, {.a1 = ...}}` |
| `const B* p = std::get_if<B>(&v)` | `const B *p = v.index == 1ul ? &v.u.a1 : 0;` (`--pointer-check`) |
| `auto f = [&x, y](int a) {...}` | `static R f__l0(X *x, Y y, int a) {...}`; the copy of `y` is taken when the lambda is created |
| `std::visit(f, v)` | `(v.index == 0ul ? f__l0(..., v.u.a0) : f__l1(..., v.u.a1))` |
| `std::visit(f, v, w)` | `(v.index == 0ul && w.index == 0ul ? f__l3(v.u.a0, w.u.a0) : ...)`, one call per combination |

In the harness, `index` is assumed to be less than the number of
alternatives, and only the active alternative is assumed valid.

## Tasks and threads (SLV-157 to SLV-159)

The C program has one thread. Stone has shown that a task or thread started
in the forms it allows (STN-190 to STN-211) shares nothing written with
the calling thread until it is waited for, so every interleaving ends in
the same state as calling the task's function where it starts. Silver
translates it as that call (`adapters/clang/TranslatorTasks.cpp`):

| C++ | C |
|---|---|
| `auto f = std::async(std::launch::async, sq, 3);` | `int f__value = f_sq(3); _Bool f__valid = 1;` |
| `f.get()` | `({ __CPROVER_assert(f__valid, "precondition of 'std::future::get': valid()"); f__valid = 0; f__value; })` |
| `auto f = std::async(std::launch::deferred, mark, std::ref(x));` | `_Bool f__ran = nondet; _Bool f__fetched = 0; if (f__ran) f_mark(&x); _Bool f__valid = 1;` |
| `f.wait()` on that task | `({ __CPROVER_assert(f__valid, ...); __CPROVER_assume(f__ran); f__fetched = 1; })` |
| the end of that future's block | `__CPROVER_assume(f__fetched \|\| !f__ran);` |
| `std::jthread t(fill, s.first(2));` | `(void)f_fill(<the part>); _Bool t__joinable = 1;` |
| `t.joinable()`, `t.join()` | `(t__joinable)`, `({ __CPROVER_assert(t__joinable, "std::jthread::join throws std::system_error: ..."); t__joinable = 0; })` |
| `t.request_stop()`; `token.stop_requested()`, `token.stop_possible()` | an unknown `_Bool`: the thread has run, and whether it saw a stop is unknown at every query (SLV-158) |

- A task that may not run (`std::launch::deferred`, or no policy) and may
  write gets the `__ran` flag: whether it ran is unknown until `get()` or
  `wait()`. A deferred task ran exactly when it was fetched before its
  future ends. A task that writes nothing is called at the start in every
  case; its findings are checked as if it ran.
- A `std::vector<std::future<R>>` is a vector of R, and a
  `std::vector<std::jthread>` a vector of whether each thread is joinable.
- The task's function is proved on its own, and a reachable `throw` in it
  is a finding there, as for any call (SLV-43).
- `std::for_each`, `std::for_each_n` and `std::transform` with an execution
  policy are translated as the call without it (SLV-157).
- Any other function that holds a future or a thread is `not silver`, with
  a reason that names what it holds (`a task of std::async (std::future,
  STN-192) is not translated yet (SLV-159)`).

## Calls between translation units

A function of your own that is only declared in the translation unit is
called by its ordinary C name (`f_<name>_<hash of USR>`), which is the same
in every unit. `core/Silver.cpp` takes the translation from the unit where
it is defined. When there is none (trusted through the trust file, or
missing), the name is `#define`d to the contract.

## Experimental OpenCL search

Configure with `-DPORK_OPENCL=ON` and OpenCL development headers and loader.
Keep `pork-gpu-hunt` alongside `pork`. With a GPU driver and its OpenCL ICD
installed, run `pork --silver --silver-gpu=hunt file.cpp -- -std=c++23`.
The default is off. To check a build on real hardware, run
`python3 -I tests/check_gpu_hunt.py build/pork` with CBMC on PATH.

The helper samples up to 2^20 inputs per generated C program. It accepts a
subset of straight-line programs up to 64 KiB with one or two integer
parameters of at most 32 bits. This experimental branch also accepts one
or two parameters of the same floating-point type (`float` or `double`).
It samples finite inputs including signed zeros and extreme values, and
checks basic arithmetic for zero divisors and non-finite results. The
helper returns raw bits for constrained CBMC replay. GPU rounding and
subnormal handling can differ from CBMC, so a miss provides no guarantee.
Double precision requires device support. Add `--fp64` to the hardware
test above to exercise both precisions.

A program outside that subset is tried on a second path. The
helper compiles the harness and the functions it calls to a small
instruction stream, and one fixed kernel interprets it for 64 to 16384
sampled inputs, more for a small model. A model may take 65536 cells
and 65536 instructions; a constant takes one cell however often it
occurs. This path covers `if`, `else`, conditional and short-circuit
expressions, `switch`, `for`, `while` and `do` loops with `break` and
`continue`, shifts, calls,
structs, constant arrays and the modelled `std::vector`, `std::string`
and `std::string_view`, for up to 12 inputs and programs up to 384 KiB
(512 KiB with the contract functions).
Each lane runs at most 131072 instructions. Integer inputs come from a pool
of fixed edge values, the constants of the program with their neighbours
and negations, and the numbers up to 20. The first lanes give every input
the same pool value. Later lanes choose per input between a constant, a
pool value, a boundary of the input's type, a number below 64, a power of
two or its neighbour, and random bits, so that inputs differ within a lane.
A `double` input takes whole numbers from the same choice. Sizes run from
zero to the model bound, and bytes from a small alphabet extended with the
program's constants below 128. A quarter of the lanes carry the bytes of a
string constant of the program, or a small integer constant as decimal
text, as it is, one byte longer or one byte shorter. A value the model
leaves open inside a function, such as a vector's capacity, is sampled per
call site as zero, a small value or the largest value, and is not part of
the replay. An assumption that
fails, an exhausted step budget or an unsupported instruction ends a lane
without a candidate, and so does the model's loop unrolling limit. A union
runs with its members side by side, which is right as long as only the
member last written is read. A struct with a union and a field `index`,
the model of `std::variant`, gets a sampled tag and values in the member
the tag picks. The bodies of the contract functions (`contracts/std.c` and
`--contracts` files, with their include lines removed) follow the program
to the helper, so `std::clamp` or `std::fabs` runs as its contract. A call through an
interface that the model leaves open gives a sampled result, and so does
a call of a function the program only declares (a trusted function without
a contract, such as `std::exp`) when there is no pointer in its arguments
or its result; one that gives nothing back then does nothing, as in CBMC.
With a pointer among them the program is outside the subset. `malloc` of a
constant number of scalars, as in the harness of a vector of
`std::string_view`, gives blocks with sampled contents that CBMC keeps
free in the replay. `malloc` of a size that the run decides, as the storage
of a vector or a span whose size is an input, takes its elements from a
region of at least 64 with sampled contents, and a lane that asks for more
stops. An array of bytes with such a size that is only copied from (the
model's way to leave what a loop wrote open) gives each element it is
copied over a sampled value. Other heap storage is outside it. An array
of more than 256 elements runs with its first 256: a lane that reaches a
later one through the array stops without a finding, and the replay sets
the later ones to zero. A bit-field holds a value of its
width: a store keeps the low bits, and its inputs come from that range. `float` runs as the `double` of the same
value with every result rounded to `float`, and a conversion to an integer
outside the target's range is a candidate. `memcpy` of one whole object
onto another of the same size is a copy of the value: the same type, or a
scalar read as another scalar, which is how `std::bit_cast` and the
contracts of `std::signbit`, `std::copysign` and `std::pow` read the bits
of a floating-point value. Any other `memcpy` of a constant size up to 256
bytes moves the bytes between the numbers of the two objects, as from an
array of bytes into a struct of integers, and `memset` of a constant byte
gives each number its bytes; a pointer, a union or a bit-field in such an
object is outside the subset. An
infinity (`std::numeric_limits<T>::infinity()`, `INFINITY`, `HUGE_VAL`) is
a value: an operation that carries it along is no candidate. An overflow
from finite operands is one, and so is a NaN from operands that are not
NaN. A string literal used as a value is an array of its bytes with a zero
after them, a temporary lives to the end of the run, and `long double` runs
as `double`. A call through an interface that gives nothing back does
nothing. A `goto` jumps forward to a label of its function, which is how
the model enters a `catch` handler. A variable with static storage that the
program may write (the model's stream, a static local) is one object for
the whole run and starts as its constant initializer, or as zero. A free value of the harness that is not the initializer of an
input, such as the choice of a null pointer for a pointer parameter, is
sampled like a value left open inside a function and is not part of the
replay. The replay replaces the initializer of each input with the sampled
numbers and leaves the rest of the harness unchanged.

On Linux, one helper handles all requests in a Pork invocation.
It creates the OpenCL context on the first supported request and keeps
the 32 most recently used kernels, keyed by their exact OpenCL source.
A kernel cache hit still runs the search with a cleared result buffer.
The summary counts these hits separately from Silver's proof cache. It
also counts the programs `without a check`: the search could run them, but
no input could make anything in them fail, as in a getter. `unsupported`
is left for programs outside the subset. With `PORK_GPU_WHY=1` in the
environment the helper writes the reason for each to standard error, after
the name of the program's function (`pork-gpu-hunt: f_area_1c2d3e4f:
unsupported: a call of 'qsort', which has no body`). Every reason says what
the program has that the search does not run (`local variable 'buffer' with
static storage`, `malloc of other than a constant number of scalars`), and
a form of C it does not know is named as the compiler names it, with its
line (`GotoStmt at parse.cpp:12`). An input of the harness that the replay
could not set (`pork_argv`, the arguments of `main`) puts the program
outside the search. On Linux `pork`
passes that on, with whatever the OpenCL driver writes there; without the
variable the helper's standard error is dropped.
Other platforms start a fresh helper per request.

Each request has a five-second timeout. If the helper stalls, exits or
returns malformed data, Silver disables it for the rest of the run and
continues with normal analysis. GPU startup and replay can still cost
more than ordinary search. The prover memory limit applies to CBMC,
leaving the GPU driver's address space unrestricted.

CBMC rechecks candidates by constraining inputs in the original harness.
Only confirmed errors can end the search. Unsupported programs, unavailable
devices, misses and inconclusive replays continue through the usual passes.
`--silver-hunt=0` independently disables the ordinary CPU search.
Use `--no-silver-cache` to measure a fresh run and check the OpenCL summary
for unsupported programs and confirmed findings.

## ESBMC as prover

[ESBMC](https://github.com/esbmc/esbmc) is used with `--silver-prover=esbmc`
(`adapters/esbmc/EsbmcProver`). The adapter gets the same C program and
contracts as CBMC. A small header maps `__CPROVER_assert`, `assume`, `isnan`
and `isinf` to ESBMC's counterparts, and a function without a body always
counts as an error (`no contract for ...`), as with CBMC. Without that
mapping ESBMC would only warn and assume an arbitrary value, and report
success although Pork's checks never ran. The default solver is Bitwuzla.
When a proof needs arbitrary new elements for a writable integer span
larger than the model capacity, ESBMC uses `__ESBMC_havoc_object` on
the backing object only if the span covers it in full. This avoids
unwinding a byte-copy loop and keeps aliases pointing to the same storage.
For partial views ESBMC writes individual elements to preserve adjacent
fields and elements. These writes are subject to the loop unwinding limit.

ESBMC's descriptions are translated to Pork's wording, and the corpus runs
with both provers (`corpus` and `corpus_esbmc`). ESBMC has no check of its
own for floating-point division by zero; the same error is found as NaN or
overflow, so the corpus has `// expect[esbmc]: ...` for that case. ESBMC's
C++ frontend is also used in the equivalence prototype
([equivalence.md](equivalence.md)).

## Running Silver

Silver can take several minutes on a larger project, especially with an
empty cache or when the prover has to unwind many loop iterations.
By default Silver runs at `--silver-effort=quick`: 10 seconds and 4 GB per
proof attempt (and Frama-C/Eva and random reachability runs when they are
found). A proof that hits a limit is inconclusive, never Silver, and the
report ends with the functions that had no answer and the command that
proves one of them alone with more time or memory, for example
`--silver-function=solve --silver-effort=thorough` (120 s) or a higher
`--silver-timeout` or `--silver-memory`. Completed proofs and findings can be reused. A depleted
function budget is never saved as a per-attempt timeout.

Before Eva and the proof, Silver runs a short search pass with cbmc: 4
iterations of every loop (also loops with a known count), 3 seconds per
program. An error it finds is a real execution and becomes the verdict at
once, so an error early in a long loop does not cost a timeout. Finding
nothing says nothing: the proof still runs, and only it (or Eva) gives
Silver. `--silver-hunt=N` sets the iterations (0 turns the pass off) and
`--silver-hunt-timeout` its time. With `--silver-prover=esbmc` there is no
search pass.

A verdict names the first finding of a proof and counts the others,
`(+2 more)`. `--silver-findings=all` writes each one on a line of its own
under the verdict (`  finding: cache.cpp:30: division by zero in …`).

A vector or string built with a constant size larger than the model
(`std::vector<int> v(256)` with the default 16 + 8 elements) is declined
without running the prover, with the `--vector-bound` that would fit it.
[Options for time, memory and the cache](reference.md#time-memory-and-effort)

## Eva, random runs and effort (SLV-87, SLV-88, SLV-89)

- **Frama-C/Eva** (abstract interpretation) tries programs without loops
  first. Eva can only say yes: its alarms never become findings, and what it
  does not prove goes to CBMC or ESBMC. `--silver-eva` sets it explicitly,
  with `--silver-eva-order=first|after|race` (default first),
  `--silver-eva-timeout` and `--silver-eva-precision`. It needs `frama-c` on
  `PATH`. Frama-C removes an expression without side effects before Eva sees
  it, so a discarded value (`(void)(w * h);`, a print, the left operand of
  `a, b`) is translated as the initializer of a local (SLV-108): otherwise
  Eva would give silver despite an overflow or a division by zero in it.
- **Random reachability runs:** the reachability programs (SLV-52) are
  compiled with `cc` and run with random inputs (fixed seed). When the runs
  reach every marker, that is the answer; otherwise the program goes to the
  prover. Runs can never show that something is not reached.
  `--silver-fuzz-reach` sets it explicitly.
- **`--silver-effort=quick|normal|thorough`:** a time limit of 10, 30 or
  120 s, with Eva first and random runs when the tools are found. Without
  the option the level is quick (SLV-89). An option given explicitly wins.
  It never changes `--unwind` or the vector bounds, and the cache is shared
  between the levels. The report ends with the functions that got no answer
  within the limits.
- **`--silver-function=<name>`** (SLV-100): the prover runs only for that
  function (all overloads and template instances) and what its proof relies
  on. The others get their saved answer or "not proved in this run".
