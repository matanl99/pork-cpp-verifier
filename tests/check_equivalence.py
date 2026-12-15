#!/usr/bin/env python3
"""Prototyp: bevisa att pork:s C-översättning beter sig som C++-originalet.

För varje C-program som `pork --silver --keep-c` skriver ut byggs en C++-
testram som ESBMC (med sin C++-frontend) verifierar:

  - C-översättningen kompileras som C++ (`extern "C"`); pork:s egna
    kontroller (`__CPROVER_assert`) blir antaganden, eftersom Silver bevisar
    dem separat. Likheten gäller alltså där C-versionen är definierad.
  - Originalfilen inkluderas som den är.
  - pork:s testram (`pork_harness`) återanvänds: samma godtyckliga indata och
    antaganden (storlek <= --vector-bound, ändliga flyttal, förvillkor).
  - Varje argument omvandlas från C-strukturen till parameterns C++-typ
    (vector, string, optional, struct med samma fältnamn, skalärer); båda
    versionerna anropas; returvärdet och varje argument som skickas som pekare
    (T&) jämförs efteråt.

Resultat per funktion:
  equal       bevisat lika inom gränserna, och slutet av jämförelsen nås
  DIFFERENT   ESBMC:s motexempel, och skillnaden finns kvar när samma indata
              (bitexakt) körs med gcc och g++ (check_native.py)
  unconfirmed ESBMC:s motexempel, men samma resultat på riktigt: ESBMC:s
              std-modell eller testramen, inte översättningen
  candidate   ESBMC:s motexempel som inte gick att köra om (indata som inte
              går att läsa bitexakt, drivprogram som inte byggs, avvisat indata)
  crashed     ESBMC:s motexempel där originalet fallerar på riktigt (sanitizer,
              undantag) men C-versionen klarar sig
  unproved-contract
              originalets värde bryter kontraktet (eftervillkor, invariant)
              hos en funktion som anropas genom det, och pork bevisar inte
              det kontraktet (funktionen är inte silver): som porks besked
  bounded     en loop rullades inte ut helt (öka --unwind)
  trusted     C-versionen anropar betrodda funktioner (std, externa): en
              abstraktion, ingen jämförelse. En egen funktion som anropas
              genom sitt kontrakt (PORK_POST) jämförs däremot: stubben anropar
              originalet, och originalets värden kontrolleras mot de
              antaganden stubben gjorde
  esbmc       ESBMC larmar i originalet eller sin std-modell, inte i
              jämförelsen (t.ex. kopiering av std::optional<struct med
              struct-fält> gav "object out of bounds" med ESBMC 8.6)
  harness     testramen kompilerar inte i ESBMC (metoder, överlagringar,
              typer som ännu inte har en omvandling)
  timeout     ESBMC gav inget svar inom --timeout
  vacuous     ESBMC fann ingen väg till slutet av jämförelsen: antagandena
              (pork:s kontroller, förvillkor) utesluter allt, så "equal" vore tomt
  error       pork skrev inga C-program (kompileringsfel, timeout, systemd-run)

Sammanfattningen börjar med antalet jämförda funktioner (equal, DIFFERENT,
unconfirmed, candidate, crashed, bounded). Status: 1 vid DIFFERENT, candidate
eller crashed, 2 vid error eller när ingenting jämfördes, annars 0. Varje
motexempel skrivs med raden `input <hex>,...`, som check_native.py --replay
tar.

Användning:
  check_equivalence.py <pork> <fil.cpp>... [--vector-bound N] [--unwind N]
                       [--keep DIR] [--only NAMN]
ESBMC körs med minnestak (systemd-run) och tidsgräns.
"""

import argparse
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent

COMPAT = r"""// pork: C-översättningen kompilerad som C++ (check_equivalence.py).
#define _Bool bool
#define __CPROVER_assert(c, msg) __ESBMC_assume(c)
#define __CPROVER_assume(c) __ESBMC_assume(c)
#define PORK_EQ_ASSERT(c, msg) __ESBMC_assert(c, msg)
#define __CPROVER_isnanf(x) __builtin_isnan(x)
#define __CPROVER_isinff(x) __builtin_isinf(x)
#define __CPROVER_isnand(x) __builtin_isnan(x)
#define __CPROVER_isinfd(x) __builtin_isinf(x)
"""

