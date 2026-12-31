"""Silver proves local owners (SLV-242) and the proofs that need them; a form
outside the model (an array of objects) is a model limit for its function and
its callers, and must not prevent independent Silver or Gold proofs. A local
array of arithmetic elements is bounded storage with checked lengths and
indices, with each prover."""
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
        rows = {r["name"]: r for r in map(json.loads, report.read_text().splitlines()) if "event" not in r}
        if rows["independent"]["level"] != mode:
            sys.exit(run.stdout)
        for name in ("owned", "direct", "indirect", "across"):
            if rows[name]["level"] != "silver":
                sys.exit(run.stdout)
        for name in ("indexed", "via_indexed"):
            row = rows[name]
            if row["level"] != "stone" or "not silver (model limit)" not in row["verdict"]:
                sys.exit(run.stdout)
        if "'indexed'" not in rows["via_indexed"]["verdict"]:
            sys.exit(run.stdout)
    expected = {"fill": "silver", "sum": "silver (up to 16 elements)", "count_up": "silver (up to 16 elements)",
                "dead_loan": "silver", "count_down": "not silver (error): array index out of bounds",
                "unchecked": "not silver (error): array index out of bounds",
                "negative": "not silver (error): array new length out of range",
                "too_long": "not silver (error): array new length out of range"}
    for prover in ("cbmc", "esbmc"):
        if not shutil.which(prover):
            continue
        report = Path(work) / (prover + ".jsonl")
        run = subprocess.run(
            [sys.argv[1], "--silver", "--silver-prover=" + prover, "--local-owners", "--color=never",
             "--verdict=word", "--trust", str(examples / "scalar.trust"), "--no-silver-cache",
             "--silver-jobs=1", "--verdicts-out=" + str(report), str(examples / "counted.cpp"),
             *("--silver-function=" + name for name in expected), "--", "-std=c++23"],
            capture_output=True, text=True, timeout=300, check=True)
        rows = {r["name"]: r for r in map(json.loads, report.read_text().splitlines()) if "event" not in r}
        for name, verdict in expected.items():
            if verdict not in rows[name]["verdict"]:
                sys.exit(f"{prover} {name}: expected {verdict}\n{run.stdout}")
