// pork-args: --silver
//
// SLV-236: std::complex as its two parts, with the floating-point checks
// on each part.

// std-trust: builtin
#include <complex>

using cplx = std::complex<double>;

// Any finite parts: the product of two large values overflows (cbmc
// names the overflow, esbmc the NaN of inf - inf after it).
// rules: SLV-236
// expect: stone: not silver (error)
cplx square(cplx z) { return z * z; }

// rules: SLV-236
// expect: silver: assuming
cplx square_small(cplx z) {
  if (z.real() > 1e6 || z.real() < -1e6 || z.imag() > 1e6 || z.imag() < -1e6) return cplx(0.0, 0.0);
  return z * z;
}

// rules: SLV-236
// expect: stone: not silver (error): arithmetic overflow on floating-point addition
cplx sum(const cplx& a, const cplx& b) { return a + b; }

// rules: SLV-236
// expect: silver: assuming
cplx mirrored(cplx z) { return std::conj(-z); }

// rules: SLV-236
// expect: silver: assuming
bool on_real_axis(std::complex<float> z) { return z == std::complex<float>(z.real(), 0.0f); }

// A constant and the compound assignments.
// rules: SLV-236
// expect: silver: assuming
double rotate(double r) {
  if (r > 1e6 || r < -1e6) return 0.0;
  const cplx unit(0.0, 1.0);
  cplx z(r);
  z *= unit;
  z += 1.0;
  z.imag(z.imag() - r);
  return std::norm(z) + z.real();
}

// The parts as divisors: the real part may be zero.
// rules: SLV-236
// expect: stone: not silver (error): division by zero
int per_real(cplx z) {
  if (z.real() > 1e6 || z.real() < -1e6) return 0;
  return 100 / static_cast<int>(z.real());
}

struct Signal {
  cplx sample;
  double gain;
};

// A complex field of an input is finite too.
// rules: SLV-236
// expect: silver: assuming
double strength(const Signal& s) {
  if (s.gain > 1.0 || s.gain < -1.0) return 0.0;
  return s.gain * std::real(s.sample);
}

// norm itself squares the parts: it overflows for large parts.
// rules: SLV-236
// expect: stone: not silver (error)
bool loud(const Signal& s) { return std::norm(s.sample) > 1e6; }

// rules: SLV-236
// expect: stone: not silver (not supported yet): Silver does not handle std::complex operator/
cplx ratio(cplx a, cplx b) { return a / b; }
