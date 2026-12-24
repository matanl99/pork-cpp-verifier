"""pork's Shield runtime: built, proved for every length, linked and replayed."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile

builder = Path(__file__).resolve().parents[1] / "app/shield_build.py"


def call(*args, ok=True):
    p = subprocess.run([sys.executable, "-I", builder, *args], cwd=root, text=True, capture_output=True)
    assert p.returncode == (0 if ok else 1), p.stderr
    return p.stdout if ok else p.stderr


with tempfile.TemporaryDirectory() as tmp:
    root = Path(tmp)
    plan = root / "plan.json"
    # pork's runtime: assert, a struct copy (memcpy) and memmove without a C
    # library, each body proved for every length and calling nothing.
    (root / "main.c").write_text(
        "#include <assert.h>\n#include <string.h>\nstruct big { int v[32]; };\n"
        "int main(void) { struct big a = {0}; a.v[3] = 1; struct big b = a;\n"
        "  int buf[4] = {1, 2, 3, 4}; memmove(buf, buf + 1, 3 * sizeof buf[0]);\n"
        "  assert(buf[0] == 2 && b.v[3] == 1); return 0; }\n")
    plan.write_text(json.dumps(dict(language="c11", sources=["main.c"])))
    assert 'add "runtime": true' in call("bare", "--build", plan, ok=False)
    plan.write_text(json.dumps(dict(language="c11", sources=["main.c"], runtime=True)))
    call("runtime", "--build", plan)
    subprocess.run([root / "runtime/product"], check=True, timeout=5)
    rt = json.loads(call("runtime"))["runtime"]
    assert sorted(rt["functions"]) == ["__assert_fail", "memcpy", "memmove", "memset"]
    assert "-ffreestanding" in rt["command"] and rt["prover"]
    path = root / "runtime" / "runtime.o"
    original = path.read_bytes()
    path.write_bytes(b"changed")
    call("runtime", ok=False)
    path.write_bytes(original)
    plan.write_text(json.dumps(dict(language="c11", sources=["main.c"], runtime="yes")))
    assert "runtime is true or false" in call("yes", "--build", plan, ok=False)
