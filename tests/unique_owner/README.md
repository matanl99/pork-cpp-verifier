# Scalar owner checks

Run the focused checks from the repository root.

```sh
ctest --test-dir build/release -R '^(owner_methods|owner_effects|unique_owner|OwnerSlot\..*)$' --output-on-failure
```

See [the loan model](../../docs/stone_model.md#owning-fields-and-method-proofs)
for the invariant and the limits of the method proof.

The checker evaluates the method with empty and full input slots to
determine which slots are occupied after a call. A swap gives each
operand the previous state of the other. A transfer empties the source.
Both operations invalidate outstanding loans on the modified objects.
A direct self-operation must preserve the slot in both entry states.

An ownership result may go to a matching `std::unique_ptr` by direct
construction or reset. It may also go to scalar delete directly or through
a single-use automatic pointer whose next statement deletes it. A discarded
result, repeated deletion, use after deletion or an array delete fails.
The test cases in `field_effects.cpp` include intentionally invalid calls.
Run them through the analyzer only.

Silver checks separately whether the method can be translated.
The integration test covers the supported protocols through Gold.
