# 💎 Diamond

[Loop catalogue, proof methods and measured costs](loops.md)

Run the example from the source directory with CBMC on PATH.

```sh
build/pork --diamond --verdict=word examples/diamond/replacement.cpp -- -std=c++23 -Iinclude
```

| Function | Expected level | Evidence |
| --- | --- | --- |
| identity | Silver | Reference body |
| equivalent | Diamond | Same answer for every int |
| different | Stone | At 42 the implementation returns 43 and the reference returns 42 |
| narrower | Stone | The implementation excludes negative arguments |

Choose a reference that expresses the intended result independently.
For example, compare an optimized shift with a simple specification
that shifts one bit at a time. Both bodies need independent Silver
evidence. If the original code falls outside Stone, run both versions
on the same inputs to check a migration. Exhaust small domains and
sample larger ones. The results cover only the inputs tested.

Put `PORK_EQUIVALENT(identity)` on the first declaration or on the
definition of the replacement. Clang can discard a marker added after
the definition, which stops analysis with exit 2. If the reference
body comes later, forward-declare it before the marker.

```cpp
int identity(int);
PORK_EQUIVALENT(identity) int replacement(int x) { return x; }
int identity(int x) { return x; }
```

Use a qualified name or an explicit
`static_cast<int (*)(int)>(identity)` for overload resolution. Include
both definitions in the analysis. For a method of the same class use
`PORK_EQUIVALENT(&Pair::first)`. The annotation introduces no runtime call.

The relation is mandatory even with plain `--silver`. Both bodies and
all project helpers must independently reach Silver. A timeout, an empty
reference domain, a failed POST or an unsupported obligation blocks Silver.
A successful pair can earn Gold without a separate POST. On a witnessed
input the reference fixes the output and another valid scalar value would
violate that condition. A void function with no observable output gets
no such witness. A size cap precludes Diamond even if Gold holds within
the cap. A user PRE defines the allowed inputs.

| Supported surface | Limits |
| --- | --- |
| Integer values | Matching canonical signatures |
| Read-only buffer | Matching array references or spans, or one dynamic span in place of a const pointer and a size_t count |
| One lvalue reference or receiver | No other potentially aliasing place |
| A pointer to an integer the function requires non-null, as in C | Compared as `T&`; the reference shall require it non-null too; no other potentially aliasing place |
| Method receivers | Also standard-layout, trivially copyable classes with flat integer fields, including private fields and user-defined constructors |
| Trivial aggregates | Integer fields, no bases, unions or bit fields. By-value parameters may nest up to four record levels including the outer record. Other aggregates must be flat |
| void | All mutable fields and output parameters are checked |
| IEEE binary32 and binary64 on x86-64 | Literal, copy and unary sign operations under supported Silver flags |

A method starts with an existing receiver. The comparison covers all
field values allowed by the contracts, including values reached after
construction. Constructors and destructors cannot be compared directly.
Receivers must have at least one field, no bases, no unions and no
bit-fields. Fields cannot be const, volatile or mutable. The additional
receiver support does not apply to ordinary parameters or return values.

The comparison uses the flow oracle's leaves, including fields left
unchanged by either body. Padding is excluded. Floating copies preserve
the representation including signed zero, infinity and NaN payload bits
in the model. Arithmetic that could choose a NaN payload is excluded.
Pointer results, external stubs, recursive dependencies and nested
replacement declarations are unsupported.

Use `--verdicts-out=proof.jsonl` for reference identities, domain status,
results, shared helpers and diagnostic details. A difference has a model
input and observations. An unknown result supplies no such evidence.
Use `--verdict=word` for symbol-free output.

Diamond applies to a function. Shield still measures the linked product.
A separate reference used only for analysis supplies evidence outside the
product inventory: in a Shield plan it is a `specification` source, which
`--shield=DIR --diamond` analyses with the product, so a product whose
functions all prove Diamond is `Shield: diamond`. A linked reference
contributes its own level. A receipt's function line says `diamond` under
`--diamond` too, and a client's proof takes the function's contract as
from a Silver or Gold line.
Graph checks exclude delegation. Both functions can still share a faulty
helper or implement the same mistaken requirement. Review the reference,
shared helpers and allowed inputs independently. See spec/4_diamond.txt.

## Matching read-only buffers

Two free functions returning the same integer type can take one matching
`const std::array<T, N>&`, `std::span<const T, N>` or `std::span<const T>`.
The element type must be a non-volatile integer. Both functions see the
same length and the same arbitrary elements. The comparison checks the
return values. CBMC counterexamples list the elements in index order,
including when a precondition excludes a reference input. Writable buffers and multiple buffers are outside this form.

For example, the following reference admits every span of at most four
elements. With `--vector-bound=4` or higher, the comparison covers its
whole domain.

```cpp
int first(std::span<const int> s) {
  PORK_PRE(s.size() <= 4);
  return s.empty() ? 0 : s[0];
}

PORK_EQUIVALENT(first)
int head(std::span<const int> s) {
  PORK_PRE(s.size() <= 4);
  return s.empty() ? 0 : s.front();
}
```

Without a recognized upper bound in the reference precondition, agreement
on dynamic spans is limited to `--vector-bound` elements and cannot earn
Diamond. A limit on the implementation alone does not extend coverage.
Fixed extents use the exact element count. A fixed span must fit the
comparison storage (`--vector-bound` plus `--vector-growth`).