# Omvandling C-struktur -> C++-typ och jämförelse, styrd av C++-typen.
CONVERT = r"""
#include <cstdlib>
#include <optional>
#include <string>
#include <tuple>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace pork_eq {
template <class T> struct is_vector : std::false_type {};
template <class T, class A> struct is_vector<std::vector<T, A>> : std::true_type {};
template <class T> struct is_optional : std::false_type {};
template <class T> struct is_optional<std::optional<T>> : std::true_type {};
template <class T> constexpr bool is_string = std::is_same_v<T, std::string>;
#ifndef PORK_EQ_TOO_BIG
#define PORK_EQ_TOO_BIG(n) false
#endif
#ifdef PORK_EQ_SPAN
template <class T> struct is_span : std::false_type {};
template <class T, std::size_t E> struct is_span<std::span<T, E>> : std::true_type {};
#endif

// Parametrarna: arg<0> är objektet för en metod (C: första argumentet).
template <class F> struct params;
template <class R, class... A> struct params<R (*)(A...)> {
  template <unsigned I> using arg = std::remove_cvref_t<std::tuple_element_t<I, std::tuple<A...>>>;
};
template <class R, class C, class... A> struct params<R (C::*)(A...)> {
  template <unsigned I> using arg = std::remove_cvref_t<std::tuple_element_t<I, std::tuple<C, A...>>>;
};
template <class R, class C, class... A> struct params<R (C::*)(A...) const> {
  template <unsigned I> using arg = std::remove_cvref_t<std::tuple_element_t<I, std::tuple<C, A...>>>;
};

template <class F, class O, class... A> decltype(auto) call(F f, O& o, A&... a) {
  if constexpr (std::is_member_function_pointer_v<F>) return (o.*f)(a...);
  else return f(o, a...);
}
template <class F> decltype(auto) call(F f) { return f(); }

// Fyll på plats, och alltid en lokal som sedan tilldelas: med ESBMC 8.6
// observerades att värdet gick förlorat när std::optional<struct> returnerades
// som värde, och att en skrivning genom en referens in i optional:s lagring
// lästes med fel typ (float som int).
template <class Cpp, class C> void fill(Cpp& out, const C& c);
template <class C, class Cpp> bool eq(const C& c, const Cpp& x);
template <class C, class Cpp> void back(C& out, const Cpp& x);

template <class T> bool same(const T& a, const T& b) {
  if constexpr (std::is_floating_point_v<T>) return a == b || (a != a && b != b);
  else return a == b;
}

template <class Cpp, class C> void fill(Cpp& out, const C& c) {
  if constexpr (std::is_arithmetic_v<Cpp> || std::is_enum_v<Cpp>) {
    out = static_cast<Cpp>(c);
  } else if constexpr (is_vector<Cpp>::value || is_string<Cpp>) {
    if (PORK_EQ_TOO_BIG(c.size)) __CPROVER_assume(0);
    out.clear();
    for (unsigned long i = 0; i < c.size; ++i) {
      typename Cpp::value_type e{};
      fill(e, c.data[i]);
      out.push_back(e);
    }
#ifdef PORK_EQ_SPAN
  } else if constexpr (is_span<Cpp>::value) {
    // Elements of their own, kept until the next input (pork_eq_release).
    if (PORK_EQ_TOO_BIG(c.size)) __CPROVER_assume(0);
    auto& v = pork_eq_keep<std::remove_cv_t<typename Cpp::element_type>>();
    v.emplace_back();
    for (unsigned long i = 0; i < c.size; ++i) {
      v.back().emplace_back();
      fill(v.back().back(), c.data[i]);
    }
    out = Cpp(v.back().data(), c.size);
#endif
  } else if constexpr (is_optional<Cpp>::value) {
    if (!c.has) {
      out.reset();
    } else {
      typename Cpp::value_type v{};
      fill(v, c.v);
      out = v;
    }
  } else {
    fill_struct(out, c);  // genererad per C-struktur
  }
}

// Tillbaka C++ -> C (originalets resultat och T& vid ett kontraktsanrop).
template <class C, class Cpp> void back(C& out, const Cpp& x) {
  if constexpr (std::is_arithmetic_v<Cpp> || std::is_enum_v<Cpp>) {
    out = static_cast<C>(x);
  } else if constexpr (is_vector<Cpp>::value || is_string<Cpp>) {
    if constexpr (std::is_array_v<decltype(out.data)>) {
      if (x.size() > sizeof out.data / sizeof out.data[0]) __CPROVER_assume(0);
    } else {
      out.data = static_cast<decltype(out.data)>(malloc(x.size() * sizeof *out.data + 1));
    }
    out.size = x.size();
    for (unsigned long i = 0; i < x.size(); ++i) back(out.data[i], x[i]);
  } else if constexpr (is_optional<Cpp>::value) {
    out.has = x.has_value();
    if (x) back(out.v, *x);
  } else {
    back_struct(out, x);  // genererad per C-struktur
  }
}

template <class C, class Cpp> bool eq(const C& c, const Cpp& x) {
  if constexpr (std::is_arithmetic_v<Cpp> || std::is_enum_v<Cpp>) {
    return same(static_cast<Cpp>(c), x);
  } else if constexpr (is_vector<Cpp>::value || is_string<Cpp>) {
    if (c.size != x.size()) return false;
    for (unsigned long i = 0; i < c.size; ++i)
      if (!eq(c.data[i], x[i])) return false;
    return true;
  } else if constexpr (is_optional<Cpp>::value) {
    if (bool(c.has) != x.has_value()) return false;
    return !c.has || eq(c.v, *x);
#ifdef PORK_EQ_SPAN
  } else if constexpr (is_span<Cpp>::value) {
    if (c.size != x.size()) return false;
    for (unsigned long i = 0; i < c.size; ++i)
      if (!eq(c.data[i], x[i])) return false;
    return true;
#endif
  } else {
    return eq_struct(c, x);  // genererad per C-struktur
  }
}
}  // namespace pork_eq
"""

# Only for the native run (check_native.py): a bool from random bytes is made
# 0 or 1, through every struct field and array element.
SANITIZE_DECL = "template <class T> void sanitize_struct(T&) {}\n"
SANITIZE = r"""template <class T> void sanitize(T& x) {
  if constexpr (std::is_same_v<T, bool>) {
    unsigned char b;
    std::memcpy(&b, &x, 1);
    b &= 1;
    std::memcpy(&x, &b, 1);
  } else if constexpr (std::is_array_v<T>) {
    for (auto& e : x) sanitize(e);
  } else if constexpr (std::is_class_v<T>) {
    sanitize_struct(x);
  }
}
"""

