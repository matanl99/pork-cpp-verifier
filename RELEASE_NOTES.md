# Release notes

The rule ids (STN-n, BRZ-n, SLV-n) refer to the specification in
[`spec/`](spec/).

## Unreleased

- A function that is not silver as no answer, model limit or not
  supported gets a line under its verdict, `unchecked: ...`, with the
  checks of its own code that were not made, by kind and line (SLV-150).
  Scripts that read the report strictly may need to skip the line.
- A proof program with an input of at least 64 KiB is proved by cbmc
  with arrays as functions and its built-in solver; a step over 256 KiB
  takes seconds instead of timing out (SLV-59, corpus 678).
- A local reference bound to a call that may return one of several
  writable reference arguments, `int& r = pick(a, b, c);`, is Stone:
  writes through it write each of them (STN-10, corpus 664).
- Loan summaries cross translation units: a call of a function defined
  in another analysed unit uses its summary instead of assuming it
  changes everything it reaches, also for explicit template
  instantiations (STN-62, corpus 159, 379 and 531).
- A char array initialised from a string literal, or a `const char (&)[N]`
  parameter given such text, may decay to a pointer that std's string
  functions or the program's own `const char*` parameters read up to the
  terminator (STN-170, corpus 679; corpus 526 now accepts this form).
- Model B no longer proves a caller for every size when a function it
  relies on is itself silver only up to a bound: such a function keeps
  model A's verdict with the larger bound, along chains of contracts too
  (SLV-130, corpus 677).
- The step of an induction loop may be defined in another translation
  unit; the unit with the loop is translated again with what the step's
  contract says (SLV-125, corpus 675).
- A range-for over a std::vector or std::deque that fits model B is
  translated by index, so it no longer keeps a function out of model B;
  an induction range-for may also go over a field path (SLV-130, SLV-125,
  corpus 676).
- A std::shared_ptr built from a std::weak_ptr throws when the object has
  no owner left, so the flow of a function that builds one is not
  computed, as for lock and expired (BRZ-3, corpus 644).
- Induction (SLV-125) takes fields of a variable or of *this as data and
  bound, and a non-virtual method on *this as the step; std::vector
  fields take model B (SLV-130, corpus 670 and 671).
- Loops that count down, `for (std::size_t k = E; k-- > 0;)`, are proved
  by induction like loops up (SLV-125, corpus 672).
- A std::deque of integers used in place takes model B and is proved for
  every size; push and pop keep the bound (SLV-130, corpus 673).
- The step of an induction loop may also get a part of another span at a
  position from the state, so output that moves by a varying amount
  (escaping, run lengths) is proved for every size (SLV-125, corpus 674).
- Silver's self-tests and dependency oracles run cbmc without a
  counterexample per failed property, so a function over two 64 KiB
  arrays no longer times out in them (SLV-52).
- An input of the Silver harness of at least 1 KiB is a static variable,
  which halves the memory of proofs over large arrays (SLV-59).
- Induction loops may have a fixed bound: a constant, an unwritten local
  or parameter, its size(), or arithmetic of these, so loops over the
  first n elements, rows, half an array, a C array and stencils are proved
  for every size (SLV-125, corpus 668).
- A std::vector of any size written through a std::span is proved for
  every size, as one that is only read (SLV-68, SLV-130, corpus 669).
- Silver translates a `const T&` to an object of at least 1 KiB, and
  `*this` in a const method of such a class, as a pointer, as it does a
  `T&`, so proofs over large arrays do not copy them; with esbmc the copy
  stays, since it is faster there (SLV-59, corpus 667).
- A function may return a writable reference into one of several
  reference parameters, or a writable pointer from what a parameter holds
  (STN-10, STN-11, corpus 664 and 665).
- A writable pointer taken from what a const parameter holds counts as a
  write for the aliasing rule when a call writes through it, so `h(*q, q)`
  is rejected as `h(x, &x)` is (STN-93, corpus 662).
- A std::span over an owned array larger than the vector bound can be
  passed to a function with PORK_POST; the caller's proof takes the
  contract (SLV-68, corpus 663).
- A run without --silver says once, last on stderr, what Stone leaves to
  Silver: values such as indexes, overflow, division by zero and std
  preconditions (STN-198).
