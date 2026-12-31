#!/usr/bin/env python3
"""Exercise corpus snapshots in two independent source trees."""

import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parent.parent

MOCK = """#!/usr/bin/env python3
from pathlib import Path
import sys

for arg in sys.argv[1:sys.argv.index("--")]:
    path = Path(arg)
    if path.suffix not in (".c", ".cpp"):
        continue
    source = path.read_text()
    if "broken" in source:
        sys.exit(2)
    if "expect-error" in source:
        print(f"{path}:1:1: error: invalid", file=sys.stderr)
        sys.exit(2)
    print(f"{path}:1:1: {source.strip()} in {len(str(path))} ms")
"""


def clone(path):
    for name in ("tools/corpus_oracle.py", "tools/verdict_diff.py",
                 "tests/check_corpus.py", "tests/pork_cache.py"):
        target = path / name
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(ROOT / name, target)
    (path / "corpus" / "multi").mkdir(parents=True)
    (path / "corpus" / "multi" / "a.cpp").write_text("stone\n")
    (path / "corpus" / "multi" / "b.cpp").write_text("stone\n")
    (path / "corpus" / "error.c").write_text("// expect-error: invalid\nint invalid;\n")
    (path / "corpus" / "gone.c").write_text("stone\n")
    (path / "corpus" / "silver.cpp").write_text("// pork-args: --silver\nbroken\n")
    pork = path / "pork"
    pork.write_text(MOCK)
    pork.chmod(0o755)
    return path


def invoke(tree, code, *args):
    run = subprocess.run([sys.executable, "-I", str(tree / "tools" / "corpus_oracle.py"), *args],
                         cwd=tree, capture_output=True, text=True)
    assert run.returncode == code, (args, run.returncode, run.stdout, run.stderr)
    return run


def snapshot(tree, filename, code=0, *args):
    return invoke(tree, code, "snapshot", filename, "--pork", "pork", "--memory-max=", *args)


def main():
    with tempfile.TemporaryDirectory() as tmp:
        base = clone(Path(tmp) / "base")
        patch = clone(Path(tmp) / "much longer patch path")
        snapshot(base, "base.json")
        snapshot(patch, "patch.json")
        old = base / "base.json"
        new = patch / "patch.json"
        original = old.read_text()
        assert original == new.read_text()
        cases = json.loads(original)["cases"]
        assert set(cases) == {"multi", "error.c", "gone.c"}
        assert cases["error.c"] == ["corpus/error.c:1:1: error: invalid", "(exit status 2)"]
        assert cases["multi"] == ["corpus/multi/a.cpp:1:1: stone in <time>",
                                  "corpus/multi/b.cpp:1:1: stone in <time>", "(exit status 0)"]
        invoke(base, 0, "compare", str(old), str(new))

        (patch / "corpus" / "multi" / "b.cpp").write_text("not-stone\n")
        (patch / "corpus" / "gone.c").unlink()
        (patch / "corpus" / "new.cpp").write_text("stone\n")
        snapshot(patch, "patch.json")
        diff = invoke(base, 1, "compare", str(old), str(new)).stdout
        assert "-corpus/multi/b.cpp:1:1: stone" in diff
        assert "+corpus/multi/b.cpp:1:1: not-stone" in diff
        assert "--- gone.c (base)\n+++ /dev/null" in diff
        assert "--- /dev/null\n+++ new.cpp (patch)" in diff

        (base / "corpus" / "gone.c").write_text("broken\n")
        failed = snapshot(base, "base.json", 2)
        assert "FAILED gone.c: exit status 2" in failed.stderr
        for cases_only in ("silver.cpp", "../other.cpp"):
            snapshot(base, "base.json", 2, "--only", cases_only)
        assert old.read_text() == original
        snapshot(base, "selected.json", 0, "--only", "error.c")
        assert set(json.loads((base / "selected.json").read_text())["cases"]) == {"error.c"}
        new.write_text('{"version": 1, "cases": {"error.c": false}}')
        invoke(base, 2, "compare", str(old), str(new))


if __name__ == "__main__":
    main()
