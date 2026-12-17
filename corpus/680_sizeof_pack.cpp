// `sizeof...(Ts)` in an instantiation is the number of elements of the
// pack, a constant: nothing is evaluated, like `sizeof(T)` (STN-18).

#include <cstddef>

// rules: STN-18
// expect: stone
template <class... Ts> std::size_t pack_size(const Ts&...) { return sizeof...(Ts); }

// rules: STN-18
// expect: stone
std::size_t three() { return pack_size(1, 2.0, 'c'); }

// rules: STN-18
// expect: stone
std::size_t none() { return pack_size(); }

// The pack of non-type parameters counts the same way.
// rules: STN-18, STN-65
// expect: stone
template <int... Ns> int count_values() { return static_cast<int>(sizeof...(Ns)); }

// rules: STN-18
// expect: stone
int two_values() { return count_values<4, 7>(); }

// Used with a fold, as a mean of the arguments.
// rules: STN-18
// expect: stone
template <class... Ts> double mean(Ts... xs) { return (0.0 + ... + xs) / static_cast<double>(sizeof...(xs)); }

// rules: STN-18
// expect: stone
double mean_of_three() { return mean(1.0, 2.0, 3.0); }

// The arguments of the pack are still evaluated at the call: an argument
// that calls a function that is not Stone makes the caller not Stone.
int global_count = 0;

// help: HLP-GLOBAL-1
// rules: STN-20
// expect: not-stone: side effect inside expression: ++ (only a local variable or value parameter of arithmetic type may change inside an expression; 'global_count' is not a local variable) [HLP-GLOBAL-1]
int bump() { return ++global_count; }

// rules: STN-5
// expect: not-stone: calls non-stone 'bump'
std::size_t count_with_call() { return pack_size(bump(), 2); }
