# Quick start: writing new code for Stone, Bronze and Silver

This page is for a person or an AI assistant who is about to write new C++
code that Pork shall check. It gives the order of work that has been the
fastest way to reach all three levels.

Two other ways work less well:

- **Writing the program first and adding Pork afterwards** gives Stone at a
  modest cost: mostly moving references out of fields and splitting
  statements. Silver afterwards is slow, and the result is often slow too.
  Code bent to fit the prover after the fact tends to take forms the prover
  likes but the processor does not, for example a loop that does fixed work
  where it should stop early.
- **Reading every rule first** costs a lot of reading. Most of it is about
  forms a new program never uses.

What works: write with Pork from the first function, follow the short lists
below, and look up a rule only when a verdict names it. The details are in
[Writing code that Silver can prove](provable_code.md). Read that page once
before the first loop that matters for speed.

The [appendix](#appendix-forms-that-work) shows forms that work for the
things every program does: the command line, parameters, loops, large
arrays in Silver, references and copies, ownership, recursion, copying data
and integer arithmetic.

## 1. Set up the check before writing code

Pork reads a compilation database. For a CMake project:

```sh
cmake -S . -B build -G Ninja -DCMAKE_EXPORT_COMPILE_COMMANDS=ON
pork -p build src/*.cpp              # Stone and Bronze
pork -p build --silver src/*.cpp     # also Silver
```

Put the command in a small script and run it after every function, not after
every file. Silver runs CBMC and ESBMC, and these can use a lot of memory.
Run them with a memory cap, for example
`systemd-run --user --scope -p MemoryMax=12G`, and with
`--silver-memory=<MiB>` per proof. To check one function alone, use
`--silver-function=<name>`.

Each function gets one line in the output:

```
src/coder.cpp:41:6: put_symbol: silver: assuming std::span
src/coder.cpp:58:6: encode: stone: not silver: precondition of 'put_symbol'
```

The level that was reached comes first. The level that was not reached comes
after `not`, followed by the reason. `assuming` lists what the verdict takes
on trust, mostly std types from the built-in trust list. A reason that
names a rule (`STN-62`, `SLV-125`) points to `spec/1_stone.txt`,
`spec/2_silver.txt` or `spec/3_bronze.txt`. Look the rule up there.

## 2. Decide the shape before the first function

- **A core and an edge.** Put the computation in functions that get
  everything as parameters and return or write their results: no I/O, no
  globals, and no allocation that depends on the size of the input. That
  core is what becomes Silver. File reading, the command line and buffer
  allocation go in a thin edge layer that only needs to be Stone, or not
  even that.
- **Plain value types.** Structs of integers, floats, enums, `std::array`
  and std containers. No virtual functions in the core, no raw owning
  pointers, no unions.
- **Fixed sizes where the problem has them.** A table of 256 entries is a
  `std::array<T, 256>`, not a vector. A fixed size keeps proofs small.
- **A value that may be missing is `std::optional<T>`, not a sentinel.** A
  `-1` or `0` for "not found" looks like a real value: Silver then reports
  the error where the value is used, such as an index out of range, far from
  where it came from. With `std::optional` the signature says where a value
  may be missing, and Silver reports every `*o`, `o->` and `o.value()`
  without a check as `has_value()` at that line
  ([HLP-OPTIONAL-1](help/HLP-OPTIONAL-1.md)).
- **Large inputs as `std::span<const std::uint8_t>`.** A span that the hot
  loop takes in parts is proved for every size. A vector is proved only up
  to `--vector-bound` (provable_code.md, "What does not help yet").

## 3. Stone from the first line

Stone is an allowlist, so anything the rules do not allow is rejected. In
practice, new code stays Stone if it follows these rules:

- **No mutable globals.** Constants (`constexpr`, `const` with a constant
  initializer) are fine. State goes in as parameters.
- **A reference field is a loan.** A class that stores a `T&` to a value type
  (`Recorder(std::vector<int>& out) : out_(out) {}`) can be a local: it holds
  the loan of what it refers to, and the loan model follows it. A reference to
  a port or a stream as a field cannot: pass that to each call instead.
- **Side effects as statements.** `x = f(y);`, `v.push_back(a);` and
  `buf[n++] = x;` with a local counter are fine. An expression that changes a
  variable and also reads it again (`v[i] = i++`, `i++ + i`), or a call that
  changes its argument inside a larger expression (`bump(m) + i++`), is
  rejected. When in doubt, split it into two statements.
- **Never pass the same object twice when one of the two is written.**
  `copy_into(buf, buf)` and `update(s, s.items[0])` are rejected, because the
  callee might see one object through two names.
- **Initialize variables when you declare them** unless a local scalar
  gets its value from a branch. You can write `int digit;` if every path
  that reaches a read first assigns it with `=`. A branch that returns
  early needs no assignment. Keep the variable local and avoid taking
  its address, binding a reference or capturing it in a lambda.
  If every path overwrites an initial value such as `0`, Pork warns
  that the initialization has no effect (BRZ-7).
- **Ownership with `std::unique_ptr` and `std::make_unique`, and std
  containers.** No `new` or `delete`.
- **Use the std library freely.** The common containers, algorithms,
  `<cmath>`, streams and `<chrono>` are in the built-in trust list and show
  up under `assuming`.

Mark the functions that must stay Stone with `PORK_STONE` (from
`<pork/annotations.hpp>`). Pork then exits with status 1 if one of them falls
below Stone, so the requirement can be enforced in CI.

## 4. Bronze where data flow matters

Bronze checks a declared data flow. It costs one line when the function is
written:

```cpp
int price(const Order& o, int discount, int log_level) {
  PORK_DEPENDS_RESULT(o, discount);   // log_level must not affect the result
  ...
}
```

`PORK_DEPENDS(out, a, b)` says the same about an output parameter. Add it
where a mix-up would be a real bug: secrets, units, a parameter that is only
for logging. A function with no declared flow requirements keeps its
Stone verdict unless it reaches Silver or higher. A broken flow
requirement prevents Silver.

The summary counts each function at its reported level and at every
level below it. For example, if all 33 functions are Stone, none has a
flow requirement and 10 reach Silver, the summary shows `33 stone,
10 bronze, 10 silver`. The Bronze count also includes functions that
meet their declared flow requirements and stop at Bronze. Pork omits
the Bronze count when it is zero.

## 5. Silver while writing, leaves first

Write the contract together with the function, starting from the functions
that call nothing:

```cpp
std::uint32_t word_at(std::span<const std::uint8_t> in, std::size_t k) {
  PORK_PRE(k <= in.size() && in.size() - k >= 4);
  PORK_POST(std::uint32_t, true);
  ...
}
```

1. **Every function that is called gets `PORK_PRE` and `PORK_POST`.** A
   caller only knows what the contract says, never the body. That includes
   what stays the same: `PORK_UNCHANGED(v.size())`, or `PORK_OLD(e)` in
   `PORK_POST` for how a value changed.
2. **Preconditions that cannot wrap.** Write `k <= n && n - k >= 4`, not
   `k + 4 <= n`.
3. **Hot loops in induction form.** Each round is one call of a step
   function, and the loop stops with `break` when the step returns false:

   ```cpp
   for (std::size_t k = 0; k + 4 <= in.size(); k += 4)
     if (!step(k, in.subspan(k).first<4>(), state)) break;
   ```

   The step's precondition is the loop invariant. Its postcondition says how
   far the state has moved in terms of `k`, so that it gives the
   precondition for the next round. See provable_code.md, section 12, and
   for a large `std::array` the appendix,
   [Large arrays in Silver](#large-arrays-in-silver).
4. **One loop per function.** A loop body that computes something goes into
   its own function with a contract.
5. **Cheap contracts.** Compare with constants. Use shifts rather than
   products of two variables. No guards against unsigned wraparound: it is
   defined, and Silver does not report it.
6. **Run `--silver` after each function.** A finding usually names a line
   and a check (`index < size()`, `arithmetic overflow`, `precondition of
   'f'`). A timeout means the function is too large for the prover, not that
   it is wrong. Split it before raising any limit.
7. **`--gold` where callers rely on the result**. Silver
   proves that the function keeps its `PORK_POST`, also one that says
   nothing, such as `PORK_POST(std::uint32_t, true)` above, which only
   marks the function for modular proof. `--gold` also proves that the
   postcondition rules out some result; `silver: not gold: POST excludes no
   output in the model` means it rules out none. Write the postcondition
   callers need, and let a reviewer read it: Gold does not say it is the
   right one. See [Gold](../examples/gold/README.md).
8. **`--diamond` when a function replaces another**. Keep the
   simple version as the reference, put `PORK_EQUIVALENT(reference)` before
   the fast one, and run `--diamond`. An input where the two differ is an
   error, also under plain `--silver`. A reviewer still reads the
   reference: Diamond says the two agree, not that it is right. See
   [Diamond](diamond.md).

## 6. When a verdict says no

For the common verdicts, the [help entries](help/README.md) show what to
write instead, with code before and after.

- **Fix the code or the contract, never the check.** Do not add trust
  entries to silence a finding. Do not add a `PORK_PRE` that the caller
  cannot meet. Do not remove `PORK_STONE` or `PORK_DEPENDS`. Do not raise
  `--unwind`, `--vector-bound` or the timeouts without asking. Each of these
  turns a finding into an unstated assumption.
- **A verdict names the first finding of a proof.** `(+2 more)` counts
  the others; `--silver-findings=all` lists each on a line of its own under
  the verdict. Fix them together: a precondition that rules out one often
  rules out the next.
- **A finding in a caller may come from a weak contract in the callee.**
  `precondition of 'f'` after a call of `g` usually means that `g`'s
  postcondition says too little. Strengthen it there.
- **`relies on the unproven postcondition of 'f'`** means: fix `f` first.
- **Lengths and offsets from the input are checked at both ends.** A
  length that is only checked from above lets a negative value through
  ([provable_code.md, section 16](provable_code.md#16-lengths-from-data-you-do-not-trust)).
- **A real error is a real error.** Unproved preconditions with wraparound,
  overflow on `a + b` and an index one past the end have all been found this
  way in code that passed its tests.

## 7. Speed

Silver does not have to cost speed. A Huffman coder written in this order
ran as fast as an unproved version of the same algorithm, and faster with
clang. The cost appears when the code is bent to fit the prover after the
fact. Keep the plain version of each hot loop. Measure the provable one
against it, and treat any remaining difference as a decision, not an
accident (provable_code.md, section 14).

## 8. What the levels promise

- **Stone:** the function stays within the analysable subset: no hidden
  state, no aliasing that cannot be seen, no reads of uninitialized values,
  no lifetime errors. Stone does not check values: an index out of range,
  overflow, division by zero, `*o` on an empty `std::optional` and the
  preconditions of std calls are left to Silver. A run without `--silver`
  says so on its last line on stderr (STN-198). A function that is
  `stone: not silver (no answer)`, `(model limit)` or `(not supported)` has
  had none of those checks, and a line under its verdict names them
  (`unchecked: index (line 5), overflow (line 7)`, SLV-150).
- **Bronze:** the declared data flow holds.
- **Silver:** no run-time errors (overflow, out-of-bounds access, division
  by zero, broken contracts) for inputs that meet the preconditions, under
  the assumptions in the verdict.
- **Gold** (`--gold`): Silver, and a `PORK_POST` that is
  proved to rule out some result for an allowed input.
- **Diamond** (`--diamond`): Gold, and the function returns
  what a named reference returns for every input the reference allows.
- **Shield** (`--shield`): for one built executable, every
  linked function was analysed, and the executable gets the lowest level
  among them. See [Shield](shield.md).

None of them says that the function computes the right thing. Tests are
still needed.

### A check an assistant can make pass by weakening it

An assistant can make a check pass by weakening it, for
example by adding entries to the trust file, adding `PORK_PRE`
preconditions, or removing `PORK_STONE` and `PORK_DEPENDS`. Pork reports
assumptions in every verdict, but the trust file and the annotations should
be reviewed by a person and protected in CI. With `--gold`, a
postcondition weakened until it promises nothing shows as `silver: not
gold`. When an assistant rewrites a function for speed, keep the old one as
the reference with `PORK_EQUIVALENT` and run `--diamond`: any input where
the two differ is an error. The assumptions can come from
the built-in std trust list (`summaries/std.trust`, shown by
`pork --print-std-trust`), which applies without a flag; `--trust` files add
to it and `--no-std-trust` turns it off.

## Appendix: forms that work

`corpus/649_quick_start_forms.cpp` records verdicts for the examples below.
For file handling, see also `corpus/399_filesystem_ops.cpp` and
`corpus/602_help_entries.cpp`.

### main and the command line

Copy the arguments into strings in the first declaration of `main`, and use
only the copy after that:

```cpp
int main(int argc, char** argv) {
  std::vector<std::string> args(argv, argv + argc);
  if (args.size() < 2) {
    std::cerr << "usage: tool FILE\n";
    return 2;
  }
  std::ifstream in(args[1]);
  ...
}
```

If `main` uses a function-try-block, put the same declaration at the top
of its `try` block. The `catch` handlers must not use `argc` or `argv`
(STN-187).

As an alternative to copying the whole command line, Stone allows reads
of individual arguments when it can prove that the index is nonnegative
and below `argc`. Copy the argument into a `std::string` or a file stream,
or print it with `<<`. For example, `if (argc > 1) name = std::string(argv[1]);`
guards a single read and `for (int i = 1; i < argc; ++i) std::cout << argv[i] << '\n';`
guards each read in a loop. Stone rejects unchecked indices, `argv + 1`
and calls such as `std::atoi(argv[1])` (STN-187). Both forms of argument
handling carry the assumption `input argv`.

Keep `main` thin. Parse the arguments, open the files and call the core
with values, spans and streams (`std::istream&`, `std::ostream&`).

For Silver, use the vector copy (SLV-151). The copy `args` is its input, as a
`std::vector<std::string>` parameter is for any other function: any number
of arguments and any text in them, up to the bound (`--vector-bound`), with
the assumptions `input argv`, `std::vector size <= N` and `std::string size
<= N`. So `args[1]` without a check of `args.size()` is a finding, since the
program may be started with no arguments:

```text
main: stone: not silver (error): precondition of 'std::vector::operator[]': index < size()
```

Check the size first, or use `args.at(1)` and handle `std::out_of_range`.

### Reading and writing files

| Task | Example | Stone |
|---|---|---|
| Read text | `while (std::getline(in, line))` or `while (in >> x)` | Yes (STN-171). Initialise `x` before the loop. |
| Write text or a byte | `out << line` or `out.put(c)` | Yes (STN-170). Check `out.fail()` after closing the file. |
| Query a path | `std::filesystem::exists(p)` or `std::filesystem::file_size(p, ec)` | Yes (STN-174). Pork assumes `filesystem: no race`. Check `ec` before using the size. |
| Save the stream position | `auto pos = in.tellg()` | No. In libstdc++, `pos_type` contains a union. |
| Read a buffer | `in.read(reinterpret_cast<char*>(bytes.data()), n)` | No. Stone rejects the cast and cannot tie the byte count to the buffer. |
| Read binary data | `in >> std::noskipws;` followed by `char c = 0;` and `while (in >> c)` | Yes (STN-171). This keeps whitespace and zero bytes. |

Open a binary file with `std::ifstream in(name, std::ios::binary);` and
check `in.is_open()`. Limit the number of bytes you store. When extraction
stops, check for a read error with `in.bad() || !in.eof()`.
[HLP-BINARY-1](help/HLP-BINARY-1.md) shows how to read a file into
a `std::vector<unsigned char>` and write the bytes back.

To parse an integer from a line, use `std::from_chars`. It reports errors
without throwing.

```cpp
std::expected<int, std::string> parse_int(std::string_view s) {
  int v = 0;
  auto [ptr, ec] = std::from_chars(s.data(), s.data() + s.size(), v);
  if (ec != std::errc{} || ptr != s.data() + s.size())
    return std::unexpected(std::string("not a number"));
  return v;
}
```

### Parameters and results

| Passing | Write | Example |
|---|---|---|
| a small value (number, enum, small struct) | by value | `int square(int x)` |
| something to read | `const T&` | `std::size_t count_long(const std::vector<std::string>& words)` |
| something to change | `T&` | `void append_twice(std::vector<int>& out, int x)` |
| a sequence to read | `std::span<const T>` | `int sum(std::span<const int> xs)` |
| text to read | `std::string_view` | `std::size_t vowels(std::string_view s)` |
| more than one result | a struct, returned by value | `Stats stats(std::span<const int> xs)` |
| a result that may be missing | `std::optional<T>` | `std::optional<std::size_t> find_index(...)` |
| a result or an error | `std::expected<T, E>` | `parse_int` above |
| a value to keep | by value, then `std::move` | `void add(std::vector<Item>& items, std::string name)` |

Return containers and strings by value; the copy is elided. A function may
return a reference or a `const T*` into a parameter
(`const std::string& first(const std::vector<std::string>& v)`), and the
caller's loan model follows it. Returning a view of a local or of a
temporary is rejected:

```cpp
std::string_view name() { std::string s = "x"; return s; }   // rejected
std::string name() { std::string s = "x"; return s; }        // fine
```

### References, copies and indices into containers

A reference, pointer, iterator or view into a container dies when the
container may reallocate or erase. Stone rejects using it after that:

```cpp
const int& first = v[0];
v.push_back(1);
return first;                // rejected: v changed while 'first' borrows v[*]
```

Three ways that work:

```cpp
int first = v[0];            // a copy, for small values
v.push_back(1);
return first;

std::size_t i = 0;           // an index, which stays valid
v.push_back(1);
return v[i];

std::string s = v[0];        // a copy of a larger element, before the change
v.push_back(s);
```

The same holds for a `const T*` found in a container
(`const Item* p = find(items, 3);` and then `items.push_back(...)`), and for
a `std::string_view` of a string that changes.

Passing an element by value next to its container is fine
(`append_twice(v, v[0])` with `int x`). Passing it by reference to a
function that writes the container is rejected, because the callee might
see one object through two names.

### The first and last element of a view that may be empty

A `std::string_view` or `std::initializer_list` parameter may be empty.
Then `begin()` is `end()`, and `data()` may be null. Stone rejects
`*s.begin()`, `*(s.end() - 1)` and `*s.data()` unless a test shows there is
an element. For `std::span` and `std::vector` it rejects `*s.data()` the
same way. `*s.begin()` on those is Stone. Silver checks it is not `end()`
for a vector, but does not translate the iterators of a span yet (`not
silver`); write `s[0]` there ([Coverage](coverage.md#memory-and-lifetime)).

```cpp
char first(std::string_view s) { return *s.begin(); }
// rejected: loans: dereferences a pointer, which may be null
```

Write the test first:

```cpp
char first(std::string_view s) {
  if (s.empty()) return 0;
  return *s.begin();
}
```

Stone accepts each of these tests before the element is read:

| Test | Example |
|---|---|
| `empty()` | `if (s.empty()) return 0; return *s.begin();` |
| `size()` against a constant | `if (s.size() == 0) return 0; return *(s.end() - 1);`, also `if (s.size() < 2) return 0;` |
| `std::empty` | `if (std::empty(s)) return 0; return *s.begin();` |
| `begin() != end()` | `if (s.begin() != s.end()) return *s.begin();` |
| a constant local built from a list with elements | `const std::initializer_list<int> l = {1, 2}; return *l.begin();` |
| `push_back` right before `data()` | `v.push_back(1); return *v.data();` |

The same tests hold for `const char* p = s.data();` and a later `*p`.

### Loops

All of these are Stone:

```cpp
for (const std::string& w : words) ...                // read each element
for (int& x : v) x *= 2;                               // change elements in place
for (std::size_t i = 0; i < v.size(); ++i) ...         // with an index
for (std::size_t i = v.size(); i-- > 0;) ...           // backwards, without i >= 0
for (auto it = v.begin(); it != v.end();)              // erase while walking
  if (*it < 0) it = v.erase(it); else ++it;
std::erase_if(v, [](int x) { return x < 0; });         // simpler, the same
```

- **Growing a vector while walking it** is rejected in a range-for (the
  iterator dies). Walk the old part by index instead:
  `std::size_t n = v.size(); for (std::size_t i = 0; i < n; ++i) if (v[i] < 0) v.push_back(-v[i]);`.
- **A map or set** is read with `for (const auto& [key, value] : m)`, and
  a map's values are changed with `for (auto& [key, value] : m) value += 1;`
  (the key is const in the element) or through an iterator:
  `for (auto it = m.begin(); it != m.end(); ++it) it->second += 1;`.
  Look keys up with `auto it = m.find(k); if (it != m.end()) ...`.
  `m[k]` inserts the key when it is missing.
- **std algorithms with lambdas** are fine: `std::sort` with a comparator,
  `std::find`, `std::erase_if`. A comparator is assumed to be a strict weak
  order, and the verdict says so; `a.price <= b.price` is rejected.
- **For Silver** a loop over a span or vector is proved up to
  `--vector-bound` elements; a loop that must be proved for every size takes
  the induction form in section 5. For a large `std::array`, see the next
  section.

### Loop budgets in Silver

With the default `--unwind=64`, a `for` or `while` loop has room for 63
body executions and a final condition check. A limit message reports the
proof budget. It does not tell you how many times the source loop runs.

For `for (int i = 0; i < n; ++i)`, a leading `PORK_PRE(n <= 64)` lets
Silver try 65 steps automatically. The bound can also come from a field
or a constant capacity in a precondition. Silver still checks the bound
at the loop. The maximum derived count is set by `--max-array-unwind`.

### Large arrays in Silver

A `std::array` of 64 KiB (an image, a sample buffer, a table) is proved only
when each loop over it is in induction form: the body is one call of a step
function that gets the array and `k`. Any other loop is unrolled and stops at
`--unwind`: `stone: not silver (model limit): loop proof reached the unrolling limit of 64
steps`. All the forms below are Silver for 65536 bytes; the verdicts
are kept in `corpus/666_silver_large_arrays.cpp`.

```cpp
using Image = std::array<std::uint8_t, 65536>;

void invert_at(Image& img, std::size_t k) {
  PORK_PRE(k < img.size());
  PORK_POST(void, true);
  img[k] = static_cast<std::uint8_t>(255 - img[k]);
}

void invert(Image& img) {
  for (std::size_t k = 0; k < img.size(); ++k) invert_at(img, k);
}
```

The counter `k` is a `std::size_t`, and the condition `k < E` or
`k + C <= E`, with `k += M` (or `++k`). E is `img.size()`, a constant, an
integer variable that the loop does not write (a parameter `n`), `x.size()`
of such a variable, or `+ - * /` of these. The step's precondition says
what `k` may be; the loop's condition and the caller's precondition give it:

| loop you want | how |
|---|---|
| reading with a running total | the state as `Sum&`, its bound in terms of `k`: `PORK_PRE(s.total <= (k << 8))`, `PORK_POST(bool, s.total <= ((k + 1) << 8))` |
| the first `n` elements | `for (k = 0; k < n; ++k)`, with `PORK_PRE(n <= img.size())` in the looping function |
| rows | `for (row = 0; row < kHeight; ++row) clear_row(img, row)`, the step loops over the row's `kWidth` columns |
| half the array (reverse) | `for (k = 0; k < img.size() / 2; ++k)`, the step's `PORK_PRE(k < img.size() / 2)` |
| neighbours `k` and `k + 1` (a stencil) | `for (k = 0; k + 2 <= n; ++k)`, the step's `PORK_PRE(k < img.size() - 1)` (not `k + 1 < img.size()`, which wraps for the largest `k`) |
| a C array `std::uint8_t (&a)[kN]` | `for (k = 0; k < kN; ++k)`: the constant, not `std::size(a)` |
| backwards | `for (std::size_t k = img.size(); k-- > 0;) invert_at(img, k);` (or `while (k-- > 0)`), the step's `PORK_PRE(k < img.size())` |
| source and destination | both arrays to the step: `blur_at(src, dst, k)` |

An `int` counter, a bound that the step writes (passed to a `T&`
parameter) or `std::size(a)` makes the loop an ordinary one again, unrolled
up to `--unwind`. The verdicts are kept in
`corpus/668_silver_induction_bounds.cpp`.

Three more things:

- **A member array:** the loop may name a member (`pixels_`), and the step
  may be a method called on `*this` (`invert_at(k)`).
- **Another file:** the step may be defined in another file than the loop;
  pork reads its contract there. That file is then analysed twice.
- **Size:** a step that gets the whole array has the whole array in its
  proof, also when it reads one element, so its proof grows with the array:
  the loop and its steps take about 4 seconds at 64 KiB and 9 at 256 KiB.
  At 1 MiB a step that only reads is still fine; one that writes the array
  needs about 6.5 GB (`--silver-memory=8192`; the default is 4096). Up to
  some hundreds of KiB this form is the simplest; above that, split the
  work in the code, as below.

**Larger arrays: a span, and the step gets parts.** Silver proves one
function at a time, with every parameter in full, so the array cannot be
split by how Silver is run; it is split by what each function gets. The
loop takes a `std::span`, whose size the prover keeps symbolic, and gives
the step a part of fixed size. The owner of the array passes the array
itself at the call (not through a local span):

```cpp
using Recording = std::array<std::uint8_t, 1 << 20>;  // 1 MiB

bool invert_block(std::size_t k, std::span<std::uint8_t, 16> part) {
  PORK_PRE(k <= kMax);
  PORK_POST(bool, true);
  for (std::uint8_t& b : part) b = static_cast<std::uint8_t>(255 - b);
  return true;
}

void invert_all(std::span<std::uint8_t> bytes) {
  PORK_PRE(bytes.size() <= kMax);
  PORK_POST(void, true);
  for (std::size_t k = 0; k + 16 <= bytes.size(); k += 16)
    if (!invert_block(k, bytes.subspan(k).first<16>())) break;
}

void invert(Recording& rec) { invert_all(rec); }
```

Each proof sees only what its function gets: `invert_block` 16 bytes,
`invert_all` a span of any size, and `invert` only the precondition of the
call. All three are Silver for 1 MiB in a few seconds, also when the array
is a member (`void invert() { invert_all(bytes_); }`), and the cost is the
same for any size. Reading works the same way with `std::span<const
std::uint8_t>` and parts of `std::span<const std::uint8_t, 16>` with a
state, as in provable_code.md, section 12. A `std::vector` of integers that is a
parameter is passed the same way, also when the span is written
(`void clear(std::vector<std::uint8_t>& b) { clear_all(b); }`), and so is
a `std::vector` member (`void invert() { invert_all(bytes_); }`) when the
class holds vectors only as members of their own and the method does not
grow or copy them. A `std::deque` of integers read or written in place
with `d[k]` in the same loops is proved for every size too (a deque is not
contiguous, so it cannot be made a span). A range-for over such a vector or
deque, or over the member, counts too when its body is one call of a step
(`for (std::uint8_t b : bytes_) h = mix(h, b);`) or a search that returns.

**Run time.** Measured on 1 MiB (invert and a sum, GCC 16 and Clang 23,
`-O2`): with the step in the loop's file, or with LTO, parts of 16 run as
fast as a plain loop over the array, about 0.02 ns per byte for invert. A
step in another file without LTO is a call per round: parts of 16 are 3 to
5 times slower for invert (about 0.1 ms for 1 MiB) and about the same for a
sum, and a step per element is a call per byte, 50 times slower.
`-D_GLIBCXX_ASSERTIONS` checks each part: 2 to 4 times slower for invert.
Parts of 4 are slower everywhere. Parts above 24 elements need a larger
`--vector-bound` (a fixed-extent span is at most `--vector-bound` +
`--vector-growth` elements) and make the step's proof slow. So: parts of
16, and the step in the loop's file or a build with LTO.

A `std::vector` of bytes (`std::uint8_t`, `char`, `std::byte`) is slow in a
loop by index, with or without a step: about 0.4 ns per byte, 20 times an
array. A store to a byte may change any object, the vector's own pointer
and size too, so they are read again after each byte and the loop is not
vectorised. Made a span once (the span form with parts of 16), or walked by
a range-for whose body is one call of a step, it is as fast as an array. A
vector of `int` by index is as fast as an array already. A `std::deque` by
index costs about 1.7 ns per byte whatever the loop, as each `d[k]` finds
its block; a range-for with a step, about 0.2. Here too, keep the step in
the loop's file or build with LTO.

**Output at a position that moves** by a varying amount (escaping, run
lengths): give the step a part of the output span at the position kept in
the state, next to its part of the input, and let the postcondition bound
the position by `k`:

```cpp
bool escape_at(std::size_t k, std::span<const std::uint8_t, 1> in,
               std::span<std::uint8_t, 2> out, Writer& w) {
  PORK_PRE(k <= kMax && w.pos <= 2 * k);
  PORK_POST(bool, w.pos <= 2 * (k + 1));
  ...
}
...
  for (std::size_t k = 0; k + 1 <= in.size(); ++k)
    if (!escape_at(k, in.subspan(k).first<1>(), out.subspan(w.pos).first<2>(), w)) break;
```

With `PORK_PRE(out.size() >= 2 * in.size())` in the looping function this is
silver for spans of every size; reading input at such a position (decoding)
works the same way. The part has a fixed size M: the most one round writes.

Not proved for 64 KiB yet:

- **A local `std::span` over the array** (`std::span all(img);`): `std::span
  from an array of 65536 elements above --vector-bound + --vector-growth`.
  Pass the array at the call instead, as above.

### Ownership and pointers

- **Owning:** `std::unique_ptr<T>`, made with `std::make_unique<T>()`, and
  std containers. `new` and `delete` are rejected outside an owning field.
- **A struct with a `std::unique_ptr` field** is made empty and filled in
  afterwards, `auto n = std::make_unique<Node>(); n->value = v;`, or made
  whole: `std::make_unique<Node>(Node{v, nullptr})`.
- **Using an owner after `reset()`, a move or `nullptr`** is rejected until
  it is filled again or checked: `if (p) use(*p);`.
- **Not owning:** prefer an index or a reference. A `const T*` parameter or
  field may be null, so test it before use (`p != nullptr ? *p : 0`).
- **Linked structures** (`std::unique_ptr<Node> next`) are hard to check
  when they are walked. Keep the nodes in a `std::vector<Node>` and link
  them by index.

### Tasks and threads

Start a task or a thread only in the forms Stone checks: a local
`std::jthread`, or `std::async` with a local `std::future`, each given
copies, read-only views, `std::ref`, or a constant part of an array.
Stone then shows that no two threads write the same memory, and that
nothing a thread borrows ends before the thread does. Silver proves the code
as if each task ran where it starts. The verdicts are kept in
`corpus/783_silver_quick_start_threads.cpp`.

```cpp
using Row = std::array<int, 8>;

void fill_part(std::span<int> part, int value) {
  for (int& c : part) c = value;
}

std::size_t count_of(std::span<const int> part, int value) {
  std::size_t n = 0;
  for (int c : part)
    if (c == value) ++n;
  return n;
}

// Two threads write disjoint halves; each is joined at the end of its block.
void fill_halves(Row& row) {
  std::span<int> all(row);
  std::jthread left(fill_part, all.first(4), 1);
  std::jthread right(fill_part, all.last(4), 2);
}

// Two tasks read the row; nothing changes it until both are waited for.
std::size_t count_ones(const Row& row) {
  std::span<const int> all(row);
  auto left = std::async(std::launch::async, count_of, all.first(4), 1);
  auto right = std::async(std::launch::async, count_of, all.last(4), 1);
  std::size_t n = left.get();
  n += right.get();
  return n;
}

void check() {
  Row row{};
  fill_halves(row);
  assert(row[0] == 1 && row[7] == 2);
  assert(count_ones(row) == 4);
}
```

All five functions are Silver. Three mistakes and what Pork says:

- Parts that overlap (`all.first(5)` beside `all.last(4)`): `parts [4, 8)
  and [0, 5) of 'row' that overlap: two tasks may write the same elements
  (STN-205)`.
- Touching the array while a thread may write it (`row[7] = 3;` before the
  thread is joined): `uses 'row' while the task of 'left' may write
  'row[*]' (STN-206)`.
- An assertion that the threads do not make true (`assert(row[4] == 1)`
  after only the first half is filled): `stone: not silver (error):
  assertion 'row[4] == 1'`.

Also allowed: a lambda that captures locals by reference instead of a named
function, `if (t.joinable()) t.join();`, a function whose first parameter is
a `std::stop_token`, local vectors of futures or threads, and
`std::for_each` or `std::transform` with an execution policy when each call
writes only its own element, and an atomic counter (`std::atomic<int>`
with `load`, `store`, `fetch_add` and `fetch_sub`). `std::thread`,
`detach()`, mutexes and other atomics are not Stone. The full list is in
[What each level covers](coverage.md#threads-and-tasks).

### Recursion

Recursion is Stone, also between two functions (`is_even` calls `is_odd`,
which calls `is_even`), and a function may take a recursive type such as
`struct Tree { int value; std::vector<Tree> kids; };` by `const&`.

For Silver the prover unrolls each call a limited number of times. A
recursion whose depth depends on an input without a bound does not get an
answer (a timeout, [HLP-TIMEOUT-1](help/HLP-TIMEOUT-1.md)); the same holds
for a loop whose count depends on the input, such as Euclid's algorithm. A
precondition that bounds the input gives the proof its end:

```cpp
unsigned gcd(unsigned a, unsigned b) {
  PORK_PRE(a <= 1000 && b <= 1000);
  return b == 0 ? a : gcd(b, a % b);
}

int fact(int n) {
  PORK_PRE(n >= 0 && n <= 12);      // 13! does not fit in an int
  PORK_POST(int r, r >= 1);         // the recursive call needs it
  return n <= 1 ? 1 : n * fact(n - 1);
}
```

The postcondition is what the call `fact(n - 1)` knows about its result:
without `r >= 1` the multiplication could not be bounded. A recursion over
a span (`xs.subspan(1)`) is proved up to `--vector-bound` elements, as a
loop over it. When the depth is not small, prefer a loop: it is cheaper to
prove and cannot overflow the stack.

### Copying data

| To copy | Write | Stone | Silver |
|---|---|---|---|
| a whole container or array | `dst = src;` | yes | yes (a vector up to `--vector-bound`) |
| a sequence into a container | `dst.assign(src.begin(), src.end())`, `dst.insert(dst.end(), ...)` | yes | |
| a span into a span | a loop with an index, `PORK_PRE(dst.size() >= src.size())` | yes | yes |
| a span into a span | `std::copy`, `std::ranges::copy` | yes | not translated yet |
| bytes into an integer | shifts: `std::uint32_t{in[0]} \| std::uint32_t{in[1]} << 8 \| ...` | yes | yes |
| the bits of a float | `std::bit_cast<std::uint32_t>(f)` | yes | yes |
| fill with a value | `std::fill(xs.begin(), xs.end(), 0)` | yes | |

A copy within one vector is rejected when the two ranges may
overlap: `std::copy(v.begin(), v.end(), v.begin() + 1)`. Moving elements
towards the front (`std::copy(v.begin() + 1, v.end(), v.begin())`) is
allowed (STN-157).

`std::memcpy`, `std::memmove` and `std::memset` are allowed on whole
objects (STN-17), and on a buffer of bytes (STN-253, STN-255): at
`s.data() + k` for a `std::span` of `char`, `unsigned char`, `signed char`
or `std::byte`, with any count, which Silver checks against `s.size()`
(memcpy between two buffers also against overlap). For a whole object the
target is `&x` for a local or a reference parameter
`x`, the size is `sizeof x`, and the type holds only numbers, characters,
bools, enumerations and arrays of them (no pointers). Between two objects of
the same type, memcpy is the assignment `x = y`; write that instead. Between
different types it reinterprets bits and follows the rules of
`std::bit_cast` (STN-39): each side is a number, an array of numbers, or a
struct of integers without padding (no bool, enumeration, floating-point
value, pointer or bit-field), so that every bit pattern is a value.

```cpp
std::memset(&h, 0, sizeof h);                        // fine: h is a local struct of numbers
std::memcpy(&u, &f, sizeof u);                       // fine: float to std::uint32_t
std::memcpy(dst.data(), src.data(), src.size());     // fine: spans of bytes (Silver: sizes, overlap)
std::memcpy(dst.data(), &p, sizeof p);               // rejected: p is a pointer
std::memcpy(&hdr, raw, sizeof hdr);                  // fine: hdr holds only integers, no padding
```

A struct with a bool, an enumeration or padding is read from bytes field by
field, with shifts, after checking the length.

### Classes

A class with private fields, member functions and default member
initializers is a value type:

```cpp
class Counter {
 public:
  void add(int x) { total_ += x; ++count_; }
  int total() const { return total_; }
 private:
  int total_ = 0;
  int count_ = 0;
};
```

Virtual functions belong to ports at the edge, not to the core
(STN-51). A class may hold a `T&` to a value type (section 3).

### Integer arithmetic

Stone does not look at values; Silver does. `int add(int a, int b) { return a + b; }`
is Stone, but Silver reports the overflow. Three ways that Silver proves:

```cpp
std::int64_t add_wide(int a, int b) { return static_cast<std::int64_t>(a) + b; }

std::optional<int> add_checked(int a, int b) {
  if ((b > 0 && a > INT_MAX - b) || (b < 0 && a < INT_MIN - b)) return std::nullopt;
  return a + b;
}

int add_small(int a, int b) {
  PORK_PRE(a >= 0 && a <= 1000 && b >= 0 && b <= 1000);
  ...
}
```

Unsigned arithmetic wraps by definition and is not reported. `__builtin_add_overflow`
is rejected (a variadic builtin). Index arithmetic follows the same rule:
`v[v.size() - 1]` is reported for an empty `v`; write
`v.empty() ? 0 : v.back()`. Use `std::size_t` for sizes and indices, and
`static_cast` where a size becomes an `int`.