## Loops compared by rounds

A dynamic span without such a bound can still be compared for every
length when both functions fold a step over it (DIA-8). The reference
takes one element a round, and the replacement takes C elements a round,
then the rest one by one:

```cpp
unsigned mix(unsigned acc, unsigned x) { return acc * 31u + x; }

unsigned mix_four(unsigned acc, std::span<const unsigned, 4> part) {
  return acc * 923521u + part[0] * 29791u + part[1] * 961u + part[2] * 31u + part[3];
}

unsigned hash(std::span<const unsigned> v) {
  unsigned acc = 7;
  for (unsigned x : v) acc = mix(acc, x);
  return acc;
}

PORK_EQUIVALENT(hash)
unsigned hash_fast(std::span<const unsigned> v) {
  unsigned acc = 7;
  std::size_t k = 0;
  for (; k + 4 <= v.size(); k += 4) acc = mix_four(acc, v.subspan(k).first<4>());
  for (; k < v.size(); ++k) acc = mix(acc, v[k]);
  return acc;
}
```

Pork then proves three facts without a loop, over every value: the two
start values are the same, one round of `mix_four` is four rounds of
`mix`, and the rest's step is the reference's. The induction over the
rounds is written once, in the rule. With `--diamond-bitwuzla` and
Bitwuzla installed, these queries take a fraction of a second:

```
hash_fast: diamond: assuming std::span size <= PTRDIFF_MAX / element size, std::span
  equivalent to hash [...] at hash.cpp:18:1, domain covered, equal
  shared helper mix
  by induction over rounds (4 against 1)
```

Without the option, SAT may not prove the rounds of a product within the
time limit. The pair then keeps the bounded comparison and its wording.
A round that is wrong is still found by the bounded comparison, with the
input and both results. A round that differs only for an accumulator the
loop never reaches is reported as `size bound limits coverage; the
rounds differ (4 against 1) at` with the values, and the relation stays
bounded.

The rounds may also be written inline, as the loop body itself:

```cpp
unsigned sum(std::span<const unsigned> v) {
  unsigned acc = 0;
  for (unsigned x : v) acc += x;
  return acc;
}

PORK_EQUIVALENT(sum)
unsigned sum_by_fours(std::span<const unsigned> v) {
  unsigned acc = 0;
  std::size_t k = 0;
  for (; k + 4 <= v.size(); k += 4) acc += (v[k] + v[k + 1]) + (v[k + 2] + v[k + 3]);
  for (; k < v.size(); ++k) acc += v[k];
  return acc;
}
```

An inline round reads only the accumulator, `v[k + j]` with constant `j`
(or the range-for's element) and constants, through integer operations.
It may name partial sums in locals declared in the body before the
accumulator's statement, each written once by an initializer of that
kind (`unsigned a = v[k] + v[k + 2]; unsigned b = v[k + 1] + v[k + 3];
acc += a + b;`). A round that reads `k` itself, calls a function, writes
a local a second time or writes anything else is compared as before, up
to the size bound.

The steps take their values by value, have no `PORK_PRE`, and are Silver
on their own. The round reads its part only as `part[j]` with a constant
`j`. Any other spelling of the loops is compared as before. The exact
forms are in [spec/4_diamond.txt](../spec/4_diamond.txt), DIA-8.

## Replacing a pointer and count

A free function taking a dynamic `std::span<const T>` by value may name
a reference taking `const T*` and `std::size_t`. Both functions return the
same integer type. The element type must also be an integer and must match.
Include `<span>` and `<pork/annotations.hpp>`.

```cpp
int first(const int* p, std::size_t n) {
  PORK_PRE(n <= 8);
  PORK_PRE(n == 0 || p != nullptr);
  return n == 0 || !p ? 0 : *p;
}

PORK_EQUIVALENT(first)
int head(std::span<const int> s) {
  PORK_PRE(s.size() <= 8);
  return s.empty() ? 0 : s[0];
}
```

A range-for over the span, an indexed loop with `i < s.size()`, or
a loop by blocks with `i + 4 <= s.size()` (any positive constant)
can use induction for its Silver proof. Diamond runs the executable
loop after checking that every reference input fits the model. If the
translation has no executable loop or the body still contains
an assumption, the comparison stays `unknown`.

For example, summing `x % 100` over the span agrees with returning
`n ? *p % 100 : 0` for lengths zero and one. At length two, the span
`[1, 2]` gives 3 and the reference gives 1.

The reference still follows the observing-pointer rules (STN-112).
It may read the pointed-to value. Pointer indexing, pointer arithmetic
and C-string models are outside this comparison. With a nonempty span,
the first element equals that value and the remaining elements vary
independently. Returning the second element instead can produce a
counterexample. An empty span preserves whether the pointer was null.
For a representable span, CBMC counterexamples show the pointer’s
null status, the size, the first value when present and the remaining
elements by index. This also applies to failed domain coverage.

The reference contract must exclude null with a positive count and
prove a count within `--vector-bound` (default 16). Diamond checks these
conditions before the span preconditions. Raising the bound can help
when the reference already has a finite limit. Adding a new precondition
to the reference narrows the claim and requires justification at callers.
