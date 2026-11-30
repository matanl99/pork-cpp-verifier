// Std-kod som bygger en egen typ av ett argument (`hs.emplace_back(v)`,
// `o.emplace(v)`, `std::optional<H>{std::in_place, v}`,
// `std::make_unique<H>(v)`): den egna konstruktorn kan ta `T& v` och spara
// `&v`, så resultatet lånar både v och det under v, som efter en egen
// konstruktor direkt (STN-127 b). Tidigare lånade behållaren bara `v[*]`.
// Hittat i en granskning (testsamlingen, false_stone_trusted_emplace_borrow).
#include <algorithm>
#include <memory>
#include <optional>
#include <vector>

template <class T>
class Holder {
 public:
  explicit Holder(std::vector<int>& v);
  void grow();

 private:
  std::vector<int>* p_;
};
using H = Holder<int>;

// rules: STN-62, STN-127
// expect: not-stone: local variable 'hs' has type std::vector<H> (template argument Holder<int> of std::vector<Holder<int>> is not a value type (field 'p_' of Holder<int> has type std::vector<int> *))
int vec_emplace(std::vector<int>& v) {
  std::vector<H> hs;
  hs.emplace_back(v);
  const int& r = v[0];
  hs[0].grow();
  return r;
}

// rules: STN-62, STN-127
// expect: not-stone: local variable 'o' has type std::optional<H> (template argument Holder<int> of std::optional<Holder<int>> is not a value type (field 'p_' of Holder<int> has type std::vector<int> *))
int opt_emplace(std::vector<int>& v) {
  std::optional<H> o;
  o.emplace(v);
  const int& r = v[0];
  o->grow();
  return r;
}

// rules: STN-62, STN-127
// expect: not-stone: local variable 'o' has type std::optional<H> (template argument Holder<int> of std::optional<Holder<int>> is not a value type (field 'p_' of Holder<int> has type std::vector<int> *))
int opt_in_place(std::vector<int>& v) {
  std::optional<H> o{std::in_place, v};
  const int& r = v[0];
  o->grow();
  return r;
}

// rules: STN-62, STN-127
// expect: not-stone: local variable 'u' has type __detail::__unique_ptr_t<Holder<int>> (template argument Holder<int> of std::unique_ptr<Holder<int>> is not a value type (field 'p_' of Holder<int> has type std::vector<int> *))
int make_unique_holder(std::vector<int>& v) {
  auto u = std::make_unique<H>(v);
  const int& r = v[0];
  u->grow();
  return r;
}

// --- Godkänns ---

// rules: STN-62, STN-127, STN-128
// expect: not-stone: local variable 'hs' has type std::vector<H> (template argument Holder<int> of std::vector<Holder<int>> is not a value type (field 'p_' of Holder<int> has type std::vector<int> *))
int vec_emplace_unused(std::vector<int>& v) {
  std::vector<H> hs;
  hs.emplace_back(v);
  v.push_back(9);
  return 0;
}

struct Planned {
  int tick;
  int value;
};

// En iterator in i en vector av en egen typ bygger inget: den lånar bara
// elementen (som `TurnController::plan` i rugby).
// rules: STN-62, STN-127
// expect: stone: assuming
int replace_found(std::vector<Planned>& ps, const Planned p) {
  auto same = [&](const Planned& q) { return q.tick == p.tick; };
  if (auto it = std::ranges::find_if(ps, same); it != ps.end()) {
    *it = p;
  } else {
    ps.push_back(p);
  }
  return 0;
}

#ifndef PORK_ANALYSIS
template <class T>
Holder<T>::Holder(std::vector<int>& v) : p_(&v) {}
template <class T>
void Holder<T>::grow() {
  p_->push_back(1);
  p_->push_back(2);
  p_->push_back(3);
}
template class Holder<int>;
#endif

#ifdef PORK_RUN
#include <pork/run.hpp>
namespace {
std::vector<int> one() {
  std::vector<int> v{1};
  v.shrink_to_fit();
  return v;
}
}  // namespace
PORK_RUN_CASES(
    {"vec_emplace", [] { auto v = one(); return vec_emplace(v); }},
    {"opt_emplace", [] { auto v = one(); return opt_emplace(v); }},
    {"opt_in_place", [] { auto v = one(); return opt_in_place(v); }},
    {"make_unique_holder", [] { auto v = one(); return make_unique_holder(v); }},
    {"vec_emplace_unused", [] { auto v = one(); return vec_emplace_unused(v); }},
    {"replace_found",
     [] {
       std::vector<Planned> ps{Planned{1, 2}};
       ps.shrink_to_fit();
       return replace_found(ps, Planned{1, 3}) + replace_found(ps, Planned{2, 4});
     }})
#endif