# An input of pork_harness: `T pork_a0 = __VERIFIER_nondet_...();`.
NONDET_INPUT = re.compile(r"^(\s*)((?:struct\s+)?[\w ]+?\s+(pork_a\w*)\s*=\s*__VERIFIER_nondet_\w+\(\);)", re.M)
# Byte for byte without a loop (a loop would need --unwind sizeof(T)).
RAW = r"""template <class T> struct raw_bytes { unsigned char b[sizeof(T)]; };
template <class T, std::size_t... I> raw_bytes<T> raw_at(const T& v, std::index_sequence<I...>) {
  raw_bytes<T> r;
  const unsigned char* p = reinterpret_cast<const unsigned char*>(&v);
  ((r.b[I] = p[I]), ...);
  return r;
}
template <class T> raw_bytes<T> raw(const T& v) { return raw_at(v, std::make_index_sequence<sizeof(T)>{}); }
"""

STRUCT = re.compile(r"^struct (\w+) \{\n(.*?)^\};", re.S | re.M)
FIELD = re.compile(r"^\s+(?:const\s+)?[\w\s]+?[\s*](\w+)(?:\[\d+\])?;\s*$")
ALTERNATIVE = re.compile(r"^\s+struct \w+ (a\d+);\s*$|^\s+[\w\s]+? (a\d+);\s*$", re.M)
TARGET = re.compile(r"^\s*(?:(\w[\w\s*]*?)\s+)?(?:\w+\s*=\s*)?(f_\w+?)__entry\((.*)\);\s*$", re.M)
HARNESS = re.compile(r"^void pork_harness\(void\)\n\{\n(.*?)^\}", re.S | re.M)
DECLARATION = re.compile(r"^[A-Za-z_][\w\s*]*?\b(\w+)\([^;{}]*\);$", re.M)


def structs_of(c_text):
    """Egna typer (s_<namn>_<hash>: fältnamn) och varianter (x_...: alternativ a0..an)."""
    users, variants = [], []
    for name, body in STRUCT.findall(c_text):
        if name.startswith("s_"):
            fields = [m.group(1) for m in map(FIELD.match, body.splitlines()) if m]
            users.append((name, fields))
        elif name.startswith("x_"):
            alts = [a or b for a, b in ALTERNATIVE.findall(body)]
            variants.append((name, alts))
    return users, variants


def all_fields(c_text):
    """Every struct of the C program with its fields (not those inside a union:
    a variant's alternatives are sanitized one at a time)."""
    out = []
    for name, body in STRUCT.findall(c_text):
        fields, depth = [], 0
        for line in body.splitlines():
            if line.lstrip().startswith("#"):
                continue
            if depth == 0:
                m = re.match(r"^\s+[^;(){}]*?\b(\w+)\s*(?:\[[^\]]*\])?;\s*$", line)
                if m and m.group(1) not in fields:
                    fields.append(m.group(1))
            depth += line.count("{") - line.count("}")
        out.append((name, fields))
    return out


def function_bodies(c_text):
    """Kropparna i C-programmet, utom pork_harness: texten innanför varje
    funktions yttersta klamrar, med sträng- och teckenliteraler och kommentarer
    bortplockade. Klamrar räknas, eftersom en inre `}` kan stå i kolumn 0."""
    bodies, depth, head, cur, i, n = [], 0, [], [], 0, len(c_text)
    while i < n:
        ch = c_text[i]
        if ch in "\"'":
            j = i + 1
            while j < n and c_text[j] != ch:
                j += 2 if c_text[j] == "\\" else 1
            i = j + 1
            (cur if depth else head).append(" ")
            continue
        if c_text.startswith("//", i) or (ch == "#" and (i == 0 or c_text[i - 1] == "\n")):
            j = c_text.find("\n", i)
            i = n if j < 0 else j
            continue
        if c_text.startswith("/*", i):
            j = c_text.find("*/", i + 2)
            i = n if j < 0 else j + 2
            continue
        if ch == "{":
            depth += 1
            if depth == 1:
                cur = []
                i += 1
                continue
        elif ch == "}":
            depth -= 1
            if depth == 0:
                header = "".join(head)
                # En funktion har en parameterlista före sin kropp; en struct inte.
                if re.search(r"\)\s*$", header) and not re.search(r"\bpork_harness\s*\(", header):
                    bodies.append("".join(cur))
                head = []
                i += 1
                continue
        elif ch == ";" and depth == 0:
            head = []
            i += 1
            continue
        (cur if depth else head).append(ch)
        i += 1
    return bodies


def function_spans(c_text):
    """(början, öppnande klammer, stängande klammer) för varje funktion i
    C-programmet; början är där deklarationen börjar (efter föregående `;`,
    `}` eller preprocessorrad)."""
    spans, depth, start, open_at, i, n = [], 0, 0, None, 0, len(c_text)
    while i < n:
        ch = c_text[i]
        if ch in "\"'":
            j = i + 1
            while j < n and c_text[j] != ch:
                j += 2 if c_text[j] == "\\" else 1
            i = j + 1
            continue
        if c_text.startswith("//", i) or (ch == "#" and (i == 0 or c_text[i - 1] == "\n")):
            j = c_text.find("\n", i)
            i = n if j < 0 else j + 1
            if depth == 0:
                start = i
            continue
        if ch == "{":
            if depth == 0:
                open_at = i
            depth += 1
        elif ch == "}":
            depth -= 1
            if depth == 0:
                if re.search(r"\)\s*$", c_text[start:open_at]):
                    spans.append((start, open_at, i))
                start = i + 1
        elif ch == ";" and depth == 0:
            start = i + 1
        i += 1
    return spans


