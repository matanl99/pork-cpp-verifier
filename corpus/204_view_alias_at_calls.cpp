// Aliasregeln (G3, STN-62) för vyer som skickas med referens: en skrivning
// genom ett pekarfält i en parameter (`*x.storage = 1`) är en skrivning genom
// det parametern håller, och en kontextreferens i ett fält som är ett objekt
// (`struct HW { View w; }`) är dold som i objektet självt (STN-53). Två
// operander som kan hålla samma sak avvisas, också en kopia som delar pekaren.
// Hittat i en granskning (testsamlingen, false_stone_trusted_view_alias).

template <class T>
struct Box {
  int* storage;
};
using B = Box<int>;

// rules: STN-4, STN-62, STN-126
// expect: stone: assuming type Box; requires non-empty 'x.storage', 'y.storage'
int two_refs(B& x, B& y) {
  *x.storage = 1;
  *y.storage = 2;
  return *x.storage;
}

// rules: STN-62, STN-126
// expect: not-stone: loans: operands 'storage' and 'storage' of the call to 'two_refs' may be the same object
int call_refs_same(B& b) {
  return two_refs(b, b);
}

// rules: STN-62, STN-126
// expect: not-stone: loans: operands 'storage' and 'storage' of the call to 'two_refs' may be the same object
int call_copy_same(B& b) {
  B c = b;
  return two_refs(b, c);
}

// rules: STN-62, STN-126
// expect: not-stone: loans: operands 'a' and 'a' of the call to 'two_refs' may be the same object
int same_target() {
  int a = 0;
  B x{&a};
  B y{&a};
  return two_refs(x, y);
}

// Två parametrar kan hålla samma int: anroparen vet inte.
// rules: STN-62, STN-126
// expect: not-stone: loans: operands 'storage' and 'storage' of the call to 'two_refs' may be the same object
int two_params(B& x, B& y) {
  return two_refs(x, y);
}

struct HB {
  B b;
};

// rules: STN-4, STN-62, STN-126
// expect: stone: assuming type Box; requires non-empty 'x.b.storage', 'y.b.storage'
int hb2(HB& x, HB& y) {
  *x.b.storage = 1;
  *y.b.storage = 2;
  return *x.b.storage;
}

// rules: STN-62, STN-126
// expect: not-stone: loans: operands 'storage' and 'storage' of the call to 'hb2' may be the same object
int call_hb_same(HB& h) {
  return hb2(h, h);
}

template <class T>
class View {
 public:
  explicit View(int& r) : r_(r) {}
  // rules: STN-53
  // expect: stone: assuming type View
  void set(int v) { r_ = v; }
  // rules: STN-53
  // expect: stone: assuming type View
  int get() const { return r_; }

 private:
  int& r_;
};
using W = View<int>;
struct HW {
  W w;
};

// rules: STN-4, STN-53
// expect: stone: assuming type View
int hw2(HW& x, HW& y) {
  x.w.set(1);
  y.w.set(2);
  return x.w.get();
}

// rules: STN-53, STN-126
// expect: not-stone: operands 'h' and 'h' of the call to 'hw2' may be the same object and one is changed
int call_hw_same(HW& h) {
  return hw2(h, h);
}

// rules: STN-53, STN-126
// expect: not-stone: argument 'c' may refer to the same object as reference field 'View<int>::r_' of 'h'
int call_hw_copy(HW& h) {
  HW c = h;
  return hw2(h, c);
}

// Skrivning genom det *this håller i en egen operator=, sedan läsning av
// argumentet: med w.data och t över samma ints blir `last` 7 (G3).
#include <span>
struct Writes {
  std::span<int> data;
  int last = 0;
  // rules: STN-72
  // expect: stone: assuming
  Writes& operator=(const Writes& o) {
    if (!data.empty() && !o.data.empty()) {
      data[0] = 7;
      last = o.data[0];
    }
    return *this;
  }
};

// rules: STN-62, STN-126
// expect: not-stone: loans: operands 'what 'w' holds[*]' and 't[*]' of the call to 'Writes::operator=' may be the same object
int own_assign(Writes& w, std::span<int> t) {
  w = Writes{t};
  return w.last;
}

// --- Godkänns ---

// rules: STN-62, STN-126
// expect: stone: assuming type Box
int distinct_locals() {
  int a = 0;
  int b = 0;
  B x{&a};
  B y{&b};
  return two_refs(x, y);
}
