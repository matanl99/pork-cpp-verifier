"""One unsupported allocation must not prevent independent Silver or Gold proofs."""
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

if not shutil.which("cbmc"):
    sys.exit(77)

root = Path(__file__).resolve().parents[1]
examples = root / "examples/ownership"
with tempfile.TemporaryDirectory() as work:
    caller = Path(work) / "caller.cpp"
    caller.write_text("int owned(int); int across(int x) { return owned(x); }\n")
    for mode in ("silver", "gold"):
        report = Path(work) / (mode + ".jsonl")
        run = subprocess.run(
            [sys.argv[1], "--" + mode, "--local-owners", "--color=never", "--verdict=word",
             "--trust", str(examples / "scalar.trust"), "--no-silver-cache", "--silver-eva=false",
             "--silver-jobs=1", "--verdicts-out=" + str(report), str(examples / "mixed.cpp"), str(caller),
             "--", "-std=c++23", "-I" + str(root / "include")],
            capture_output=True, text=True, timeout=60, check=True)
        rows = {r["name"]: r for r in map(json.loads, report.read_text().splitlines())}
        if rows["independent"]["level"] != mode:
            sys.exit(run.stdout)
        for name in ("owned", "direct", "indirect", "across", "indexed"):
            row = rows[name]
            if row["level"] != "stone" or "not silver (model limit)" not in row["verdict"]:
                sys.exit(run.stdout)
            if name not in ("owned", "indexed") and "'owned'" not in row["verdict"]:
                sys.exit(run.stdout)
