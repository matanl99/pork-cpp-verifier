"""Check the expectations themselves, without Pork and without a prover.

Each case file is compiled with clang and the undefined behaviour sanitizer.
A call given for a case has to stop with a run-time error. A safe function
with `int` parameters has to survive every combination of boundary values.
This is no proof of safety (the comment at each case argues that), but it
catches a wrong expectation.

Usage: check_oracle.py [clang++]      exit 77 when clang++ is missing
"""
import itertools
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parent))
import suite  # noqa: E402

BOUNDARY = ["INT_MIN", "INT_MIN + 1", "-65536", "-46341", "-8", "-7", "-2", "-1", "0", "1", "2", "7",
            "8", "46341", "65536", "1073741824", "INT_MAX - 1", "INT_MAX"]
FEW = ["INT_MIN", "-1", "0", "1", "INT_MAX"]
SANITIZE = "-fsanitize=undefined,float-cast-overflow"


def harness(cf):
    text = [f'#include "{cf.path}"', "#include <climits>", "#include <cstdlib>",
            "static const int boundary[] = {" + ", ".join(BOUNDARY) + "};",
            "static const int few[] = {" + ", ".join(FEW) + "};",
            "int main(int, char** argv) {", "  volatile long sink = 0;", "  switch (std::atoi(argv[1])) {"]
    runs = []
    for n, case in enumerate(cf.cases):
        if case.call and case.checked:
            text.append(f"  case {n}: sink = sink + (long)({case.call}); break;")
            runs.append((n, case, "fails"))
        elif not case.call and case.checked and case.int_params:
            k = case.int_params
            values = "boundary" if k <= 2 else "few"
            loops = "".join(f"for (int v{i} : {values}) " for i in range(k))
            args = ", ".join(f"v{i}" for i in range(k))
            qualified = case.name
            text.append(f"  case {n}: {loops}sink = sink + {qualified}({args}); break;")
            runs.append((n, case, "survives"))
    text += ["  default: return 3;", "  }", "  return 0;", "}"]
    return "\n".join(text) + "\n", runs


def main():
    clang = sys.argv[1] if len(sys.argv) > 1 else "clang++"
    if not shutil.which(clang):
        print(f"{clang} not found")
        return suite.SKIP
    failures, checked = [], 0
    with tempfile.TemporaryDirectory() as tmp:
        for cf in suite.load():
            if cf.compile_only:
                p = subprocess.run([clang, "-fsyntax-only", "-w", *cf.compiler_args, str(cf.path)],
                                   text=True, capture_output=True)
                if p.returncode:
                    failures.append(f"{cf.path.name}: does not compile\n{p.stderr}")
                continue
            code, runs = harness(cf)
            src = Path(tmp) / (cf.path.stem + "_oracle.cpp")
            exe = Path(tmp) / (cf.path.stem + "_oracle")
            src.write_text(code)
            p = subprocess.run([clang, "-O0", "-w", SANITIZE, "-fno-sanitize-recover=all",
                                *cf.compiler_args, str(src), "-o", str(exe)], text=True, capture_output=True)
            if p.returncode:
                failures.append(f"{cf.path.name}: the oracle does not compile\n{p.stderr}")
                continue
            for n, case, kind in runs:
                r = subprocess.run([str(exe), str(n)], text=True, capture_output=True, timeout=120)
                trapped = "runtime error:" in r.stderr
                checked += 1
                where = f"{cf.path.name}:{case.line}: {case.name}"
                if kind == "fails" and not (trapped and r.returncode):
                    failures.append(f"{where}: expected undefined behaviour for {case.call}, the run was clean "
                                    f"(exit {r.returncode})")
                elif kind == "survives" and (trapped or r.returncode):
                    failures.append(f"{where}: expected safe, but a boundary value fails: "
                                    f"{r.stderr.strip().splitlines()[:1]} (exit {r.returncode})")
    for f in failures:
        print("WRONG EXPECTATION", f)
    print(f"oracle: {checked} cases run, {len(failures)} wrong")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
