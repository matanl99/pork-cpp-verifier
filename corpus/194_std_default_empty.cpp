// Standardkonstruerade std-typer och pekare i std::pair (STN-121, STN-120).
// Hittat i en granskning (testsamlingen, false_stone_std_default_empty).
#include <array>
#include <map>
#include <memory>
#include <tuple>
#include <utility>
#include <variant>

// En standardkonstruerad std::pair, std::tuple eller std::variant, och
// map::try_emplace(k) utan värde, räknades som full; pekare i std::pair
// följdes inte för null (UBSan: member access within null pointer).
// pair_pointer_set och pair_pointer_ok är förlorad precision (STN-120).

struct Item { unsigned n; };
using P = std::unique_ptr<Item>;

// rules: STN-121, STN-120, STN-89
// expect: not-stone: loans: dereferences 'p.first', which may be empty
unsigned pair_default() {
    const std::pair<P, unsigned> p;
    return p.first->n;
}

// rules: STN-121, STN-120, STN-89
// expect: not-stone: loans: dereferences 't[*]', which may be empty
unsigned tuple_default() {
    const std::tuple<P> t;
    return std::get<0>(t)->n;
}

// rules: STN-121, STN-120, STN-89
// expect: not-stone: loans: dereferences 'v[*]', which may be empty
unsigned variant_default() {
    const std::variant<P> v;
    return std::get<0>(v)->n;
}

// rules: STN-121, STN-120, STN-89
// expect: not-stone: loans: dereferences 'm[*]', which may be empty
unsigned map_try_emplace_key_only() {
    std::map<unsigned, P> m;
    const unsigned k = 1;
    m.try_emplace(k);
    return m.at(k)->n;
}

// rules: STN-121, STN-120, STN-89
// expect: not-stone: loans: dereferences 'a.first', which may be empty
unsigned swap_with_default(std::pair<P, unsigned>& a) {
    if (!a.first) return 0;
    std::pair<P, unsigned> b;
    std::swap(a, b);
    return a.first->n;
}

// rules: STN-121, STN-120, STN-89
// expect: not-stone: loans: dereferences a pointer, which may be null
unsigned pair_pointer_default() {
    const std::pair<const Item*, unsigned> p;
    return p.first->n;
}

// rules: STN-121, STN-120, STN-89
// expect: not-stone: loans: dereferences a pointer, which may be null
unsigned pair_other_pointer(const Item& x) {
    std::pair<const Item*, const Item*> p{};
    p.first = &x;
    return p.second->n;
}

// rules: STN-121, STN-120, STN-89
// expect: not-stone: loans: dereferences a pointer, which may be null
unsigned pair_owner_and_pointer() {
    const std::pair<P, const Item*> p{};
    return p.second->n;
}

// Kontroller: samma sak i en std-behållare underkänns.
// rules: STN-121, STN-120, STN-89
// expect: not-stone: loans: dereferences 'a[*]', which may be empty
unsigned array_braced() {
    const std::array<P, 1> a{};
    return a[0]->n;
}

// rules: STN-121, STN-120, STN-89
// expect: not-stone: loans: dereferences 'p', which may be null
unsigned local_pointer_braced() {
    const Item* p{};
    return p->n;
}

// rules: STN-121, STN-120, STN-89
// expect: not-stone: loans: dereferences a pointer, which may be null
unsigned pair_pointer_set(const Item& x) {
    std::pair<const Item*, unsigned> p{};
    p.first = &x;
    return p.first->n;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"pair_default", [] { return static_cast<int>(pair_default()); }},
    {"tuple_default", [] { return static_cast<int>(tuple_default()); }},
    {"variant_default", [] { return static_cast<int>(variant_default()); }},
    {"map_try_emplace_key_only", [] { return static_cast<int>(map_try_emplace_key_only()); }},
    {"swap_with_default", [] { std::pair<P, unsigned> a{std::make_unique<Item>(Item{1}), 0u}; return static_cast<int>(swap_with_default(a)); }},
    {"pair_pointer_default", [] { return static_cast<int>(pair_pointer_default()); }},
    {"pair_other_pointer", [] { Item x{1}; return static_cast<int>(pair_other_pointer(x)); }},
    {"pair_owner_and_pointer", [] { return static_cast<int>(pair_owner_and_pointer()); }},
    {"pair_pointer_set", [] { Item x{0}; return static_cast<int>(pair_pointer_set(x)); }})
#endif