- A function may return a writable reference or `T*` into its parameters;
  the caller's loan follows the argument it came from (STN-10, STN-11,
  corpus 658 and 659).
- A std class can be assigned through a call that is a path, such as
  `entry(m, k) = "one";` (STN-76, corpus 660).
- A call that is a path can be the writable argument of another call
  (STN-145, corpus 661).
- A contract (PORK_DEPENDS, PORK_POST) borrows none of the places it
  names, so the same body gets the same Stone verdict with and without it
  (STN-21, corpus 656).
- A misplaced PORK_DEPENDS (after a statement, in a lambda, a constructor
  initializer, a template or sizeof) gives `stone: not bronze: PORK_DEPENDS
  must come before all other statements`, and its callers are not affected
  (BRZ-1).
- The condition of a leading `assert`, like PORK_PRE, is no dependency of
  the flow, so the verdict is the same with and without NDEBUG (BRZ-2).
- `switch (k) { default: ... }` warns that the condition has no effect
  (BRZ-7).
- `std::copy` and the range algorithms between whole `std::span`s are
  translated in Silver (SLV-95).
- `std::make_unique<T>(T{..., nullptr})` is Stone, as the same object made
  and then filled is (STN-89).
- `for (auto& [key, value] : m) value += 1;` over a std::map is Stone: the
  key is const in the element, so the reference writes only the value
  (STN-35).
