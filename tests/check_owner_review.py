"""Analyze owner fixtures without executing their bodies."""
from pathlib import Path
import subprocess
import sys

root = Path(__file__).resolve().parent.parent
data = root / "tests/data/owner_review"


def analyze(name, *options, flags=()):
    cmd = [sys.argv[1], "--jobs=1", "--color=never", "--trust", str(data / (name + ".trust")),
           *options, str(data / (name + ".cpp")), "--", "-std=c++23", *flags, "-I" + str(root / "include")]
    result = subprocess.run(cmd, capture_output=True, text=True, timeout=40)
    assert result.returncode in (0, 1), result
    return result.stdout


def expect(output, function, verdict):
    assert ": " + function + ": " + verdict in output, output


transfer = analyze("transfer")
for function in ("probe", "probeAssign"):
    expect(transfer, function, "not-stone: loans: passes 'a.r_', which may be empty")

direct = ("Chain::push_front", "nil", "normal", "attributed")
clients = ("one", "many", "call_many", "call_nil")
for options in ((), ("--local-owners",)):
    rejected = analyze("noreturn", *options)
    for function in direct:
        expect(rejected, function, "not-stone: [[noreturn]] function may return")
    for function in clients:
        expect(rejected, function, "not-stone")
positive = analyze("noreturn", "--local-owners", flags=("-DRETURNING",))
for function in direct + clients:
    expect(positive, function, "stone")

for fixture in ("meta", "extra"):
    expect(analyze(fixture), "assigned", "not-stone: 'a' is used after std::move(a)")
