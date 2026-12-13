// STN-194: only compilers for Windows targets define _MSC_VER, and they all
// define _WIN32, so `defined(_MSC_VER)` beside `defined(_WIN32)` in a
// top-level disjunction changes nothing: the condition is one on the
// platform, which the compile command decides (STN-131).

#if defined(_MSC_VER) || defined(_WIN32)
using Ticket = unsigned long long;
#else
using Ticket = unsigned int;
#endif

// rules: STN-194
// expect: stone
int ticket_low(Ticket t) { return static_cast<int>(t & 0xffu); }

#if (defined _WIN32 || defined(__CYGWIN__) || defined ( _MSC_VER )) /* desk */
constexpr int kLane = 2;
#else
constexpr int kLane = 1;
#endif

// rules: STN-194
// expect: stone
int lane_of(int slot) { return slot % 4 + kLane; }

// Without _WIN32 beside it, _MSC_VER decides (STN-131).
#if defined(_MSC_VER) || defined(_WIN64)
constexpr int kStride = 8;
#else
constexpr int kStride = 4;
#endif

// rules: STN-131
// expect: not-stone: uses 'kStride', declared under a condition on _MSC_VER
int stride_for(int n) { return n * kStride; }

// A version test on _MSC_VER is a condition on the compiler.
#if _MSC_VER >= 1900 || defined(_WIN32)
constexpr int kWidth = 16;
#else
constexpr int kWidth = 12;
#endif

// rules: STN-131
// expect: not-stone: uses 'kWidth', declared under a condition on _MSC_VER
int width_for(int n) { return n + kWidth; }

// Another compiler macro in the same disjunction still counts.
#if defined(_MSC_VER) || defined(_WIN32) || defined(__clang__)
constexpr int kDepth = 3;
#else
constexpr int kDepth = 5;
#endif

// rules: STN-131
// expect: not-stone: uses 'kDepth', declared under a condition on __clang__
int depth_for(int n) { return n - kDepth; }