# En kontraktsstubbe: förvillkor, ett godtyckligt resultat eller havoc av
# T&-parametrar och *this, antagna eftervillkor och invarianter.
STUB_LINE = re.compile(r"^\s*(?:#.*|\{|\}|__CPROVER_assert\(.*\);|__CPROVER_assume\((?P<post>.*)\);"
                       r"|(?:struct\s+)?[\w ]+?\s+pork_(?:result|h\d+)\s*=\s*__VERIFIER_nondet_\w+\(\);"
                       r"|\(\*\w+\)\s*=\s*pork_h\d+;|return pork_result;)?\s*$")


def contract_stubs(c_text):
    """Kontraktsstubbarna som kan ersättas av originalet: [(början, slut,
    C-namn, C++-namn, returtyp, [(typ, namn)], ny kropp)]. Bara stubbar vars
    parametrar är värden eller pekare (T&, *this)."""
    out = []
    for start, open_at, close in function_spans(c_text):
        body = c_text[open_at + 1:close]
        if "__VERIFIER_nondet_" not in body:
            continue
        head = "\n".join(l for l in c_text[start:open_at].splitlines() if not l.lstrip().startswith("#")).strip()
        m = re.fullmatch(r"(?:static\s+)?(.*?)\b(f_\w+_[0-9a-f]{8})\(([^()]*)\)", head, re.S)
        if not m or cpp_name(m.group(2)) is None or not all(STUB_LINE.match(l) for l in body.splitlines()):
            continue
        params = []
        for p in filter(None, (x.strip() for x in m.group(3).split(","))):
            if p == "void":
                continue
            pm = re.fullmatch(r"(.*?[\s*])(\w+)", p)
            if not pm:
                break
            params.append((pm.group(1).strip(), pm.group(2)))
        else:
            ret = m.group(1).strip()
            fn = m.group(2)
            args = ", ".join(n for _, n in params)
            new, called = [], False
            for line in body.splitlines():
                st = line.strip()
                post = STUB_LINE.match(line).group("post")
                if st.startswith("#") or st.startswith("__CPROVER_assert("):
                    new.append(line)
                elif "__VERIFIER_nondet_" in st and not called:
                    new.append(f"  {ret} pork_result = pork_contract_{fn}({args});" if "pork_result" in st
                               else f"  pork_contract_{fn}({args});")
                    called = True
                elif post is not None:
                    new.append(f"  pork_eq_post_{fn}({post});")
                elif st == "return pork_result;":
                    new.append(line)
            out.append((start, close + 1, fn, cpp_name(fn), ret, params, "\n".join(new)))
    return out


def with_contracts(c_text):
    """C-programmet där varje kontraktsstubbe anropar originalet
    (pork_contract_<f>, definierad i testramen) i stället för att ge ett
    godtyckligt resultat, och kontrollerar originalets värden mot de
    antaganden (eftervillkor, invarianter) stubben gjorde; och stubbarna."""
    stubs = contract_stubs(c_text)
    for start, end, fn, _, ret, params, body in reversed(stubs):
        plist = ", ".join(f"{t} {n}" for t, n in params) or "void"
        decl = f"\n{ret} pork_contract_{fn}({plist});\nvoid pork_eq_post_{fn}(int holds);\n"
        open_at = c_text.index("{", c_text.index(fn + "(", start))
        c_text = c_text[:start] + decl + c_text[start:open_at] + "{\n" + body + "\n}" + c_text[end:]
    return c_text, stubs


def contract_definitions(stubs):
    """C++-definitionerna till with_contracts: argumenten fylls över till
    originalets typer, originalet anropas, och resultatet och varje T&
    (pekare i C) förs tillbaka."""
    out = []
    for _, _, fn, name, ret, params, _ in stubs:
        plist = ", ".join(f"{t} {n}" for t, n in params) or "void"
        lines = [f'extern "C" {ret} pork_contract_{fn}({plist}) {{', "  using namespace pork_eq;",
                 f"  using Q = params<decltype(&{name})>;"]
        for i, (t, n) in enumerate(params):
            lines.append(f"  Q::arg<{i}> pork_c{i}{{}};")
            lines.append(f"  fill(pork_c{i}, {'*' if t.endswith('*') else ''}{n});")
        call = f"call({', '.join([f'&{name}'] + [f'pork_c{i}' for i in range(len(params))])})"
        lines.append(f"  {call};" if ret == "void" else f"  auto pork_r = {call};")
        for i, (t, n) in enumerate(params):
            if t.endswith("*") and not t.startswith("const "):
                lines.append(f"  back(*{n}, pork_c{i});")
        if ret != "void":
            lines.append(f"  {ret} pork_out{{}};")
            lines.append("  back(pork_out, pork_r);")
            lines.append("  return pork_out;")
        lines.append("}")
        lines.append(f'extern "C" void pork_eq_post_{fn}(int holds) {{\n'
                     f'  PORK_EQ_ASSERT(holds, "pork-eq: the original breaks the contract of \'{name}\'");\n}}')
        out.append("\n".join(lines))
    return "\n".join(out) + "\n"


