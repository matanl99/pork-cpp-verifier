"""Contract mutation reports distinguish a proof failure from a bad edit."""
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

root = Path(__file__).resolve().parents[1]
if not shutil.which("cbmc"):
    sys.exit(77)

with tempfile.TemporaryDirectory() as tmp:
    source = Path(tmp) / "bit.cpp"
    body = """#include <pork/annotations.hpp>
int bit(int x) {
  PORK_POST(int r, r == 0 || r == 1);
  return x & 1;
}
"""
    source.write_text(body)
    plan = Path(tmp) / "plan.json"
    edits = [[4, "& 1", "& 3"], [4, "& 1", "& 0"], [4, "& 1", "/ 0"], [4, "& 1", "invalid"]]
    plan.write_text(json.dumps([dict(source=str(source), function="bit", edits=edits)]))
    cmd = [sys.executable, "-I", root / "tools/contract_mutations.py", Path(sys.argv[1]).resolve(),
           plan, "--", "-std=c++23", "-I" + str(root / "include")]
    row = json.loads(subprocess.check_output(cmd, text=True))
    assert source.read_text() == body
    assert row["counts"] == {"postcondition": 1, "survived": 1, "other-error": 1, "run-failed": 1}, row
    assert row["post_fraction"] == 0.5
    assert row["mutations"][1]["edit"] == edits[1]
    plan.write_text(json.dumps([dict(source=str(source), function="bit", edits=[[3, "0", "1"]])]))
    bad = subprocess.run(cmd, capture_output=True, text=True)
    assert bad.returncode != 0 and "protected line" in bad.stderr, bad

    # A bad edit in the last case must stop even the first baseline.
    missing = cmd.copy()
    missing[3] = str(Path(tmp) / "no-such-pork")
    valid = dict(source=str(source), function="bit", edits=edits)
    for edit, message in [([99, "x", "y"], "outside 1.."),
                          ([4, "absent", "0"], "not found"),
                          ([4, " ", "_"], "occurs multiple times"),
                          ([3, "0", "1"], "protected line")]:
        plan.write_text(json.dumps([valid, dict(valid, edits=[edit])]))
        bad = subprocess.run(missing, capture_output=True, text=True)
        assert bad.returncode == 2 and message in bad.stderr and "Traceback" not in bad.stderr, bad
        if edit[0] == 4:
            assert "return x & 1;" in bad.stderr, bad

    source.write_text(body + "long bit(long x) { return x; }\n")
    plan.write_text(json.dumps([valid]))
    bad = subprocess.run(cmd, capture_output=True, text=True)
    assert bad.returncode == 2 and "2 matching report rows for bit" in bad.stderr, bad
    assert "Traceback" not in bad.stderr
