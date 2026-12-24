"""SLV-150: a function that is not silver without a proof of its own (no
answer, a bound of the model, a form that is not translated) has a line under
its verdict with the checks of its code that are not done; a function with a
finding has none. Proves anew (no cache)."""
import subprocess
import sys
from pathlib import Path

EXPECTED = {
    "half_sum": "  unchecked beyond the model: overflow (line 12)",
    "scramble": "  unchecked: precondition of 'std::span::operator[]' (lines 22, 23), pointer (line 22), "
                "overflow (lines 25, 26)",
    "same": "  unchecked: unknown",
    "divide": None,
    "nine": "  unchecked beyond the model: pointer (line 44), index (line 44)",
    "kept": "  unchecked beyond the model: pointer (line 48), index (line 48), assertion (line 48)",
}


def main():
    pork, data = sys.argv[1], Path(sys.argv[2])
    include = Path(__file__).resolve().parent.parent / "include"
    proc = subprocess.run([pork, "--silver", "--no-silver-cache", "--summary=no", "--silver-timeout=1",
                           "--silver-hunt=0", "--max-array-unwind=64", "--vector-bound=128", str(data / "unchecked.cpp"), "--",
                           "-std=c++23", f"-I{include}"], capture_output=True, text=True)
    lines = proc.stdout.splitlines()
    got = {}
    for i, line in enumerate(lines):
        if line.startswith("  "):
            continue
        name = line.split(": ")[1] if ": " in line else line
        following = lines[i + 1] if i + 1 < len(lines) and lines[i + 1].startswith("  unchecked") else None
        got[name] = following
    errors = []
    for name, want in EXPECTED.items():
        if name not in got:
            errors.append(f"{name}: no verdict in {lines}")
        elif got[name] != want:
            errors.append(f"{name}: expected {want!r}, got {got[name]!r}")
    for e in errors:
        print("FAIL", e)
    print("silver_unchecked: ok" if not errors else f"silver_unchecked: {len(errors)} failed")
    return 1 if errors else 0


if __name__ == "__main__":
    sys.exit(main())
