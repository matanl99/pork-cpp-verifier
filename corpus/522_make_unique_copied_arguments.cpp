// STN-89: std::make_unique<T>(args...), emplace_back, emplace and
// std::optional<T>(std::in_place, args...) construct T from their
// arguments. An argument that initializes a by-value constructor parameter,
// or a field of an aggregate, whose type cannot carry a loan is copied: the
// owner does not borrow it, so a temporary argument is fine. A reference
// parameter, a pointer, a view or a class holding one still lends the
// argument to the owner.
// std-trust: builtin
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

struct Gauge {
  int level;
  const int* limit;
  // rules: STN-89
  // expect: stone
  explicit Gauge(int l) : level(l), limit(nullptr) {}
};

struct Mark {
  int at;
  const int* origin = nullptr;
};

struct Anchor {
  const int* where;
  // rules: STN-89
  // expect: stone
  explicit Anchor(const int* w) : where(w) {}
  // rules: STN-89
  // expect: stone
  int read() const { return where != nullptr ? *where : 0; }
};

struct Label {
  std::string_view text;
  // rules: STN-89
  // expect: stone: assuming
  explicit Label(std::string_view t) : text(t) {}
};

struct Holder {
  const int* at;
};

struct Wrapped {
  Holder h;
  // rules: STN-89
  // expect: stone
  explicit Wrapped(Holder x) : h(x) {}
  // rules: STN-89
  // expect: stone
  int read() const { return h.at != nullptr ? *h.at : 0; }
};

struct Pinned {
  const int* where;
  // rules: STN-89
  // expect: stone
  explicit Pinned(const int& w) : where(&w) {}
  // rules: STN-89
  // expect: stone
  int read() const { return where != nullptr ? *where : 0; }
};

// rules: STN-89
// expect: stone: assuming
int gauge_level() {
  const auto g = std::make_unique<Gauge>(40);
  return g->level;
}

// rules: STN-89
// expect: stone: assuming
int mark_at() {
  const auto m = std::make_unique<Mark>(3);
  return m->at;
}

// rules: STN-89
// expect: not-stone: loans
std::unique_ptr<Anchor> anchor_local() {
  int local = 5;
  return std::make_unique<Anchor>(&local);
}

// rules: STN-89
// expect: not-stone: loans
std::unique_ptr<Mark> mark_local() {
  int local = 5;
  return std::make_unique<Mark>(1, &local);
}

// rules: STN-89
// expect: not-stone: loans
std::unique_ptr<Label> label_local() {
  std::string text = "gauge";
  return std::make_unique<Label>(text);
}

// rules: STN-89
// expect: not-stone: loans
std::unique_ptr<Wrapped> wrapped_local() {
  int local = 5;
  return std::make_unique<Wrapped>(Holder{&local});
}

// rules: STN-89
// expect: not-stone: loans
int pinned_temporary() {
  const auto p = std::make_unique<Pinned>(7);
  return p->read();
}

// rules: STN-89
// expect: stone: assuming
int gauges_back() {
  std::vector<Gauge> gauges;
  gauges.emplace_back(12);
  gauges.emplace(gauges.begin(), 4);
  return gauges.front().level + gauges.back().level;
}

// rules: STN-89
// expect: not-stone: loans
int pinned_back() {
  std::vector<Pinned> pins;
  pins.emplace_back(12);
  return pins.front().read();
}

// rules: STN-89
// expect: stone: assuming
int gauge_in_place() {
  const std::optional<Gauge> g(std::in_place, 9);
  // expect-warning: the initialisation of 'h' has no effect
  std::optional<Gauge> h;
  h.emplace(3);
  return g->level + h->level;
}

// rules: STN-89
// expect: not-stone: loans
int pinned_in_place() {
  const std::optional<Pinned> p(std::in_place, 9);
  return p->read();
}
