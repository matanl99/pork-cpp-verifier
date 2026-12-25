"""Exercise a real link and independent replay of the delivery."""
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
    (root / "main.cpp").write_text("int f(); int main() { return f(); }")
    (root / "f.cpp").write_text("int f() { return VALUE; }")
    (root / "ref.cpp").write_text("int ref() { return 1; }")
    plan = root / "plan.json"
    initial = dict(sources=["main.cpp", "f.cpp"], defines=["VALUE=0"], specification=["ref.cpp"])
    plan.write_text(json.dumps(initial))
    call("out", "--build", plan)
    subprocess.run([root / "out/product"], check=True, timeout=5)
    inv = json.loads(call("out"))
    assert len(inv["units"]) == 2 and inv["specification"]
    for change in (dict(defines=["VALUE=1"]), dict(flags=["-flto"])):
        plan.write_text(json.dumps(initial | change))
        call("out", ok=False)
    plan.write_text(json.dumps(initial))
    # A specification source is bound by its text (SHD-3): the analysis
    # reads it, so a changed reference is a changed build input.
    (root / "ref.cpp").write_text("int ref() { return 2; }")
    call("out", ok=False)
    (root / "ref.cpp").write_text("int ref() { return 1; }")
    call("out")
    for name in ("unit2.o", "product", "symbols.json", "inventory.json"):
        path = root / "out" / name
        original = path.read_bytes()
        if name == "inventory.json":
            del inv["units"]["unit2.o"]
            path.write_text(json.dumps(inv))
        else:
            path.write_bytes(b"changed")
        call("out", ok=False)
        path.write_bytes(original)
    # An inventory of another format, or of none (one an older pork
    # built), says so rather than that the inventory changed.
    path = root / "out/inventory.json"
    original = path.read_bytes()
    for format in (None, 0):
        old = json.loads(original)
        if format is None:
            del old["format"]
        else:
            old["format"] = format
        path.write_text(json.dumps(old))
        error = call("out", ok=False)
        named = "none" if format is None else format
        assert f"built by another inventory format ({named}, this pork reads 4): rebuild the directory" in error, error
    path.write_bytes(original)
    call("out")
    plan.write_text(json.dumps(dict(sources=[*initial["sources"], "ref.cpp"], defines=["VALUE=0"])))
    call("linked", "--build", plan)
    linked = json.loads(call("linked"))
    assert len(linked["units"]) == 3 and not linked["specification"]

    # The minimal startup supplies no thread-local stack guard.
    plan.write_text(json.dumps(dict(sources=["main.cpp"])))
    (root / "main.cpp").write_text("int main() { int a[2]; a[0] = 0; return a[0]; }")
    call("array", "--build", plan)
    assert "-fno-stack-protector" in json.loads(call("array"))["flags"]
    subprocess.run([root / "array/product"], check=True, timeout=5)

    (root / "main.cpp").write_text(
        "extern int absent() __attribute__((weak)); int main(){ return absent(); }")
    assert "unresolved product symbols" in call("weak", "--build", plan, ok=False)

    # A C product (c11 or c23, not a GNU dialect): .c sources built with clang.
    (root / "main.c").write_text("int f(int a);\nint main(void) { return f(0); }\n")
    (root / "f.c").write_text("int f(int a) { return a; }\n")
    for language in ("c11", "c23"):
        plan.write_text(json.dumps(dict(language=language, sources=["main.c", "f.c"])))
        call(language, "--build", plan)
        c = json.loads(call(language))
        assert "-std=" + language in c["flags"] and c["units"]["unit1.o"]["command"][0] == "clang"
        subprocess.run([root / language / "product"], check=True, timeout=5)
    # Include directories: each a directory, named once; without the one
    # a source needs, it does not compile.
    (root / "headers").mkdir()
    (root / "headers/value.hpp").write_text("#define VALUE 0\n")
    (root / "uses.cpp").write_text('#include "value.hpp"\nint main() { return VALUE; }\n')
    plan.write_text(json.dumps(dict(sources=["uses.cpp"], includes=["headers"])))
    call("inc", "--build", plan)
    assert any(f.endswith("/headers") for f in json.loads(call("inc"))["flags"])
    for i, (includes, reason) in enumerate(((["headers", "./headers"], "named twice"),
                                            (["uses.cpp"], "not a directory"), ("headers", "list of directories"))):
        plan.write_text(json.dumps(dict(sources=["uses.cpp"], includes=includes)))
        assert reason in call(f"inc_bad{i}", "--build", plan, ok=False)
    plan.write_text(json.dumps(dict(sources=["uses.cpp"])))
    call("inc_none", "--build", plan, ok=False)
    plan.write_text(json.dumps(dict(language="gnu11", sources=["main.c"])))
    assert "unsupported language" in call("gnu", "--build", plan, ok=False)
    plan.write_text(json.dumps(dict(language="c11", sources=["main.cpp"])))
    assert "invalid or duplicate input" in call("mixed", "--build", plan, ok=False)
