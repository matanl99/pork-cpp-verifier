"""End-to-end delivery levels, scope, and bounds."""
import json
import re
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

source = Path(__file__).resolve().parents[1]
builder = source / "app/shield_build.py"
pork = Path(sys.argv[1]).resolve()


def command(*args, expected=0):
    p = subprocess.run(args, cwd=root, text=True, capture_output=True, timeout=100)
    assert p.returncode == expected, (p.returncode, p.stdout, p.stderr)
    return p.stdout


def build(name, **plan):
    path = root / (name + ".json")
    path.write_text(json.dumps(plan))
    command(sys.executable, "-I", builder, name, "--build", path, "--pork", pork)


with tempfile.TemporaryDirectory() as tmp:
    root = Path(tmp)
    (root / "main.cpp").write_text("""#include <pork/annotations.hpp>
#include <string>
int f(int);
int main() { return f(0); }
int bounded(const std::string& s) {
  PORK_PRE(s.size() > 0);
  PORK_POST(int r, r == 1);
  return 1;
}
""")
    (root / "lib.cpp").write_text("""#include <pork/annotations.hpp>
static int helper(int n) { return n; }
int f(int n) {
  PORK_PRE(n >= 0);
  PORK_POST(int r, r >= 0);
  return helper(n);
}
""")
    (root / "unused.cpp").write_text("int unused() { return 73; }")
    (root / "ref.cpp").write_text("int ref() { return 11; }")
    build("out", sources=["main.cpp"], archives=[["lib.cpp", "unused.cpp"]], specification=["ref.cpp"])
    command(root / "out/product")
    args = [pork, "--shield=out", "--shield-json"]
    serial = command(*args, "--jobs=1")
    assert serial == command(*args, "--jobs=4")
    report = json.loads(serial)
    assert report["complete"] and report["level"] == "stone", report
    assert report["unused"] == ["unit3.o"] and report["specification"] and report["external"]
    assert {f["name"] for f in report["functions"]} == {"bounded", "helper", "f", "main"}
    # The text report: the Shield verdict first and last, the summary of
    # the product's functions before the last line; marks only with colour.
    plain = command(pork, "--shield=out").splitlines()
    assert plain[0] == "Shield: stone" and plain[-1] == "Shield: stone", plain
    assert plain[-2] == "pork: 4 functions: 4 stone, 0 not-stone", plain
    assert "  unit1.o main: stone (limiting)" in plain, plain
    # With colour the summary paints its words as in an ordinary run.
    marked = re.sub("\x1b\\[[0-9;]*m", "", command(pork, "--shield=out", "--color=always")).splitlines()
    assert marked[0] == "🛡️ Shield: stone" and marked[-1] == "🛡️ Shield: stone", marked
    assert marked[-4:-1] == ["🐷 4 functions:", "🗿 4 stone", "👺 0 not-stone"], marked
    assert "  🗿 unit1.o main: stone (limiting)" in marked, marked
    assert command(pork, "--shield=out", "--color=never") == "\n".join(plain) + "\n"
    bad = command(pork, "--shield=out", "--color=sometimes", expected=2)
    assert bad == "Shield unavailable: --color=sometimes: expected auto, always or never\n", bad
    # A reason from the builder has the prefix once.
    missing = command(pork, "--shield=absent", expected=1)
    assert missing.startswith("Shield unavailable: [Errno 2] No such file or directory: ") and \
        missing.count("Shield unavailable") == 1, missing

    # The spec quotes Shield lines with the words of core/Levels.hpp: a
    # level a Shield verdict may say, or the word of a delivery without one.
    table = (source / "core/Levels.hpp").read_text()
    no_level = re.search(r'kShieldNoLevel = "([a-z]+)"', table).group(1)
    shield_words = re.findall(r'\{LevelName::\w+, "([a-z-]+)", "[^"]+", [^,]+, (?:true|false), true\}', table)
    assert shield_words == ["stone", "bronze", "silver", "gold", "diamond"], shield_words
    quoted = re.findall(r"`Shield:\s+([^`]*)`", (source / "spec/5_shield.txt").read_text())
    assert quoted, "no quoted Shield line in the spec"
    for line in quoted:
        word = re.split(r"[\s,]", line, maxsplit=1)[0]
        assert word in shield_words or word in (no_level, "<level>"), line
    if shutil.which("cbmc"):
        options = ["--gold", "--vector-bound=8", "--silver-jobs=1", "--no-silver-cache"]
        report = json.loads(command(*args, *options))
        assert report["level"] == "silver", report
        rows = {r["name"]: r for r in report["functions"]}
        assert rows["bounded"]["level"] == "gold" and rows["bounded"]["size_bound"] == 8
        assert rows["bounded"]["assumptions"] and rows["f"]["preconditions"] == ["n >= 0"]
        assert rows["main"]["limiting"] and rows["helper"]["limiting"]
        text = command(pork, "--shield=out", *options)
        lines = text.splitlines()
        assert lines[0] == "Shield: silver" and lines[-1] == "Shield: silver" and "up to 8 elements" in text, text
        assert lines[-2].startswith("pork: 4 functions: 4 stone, ") and " gold (" in lines[-2], text
    (root / "out/product").write_bytes(b"other")
    failed = json.loads(command(*args, expected=1))
    assert failed["level"] is None and not failed["complete"] and "product" in failed["reason"]
    (root / "main.cpp").write_text("struct A { static int f(); }; int A::f(){return 0;} int main(){return A::f();}")
    # A member function defined outside its class is product code with a
    # verdict of its own (SHD-15), matched by its linker name.
    build("member", sources=["main.cpp"])
    report = json.loads(command(pork, "--shield=member", "--shield-json"))
    assert report["level"] == "stone" and {r["name"] for r in report["functions"]} == {"main", "A::f"}, report
    (root / "main.cpp").write_text("int global; int main(){return global;}")
    build("unsafe", sources=["main.cpp"])
    failed = json.loads(command(pork, "--shield=unsafe", "--shield-json", expected=1))
    assert failed["level"] is None and failed["complete"] and failed["functions"][0]["limiting"]
    (root / "main.cpp").write_text("int main(int argc, char**) { return argc; }")
    # A header in the plan's include directory is the project's: its
    # function is analysed and is a product function of its own.
    (root / "include/geo").mkdir(parents=True)
    (root / "include/geo/half.hpp").write_text("static inline int half(int x) { return x / 2; }\n")
    (root / "main.cpp").write_text('#include "geo/half.hpp"\nint main() { return half(0); }\n')
    build("includes", sources=["main.cpp"], includes=["include"])
    report = json.loads(command(pork, "--shield=includes", "--shield-json"))
    assert report["level"] == "stone" and {r["name"] for r in report["functions"]} == {"main", "half"}, report
    (root / "main.cpp").write_text("int main(int argc, char**) { return argc; }")
    build("args", sources=["main.cpp"])
    failed = json.loads(command(pork, "--shield=args", "--shield-json", expected=1))
    assert failed["level"] is None and not failed["complete"]
    (root / "main.cpp").write_text("""#include <pork/annotations.hpp>
int main() { PORK_DEPENDS_RESULT(); return 0; }
""")
    build("bronze", sources=["main.cpp"])
    bronze = json.loads(command(pork, "--shield=bronze", "--shield-json"))
    assert bronze["level"] == "bronze", bronze

    (root / "main.cpp").write_text('''extern "C" int memcpy(int x) { return x; }
extern "C" int memset(int x) { return x; }
extern "C" void __stack_chk_fail() {}
int main() { return 0; }
''')
    build("reserved", sources=["main.cpp"])
    rejected = json.loads(command(pork, "--shield=reserved", "--shield-json", expected=1))
    assert rejected["level"] is None
    assert {row["name"] for row in rejected["functions"] if "STN-248" in row["reason"]} == {
        "memcpy", "memset", "__stack_chk_fail"}

    for name, body in (("conditional", """int div(int a, int b) {
#ifndef PORK_ANALYSIS
  return a / b;
#else
  return b == 0 ? 0 : a / (b == -1 ? 1 : b);
#endif
}
int main() { return div(1, 0); }
"""), ("whole", """#ifndef PORK_ANALYSIS
int hidden() { return 7; }
#endif
int main() { return 0; }
""")):
        (root / "main.cpp").write_text(body)
        build(name, sources=["main.cpp"])
        report = json.loads(command(pork, "--shield=" + name, "--shield-json", expected=1))
        assert report["level"] is None and (report["gaps"] or any(
            "PORK_ANALYSIS" in row["reason"] for row in report["functions"])), report

    # SHD-6, SHD-10: trusted code is part of the product without a level.
    # The verdict line counts it, the report names it, a trusted function
    # shows the SHA-256 of its definition's text, and PORK_EFFECT is listed
    # apart from PORK_TRUSTED.
    trusted_source = """#include <pork/annotations.hpp>
PORK_TRUSTED int half(int n) { return n / 2; }
PORK_TRUSTED PORK_EFFECT(reads) int peek(int n);
int peek(int n) { return n; }
class Box {
  PORK_TRUSTED int handle_;
 public:
  Box() = delete;
  Box(const Box&) = delete;
  Box& operator=(const Box&) = delete;
};
int open_box(const Box&) { return 1; }
int twice(int n) { return half(n) + peek(n); }
int main() { return twice(4); }
"""
    (root / "main.cpp").write_text(trusted_source)
    build("trusted", sources=["main.cpp"])
    line = "Shield: stone, 2 trusted functions, 1 trusted field, 1 declared effect"
    text = command(pork, "--shield=trusted").splitlines()
    assert text[0] == line and text[-1] == line, text
    assert "  trusted function: half" in text and "  trusted field: Box::handle_" in text, text
    assert "  declared effect: peek: reads its arguments, keeps no loan" in text, text
    assert "  unit1.o half: trusted" in text and "  unit1.o twice: stone (limiting)" in text, text
    report = json.loads(command(pork, "--shield=trusted", "--shield-json"))
    assert report["level"] == "stone", report
    assert report["trusted"] == {"functions": ["half", "peek"], "fields": ["Box::handle_"],
                                 "effects": [{"name": "peek", "effect": "reads its arguments, keeps no loan"}],
                                 "contracts": []}, report
    rows = {r["name"]: r for r in report["functions"]}
    assert not rows["half"]["limiting"] and rows["half"]["declared_effect"] is None, rows["half"]
    assert rows["peek"]["declared_effect"] == "reads its arguments, keeps no loan", rows["peek"]
    assert re.fullmatch("[0-9a-f]{64}", rows["half"]["body_sha256"]), rows["half"]
    assert "body_sha256" not in rows["twice"], rows["twice"]
    # A change to a trusted body changes its hash.
    (root / "main.cpp").write_text(trusted_source.replace("n / 2", "n / 3"))
    build("trusted2", sources=["main.cpp"])
    changed = {r["name"]: r for r in json.loads(command(pork, "--shield=trusted2", "--shield-json"))["functions"]}
    assert changed["half"]["body_sha256"] != rows["half"]["body_sha256"], changed["half"]
    assert changed["peek"]["body_sha256"] == rows["peek"]["body_sha256"], changed["peek"]
    # Nothing checked: a product of trusted functions only has no level.
    (root / "main.cpp").write_text("#include <pork/annotations.hpp>\nPORK_TRUSTED int main() { return 0; }\n")
    build("all_trusted", sources=["main.cpp"])
    report = json.loads(command(pork, "--shield=all_trusted", "--shield-json", expected=1))
    assert report["level"] is None and report["complete"] and report["trusted"]["functions"] == ["main"], report
    # A not-stone function still gives no level, trusted code or not.
    (root / "main.cpp").write_text(trusted_source.replace("int twice(int n) {", "int g; int twice(int n) { ++g;"))
    build("trusted_rejected", sources=["main.cpp"])
    report = json.loads(command(pork, "--shield=trusted_rejected", "--shield-json", expected=1))
    assert report["level"] is None, report
    assert command(pork, "--shield=trusted_rejected", expected=1).splitlines()[0] == "Shield: unavailable"
    # SHD-13: under Silver a trusted function's contract (--contracts) is
    # assumed by its callers; the product keeps the level its proofs reach,
    # and the verdict line counts the trusted contracts, the report names
    # each with its file and hash. Without the contract the callers stay
    # Stone ("no contract for 'half'").
    if shutil.which("cbmc"):
        (root / "main.cpp").write_text("""#include <pork/annotations.hpp>
PORK_TRUSTED int half(int x) { return x / 2; }
int use(int x) {
  PORK_PRE(x >= 0 && x <= 1000);
  return 1000 / (half(x) + 1);
}
int main() { return use(4); }
""")
        (root / "half.contracts.c").write_text("""#include "pork_contracts.h"
int half__int(int x) {
  __CPROVER_assert(x >= 0, "precondition of 'half': x >= 0");
  int r = __VERIFIER_nondet_int();
  __CPROVER_assume(r >= 0 && r <= x);
  return r;
}
""")
        build("contract", sources=["main.cpp"])
        silver = ["--shield=contract", "--silver", "--silver-jobs=1", "--no-silver-cache"]
        assert command(pork, *silver).splitlines()[0] == "Shield: stone, 1 trusted function"
        text = command(pork, *silver, "--contracts=half.contracts.c").splitlines()
        line = "Shield: silver, 1 trusted function, 1 trusted contract"
        assert text[0] == line and text[-1] == line, text
        assert any(t.startswith("  trusted contract: half (half.contracts.c sha256 ") for t in text), text
        assert "    assumes the contract of half" in text, text
        assert "(2 of them assuming a trusted contract)" in text[-2], text
        report = json.loads(command(pork, *silver, "--contracts=half.contracts.c", "--shield-json"))
        assert report["level"] == "silver", report
        [contract] = report["trusted"]["contracts"]
        assert contract["name"] == "half" and contract["file"] == "half.contracts.c", contract
        assert re.fullmatch("[0-9a-f]{64}", contract["sha256"]), contract

        # A lambda's code joins the row of the function that writes it. A
        # lambda that stays there (called where it is written, or a local
        # only called) keeps the function's proof, which covers every call
        # of it; a run-time error at one of them is found.
        for name, text, level in (
                ("lambda", "int half(int x) {\n  auto f = [](int y) { return y / 2; };\n  return f(x);\n}\n", "silver"),
                ("lambda_direct", "int tenth(int x) {\n  return [](int y) { return y / 10; }(x);\n}\n", "silver"),
                ("lambda_error", "int odd(int x) {\n  auto f = [](int y) { return 100 / y; };\n"
                                 "  int a = f(1);\n  int b = f(x - x);\n  return a > b ? a : b;\n}\n", "stone")):
            (root / "lambda.cpp").write_text(text)
            build(name, sources=["lambda.cpp"], product="library")
            report = json.loads(command(pork, "--shield=" + name, "--silver", "--silver-jobs=1", "--no-silver-cache",
                                        "--shield-json"))
            [row] = report["functions"]
            assert report["level"] == level and not report["gaps"], (name, report)
            assert "a lambda it writes" not in row.get("reason", ""), (name, row)
        assert "division by zero" in row["reason"], row

        # SHD-18: a proved declared exit keeps its level, with its clause in
        # the row and in the list of declared exits; an unproved
        # declaration has neither and is judged by its verdict.
        (root / "exits.cpp").write_text("""#include <pork/annotations.hpp>
#include <stdexcept>
int count(int n) {
  PORK_THROWS_IF(std::runtime_error, n < 0);
  PORK_POST(int r, r == n && r >= 0);
  if (n < 0) throw std::runtime_error("negative");
  return n;
}
int narrow(int n) {
  PORK_THROWS_IF(std::runtime_error, n < -1);
  if (n < 0) throw std::runtime_error("negative");
  return n;
}
""")
        build("exits", sources=["exits.cpp"], product="library", stdlib="libstdc++")
        exits = ["--shield=exits", "--silver", "--silver-jobs=1", "--no-silver-cache"]
        report = json.loads(command(pork, *exits, "--shield-json"))
        rows = {r["name"]: r for r in report["functions"]}
        # narrow limits the product to Stone in both forms, whatever count gets.
        assert report["complete"] and report["level"] == "stone", report
        assert rows["narrow"]["level"] == "stone" and rows["narrow"]["limiting"] and "exit" not in rows["narrow"], rows
        listed = [e["name"] for e in report["declared_exits"]]
        text = command(pork, *exits)
        lines = text.splitlines()
        assert lines[0].startswith("Shield: stone") and lines[-1] == lines[0], text
        assert any(t.endswith(" narrow: stone (limiting) (interface)") for t in lines), text
        if "declared exceptional exits (PORK_THROWS_IF)" in rows["count"]["reason"]:
            # Silver does not yet publish a declared exit: no clause anywhere.
            assert "exit" not in rows["count"] and listed == [] and "declared exits:" not in text, report
        else:
            assert rows["count"]["level"] == "silver", rows
            assert rows["count"]["exit"] == {"type": "std::runtime_error", "guard": "n < 0"}, rows
            assert listed == ["count"] and report["declared_exits"][0]["interface"], report
            assert any(t.endswith(" count: silver (throws std::runtime_error if n < 0) (interface)")
                       for t in text.splitlines()), text
            assert "declared exits:\n  count: throws std::runtime_error if n < 0\n    interface: " in text, text
