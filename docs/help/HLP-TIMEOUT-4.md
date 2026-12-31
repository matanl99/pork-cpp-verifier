# HLP-TIMEOUT-4: the timed-out proof contains floating-point arithmetic

**When you see it:**

- `not silver: prover failed: …; possible proof cost from the floating-point …
  Moving the arithmetic to a helper with a contract can make the caller's proof smaller (SLV-192)`

**Why:** Floating-point division or multiplication can be expensive in a
proof when both operands depend on the inputs. The locations identify
possible sources of cost. The timeout alone leaves the cause unknown.

**What to try.** Suppose a caller that scales two coordinates times out with
this expression.

```cpp
return {x * (speed / length), y * (speed / length)};
```

If the caller has already checked the required ranges, give each coordinate
calculation the same helper. Describe the result range the caller needs
and keep the caller's own postcondition.

```cpp
float scaled_part(float x, float length, float speed) {
  PORK_PRE(length > 0.001F && length <= 2.0e6F && x >= -length && x <= length &&
           speed >= 0.0F && speed <= 20.0F);
  PORK_POST(float r, r >= -2.0F * speed && r <= 2.0F * speed);
  return x * (speed / length);
}

// In the caller, after establishing the helper's preconditions.
return {scaled_part(x, length, speed), scaled_part(y, length, speed)};
```

Prove the helper and re-run the caller. The caller needs only the proved
guarantee, which can be cheaper to use than two copies of the arithmetic.

Write the contract in terms of the original inputs. If the guarantee is
about two endpoints, pass both endpoints and compute their difference
inside the helper. Reconstructing an endpoint from a rounded difference
can move it outside the bound by one unit in the last place.

See [One expensive operation per function](../provable_code.md#one-expensive-operation-per-function)
for the measurements and more examples, including where the proof cost moves.