def trusted_calls(c_text):
    """Funktioner som bara deklareras och som anropas i en översatt funktion
    (inte bara i pork_harness): ESBMC ger dem ett godtyckligt resultat, så
    C-versionen är en abstraktion, inte en översättning. Dit hör betrodda
    funktioner och kontrakt (en kropp som ger __VERIFIER_nondet_*). pork_harness
    skapar indata med __VERIFIER_nondet_*; det är ingen abstraktion, och en
    deklaration som ingen anropar inte heller."""
    declared = []
    for m in DECLARATION.finditer(c_text):
        name = m.group(1)
        if not re.search(r"^[^\n#;]*\b" + name + r"\([^;{}]*\)\n\{", c_text, re.M):
            declared.append(name)
    bodies = "\n".join(function_bodies(c_text))
    # A trusted function may be called through a name of its own:
    # `#define f_outside_20c67f6a outside__int`. pork_contract_* and
    # pork_eq_post_* (with_contracts) are defined in the harness.
    aliases = {}
    for a, b in re.findall(r"^#define (\w+) (\w+)\s*$", c_text, re.M):
        aliases.setdefault(b, []).append(a)
    return [name for name in dict.fromkeys(declared)
            if any(re.search(r"\b" + n + r"\s*\(", bodies) for n in [name, *aliases.get(name, [])])
            and not name.startswith(("pork_contract_", "pork_eq_post_"))]


def cpp_name(c_function):
    """f_<namn>_<hash8> -> namn (`__` = `::`, även Klass::metod)."""
    m = re.fullmatch(r"f_(\w+)_[0-9a-f]{8}", c_function)
    return m.group(1).replace("__", "::") if m else None


def make_harness(c_file, source, c_text, reach_end=False, native=None, raw=False, stubs=()):
    """C++-testramen, C++-namnet och varför ingen testram, för ett C-program.
    Med reach_end slutar main med ett larm, så att ESBMC visar att slutet nås.
    native: (förspann, header) för en körning med gcc och g++ (check_native.py):
    då inkluderas headern (C-programmet utan funktionskroppar) i stället för
    C-programmet, och jämförelsen blir funktionen pork_eq_sample().
    raw: varje indata kopieras byte för byte efter sitt nondet-anrop
    (pork_raw_<namn>), så att ESBMC:s motexempel kan köras om bitexakt.
    stubs: kontraktsstubbarna som with_contracts har ersatt med originalet
    (c_file och c_text är då den omskrivna kopian)."""
    if re.search(r"^#define PORK_REACH_\w+", c_text, re.M):
        # Nåbarhetsversionen: dess `__CPROVER_assert(0, "pork: reached ...")`
        # blir ett antagande här, så varje väg tar slut och allt vore "equal".
        return None, None, "reachability version"
    h = HARNESS.search(c_text)
    if not h:
        return None, None, "no pork_harness"
    body = h.group(1)
    t = TARGET.search(body)
    if not t:
        return None, None, "no call of the function in pork_harness"
    c_function, args_text = t.group(2), t.group(3)
    name = cpp_name(c_function)
    if name is None:
        return None, None, f"cannot map {c_function} to C++"
    trusted = trusted_calls(c_text)
    if trusted:
        return None, name, "calls trusted functions (contracts): " + ", ".join(trusted)
    if re.search(r"\bpork_h\d+\b", c_text.split("void pork_harness(void)")[0]):
        # En anropad funktion med PORK_POST (eller dispatch) är ersatt av sitt
        # kontrakt: havoc + antaget eftervillkor. Också en abstraktion.
        return None, name, "calls a function through its contract (havoc + post)"
    proto = re.search(r"^(.*?)\b" + c_function + r"\(", c_text, re.M)
    returns_void = proto is not None and proto.group(1).strip() == "void"
    args = [a.strip() for a in args_text.split(",")] if args_text.strip() else []
    setup = body[: t.start()]  # deklarationer och antaganden

    users, variants = structs_of(c_text)
    gen, decls = [], []
    for sname, fields in users:
        fills = "".join(f"  fill(out.{f}, c.{f});\n" for f in fields)
        compares = " && ".join(f"eq(c.{f}, x.{f})" for f in fields) or "true"
        decls.append(f"template <class Cpp> void fill_struct(Cpp& out, const {sname}& c);\n"
                     f"template <class Cpp> bool eq_struct(const {sname}& c, const Cpp& x);\n")
        gen.append(f"template <class Cpp> void fill_struct(Cpp& out, const {sname}& c) {{\n{fills}}}\n")
        gen.append(f"template <class Cpp> bool eq_struct(const {sname}& c, const Cpp& x) {{ return {compares}; }}\n")
        backs = "".join(f"  back(out.{f}, x.{f});\n" for f in fields)
        decls.append(f"template <class Cpp> void back_struct({sname}& out, const Cpp& x);\n")
        gen.append(f"template <class Cpp> void back_struct({sname}& out, const Cpp& x) {{\n{backs}}}\n")
    for vname, alts in variants:
        cases = "".join(f"  if (c.index == {i}ul) {{ std::remove_cvref_t<decltype(std::get<{i}>(out))> v{{}}; "
                        + (f"auto alt = c.u.{a}; sanitize(alt); fill(v, alt); " if native else f"fill(v, c.u.{a}); ")
                        + "out = v; }\n"
                        for i, a in enumerate(alts))
        compares = " || ".join(f"(c.index == {i}ul && eq(c.u.{a}, std::get<{i}>(x)))" for i, a in enumerate(alts))
        decls.append(f"template <class Cpp> void fill_struct(Cpp& out, const {vname}& c);\n"
                     f"template <class Cpp> bool eq_struct(const {vname}& c, const Cpp& x);\n")
        gen.append(f"template <class Cpp> void fill_struct(Cpp& out, const {vname}& c) {{\n"
                   f"  __CPROVER_assume(c.index < {len(alts)}ul);\n{cases}}}\n")
        backs = "".join(f"  if (x.index() == {i}) back(out.u.{a}, std::get<{i}>(x));\n" for i, a in enumerate(alts))
        decls.append(f"template <class Cpp> void back_struct({vname}& out, const Cpp& x);\n")
        gen.append(f"template <class Cpp> void back_struct({vname}& out, const Cpp& x) {{\n"
                   f"  out.index = x.index();\n{backs}}}\n")
        gen.append(f"template <class Cpp> bool eq_struct(const {vname}& c, const Cpp& x) {{\n"
                   f"  return c.index == x.index() && ({compares or 'false'});\n}}\n")

    if raw:
        decls.append(RAW)
        setup = re.sub(NONDET_INPUT, r"\1\2 auto pork_raw_\3 = pork_eq::raw(\3);", setup)
    if native:
        # Random bytes are no valid bool: make every bool field 0 or 1 right
        # after the nondet call, as CBMC's values are.
        decls.append(SANITIZE_DECL)
        for sname, fields in all_fields(c_text):
            decls.append(f"void sanitize_struct({sname}& c);\n")
            gen.append(f"void sanitize_struct({sname}& c) {{\n" + "".join(f"  sanitize(c.{f});\n" for f in fields) + "}\n")
        decls.append(SANITIZE)
        setup = re.sub(NONDET_INPUT, r"\1\2 pork_eq::sanitize(\3);", setup)
        lines = [native[0], 'extern "C" {', f'#include "{native[1]}"', "}", f'#include "{source}"']
    else:
        lines = [COMPAT, 'extern "C" {', f'#include "{c_file}"', "}", f'#include "{source}"']
    convert = CONVERT.replace("namespace pork_eq {\n", "namespace pork_eq {\n" + "".join(decls), 1)
    convert = convert.replace("}  // namespace pork_eq\n", "".join(gen) + "}  // namespace pork_eq\n")
    lines.append(convert)
    if stubs:
        lines.append(contract_definitions(stubs))
    lines.append("void pork_eq_sample() {" if native else "int main() {")
    lines.append("  using namespace pork_eq;")
    lines.append(f"  using P = params<decltype(&{name})>;")
    lines.append(setup)
    cpp_args = []
    for i, a in enumerate(args):
        var = a.lstrip("&").strip()
        lines.append(f"  P::arg<{i}> pork_cpp{i}{{}};")
        lines.append(f"  fill(pork_cpp{i}, {var});")
        cpp_args.append(f"pork_cpp{i}")
    c_call = f"{c_function}__entry({', '.join(args)})"
    cpp_call = f"call({', '.join([f'&{name}'] + cpp_args)})"
    if returns_void:
        lines.append(f"  {c_call};")
        lines.append(f"  {cpp_call};")
    else:
        lines.append(f"  auto pork_rc = {c_call};")
        lines.append(f"  auto pork_rv = {cpp_call};")
        lines.append(f'  PORK_EQ_ASSERT(eq(pork_rc, pork_rv), "pork-eq: result");')
    for i, a in enumerate(args):
        if a.startswith("&"):
            var = a.lstrip("&").strip()
            lines.append(f'  PORK_EQ_ASSERT(eq({var}, pork_cpp{i}), "pork-eq: argument {i} after the call");')
    if reach_end:
        lines.append('  __ESBMC_assert(0, "pork-eq: end reached");')
    lines.append("}")
    return "\n".join(lines) + "\n", name, None


