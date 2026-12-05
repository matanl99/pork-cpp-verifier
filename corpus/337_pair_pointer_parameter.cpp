// STN-120: en pekare i en std-typ i en parameter (`p.first`, `p.second`) får
// inget krav vid ingången (2026-12-05). Förut blev avrefereringen ett krav
// "non-empty 'p.second'" som ingen regel beskrev och som anroparen inte
// kontrollerades mot: b_second(PP{&a, nullptr}) var Stone, och a_field, som
// själv nollar fältet efter testet, flyttade avrefereringen till anroparen.
// Nu underkänns avrefereringen, som för en lokal pair, också efter ett test:
// modellen följer inte fältet genom tilldelningar (a_field, a_whole).
#include <utility>
#include <vector>

struct Item {
  int n;
};
using P = std::pair<const Item*, int>;
using PP = std::pair<const Item*, const Item*>;

// rules: STN-120
// expect: not-stone: loans: dereferences a pointer, which may be null
int b_second(const PP& p) { return p.second->n; }

// rules: STN-120
// expect: not-stone: loans: dereferences a pointer, which may be null
int b_tested(const PP& p) {
  if (p.second == nullptr) return 0;
  return p.second->n;
}

// rules: STN-120
// expect: not-stone: loans: dereferences a pointer, which may be null
int a_field(P& p) {
  if (p.first == nullptr) return 0;
  p.first = nullptr;
  return p.first->n;
}

// rules: STN-120
// expect: not-stone: loans: dereferences a pointer, which may be null
int a_whole(P& p) {
  if (p.first == nullptr) return 0;
  p = P{nullptr, 2};
  return p.first->n;
}

// rules: STN-120
// expect: not-stone: loans: dereferences a pointer, which may be null
int a_vec(std::vector<P>& v) {
  if (v.empty() || v[0].first == nullptr) return 0;
  v[0].first = nullptr;
  return v[0].first->n;
}

// Inte heller efter en tilldelning av en adress.
// rules: STN-120
// expect: not-stone: loans: dereferences a pointer, which may be null
int a_reseat(P& p, const Item& other) {
  if (p.first == nullptr) return 0;
  p.first = &other;
  return p.first->n;
}

// Kopiera ut pekaren till en lokal och testa den: det godtas.
// rules: STN-120, STN-112
// expect: stone: assuming
int b_local_copy(const PP& p) {
  const Item* q = p.second;
  if (q == nullptr) return 0;
  return q->n;
}

// rules: STN-120
// expect: stone: assuming
int b_tested_entry() {
  const Item a{1};
  const PP p{&a, nullptr};
  return b_local_copy(p);
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"b_local_copy", [] { const Item a{1}; const PP p{&a, nullptr}; return b_local_copy(p) == 0 ? 0 : 1; }},
    {"b_tested_entry", [] { return b_tested_entry() == 0 ? 0 : 1; }})
#endif
