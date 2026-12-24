"""Analyze owner fixtures without executing their bodies."""
from pathlib import Path
import shutil
import tempfile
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


# A computed null replacement may itself read the moved-from object.
# Reject it at the transfer site, before checking the subsequent calls.
for flags, method in [((), "Owner::Owner"), (("-DLITERAL_CTOR",), "Owner::operator=")]:
    transfer = analyze("transfer", flags=flags)
    for function in ("probe", "probeAssign"):
        expect(transfer, function, "not-stone")
    assert method + ": untracked ownership transfer" in transfer, transfer

direct = ("Chain::push_front", "nil", "normal", "attributed", "late_free")
clients = ("one", "many", "call_many", "call_nil", "call_late")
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
    expect(analyze(fixture), "assigned", "not-stone: 'a' is used after std::move(a) "
           "(cannot verify metadata transfer with additional statements, STN-57)")

expect(analyze("extra", flags=("-DTRANSFORM_LENGTH",)), "assigned",
       "not-stone: 'a' is used after std::move(a) (cannot verify move of field 'size_', STN-57)")

storage = analyze("assign")
moves = [line for line in storage.splitlines() if "requires non-empty 'o.data_'" in line]
assert len(moves) == 2 and "'o.n_'" not in storage, storage

if shutil.which("cbmc"):
    for fixture in ("ctor", "assign"):
        with tempfile.TemporaryDirectory() as kept:
            output = analyze(fixture, "--silver", "--silver-jobs=1", "--no-silver-cache",
                             "--silver-eva=false", "--keep-c", kept)
            # They build their own storage: no size bound applies (SLV-128).
            for function in ("last", "direct_last"):
                expect(output, function, "silver: assuming")
            for function in ("end", "direct_end"):
                expect(output, function, "stone: not silver (error): precondition of 'Storage::at'")
            # Check the source in the translated operation, including hidden storage.
            guard = "self != &(*o)" if fixture == "assign" else "self->n_ = ({"
            models = [path.read_text() for path in Path(kept).glob("silver_*.c")]
            assert any(all(fragment in model for fragment in
                           (guard, "(*o).data_.has = 0", "(*o).data_.size = 0", "(*o).n_ = 0"))
                       for model in models), output

# Distinct translation units use the same field names in valid and invalid owners.
def parallel_arrays(jobs):
    cmd = [sys.argv[1], "--color=never", "--jobs=" + str(jobs), "--no-warnings",
           "--trust", str(data / "assign.trust"), str(data / "assign.cpp"),
           str(root / "examples/ownership/array_field.cpp"), "--", "-std=c++23",
           "-Wno-mismatched-new-delete", "-I" + str(root / "include")]
    return subprocess.run(cmd, check=True, capture_output=True, text=True, timeout=40).stdout


serial = parallel_arrays(1)
parallel = parallel_arrays(4)
assert serial == parallel, (serial, parallel)
expect(serial, "last", "stone")
expect(serial, "use", "stone")
for name in ("mismatch", "changed"):
    expect(serial, name, "not-stone: local variable")
