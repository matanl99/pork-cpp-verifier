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
