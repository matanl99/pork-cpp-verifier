// STN-94: a static const member declared in its class without a value
// and defined with its value in one .cpp. The definition is compared, not
// the declaration: a function before the definition in that unit sees the
// same constant as one after it, and a unit that only declares it has no
// definition to differ.
#pragma once

struct Panel {
  static const unsigned LIMIT;
  unsigned twice() const;
};

// rules: STN-94
// expect: stone
inline unsigned limit_plus(unsigned k) { return Panel::LIMIT + k; }

// A constant with its value in the header, different per unit: still an
// ODR break.
#ifdef WIDE_PANEL
constexpr unsigned kColumns = 8;
#else
constexpr unsigned kColumns = 2;
#endif
// rules: STN-94
// expect: not-stone: uses 'kColumns', defined differently in the translation units
inline unsigned columns() { return kColumns; }
