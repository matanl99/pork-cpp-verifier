// assert(c) är ett påstående, inte en kontroll (STN-130). Utan NDEBUG
// avbryter det programmet om c är falskt, men bara på de vägar som körs, och
// med NDEBUG finns det inte alls. Lånemodellen lär sig därför inget av det:
// det assert:en påstår blir ett krav på anroparen, i båda byggena.
#include <cassert>
#include <memory>

struct Item {
  unsigned n;
};

// --- krav på anroparen ----------------------------------------------------------

// rules: STN-130, STN-89
// expect: stone: requires non-null 'p'
unsigned leading(const Item* p) {
  assert(p != nullptr);
  return p->n;
}

// rules: STN-130
// expect: stone: requires non-null 'p'
unsigned later(const Item* p, unsigned k) {
  const unsigned x = k + 1;
  assert(p != nullptr);
  return p->n + x;
}

// Inuti villkoret gäller grenarna: p->n avrefereras bara när p inte är null.
// rules: STN-130
// expect: stone: requires non-null 'p'
unsigned inside_condition(const Item* p) {
  assert(p && p->n > 0);
  return p->n;
}

// rules: STN-130
// expect: stone: requires non-empty 'p'
unsigned owner(const std::unique_ptr<Item>& p) {
  assert(p);
  return p->n;
}

// rules: STN-130
// expect: stone: requires non-null 'p', 'q'
unsigned two(const Item* p, const Item* q) {
  assert(p);
  const unsigned a = p->n;
  assert(q && q->n > 0);
  return a + q->n;
}

// Kravet vandrar uppåt tills någon kontrollerar på riktigt.
// rules: STN-130
// expect: stone: requires non-null 'p'
unsigned passes_on(const Item* p) {
  assert(p);
  return leading(p);
}

// --- en riktig kontroll -----------------------------------------------------------

// rules: STN-130
// expect: stone
unsigned checked(const Item* p) {
  if (p == nullptr) return 0;
  assert(p->n > 0);
  return passes_on(p);
}

// Ett assert som inte avrefererar efteråt kräver inget.
// rules: STN-130
// expect: stone
unsigned implication(const Item* p) {
  assert(p == nullptr || p->n > 0);
  return 0;
}

// --- avvisas ------------------------------------------------------------------------

// rules: STN-130
// expect: not-stone: loans: passes nullptr, which may be null, to 'leading'
unsigned passes_null() { return leading(nullptr); }

// rules: STN-130
// expect: not-stone: loans: dereferences 'q', which may be null
unsigned local_maybe_null(const Item& it, bool c) {
  const Item* q = c ? &it : nullptr;
  assert(q != nullptr);
  return q->n;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"leading", [] { const Item it{3}; return leading(&it) == 3 ? 0 : 1; }},
    {"later", [] { const Item it{3}; return later(&it, 1) == 5 ? 0 : 1; }},
    {"inside_condition", [] { const Item it{3}; return inside_condition(&it) == 3 ? 0 : 1; }},
    {"owner", [] { const auto p = std::make_unique<Item>(Item{4}); return owner(p) == 4 ? 0 : 1; }},
    {"two", [] { const Item a{1}; const Item b{2}; return two(&a, &b) == 3 ? 0 : 1; }},
    {"passes_on", [] { const Item it{3}; return passes_on(&it) == 3 ? 0 : 1; }},
    {"checked", [] { return checked(nullptr) == 0 ? 0 : 1; }},
    {"implication", [] { return implication(nullptr) == 0 ? 0 : 1; }},
    {"local_maybe_null", [] { const Item it{3}; return local_maybe_null(it, true) == 3 ? 0 : 1; }})
#endif