def run_esbmc(harness, unwind, timeout, extra=(), keep_output=None):
    cmd = ["systemd-run", "--user", "--scope", "-q", "-p", "MemoryMax=4G", "-p", "MemorySwapMax=0",
           "timeout", str(timeout), "esbmc", str(harness), "--std", "c++20", "-I", str(ROOT / "include"),
           "--unwind", str(unwind), *extra]
    p = subprocess.run(cmd, capture_output=True, text=True)
    out = p.stdout + p.stderr
    if keep_output is not None:
        keep_output.append(out)
    if "VERIFICATION SUCCESSFUL" in out:
        return "equal", ""
    if "VERIFICATION FAILED" in out:
        m = re.search(r"Violated property:\n(.*?)\n\n", out, re.S)
        violated = m.group(1).strip() if m else "?"
        if "pork-eq: end reached" in violated:
            return "end reached", ""
        if "pork-eq" in violated:
            values = re.findall(r"^  (pork_\w+(?:\.\w+)*(?:\[\d+\])?(?:\.\w+)* = .*?)(?: \(|$)", out, re.M)
            return "DIFFERENT", violated.splitlines()[-1] + "\n" + "\n".join(values[-12:])
        if "unwinding assertion" in violated:
            return "bounded", ""
        return "esbmc", " ".join(violated.split())[:200]
    m = re.search(r"error: (.*)", out)
    if m:
        return "harness", m.group(1).strip()[:200]
    if p.returncode == 124:
        return "timeout", f"no answer within {timeout} s"
    return "timeout", f"no verdict (exit {p.returncode})"


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("pork")
    ap.add_argument("sources", nargs="+")
    ap.add_argument("--vector-bound", type=int, default=3)
    ap.add_argument("--unwind", type=int, default=6)
    ap.add_argument("--timeout", type=int, default=300)
    ap.add_argument("--keep", help="spara C-program och testramar här")
    ap.add_argument("--only", help="bara funktioner med detta namn")
    opts = ap.parse_args()
    if shutil.which("esbmc") is None:
        print("esbmc not found")
        return 77

    work = Path(opts.keep) if opts.keep else Path(tempfile.mkdtemp(prefix="pork-eq-"))
    work.mkdir(parents=True, exist_ok=True)
    counts = {}
    for src in map(Path, opts.sources):
        src = src.resolve()
        cdir = work / src.stem / "c"
        shutil.rmtree(cdir, ignore_errors=True)
        cdir.mkdir(parents=True)
        why = generate(opts.pork, src, cdir, opts.vector_bound)
        if why:
            counts["error"] = counts.get("error", 0) + 1
            print(f"{'error':9} {src.name}: {why}")
            continue
        for c_file in sorted(cdir.glob("*.c"), key=lambda p: (len(p.name), p.name)):
            if c_file.name.endswith((".contract.c", ".native.c")):
                continue
            verdict, name, detail = compare_c_file(c_file, src, opts)
            if verdict is None:
                continue
            counts[verdict] = counts.get(verdict, 0) + 1
            multi = verdict in ("DIFFERENT", "unconfirmed", "candidate", "crashed")
            print(f"{verdict:11} {src.name}: {name}" + (f"  ({detail})" if detail and not multi else ""))
            if multi:
                print("    " + detail.replace("\n", "\n    "))
            sys.stdout.flush()
    print(summary(counts))
    if opts.keep is None:
        shutil.rmtree(work, ignore_errors=True)
    return exit_status(counts)


