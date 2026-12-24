"""Analyze the closed scalar owner protocol without running the fixtures."""
from pathlib import Path
import shutil
import subprocess
import sys

root = Path(__file__).resolve().parents[1]
data = root / "tests/data/owner_flow"


def analyze(file, *options):
    result = subprocess.run([sys.argv[1], "--jobs=1", "--color=never", "--no-warnings",
                             "--trust", str(data / "owner.trust"), *options, str(data / file),
                             "--", "-std=c++23", "-I" + str(root / "include")],
                            text=True, capture_output=True, timeout=90)
    assert result.returncode in (0, 1), result
    return result.stdout


flow = analyze("flow.cpp", "--flow")
assert "not computed" not in flow, flow
for fragment in ("flow: return <- fallback, this.p_, this.p_[*]", "flow: o.p_ <- nothing",
                 "flow: this.p_ <- o.p_", ": stored: bronze", ": moved: bronze",
                 ": wrong: stone: not bronze: the result depends on y",
                 ": wrong_fallback: stone: not bronze: the result depends on y"):
    assert fragment in flow, flow

proof = ["--gold", "--silver-jobs=1", "--no-silver-cache", "--silver-eva=false"] if shutil.which("cbmc") else []
assignment = analyze("assign.cpp", "--flow", *proof)
for function in ("assigned", "self"):
    level = "gold" if proof else "bronze"
    assert f": {function}: {level}" in assignment, assignment
if proof:
    assert ": emptied: gold" in assignment and ": Owner::operator=: silver" in assignment, assignment
for function in ("expired", "empty_self"):
    assert f": {function}: not-stone: loans:" in assignment, assignment
assert ": through_alias: not-stone:" in assignment, assignment
assert ": wrong_source: stone: not bronze: the result depends on y" in assignment, assignment
