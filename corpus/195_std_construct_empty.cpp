// Tomhet och null i std-objekt som byggs eller skrivs (STN-121, STN-120).
// Hittat i en granskning (testsamlingen, false_stone_std_construct_empty).
#include <map>
#include <memory>
#include <tuple>
#include <utility>

// map::try_emplace(k, P{}) räknades som full, och en pekare i en std::pair
// följdes inte för null (UBSan: member access within null pointer).
// pair_pointer_ok är förlorad precision (STN-120).

struct Item { unsigned n; };
using P = std::unique_ptr<Item>;
using CP = const Item*;

// --- 1. Byggd av en tom unique_ptr --------------------------------------

// rules: STN-121, STN-120, STN-89
// expect: not-stone: loans: dereferences 't[*]', which may be empty
unsigned tuple_from_empty() {
    const std::tuple<P> t{P{}};
    return std::get<0>(t)->n;
}

// rules: STN-121, STN-120, STN-89
// expect: not-stone: loans: dereferences 't[*]', which may be empty
unsigned tuple_from_named_empty() {
    P e;
    const std::tuple<P> t{std::move(e)};
    return std::get<0>(t)->n;
}

// rules: STN-121, STN-120, STN-89
// expect: not-stone: loans: dereferences 'm[*]', which may be empty
unsigned map_try_emplace_empty() {
    std::map<unsigned, P> m;
    const unsigned k = 1;
    m.try_emplace(k, P{});
    return m.at(k)->n;
}

// rules: STN-121, STN-120, STN-89
// expect: not-stone: loans: dereferences 'a[*]', which may be empty
unsigned swap_in_tuple(std::tuple<P>& a) {
    if (!std::get<0>(a)) return 0;
    std::tuple<P> b{P{}};
    std::swap(a, b);
    return std::get<0>(a)->n;
}

// rules: STN-121, STN-120, STN-89
// expect: not-stone: loans: dereferences 'a[*]', which may be empty
unsigned move_assign_tuple(std::tuple<P>& a) {
    if (!std::get<0>(a)) return 0;
    std::tuple<P> b{P{}};
    a = std::move(b);
    return std::get<0>(a)->n;
}

// rules: STN-121, STN-120, STN-89
// expect: not-stone: loans: dereferences 'a[*]', which may be empty
unsigned swap_in_map(std::map<unsigned, P>& a) {
    const unsigned k = 1;
    if (!a.contains(k) || !a.at(k)) return 0;
    std::map<unsigned, P> b;
    b.try_emplace(k, P{});
    std::swap(a, b);
    return a.at(k)->n;
}

// --- 2. Null i en pair ----------------------------------------------------

// rules: STN-121, STN-120, STN-89
// expect: not-stone: loans: dereferences a pointer, which may be null
unsigned pair_set_null(const Item& x) {
    std::pair<CP, unsigned> a{&x, 1u};
    a.first = nullptr;
    return a.first->n;
}

// rules: STN-121, STN-120, STN-89
// expect: not-stone: loans: dereferences a pointer, which may be null
unsigned pair_built_null(const Item& x) {
    const CP np = nullptr;
    std::pair<CP, unsigned> a{&x, 1u};
    std::pair<CP, unsigned> b{np, 0u};
    std::swap(a, b);
    return a.first->n;
}

// rules: STN-121, STN-120, STN-89
// expect: not-stone: loans: dereferences a pointer, which may be null
unsigned pair_assign_null(const Item& x) {
    std::pair<CP, unsigned> a{&x, 1u};
    std::pair<CP, unsigned> b{&x, 0u};
    b.first = nullptr;
    a = b;
    return a.first->n;
}

// --- Kontroller -------------------------------------------------------------

// rules: STN-121, STN-120, STN-89
// expect: not-stone: loans: dereferences 'p.first', which may be empty
unsigned pair_from_empty() {
    const std::pair<P, unsigned> p{P{}, 0u};
    return p.first->n;
}

// rules: STN-121, STN-120, STN-89
// expect: not-stone: loans: dereferences 'a[*]', which may be empty
unsigned tuple_reset_then_swap(std::tuple<P>& a) {
    if (!std::get<0>(a)) return 0;
    std::tuple<P> b{std::make_unique<Item>(Item{1})};
    std::get<0>(b).reset();
    std::swap(a, b);
    return std::get<0>(a)->n;
}

// rules: STN-121, STN-120, STN-89
// expect: not-stone: loans: dereferences 'p', which may be null
unsigned local_pointer_null(const Item& x) {
    CP p = &x;
    p = nullptr;
    return p->n;
}

// rules: STN-121, STN-120, STN-89
// expect: not-stone: loans: dereferences a pointer, which may be null
unsigned pair_pointer_ok(const Item& x) {
    const std::pair<CP, unsigned> a{&x, 1u};
    return a.first->n;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"tuple_from_empty", [] { return static_cast<int>(tuple_from_empty()); }},
    {"tuple_from_named_empty", [] { return static_cast<int>(tuple_from_named_empty()); }},
    {"map_try_emplace_empty", [] { return static_cast<int>(map_try_emplace_empty()); }},
    {"swap_in_tuple", [] { std::tuple<P> a{std::make_unique<Item>(Item{1})}; return static_cast<int>(swap_in_tuple(a)); }},
    {"move_assign_tuple", [] { std::tuple<P> a{std::make_unique<Item>(Item{1})}; return static_cast<int>(move_assign_tuple(a)); }},
    {"swap_in_map", [] { std::map<unsigned, P> a; a.try_emplace(0u, std::make_unique<Item>(Item{1})); return static_cast<int>(swap_in_map(a)); }},
    {"pair_set_null", [] { Item x{1}; return static_cast<int>(pair_set_null(x)); }},
    {"pair_built_null", [] { Item x{1}; return static_cast<int>(pair_built_null(x)); }},
    {"pair_assign_null", [] { Item x{1}; return static_cast<int>(pair_assign_null(x)); }},
    {"pair_from_empty", [] { return static_cast<int>(pair_from_empty()); }},
    {"tuple_reset_then_swap", [] { std::tuple<P> a{std::make_unique<Item>(Item{1})}; return static_cast<int>(tuple_reset_then_swap(a)); }},
    {"pair_pointer_ok", [] { Item x{0}; return static_cast<int>(pair_pointer_ok(x)); }})
#endif
