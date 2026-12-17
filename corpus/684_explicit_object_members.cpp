// STN-7: a member function with an explicit object parameter (C++23
// deducing this) is checked as a free function whose first parameter is the
// object. A call passes the object as that argument, so the loan model sees
// aliasing, loans the call ends and references returned into it, as for any
// other argument. A template `this const auto& self` is checked per instance,
// with self of the class the call is made on: static polymorphism without a
// cast to the derived class.
// std-trust: builtin

#include <algorithm>
#include <vector>

struct Shape {
  // rules: STN-7
  // expect: stone
  int area_plus_one(this const auto& self) { return self.area() + 1; }

  // rules: STN-7
  // expect: stone
  void grow(this auto& self) { self.side += 1; }
};

struct Square : Shape {
  int side = 2;
  // rules: STN-7
  // expect: stone
  int area() const { return side * side; }
};

// rules: STN-7
// expect: stone
int square_area_plus_one() {
  Square s;
  return s.area_plus_one();
}

// rules: STN-7
// expect: stone
int grown_side() {
  Square s;
  s.grow();
  s.grow();
  return s.side;
}

// One accessor for const and non-const objects.
struct Shelf {
  std::vector<int> books;
  // rules: STN-7
  // expect: stone: assuming
  auto& last(this auto& self) { return self.books.back(); }
};

// rules: STN-7
// expect: stone: assuming
int read_last(const Shelf& shelf) { return shelf.last(); }

// rules: STN-7
// expect: stone: assuming
void set_last(Shelf& shelf) { shelf.last() = 7; }

// rules: STN-7
// expect: not-stone: returns a reference to 'shelf', which does not outlive the call
int& last_of_local() {
  Shelf shelf{{1, 2}};
  return shelf.last();
}

struct Tally {
  int value = 0;
  // rules: STN-7
  // expect: stone
  void absorb(this Tally& self, const Tally& other) { self.value += other.value; }
  // rules: STN-7
  // expect: stone
  int& operator[](this Tally& self, int) { return self.value; }
  // A copy of the object: writing it changes no caller.
  // rules: STN-7
  // expect: stone
  int reset_copy(this Tally copy) {
    copy.value = 0;
    return copy.value;
  }
};

// rules: STN-7
// expect: not-stone: loans: operands 't' and 't' of the call to 'Tally::absorb' may be the same object
void absorb_itself(Tally& t) { t.absorb(t); }

// rules: STN-7
// expect: stone
int through_operator(Tally& t) {
  t[0] = 3;
  return t.value + t.reset_copy();
}

struct Leak {
  int n = 0;
  // rules: STN-7
  // expect: not-stone: returns a reference to 'copy', which does not outlive the call
  int& field_of_copy(this Leak copy) { return copy.n; }
};

struct Stack {
  std::vector<int> items;
  // rules: STN-7
  // expect: stone: assuming
  void push(this Stack& self, int k) { self.items.push_back(k); }
  // rules: STN-7
  // expect: stone: assuming
  const std::vector<int>& all(this const Stack& self) { return self.items; }
};

// A push may move the elements: a reference into them does not survive it.
// rules: STN-7
// expect: not-stone: loans: changes 's.items' while 'first' borrows
int keep_over_push(Stack& s) {
  const int& first = s.all().front();
  s.push(2);
  return first;
}

// The operator is a comparator as any other: <= is no strict weak order.
struct Rank {
  int r = 0;
  // rules: STN-7
  // expect: stone
  bool operator<(this const Rank& a, const Rank& b) { return a.r <= b.r; }
};

// rules: STN-7, STN-177
// expect: not-stone: which is not a strict weak ordering
void sort_ranks(std::vector<Rank>& v) { std::sort(v.begin(), v.end()); }

// The same in the pattern before C++23: the cast of *this holds under the
// closed-world assumption that every OldShape<OldSquare> is an OldSquare
// (689_crtp_closed_world.cpp).
template <class D> struct OldShape {
  // rules: STN-7
  // expect: stone: assuming every OldShape<OldSquare> is a OldSquare (CRTP)
  int area_plus_one() const { return static_cast<const D&>(*this).area() + 1; }
};

struct OldSquare : OldShape<OldSquare> {
  int side = 2;
  // rules: STN-7
  // expect: stone
  int area() const { return side * side; }
};

// rules: STN-7
// expect: stone: assuming every OldShape<OldSquare> is a OldSquare (CRTP)
int old_square_area_plus_one() {
  OldSquare s;
  return s.area_plus_one();
}
