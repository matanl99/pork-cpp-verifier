// En egen klass som håller en pekare till en vektor (`std::vector<int>* p_`)
// och ändrar den genom en metod. Med `type Holder` i trust-filen och
// kropparna dolda med `#ifndef PORK_ANALYSIS` var `H h{v}; const int& r =
// v[0]; h.grow(); return r;` Stone och läste frigjort minne. Nu fälls det
// två gånger om: `type X` gäller bara bibliotekstyper, så Holder prövas på
// sitt pekarfält (STN-4), och dold kod tar bort tilliten för projektets
// funktioner (STN-128). Sedan STN-172 är pekarfältet ett lån: det
// som fäller fallen är de dolda kropparna, och lånemodellen när konstruktorn
// saknar sammanfattning.
// Hittat i en granskning (stödmatrisen, false_stone_trusted_holder_mutation).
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

// rules: STN-4
// expect: not-stone: calls 'Holder<int>::Holder', declared in the project, while code is hidden from the analysis with PORK_ANALYSIS
int self_grow(std::vector<int>& v) {
  H h{v};
  const int& r = v[0];
  h.grow();
  return r;
}

// rules: STN-4
// expect: not-stone: calls 'Holder<int>::Holder', declared in the project, while code is hidden from the analysis with PORK_ANALYSIS
int self_grow_iter(std::vector<int>& v) {
  H h{v};
  const auto it = v.begin();
  h.grow();
  return *it;
}

// rules: STN-4
// expect: not-stone: loans: changes 'v' while 'h' borrows 'v[*]' and is used later (changed at line 47, used at line 49)
int direct_grow(std::vector<int>& v) {
  const H h{v};
  v.push_back(1);
  v.push_back(2);
  return h.first();
}

// rules: STN-4, STN-128
// expect: not-stone: calls 'Holder<int>::Holder', declared in the project, while code is hidden from the analysis with PORK_ANALYSIS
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
