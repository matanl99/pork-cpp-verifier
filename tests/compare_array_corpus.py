"""Compare Stone output with an unmodified binary, including Silver fixtures."""
from concurrent.futures import ThreadPoolExecutor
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

    def run(binary):
        return subprocess.run([binary, *args], text=True, capture_output=True, timeout=90)

    base = run(sys.argv[1])
    trial = run(sys.argv[2])
    if trial.returncode < 0 or (trial.returncode, trial.stdout) != (base.returncode, base.stdout):
        raise AssertionError(f'{case.name} changed or failed\n{trial.stderr}')
    return case.name


if __name__ == '__main__':
    root = Path(__file__).resolve().parents[1]
    with ThreadPoolExecutor(8) as pool:
        results = list(pool.map(compare, sorted((root / 'corpus').iterdir())))
    print(sum(name is not None for name in results), 'cases with identical Stone output')
