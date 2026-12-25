"""End-to-end delivery levels, scope, and bounds."""
import json
import re
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

builder = Path(__file__).resolve().parents[1] / "app/shield_build.py"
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
    build("unknown", sources=["main.cpp"])
    failed = json.loads(command(pork, "--shield=unknown", "--shield-json", expected=1))
    assert failed["level"] is None and failed["gaps"]
    (root / "main.cpp").write_text("int global; int main(){return global;}")
    build("unsafe", sources=["main.cpp"])
    failed = json.loads(command(pork, "--shield=unsafe", "--shield-json", expected=1))
    assert failed["level"] is None and failed["complete"] and failed["functions"][0]["limiting"]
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
