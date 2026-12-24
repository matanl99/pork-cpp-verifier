# Comparing scalar owner checks

Run the focused checks from the repository root.

```sh
ctest --test-dir build/release -R '^(owner_comparison|owner_effects|unique_owner|OwnerSlot\..*)$' --output-on-failure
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
Destruction must leave the field empty or released. An allocation can fail
before its result is assigned. A surviving object must have no released field on this edge. When construction fails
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

## Checking callers in the integration test

The separate test setting `PORK_TEST_OWNER_FLOW=1` lets Stone use the
experimental proof for a class rejected by the original check. This
setting changes verdicts and is intended only for regression tests.
The first integration covers one private pointer to an arithmetic value.

The checker evaluates the method with empty and full input slots to
determine which slots are occupied after a call. A swap gives each
operand the previous state of the other. A transfer empties the source.
Both operations invalidate outstanding loans on the modified objects.
A direct self-operation must preserve the slot in both entry states.

An ownership result must go to scalar delete directly or through a
single-use automatic pointer whose next statement deletes it. A discarded
result, repeated deletion, use after deletion or an array delete fails.
The test cases in `field_effects.cpp` include intentionally invalid calls.
Run them through the analyzer only.

Silver declines methods of classes admitted by the experimental proof.
Existing scalar owners continue to use their existing translation.
