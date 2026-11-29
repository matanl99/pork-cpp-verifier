// Fältinitierare som std-kod kör (STN-122). Hittat i en granskning
// (testsamlingen, false_stone_std_runs_field_init).
#include <array>
#include <deque>
#include <list>
#include <map>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

// En standardmedlemsinitierare som använder *this underkändes när objektet
// byggdes i egen kod (`G g{}`), men inte när en std-funktion byggde det
// (vector(n), resize, emplace_back, optional::emplace, make_unique,
// map::try_emplace, pair, optional{in_place}, deque(n), list(n)). Std-koden
// värdeinitierar (p nollställs), så k läste en tom p (UBSan: member access
// within null pointer). vector_reads_later_field läser ett nollställt fält:
// definierat, men regeln gäller ändå.

struct Item { unsigned n; };
using P = std::unique_ptr<Item>;

// k räknas ut före p, som deklareras efter.
struct G {
    unsigned k = p->n;
    P p = std::make_unique<Item>(Item{1});
};

// a läser b före dess initierare (regelbrott; ingen sanitizer ser det,
// eftersom b redan är nollställt).
struct K {
    unsigned a = b;
    unsigned b = 1;
};

// rules: STN-122, STN-104
// expect: not-stone: in the implicit default constructor of G, run by 'std::vector<G>::vector': initializer of field 'k' uses *this
unsigned vector_count() {
    std::vector<G> v(1);
    return v[0].k;
}

// rules: STN-122, STN-104
// expect: not-stone: in the implicit default constructor of G, run by 'std::vector<G>::resize': initializer of field 'k' uses *this
unsigned vector_resize() {
    std::vector<G> v;
    v.resize(1);
    return v[0].k;
}

// rules: STN-122, STN-104
// expect: not-stone: in the implicit default constructor of G, run by 'std::vector<G>::emplace_back': initializer of field 'k' uses *this
unsigned vector_emplace_back() {
    std::vector<G> v;
    v.emplace_back();
    return v[0].k;
}

// rules: STN-122, STN-104
// expect: not-stone: in the implicit default constructor of G, run by 'std::optional<G>::emplace': initializer of field 'k' uses *this
unsigned optional_emplace() {
    std::optional<G> o;
    o.emplace();
    return o->k;
}

// rules: STN-122, STN-104
// expect: not-stone: in the implicit default constructor of G, run by 'std::make_unique': initializer of field 'k' uses *this
unsigned via_make_unique() {
    const auto u = std::make_unique<G>();
    return u->k;
}

// rules: STN-122, STN-104
// expect: not-stone: in the implicit default constructor of G, run by 'std::map<unsigned int, G>::try_emplace': initializer of field 'k' uses *this
unsigned map_try_emplace() {
    std::map<unsigned, G> m;
    const unsigned key = 1;
    m.try_emplace(key);
    return m.at(key).k;
}

// rules: STN-122, STN-104
// expect: not-stone: in the implicit default constructor of K, run by 'std::vector<K>::vector': initializer of field 'a' uses *this
unsigned vector_reads_later_field() {
    std::vector<K> v(1);
    return v[0].a;
}

// Konstruktorer och fria funktioner i std.

// rules: STN-122, STN-104
// expect: not-stone: in the implicit default constructor of G, run by 'std::pair<G, unsigned int>::pair': initializer of field 'k' uses *this
unsigned in_pair() {
    const std::pair<G, unsigned> p;
    return p.first.k;
}

// rules: STN-122, STN-104
// expect: not-stone: in the implicit default constructor of G, run by 'std::optional<G>::optional': initializer of field 'k' uses *this
unsigned optional_in_place() {
    const std::optional<G> o{std::in_place};
    return o->k;
}

// rules: STN-122, STN-104
// expect: not-stone: in the implicit default constructor of G, run by 'std::deque<G>::deque': initializer of field 'k' uses *this
unsigned deque_count() {
    const std::deque<G> d(1);
    return d.front().k;
}

// rules: STN-122, STN-104
// expect: not-stone: in the implicit default constructor of G, run by 'std::list<G>::list': initializer of field 'k' uses *this
unsigned list_count() {
    const std::list<G> l(1);
    return l.front().k;
}

// Kontroller: samma typer byggda i användarkod underkänns.
// rules: STN-122, STN-104
// expect: not-stone: initializer of field 'k' uses *this
unsigned braced() {
    const G g{};
    return g.k;
}

// rules: STN-122, STN-104
// expect: not-stone: initializer of field 'k' uses *this
unsigned array_braced() {
    const std::array<G, 1> a{};
    return a[0].k;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"vector_count", [] { return static_cast<int>(vector_count() != 1u); }},
    {"vector_resize", [] { return static_cast<int>(vector_resize() != 1u); }},
    {"vector_emplace_back", [] { return static_cast<int>(vector_emplace_back() != 1u); }},
    {"optional_emplace", [] { return static_cast<int>(optional_emplace() != 1u); }},
    {"via_make_unique", [] { return static_cast<int>(via_make_unique() != 1u); }},
    {"map_try_emplace", [] { return static_cast<int>(map_try_emplace() != 1u); }},
    {"vector_reads_later_field", [] { return static_cast<int>(vector_reads_later_field() != 1u); }},
    {"in_pair", [] { return static_cast<int>(in_pair() != 1u); }},
    {"optional_in_place", [] { return static_cast<int>(optional_in_place() != 1u); }},
    {"deque_count", [] { return static_cast<int>(deque_count() != 1u); }},
    {"list_count", [] { return static_cast<int>(list_count() != 1u); }},
    {"braced", [] { return static_cast<int>(braced() != 1u); }},
    {"array_braced", [] { return static_cast<int>(array_braced() != 1u); }})
#endif
