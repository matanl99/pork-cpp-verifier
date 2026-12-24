"""Integration test: a hand-written unique owner (UniqueInt) through the
whole chain. Runs pork --gold on unique_owner.cpp and checks each function
against the `// expect:` comment right above it: the verdict shall start
with the expected text.

    check_unique_owner.py <pork> <dir with unique_owner.cpp/.trust> <pork include dir>

Exit 77 (skipped) without cbmc.
"""
import re
import shutil
import subprocess
import sys
from pathlib import Path

EXPECT = re.compile(r"^\s*//\s*expect:\s*(.+?)\s*$")
VERDICT = re.compile(r"^[^:]*unique_owner\.cpp:(\d+):\d+: (.+?): (gold|silver|bronze|stone|not-stone)(.*)$")


def expectations(source):
    out, pending = {}, None
    for n, line in enumerate(source.read_text().splitlines(), start=1):
        if m := EXPECT.match(line):
            pending = m.group(1)
        elif pending is not None and line.strip() and not line.strip().startswith("//"):
            out[n] = pending
            pending = None
    return out


def main():
    if not shutil.which("cbmc"):
        print("unique_owner: SKIP (no cbmc)")
        return 77
    pork, src, include = Path(sys.argv[1]).resolve(), Path(sys.argv[2]), Path(sys.argv[3])
    source = src / "unique_owner.cpp"
    p = subprocess.run([str(pork), "--gold", "--color=never", "--no-silver-cache", "--silver-jobs=2",
                        f"--trust={src / 'unique_owner.trust'}", str(source), "--", "-std=c++23", f"-I{include}"],
                       capture_output=True, text=True)
    got = {}
    for line in (p.stdout + p.stderr).splitlines():
        if m := VERDICT.match(line):
            got[int(m.group(1))] = (m.group(2), m.group(3) + m.group(4))
    failures = []
    for line, want in sorted(expectations(source).items()):
        if line not in got:
            failures.append(f"line {line}: no verdict, expected '{want}'")
        elif not got[line][1].startswith(want):
            failures.append(f"line {line} {got[line][0]}: expected '{want}', got '{got[line][1]}'")
    for f in failures:
        print("FAIL " + f)
    print("unique_owner: " + ("FAIL" if failures else "PASS"))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
