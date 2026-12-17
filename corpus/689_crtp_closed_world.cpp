// STN-7: the curiously recurring template pattern. A member function of a
// base B = Base<D> may cast *this to D (`static_cast<const D&>(*this)`,
// `static_cast<D*>(this)`) when D is a type argument of B and derives from it.
// The cast is defined only when the object is a D ([expr.static.cast]/2), so
// it holds under a closed world, shown as the assumption `every B is a D
// (CRTP)`: in the analysed sources, in every translation unit, no other class
// derives from B, no B is made on its own (a variable, a field, a parameter,
// a result, a temporary, a new-expression, an element of a container), and
// B's constructors and destructor, which run while there is no D, use *this
// only for its fields. Any of these rejects the function that casts.
// std-trust: builtin

#include <vector>

// A CRTP base with one derived class: the cast holds.
template <class D> struct Counter {
  // rules: STN-7
  // expect: stone: assuming every Counter<Clicks> is a Clicks (CRTP)
  int doubled() const { return 2 * static_cast<const D&>(*this).count(); }
  // rules: STN-7
  // expect: stone: assuming every Counter<Clicks> is a Clicks (CRTP)
  void bump() { static_cast<D*>(this)->add(1); }
  int calls = 0;
};

struct Clicks : Counter<Clicks> {
  int n = 0;
  // rules: STN-7
  // expect: stone
  int count() const { return n; }
  // rules: STN-7
  // expect: stone
  void add(int k) { n += k; }
};

// A class derived from D is still a D.
struct LoudClicks : Clicks {
  int volume = 3;
};

// rules: STN-7
// expect: stone: assuming every Counter<Clicks> is a Clicks (CRTP)
int clicks_twice() {
  Clicks c;
  c.bump();
  LoudClicks l;
  l.bump();
  return c.doubled() + l.doubled();
}

// An aggregate D with its base given in the list.
template <class D> struct Labelled {
  // rules: STN-7
  // expect: stone: assuming every Labelled<Tag> is a Tag (CRTP)
  int code() const { return static_cast<const D&>(*this).id + 100; }
};
struct Tag : Labelled<Tag> {
  int id = 0;
};

// rules: STN-7
// expect: stone: assuming every Labelled<Tag> is a Tag (CRTP)
int tag_code() {
  Tag t{{}, 5};
  return t.code();
}

// Another class derives from the base: its object is no Fake's D.
template <class D> struct Sized {
  // help: HLP-CRTP-1
  // rules: STN-7
  // expect: not-stone: casts *this to its derived class (every Sized<Box> is a Box (CRTP)), but 'Fake' derives from it
  int size() const { return static_cast<const D&>(*this).width; }
};
struct Box : Sized<Box> {
  int width = 2;
};
struct Fake : Sized<Box> {
  int other = 0;
};

// rules: STN-7
// expect: not-stone: calls non-stone
int box_size() {
  Box b;
  return b.size();
}

// A base of its own: no D around it.
template <class D> struct Named {
  // rules: STN-7
  // expect: not-stone: casts *this to its derived class (every Named<Person> is a Person (CRTP)), but 'lone' is a Named<Person> of its own
  int length() const { return static_cast<const D&>(*this).letters; }
};
struct Person : Named<Person> {
  int letters = 4;
};

// rules: STN-7
// expect: not-stone: calls non-stone
int lone_length() {
  Named<Person> lone;
  return lone.length();
}

// A copy of the base slices the D off.
template <class D> struct Priced {
  // rules: STN-7
  // expect: not-stone: casts *this to its derived class (every Priced<Book> is a Book (CRTP)), but 'base' is a Priced<Book> of its own
  int price() const { return static_cast<const D&>(*this).cents; }
};
struct Book : Priced<Book> {
  int cents = 999;
};

// rules: STN-7
// expect: not-stone: calls non-stone
int sliced_price(const Book& b) {
  Priced<Book> base = b;
  return base.price();
}

// Elements of a container are bases of their own.
template <class D> struct Weighed {
  // rules: STN-7
  // expect: not-stone: casts *this to its derived class (every Weighed<Parcel> is a Parcel (CRTP)), but
  int weight() const { return static_cast<const D&>(*this).grams; }
};
struct Parcel : Weighed<Parcel> {
  int grams = 10;
};

// rules: STN-7
// expect: not-stone: calls non-stone
int parcel_weight() {
  Parcel p;
  return p.weight();
}

// rules: STN-7
// expect: stone: assuming
void stack_bases() {
  std::vector<Weighed<Parcel>> v;
  v.emplace_back();
}

// The base's constructor runs before the D exists.
template <class D> struct Cached {
  int cache = 0;
  // rules: STN-7
  // expect: not-stone: calls non-stone
  Cached() { cache = twice(); }
  // rules: STN-7
  // expect: not-stone: casts *this to its derived class (every Cached<Sum> is a Sum (CRTP)), but its constructor uses *this for more than its fields
  int twice() const { return 2 * static_cast<const D&>(*this).total; }
};
struct Sum : Cached<Sum> {
  int total = 1;
};

// rules: STN-7
// expect: not-stone: calls non-stone
int cached_sum() {
  Sum s;
  return s.cache;
}

// A cast to a class that is no type argument of the base is no CRTP.
struct Animal {
  int legs() const;
};
struct Dog : Animal {
  int count = 4;
};
// help: HLP-CRTP-1
// rules: STN-7
// expect: not-stone: unsupported cast: BaseToDerived of *this (a derived class through its base, as in CRTP)
int Animal::legs() const { return static_cast<const Dog&>(*this).count; }
