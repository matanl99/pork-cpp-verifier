"""Compare default and primary owner analysis on the Stone pass of every corpus case.

Run with python3 -I tests/compare_owner_corpus.py build/release/pork [jobs].
This comparison is independent of the normal acceptance tests and Silver runs.
"""
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
import os
from pathlib import Path
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
import check_corpus as corpus


def run(cmd, mode):
    env = dict(os.environ, PORK_TEST_OWNER_FLOW=mode, PORK_COMPARE_OWNERS="0")
    result = subprocess.run(cmd, env=env, text=True, capture_output=True, timeout=90)
    if result.returncode not in (0, 1, 2):
        raise RuntimeError(f"{cmd} exited with {result.returncode}: {result.stderr}")
    rows = Counter()
    for line in result.stdout.splitlines():
        if match := corpus.OUTPUT.match(line):
            rows[match.groups()[:5]] += 1
        elif not corpus.SUMMARY.match(line):
            raise ValueError(f"unrecognized output: {line}")
    return result, rows


def compare(pair):
    case, files = pair
    flags = [f for f in corpus.extra_args(files) if f.startswith("--extra-arg=") or f == "--no-warnings"]
    cmd = corpus.stone_command(binary, case, files, ["--jobs=1", "--color=never", *flags])
    old, before = run(cmd, "0")
    new, after = run(cmd, "primary")
    errors = []
    if old.returncode != new.returncode or (old.returncode == 2 and old.stderr != new.stderr):
        errors.append(f"{case.name}: exit {old.returncode} -> {new.returncode} or changed input error")
    for sign, delta in [("-", before - after), ("+", after - before)]:
        for path, line, column, name, verdict in delta.elements():
            errors.append(f"{sign} {path}:{line}:{column}: {name}: {verdict}")
    if not errors and (old.stdout, old.stderr) != (new.stdout, new.stderr):
        print(f"{case.name}: diagnostic differences")
    return sum(before.values()), errors


if __name__ == "__main__":
    binary = Path(sys.argv[1]).resolve()
    root = Path(__file__).resolve().parents[1] / "corpus"
    cases = [(p, files) for p in sorted(root.iterdir()) if (files := corpus.case_files(p))]
    count = changed = 0
    with ThreadPoolExecutor(int(sys.argv[2]) if len(sys.argv) > 2 else 4) as pool:
        for size, differences in pool.map(compare, cases):
            count += size
            if differences:
                changed += 1
                print(*differences, sep="\n")
    print(f"{len(cases)} cases, {count} verdicts, {changed} cases with changed verdicts or errors")
    sys.exit(int(changed != 0))
