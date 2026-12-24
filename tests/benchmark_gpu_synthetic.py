"""Measure fresh Pork processes using only the bundled synthetic cases."""
from pathlib import Path
import argparse
import statistics
import subprocess
import tempfile
import time

root = Path(__file__).resolve().parent
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("pork", type=Path)
parser.add_argument("--rounds", default=3, type=int, choices=range(1, 21))
args = parser.parse_args()
pork = args.pork.resolve()
times = {"off": [], "hunt": []}
with tempfile.TemporaryDirectory() as work:
    for i in range(args.rounds):
        for mode in (("off", "hunt") if i % 2 == 0 else ("hunt", "off")):
            cmd = [str(pork), "--silver", "--silver-eva=false", "--silver-jobs=1",
                   "--silver-prover=cbmc", "--silver-timeout=5", "--no-silver-cache",
                   "--silver-cache=" + work, "--silver-gpu=" + mode, "--color=never",
                   str(root / "data/gpu/structured.cpp"), "--", "-std=c++23"]
            start = time.monotonic()
            run = subprocess.run(cmd, check=True, capture_output=True, text=True, timeout=60)
            elapsed = time.monotonic() - start
            times[mode].append(elapsed)
            report = run.stdout + run.stderr
            for name in ("branch", "loops", "Counters::read", "string_index", "view_index"):
                if name + ": stone: not silver (error)" not in report:
                    raise RuntimeError(report)
            if "bounded: silver" not in report:
                raise RuntimeError(report)
            if mode == "hunt" and "5 confirmed by CBMC, 5 candidates, 1 misses, 0 unsupported, 0 unavailable" not in report:
                raise RuntimeError(report)
            print(i + 1, mode, round(elapsed, 3), flush=True)
for mode, samples in times.items():
    print(mode, "median", round(statistics.median(samples), 3), "s")
