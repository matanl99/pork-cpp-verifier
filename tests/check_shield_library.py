"""SHD-17: a static archive as a product of its own, without a client.

Every function of every member is in the inventory, the functions with
external linkage are the interface, and a reference outside the archive
needs the standard library named in the plan."""
import json
import shutil
from pathlib import Path
import subprocess
import sys
import tempfile

builder = Path(__file__).resolve().parents[1] / "app/shield_build.py"
pork = Path(sys.argv[1]).resolve()


def command(*args, expected=0):
    p = subprocess.run(args, cwd=root, text=True, capture_output=True, timeout=300)
    assert p.returncode == expected, (p.returncode, p.stdout, p.stderr)
    return p.stdout


def build(name, **plan):
    path = root / (name + ".json")
    path.write_text(json.dumps(plan))
    return subprocess.run([sys.executable, "-I", builder, name, "--build", path, "--pork", pork],
                          cwd=root, text=True, capture_output=True, timeout=300)


with tempfile.TemporaryDirectory() as tmp:
    root = Path(tmp)
    (root / "bits.c").write_text("""#include <stdint.h>
#include <pork/annotations.h>
static uint32_t low(uint32_t x, uint32_t n) { return n >= 32 ? x : x & ((1u << n) - 1u); }
uint32_t bits_get(uint32_t x, uint32_t from, uint32_t n) { return from >= 32 ? 0 : low(x >> from, n); }
int bits_first(uint32_t x, uint32_t from) {
  PORK_PRE(from < 32);
  return (int)((x >> from) & 1u);
}
""")
    (root / "count.c").write_text("""#include <stdint.h>
uint32_t bits_get(uint32_t x, uint32_t from, uint32_t n);
int bits_count(uint32_t x) { int c = 0; for (uint32_t i = 0; i < 32; ++i) c += (int)bits_get(x, i, 1); return c; }
""")
    # No main, no link: the archive is the product, every member counts.
    p = build("lib", sources=["bits.c", "count.c"], language="c11", product="library")
    assert p.returncode == 0, p.stderr
    inventory = json.loads((root / "lib/inventory.json").read_text())
    assert inventory["product"] == "library" and "product.a" in inventory["files"], inventory["files"]
    assert inventory["units"]["unit1.o"]["interface"] == ["bits_first", "bits_get"], inventory["units"]
    report = json.loads(command(pork, "--shield=lib", "--shield-json"))
    assert report["level"] == "stone" and report["product"] == "library", report
    assert report["artifact"] == inventory["files"]["product.a"], report
    rows = {r["name"]: r for r in report["functions"]}
    assert set(rows) == {"low", "bits_get", "bits_first", "bits_count"}, rows
    assert sorted(n for n, r in rows.items() if r["interface"]) == ["bits_count", "bits_first", "bits_get"], rows
    assert not rows["low"]["interface"], rows
    # The interface's preconditions are the client's to meet.
    assert rows["bits_first"]["preconditions"], rows["bits_first"]
    text = command(pork, "--shield=lib").splitlines()
    assert text[0] == "Shield: stone", text
    assert "  library: product.a, 3 interface functions, linked by its clients" in text, text
    assert any(line.startswith("  unit1.o bits_get: stone") and line.endswith("(interface)") for line in text), text

    # SHD-11: the receipt of a library product has its Shield line; a
    # client reads it, and refuses it when the line disagrees.
    (root / "raw.c").write_text("""#include <pork/annotations.h>
PORK_TRUSTED int raw_peek(const int* p) { return *p; }
""")
    p = build("trusted", sources=["bits.c", "count.c", "raw.c"], language="c11", product="library")
    assert p.returncode == 0, p.stderr
    command(pork, "--shield=trusted", "--receipt-out=trusted/product.receipt")
    receipt = (root / "trusted/product.receipt").read_text()
    assert ("shield stone trusted-functions 1 trusted-fields 0 declared-effects 0 trusted-contracts 0 "
            "library-functions 0\nshield-trusted-function raw_peek\n") in receipt, receipt
    (root / "client.c").write_text("""#include <stdint.h>
uint32_t bits_get(uint32_t x, uint32_t from, uint32_t n);
int client(uint32_t x) { return (int)bits_get(x, 0, 4); }
""")
    out = command(pork, "--no-config", "--color=never", "--receipt=trusted/product.receipt", "client.c", "--", "--target=x86_64-unknown-linux-gnu",
                  "-std=c11")
    assert "client: stone: assuming receipt product.a" in out, out
    (root / "trusted/product.receipt").write_text(receipt.replace("shield stone", "shield silver"))
    p = subprocess.run([pork, "--no-config", "--color=never", "--receipt=trusted/product.receipt", "client.c", "--", "--target=x86_64-unknown-linux-gnu",
                        "-std=c11"], cwd=root, text=True, capture_output=True, timeout=300)
    assert p.returncode == 2 and "the shield line disagrees with the receipt: bits_count is stone, below the " \
        "product's level silver" in p.stdout + p.stderr, (p.stdout, p.stderr)
    # Without a level there is no Shield line; a program has no receipt.
    p = subprocess.run([pork, "--shield=lib", "--receipt-out=lib/x.receipt"], cwd=root, text=True,
                       capture_output=True, timeout=300)
    assert p.returncode == 0 and "shield stone" in (root / "lib/x.receipt").read_text(), p.stdout

    # A member nobody calls still counts: a not-stone function in it gives
    # no level, as no link drops it.
    (root / "spare.c").write_text("""int counter;
int spare(void) { counter = counter + 1; return counter; }
""")
    p = build("spare", sources=["bits.c", "count.c", "spare.c"], language="c11", product="library")
    assert p.returncode == 0, p.stderr
    report = json.loads(command(pork, "--shield=spare", "--shield-json", expected=1))
    rows = {r["name"]: r for r in report["functions"]}
    assert report["level"] is None and rows["spare"]["level"] == "not-stone", rows
    command(pork, "--shield=spare", "--receipt-out=spare/product.receipt", expected=1)
    assert "\nshield" not in (root / "spare/product.receipt").read_text()

    # A reference outside the archive needs the standard library in the
    # plan; with it, the call is covered when the analysis saw it (SHD-15).
    (root / "len.c").write_text("""#include <string.h>
int name_length(const char* s) { return (int)strlen(s); }
""")
    p = build("nolib", sources=["len.c"], language="c11", product="library")
    assert p.returncode != 0 and "depends on strlen outside the library" in p.stderr, p.stderr
    p = build("withlib", sources=["len.c"], language="c11", product="library", stdlib="glibc")
    assert p.returncode == 0, p.stderr
    # The symbol table says why strlen is the library's (SHD-2).
    table = json.loads((root / "withlib/symbols.json").read_text())["symbols"]
    assert table["strlen"] == dict(defined_in=[], referenced_by=["unit1.o"], exported=False,
                                   provided_by=["libc.a"]), table
    assert table["name_length"] == dict(defined_in=["unit1.o"], referenced_by=[], exported=True,
                                        provided_by=[]), table
    (root / "trust.txt").write_text("strlen\n")
    text = command(pork, "--shield=withlib", "--trust=trust.txt").splitlines()
    assert text[0].startswith("Shield: stone, 1 library function, assuming glibc "), text
    assert any(line.startswith("  standard library: glibc ") and line.endswith("(linked by the client)")
               for line in text), text

    # With the library named, a reference neither the archive nor the
    # library's files define is a dependency the plan does not name.
    (root / "hook.c").write_text("""#include <pork/annotations.h>
PORK_TRUSTED int client_hook(int x);
int use_hook(int x) { return client_hook(x); }
""")
    p = build("hook", sources=["hook.c"], language="c11", product="library", stdlib="glibc")
    assert p.returncode != 0 and "depends on client_hook, which neither the library nor glibc defines" \
        in p.stderr, p.stderr

    # C++ with libstdc++: std instances in the members count as in a program.
    (root / "rows.cpp").write_text("""#include <vector>
int rows_add(std::vector<int>& rows, int x) { rows.push_back(x); return static_cast<int>(rows.size()); }
""")
    p = build("cxx", sources=["rows.cpp"], product="library", stdlib="libstdc++")
    assert p.returncode == 0, p.stderr
    report = json.loads(command(pork, "--shield=cxx", "--shield-json"))
    assert report["level"] == "stone" and report["std"]["implementation"], report

    # Data one member defines and another uses is the library's own, not a
    # dependency outside it: a constant table, and a virtual table (in the
    # member with the key function, used where an object is made).
    (root / "table.c").write_text("extern const int k[2];\nconst int k[2] = {1, 2};\nint one(void) { return k[1]; }\n")
    (root / "first.c").write_text("extern const int k[2];\nint first(void) { return k[0]; }\n")
    for name, stdlib in (("data", None), ("data_std", "glibc")):
        p = build(name, sources=["table.c", "first.c"], language="c11", product="library",
                  **({"stdlib": stdlib} if stdlib else {}))
        assert p.returncode == 0, p.stderr
        # The build goes through; that first reads a table whose initializer
        # it cannot see is the analysis's verdict, not the builder's stop.
        report = json.loads(command(pork, f"--shield={name}", "--shield-json", expected=1))
        rows = {r["name"]: r for r in report["functions"]}
        assert report["complete"] and set(rows) == {"one", "first"} and rows["one"]["level"] == "stone", report
        assert "static storage" in rows["first"]["reason"], rows["first"]
    # The constructors are written (an implicit one has no verdict yet).
    (root / "port.hpp").write_text("struct Port { virtual int get() const = 0; protected: Port() {} ~Port() = default; };\n"
                                   "struct Impl final : Port { Impl() {} int get() const override; };\n")
    (root / "impl.cpp").write_text('#include "port.hpp"\nint Impl::get() const { return 1; }\n')
    (root / "make.cpp").write_text('#include "port.hpp"\nint make() { Impl i; const Port& p = i; return p.get(); }\n')
    p = build("vtable", sources=["impl.cpp", "make.cpp"], product="library", stdlib="libstdc++")
    assert p.returncode == 0, p.stderr
    report = json.loads(command(pork, "--shield=vtable", "--shield-json"))
    assert report["level"] == "stone" and {r["name"] for r in report["functions"]} >= {"Impl::get", "make"}, report

    # The project's virtual tables are roots: a destructor written in its
    # class that only the table names has a row of its own, and so has an
    # implicit one, as the compiler wrote it.
    for name, impl, level in (("virtual", "~Impl() override {} ", "stone"), ("virtual_implicit", "", "stone")):
        (root / "port.cpp").write_text("struct Port { virtual ~Port() {} virtual int get() const = 0; };\n"
                                       f"struct Impl : Port {{ {impl}int get() const override; }};\n"
                                       "int Impl::get() const { return 1; }\nint use(const Port& p) { return p.get(); }\n")
        p = build(name, sources=["port.cpp"], product="library", stdlib="libstdc++")
        assert p.returncode == 0, p.stderr
        report = json.loads(command(pork, f"--shield={name}", "--shield-json", expected=0 if level else 1))
        rows = {r["name"] for r in report["functions"]}
        assert report["level"] == level, report
        if level:
            assert {"Port::~Port", "Impl::~Impl", "Impl::get", "use"} <= rows, rows
        else:
            assert any("Impl::~Impl(): no verdict of its own" in g for g in report["gaps"]), report["gaps"]

    # The plan names the archive; its receipt and a client's assumptions
    # name it so. A client built for the host's default triple matches the
    # receipt; one without pork's include directory, where a header tests
    # for <pork/annotations.hpp>, has another type and is told why.
    (root / "geo.hpp").write_text("""#pragma once
#if __has_include(<pork/annotations.hpp>)
struct Pt { int x = 0; int y = 0; };
#else
struct Pt { int x = 0; long y = 0; };
#endif
int sum(const Pt& p);
""")
    (root / "geo.cpp").write_text('#include "geo.hpp"\nint sum(const Pt& p) { return p.x + static_cast<int>(p.y); }\n')
    p = build("geo", sources=["geo.cpp"], product="library", stdlib="libstdc++", archive="libgeo.a")
    assert p.returncode == 0 and (root / "geo/libgeo.a").is_file() and not (root / "geo/product.a").exists(), p.stderr
    out = command(pork, "--shield=geo", "--receipt-out=geo/libgeo.receipt", "--color=never")
    assert "library: libgeo.a, 1 interface function" in out, out
    report = json.loads(command(pork, "--shield=geo", "--shield-json"))
    assert report["archive"] == "libgeo.a", report
    (root / "use.cpp").write_text('#include "geo.hpp"\nint twice(const Pt& p) { return sum(p) + sum(p); }\n')
    include = Path(__file__).resolve().parent.parent / "include"
    out = command(pork, "--no-config", "--color=never", "--receipt=geo/libgeo.receipt", "use.cpp", "--",
                  "-std=c++23", f"-I{include}")
    assert "twice: stone: assuming receipt libgeo.a" in out, out
    out = command(pork, "--no-config", "--color=never", "--receipt=geo/libgeo.receipt", "use.cpp", "--",
                  "-std=c++23")
    assert "receipt mismatch for 'struct Pt' (a Shield library is compiled with pork's include directory" in out, out
    for i, bad in enumerate(("product.a", "geo.a", "lib.a", "libgeo", "sub/libgeo.a", "lib geo.a")):
        p = build(f"bad_archive{i}", sources=["geo.cpp"], product="library", archive=bad)
        assert p.returncode != 0 and "archive names a library product's file: lib<name>.a" in p.stderr, (bad, p.stderr)
    p = build("bad_archive_program", sources=["geo.cpp"], archive="libgeo.a")
    assert p.returncode != 0 and "lib<name>.a" in p.stderr, p.stderr

    # A class with two bases that have virtual functions: the thunk for
    # the second base adjusts this and jumps to the override, and joins
    # its row. A covariant return thunk adjusts the result after a call:
    # a gap. A function given a thunk's name with code that does more is
    # no thunk.
    two = ("struct Reader { virtual int read() const = 0; protected: ~Reader() = default; };\n"
           "struct Writer { virtual void write(int) = 0; protected: ~Writer() = default; };\n"
           "struct Store final : Reader, Writer { int read() const override; void write(int x) override; int v = 0; };\n"
           "int Store::read() const { return v; }\nvoid Store::write(int x) { v = x; }\n")
    cases = (
        ("thunk", two, "stone", None),
        ("thunk_forged", "int g = 0;\n" + two + 'void other(int x) __asm__("_ZThn8_N5Store4readEv");\n'
         "void other(int x) { g = x; }\n", None, None),
        ("thunk_covariant", "struct A { virtual A* self() = 0; protected: ~A() = default; };\n"
         "struct B { virtual int n() const = 0; protected: ~B() = default; };\n"
         "struct C final : B, A { int n() const override; C* self() override; };\n"
         "int C::n() const { return 1; }\nC* C::self() { return this; }\n", None, "covariant return thunk to C::self()"),
    )
    for name, text, level, gap in cases:
        (root / "store.cpp").write_text(text)
        p = build(name, sources=["store.cpp"], product="library", stdlib="libstdc++")
        assert p.returncode == 0, p.stderr
        report = json.loads(command(pork, f"--shield={name}", "--shield-json", expected=0 if level else 1))
        rows = {r["name"]: r["level"] for r in report["functions"]}
        assert report["level"] == level, report
        if level:
            assert rows == {"Store::read": "stone", "Store::write": "stone"} and not report["gaps"], report
        if gap:
            assert any(gap in g for g in report["gaps"]), report["gaps"]
        if name == "thunk_forged":
            assert rows.get("other") == "not-stone" and not any("thunk" in g for g in report["gaps"]), report
    # A function of the project given a thunk's name, whose code has a
    # thunk's form (adjust, jump to the target), is no thunk: the analysis
    # has a function for it, which keeps its row and verdict.
    (root / "store.cpp").write_text("int target(long x);\nint target(long x) { return static_cast<int>(x); }\n"
                                    'int fake(long x) __asm__("_ZThn8_6targetl");\n'
                                    "int fake(long x) { [[clang::musttail]] return target(x + 8); }\n")
    p = build("thunk_named", sources=["store.cpp"], product="library", stdlib="libstdc++")
    assert p.returncode == 0, p.stderr
    report = json.loads(command(pork, "--shield=thunk_named", "--shield-json", expected=1))
    rows = {r["name"]: r["level"] for r in report["functions"]}
    assert report["level"] is None and rows == {"fake": "not-stone", "target": "stone"}, report

    # C++ without a standard library: inline code is walked as with one,
    # nothing is linked for it, and the product is freestanding (no RTTI,
    # no exceptions).
    cases = (
        ("free_inline", "struct S { int v; };\ninline int f(const S& s) { return s.v; }\n"
                        "int g(const S& s) { return f(s); }\n", "stone", {"f", "g"}),
        ("free_inherit", "struct Base { explicit Base(int x); int v; };\nBase::Base(int x) : v(x) {}\n"
                         "struct Derived : Base { using Base::Base; };\nint make(int x) { return Derived(x).v; }\n",
         "stone", {"make", "Base::Base", "Derived::Derived (inherited from Base::Base)"}),
        # Virtual functions, with the protected non-virtual destructor of
        # an interface: no deleting form, so no operator delete.
        ("free_virtual", "struct Shape { virtual int n() const { return 1; } protected: ~Shape() = default; };\n"
                         "struct Sq final : Shape { int n() const override; };\nint Sq::n() const { return 4; }\n"
                         "int count(const Shape& s) { return s.n(); }\nint four() { Sq q; return count(q); }\n",
         "stone", {"count", "four", "Shape::n", "Sq::n", "Sq::Sq", "Shape::Shape"}),
        ("free_virtual_base", "struct Base { int b; };\nstruct Mid : virtual Base { explicit Mid(int x); int m; };\n"
                              "Mid::Mid(int x) : m(x) {}\nstruct Leaf : Mid { Leaf() : Mid(1) {} };\n"
                              "int make() { Leaf l; return l.m; }\n", None, {"make", "Leaf::Leaf", "Mid::Mid"}),
    )
    for name, text, level, rows in cases:
        (root / "free.cpp").write_text(text)
        p = build(name, sources=["free.cpp"], product="library")
        assert p.returncode == 0, (name, p.stderr)
        report = json.loads(command(pork, f"--shield={name}", "--shield-json", expected=0 if level else 1))
        assert report["level"] == level and not report["gaps"] and "std" not in report, report
        assert {r["name"] for r in report["functions"]} == rows, report["functions"]
        if not level:
            assert any("virtual base classes" in r["reason"] for r in report["functions"]), report["functions"]
    # An abstract class with a virtual destructor refers to libsupc++
    # (__cxa_pure_virtual, operator delete): refused, named, unless the
    # product defines them itself, as freestanding code does.
    shape = ("struct Shape { virtual int area() const = 0; virtual ~Shape() = default; };\n"
             "struct Sq final : Shape { int s; explicit Sq(int x) : s(x) {} int area() const override; };\n"
             "int Sq::area() const { return s * s; }\n"
             "int use(int x) { Sq q(x); const Shape& r = q; return r.area(); }\n")
    (root / "free.cpp").write_text(shape)
    p = build("free_abstract", sources=["free.cpp"], product="library")
    assert p.returncode != 0 and "refers to the C++ support library (_ZdlPvm, __cxa_pure_virtual)" in p.stderr, \
        p.stderr
    (root / "free.cpp").write_text(shape + 'extern "C" void __cxa_pure_virtual() { for (;;) {} }\n'
                                   "void operator delete(void*, unsigned long) noexcept {}\n")
    # Defined by the product: it builds, and Stone has its say on them
    # (an own operator delete is not stone, STN-185).
    p = build("free_abstract_own", sources=["free.cpp"], product="library")
    assert p.returncode == 0, p.stderr
    report = json.loads(command(pork, "--shield=free_abstract_own", "--shield-json", expected=1))
    assert report["level"] is None and "std" not in report, report
    # A definition with internal linkage in another unit is no
    # definition the link can use: still refused.
    (root / "own.cpp").write_text('static void spin() __asm__("__cxa_pure_virtual");\n'
                                  "static void spin() { for (;;) {} }\nvoid (*keep)() = spin;\n")
    (root / "free.cpp").write_text("struct Shape { virtual int area() const = 0; protected: ~Shape() = default; };\n"
                                   "struct Sq final : Shape { int area() const override; };\n"
                                   "int Sq::area() const { return 4; }\n"
                                   "int use() { Sq q; const Shape& r = q; return r.area(); }\n")
    p = build("free_abstract_static", sources=["own.cpp", "free.cpp"], product="library")
    assert p.returncode != 0 and "unit2.o refers to the C++ support library (__cxa_pure_virtual)" in p.stderr, \
        p.stderr
    (root / "main.cpp").write_text(shape + "int main() { return use(1) - 1; }\n")
    p = build("free_abstract_program", sources=["main.cpp"])
    assert p.returncode != 0 and "refers to the C++ support library" in p.stderr, p.stderr
    (root / "free.cpp").write_text("struct E {};\nint f(int x) { if (x) throw E{}; return 0; }\n")
    p = build("free_throw", sources=["free.cpp"], product="library")
    assert p.returncode != 0 and "cannot use 'throw' with exceptions disabled" in p.stderr, p.stderr

    # The same function in two members cannot be linked by a client.
    (root / "again.c").write_text("""#include <stdint.h>
uint32_t bits_get(uint32_t x, uint32_t from, uint32_t n) { return x + from + n; }
""")
    p = build("twice", sources=["bits.c", "again.c"], language="c11", product="library")
    assert p.returncode != 0 and "bits_get is defined in more than one member" in p.stderr, p.stderr
    p = build("bad", sources=["bits.c"], language="c11", product="archive")
    assert p.returncode != 0 and "product is program or library" in p.stderr, p.stderr

    # SHD-17: what the compiler emits for the language in a library
    # without a standard library (__divti3 for a 128-bit division, memcpy
    # for a struct copy) is named in the result, the report and the
    # receipt as what the client's link supplies.
    (root / "wide.c").write_text("""struct Big { char a[256]; };
void copy(struct Big* d, const struct Big* s) { *d = *s; }
__int128 quotient(__int128 a, __int128 b) { return b == 0 ? 0 : a / (b == -1 ? 1 : b); }
""")
    p = build("wide", sources=["wide.c"], language="c11", product="library")
    assert p.returncode == 0, p.stderr
    # Both functions are Stone (a struct of C is a value type), so the
    # library has a level.
    report = json.loads(command(pork, "--shield=wide", "--shield-json"))
    assert report["level"] == "stone", report
    assert report["external"] == ["__divti3, memcpy (code the compiler emits for the language, linked by the "
                                  "client)"], report
    (root / "wide.c").write_text(
        "__int128 quotient(__int128 a, __int128 b) { return b == 0 ? 0 : a / (b == -1 ? 1 : b); }\n")
    p = build("narrow", sources=["wide.c"], language="c11", product="library")
    assert p.returncode == 0, p.stderr
    text = command(pork, "--shield=narrow", "--receipt-out=narrow/product.receipt")
    assert "  external: __divti3 (code the compiler emits" in text, text
    receipt = (root / "narrow" / "product.receipt").read_text()
    assert "shield-compiler-support __divti3\n" in receipt, receipt
    # Without emitted calls, nothing is named.
    report = json.loads(command(pork, "--shield=lib", "--shield-json"))
    assert report["external"] == [], report

    # SHD-8, SHD-11: a product function proved equivalent to a reference
    # that only the specification has (not linked, analysed with the
    # product) is Diamond under --diamond, Gold under --gold; its receipt
    # line says the same, and the client takes its contract.
    if shutil.which("cbmc"):
        (root / "ref.cpp").write_text("unsigned limit(unsigned x) { if (x > 200) return 200; return x; }\n")
        (root / "limit.cpp").write_text("""#include <pork/annotations.hpp>
unsigned limit(unsigned x);
PORK_EQUIVALENT(limit) unsigned limit_other_way(unsigned x) {
  PORK_POST(unsigned r, r <= 200);
  return x < 200 ? x : 200;
}
""")
        (root / "client.cpp").write_text(
            "unsigned limit_other_way(unsigned x);\n"
            "unsigned use(unsigned v) { return limit_other_way(v) + 4294967000u; }\n")
        p = build("equal", sources=["limit.cpp"], specification=["ref.cpp"], product="library")
        assert p.returncode == 0, p.stderr
        for level in ("silver", "gold", "diamond"):
            options = ["--" + level, "--silver-jobs=1", "--no-silver-cache"]
            report = json.loads(command(pork, "--shield=equal", "--shield-json", *options))
            assert report["level"] == level, report
            assert [r["level"] for r in report["functions"]] == [level], report
        text = command(pork, "--shield=equal", "--diamond", "--silver-jobs=1", "--no-silver-cache",
                       "--receipt-out=equal/product.receipt", "--color=never")
        assert text.startswith("Shield: diamond\n") and "limit_other_way: diamond (limiting)" in text, text
        receipt = (root / "equal/product.receipt").read_text()
        assert "\nshield diamond " in receipt and "  level diamond\n" in receipt, receipt
        out = command(pork, "--no-config", "--silver", "--no-silver-cache", "--receipt=equal/product.receipt",
                      "client.cpp", "--", "-std=c++23")
        assert "use: silver: assuming receipt product.a" in out, out
        # A Diamond Shield line over a function line that says less is refused.
        (root / "equal/edited.receipt").write_text(receipt.replace("  level diamond\n", "  level gold\n"))
        p = subprocess.run([pork, "--no-config", "--receipt=equal/edited.receipt", "client.cpp", "--", "-std=c++23"],
                           cwd=root, text=True, capture_output=True, timeout=300)
        assert p.returncode != 0 and "limit_other_way is gold, below the product's level diamond" in p.stderr, p
