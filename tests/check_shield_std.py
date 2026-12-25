"""SHD-15, SHD-16: a product that links the standard library statically.

A C product calls strlen, trusted by a trust file: the C library's startup
and archive members are listed, not counted, and the verdict names the
library and its version. A call the analysis did not see gives no level."""
import json
from pathlib import Path
import re
import subprocess
import sys
import tempfile

builder = Path(__file__).resolve().parents[1] / "app/shield_build.py"
pork = Path(sys.argv[1]).resolve()


def command(*args, expected=0):
    p = subprocess.run(args, cwd=root, text=True, capture_output=True, timeout=300)
    assert p.returncode == expected, (p.returncode, p.stdout, p.stderr)
    return p.stdout


def build(name, expected=0, **plan):
    path = root / (name + ".json")
    path.write_text(json.dumps(plan))
    return subprocess.run([sys.executable, "-I", builder, name, "--build", path, "--pork", pork],
                          cwd=root, text=True, capture_output=True, timeout=300)


with tempfile.TemporaryDirectory() as tmp:
    root = Path(tmp)
    (root / "trust.txt").write_text("strlen\n")
    (root / "main.c").write_text("""int length(const char* s);
int main(void) { return length("hello") - 5; }
""")
    (root / "length.c").write_text("""#include <string.h>
int length(const char* s) { return (int)strlen(s); }
""")
    p = build("out", sources=["main.c", "length.c"], language="c11", stdlib="glibc")
    assert p.returncode == 0, p.stderr
    # The product runs: the C library's startup calls main.
    assert subprocess.run([root / "out/product"]).returncode == 0
    inventory = json.loads((root / "out/inventory.json").read_text())
    assert "-disable-llvm-passes" not in inventory["flags"], inventory["flags"]
    std = inventory["std"]
    assert std["library"] == "glibc" and re.fullmatch(r"glibc \d+\.\d+", std["versions"][0]), std
    assert any("libc.a(" in m for m in std["members"]), std["members"][:5]

    report = json.loads(command(pork, "--shield=out", "--trust=trust.txt", "--shield-json"))
    assert report["level"] == "stone", report
    assert report["std"]["functions"] == [{"name": "strlen", "callers": ["length"]}], report["std"]
    assert report["std"]["versions"] == std["versions"], report["std"]
    assert report["trust_files"][0]["file"] == "trust.txt" and len(report["trust_files"][0]["sha256"]) == 64
    assert report["external"] == ["crt1.o, crti.o, crtbeginT.o, crtend.o, crtn.o (C library startup and exit)"]
    text = command(pork, "--shield=out", "--trust=trust.txt").splitlines()
    line = f"Shield: stone, 1 library function, assuming {std['versions'][0]}"
    assert text[0] == line and text[-1] == line, text
    assert "  library function: strlen (called by length)" in text, text
    # main's call of length (another unit of the product) is no library call.
    assert [l for l in text if l.startswith("  library function:")] == ["  library function: strlen (called by length)"], text

    # Without the trust line the analysis rejects the call: no level.
    report = json.loads(command(pork, "--shield=out", "--shield-json", expected=1))
    assert report["level"] is None, report

    # What the compiler emits for the language is covered (class 4): a
    # struct copy (memcpy) and 128-bit division (__divti3). A call it emits
    # that the list does not name (the conversion __fixdfti) gives no
    # level, named with its function.
    (root / "main.c").write_text("""struct Big { char a[256]; };
struct Big copy(struct Big b) { return b; }
__int128 quotient(__int128 a, __int128 b) { return b == 0 ? 0 : a / (b == -1 ? 1 : b); }
__int128 widen(double d) { return d > -1e18 && d < 1e18 ? (__int128)d : 0; }
int main(void) { struct Big b = {{0}}; return copy(b).a[0] + (int)quotient(4, 2) - 2 + (int)widen(0.0); }
""")
    p = build("emitted", sources=["main.c"], language="c11", stdlib="glibc")
    assert p.returncode == 0, p.stderr
    report = json.loads(command(pork, "--shield=emitted", "--shield-json", expected=1))
    rows = {r["name"]: r for r in report["functions"]}
    assert report["level"] is None and rows["widen"]["uncovered"] == ["__fixdfti"], rows
    assert "uncovered" not in rows["copy"] and "uncovered" not in rows["quotient"], rows
    text = command(pork, "--shield=emitted", expected=1)
    assert "    calls __fixdfti, which the analysis of widen did not see (SHD-15)" in text, text

    # A trusted function's library calls are vouched for with it (SHD-6).
    (root / "main.c").write_text("""#include <string.h>
#include <pork/annotations.h>
PORK_TRUSTED int length(const char* s) { return (int)strlen(s); }
int main(void) { return length("hello") - 5; }
""")
    p = build("trusted", sources=["main.c"], language="c11", stdlib="glibc")
    assert p.returncode == 0, p.stderr
    report = json.loads(command(pork, "--shield=trusted", "--shield-json"))
    assert report["level"] == "stone" and report["trusted"]["functions"] == ["length"], report

    # The product's own objects run nothing before main (SHD-16).
    (root / "main.c").write_text("""__attribute__((constructor)) static void early(void) {}
int main(void) { return 0; }
""")
    p = build("ctor", sources=["main.c"], language="c11", stdlib="glibc")
    assert p.returncode != 0 and "static initialisation" in p.stderr, p.stderr

    # A plan without a library keeps today's profile.
    (root / "main.c").write_text("int main(void) { return 0; }\n")
    p = build("plain", sources=["main.c"], language="c11")
    assert p.returncode == 0, p.stderr
    plain = json.loads((root / "plain/inventory.json").read_text())
    assert "std" not in plain and "-disable-llvm-passes" in plain["flags"], plain
    assert command(pork, "--shield=plain").splitlines()[0] == "Shield: stone"

    # C++ with libstdc++: a call of a library function (std::strlen,
    # trusted) is covered.
    (root / "trust_cxx.txt").write_text("std::strlen\n")
    (root / "main.cpp").write_text("""#include <cstring>
int length(const char* s) { return static_cast<int>(std::strlen(s)); }
int main() { return length("hello") - 5; }
""")
    p = build("cxx_ok", sources=["main.cpp"], stdlib="libstdc++")
    assert p.returncode == 0, p.stderr
    assert subprocess.run([root / "cxx_ok/product"]).returncode == 0
    report = json.loads(command(pork, "--shield=cxx_ok", "--trust=trust_cxx.txt", "--shield-json"))
    assert report["level"] == "stone" and report["std"]["library"] == "libstdc++", report
    assert report["std"]["versions"][0].startswith("libstdc++ "), report["std"]
    assert report["std"]["functions"] == [{"name": "strlen", "callers": ["length"]}], report["std"]

    # Instances of std templates in the product's own objects (SHD-15): an
    # entry the analysis saw (std::vector::push_back) covers the std code it
    # reaches (class 3), also through data: the control block of a
    # shared_ptr reaches its functions through its virtual table.
    (root / "main.cpp").write_text("""#include <memory>
#include <string>
#include <vector>
struct Row { int a; int b; };
int add(std::vector<Row>& rows, int a) { rows.push_back(Row{a, a}); return static_cast<int>(rows.size()); }
int length(const std::string& s) { return static_cast<int>(s.size()); }
int shared() { auto p = std::make_shared<int>(3); return *p; }
int main() {
  std::vector<Row> rows;
  const std::string s = "hello";
  const int n = add(rows, 1);
  const int m = length(s);
  const int k = shared();
  return n + m + k - 9;
}
""")
    p = build("cxx_instances", sources=["main.cpp"], stdlib="libstdc++")
    assert p.returncode == 0, p.stderr
    assert subprocess.run([root / "cxx_instances/product"]).returncode == 0
    inventory = json.loads((root / "cxx_instances/inventory.json").read_text())
    unit = inventory["units"]["unit1.o"]
    # Only the project's functions are product functions.
    assert sorted(unit["symbols"]) == ["_Z3addRSt6vectorI3RowSaIS0_EEi", "_Z6lengthRKNSt7__cxx1112basic_stringIcSt11char_traitsIcESaIcEEE",
                                       "_Z6sharedv", "main"], unit["symbols"]
    report = json.loads(command(pork, "--shield=cxx_instances", "--shield-json"))
    assert report["level"] == "stone", report
    callers = {f["name"]: f["callers"] for f in report["std"]["functions"]}
    for name in ("std::vector<Row, std::allocator<Row>>::size() const",
                 "std::vector<Row, std::allocator<Row>>::push_back(Row&&)"):
        assert "add" in callers.get(name, []), callers
    # Reached only through the control block's virtual table.
    implementation = report["std"]["implementation"]
    assert any("_Sp_counted_ptr_inplace" in s and "_M_dispose()" in s for s in implementation), implementation
    assert not any("uncovered" in r or "unlisted" in r for r in report["functions"]), report["functions"]

    # A library variable the analysis saw (std::cout, under the output
    # assumption) is covered as a call is.
    (root / "main.cpp").write_text("""#include <iostream>
int main() { std::cout << "hi " << 3 << '\\n'; return 0; }
""")
    p = build("cxx_cout", sources=["main.cpp"], stdlib="libstdc++")
    assert p.returncode == 0, p.stderr
    assert subprocess.run([root / "cxx_cout/product"], capture_output=True, text=True).stdout == "hi 3\n"
    report = json.loads(command(pork, "--shield=cxx_cout", "--shield-json"))
    assert report["level"] == "stone" and "std::cout" in {f["name"] for f in report["std"]["functions"]}, report

    # Inline code of the project that the analysis gives a verdict of its
    # own (SHD-15): a product function with a row of its own, counted for
    # the level. An inline free function:
    (root / "main.cpp").write_text("""inline int twice(int x) { return 2 * x; }
int main() { return twice(2) - 4; }
""")
    p = build("cxx_inline", sources=["main.cpp"], stdlib="libstdc++")
    assert p.returncode == 0, p.stderr
    report = json.loads(command(pork, "--shield=cxx_inline", "--shield-json"))
    rows = {r["name"]: r for r in report["functions"]}
    assert report["level"] == "stone" and rows["twice"]["level"] == "stone", rows
    assert not any("unlisted" in r for r in rows.values()), rows

    # Constructors written in the class, reached from std code (the copy
    # in std::vector::push_back): a level when Stone, none when the copy
    # constructor has a side effect.
    for name, body, level in (("cxx_ctor", "v(o.v + 0) {}", "stone"),
                              ("cxx_ctor_effect", "v(o.v) { ++g_copies; }", None)):
        (root / "main.cpp").write_text(f"""#include <vector>
int g_copies = 0;
struct Row {{ int v; Row(int x) : v(x) {{}} Row(const Row& o) : {body} }};
int fill() {{ std::vector<Row> rows; rows.push_back(Row(1)); return rows[0].v; }}
int main() {{ return fill() - 1; }}
""")
        p = build(name, sources=["main.cpp"], stdlib="libstdc++")
        assert p.returncode == 0, p.stderr
        report = json.loads(command(pork, f"--shield={name}", "--shield-json", expected=0 if level else 1))
        rows = [r for r in report["functions"] if r["name"] in ("Row::Row(int)", "Row::Row(const Row &)")]
        assert report["level"] == level and len(rows) == 2, report["functions"]
        assert {r["level"] for r in rows} == ({"stone"} if level else {"stone", "not-stone"}), rows

    # Inline code reached only through other inline code of the project,
    # a chain: the copy constructor calls an inline helper, which calls
    # another. Each has a row; a side effect at the end of the chain gives
    # no level.
    for name, last, level in (("cxx_chain", "return x + 0;", "stone"),
                              ("cxx_chain_effect", "++g_calls; return x;", None)):
        (root / "main.cpp").write_text(f"""#include <vector>
int g_calls = 0;
inline int last(int x) {{ {last} }}
inline int bump(int x) {{ return last(x); }}
struct Row {{ int v; Row(int x) : v(x) {{}} Row(const Row& o) : v(bump(o.v)) {{}} }};
int fill() {{ std::vector<Row> rows; rows.push_back(Row(1)); return rows[0].v; }}
int main() {{ return fill() - 1; }}
""")
        p = build(name, sources=["main.cpp"], stdlib="libstdc++")
        assert p.returncode == 0, p.stderr
        report = json.loads(command(pork, f"--shield={name}", "--shield-json", expected=0 if level else 1))
        rows = {r["name"]: r for r in report["functions"]}
        assert report["level"] == level and {"bump", "last"} <= set(rows), report["functions"]
        assert rows["last"]["level"] == ("stone" if level else "not-stone"), rows["last"]
        assert not any("unlisted" in r for r in rows.values()), rows

    # A lambda passed to a std algorithm in a program: the analysis reads
    # its body as part of the function that writes it, whose row it joins.
    (root / "main.cpp").write_text("""#include <algorithm>
#include <array>
int order(std::array<int, 4>& a) { std::sort(a.begin(), a.end(), [](int x, int y) { return x > y; }); return a[0]; }
int main() { std::array<int, 4> a{1, 2, 3, 4}; return order(a) - 4; }
""")
    p = build("cxx_lambda", sources=["main.cpp"], stdlib="libstdc++")
    assert p.returncode == 0, p.stderr
    report = json.loads(command(pork, "--shield=cxx_lambda", "--shield-json"))
    assert report["level"] == "stone" and not report["gaps"], report
    assert {r["name"] for r in report["functions"]} == {"order", "main"}, report["functions"]

    # The same with a named function object: its call operator has a
    # verdict of its own, so the product has a level.
    (root / "main.cpp").write_text("""#include <algorithm>
#include <array>
struct Greater { bool operator()(int x, int y) const { return x > y; } };
int order(std::array<int, 4>& a) { std::sort(a.begin(), a.end(), Greater{}); return a[0]; }
int main() { std::array<int, 4> a{1, 2, 3, 4}; return order(a) - 4; }
""")
    p = build("cxx_function_object", sources=["main.cpp"], stdlib="libstdc++")
    assert p.returncode == 0, p.stderr
    report = json.loads(command(pork, "--shield=cxx_function_object", "--shield-json"))
    assert report["level"] == "stone" and "Greater::operator()" in {r["name"] for r in report["functions"]}, report

    # Both spellings of a comparator, a specialization of std::less and a
    # member operator<, get the same result: a row of their own and the
    # level, and neither is counted among the library's code.
    comparators = {
        "cxx_less": ("template <> struct std::less<Mine> {\n"
                     "  bool operator()(const Mine& a, const Mine& b) const { return a.v < b.v; }\n};\n",
                     "std::less<Mine>::operator()", "std::less<Mine>::operator()(Mine const&, Mine const&) const"),
        "cxx_member": ("", "Mine::operator<", "Mine::operator<(Mine const&) const"),
    }
    for name, (specialization, row, mangled) in comparators.items():
        member = "" if specialization else " bool operator<(const Mine& o) const { return v < o.v; }"
        (root / "main.cpp").write_text(f"""#include <set>
struct Mine {{ int v;{member} }};
{specialization}int count(std::set<Mine>& s, int v) {{ s.insert(Mine{{v}}); return static_cast<int>(s.size()); }}
int main() {{ std::set<Mine> s; return count(s, 1) - 1; }}
""")
        p = build(name, sources=["main.cpp"], stdlib="libstdc++")
        assert p.returncode == 0, p.stderr
        report = json.loads(command(pork, f"--shield={name}", "--shield-json"))
        rows = {r["name"]: r for r in report["functions"]}
        assert report["level"] == "stone" and rows[row]["level"] == "stone", rows
        assert mangled not in report["std"]["implementation"], report["std"]["implementation"]

    # One inline function in two units is one row: the linker name gives
    # one function of the analysis, which compares the two definitions.
    (root / "twice.hpp").write_text("inline int twice(int x) { return 2 * x; }\n")
    (root / "u1.cpp").write_text('#include "twice.hpp"\nint other(int x);\nint main() { return twice(2) + other(1) - 6; }\n')
    (root / "u2.cpp").write_text('#include "twice.hpp"\nint other(int x) { return twice(x); }\n')
    p = build("cxx_two", sources=["u1.cpp", "u2.cpp"], stdlib="libstdc++")
    assert p.returncode == 0, p.stderr
    report = json.loads(command(pork, "--shield=cxx_two", "--shield-json"))
    rows = [r for r in report["functions"] if r["name"] == "twice"]
    assert report["level"] == "stone" and len(rows) == 1 and rows[0]["object"] == "unit1.o", report["functions"]
    # Two different definitions under one name: no level.
    (root / "u2.cpp").write_text("inline int twice(int x) { return x + x; }\nint other(int x) { return twice(x); }\n")
    p = build("cxx_odr", sources=["u1.cpp", "u2.cpp"], stdlib="libstdc++")
    assert p.returncode == 0, p.stderr
    report = json.loads(command(pork, "--shield=cxx_odr", "--shield-json", expected=1))
    assert report["level"] is None, report

    # The library's own std::less<int> stays the library's.
    (root / "main.cpp").write_text("""#include <set>
int count(std::set<int>& s, int v) { s.insert(v); return static_cast<int>(s.size()); }
int main() { std::set<int> s; return count(s, 1) - 1; }
""")
    p = build("cxx_less_int", sources=["main.cpp"], stdlib="libstdc++")
    assert p.returncode == 0, p.stderr
    report = json.loads(command(pork, "--shield=cxx_less_int", "--shield-json"))
    assert report["level"] == "stone", report

    # A constructor and a destructor defined outside their class (SHD-2): the
    # complete-object and base-object functions (C1/C2, D1/D2) are one row
    # each, in a program and in a library, with and without a standard
    # library. A side effect in the constructor still gives no level, and a
    # library call in its member initializers is a call the analysis saw.
    box = """struct Box { explicit Box(int x); ~Box(); int v; };
Box::Box(int x) : v(x) {}
Box::~Box() {}
int make(int x) { return Box(x).v; }
"""
    (root / "box.cpp").write_text(box)
    (root / "main.cpp").write_text(box + "int main() { return make(0); }\n")
    for name, plan in {"box_program": dict(sources=["main.cpp"]),
                       "box_library": dict(sources=["box.cpp"], product="library"),
                       "box_std": dict(sources=["main.cpp"], stdlib="libstdc++")}.items():
        p = build(name, **plan)
        assert p.returncode == 0, (name, p.stderr)
        report = json.loads(command(pork, f"--shield={name}", "--shield-json"))
        names = sorted(r["name"] for r in report["functions"])
        assert report["level"] == "stone", (name, report)
        assert names.count("Box::Box") == 1 and names.count("Box::~Box") == 1, (name, names)
    # The deleting destructor (D0) of a virtual one frees the object with
    # operator delete (language support) and otherwise only runs the
    # destructor: it joins the destructor's row. The implicit constructor
    # has a verdict of its own, as the compiler wrote it.
    (root / "main.cpp").write_text("""struct Shape { virtual ~Shape(); int n = 0; };
Shape::~Shape() {}
int count() { Shape s; return s.n; }
int main() { return count(); }
""")
    p = build("box_virtual", sources=["main.cpp"], stdlib="libstdc++")
    assert p.returncode == 0, p.stderr
    report = json.loads(command(pork, "--shield=box_virtual", "--shield-json"))
    assert report["level"] == "stone" and not report["gaps"], report
    rows = {r["name"]: r for r in report["functions"]}
    assert rows["Shape::~Shape"]["level"] == "stone" and rows["Shape::Shape"]["level"] == "stone", rows
    (root / "main.cpp").write_text("""struct Shape { Shape() {} virtual ~Shape(); int n = 0; };
Shape::~Shape() {}
int count() { Shape s; return s.n; }
int main() { return count(); }
""")
    p = build("box_virtual_ctor", sources=["main.cpp"], stdlib="libstdc++")
    assert p.returncode == 0, p.stderr
    report = json.loads(command(pork, "--shield=box_virtual_ctor", "--shield-json"))
    assert report["level"] == "stone" and "Shape::~Shape" in {r["name"] for r in report["functions"]}, report
    # A class's own operator delete is more than language support: the
    # deleting destructor stays a gap.
    (root / "main.cpp").write_text("""#include <cstddef>
#include <new>
struct Shape { virtual ~Shape(); static void operator delete(void* p, std::size_t n) { ::operator delete(p, n); } };
Shape::~Shape() {}
int main() { return 0; }
""")
    p = build("box_virtual_delete", sources=["main.cpp"], product="library", stdlib="libstdc++")
    assert p.returncode == 0, p.stderr
    report = json.loads(command(pork, "--shield=box_virtual_delete", "--shield-json", expected=1))
    assert any("deleting destructor reaches more" in g for g in report["gaps"]), report["gaps"]
    (root / "main.cpp").write_text(box.replace("v(x) {}", "v(x) { ++made; }").replace("struct Box", "int made = 0;\nstruct Box", 1)
                                   + "int main() { return make(0); }\n")
    p = build("box_side", sources=["main.cpp"])
    assert p.returncode == 0, p.stderr
    report = json.loads(command(pork, "--shield=box_side", "--shield-json", expected=1))
    rows = {r["name"]: r for r in report["functions"]}
    assert report["level"] is None and rows["Box::Box"]["level"] == "not-stone", rows
    (root / "main.cpp").write_text("""#include <cstring>
struct Buf { explicit Buf(const char* s); ~Buf(); int n; };
Buf::Buf(const char* s) : n(static_cast<int>(std::strlen(s))) {}
Buf::~Buf() {}
int length(const char* s) { return Buf(s).n; }
int main() { return length("ab") - 2; }
""")
    p = build("buf_init", sources=["main.cpp"], stdlib="libstdc++")
    assert p.returncode == 0, p.stderr
    assert subprocess.run([root / "buf_init/product"]).returncode == 0
    report = json.loads(command(pork, "--shield=buf_init", "--trust=trust_cxx.txt", "--shield-json"))
    assert report["level"] == "stone", report
    assert {"name": "strlen", "callers": ["Buf::Buf"]} in report["std"]["functions"], report["std"]

    # Code of an object no product function reaches (an inline function
    # kept by an attribute) gives no level, named (SHD-15).
    (root / "main.cpp").write_text("[[gnu::used]] inline int spare() { return 2; }\nint main() { return 0; }\n")
    p = build("unreached", sources=["main.cpp"], stdlib="libstdc++")
    assert p.returncode == 0, p.stderr
    report = json.loads(command(pork, "--shield=unreached", "--shield-json", expected=1))
    assert report == {"complete": False, "level": None,
                      "reason": "code no product function reaches in unit1.o: _Z5sparev"}, report

    # Unsupported combinations.
    p = build("both", sources=["main.c"], language="c11", stdlib="glibc", runtime=True)
    assert p.returncode != 0 and "exclude each other" in p.stderr, p.stderr
    p = build("cxx", sources=["main.c"], language="c11", stdlib="libstdc++")
    assert p.returncode != 0 and "needs a C++ product" in p.stderr, p.stderr

    # The special members the compiler writes for a type of the project
    # (copy, move, destructor, default constructor) have a verdict of their
    # own, from their class: Stone when each member's is, as written ones.
    slip = """#include <string>
#include <utility>
int g = 0;
struct Inner { int v = 0; Inner() {} Inner(const Inner& o) : v(o.v) { BODY } };
struct Slip { std::string name; Inner in; };
int size_of(Slip s) { return static_cast<int>(s.name.size()) + s.in.v; }
int call(const Slip& s) { return size_of(s); }
int assign(Slip& a, const Slip& b) { a = b; return a.in.v; }
"""
    for name, body, level in (("implicit", "", "stone"), ("implicit_effect", "++g;", None)):
        (root / "slip.cpp").write_text(slip.replace("BODY", body))
        p = build(name, sources=["slip.cpp"], product="library", stdlib="libstdc++")
        assert p.returncode == 0, p.stderr
        report = json.loads(command(pork, f"--shield={name}", "--shield-json", expected=0 if level else 1))
        rows = {r["name"]: r["level"] for r in report["functions"]}
        assert report["level"] == level and not report["gaps"], report
        assert {"Slip::Slip", "Slip::~Slip", "Slip::operator="} <= set(rows), rows
        assert rows["Slip::Slip"] == ("stone" if level else "not-stone"), rows
        assert not any(r.get("unlisted") for r in report["functions"]), report["functions"]
    # Explicitly defaulted ones too.
    (root / "slip.cpp").write_text("""#include <string>
struct S { std::string n; S() = default; S(const S&) = default; ~S() = default; };
int take(S s) { return static_cast<int>(s.n.size()); }
int call(const S& s) { return take(s); }
""")
    p = build("defaulted", sources=["slip.cpp"], product="library", stdlib="libstdc++")
    assert p.returncode == 0, p.stderr
    report = json.loads(command(pork, "--shield=defaulted", "--shield-json"))
    assert report["level"] == "stone" and {"S::S", "S::~S"} <= {r["name"] for r in report["functions"]}, report
    # A lambda passed to a std algorithm: its call operator in the object
    # joins the row of the function that writes it, whose verdict covers
    # its body, captures included. One that breaks a rule makes that
    # function not-stone. A generic lambda's instance, and a lambda's
    # conversion to a function pointer, have no verdict: gaps.
    head = "#include <algorithm>\n#include <array>\nint g = 0;\n"
    cases = (
        ("lambda", "int order(std::array<int, 4>& a) {\n"
                   "  std::sort(a.begin(), a.end(), [](int x, int y) { return x > y; });\n  return a[0];\n}\n",
         "stone", {"order": "stone"}, None),
        ("lambda_capture", "int count(const std::array<int, 4>& a, int limit) {\n  int n = 0;\n"
                           "  std::for_each(a.begin(), a.end(), [&n, limit](int x) { if (x > limit) ++n; });\n"
                           "  return n;\n}\n", "stone", {"count": "stone"}, None),
        ("lambda_global", "int order(std::array<int, 4>& a) {\n"
                          "  std::sort(a.begin(), a.end(), [](int x, int y) { ++g; return x > y; });\n"
                          "  return a[0];\n}\n", None, {"order": "not-stone"}, None),
        # Two lambdas, one only called, one given to std::all_of: the
        # compiler and the analysis number them ($_N) in different orders,
        # and the call is still the one the analysis saw.
        ("lambda_two", "bool small(const std::array<int, 4>& a) {\n  auto lt = [](int v) { return v < 10; };\n"
                       "  return lt(a[0]) && std::all_of(a.begin(), a.end(), [](int v) { return v > 0; });\n}\n",
         "stone", {"small": "stone"}, None),
        ("lambda_generic", "int order(std::array<int, 4>& a) {\n"
                           "  std::sort(a.begin(), a.end(), [](auto x, auto y) { return x > y; });\n"
                           "  return a[0];\n}\n", None, {}, "a lambda is analysed as part of the function"),
        ("lambda_pointer", "using F = int (*)(int);\nstatic int apply(F f, int x) { return f(x); }\n"
                           "int twice(int x) { return apply([](int y) { return y * 2; }, x); }\n",
         None, {}, "__invoke(int): no verdict of its own"),
    )
    for name, text, level, rows, gap in cases:
        (root / "lambda.cpp").write_text(head + text)
        p = build(name, sources=["lambda.cpp"], product="library", stdlib="libstdc++")
        assert p.returncode == 0, p.stderr
        report = json.loads(command(pork, f"--shield={name}", "--shield-json", expected=0 if level else 1))
        assert report["level"] == level, report
        assert {r["name"]: r["level"] for r in report["functions"]} == rows, report["functions"]
        if gap:
            assert any(gap in g for g in report["gaps"]), report["gaps"]
        else:
            assert not report["gaps"], report["gaps"]
    # A lambda given to std code, written there or as a local, leaves the
    # function that writes it: Silver proves the function, and its row
    # stays Stone, since the product's std code may call the lambda with
    # other values than the proof saw.
    for name, text in (
            ("lambda_std", "bool small(const std::array<int, 4>& a) {\n"
                           "  return std::all_of(a.begin(), a.end(), [](int v) { return v < 10; });\n}\n"),
            ("lambda_std_local", "bool small(const std::array<int, 4>& a) {\n  auto lt = [](int v) { return v < 10; };\n"
                                 "  return std::all_of(a.begin(), a.end(), lt);\n}\n")):
        (root / "lambda.cpp").write_text(head + text)
        p = build(name, sources=["lambda.cpp"], product="library", stdlib="libstdc++")
        assert p.returncode == 0, p.stderr
        report = json.loads(command(pork, f"--shield={name}", "--silver", "--silver-jobs=1", "--no-silver-cache",
                                    "--shield-json"))
        [row] = report["functions"]
        assert report["level"] == "stone" and not report["gaps"], (name, report)
        assert "a lambda it writes is code of the product" in row["reason"], (name, row)
    # A lambda in an inline function of a header two units include: one
    # row for the inline function, the lambda's copies with it.
    (root / "top.hpp").write_text("#pragma once\n#include <algorithm>\n#include <array>\n"
                                  "inline int top(std::array<int, 4> a) {\n"
                                  "  std::sort(a.begin(), a.end(), [](int x, int y) { return x > y; });\n"
                                  "  return a[0];\n}\n")
    (root / "u1.cpp").write_text('#include "top.hpp"\nint one(const std::array<int, 4>& a) { return top(a); }\n')
    (root / "u2.cpp").write_text('#include "top.hpp"\nint two(const std::array<int, 4>& a) { return top(a) + 1; }\n')
    p = build("lambda_inline", sources=["u1.cpp", "u2.cpp"], product="library", stdlib="libstdc++")
    assert p.returncode == 0, p.stderr
    report = json.loads(command(pork, "--shield=lambda_inline", "--shield-json"))
    assert report["level"] == "stone" and not report["gaps"], report
    assert sorted(r["name"] for r in report["functions"]) == ["one", "top", "two"], report["functions"]

    # A C++ program without a standard library: its inline code is walked,
    # and the link is the entry stub and the product's objects alone.
    (root / "main.cpp").write_text("struct S { int v = 0; int get() const { return v; } };\n"
                                   "inline int twice(const S& s) { return s.get() * 2; }\n"
                                   "int main() { S s; return twice(s); }\n")
    p = build("free_program", sources=["main.cpp"])
    assert p.returncode == 0, p.stderr
    report = json.loads(command(pork, "--shield=free_program", "--shield-json"))
    assert report["level"] == "stone" and not report["gaps"] and "std" not in report, report
    assert {r["name"] for r in report["functions"]} == {"main", "twice", "S::S", "S::get"}, report["functions"]


    # Two constructors of one class read apart, by their parameters; a
    # function that is not Stone does not list the library calls the
    # analysis saw as unseen.
    (root / "main.cpp").write_text("""#include <vector>
int copies = 0;
struct Row {
  int v;
  explicit Row(int x) : v(x) {}
  Row(const Row& o) : v(o.v) { ++copies; }
};
int fill(int n) {
  std::vector<Row> rows;
  rows.reserve(4);
  for (int i = 0; i < n && i < 4; ++i) rows.push_back(Row(i));
  return static_cast<int>(rows.size());
}
int main() { return fill(2) - 2; }
""")
    p = build("overloads", sources=["main.cpp"], stdlib="libstdc++")
    assert p.returncode == 0, p.stderr
    report = json.loads(command(pork, "--shield=overloads", "--shield-json", expected=1))
    rows = {r["name"]: r for r in report["functions"]}
    assert "Row::Row(int)" in rows and "Row::Row(const Row &)" in rows and "Row::Row" not in rows, rows.keys()
    assert rows["fill"]["level"] == "not-stone" and "uncovered" not in rows["fill"], rows["fill"]
    text = command(pork, "--shield=overloads", expected=1)
    assert "did not see" not in text, text
