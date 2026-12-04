// Ingår bara under __clang__ (CF4): deklarationerna här står i gruppen.
// rules: STN-131
// expect: not-stone: is written in code under a condition on __clang__
inline int width() { return 4; }
constexpr int kW = 4;
