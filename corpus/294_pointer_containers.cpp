// STN-160: behållare av observerande pekare. Lånen följs som för en
// behållare av vyer; ett element kan vara null.
#include <vector>

struct Pass {
  int to;
};

// rules: STN-160
// expect: stone: assuming
int sum_positive(const std::vector<Pass>& passes) {
  std::vector<const Pass*> positive;
  for (const Pass& p : passes)
    if (p.to > 0) positive.push_back(&p);
  int n = 0;
  for (const Pass* p : positive)
    if (p != nullptr) n += p->to;
  return n;
}

// --- avvisas -----------------------------------------------------------------

// För försiktigt: modellen skiljer inte på typer, så det elementen pekar på
// kan vara vektorns egen lagring medan loopen går.
// rules: STN-160, STN-62
// expect: not-stone: loans: changes 'what 'ps' holds[*]' while the range-for iterator borrows 'ps[*]'
void bump_all(std::vector<int*>& ps) {
  for (int* p : ps)
    if (p != nullptr) *p += 1;
}

// rules: STN-160, STN-112
// expect: not-stone: loans: dereferences a pointer, which may be null
int null_element() {
  std::vector<const int*> v;
  v.push_back(nullptr);
  return *v[0];
}

// Ett test på v[0] säger inget om v[1].
// rules: STN-160, STN-112
// expect: not-stone: loans: dereferences a pointer, which may be null
int other_element(const std::vector<const int*>& v) {
  if (v.size() < 2) return 0;
  if (v[0]) return *v[1];
  return 0;
}

// rules: STN-160, STN-62
// expect: not-stone: loans: 'v' borrows 't', which goes out of scope at line 56 while 'v' is used at line 57
int dangling() {
  std::vector<const int*> v;
  {
    int t = 3;
    v.push_back(&t);
  }
  const int* p = v[0];
  return p != nullptr ? *p : 0;
}

// rules: STN-160, STN-62
// expect: not-stone: loans: changes 'a' while 'v' borrows 'a[*]' and is used later
int grows(std::vector<int>& a) {
  if (a.empty()) return 0;
  std::vector<const int*> v;
  const int& first = a[0];
  v.push_back(&first);
  a.push_back(1);
  const int* p = v[0];
  return p != nullptr ? *p : 0;
}

// --- elements known non-null ---------------------------------------------------
// A local container declared empty, since then only push_back or
// emplace_back of pointers known non-null (or emptied by clear()): every
// element is non-null, so no test is needed.

// rules: STN-160, STN-112
// expect: stone: assuming
int sum_positive_unchecked(const std::vector<Pass>& passes) {
  std::vector<const Pass*> positive;
  for (const Pass& p : passes)
    if (p.to > 0) positive.push_back(&p);
  int n = 0;
  for (const Pass* p : positive) n += p->to;
  return n;
}

// rules: STN-160, STN-112
// expect: stone: assuming
int first_after_clear(const Pass& a) {
  std::vector<const Pass*> v;
  v.push_back(nullptr);
  v.clear();
  v.emplace_back(&a);
  return v[0]->to;
}

// A pointer parameter may be null: the element may be too.
// rules: STN-160, STN-112
// expect: not-stone: loans: dereferences a pointer, which may be null
int unchecked_parameter(const Pass* a) {
  std::vector<const Pass*> v;
  v.push_back(a);
  return v[0]->to;
}

// resize() adds null elements.
// rules: STN-160, STN-112
// expect: not-stone: loans: dereferences a pointer, which may be null
int after_resize(const Pass& a) {
  std::vector<const Pass*> v;
  v.push_back(&a);
  v.resize(2);
  return v[1]->to;
}

// A write to an element forgets what was known.
// rules: STN-160, STN-112
// expect: not-stone: loans: dereferences a pointer, which may be null
int element_written(const Pass& a) {
  std::vector<const Pass*> v;
  v.push_back(&a);
  v[0] = nullptr;
  return v[0]->to;
}

// Only on one path: after the join it may be null.
// rules: STN-160, STN-112
// expect: not-stone: loans: dereferences a pointer, which may be null
int null_on_one_path(const Pass& a, bool more) {
  std::vector<const Pass*> v;
  v.push_back(&a);
  if (more) v.push_back(nullptr);
  return v.back()->to;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"sum_positive", [] { return sum_positive({{1}, {-2}, {3}}) == 4 ? 0 : 1; }},
               {"bump_all", [] { int a = 1; std::vector<int*> ps{&a, nullptr}; bump_all(ps); return a == 2 ? 0 : 1; }},
               {"sum_positive_unchecked", [] { return sum_positive_unchecked({{1}, {-2}, {3}}) == 4 ? 0 : 1; }},
               {"first_after_clear", [] { return first_after_clear(Pass{5}) == 5 ? 0 : 1; }})
#endif
