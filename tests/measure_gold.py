#!/usr/bin/env python3
"""Measure the Gold query in all corpus cases that mention PORK_POST."""
import argparse
import csv
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
import json
import os
from pathlib import Path
import re
from statistics import median
import subprocess
import sys
import time

sys.path.insert(0, str(Path(__file__).resolve().parent))
import check_corpus as corpus

ROOT = Path(__file__).resolve().parents[1]


def cases():
    for case in sorted((ROOT / "corpus").iterdir()):
        files = corpus.case_files(case)
        if files and any(re.search(r"\bPORK_POST\s*\(", f.read_text()) for f in files + corpus.header_files(case)):
            yield case, files


def write_table(posts, path):
    with path.open("w", newline="") as out:
        table = csv.writer(out, delimiter="\t", lineterminator="\n")
        table.writerow(["location", "function", "level", "gold", "size_bound"])
        for row in posts:
            location = row["loc"].removeprefix(str(ROOT) + "/")
            table.writerow([location, row["name"], row["level"], row["gold"], row["size_bound"]])


def compare(first, second, base):
    code, cold = first
    hot_code, warm = second
    base_code, silver = base

    def comparable(rows):
        return [(r["loc"], r["name"], "silver" if r["level"] == "gold" else r["level"],
                 r["size_bound"], r["assuming"], r["derived"], r["no_answer"]) for r in rows]

    # On a cached timeout Pork appends "(cached)" to the explanation.
    # Compare structured verdicts, including the Gold outcome and no_answer.
    differences = []
    if (code, comparable(cold), [r["gold"] for r in cold]) != (
            hot_code, comparable(warm), [r["gold"] for r in warm]):
        differences.append("warm")
    if (code, comparable(cold)) != (base_code, comparable(silver)):
        differences.append("silver")
    return differences


def measure(pair, args):
    case, files = pair
    folder = args.output / case.name
    folder.mkdir()
    flags = [x for x in corpus.extra_args(files) if x not in ("--silver", "--silver-jobs=1")]
    flags += ["--silver-eva=false", "--silver-hunt=0", "--silver-fuzz-reach=false",
              "--silver-jobs=1", "--silver-timeout=5", "--color=never", "--verdict=word",
              f"--silver-cache={folder / 'cache'}"]
    elapsed = {}

    def run(mode, phase):
        report = folder / (phase + ".jsonl")
        times = folder / (phase + ".times")
        cmd = corpus.stone_command(args.pork, case, files, [mode, *flags, f"--verdicts-out={report}"])
        start = time.monotonic()
        result = subprocess.run(cmd, capture_output=True, text=True, timeout=600,
                                env={**os.environ, "PORK_PROOF_TIMES": str(times)})
        elapsed[phase] = round(time.monotonic() - start, 3)
        (folder / (phase + ".log")).write_text(result.stderr)
        if result.returncode not in (0, 1):
            raise RuntimeError(f"{case.name} exited {result.returncode}\n{result.stderr[-800:]}")
        rows = [r for r in map(json.loads, report.read_text().splitlines()) if "event" not in r]
        return result.returncode, rows

    code, cold = run("--gold", "cold")
    hot_code, warm = run("--gold", "warm")
    base_code, silver = run("--silver", "silver")

    differences = compare((code, cold), (hot_code, warm), (base_code, silver))
    posts = [dict(case=case.name, **r) for r in cold if r["gold"] != "no-post"]
    print(f"{case.name}  {len(posts)} POST  {elapsed}  {differences}", flush=True)
    return dict(case=case.name, functions=len(cold), posts=posts, elapsed=elapsed, differences=differences)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("pork", type=Path)
    parser.add_argument("output", type=Path, help="new directory for logs and per-case cold caches")
    parser.add_argument("--workers", type=int, default=2)
    args = parser.parse_args()
    args.pork = args.pork.resolve()
    args.output = args.output.resolve()
    args.output.mkdir(parents=True)
    start = time.monotonic()
    with ThreadPoolExecutor(args.workers) as pool:
        results = list(pool.map(lambda p: measure(p, args), cases()))
    posts = [r for result in results for r in result["posts"]]
    (args.output / "posts.jsonl").write_text("".join(json.dumps(r) + "\n" for r in posts))
    write_table(posts, args.output / "posts.tsv")
    counts = Counter(r["gold"] for r in posts)
    summary = dict(cases=len(results), functions=sum(r["functions"] for r in results), posts=len(posts),
                   status=counts, bounded=Counter(r["gold"] for r in posts if r["size_bound"] > 0),
                   workers=args.workers, elapsed=round(time.monotonic() - start, 3),
                   differences={r["case"]: r["differences"] for r in results if r["differences"]})
    for phase in ("cold", "warm", "silver"):
        rows = [line.split("\t") for log in args.output.glob("*/" + phase + ".times")
                for line in log.read_text().splitlines()]
        runs = [r for r in rows if r[0] == "cbmc"]
        queries = [float(r[2]) for r in runs if r[1].startswith("gold ")]
        summary[phase] = dict(case_seconds=round(sum(r["elapsed"][phase] for r in results), 3),
                              cbmc_runs=len(runs), cbmc_seconds=round(sum(float(r[2]) for r in runs), 3),
                              gold_runs=len(queries), gold_seconds=round(sum(queries), 3),
                              gold_median=median(queries) if queries else None)
    text = json.dumps(summary, indent=2)
    (args.output / "summary.json").write_text(text + "\n")
    print(text)
    return int(bool(summary["differences"]))


if __name__ == "__main__":
    sys.exit(main())
