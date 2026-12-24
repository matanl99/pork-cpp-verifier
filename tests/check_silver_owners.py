"""Check owner translation with both reachable errors and successful callers."""
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

if not shutil.which("cbmc"):
    sys.exit(77)
root = Path(__file__).resolve().parents[1]


def verify(source):
    with tempfile.TemporaryDirectory() as work:
        cmd = [sys.argv[1], "--silver", "--no-silver-cache", "--silver-eva=false", "--silver-jobs=2",
               "--jobs=1", "--no-warnings", "--color=never", "--keep-c", work,
               "--trust", str(root / "examples/ownership/scalar.trust"),
               str(root / "tests/unique_owner" / source), "--", "-std=c++23", "-I" + str(root / "include")]
        result = subprocess.run(cmd, text=True, capture_output=True, timeout=100)
        assert result.returncode == 0, result
        models = [path.read_text() for path in Path(work).glob("silver_*.c")]
        return result.stdout.splitlines(), models


def check(lines, names, verdict="silver", reason=""):
    for name in names.split():
        matches = [line for line in lines if line.partition(": ")[2].startswith(name + ": ")]
        assert matches and all(f": {name}: {verdict}" in line and reason in line for line in matches), (name, matches)


array, models = verify("silver_array.cpp")
check(array, "Array::~Array Late::~Late last lateLast empty zero")
check(array, "end lateEnd", "stone: not silver (error)", "precondition")
check(array, "Late::Late", "stone: not silver (model limit)", "owning array")
# Resolve overloads by their source declarations, independent of line numbers.
source = (root / "tests/unique_owner/silver_array.cpp").read_text().splitlines()
for signature, verdict, reason in [
    ("Array()", "silver", ""),
    ("explicit Array(size_t n)", "stone: not silver (model limit)", "owning array"),
    ("Array(Array&& o)", "silver", "up to"),
]:
    locations = [i for i, line in enumerate(source, 1) if line.strip().startswith(signature)]
    assert len(locations) == 1, signature
    check([line for line in array if f"silver_array.cpp:{locations[0]}:" in line.partition(": ")[0]],
          "Array::Array", verdict, reason)
check(array, "Array::clear Array::size cleared")
check(array, "wrongClear", "stone: not silver (error)", "postcondition")
check(array, "Array::resize", "stone: not silver (model limit)", "owning array")
check(array, "replaced grown")
check(array, "resizedEnd", "stone: not silver (error)", "precondition")
check(array, "Array::swap swapped selfSwap")
check(array, "swappedEnd", "stone: not silver (error)", "precondition")
check(array, "Array::operator= constructed assigned")
check(array, "assignedEnd", "stone: not silver (error)", "precondition")
check(array, "selfMove selfMoveSwap")
check(array, "drained")
check(array, "wrongDrain", "stone: not silver (error)", "postcondition")
check(array, "readDrained", "not-stone: loans", "may be empty")
check(array, "staleDrain", "not-stone: loans", "borrows")
check(array, "selfMoveEnd", "stone: not silver (error)", "precondition")
check(array, "SwapMove::operator= oldTarget")
check(array, "shortTarget", "stone: not silver (error)", "precondition")
check(array, "Bounded::Bounded Bounded::resize boundary")
check(array, "overConstructor", "stone: not silver (error)", "precondition of 'Bounded::Bounded'")
check(array, "overResize", "stone: not silver (error)", "precondition of 'Bounded::resize'")
# Each peer method must exercise both aliases, regardless of local names.
for method in ("Array__swap", "Array__operator_", "SwapMove__operator_"):
    entry = re.compile(rf"f_{method}_\w+__entry\((&\w+), \([^?]+\? \1 : (&\w+)\)\);")
    calls = [match.groups() for model in models for match in entry.finditer(model)]
    assert calls and all(receiver != peer for receiver, peer in calls), (method, calls)
assert any("self == &(*o)" in model for model in models)

box, _ = verify("silver_box.cpp")
check(box, "Box<int>::read Box<int>::set Box<double>::read guarded assigned emptyMove readDouble resetValue")
check(box, "wrongValue", "stone: not silver (error)", "postcondition")
check(box, "moved", "not-stone: loans", "may be empty")
check(box, "Box<Point>::Box Box<Point>::read Box<Point>::set Box<Point>::reset Box<Point>::operator= copied newPoint")
check(box, "wrongPoint", "stone: not silver (error)", "postcondition")
