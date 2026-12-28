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
    # SLV-81: make the prover reach its unwinding assertion too. The
    # fallback --unwind=4 must not duplicate the local seven-step limit.
    # The loop is the test's own: corpus 959's grown is proved by induction
    # since signed counters are induction counters (SLV-125).
    root = Path(__file__).resolve().parents[1]
    loop = data / "grown.cpp"
    lines = run(pork, loop, "--silver-findings=all", "--silver-function=grown",
                "--unwind=4", "--max-array-unwind=8", "--vector-bound=2", "--vector-growth=0",
                "--silver-eva=false", "--silver-hunt=0", f"--extra-arg=-I{root / 'include'}")
    verdict = [line for line in lines if ": grown: " in line]
    findings = [line for line in lines if line.startswith("  finding: ")]
    if (len(verdict) != 1 or "(+" in verdict[0] or len(findings) != 1
            or "unrolling limit of 7 steps" not in findings[0]):
        errors.append(f"expected only the local seven-step limit, got {lines}")
    for e in errors:
        print("FAIL", e)
    print("silver_findings: ok" if not errors else f"silver_findings: {len(errors)} failed")
    return 1 if errors else 0


if __name__ == "__main__":
    sys.exit(main())
