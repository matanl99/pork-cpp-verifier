"""The showcase files in examples/showcase give the verdicts their comments
describe, with the command each file names in its header. --prover runs
the files whose command needs a prover (Silver, Gold, Diamond); without it the
others. Exit 77 when a prover is needed and cbmc is not found."""
import re
import shlex
import shutil
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from pork_cache import proves  # noqa: E402

root = Path(__file__).resolve().parents[1] / "examples/showcase"

# file -> {function: start of its verdict}
EXPECTED = {
    "stone.cpp": {"add_reading": "not-stone: loans: changes 'readings'",
                  "add_reading_fixed": "stone"},
    "bronze.cpp": {"check_login": "stone: not bronze: delay_ms depends on guess_hash",
                   "check_login_fixed": "bronze"},
    "silver.cpp": {"average": "stone: not silver (error): precondition of 'std::array::operator[]'",
                   "average_fixed": "silver", "too_many": "stone: not silver (error): precondition of 'average_fixed'",
                   "unchecked": "stone: not silver (error): precondition of 'average_fixed'",
                   "checked": "silver"},
    "gold.cpp": {"percent": "silver: not gold: POST excludes no output in the model",
                 "percent_fixed": "gold"},
    "diamond.cpp": {"clamp_byte": "silver",
                    "clamp_byte_mask": "stone: not silver (error): PORK_EQUIVALENT: different observable results",
                    "clamp_byte_fast": "diamond"},
}


def command(source):
    """The `pork ...` line in the file's header comment."""
    for line in source.read_text().splitlines():
        m = re.match(r"//\s+pork (.*)$", line)
        if m:
            return shlex.split(m.group(1))
    sys.exit(f"{source.name}: no pork command in the header")


def main():
    pork, prover = str(Path(sys.argv[1]).resolve()), "--prover" in sys.argv[2:]
    if prover and shutil.which("cbmc") is None:
        print("showcase: cbmc not found, not checked")
        return 77
    errors = []
    for name, want in EXPECTED.items():
        args = command(root / name)
        if proves(args) != prover:
            continue
        p = subprocess.run([pork, "--color=never", "--hints=no", "--silver-jobs=1", *args], cwd=root,
                           text=True, capture_output=True, timeout=600)
        got = dict(re.findall(r"^[^:\n]+:\d+:\d+: (\w+): (.*)$", p.stdout, re.M))
        for function, start in want.items():
            if not got.get(function, "").startswith(start):
                errors.append(f"{name}: {function}: expected '{start}', got '{got.get(function)}'")
    for e in errors:
        print("FAIL " + e)
    print("showcase: " + ("FAIL" if errors else "PASS"))
    return 1 if errors else 0


if __name__ == "__main__":
    sys.exit(main())
