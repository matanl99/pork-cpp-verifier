# Loop proofs and their cost

Start with a range-for if you need every element. If you also need a
position, try `for (std::size_t i=0; i<v.size(); ++i)`. In the examples
below both forms over a span take about two seconds to check at each
size. Letting the body advance the counter a second time takes over
30 seconds at size 16 and hits the unrolling limit at size 64.

Use [the catalogue](#catalogue) to choose a form, then look up its name
in [the measurements](#measurements). For the proof rules see
[Silver](../spec/2_silver.txt), [Diamond](../spec/4_diamond.txt) and
[Writing code that Silver can prove](provable_code.md#12-hot-loops-proof-by-induction).

## Reading a result

* **Induction** checks the start and an arbitrary later round. Silver can
  check safety with arbitrary local state, or use a step's precondition as
  the invariant and its postcondition to check preservation (SLV-125).
  This can lose a fact about earlier rounds. Pork may then retry by
  unrolling. With `--silver-induction-stats`, read both the number of loops
  that matched a form and the number retried. A match alone says nothing
  about the size bound on the final answer. For example, the string cases
  match but still say `up to N elements`.
* **Bounded** means the result covers inputs up to the reported size.
  The three runs set `--vector-bound` to 8, 16 and 64. **Unrolled** means
  the proof follows individual rounds. It can cover the entire input
  when the extent is fixed. With `--unwind=K` (default 64) a for, while
  or range-for normally has room for K−1 rounds and a do-while for K.
  Silver can derive a larger budget for a checked bound up to
  `--max-array-unwind` (default 1024). See SLV-81 and the container
  limit in SLV-124. **Limit at 64** below means SLV-16 reported
  `loop proof reached the unrolling limit of 64 steps (raise --unwind)`.
  This gives no safety verdict at that size.
* **Rounds** means Diamond compared unsigned reductions for every length
  of a dynamic `std::span<const unsigned>` by DIA-8. It compares initial
  values and one update, or a block of 2–64 elements against that many
  single updates and the tail. See [the allowed bodies](diamond.md#loops-compared-by-rounds).
  **Bounded equal** means the comparison at bound 16 said
  `size bound limits coverage`. It did not award Diamond. **Fixed** means
  complete comparison at the type's extent. **Return limit** abbreviates
  `normal return requires an assumption-free body` (DIA-4). **No Silver**
  means a comparison needs independent Silver evidence first.

## Catalogue

The table shows the measured bodies, with `size_t` short for `std::size_t`.
Unless stated otherwise, `v` and `w` are spans of const unsigned elements,
`n` starts at `v.size()`, and `a` is unsigned, initially zero and returned
after the loop. The probes check safety. They have no assertion about
the final value of `a`. The Diamond baseline uses the same body in a
second function, except for reverse, split and block, which compare
against the simple range-for XOR. Each result describes this particular
body and pair. Changing the data type or a contract can change the proof.

| Case and loop | Silver | Diamond at 16 | What to keep or change |
| --- | --- | --- | --- |
| **vector**<br>`for (auto x : v) a ^= x;` | Induction, SLV-125 | Return limit | Use a dynamic span for a comparison by rounds. |
| **array of 16**<br>`for (auto x : v) a ^= x;` | Unrolled, fixed 16 | Fixed | Keep a small fixed extent. A dynamic input bound does not resize it. |
| **span**<br>`for (auto x : v) a ^= x;` | Induction, SLV-125 | Rounds 1 against 1 | Keep a single update of the unsigned accumulator. |
| **string**<br>`for (auto x : v) a += (x == 'a');` | Induction, bounded, SLV-125 | Return limit | Count a character with a comparison to avoid converting a negative char to unsigned. |
| **view, string_view**<br>`for (auto x : v) a += (x == 'a');` | Induction, bounded, SLV-125 | Return limit | Keep the view stable and read by value. |
| **index**<br>`for (size_t i=0; i<v.size(); ++i) a ^= v[i];` | Induction, SLV-125 | Rounds 1 against 1 | Keep the index ascending and the span unchanged. |
| **last**<br>`size_t n=v.size(); if (n) for (size_t i=0; i<=n-1; ++i) a ^= v[i];` | Unrolled, bounded, limit at 64 | Bounded equal | Use `i<n`. It also handles zero without the guard. |
| **ne**<br>`size_t n=v.size(); for (size_t i=0; i!=n; ++i) a ^= v[i];` | Induction, SLV-125 | Return limit | Start at zero and step by one so the loop cannot miss the end. |
| **stride**<br>`size_t n=v.size(); for (size_t i=0; i<n; i+=2) a ^= v[i];` | Induction, SLV-125 | Return limit | A positive constant stride works here. Prove the increment cannot wrap. For a full reduction use block and tail. |
| **offset**<br>`size_t n=v.size(); for (size_t i=3; i<n; ++i) a ^= v[i];` | Induction, SLV-125 | Return limit | Keep the start constant. A nonzero start changes which elements contribute. |
| **while**<br>`size_t n=v.size(); size_t i=0; while (i<n) { a ^= v[i]; ++i; }` | Induction, SLV-125 | Return limit | Declare i immediately before the loop. A continue can skip the last increment. |
| **do**<br>`size_t n=v.size(); if (!n) return 0; size_t i=0; do { a ^= v[i]; ++i; } while (i<n);` | Induction, SLV-125 | Return limit | Guard an empty input before the first access. |
| **reverse**<br>`size_t n=v.size(); for (size_t i=n; i>0; --i) a ^= v[i-1];` | Induction, SLV-125 | Return limit | Test before subtracting. Use the forward reduction only when order is immaterial. |
| **difference**<br>`size_t n=v.size(); for (size_t i=0; n-i>0; ++i) a ^= v[i];` | Induction, SLV-125 | Return limit | Keep the zero start and unit step or use `i<n` to avoid subtraction. |
| **break**<br>`for (auto x : v) if (x==7) { a=1; break; }` | Induction, SLV-127 search form | Return limit | A match may write the result in the block that exits. |
| **return**<br>`for (auto x : v) if (x==7) return 1;` | Induction, SLV-127 search form | Return limit | Return on the match and carry no search state. |
| **exits**<br>`for (auto x : v) { if (x==7) return 1; if (x==8) break; }` | Induction, SLV-127 search form | Return limit | A second exit can still work. Keep writes on the paths that leave. |
| **nested**<br>`for (auto x : v) for (unsigned j=0; j<3; ++j) a ^= x+j;` | One of two matched, SLV-125 | Bounded equal | Keep the inner bound small or extract the inner scan with a contract. |
| **iterator**<br>`for (auto p=v.begin(); p!=v.end(); ++p) a ^= *p;` | Unsupported iterator type | No Silver | Use a range-for over the span. |
| **counter**<br>`size_t n=v.size(); for (size_t i=0; i<n; ++i) { a ^= v[i]; if (v[i]) ++i; }` | Unrolled, bounded, limit at 64 | Bounded equal | Use a separate skip flag with one increment per round when the same elements can be skipped. |
| **bound**<br>`size_t n=v.size(); for (size_t i=0; i<n; ++i) { a ^= v[i]; --n; }` | Unrolled, bounded | Bounded equal | Keep the bound fixed. For this body use the first `n/2+n%2` elements. |
| **read**<br>`size_t n=1; for (size_t i=0; i<n && i<v.size(); ++i) n=v[i]; a=n;` | Unrolled, bounded, limit at 64 | Bounded equal | Scan a fixed extent and put the changing stop test in an early exit. |
| **split**<br>`const auto h=v.size()/2; for (size_t i=0; i<h; ++i) a ^= v[i]; for (size_t i=h; i<v.size(); ++i) a ^= v[i];` | One of two matched, bounded | Bounded equal | Combine adjacent passes when they apply the same update. |
| **block**<br>`size_t i=0; for (; i+2<=v.size(); i+=2) a ^= v[i]^v[i+1]; for (; i<v.size(); ++i) a ^= v[i];` | One of two matched, bounded at 64 | Rounds 2 against 1 | Keep a constant block size and finish the remainder one element at a time. |
| **signed int n**<br>`for (int i=0; i<n; ++i) a ^= i;` | Induction, SLV-125 | Return limit | Use the same signed type for i and n and a unit increment. |
| **positions**<br>`for (const unsigned* p=v.data(); p!=v.data()+v.size(); ++p) a ^= *p;` | Unrolled, bounded, SLV-131 | Return limit | Show both endpoints in the same range or use a range-for. |
| **pointer parameters**<br>`for (; p!=e; ++p) a ^= *p;` | Stone rejects pointer arithmetic | Outside Stone | Pass a span in place of two unrelated pointers. |
| **zip**<br>`for (size_t i=0; i<v.size() && i<w.size(); ++i) a ^= v[i]^w[i];` | Induction, SLV-125 | Return limit | Retain both length tests. A second range needs its own bound. |
| **input**<br>`unsigned x=0; while (std::cin >> x) a=step(a,x);` | Induction, SLV-154 | Return limit | Keep the successful extraction as the condition and specify the step. |
| **commands**<br>`unsigned x=0; while (std::cin >> x) { if (x) a=step(a,x); else a=clear_acc(a); }` | Induction, SLV-156 | Return limit | Keep state local and describe the effects of each command. |
| **helper**<br>`for (auto x : v) a=combine(a,x);` | Induction, SLV-125 | Rounds 1 against 1 | The visible XOR helper needs no contract here. Add a postcondition for facts needed across rounds. |
| **algorithm, vector**<br>`a=std::count(v.begin(),v.end(),7u);` | Bounded library loop, SLV-157 | Return limit | For an all-length reduction, count matches in a range-for over a span. |
| **array_find, array of 16**<br>`a=std::find(v.begin(),v.end(),7u)!=v.end();` | Unsupported array iterator as pointer | No Silver | Use a range-for with an early return. |
| **limit, unsigned n**<br>`while (n>0) { a ^= n; --n; }` | SLV-16 limit | No Silver | Use a fixed end and a separate countdown variable, or state and check a real upper bound. |

### When a small edit changes the proof

* **Counted loops.** Moving a second increment into the body or writing
  the bound loses the fixed sequence of positions. A constant step of two
  in the header still matches SLV-125. With a step of two, `i!=n` can
  miss an odd end entirely. The guarded `i<=n-1` example unrolls even
  though it visits the same positions as `i<n`.
* **Search and state.** SLV-127 checks one arbitrary round with no state
  carried into the next. Two exits can still qualify. A write on a path
  that continues needs a different proof. SLV-125 can handle some such
  writes to local values. In a contracted step, a second exit or extra
  statement can lose the single-call form. A plain call with no
  postcondition cannot supply a step invariant. A known helper can still
  work in a round of statements, as in `helper`.
* **Input.** The `input` example specifies `step(a,x)` as `a ^ x`. The
  command loop picks that step or `clear_acc(a)`, which returns zero.
  Both read into a local unsigned integer. The number of successful
  reads is independent of the vector size setting.
* **Two loops.** Check the denominator of the statistics. In `split`
  only one loop matches. In `block` Diamond has a separate all-length
  rule for the block plus tail even where an individual Silver check
  reports a size bound. The special rule does not apply to arbitrary
  pairs of passes.
* **Library calls.** The counter measures source loops. A library model
  can loop even when the counter says zero. SLV-95 covers iterator ranges
  such as `std::accumulate(v.begin(),v.end(),0u)`. SLV-131 also models
  positions into one array or one contiguous sequence. The two-pointer
  probe supplies no such common source.

There is no general diagnostic when a spelling loses induction. Check
the statistics before increasing a bound. For a failed step invariant,
[HLP-LOOPINV-1](help/HLP-LOOPINV-1.md) explains the entry and preservation
checks. For a step that does nothing after a flag is set, SLV-142 may
suggest returning false and breaking early. [HLP-FAST-BREAK-1](help/HLP-FAST-BREAK-1.md)
explains why this can reduce the program's running time even when its
proof is already fast.

## Measurements

Pork 0.19.0 (commit `cb3ec764`), release build with GCC 16.2.1, CBMC 6.11.0
and the default quick Silver effort on a shared AMD Ryzen 9 5900X with
31 GiB RAM. Each cell gives wall seconds / maximum resident MiB reported
by GNU time for one invocation, including parsing and prover startup.
Peak RSS is for the largest process, not the sum of the process tree.
Each run used a fresh source file with proof cache reads disabled.
A fast refusal or a limit measures time to that answer. It is not a
successful proof. The size setting leaves fixed arrays and scalar inputs
unchanged. Machine load and prover choices can dominate small differences.

| Case | Bound 8 | Bound 16 | Bound 64 |
| --- | ---: | ---: | ---: |
| vector | 2.12 / 133 | 2.21 / 134 | 2.04 / 134 |
| array | 0.87 / 133 | 1.10 / 133 | 1.08 / 133 |
| span | 1.98 / 134 | 1.85 / 134 | 1.84 / 133 |
| string | 3.45 / 134 | 3.39 / 134 | 3.44 / 134 |
| view | 3.26 / 134 | 3.30 / 134 | 3.36 / 134 |
| index | 1.96 / 134 | 2.01 / 134 | 1.95 / 134 |
| last | 3.21 / 134 | 3.51 / 134 | 1.37 / 133 |
| ne | 1.94 / 133 | 2.20 / 133 | 2.26 / 133 |
| stride | 2.25 / 133 | 2.48 / 133 | 2.19 / 133 |
| offset | 1.99 / 133 | 2.00 / 134 | 1.95 / 134 |
| while | 1.99 / 134 | 2.02 / 134 | 2.19 / 134 |
| do | 2.02 / 133 | 2.03 / 133 | 2.07 / 134 |
| reverse | 2.01 / 133 | 2.01 / 134 | 2.08 / 134 |
| difference | 1.96 / 133 | 2.25 / 133 | 1.91 / 133 |
| break | 1.80 / 133 | 1.93 / 133 | 1.87 / 133 |
| return | 1.87 / 134 | 1.86 / 133 | 1.86 / 133 |
| exits | 1.87 / 133 | 1.86 / 133 | 1.87 / 133 |
| nested | 2.09 / 134 | 1.85 / 133 | 1.81 / 134 |
| iterator | 0.20 / 93 | 0.18 / 93 | 0.19 / 93 |
| counter | 27.01 / 287 | 31.72 / 287 | 18.28 / 133 |
| bound | 4.50 / 133 | 4.81 / 134 | 5.03 / 134 |
| read | 3.34 / 134 | 3.54 / 133 | 1.36 / 133 |
| split | 29.76 / 227 | 28.84 / 138 | 39.30 / 662 |
| block | 9.73 / 135 | 12.25 / 144 | 36.06 / 699 |
| signed | 1.27 / 134 | 1.33 / 133 | 1.32 / 134 |
| positions | 3.05 / 134 | 2.80 / 133 | 3.29 / 134 |
| pointer | 0.04 / 73 | 0.04 / 73 | 0.04 / 73 |
| zip | 3.43 / 134 | 3.27 / 134 | 3.24 / 134 |
| input | 4.70 / 206 | 3.87 / 206 | 3.45 / 205 |
| commands | 3.76 / 203 | 3.10 / 205 | 3.39 / 205 |
| helper | 2.88 / 134 | 3.04 / 134 | 3.05 / 134 |
| algorithm | 3.31 / 134 | 3.26 / 134 | 7.42 / 134 |
| array_find | 0.44 / 101 | 0.49 / 101 | 0.34 / 101 |
| limit | 2.05 / 133 | 2.10 / 133 | 1.78 / 133 |

From the source root, with the release build and GNU time installed,
run the [benchmark](../tools/loop_bench.py) with a new log filename.

```sh
python3 tools/loop_bench.py build/release/pork loops.jsonl
```

Append case names such as `span stride` for a subset. The command prints
the Silver table. The log also contains a Diamond run at bound 16 for
each case, the complete verdict, output and induction counts (matched,
total, retried). When changing a loop rule, rerun the affected cases and
update the example, verdict and timing row together.