def generate(pork, src, cdir, vector_bound):
    """Skriv C-programmen för src i cdir (pork --silver --keep-c); None, eller
    varför det misslyckades."""
    cmd = [pork, "--silver", "--no-silver-cache", "--no-std-trust", "--vector-bound", str(vector_bound),
           "--keep-c", str(cdir), "--silver-timeout=120", "--silver-eva=false", "--silver-fuzz-reach=false"]
    if src.with_suffix(".trust").exists():
        cmd += ["--trust", str(src.with_suffix(".trust"))]
    if src.with_suffix(".contracts.c").exists():
        cmd += ["--contracts", str(src.with_suffix(".contracts.c"))]
    cmd += [str(src), "--", "-std=c++23", f"-I{ROOT / 'include'}"]
    p = subprocess.run(["systemd-run", "--user", "--scope", "-q", "-p", "MemoryMax=8G", "-p", "MemorySwapMax=0",
                        "timeout", "900", *cmd], capture_output=True, text=True)
    for m in re.finditer(r"^.*?:\d+:\d+: (.+?): (silver|bronze|stone|not-stone|trusted)\b", p.stdout, re.M):
        VERDICTS[m.group(1)] = m.group(2)
    return generation_failure(p)


def generation_failure(p):
    """Varför pork inte skrev några C-program, eller None. pork skriver
    `pork: N functions: ...` sist och slutar med 0, eller 1 när en funktion
    märkt pork::stone inte är det (STN-45); allt annat (pork 2, timeout,
    systemd-run som inte når användarbussen) är ett fel, inte ett tomt urval."""
    if p.returncode in (0, 1) and re.search(r"^pork: \d+ functions?:", p.stdout, re.M):
        return None
    tail = " | ".join((p.stderr or p.stdout).strip().splitlines()[-3:])
    return f"generating the C programs failed (exit {p.returncode}): {tail or 'no output'}"


def compare_c_file(c_file, src, opts):
    """(utfall, C++-namn, detalj) för ett C-program; utfall None när programmet
    inte hör till en funktion (t.ex. självtest av förvillkor) eller --only
    väljer bort den."""
    c_file, c_text, stubs = through_originals(c_file)
    harness, name, why = make_harness(c_file, src, c_text, stubs=stubs)
    if name is None or (opts.only and name != opts.only):
        return None, name, why
    if harness is None:
        return "trusted", name, why
    hfile = c_file.with_suffix(".eq.cpp")
    hfile.write_text(harness)
    verdict, detail = run_esbmc(hfile, opts.unwind, opts.timeout)
    if verdict == "equal":
        # Antagandena (pork:s kontroller, förvillkor) får inte stänga varje väg:
        # då vore likheten tom. Slutet av main ska gå att nå.
        rfile = c_file.with_suffix(".reach.cpp")
        rfile.write_text(make_harness(c_file, src, c_text, reach_end=True, stubs=stubs)[0])
        reached, _ = run_esbmc(rfile, opts.unwind, opts.timeout)
        if reached != "end reached":
            return "vacuous", name, "no path reaches the end of the comparison" if reached == "equal" else \
                f"the end of the comparison not shown reachable ({reached})"
    if verdict == "DIFFERENT":
        verdict, name, detail = _replay(c_file, src, c_text, opts, name, detail, stubs)
    return judge_contracts(verdict, name, detail, stubs, opts)


