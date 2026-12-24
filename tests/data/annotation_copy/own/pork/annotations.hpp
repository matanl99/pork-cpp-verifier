// A project's own file with the name of pork's annotation header: what
// the analysis sees and what the compiler builds differ.
#pragma once
#ifdef PORK_ANALYSIS
inline int first(const int* p) { return p == nullptr ? 0 : 1; }
#else
inline int first(const int* p) { return *p; }
#endif
