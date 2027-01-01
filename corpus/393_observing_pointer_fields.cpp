// std-trust: builtin
//
// STN-172: ett observerande pekarfält `const T*` i en egen klass, ett
// lån som kan vara null, i ett rent dataaggregat och i en klass med metoder.

#include <memory>
#include <vector>

struct Sprite {
  int frames = 1;
};

class Port {
 public:
  virtual ~Port() = default;
  virtual void notify() = 0;
};

class Drawable {
 public:
  // rules: STN-172
  // expect: stone
  Drawable() = default;
  // rules: STN-172
  // expect: stone
  explicit Drawable(const Sprite* s) : sprite(s) {}
  // rules: STN-172
  // expect: stone
  void Set(const Sprite* s) { sprite = s; }
  // rules: STN-172
  // expect: stone
  int Frames() const { return sprite != nullptr ? sprite->frames : 0; }
  // rules: STN-172
  // expect: not-stone: loans: dereferences a pointer, which may be null
  int Unchecked() const { return sprite->frames; }
  // rules: STN-172, STN-54
  // expect: not-stone: loans: dereferences a pointer, which may be null
  int AfterPort(Port& p) {
    if (sprite == nullptr) return 0;
    p.notify();
    return sprite->frames;
  }
  // rules: STN-172
  // expect: not-stone: loans: dereferences a pointer, which may be null
  int AfterSet() {
    if (sprite == nullptr) return 0;
    Set(nullptr);
    return sprite->frames;
  }
  // Tilldelning av något som inte är null.
  // rules: STN-172
  // expect: stone
  int Assigned(const Sprite& s) {
    sprite = &s;
    return sprite->frames;
  }
  // rules: STN-172
  // expect: stone
  int Grow(Sprite& s) {
    s.frames = s.frames + 1;
    return Frames();
  }

 private:
  const Sprite* sprite = nullptr;
};

// Ett anrop utan sammanfattning kan skriva fältet.
void touch(Drawable& d);
class Touched {
 public:
  // rules: STN-172
  // expect: not-stone: loans: dereferences a pointer, which may be null
  int Use(Drawable& d) {
    if (sprite == nullptr) return 0;
    touch(d);
    other(*this);
    return sprite->frames;
  }
  static void other(Touched& t);

 private:
  const Sprite* sprite = nullptr;
};

// rules: STN-172
// expect: stone
int use_local() {
  Sprite s;
  Drawable d(&s);
  return d.Frames();
}

// rules: STN-172
// expect: not-stone: loans: may store a loan of 's[*]', which does not outlive the function
void stored_in_this(Drawable& d) {
  const auto s = std::make_unique<Sprite>();
  d.Set(s.get());
}

// rules: STN-172
// expect: not-stone: loans: returns a loan of 's[*]', which does not outlive the function
Drawable escaped() {
  const auto s = std::make_unique<Sprite>();
  return Drawable(s.get());
}

// rules: STN-172
// expect: not-stone: loans: returns a loan of 's[*]', which does not outlive the function
Drawable copied() {
  const auto s = std::make_unique<Sprite>();
  Drawable a;
  a.Set(s.get());
  const Drawable b = a;
  return b;
}

// rules: STN-172
// expect: not-stone: loans: 'd' borrows 's[*]', which goes out of scope at line 125 while 'd' is used at line 126
int after_free() {
  Drawable d;
  {
    const auto s = std::make_unique<Sprite>();
    d.Set(s.get());
  }
  return d.Frames();
}

// rules: STN-172
// expect: not-stone: loans: may store a loan of 's[*]', which does not outlive the function
void into_vector(std::vector<Drawable>& v) {
  const auto s = std::make_unique<Sprite>();
  v.push_back(Drawable(s.get()));
}

// Ett lån i objektet och samma objekt som skrivbar parameter.
// rules: STN-172
// expect: not-stone: loans: operands 's' and 's' of the call to 'Drawable::Grow' may be the same object and one is changed
int alias() {
  Sprite s;
  Drawable d(&s);
  return d.Grow(s);
}

struct Derived : Drawable {
  int k = 0;
};
// rules: STN-172
// expect: not-stone: loans: may store a loan of 's[*]', which does not outlive the function
void through_base(Derived& d) {
  const auto s = std::make_unique<Sprite>();
  d.Set(s.get());
}

// const T* const från en referens eller this: aldrig null.
class Fixed {
 public:
  // rules: STN-172
  // expect: stone
  explicit Fixed(const Sprite& s) : sprite(&s) {}
  // rules: STN-172
  // expect: stone
  int Frames() const { return sprite->frames; }

 private:
  const Sprite* const sprite;
};

// En konstruktor som kan ge null: inte längre aldrig null.
class MaybeFixed {
 public:
  // rules: STN-172
  // expect: stone
  explicit MaybeFixed(const Sprite* s) : sprite(s) {}
  // rules: STN-172
  // expect: not-stone: loans: dereferences a pointer, which may be null
  int Frames() const { return sprite->frames; }

 private:
  const Sprite* const sprite;
};

// Ett rent dataaggregat.
struct Ref {
  const int* p;
  int n;
};

// rules: STN-172
// expect: stone
int sum(const Ref& r) { return r.p != nullptr ? *r.p + r.n : r.n; }

// rules: STN-172
// expect: not-stone: loans: dereferences a pointer, which may be null
int sum_unchecked(const Ref& r) { return *r.p + r.n; }

