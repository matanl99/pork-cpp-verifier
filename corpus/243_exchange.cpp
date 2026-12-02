// STN-141: std::exchange(obj, new_val) ger obj:s gamla värde. Resultatet bär
// obj:s lån, inte new_val:s ([utility.exchange]); new_val:s lån lagras i obj
// som vid en tilldelning (STN-93).

#include <concepts>
#include <utility>
#include <vector>

struct Item {
  unsigned n;
};

// Det gamla värdet pekar på value; temporären nullptr lånas inte.
// rules: STN-141
// expect: stone: assuming
unsigned old_pointer(Item value) {
  const Item* p = &value;
  const Item* q = std::exchange(p, nullptr);
  return q->n;
}

// p får det nya värdet: lånet av b lagras i p.
// rules: STN-141, STN-93
// expect: stone: assuming
unsigned new_pointer(Item a, Item b) {
  const Item* p = &a;
  const Item* q = std::exchange(p, &b);
  return q->n + p->n;
}

// Det gamla värdet pekar in i v: att ändra v medan q används avvisas.
// rules: STN-141
// expect: not-stone: loans: changes 'v' while 'q' borrows 'v[*]' and is used later
unsigned old_into_vector(std::vector<Item>& v, Item b) {
  if (v.empty()) return 0;
  Item& first = v[0];
  const Item* p = &first;
  const Item* q = std::exchange(p, &b);
  v.push_back(b);
  return q->n;
}

// Det nya värdet pekar in i v: p lånar v efteråt.
// rules: STN-141, STN-93
// expect: not-stone: loans: changes 'v' while 'p' borrows 'v[*]' and is used later
unsigned new_into_vector(std::vector<Item>& v, Item b) {
  if (v.empty()) return 0;
  Item& first = v[0];
  const Item* p = &b;
  const Item* q = std::exchange(p, &first);
  v.push_back(b);
  return q->n + p->n;
}

// Det nya värdet är en temporär: p dinglar efter satsen.
// rules: STN-141, STN-93
// expect: not-stone: loans: 'p' borrows a temporary
unsigned new_temporary(Item b) {
  const Item* p = &b;
  std::exchange(p, &static_cast<const Item&>(Item{3u}));
  return p->n;
}

// p är null efter anropet.
// rules: STN-141, STN-112
// expect: not-stone: loans: dereferences 'p', which may be null
unsigned new_null(Item a) {
  const Item* p = &a;
  const Item* q = std::exchange(p, nullptr);
  return q->n + p->n;
}

// Det gamla värdet var null.
// rules: STN-141, STN-112
// expect: not-stone: loans: dereferences 'q', which may be null
unsigned old_null(Item a) {
  const Item* p = nullptr;
  const Item* q = std::exchange(p, &a);
  return q->n + p->n;
}

// Det gamla värdet är en okontrollerad parameter: kravet gäller anroparen.
// rules: STN-141, STN-112
// expect: stone: assuming
unsigned old_parameter(const Item* p, Item a) {
  const Item* q = std::exchange(p, &a);
  return q->n + p->n;
}

// Ett std-anrop som skriver en pekare utan egen regel för null-tillståndet:
// pekaren kan vara null efteråt (STN-112; var ett hål: godkänd som Stone).
// rules: STN-112
// expect: not-stone: loans: dereferences 'p', which may be null
unsigned ranges_swap(Item a) {
  const Item* p = &a;
  const Item* z = nullptr;
  std::ranges::swap(p, z);
  return p->n;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"old_pointer", [] { return old_pointer(Item{4u}) == 4u ? 0 : 1; }},
    {"new_pointer", [] { return new_pointer(Item{1u}, Item{2u}) == 3u ? 0 : 1; }},
    {"old_into_vector", [] { std::vector<Item> v{Item{1u}}; return old_into_vector(v, Item{2u}) == 1u ? 0 : 1; }},
    {"new_into_vector", [] { std::vector<Item> v{Item{1u}}; return new_into_vector(v, Item{2u}) == 3u ? 0 : 1; }},
    {"new_temporary", [] { return new_temporary(Item{1u}) == 3u ? 0 : 1; }},
    {"new_null", [] { return new_null(Item{1u}) == 1u ? 0 : 1; }},
    {"old_null", [] { return old_null(Item{1u}) == 2u ? 0 : 1; }},
    {"old_parameter", [] { Item b{1u}; return old_parameter(&b, Item{2u}) == 3u ? 0 : 1; }},
    {"ranges_swap", [] { return ranges_swap(Item{1u}) == 1u ? 0 : 1; }})
#endif
