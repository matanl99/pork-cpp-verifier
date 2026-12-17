// `sizeof...(Ts)` is translated as its value (SLV-2): the division below
// is proved free of division by zero because the count is 3.
// pork-args: --silver

// rules: SLV-2, SLV-6
// expect: silver
template <class... Ts> int per_element(int total, Ts...) { return total / static_cast<int>(sizeof...(Ts)); }

// rules: SLV-2, SLV-6
// expect: silver
int share(int total) { return per_element(total, 'a', 'b', 'c'); }

// With an empty pack the count is 0 and the division is by zero.
// rules: SLV-2, SLV-6
// expect: stone: not silver (error): division by zero
template <class... Ts> int per_element_any(int total, Ts...) { return total / static_cast<int>(sizeof...(Ts)); }

// rules: SLV-2, SLV-6
// expect: stone: not silver (error): division by zero
int share_none(int total) { return per_element_any(total); }
