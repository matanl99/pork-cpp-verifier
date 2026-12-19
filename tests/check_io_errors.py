#!/usr/bin/env python3
"""Files pork cannot read, and a report it cannot write, stop the analysis.

    check_io_errors.py <pork>

  - a directory given as --trust or --summaries is an error (exit 2), as a
    missing file is, before any verdict,
  - a report that cannot be written to standard output (/dev/full, or a
    pipe whose reader has closed it) is an error (exit 2) with a message on
    standard error, also with --silver,
  - so is a --verdicts-out, --reasons-out or --receipt-out file that opens
    but cannot be written (/dev/full): the report on standard output is
    complete, the file is not.
"""
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

failures = []


def check(cond, what):
    if not cond:
        failures.append(what)


def main():
    pork = str(Path(sys.argv[1]).resolve())
    with tempfile.TemporaryDirectory() as tmp:
        d = Path(tmp)
        src = d / "a.cpp"
        src.write_text("int add(int a, int b) { return a < 100 && b < 100 ? a + b : 0; }\n")
        for flag, what in ((["--trust", str(d)], "cannot read trust file"),
                           ([f"--summaries={d}"], "cannot read summaries file"),
                           (["--trust", str(d / "missing")], "cannot read trust file")):
            p = subprocess.run([pork, "--color=never", *flag, str(src), "--", "-std=c++23"],
                               capture_output=True, text=True)
            check(p.returncode == 2 and what in p.stderr and "add:" not in p.stdout,
                  f"{flag}: exit {p.returncode}: {p.stderr.strip()} | {p.stdout.strip()}")
        silver = [[]] + ([["--silver"]] if shutil.which("cbmc") else [])
        if os.path.exists("/dev/full"):
            for extra in silver:
                with open("/dev/full", "w") as full:
                    p = subprocess.run([pork, "--color=never", *extra, str(src), "--", "-std=c++23"],
                                       stdout=full, stderr=subprocess.PIPE, text=True)
                check(p.returncode == 2 and "cannot write the report to standard output" in p.stderr,
                      f"/dev/full {extra}: exit {p.returncode}: {p.stderr.strip()}")
            for extra in silver:
                for opt in ("--verdicts-out", "--reasons-out"):
                    p = subprocess.run([pork, "--color=never", *extra, f"{opt}=/dev/full", str(src), "--", "-std=c++23"],
                                       capture_output=True, text=True)
                    check(p.returncode == 2 and f"{opt}=/dev/full" in p.stderr,
                          f"{opt}=/dev/full {extra}: exit {p.returncode}: {p.stderr.strip()}")
            cxx = shutil.which("clang++") or shutil.which("c++")
            if cxx and shutil.which("ar"):
                subprocess.run([cxx, "-std=c++23", "-c", str(src), "-o", str(d / "a.o")], check=True)
                subprocess.run(["ar", "rcs", str(d / "liba.a"), str(d / "a.o")], check=True)
                p = subprocess.run([pork, "--color=never", "--receipt-out=/dev/full", f"--receipt-library={d / 'liba.a'}",
                                    str(src), "--", "-std=c++23"], capture_output=True, text=True)
                check(p.returncode == 2 and "--receipt-out=/dev/full" in p.stderr,
                      f"--receipt-out=/dev/full: exit {p.returncode}: {p.stderr.strip()}")
        # A closed pipe (`pork ... | head -0`): a write error too, not SIGPIPE.
        for extra in silver:
            reader, writer = os.pipe()
            os.close(reader)
            with os.fdopen(writer, "wb") as out:
                p = subprocess.run([pork, "--color=never", *extra, str(src), "--", "-std=c++23"],
                                   stdout=out, stderr=subprocess.PIPE, text=True)
            check(p.returncode == 2 and "cannot write the report to standard output" in p.stderr,
                  f"closed pipe {extra}: exit {p.returncode}: {p.stderr.strip()}")
    for f in failures:
        print("FAIL " + f)
    print("io_errors: " + ("FAIL" if failures else "PASS"))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