- A timeout in a loop or recursion that runs as often as its inputs say
  (Euclid's gcd without a precondition) names the loop and points to a
  precondition, not to a higher --silver-timeout (SLV-16).
- `std::memcpy` and `std::bit_cast` between bytes and a struct of integers
  are Stone (STN-39).
- A function that hands the object under construction to a function in
  another translation unit is followed there, so a constructor is no
  longer rejected only for that; a pure virtual call it reaches is named
  (STN-115).
- A variable length array names the form and the way out, with the new
  help entry HLP-VLA-1 (STN-14).
- Bronze: the outputs where a function throws are part of its flow, so a
  write before a throw counts in PORK_DEPENDS (BRZ-2).
- Bronze: only a std view, iterator or std::reference_wrapper itself is
  read at its target; a class of the program that holds one keeps its
  flow and its "no effect" warnings.
- docs/quick_start.md has an appendix of forms that work, each a case in
  corpus 649 and 650.
- **Visible output change:** a `not silver` verdict says what kind of
  answer it is, `not silver (error): …`, with error, contradiction,
  model limit, no answer, not supported or callee. stderr counts them
  after the summary (SLV-149). Scripts that read `not silver: ` read
  `not silver (kind): `.
- A limit of the model (a vector that may grow past `--vector-growth`) no
  longer hides a real error later in the function: the full proof runs and
  reports it (SLV-145).
- `std::span<const T>` parameters of integers that a function uses in
  place are proved for every size (model B), as `const std::vector<T>&`
  already was (SLV-130).
- When two parameters of one type have different size assumptions, each
  assumption names its parameters: `std::span size <= 16 for 'src',
  std::span size <= PTRDIFF_MAX / element size for 'dst'` (SLV-128).
- Induction (SLV-125) also takes a loop whose span is passed whole to its
  step; the new help entry HLP-WHOLE-SPAN-1 shows the form.
- A class with member functions and reference fields to value types is a
  value type that bears loans: a local `Recorder r(v); r.add(1);` is
  Stone, and calls on it change and borrow what it holds (STN-158).
- `data()` of a local std::vector or std::deque built from a non-empty
  initializer list is non-null (STN-112).
- Bronze computes no flow for `use_count`, `expired` and `lock` on
  `std::shared_ptr` and `std::weak_ptr`, which read the count every owner
  shares; before, a change of another owner was missed (BRZ-3).
- Bronze computes no flow for a read through a local iterator or
  `std::cref` into const elements after the element is written; before,
  the read was taken as the value when the iterator was made (BRZ-3).
- `std::pair`, `std::tuple`, `std::optional`, `std::variant` and
  `std::expected` built from lvalues read their arguments in Bronze, where
  the flow was not computed ("constructor writes its argument") (BRZ-3).
- A library type rejected for a union inside it names the library type
  first (`std::fpos` holds a union), with the way there after it.
- New help entry HLP-BINARY-1: reading and writing a binary file.
- docs/provable_code.md: buffers proved for every size when the step reads
  anywhere.
- A debug build no longer stops on an assertion for an operator or a
  conversion function in a name check.
- A loop whose bound pork cannot see but that ends within the model's
  sizes, such as `while (take(' ') || take('\t'))` over a `std::string`
  field, is first proved with the model's largest size + 1 rounds instead
  of unrolled to `--unwind`, with cbmc and esbmc. A proof or a timeout of
  that pass is the answer; a finding comes from the full run as before
  (SLV-81).
- `std::indirect<T>` (C++26) in Stone and Silver: a trusted value type
  and an owner like `std::unique_ptr`, valueless only after a move from
  it, with `valueless_after_move()` as the check. Silver translates it as
  `{has, v}` with copies, moves, swap and `==`/`!=` (STN-196, SLV-148).
- `std::polymorphic<T>` (C++26) in Stone, followed as `std::indirect`;
  virtual calls through it dispatch as through `std::unique_ptr<T>`. A
  derived class it holds must be copyable as a polymorphic value. Silver
  does not translate it yet (STN-197).
- An element that a std container constructs in place of either type owns
  its object, where before one made without arguments was taken as
  possibly valueless (STN-196, STN-197).
- A type that contains itself, such as a tree of `std::vector<Node>`,
  names the new help entry HLP-RECURSIVE-1: the nodes in one
  `std::vector`, linked by index, which Silver proves (SLV-24).
- A function-try-block on a function that is not a constructor or a
  destructor, such as `int main() try { ... } catch (...) { ... }`, is
  checked in Stone as a try block around the body and translated in
  Silver with its handlers. A constructor's or destructor's stays
  rejected (STN-175).
- `std::vector<std::string> args(argv, argv + argc);` at the top of a
  `main` with a function-try-block is accepted as at the top of a plain
  body; a handler that uses argc or argv is still rejected (STN-187).
- A range-for over `*p`, with p a pointer variable, is Stone: p must be
  non-null where the loop starts and the container stays unchanged in the
  loop. Silver goes over what p points to, for a sequence or an ordered
  map or set (STN-151, SLV-50).
- A function that calls itself gets its loan summary as a fixpoint, so a
  recursive call in a loop no longer sees its own worst-case effects from
  the round before ("which may be empty") (STN-62).
- `auto end = s.data() + s.size();` used as an end (from_chars, `!=`,
  `-`) is the same end as the expression written in place. An assignment
  to it, its address, a capture or a dereference is rejected (STN-39).
- `std::nullptr_t` and `std::monostate` are translated in Silver, so a
  `std::variant` with either as an alternative is too (SLV-25).
- The equivalence check between pork's C translation and the C++ original
  is stricter and runs natively too: calls in bodies decide what is
  trusted, a comparison that compares nothing says so, each ESBMC
  counterexample is replayed bit-exact with gcc and g++ (DIFFERENT,
  unconfirmed, crashed, candidate), and callers of a function with a
  contract are compared by calling the original. tests/check_native.py
  runs the translation built with gcc against the original built with g++
  and sanitizers on random inputs. docs/equivalence.md has the new
  numbers; the earlier table is marked as no longer valid.

- `std::inplace_vector` (C++26) in Stone and Silver, as a sequence with a
  fixed capacity (STN-195, SLV-147).
- An element that std builds from arguments (`emplace_back(args...)`)
  takes the emptiness of the constructors std actually runs, not of every
  constructor of the class (STN-89).
- A precondition that only the model's size bound rules out
  (`PORK_PRE(v.size() >= 54)`) is proved in the model of any size when the
  function fits it, and otherwise says that the bound is the reason
  ("cannot hold within the model's bounds"), not that the preconditions
  contradict each other (SLV-20, SLV-130).
- A debug build no longer stops on an assertion for an operator called by
  name, such as `operator<<(std::cout, "...")`.
- In its own body, a function sees the target of an observing pointer
  field as distinct from its reference parameters and `*this`, as for a
  context reference: `b.Add()` writing through `b`'s pointer field no
  longer invalidates a read of `v[0]` (STN-172).
- An object built by a constructor of the project holds what the
  constructor's summary stores in `*this`, not every part of every
  argument; changing a scalar field that is not an owning pointer frees
  nothing (STN-93, STN-193).
- Silver translates a derived object passed as a non-const base in a call
  (`take_mut(d)`, `d.bump()` with a base member function); a polymorphic
  base stays untranslated (SLV-46).
- Silver translates `std::string_view s{p}` with `p` a `const char*`: p
  must not be null and its characters up to the first `'\0'` must be in
  its object (SLV-45).
- Silver translates a view into a local const reference to a call's
  result (`const std::string& r = shorter(a, b); std::string_view v = r;`)
  when the copy lives as long as the view (SLV-45).
- Bronze follows a `const T*` returned by a function of the program to the
  objects it may point into, so `pass = as_pass(b)` no longer gives "not
  computed", and an unused first value is reported (BRZ-2).
- Silver translates `s.replace(..., t.c_str())` and
  `s.replace(..., t.data(), n)` with `n <= t.size() + 1` (SLV-82).
- `assert(o)` on a class with a conversion to bool (`std::optional`,
  `std::unique_ptr` or an own type) is a precondition and a check in
  Silver like any other condition; it used to end in "prover failed"
  (SLV-32, SLV-33).
- A local assigned as a whole statement before a `try`, with no label or
  case in between, has a value in the handler: `int v; v = 0; try { v =
  g(a); } catch (...) {} return v;` is Stone (STN-175).
- `std::next(it, k)` and `std::prev(it, k)` with a constant k count as
  positions in an overlapping `std::copy`/`std::move` (and their
  `_backward` forms), as `it + k` and `it - k` do (STN-157).
- The elements of a local `std::vector`, `std::deque` or `std::list` of
  pointers are known non-null while only `push_back`/`emplace_back` of
  non-null pointers changed it since it was declared empty or cleared:
  `v[0]->x` needs no test then (STN-160).
- `examples/showcase` has three short files, one bug per level with the
  fix next to it: a reference that dangles after `push_back` (Stone), a
  login delay that depends on the password (Bronze, `PORK_DEPENDS`) and
  an index out of bounds with its counterexample (Silver). Silver proves
  each fix, free of undefined behaviour too. The README links to them.
- `PORK_POST` with a named result that the condition does not use no
  longer gives a `-Wunused-parameter` warning, with clang or gcc.
- `--silver-findings=all` lists every finding of a function that is not
  silver under its verdict, `  finding: file:line: …`, not only the first
  and `(+n more)`. The default, `first`, keeps the output as before
  (SLV-145).
- A loan whose target goes out of scope names where the scope ends and
  where the borrower is used next: "'p' borrows 'x', which goes out of
  scope at line 22 while 'p' is used at line 23", no longer the line
  where the block starts (STN-62).
- A loan reason for a change while the borrower is used later names both
  lines: `(changed at line 5, used at line 7)`, or the use in the next
  iteration of a loop, where it named only the change (STN-62).
- The silver line of the summary counts proved functions only, and is left
  out when none is proved. Functions without an answer are counted at the
  level they reached; the 🚨 line on stderr counts and names them (SLV-89).
- A view taken from an object that only holds views, scalars and
  non-owning pointers, such as a `std::span` member, stays valid when that
  object or another of its fields changes: `t.head += n` while
  `t.cells.subspan(…)` is in use is Stone (STN-193).
- `#if defined(_MSC_VER) || defined(_WIN32)` is a condition on the
  platform, not on the compiler: every compiler that defines `_MSC_VER`
  also defines `_WIN32`. Other compiler macros in the same condition still
  reject (STN-194).
- `std::unique_ptr<T[]>` is translated in Silver: `std::make_unique<T[]>(n)`
  makes n elements, and `buf[i]` is proved to have an array and an index
  below n. A parameter of the type may hold any size, so `buf[i]` on it
  is a finding; the help entry HLP-UARRAY-1 points to `std::vector` or
  `std::span`, whose size a precondition can name (SLV-146).
- When cbmc stops with "too many addressed objects", as in a loop that
  copies a word into a local array of its bytes in every round, Silver
  proves the same program once more with room for 4096 objects
  (`--object-bits 12`). Such functions now get an answer where they got
  "prover failed" (SLV-144).
- A `memcpy` into or out of part of a buffer names the new help entry
  HLP-MEMCPY-1: a fixed-size `std::span` part copied through a local
  array, which is Stone and Silver and compiles to one 8-byte load or
  store.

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
