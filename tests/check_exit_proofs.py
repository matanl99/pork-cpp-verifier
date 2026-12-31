"""Check both outcomes of standalone exceptional exit proofs (SLV-244, SLV-245)."""
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

tool, source = sys.argv[1:]
repo = Path(__file__).resolve().parents[1]
if not shutil.which("cbmc"):
    sys.exit(77)
proofs = subprocess.run([tool, source, repo / "include"], text=True, stdout=subprocess.PIPE, check=True)
expected = {
    "count": None, "saved": None, "choice": None, "caught": None, "normal": None, "fail": None,
    "narrow": "outside PORK_THROWS_IF", "changed": "outside PORK_THROWS_IF",
    "derived": "throw std::range_error is reachable", "bad_post": "postcondition",
    "unsafe_guard": "division by zero", "before": "division by zero",
}
with tempfile.TemporaryDirectory() as folder:
    path = Path(folder) / "query.c"
    for line in proofs.stdout.splitlines():
        case = json.loads(line)
        name, program = case["name"], case["program"]
        failure = expected.pop(name)
        if name == "fail":
            assert "normal return from a noreturn function" in program
        path.write_text(program)
        result = subprocess.run(["cbmc", path, "-I", repo / "contracts", "--function", "pork_harness",
                                 "--div-by-zero-check", "--signed-overflow-check"],
                                text=True, capture_output=True, timeout=30)
        assert result.returncode == (10 if failure else 0), (name, result, program)
        if failure:
            assert any(failure in line and "FAILURE" in line for line in result.stdout.splitlines()), (name, result)
        print("PASS", name)
assert not expected, expected
