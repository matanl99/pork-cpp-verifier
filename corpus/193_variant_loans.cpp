// Lån i std::variant (STN-119): mallargumenten är ett pack, som typreglerna
// inte packade upp, så varianten bar aldrig lån. Hittat i en granskning
// (testsamlingen, false_stone_variant_loan).
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

// STN-93: ett objekt som håller en vy lånar det vyn pekar på. Det gäller
// optional, expected, pair, tuple, array, behållare och unique_ptr, och nu
// också std::variant: vid konstruktion, tilldelning, kopiering och som fält
// (ASan: heap-use-after-free före rättningen).

#define GROW(s) (s) += "a much longer text that will reallocate the buffer"
#define READ(sv) ((sv).empty() ? 0u : static_cast<unsigned>((sv)[0]))

using Value = std::variant<unsigned, std::string_view>;

// rules: STN-119, STN-93
// expect: not-stone: loans: changes 's' while 'v' borrows 's[*]' and is used later
unsigned construct(std::string& s) {
    const Value v{std::string_view{s}};
    GROW(s);
    return v.index() == 1 ? READ(std::get<1>(v)) : 0u;
}

// rules: STN-119, STN-93
// expect: not-stone: loans: changes 's' while 'v' borrows 's[*]' and is used later
unsigned assign(std::string& s) {
    Value v{0u};
    const std::string_view sv = s;
    v = sv;
    GROW(s);
    const std::string_view* p = std::get_if<std::string_view>(&v);
    return p ? READ(*p) : 0u;
}

// rules: STN-119, STN-93
// expect: not-stone: loans: changes 's' while 'sv' borrows 's[*]' and is used later
unsigned copied_out(std::string& s) {
    const Value v{std::string_view{s}};
    const std::string_view* p = std::get_if<std::string_view>(&v);
    if (!p) return 0;
    const std::string_view sv = *p;
    GROW(s);
    return READ(sv);
}

// rules: STN-119, STN-93
// expect: not-stone: loans: changes 's' while 'w' borrows 's[*]' and is used later
unsigned copy_variant(std::string& s) {
    const Value v{std::string_view{s}};
    const Value w = v;
    GROW(s);
    return w.index() == 1 ? READ(std::get<1>(w)) : 0u;
}

// rules: STN-119, STN-93
// expect: not-stone: loans: changes 's' while 'v' borrows 's[*]' and is used later
unsigned only_view(std::string& s) {
    const std::variant<std::string_view> v{std::string_view{s}};
    GROW(s);
    return READ(std::get<0>(v));
}

struct Holder { Value v; };

// rules: STN-119, STN-93
// expect: not-stone: loans: changes 's' while 'h' borrows 's[*]' and is used later
unsigned in_struct(std::string& s) {
    const Holder h{std::string_view{s}};
    GROW(s);
    return h.v.index() == 1 ? READ(std::get<1>(h.v)) : 0u;
}

// rules: STN-119, STN-93
// expect: not-stone: loans: changes 'x' while 'v' borrows 'x[*]' and is used later
unsigned span_alternative(std::vector<unsigned>& x) {
    const std::variant<unsigned, std::span<const unsigned>> v{std::span<const unsigned>{x}};
    x.push_back(1);
    if (v.index() != 1) return 0;
    const std::span<const unsigned> sp = std::get<1>(v);
    return sp.empty() ? 0u : sp[0];
}

// Kontroll: samma sak med optional underkänns.
// rules: STN-119, STN-93
// expect: not-stone: loans: changes 's' while 'o' borrows 's[*]' and is used later
unsigned with_optional(std::string& s) {
    const std::optional<std::string_view> o{std::string_view{s}};
    GROW(s);
    return o ? READ(*o) : 0u;
}

// Kontroll: inget ändras medan v lånar s.
// rules: STN-119, STN-93
// expect: stone: assuming
unsigned unchanged(const std::string& s) {
    const Value v{std::string_view{s}};
    return v.index() == 1 ? READ(std::get<1>(v)) : 0u;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"construct", [] { std::string s(40, 'x'); return static_cast<int>(construct(s) != 'x'); }},
    {"assign", [] { std::string s(40, 'x'); return static_cast<int>(assign(s) != 'x'); }},
    {"copied_out", [] { std::string s(40, 'x'); return static_cast<int>(copied_out(s) != 'x'); }},
    {"copy_variant", [] { std::string s(40, 'x'); return static_cast<int>(copy_variant(s) != 'x'); }},
    {"only_view", [] { std::string s(40, 'x'); return static_cast<int>(only_view(s) != 'x'); }},
    {"in_struct", [] { std::string s(40, 'x'); return static_cast<int>(in_struct(s) != 'x'); }},
    {"span_alternative", [] { std::vector<unsigned> x{1u}; return static_cast<int>(span_alternative(x) != 1u); }},
    {"unchanged", [] { const std::string s(40, 'x'); return static_cast<int>(unchanged(s) != 'x'); }})
#endif