// rules: STN-172
// expect: not-stone: loans: dereferences a pointer, which may be null
int reset_then_read(Ref r, int y) {
  if (r.p != nullptr) {
    r.p = nullptr;
    return *r.p;
  }
  return y;
}

// rules: STN-172
// expect: stone
int copy_tested(const Ref& r) {
  const Ref c = r;
  return c.p != nullptr ? *c.p : 0;
}

// rules: STN-172
// expect: not-stone: loans: returns a loan of 'x[*]', which does not outlive the function
Ref dangling() {
  const auto x = std::make_unique<int>(1);
  return Ref{x.get(), 0};
}

// rules: STN-172, STN-92
// expect: not-stone: loans: may store a loan of 'x', which does not outlive the function
void stored(std::vector<Ref>& out) {
  const int x = 1;
  out.push_back(Ref{&x, 0});
}

// rules: STN-172
// expect: not-stone: loans: 'r' borrows 'x[*]', which goes out of scope at line 235 while 'r' is used at line 236
int ref_after_free() {
  Ref r{nullptr, 0};
  {
    const auto x = std::make_unique<int>(1);
    r.p = x.get();
  }
  return r.p != nullptr ? *r.p : 0;
}

// Grafer.
struct CycB;
struct CycA {
  const CycB* b;
};
struct CycB {
  const CycA* a;
};
// rules: STN-172
// expect: not-stone: parameter 'x' has type const CycA & (field 'b' of CycA has type const CycB * (CycB reaches CycA: a link in a graph, not a loan, STN-172); STN-267: reads field 'b')
int cycle(const CycA& x) { return x.b != nullptr ? 1 : 0; }

struct Node {
  const Node* parent;
  int v;
};
// rules: STN-172
// expect: not-stone: parameter 'n' has type const Node & (field 'parent' of Node has type const Node * (Node reaches Node: a link in a graph, not a loan, STN-172); STN-267: reads field 'parent')
int parent_value(const Node& n) { return n.parent != nullptr ? n.parent->v : n.v; }

// Muterbart mål: observerande också, läsning genom const går bra.
struct Mut {
  int* p;
};
// rules: STN-172
// expect: stone
int read_mut(const Mut& m) { return m.p != nullptr ? *m.p : 0; }

struct Raw {
  const void* p;
};
// rules: STN-172
// expect: not-stone: parameter 'r' has type const Raw & (field 'p' of Raw has type const void *; STN-267: reads field 'p')
bool raw_set(const Raw& r) { return r.p != nullptr; }

// Ett delete av fältet i klassen.
class Deleter {
 public:
  // rules: STN-172, STN-106
  // expect: not-stone: member of non-object type Deleter (field 'p' of Deleter has type const int * (the class deletes it))
  ~Deleter() { delete p; }
  // rules: STN-172, STN-106
  // expect: not-stone: member of non-object type Deleter
  int Get() const { return p != nullptr ? *p : 0; }

 private:
  const int* p = nullptr;
};

// Null genom en annan väg till samma objekt. Metoden
// ser inte att poke() nollställer fältet, men ingen anropare kan låta
// h.d och objektet vara samma (STN-53).
struct Frames { int frames; };
class Drawn;
struct Poker {
  Drawn& d;
  void poke();
};
class Drawn {
 public:
  // rules: STN-172
  // expect: stone
  void Set(const Frames* s) { f = s; }
  // rules: STN-172
  // expect: stone
  int Use(Poker& h) {
    if (f != nullptr) {
      h.poke();
      return f->frames;
    }
    return 0;
  }

 private:
  const Frames* f = nullptr;
};
// rules: STN-172, STN-53
// expect: stone
void Poker::poke() { d.Set(nullptr); }

// rules: STN-172, STN-53
// expect: not-stone: argument 'd' may refer to the same object as reference field 'Poker::d' of 'h'
int pass_both(Drawn& d, Poker& h) { return d.Use(h); }

// rules: STN-172, STN-53
// expect: not-stone: argument 'd' may refer to the same object as reference field 'Poker::d' of 'h'
int aliased() {
  Drawn d;
  Frames s{1};
  d.Set(&s);
  Poker h{d};
  return d.Use(h);
}

// Ett aggregat kan få nullptr: fältet är aldrig "never null".
struct FixedAgg {
  const int* const p;
};
// rules: STN-172
// expect: not-stone: loans: dereferences a pointer, which may be null
int fixed_value(const FixedAgg& a) { return *a.p; }

// Mallar prövas per instans; en graf genom en instans underkänns.
template <class T>
struct Link {
  const T* t;
  // rules: STN-172
  // expect: Link<GraphNode>::linked: not-stone: member of non-object type Link<GraphNode> (field 't' of Link<GraphNode> has type const GraphNode * (GraphNode reaches Link<GraphNode>: a link in a graph, not a loan, STN-172))
  // expect: Link<int>::linked: stone
  int linked() const { return t != nullptr ? 1 : 0; }
};
struct GraphNode {
  Link<GraphNode> next;
};
// rules: STN-172
// expect: not-stone: parameter 'n' has type const GraphNode & (field 'next' of GraphNode has type Link<GraphNode>
int node_linked(const GraphNode& n) { return n.next.linked(); }
// rules: STN-172
// expect: stone
int int_linked(const Link<int>& l) { return l.linked(); }
