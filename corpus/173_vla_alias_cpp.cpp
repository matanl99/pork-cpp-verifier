// GNU C++ godtar VLA som utvidgning; ett alias med en VLA-gräns utvärderar
// gränsen där det deklareras (STN-14).

// rules: STN-14
// expect: not-stone: local type alias 'Row' has a variable length array bound
unsigned declare_row(unsigned& count) {
  using Row = unsigned[1u + (++count % 4u)];
  return count;
}

// rules: STN-14
// expect: not-stone: in lambda 'f': local type alias 'Row' has a variable length array bound
unsigned in_lambda(unsigned& count) {
  auto f = [](unsigned& k) {
    using Row = unsigned[++k];
    return k;
  };
  return f(count);
}

// rules: STN-14
// expect: stone
unsigned fixed_row(unsigned& count) {
  using Row = unsigned[4];
  return count;
}

// A local variable length array: its size is decided at run time.
// rules: STN-14
// expect: not-stone: local variable 'row' of type unsigned int[count] is a variable length array (a compiler extension, not C++): its size is decided at run time; use std::vector, or std::array with a bound
unsigned local_row(unsigned count) {
  unsigned row[count];
  row[0] = count;
  return row[0];
}

// The bound with a side effect, as in the alias above.
// rules: STN-14
// expect: not-stone: local variable 'row' of type unsigned int[++count] is a variable length array
unsigned counted_row(unsigned count) {
  unsigned row[++count];
  row[0] = count;
  return row[0];
}

// A pointer to a variable length array is variably modified too.
// rules: STN-14
// expect: not-stone: is a variable length array
unsigned row_pointer(unsigned count, unsigned (&fixed)[4]) {
  unsigned (*rows)[count] = nullptr;
  return rows == nullptr ? fixed[0] : count;
}