def witness(c_file, src, c_text, opts, stubs=()):
    """ESBMC:s motexempel som indata för check_native.py --replay: ett hexvärde
    per indata i pork_harness, bitexakt (en andra körning, --no-slice, med
    varje indata kopierat byte för byte), med den körningens detalj; annars
    en text om varför inte."""
    setup = HARNESS.search(c_text).group(1)
    inputs = [m.group(3) for m in NONDET_INPUT.finditer(setup)]
    if len(inputs) != len(re.findall(r"__VERIFIER_nondet_\w+\(", setup)):
        return "inputs not of the form `T pork_aN = nondet();`"  # ordningen går inte att följa
    wfile = c_file.with_suffix(".witness.cpp")
    wfile.write_text(make_harness(c_file, src, c_text, raw=True, stubs=stubs)[0])
    outs = []
    # --no-slice keeps pork_raw_* in the trace; it also keeps loops ESBMC
    # sliced away before, so no unwinding assertions: the inputs are only a
    # candidate, which the run with gcc and g++ decides.
    verdict, detail = run_esbmc(wfile, opts.unwind, opts.timeout, ["--no-slice", "--no-unwinding-assertions"], outs)
    if verdict != "DIFFERENT":
        return verdict
    values = []
    for name in inputs:
        # `{ .b={ 1, 0, 128 } }`, `{ .b = { 0 } }` (ESBMC leaves out trailing
        # zeros; the replay fills the rest with zeros), possibly over lines.
        found = re.findall(r"^  pork_raw_" + name + r" = \{\s*\.b\s*=\s*\{([^}]*)\}\s*\}", outs[0], re.M)
        if not found or not re.fullmatch(r"[\s\d,-]*", found[-1]):
            return f"no pork_raw_{name} in the trace"
        values.append("".join(f"{int(b) & 255:02x}" for b in found[-1].split(",") if b.strip()))
    # Den här körningen kan ha valt ett annat motexempel än den första: dess
    # värden hör till indata.
    return ",".join(values), detail


def _replay(c_file, src, c_text, opts, name, detail, stubs=()):
    """Ett DIFFERENT från ESBMC körs om med gcc och g++ (check_native.py) på
    samma indata: DIFFERENT när skillnaden finns kvar, crashed när originalet
    fallerar där C-versionen klarar sig, unconfirmed när båda ger samma
    (ESBMC:s std-modell eller testram), candidate när det inte gick att köra om."""
    if shutil.which("gcc") is None or shutil.which("g++") is None:
        return "candidate", name, detail + "\n(no gcc/g++ to replay it)"
    found = witness(c_file, src, c_text, opts, stubs)
    if isinstance(found, str):
        return "candidate", name, detail + f"\n(no bit-exact inputs from ESBMC to replay: {found})"
    hexes, detail = found
    sys.path.insert(0, str(Path(__file__).resolve().parent))  # python3 -I tar inte med skriptets katalog
    import check_native  # här: check_native importerar den här filen
    exe, _, why = check_native.build(c_file, src, c_text, contracts_of(src), stubs)
    if exe is None:
        return "candidate", name, detail + f"\ninput {hexes}\n(the replay does not build: {why})"
    native, how = check_native.compare(exe, 1, 1, hexes)
    detail += f"\ninput {hexes}"
    if native == "DIFFERENT":
        return "DIFFERENT", name, detail + "\nconfirmed natively (gcc and g++): " + how.splitlines()[0]
    if native == "crashed":
        return "crashed", name, detail + "\nthe original fails natively where the C version passes: " + how
    if native == "same":
        return "unconfirmed", name, detail + "\nthe same natively (gcc and g++) with these inputs"
    return "candidate", name, detail + f"\n(replay: {native}: {how})"


def through_originals(c_file):
    """C-programmet, eller en kopia (.contract.c) där kontraktsstubbarna
    anropar originalet; (fil, text, stubbar)."""
    c_text = c_file.read_text()
    new_text, stubs = with_contracts(c_text)
    if not stubs:
        return c_file, c_text, []
    copy = c_file.with_suffix(".contract.c")
    copy.write_text(new_text)
    return copy, new_text, stubs


VERDICTS = {}  # C++-namn -> porks nivå (från genereringen), för judge_contracts


def judge_contracts(verdict, name, detail, stubs, opts):
    """Ett brutet kontrakt (originalets värde uppfyller inte eftervillkoret
    eller invarianten som anroparen antog) är en skillnad bara om pork har
    bevisat kontraktet (funktionen är silver): annars stämmer det med porks
    besked, och utfallet är unproved-contract."""
    m = re.search(r"pork-eq: the original breaks the contract of '([^']+)'", detail or "")
    if not m or verdict not in ("DIFFERENT", "unconfirmed", "candidate"):
        return verdict, name, detail
    level = VERDICTS.get(m.group(1))
    if level == "silver":
        return verdict, name, detail + f"\n'{m.group(1)}' is silver: its proven contract does not hold for the original"
    return "unproved-contract", name, f"the original breaks the contract of '{m.group(1)}', " \
        f"which pork does not prove ({level or 'no verdict'})"


def contracts_of(src):
    c = src.with_suffix(".contracts.c")
    return c if c.exists() else None


# Utfall där ESBMC gav ett svar om likheten.
COMPARED = ("equal", "DIFFERENT", "unconfirmed", "candidate", "crashed", "unproved-contract", "bounded")


def summary(counts):
    """Sammanfattningen: antalet jämförda (ESBMC gav ett svar om likheten) först."""
    compared = sum(counts.get(k, 0) for k in COMPARED)
    return f"summary: compared {compared}" + "".join(f", {k} {v}" for k, v in sorted(counts.items()))


def exit_status(counts):
    """1 vid en skillnad som körningen bekräftar (eller inte kunde pröva),
    2 när genereringen misslyckades eller ingenting jämfördes."""
    if counts.get("DIFFERENT") or counts.get("candidate") or counts.get("crashed"):
        return 1
    if counts.get("error") or not sum(counts.get(k, 0) for k in COMPARED):
        return 2
    return 0


if __name__ == "__main__":
    sys.exit(main())
