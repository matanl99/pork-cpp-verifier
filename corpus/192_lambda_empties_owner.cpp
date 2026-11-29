// En lambda som tömmer en unique_ptr den fångar med referens (STN-116). Hittat
// i en granskning (testsamlingen, false_stone_lambda_empties_owner).
#include <memory>
#include <utility>

// STN-89: en std::unique_ptr som kan vara tom får inte avrefereras, och
// lånemodellen följer per plats om den kan vara tom. En lokal lambda som fångar
// pekaren (eller dess ägare) med referens och tömmer den följs inte: efter f()
// räknas p fortfarande som icke-tom, och p->n godkänns. Med en flytt eller swap
// i lambdan underkänns fallet ("passes 'q', which may be empty"), och samma
// lambda som lagrar ett lån följs sedan förra rättningen. Det är tömningen
// (reset, = nullptr, std::exchange, tilldelning av ett tomt objekt) som
// tappas.

struct Item { unsigned n; };
using P = std::unique_ptr<Item>;
struct Owner { P p; };

// rules: STN-116, STN-89
// expect: not-stone: loans: dereferences 'p', which may be empty
unsigned via_reset(P p) {
    if (!p) return 0;
    auto f = [&p] { p.reset(); };
    f();
    return p->n;
}

// rules: STN-116, STN-89
// expect: not-stone: loans: dereferences 'p', which may be empty
unsigned via_nullptr(P p) {
    if (!p) return 0;
    auto f = [&p] { p = nullptr; };
    f();
    return p->n;
}

// rules: STN-116, STN-89
// expect: not-stone: loans: dereferences 'p', which may be empty
unsigned via_exchange(P p) {
    if (!p) return 0;
    auto f = [&p] { return std::exchange(p, nullptr); };
    const P q = f();
    return p->n + (q ? q->n : 0u);
}

// rules: STN-116, STN-89
// expect: not-stone: loans: dereferences 'p', which may be empty
unsigned nested(P p) {
    if (!p) return 0;
    auto f = [&] { auto g = [&] { p.reset(); }; g(); };
    f();
    return p->n;
}

// rules: STN-116, STN-89
// expect: not-stone: loans: dereferences 'o.p', which may be empty
unsigned field(Owner& o) {
    if (!o.p) return 0;
    auto f = [&o] { o.p.reset(); };
    f();
    return o.p->n;
}

// rules: STN-116, STN-89
// expect: not-stone: loans: dereferences 'o.p', which may be empty
unsigned whole_owner(Owner& o) {
    if (!o.p) return 0;
    auto f = [&o] { o = Owner{}; };
    f();
    return o.p->n;
}

// Kontroll: samma tömning utan lambda underkänns.
// rules: STN-116, STN-89
// expect: not-stone: loans: dereferences 'p', which may be empty
unsigned direct(P p) {
    if (!p) return 0;
    p.reset();
    return p->n;
}

// Kontroll: lambdan rör inte p.
// rules: STN-116, STN-89
// expect: stone: assuming
unsigned untouched(P p) {
    if (!p) return 0;
    unsigned k = 0;
    auto f = [&k] { k = 1; };
    f();
    return p->n + k;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"via_reset", [] { return static_cast<int>(via_reset(std::make_unique<Item>(Item{7})) != 7u); }},
    {"via_nullptr", [] { return static_cast<int>(via_nullptr(std::make_unique<Item>(Item{7})) != 7u); }},
    {"via_exchange", [] { return static_cast<int>(via_exchange(std::make_unique<Item>(Item{7})) != 7u); }},
    {"nested", [] { return static_cast<int>(nested(std::make_unique<Item>(Item{7})) != 7u); }},
    {"field", [] { Owner o{std::make_unique<Item>(Item{7})}; return static_cast<int>(field(o) != 7u); }},
    {"whole_owner", [] { Owner o{std::make_unique<Item>(Item{7})}; return static_cast<int>(whole_owner(o) != 7u); }},
    {"untouched", [] { return static_cast<int>(untouched(std::make_unique<Item>(Item{7})) != 8u); }})
#endif
