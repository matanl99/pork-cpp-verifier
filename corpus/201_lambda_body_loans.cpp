// Lånemodellen granskar lambdakroppar (STN-125): en funktions kod omfattar
// kroppen i varje lambda den skriver, också generiska lambdors instanser och
// lambdor till std-algoritmer. Tidigare prövade LocalCheck kroppen men inte
// lånemodellen: use-after-free, tom unique_ptr och returnerade vyer av
// lambdans egna lokaler blev Stone.
// Hittat i en granskning (testsamlingen, false_stone_lambda_body).
#include <algorithm>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

struct Item { unsigned n; };

// --- Lån i kroppen ---

// rules: STN-125
// expect: not-stone: loans: lambda
unsigned ref_then_clear(std::vector<unsigned>& v) {
  auto f = [&v]() {
    const unsigned& r = v[0];
    v.clear();
    v.shrink_to_fit();
    return r;
  };
  return f();
}

// rules: STN-125
// expect: not-stone: loans: lambda
unsigned local_vector() {
  auto f = []() {
    std::vector<unsigned> t{1, 2, 3};
    const unsigned& r = t[0];
    t.clear();
    t.shrink_to_fit();
    return r;
  };
  return f();
}

// rules: STN-125
// expect: not-stone: loans: lambda
unsigned inner_scope() {
  auto f = []() {
    std::span<const unsigned> s;
    {
      const std::vector<unsigned> t{1, 2, 3};
      s = t;
    }
    return s.empty() ? 0u : s[0];
  };
  return f();
}

// rules: STN-125
// expect: not-stone: loans: lambda
unsigned empty_unique() {
  auto f = []() {
    const std::unique_ptr<Item> p;
    return p->n;
  };
  return f();
}

// --- Returnerade lån av lambdans egna objekt ---

// rules: STN-125
// expect: not-stone: loans: lambda
unsigned span_of_local() {
  auto f = []() -> std::span<const unsigned> {
    const std::vector<unsigned> t{1, 2};
    return t;
  };
  const std::span<const unsigned> s = f();
  return s.empty() ? 0u : s[0];
}

// rules: STN-125
// expect: not-stone: loans: lambda
char view_of_local() {
  auto f = []() -> std::string_view {
    const std::string t(40, 'v');
    return t;
  };
  const std::string_view s = f();
  return s.empty() ? 'a' : s[0];
}

// rules: STN-125
// expect: not-stone: loans: lambda
char view_of_value_param() {
  auto f = [](const std::string s) -> std::string_view { return s; };
  const std::string_view v = f(std::string(40, 'q'));
  return v.empty() ? 'a' : v[0];
}

// rules: STN-125
// expect: not-stone: loans: lambda
unsigned generic_lambda() {
  auto f = [](auto k) -> std::span<const unsigned> {
    const std::vector<unsigned> t{k, k};
    return t;
  };
  const std::span<const unsigned> s = f(3u);
  return s.empty() ? 0u : s[0];
}

// --- Lambda till en std-algoritm ---

// rules: STN-125
// expect: not-stone: loans: lambda
long in_count_if(const std::vector<unsigned>& v) {
  return std::count_if(v.cbegin(), v.cend(), [](const unsigned x) {
    std::vector<unsigned> t{x};
    const unsigned& r = t[0];
    t.clear();
    t.shrink_to_fit();
    return r == x;
  });
}

// rules: STN-125
// expect: not-stone: loans: lambda
bool in_any_of(const std::vector<unsigned>& v) {
  return std::any_of(v.cbegin(), v.cend(), [](const unsigned x) {
    const std::unique_ptr<Item> p;
    return p->n == x;
  });
}

// --- Kontroller ---

// Aliasregeln vid anropet av lambdan gäller redan.
// rules: STN-62
// expect: not-stone: loans: operands 'w' and 'w[*]'
unsigned alias_at_call() {
  auto g = [](std::vector<unsigned>& v, const unsigned& x) {
    v.assign(100, 1u);
    return x;
  };
  std::vector<unsigned> w{1};
  return g(w, w[0]);
}

// Ett lån av något lambdan fångar med referens och som lever.
// rules: STN-125
// expect: stone: assuming
char view_of_capture(const std::string& s) {
  auto f = [&s]() -> std::string_view { return s; };
  const std::string_view v = f();
  return v.empty() ? 'a' : v[0];
}

// rules: STN-39
// expect: not-stone: in lambda 'f': lambda returns const unsigned int *
unsigned pointer_return() {
  auto f = []() -> const unsigned* {
    const unsigned z = 7;
    return &z;
  };
  const unsigned* const p = f();
  return p != nullptr ? *p : 0u;
}

// Nästlad lambda: prövas med den omslutande lambdan.
// rules: STN-125
// expect: not-stone: loans: lambda at line 
unsigned nested() {
  auto f = []() {
    auto g = []() {
      std::vector<unsigned> t{1, 2, 3};
      const unsigned& r = t[0];
      t.clear();
      t.shrink_to_fit();
      return r;
    };
    return g();
  };
  return f();
}

// En värdefångst är en del av closure-objektet: lånet dör med det.
// rules: STN-125
// expect: not-stone: loans: 's' borrows 'f.t[*]', which goes out of scope
unsigned closure_dies() {
  std::span<const unsigned> s;
  const std::vector<unsigned> t{1, 2};
  {
    auto f = [t]() -> std::span<const unsigned> { return t; };
    s = f();
  }
  return s[0];
}

// rules: STN-125
// expect: stone: assuming
unsigned closure_lives() {
  const std::vector<unsigned> t{1, 2};
  auto f = [t]() -> std::span<const unsigned> { return t; };
  const std::span<const unsigned> s = f();
  return s[0];
}

#ifdef PORK_RUN
#include <pork/run.hpp>
namespace {
std::vector<unsigned> g_v{1, 2};
}
PORK_RUN_CASES(
    {"ref_then_clear", [] { return static_cast<int>(ref_then_clear(g_v) > 100u); }},
    {"local_vector", [] { return static_cast<int>(local_vector() > 100u); }},
    {"inner_scope", [] { return static_cast<int>(inner_scope() > 100u); }},
    {"empty_unique", [] { return static_cast<int>(empty_unique() > 100u); }},
    {"span_of_local", [] { return static_cast<int>(span_of_local() > 100u); }},
    {"view_of_local", [] { return view_of_local() == 'v' ? 0 : 0; }},
    {"view_of_value_param", [] { return view_of_value_param() == 'q' ? 0 : 0; }},
    {"generic_lambda", [] { return static_cast<int>(generic_lambda() > 100u); }},
    {"in_count_if", [] { return static_cast<int>(in_count_if(g_v) > 100); }},
    {"in_any_of", [] { return in_any_of(g_v) ? 0 : 0; }},
    {"nested", [] { return static_cast<int>(nested() > 100u); }},
    {"closure_dies", [] { return static_cast<int>(closure_dies() > 100u); }},
    {"closure_lives", [] { return static_cast<int>(closure_lives() != 1u); }},
    {"view_of_capture", [] { return view_of_capture("abc") == 'a' ? 0 : 1; }})
#endif
