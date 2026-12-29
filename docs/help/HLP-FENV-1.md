# HLP-FENV-1: the floating-point environment (`<cfenv>`)

**When you see it:**

- `not-stone: calls 'feclearexcept' with no definition in the analysed sources`

The same for `fetestexcept`, `feraiseexcept`, `fegetround`, `fesetround`, `fegetenv`,
`fesetenv`, `feholdexcept`, `feupdateenv` and the exception flag functions.

**Why:** the floating-point environment is hidden state of the calling thread: the
exception flags and the rounding mode. Every floating-point operation can set a flag,
in this function or in any function it calls, so a flag test reads what all of them did.
A changed rounding mode changes every later operation, also in callers that never asked
for it. Both effects cross function boundaries, and Stone does not report them. They
also need the compiler's help. In C, a program that tests the flags or changes the modes
while `#pragma STDC FENV_ACCESS` is off has undefined behavior (C 7.6.1/2). In C++ it is
implementation-defined whether the pragma is supported, and so whether these functions
work at all ([cfenv.syn]). GCC ignores the pragma. Without it (or Clang's
`-ffp-model=strict`, GCC's `-frounding-math`), the compilers may fold, move or drop the
operation between `feclearexcept` and `fetestexcept`. Stone leaves these functions untrusted.

**Instead:** ask the values. Check the operands before the operation, or the result after
it:

```cpp
// before
std::feclearexcept(FE_ALL_EXCEPT);
const double r = a / b;
bool failed = std::fetestexcept(FE_OVERFLOW | FE_DIVBYZERO) != 0;

// after
bool ratio_failed(double a, double b) { return b == 0.0 || !std::isfinite(a / b); }
```

`std::isfinite`, `std::isinf` and `std::isnan` tell an infinite or NaN result apart.
For a rounding mode other than to-nearest, round the result yourself (`std::floor`,
`std::ceil`, `std::trunc`, `std::nearbyint` in the default mode) rather than change the
mode.

**Not a fix:** trusting the functions in a trust file. The call then passes, but the
flags are still shared by everything the function calls, and the pragma is still
missing.

**Read more:** STN-23 (transitive Stone) in `spec/1_stone.txt`.
