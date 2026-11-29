// make_unique_for_overwrite standardinitierar (STN-118). Hittat i en granskning
// (testsamlingen, false_stone_for_overwrite).
#include <memory>

// Stone utesluter läsning av obestämda värden: en lokal utan initierare och en
// konstruktor som lämnar ett fält oinitierat underkänns. std::make_unique_for_overwrite
// standardinitierar objektet ([unique.ptr.create]: `new T`, inte `new T()`), så
// för en skalär eller en struct utan initierare är värdet obestämt (MSan:
// use-of-uninitialized-value). Anropet godtogs som make_unique.

struct Item { unsigned n; };

// rules: STN-118
// expect: not-stone: std::make_unique_for_overwrite leaves unsigned int indeterminate
unsigned scalar() {
    const auto u = std::make_unique_for_overwrite<unsigned>();
    return *u;
}

// rules: STN-118
// expect: not-stone: std::make_unique_for_overwrite leaves Item indeterminate (trivial default constructor)
unsigned field() {
    const auto u = std::make_unique_for_overwrite<Item>();
    return u->n;
}

// rules: STN-118
// expect: not-stone: std::make_unique_for_overwrite leaves Item indeterminate (trivial default constructor)
unsigned copied() {
    const auto u = std::make_unique_for_overwrite<Item>();
    const Item i = *u;
    return i.n;
}

// Kontroll: make_unique värdeinitierar.
// rules: STN-118
// expect: stone: assuming
unsigned value_initialised() {
    const auto u = std::make_unique<Item>();
    return u->n;
}

// Kontroll: samma obestämda värde som lokal underkänns.
// rules: STN-118
// expect: not-stone: local variable 'i' is not initialized
unsigned local() {
    Item i;
    return i.n;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"scalar", [] { return static_cast<int>(scalar() % 2u); }},
    {"field", [] { return static_cast<int>(field() % 2u); }},
    {"copied", [] { return static_cast<int>(copied() % 2u); }},
    {"value_initialised", [] { return static_cast<int>(value_initialised()); }})
#endif
