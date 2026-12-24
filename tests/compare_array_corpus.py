"""Compare Stone output with an unmodified binary, including Silver fixtures."""
from concurrent.futures import ThreadPoolExecutor
import os
from pathlib import Path
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
import check_corpus as corpus


def compare(case):
    files = corpus.case_files(case)
    if not files:
        return None
    # Compare Stone for every fixture, without invoking the provers.
    args = corpus.stone_command(sys.argv[1], case, files, [])[1:]

    def run(binary, mode):
        return subprocess.run([binary, *args], text=True, capture_output=True, timeout=90,
                              env=dict(os.environ, PORK_TEST_ARRAY_FLOW=mode))

    base = run(sys.argv[1], '')
    trial = run(sys.argv[2], 'primary' if '--primary' in sys.argv[3:] else 'compare')
    if trial.returncode < 0 or (trial.returncode, trial.stdout) != (base.returncode, base.stdout):
        raise AssertionError(f'{case.name} changed or failed\n{trial.stderr}')
    rows = {line for line in trial.stderr.splitlines() if line.startswith('array-flow ')}
    for row in rows:
        if 'fixed=yes proof=no' in row:
            raise AssertionError(f'{case.name} lost an array proof: {row}')
    return rows


if __name__ == '__main__':
    root = Path(__file__).resolve().parents[1]
    with ThreadPoolExecutor(8) as pool:
        results = list(pool.map(compare, sorted((root / 'corpus').iterdir())))
    print(sum(rows is not None for rows in results), 'cases with identical Stone output')
    for rows in results:
        for line in sorted(rows or []):
            if 'proof=yes' in line:
                print(line)
