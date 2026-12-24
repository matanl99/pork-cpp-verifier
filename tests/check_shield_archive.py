"""Verify archive selection and fail closed on stale library evidence."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile

builder = Path(__file__).resolve().parents[1] / "app/shield_build.py"
pork = Path(sys.argv[1]).resolve()


def verify(*args, ok=True):
    p = subprocess.run([sys.executable, "-I", builder, "out", "--pork", pork, *args], cwd=root,
                       text=True, capture_output=True, timeout=60)
    assert p.returncode == (0 if ok else 1), p.stderr
    return p.stdout


with tempfile.TemporaryDirectory() as tmp:
    root = Path(tmp)
    (root / "geo.hpp").write_text("struct P { int v; }; int get(const P&);")
    (root / "main.cpp").write_text('#include "geo.hpp"\nconstexpr P p{0}; int main() { return get(p); }')
    (root / "get.cpp").write_text('#include "geo.hpp"\nstatic int local(int n) { return n; }\n'
                                  'int get(const P& p) { return local(p.v); }')
    (root / "unused.cpp").write_text("int unused() { return 73; }")
    (root / "plan.json").write_text(json.dumps(dict(sources=["main.cpp"],
                                                    archives=[["get.cpp", "unused.cpp"]])))
    verify("--build", "plan.json")
    out = root / "out"
    subprocess.run([out / "product"], timeout=5, check=True)
    data = json.loads(verify())
    assert data["unused"] == ["unit3.o"] and "unit3.o" not in data["units"]
    assert "lib0.a(unit2.o)" in data["trace"]
    assert len(data["units"]["unit2.o"]["symbols"]) == 2
    assert "  abi " in (out / "lib0.a.receipt").read_text()
    for name in ("lib0.a", "lib0.a.receipt", "inventory.json"):
        path = out / name
        original = path.read_bytes()
        if name == "inventory.json":
            data["units"]["unit2.o"]["symbols"].pop()
            path.write_text(json.dumps(data))
        else:
            path.write_bytes(b"old")
        verify(ok=False)
        path.write_bytes(original)
    (root / "geo.hpp").write_text("struct P { int v; int pad; }; int get(const P&);")
    verify(ok=False)
