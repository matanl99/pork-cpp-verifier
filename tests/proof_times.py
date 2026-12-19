#!/usr/bin/env python3
"""Proof times of the Silver corpus, to find proofs near the time limit.

    tests/proof_times.py <pork> <corpus> [--silver-prover=esbmc] [--low=3] [--high=30] [--tsv=FILE] [CASE ...]

Runs every Silver case of the corpus as tests/check_corpus.py does (its
pork-args, trust files and the default level, --no-silver-cache), one at a
time, with PORK_PROOF_TIMES set: pork then logs each run of a prover (cbmc,
esbmc, frama-c) with the function it proves and its CPU seconds, the
prover's and those of the solvers it waited for. CPU time depends far less
on other load than the wall time does.

Prints the runs of cbmc or esbmc whose CPU time is between --low and --high
seconds (default 3 and 30: within a factor of three of the 10 s limit of the
default level), and those that hit the limit. A case whose verdict rests on
such a proof can change with the load or the machine: make it cheaper, or
plainly out of reach. --tsv writes every run (case, prover, label, wall,
CPU, peak MB, exit code). CASE names limit the run to those cases.
"""
import os
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import check_corpus as cc  # noqa: E402
import subprocess  # noqa: E402


def silver_cases(corpus, only):
    for case in sorted(corpus.iterdir()):
        files = cc.case_files(case)
        if not files or "--silver" not in cc.extra_args(files):
            continue
        if only and case.name not in only and case.stem not in only:
            continue
        yield case, files


def main():
    args = sys.argv[1:]
    opts = {a.split("=", 1)[0]: a.split("=", 1)[1] for a in args if a.startswith("--") and "=" in a}
    rest = [a for a in args if not a.startswith("--")]
    if len(rest) < 2:
        sys.exit(__doc__)
    pork, corpus, only = rest[0], Path(rest[1]), set(rest[2:])
    low, high = float(opts.get("--low", 3)), float(opts.get("--high", 30))
    prover_args = [f"--silver-prover={opts['--silver-prover']}"] if "--silver-prover" in opts else []
    rows = []
    with tempfile.TemporaryDirectory(prefix="pork-times-") as tmp:
        for n, (case, files) in enumerate(silver_cases(corpus, only)):
            log = Path(tmp) / f"{n}.tsv"
            extra = cc.extra_args(files) + ["--no-silver-cache", *prover_args]
            cmd = [*cc.memory_cap(), *cc.stone_command(pork, case, files, cc.with_silver_level(extra))]
            subprocess.run(cmd, capture_output=True, env={**os.environ, "PORK_PROOF_TIMES": str(log)})
            if log.exists():
                for line in log.read_text().splitlines():
                    p = line.split("\t")
                    if len(p) == 6:
                        rows.append((case.name, *p))
            print(f"{case.name}", file=sys.stderr, flush=True)
    if "--tsv" in opts:
        with open(opts["--tsv"], "w") as out:
            for r in rows:
                out.write("\t".join(r) + "\n")
    near = [r for r in rows if r[1] in ("cbmc", "esbmc") and (r[6] == "timeout" or low <= float(r[4]) <= high)]
    near.sort(key=lambda r: -float(r[4]))
    print(f"{len(near)} of {sum(r[1] in ('cbmc', 'esbmc') for r in rows)} prover runs at {low} to {high} s CPU or at the limit")
    for case, prover, label, wall, cpu, mb, rc in near:
        print(f"{float(cpu):7.2f} s cpu {float(wall):7.2f} s wall {int(mb):6d} MB  {prover:5s} {case}  {label}"
              f"{'  (timeout)' if rc == 'timeout' else ''}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
