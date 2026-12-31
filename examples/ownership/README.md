# Local ownership in Stone (STN-244)

Run `python3 examples/ownership/check.py build/pork` from the source root
to check the default STN-106 verdicts and ten hand-written event sequences.
The [model](../../docs/local-ownership.md) explains the transitions.
Run `ctest --test-dir build -R '^local_owners$' --output-on-failure`
to check the implementation.

In [local.cpp](local.cpp), Stone admits balanced and branches.
The missing_path function leaves an owner live on one path. Unrestricted loops and
general exception handlers remain outside the supported subset even where both
paths would release the object. The ordinary_loan case needs no owner.

In [direct.cpp](direct.cpp), a fresh owner goes straight to a consumer,
from a factory or a new-expression (direct, direct_new). A releaser that may
throw or release on one path only, a result that is only read, and any other
statement among the transfers are rejected.

In [lend.cpp](lend.cpp), the owner is lent to calls that only read or
write through it (transfer, local). A pointer the callee returns may not
be used after the release (returned), and a callee that may throw would
leave the owner unreleased (throws, undefined).

## Running the ownership check

Local ownership is part of Stone. From the repository root, run

```sh
build/pork --trust examples/ownership/scalar.trust examples/ownership/scalar.cpp -- -std=c++23
```

The example explicitly trusts ordinary global operator new and delete as in
the STN-106 corpus. Local ownership does not grant that trust. Replacement
functions are still checked under STN-185. `--local-owners` is accepted
until the next release and changes nothing.
Silver translates a local owner as an object on the heap (SLV-242); a
resettable field and a local array are still outside the Silver model, and
so is a proof that needs such a body. Other functions remain eligible for
proof. A receipt gives a function that uses local ownership `not-stone`,
with the reason `local ownership (STN-244) is not recorded in a receipt`:
what it requires of its callers is not part of a receipt.

## Comparing verdicts

Run `python3 tests/check_owner_paths.py build/pork` to enumerate the branch
and lifetime cases. Append the path to a prototype binary to check both
against the same expected answers. Each run splits the cases across four
translation units and checks the rules with one and four workers, with
and without `--local-owners`. The separate order.cpp test covers a caller that
requests a summary before the definition is visited.

## Additional cases

* loops.cpp and unwind.cpp exercise back edges and exceptional exits.
* objects.cpp, factory.cpp, consume.cpp, forward.cpp and entry.cpp cover
  object lifetimes, transfer contracts and argument evaluation.
* reset.cpp, access.cpp, moves.cpp and copies.cpp exercise a private
  resettable field. A full slot is required for value() and for moving.
* arrays.cpp, elements.cpp and prefix.cpp cover allocation form, element
  loans and failure during construction. A Stone verdict leaves index
  bounds open. The local_owner_prefix test compares runtime destruction
  traces with the completed-prefix model.

Run the set with `ctest --test-dir build -R '^local_owner' --output-on-failure`.
