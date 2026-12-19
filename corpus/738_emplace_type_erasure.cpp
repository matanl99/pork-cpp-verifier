// STN-89: an element that std::vector::emplace_back constructs with a
// constructor template. The scan of emplace_back's instantiated body tells
// which specialization runs; its summary says which parts it may leave empty.
// Destructors the body reaches (a virtual one in the erased interface) build
// no element. A template that may leave the pointer empty, or a choice of
// constructor that does, still makes the element "may be empty".
// std-trust: builtin
#include <memory>
#include <vector>

struct Erased {
  // rules: STN-89
  // expect: stone
  virtual ~Erased() {}
  virtual int value() const = 0;
  virtual std::unique_ptr<Erased> clone() const = 0;
};

template <typename T>
struct Held : Erased {
  // rules: STN-89
  // expect: stone
  explicit Held(const T& v) : object{v} {}
  // rules: STN-89
  // expect: stone
  int value() const override { return object.v; }
  // rules: STN-89
  // expect: stone: assuming dispatch Erased::~Erased
  std::unique_ptr<Erased> clone() const override { return std::make_unique<Held>(*this); }
  T object;
};

struct Count { int v; };
struct Label { int v; };

// A type-erased value: the template constructor always fills `inner`, a
// copy of a moved-from one stays empty.
struct Any {
  template <typename T>
  // rules: STN-89
  // expect: stone: assuming dispatch Erased::~Erased
  Any(const T& x) : inner{std::make_unique<Held<T>>(x)} {}
  // rules: STN-89
  // expect: stone: assuming dispatch Erased::clone
  Any(const Any& other) {
    if (other.inner) inner = other.inner->clone();
  }
  // rules: STN-89
  // expect: stone: assuming dispatch Erased::~Erased
  Any(Any&&) = default;
  std::unique_ptr<Erased> inner;
};

// The template may leave `inner` empty.
struct Partial {
  template <typename T>
  // rules: STN-89
  // expect: stone: assuming dispatch Erased::~Erased
  Partial(const T& x) {
    if (x.v > 0) inner = std::make_unique<Held<T>>(x);
  }
  // rules: STN-89
  // expect: stone: assuming dispatch Erased::clone
  Partial(const Partial& other) {
    if (other.inner) inner = other.inner->clone();
  }
  // rules: STN-89
  // expect: stone: assuming dispatch Erased::~Erased
  Partial(Partial&&) = default;
  std::unique_ptr<Erased> inner;
};

// Count picks the plain constructor, which fills `inner`; any other type
// picks the template, which does not.
struct Chosen {
  // rules: STN-89
  // expect: stone: assuming dispatch Erased::~Erased
  Chosen(const Count& c) : inner{std::make_unique<Held<Count>>(c)} {}
  template <typename T>
  // rules: STN-89
  // expect: stone: assuming dispatch Erased::~Erased
  Chosen(const T&) {}
  // rules: STN-89
  // expect: stone: assuming dispatch Erased::clone
  Chosen(const Chosen& other) {
    if (other.inner) inner = other.inner->clone();
  }
  // rules: STN-89
  // expect: stone: assuming dispatch Erased::~Erased
  Chosen(Chosen&&) = default;
  std::unique_ptr<Erased> inner;
};

// rules: STN-89
// expect: stone: assuming dispatch Erased::value
int read_any(const Any& a) { return a.inner->value(); }

// rules: STN-89
// expect: stone: assuming dispatch Erased::value
int read_partial(const Partial& p) { return p.inner->value(); }

// rules: STN-89
// expect: stone: assuming dispatch Erased::value
int read_chosen(const Chosen& c) { return c.inner->value(); }

// rules: STN-89
// expect: stone: assuming dispatch Erased::value
int total(const std::vector<Any>& all) {
  int sum = 0;
  for (const Any& a : all) sum += read_any(a);
  return sum;
}

// --- accepted --------------------------------------------------------------

// rules: STN-89
// expect: stone: assuming dispatch Erased::value
int one_element() {
  std::vector<Any> all;
  all.emplace_back(Count{1});
  return total(all);
}

// Two template specializations, and a reallocation that moves the first.
// rules: STN-89
// expect: stone: assuming dispatch Erased::value
int two_elements() {
  std::vector<Any> all;
  all.emplace_back(Count{1});
  all.emplace_back(Label{2});
  return total(all);
}

// rules: STN-89
// expect: stone: assuming dispatch Erased::value
int plain_constructor() {
  std::vector<Chosen> all;
  all.emplace_back(Count{1});
  return read_chosen(all.back());
}

// --- rejected --------------------------------------------------------------

// rules: STN-89
// expect: not-stone: passes 'all[*].inner', which may be empty, to 'read_partial'
int template_may_leave_empty() {
  std::vector<Partial> all;
  all.emplace_back(Count{1});
  return read_partial(all.back());
}

// rules: STN-89
// expect: not-stone: passes 'all[*].inner', which may be empty, to 'read_chosen'
int template_chosen() {
  std::vector<Chosen> all;
  all.emplace_back(Label{1});
  return read_chosen(all.back());
}

// No argument: a value-initialised element has nothing to build `inner`
// from, and Any has no default constructor; a std::vector<std::unique_ptr>
// shows the rule that stays.
// rules: STN-89
// expect: not-stone: may be empty
int value_initialised() {
  std::vector<std::unique_ptr<Erased>> all;
  all.emplace_back();
  return all.back()->value();
}
