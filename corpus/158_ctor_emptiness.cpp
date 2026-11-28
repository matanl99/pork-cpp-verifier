// Tomhet efter egna konstruktorer (STN-89): bara de delar som konstruktorn kan
// lämna tomma, och för element som std bygger av argument, det som någon
// konstruktor kan lämna tomt. Argument med unique_ptr i: hela elementet.
#include <memory>
#include <utility>
#include <vector>

struct Resource {
  int value;
};

struct Full {
  std::unique_ptr<Resource> p;
  int n;
  // rules: STN-89
  // expect: stone: assuming
  explicit Full(int v) : p(std::make_unique<Resource>(Resource{v})), n(v) {}
  // rules: STN-89
  // expect: stone: assuming
  int get() const { return p->value + n; }
};

// rules: STN-89
// expect: stone: assuming
int full_local(int v) {
  Full f{v};
  return f.get();
}

// rules: STN-89
// expect: stone: assuming
int full_in_vector(int v) {
  std::vector<Full> w;
  w.push_back(Full{v});
  w.emplace_back(v);
  return w[0].get() + w[1].get();
}

// Ett fält av två är fullt efter konstruktorn.
struct Half {
  std::unique_ptr<Resource> a;
  std::unique_ptr<Resource> b;
  // rules: STN-89
  // expect: stone: assuming
  explicit Half(int v) : a(std::make_unique<Resource>(Resource{v})), b() {}
};

// rules: STN-89
// expect: stone: assuming
int half_first(int v) {
  Half h{v};
  return h.a->value;
}

// rules: STN-89
// expect: not-stone: dereferences 'h.b', which may be empty
int half_second(int v) {
  Half h{v};
  return h.b->value;
}

// rules: STN-89
// expect: not-stone: dereferences 'w[*].b', which may be empty
int half_in_vector(int v) {
  std::vector<Half> w;
  w.emplace_back(v);
  return w[0].b->value;
}

// En unique_ptr som argument: elementet kan vara tomt (konstruktorn antar
// argumentet fullt, och std kontrollerar inte det).
struct Adopt {
  std::unique_ptr<Resource> p;
  // rules: STN-89
  // expect: stone: assuming
  explicit Adopt(std::unique_ptr<Resource> q) : p(std::move(q)) {}
};

// rules: STN-89
// expect: not-stone: dereferences 'w[*].p', which may be empty
int adopt_empty(int v) {
  std::vector<Adopt> w;
  w.emplace_back(std::unique_ptr<Resource>{});
  return w[0].p->value + v;
}

// En behållare av unique_ptr som fält: hela fältet kan vara tomt.
struct Many {
  std::vector<std::unique_ptr<Resource>> v;
  // rules: STN-89
  // expect: stone: assuming
  explicit Many(int n) : v() {
    if (n > 0) v.push_back(nullptr);
  }
};

// rules: STN-89
// expect: not-stone: which may be empty
int many_first(int n) {
  std::vector<Many> w;
  w.emplace_back(n);
  return w[0].v[0]->value;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"Full::Full", [] { Full f{1}; return f.get() == 2 ? 0 : 1; }},
    {"Full::get", [] { Full f{2}; return f.get() == 4 ? 0 : 1; }},
    {"full_local", [] { return full_local(3) == 6 ? 0 : 1; }},
    {"full_in_vector", [] { return full_in_vector(1) == 4 ? 0 : 1; }},
    {"Half::Half", [] { Half h{1}; return h.b == nullptr ? 0 : 1; }},
    {"half_first", [] { return half_first(5) == 5 ? 0 : 1; }},
    {"half_second", [] { return half_second(5); }},
    {"half_in_vector", [] { return half_in_vector(5); }},
    {"Adopt::Adopt", [] { Adopt a{std::make_unique<Resource>(Resource{1})}; return a.p->value == 1 ? 0 : 1; }},
    {"adopt_empty", [] { return adopt_empty(1); }},
    {"Many::Many", [] { Many m{1}; return m.v.size() == 1 ? 0 : 1; }},
    {"many_first", [] { return many_first(1); }})
#endif
