// STN-106: new does not retain the loans of its initializer.
#include <span>
#include <cstddef>
#include <string>
#include <string_view>
#include <utility>

struct Name { std::string_view text; };

class NameBox {
  Name* p;
 public:
  // rules: STN-106
  // expect: not-stone: can carry a loan
  explicit NameBox(const std::string& x) : p(new Name{x}) {}
  // rules: STN-106
  // expect: not-stone: can carry a loan
  ~NameBox() { delete p; }
  NameBox(const NameBox&) = delete;
  NameBox& operator=(const NameBox&) = delete;
  // rules: STN-106
  // expect: not-stone: can carry a loan
  NameBox(NameBox&& o) noexcept : p(std::exchange(o.p, nullptr)) {}
  // rules: STN-106
  // expect: not-stone: can carry a loan
  char first() const { return p->text.front(); }
};

// The box views a local string that dies when the function returns.
// rules: STN-106
// expect: not-stone: can carry a loan
NameBox dangling() {
  const std::string t = "a long enough string to live on the heap";
  return NameBox(t);
}

// rules: STN-106
// expect: not-stone: can carry a loan
char after_return() {
  NameBox b = dangling();
  return b.first();
}

// The viewed string reallocates while the box still views it.
// rules: STN-106
// expect: not-stone: can carry a loan
char after_growth() {
  std::string s = "a string that is too long for the small buffer";
  NameBox b(s);
  s += " and a much longer tail that makes the string reallocate";
  return b.first();
}

struct Slice { std::span<const int> items; };
class SliceBox {
  Slice* p;
public:
  // rules: STN-106
  // expect: not-stone: can carry a loan
  explicit SliceBox(std::span<const int> s) : p(new Slice{s}) {}
  // rules: STN-106
  // expect: not-stone: can carry a loan
  ~SliceBox() { delete p; }
  SliceBox(const SliceBox&) = delete;
  SliceBox& operator=(const SliceBox&) = delete;
};

struct Pointer { const int* item; };
class PointerBox {
  Pointer* p;
public:
  // rules: STN-106
  // expect: not-stone: can carry a loan
  explicit PointerBox(const int& v) : p(new Pointer{&v}) {}
  // rules: STN-106
  // expect: not-stone: can carry a loan
  ~PointerBox() { delete p; }
  PointerBox(const PointerBox&) = delete;
  PointerBox& operator=(const PointerBox&) = delete;
};

struct Reference { const int& item; };
class ReferenceBox {
  Reference* p;
public:
  // rules: STN-106
  // expect: not-stone: can carry a loan
  explicit ReferenceBox(const int& v) : p(new Reference{v}) {}
  // rules: STN-106
  // expect: not-stone: can carry a loan
  ~ReferenceBox() { delete p; }
  ReferenceBox(const ReferenceBox&) = delete;
  ReferenceBox& operator=(const ReferenceBox&) = delete;
};

struct Nested { Name inner; };
class NestedBox {
  Nested* p;
public:
  // rules: STN-106
  // expect: not-stone: can carry a loan
  explicit NestedBox(const std::string& s) : p(new Nested{Name{s}}) {}
  // rules: STN-106
  // expect: not-stone: can carry a loan
  ~NestedBox() { delete p; }
  NestedBox(const NestedBox&) = delete;
  NestedBox& operator=(const NestedBox&) = delete;
};

struct Item { int value; };
class ItemBox {
  Item* p;
public:
  // rules: STN-106
  // expect: stone: assuming
  explicit ItemBox(int v) : p(new Item{v}) {}
  // rules: STN-106
  // expect: stone: assuming
  ~ItemBox() { delete p; }
  ItemBox(const ItemBox&) = delete;
  ItemBox& operator=(const ItemBox&) = delete;
};
