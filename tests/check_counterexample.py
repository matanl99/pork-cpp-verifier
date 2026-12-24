"""--silver-counterexample: sizes of sized inputs, and the inputs without a value by name."""
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

if not shutil.which("cbmc"):
    sys.exit(77)

source = """
#include <span>
#include <string>
#include <string_view>
#include <vector>
struct Box {
  int w = 0;
  int pick(const std::vector<int>& v, int i) const { return v[static_cast<unsigned>(i)] + w; }
};
char text(const std::string& a) { return a[60]; }
char view(std::string_view s) { return s[5]; }
int fixed(std::span<const int, 4> s, int i) { return s[static_cast<unsigned>(i)]; }
int object(const Box& b, int d) { return 100 / (b.w - d); }
int scalars(int a, int b) { return a / b; }
"""

# The lines under each verdict, in order. A value the prover chooses freely
# is not compared.
expected = {
    "Box::pick": ["v.size() = ", "i = ", "(inputs not shown: this)"],
    "text": ["a.size() = "],
    "view": ["s.size() = "],
    "fixed": ["s.size() = 4", "i = "],
    "object": ["d = ", "(inputs not shown: b)"],
    "scalars": ["a = ", "b = 0"],
}

with tempfile.TemporaryDirectory() as tmp:
    d = Path(tmp)
    src = d / "input.cpp"
    src.write_text(source)
    include = Path(__file__).resolve().parents[1] / "include"
    out = subprocess.run(
        [sys.argv[1], "--silver", "--silver-counterexample", "--no-silver-cache", f"--silver-cache={d / 'cache'}",
         "--color=never", "--progress=no", "--no-warnings", str(src), "--", "-std=c++23", f"-I{include}"],
        capture_output=True, text=True, timeout=300).stdout

shown = {}
name = None
for line in out.splitlines():
    if line.startswith("    ") and name is not None:
        shown[name].append(line.strip())
    elif ": stone: not silver" in line:
        name = line.split(": ")[1]
        shown[name] = []
    elif not line.startswith("  "):
        name = None

bad = []
for name, lines in expected.items():
    got = shown.get(name)
    ok = got is not None and len(got) == len(lines) and all(g.startswith(w) for g, w in zip(got, lines))
    # A size is a plain number: no suffix of the C type.
    ok = ok and all(g.split(" = ")[1].lstrip("-").isdigit() for g in got if ".size() = " in g)
    if not ok:
        bad.append(f"{name}: expected {lines}, got {got}")
if bad:
    print("\n".join(bad))
    print(out)
    sys.exit(1)
print("PASS")
