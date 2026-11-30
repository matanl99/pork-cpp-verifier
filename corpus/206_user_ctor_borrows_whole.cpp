// En egen konstruktor med en icke-const T&-parameter kan spara `&v` och
// sedan ändra hela objektet genom det (`p_->push_back`), eller spara
// lagringen (`v.data()`): objektet lånar både v och det under v (STN-62,
// STN-127). En std-konstruktor (span, string_view) lånar bara lagringen.
// Tidigare lånade objektet bara `v[*]`, så `h.grow()` sågs inte som en
// ändring av v medan en referens in i v levde.
// Hittat i en granskning (testsamlingen, false_stone_trusted_holder_mutation).
// Implementationen ligger utanför analysen (#ifndef PORK_ANALYSIS): pork ser
// bara deklarationerna, som betros; körningen ser hela klassen.
#include <vector>

template <class T>
class Holder {
 public:
  explicit Holder(std::vector<int>& v);
  int first() const;
  void grow();

 private:
  std::vector<int>* p_;
};
using H = Holder<int>;

// rules: STN-62, STN-127
// expect: not-stone: local variable 'h' has type H (field 'p_' of Holder<int> has type std::vector<int> *)
int self_grow(std::vector<int>& v) {
  H h{v};
  const int& r = v[0];
  h.grow();
  return r;
}

// rules: STN-62, STN-127
// expect: not-stone: local variable 'h' has type H (field 'p_' of Holder<int> has type std::vector<int> *)
int self_grow_iter(std::vector<int>& v) {
  H h{v};
  const auto it = v.begin();
  h.grow();
  return *it;
}

// rules: STN-62, STN-127
// expect: not-stone: local variable 'h' has type const H (field 'p_' of Holder<int> has type std::vector<int> *)
int direct_grow(std::vector<int>& v) {
  const H h{v};
  v.push_back(1);
  v.push_back(2);
  return h.first();
}

// --- Godkänns ---

// rules: STN-62, STN-127, STN-128
// expect: not-stone: local variable 'h' has type H (field 'p_' of Holder<int> has type std::vector<int> *)
int grow_then_read(std::vector<int>& v) {
  H h{v};
  h.grow();
  return v[0];
}

#ifndef PORK_ANALYSIS
template <class T>
Holder<T>::Holder(std::vector<int>& v) : p_(&v) {}
template <class T>
int Holder<T>::first() const {
  return (*p_)[0];
}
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
    {"self_grow", [] { auto v = one(); return self_grow(v); }},
    {"self_grow_iter", [] { auto v = one(); return self_grow_iter(v); }},
    {"direct_grow", [] { auto v = one(); return direct_grow(v) == 1 ? 0 : 1; }},
    {"grow_then_read", [] { auto v = one(); return grow_then_read(v) == 1 ? 0 : 1; }})
#endif
