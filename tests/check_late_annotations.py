"""A discarded Pork annotation must stop analysis before any verdict."""
from pathlib import Path
import subprocess
import sys
import tempfile

binary = Path(sys.argv[1]).resolve()
include = Path(__file__).resolve().parents[1] / "include"


def run(body, *flags, mode="--no-warnings"):
    source.write_text("#include <pork/annotations.hpp>\n" + body)
    return subprocess.run([binary, mode, source, "--", "-std=c++23", f"-I{include}", *flags],
                          capture_output=True, text=True)


with tempfile.TemporaryDirectory() as folder:
    source = Path(folder) / "late.cpp"
    late = """int reference(int x) { return x; }
int wrong(int) { return 1; }
PORK_EQUIVALENT(reference) int wrong(int);
"""
    for mode, flags in [("--silver", []), ("--diamond", ["-w"]),
                        ("--no-warnings", ["-Wno-ignored-attributes"])]:
        result = run(late, *flags, mode=mode)
        assert result.returncode == 2 and "must precede definition" in result.stderr, result
        assert "wrong:" not in result.stdout, result

    for marker in ["PORK_STONE", "PORK_TRUSTED", "PORK_INTERFACE_CONTRACT", "PORK_QUEUE"]:
        body = ("struct Q {}; struct PORK_QUEUE Q;" if marker == "PORK_QUEUE" else
                f"int f() {{ return 1; }} {marker} int f();")
        result = run(body, "-w")
        assert result.returncode == 2 and "must precede definition" in result.stderr, result

    # A forward declaration is enough. An unrelated ignored attribute after
    # the Pork macro must retain the project's warning settings.
    result = run("""int reference(int);
PORK_EQUIVALENT(reference) int impl(int x) { return x; }
int reference(int x) { return x; }
int other() { return 1; }
[[clang::annotate("other")]] int other();
""", "-Wno-ignored-attributes")
    assert result.returncode == 0 and "impl: stone" in result.stdout, result
    assert "must precede definition" not in result.stderr, result
