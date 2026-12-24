# Comparing scalar owner checks

Run the focused checks from the repository root.

```sh
ctest --test-dir build/release -R '^(owner_comparison|unique_owner|OwnerSlot\..*)$' --output-on-failure
PORK_COMPARE_OWNERS=1 build/release/pork --jobs=1 --no-warnings \
  --trust tests/unique_owner/unique_owner.trust tests/unique_owner/unique_owner.cpp \
  -- -std=c++23 -Iinclude
```

The example includes deliberate negative cases. The test switch writes a
comparison to standard error. Each line names one field. The old column
reports the existing scalar STN-106 check. The flow column reports the
experimental method analysis. Neither column describes the verdict of a
caller. Stone still uses the original check. The comparison stores no
permissions in the production checker.

A valid field is empty or owns one live allocation. Null tests refine the
possibilities on each branch. A join retains every reachable state, including
a released pointer. A normal method must restore validity before it returns.
Destruction must leave the field empty or released. An allocation can fail before its result is assigned. A surviving
object must have no released field on this edge. When construction fails
the incomplete receiver has no destructor to run. Stone makes no promise
of leak freedom on that path.

The comparison follows a single temporary owner and checks distinct and
aliased receivers separately. It reuses the ordinary use restrictions for
methods that only observe the field or access its pointee. Non-empty
obligations at call sites still belong to the loan checker. A successful
comparison for a release method says only that the method transfers the
field. Checking that a caller consumes the returned owner is a separate
obligation. Unsupported operations and unproved cases are reported as
rejections. Array owners and the optional local owner rules have separate
checks.
