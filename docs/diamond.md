# 💎 Pork Diamond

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
| One lvalue reference or receiver | No other potentially aliasing place |
| Method receivers | Also standard-layout, trivially copyable classes with flat integer fields, including private fields and user-defined constructors |
| Trivial aggregates | Flat integer fields, no bases, unions or bit fields |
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
product inventory. A linked reference contributes its own level.
Graph checks exclude delegation. Both functions can still share a faulty
helper or implement the same mistaken requirement. Review the reference,
shared helpers and allowed inputs independently. See spec/4_diamond.txt.
