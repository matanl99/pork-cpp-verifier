"""Analyze owner fixtures without executing their bodies."""
from pathlib import Path
import subprocess
import sys

root = Path(__file__).resolve().parent.parent
data = root / "tests/data/owner_review"


def analyze(name, *options):
    cmd = [sys.argv[1], "--jobs=1", "--color=never", "--trust", str(data / (name + ".trust")),
           *options, str(data / (name + ".cpp")), "--", "-std=c++23", "-I" + str(root / "include")]
    result = subprocess.run(cmd, capture_output=True, text=True, timeout=40)
    assert result.returncode in (0, 1), result
    return result.stdout


def expect(output, function, verdict):
    assert ": " + function + ": " + verdict in output, output


transfer = analyze("transfer")
for function in ("probe", "probeAssign"):
    expect(transfer, function, "not-stone: loans: passes 'a.r_', which may be empty")
