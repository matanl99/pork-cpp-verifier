// Omordning av noder (STN-62, rader i summaries/std.txt). [list.ops] och
// [forward.list.ops]: sort och reverse länkar om noderna och påverkar inte
// giltigheten hos iteratorer och referenser. Ett lån av ett element, eller av
// det ett element äger, lever alltså efter anropet. Annat som ändrar listan
// (pop, erase, unique, clear) har ingen sådan rad.
#include <forward_list>
#include <list>
#include <memory>
#include <vector>

using L = std::list<int>;
using F = std::forward_list<int>;

// --- godtas -------------------------------------------------------------------

// rules: STN-62
// expect: stone: assuming
int ref_across_sort(L& v) {
  int& r = v.back();
  v.sort();
  return r;
}

// rules: STN-62
// expect: stone: assuming
int iterator_across_reverse(L& v) {
  auto it = v.begin();
  v.reverse();
  return *it;
}

// rules: STN-62
// expect: stone: assuming
int ref_across_sort_with_comparator(L& v) {
  const int& r = v.front();
  v.sort([](int a, int b) { return a > b; });
  return r;
}

// Det elementet äger flyttas inte heller.
// rules: STN-62
// expect: stone: assuming
int ref_into_element_across_sort(std::list<std::vector<int>>& v) {
  int& x = v.front()[0];
  v.sort();
  return x;
}

// rules: STN-62
// expect: stone: assuming
int ref_across_forward_sort(F& v) {
  int& r = v.front();
  v.sort();
  v.reverse();
  return r;
}

// Tomheten för elementen ändras inte, men vilket element som ligger först
// gör det: kravet gäller alla element.
// rules: STN-62, STN-89
// expect: stone: requires non-empty 'v[*]'
int deref_front_after_sort(std::list<std::unique_ptr<int>>& v) {
  if (!v.front()) return 0;
  v.sort();
  return *v.front();
}

// --- avvisas ------------------------------------------------------------------

// unique tar bort element.
// rules: STN-62
// expect: not-stone: loans: changes 'v' while 'r' borrows 'v[*]'
int ref_across_unique(L& v) {
  int& r = v.back();
  v.unique();
  return r;
}

// pop_back kan ta bort just det element som lånas.
// rules: STN-62
// expect: not-stone: loans: changes 'v' while 'r' borrows 'v[*]'
int ref_across_pop_back(L& v) {
  int& r = v.back();
  v.sort();
  v.pop_back();
  return r;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"ref_across_sort", [] { L v{3, 1, 2}; return ref_across_sort(v) == 2 ? 0 : 1; }},
    {"iterator_across_reverse", [] { L v{3, 1, 2}; return iterator_across_reverse(v) == 3 ? 0 : 1; }},
    {"ref_across_sort_with_comparator", [] {
       L v{3, 1, 2};
       return ref_across_sort_with_comparator(v) == 3 ? 0 : 1;
     }},
    {"ref_into_element_across_sort", [] {
       std::list<std::vector<int>> v{{9}, {1}};
       return ref_into_element_across_sort(v) == 9 ? 0 : 1;
     }},
    {"ref_across_forward_sort", [] { F v{3, 1, 2}; return ref_across_forward_sort(v) == 3 ? 0 : 1; }},
    {"deref_front_after_sort", [] {
       std::list<std::unique_ptr<int>> v;
       v.push_back(std::make_unique<int>(2));
       v.push_back(std::make_unique<int>(1));
       return deref_front_after_sort(v) == 2 ? 0 : 1;
     }},
    {"ref_across_unique", [] { L v{1, 2}; return ref_across_unique(v) == 2 ? 0 : 1; }},
    {"ref_across_pop_back", [] { L v{1, 2}; return ref_across_pop_back(v) == 2 ? 0 : 1; }})
#endif
