# Local scalar ownership in Stone (STN-244)

Run `python3 examples/ownership/check.py build/pork` from the source root
to check the default STN-106 verdicts and ten hand-written event sequences.
The [model](../../docs/local-ownership.md) explains the transitions.
Run `ctest --test-dir build -R '^local_owners$' --output-on-failure`
to check the implementation with and without the option.

In [local.cpp](local.cpp), the option admits balanced and branches.
The missing_path function leaves an owner live on one path. General loops and
explicit exceptions remain outside the supported subset even where both
paths would release the object. The ordinary_loan case needs no option.

## Running the experimental scalar check

From the repository root, run

```sh
build/pork --local-owners --trust examples/ownership/scalar.trust examples/ownership/scalar.cpp -- -std=c++23
```

The example explicitly trusts ordinary global operator new and delete as in
the STN-106 corpus. The flag does not grant that trust. Replacement functions
are still checked under STN-185. Silver and Gold may run alongside this option.
A proof that needs a
local allocation is outside the Silver model. Other functions remain
eligible for proof. Receipt output remains disabled with the option.

## Comparing verdicts

Run `python3 tests/check_owner_paths.py build/pork` to enumerate the branch
and lifetime cases. Append the path to a prototype binary to check both
against the same expected answers. Each run splits the cases across four
translation units and checks the opt-in with one and four workers as well
as the default rules. The separate order.cpp test covers a caller that
requests a summary before the definition is visited.
