"""SLV-145: with --silver-findings=all, every finding of a function that is
not silver stands on a line of its own under the verdict; without it, the
verdict line alone with (+n more). Both runs prove anew (no cache)."""
import subprocess
import sys
from pathlib import Path

EXPECTED = [
    "  finding: rate.cpp:5: arithmetic overflow on signed * in hits * 100",
    "  finding: rate.cpp:5: division by zero in (hits * 100) / lookups",
    "  finding: rate.cpp:5: arithmetic overflow on signed division in (hits * 100) / lookups",
]


def run(pork, source, *extra):
    proc = subprocess.run([pork, "--silver", "--no-silver-cache", "--summary=no", *extra, str(source), "--",
                           "-std=c++23"], capture_output=True, text=True)
    return proc.stdout.splitlines()


def main():
    pork, data = sys.argv[1], Path(sys.argv[2])
    source = data / "rate.cpp"
    errors = []
    plain = run(pork, source)
    if len(plain) != 1 or not plain[0].endswith("(+2 more)"):
        errors.append(f"without the option: expected the verdict line alone, got {plain}")
    listed = run(pork, source, "--silver-findings=all")
    if len(listed) != 4 or not listed[0].endswith("(+2 more)") or sorted(listed[1:]) != sorted(EXPECTED):
        errors.append(f"--silver-findings=all: expected the verdict and {EXPECTED}, got {listed}")
    for e in errors:
        print("FAIL", e)
    print("silver_findings: ok" if not errors else f"silver_findings: {len(errors)} failed")
    return 1 if errors else 0


if __name__ == "__main__":
    sys.exit(main())
