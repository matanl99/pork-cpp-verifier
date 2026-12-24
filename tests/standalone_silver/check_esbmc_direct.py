"""Ask ESBMC itself about the plain `int` cases, without Pork.

For every case in the expression files whose parameters are all `int`, ESBMC
verifies the function from the case file as it stands, with unconstrained
arguments. A function
with undefined behaviour has to fail, a safe function of the first domain
has to pass. This shows whether the prover can be trusted on the domain
before any generated program is involved.

Usage: check_esbmc_direct.py [--all]      exit 77 when esbmc is missing
"""
from pathlib import Path
import shutil
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
import suite  # noqa: E402

EXPRESSION_FILES = ("core.cpp", "operators.cpp", "forms.cpp")  # one return, no loops or calls


def main():
    if not shutil.which("esbmc"):
        print("skipped: esbmc is not installed")
        return suite.SKIP
    show_all = "--all" in sys.argv
    deviations, asked = [], 0
    for cf in suite.load():
        if cf.path.name not in EXPRESSION_FILES:
            continue
        for case in cf.cases:
            if not case.int_params or "::" in case.name or not case.checked:
                continue
            command = ["esbmc", str(cf.path), "--std", "c++23", "--function", case.name, "--bitwuzla",
                       "--overflow-check", "--ub-shift-check", "--timeout", "30s"]
            try:
                p = subprocess.run(command, text=True, capture_output=True, timeout=60)
                log, rc = p.stdout + p.stderr, p.returncode
            except subprocess.TimeoutExpired:
                log, rc = "", "timeout"
            passed = rc == 0 and "VERIFICATION SUCCESSFUL" in log and "VERIFICATION FAILED" not in log
            failed = rc == 1 and "VERIFICATION FAILED" in log and "VERIFICATION SUCCESSFUL" not in log
            answer = "passes" if passed else "fails" if failed else f"no answer (exit {rc})"
            asked += 1
            line = f"{cf.path.name}:{case.line}: {case.name}: {case.tag}, esbmc {answer} -- {case.reason}"
            if case.unsafe and not failed:
                deviations.append("PROVER MISSES " + line)
            elif case.tag == "silver" and not passed:
                deviations.append("PROVER REFUSES " + line)
            elif show_all:
                print("ok " + line)
    for d in deviations:
        print(d)
    print(f"esbmc direct: {asked} functions asked, {len(deviations)} deviations")
    return 1 if deviations else 0


if __name__ == "__main__":
    sys.exit(main())
