#!/usr/bin/env python3
"""Kortare domrader: sökvägen som den gavs.

1. En fil som gavs relativt skrivs som den gavs (`paths.cpp:3:5:`,
   `./paths.cpp:3:5:`), en header under arbetskatalogen relativt den
   (`sub/area.hpp:4:12:`).
2. En fil som gavs absolut skrivs absolut, också när arbetskatalogen är en
   annan.
Användning: check_short_output.py <pork> <katalog>
"""
import os
import subprocess
import sys
from pathlib import Path


def lines(pork, args, cwd):
    env = {k: v for k, v in os.environ.items() if k != "NO_COLOR"}
    r = subprocess.run([pork, "--summary=no", *args, "--", "-std=c++23"], capture_output=True, text=True,
                       cwd=cwd, env=env)
    return r.stdout.splitlines()


def main():
    pork, data = os.path.abspath(sys.argv[1]), Path(sys.argv[2]).resolve()
    errors = []

    def expect(got, want, what):
        if got != want:
            errors.append(f"{what}:\n  got  {got}\n  want {want}")

    expect(lines(pork, ["paths.cpp"], data),
           ["paths.cpp:3:5: twice: stone", "sub/area.hpp:4:12: area: stone"], "relative argument")
    expect(lines(pork, ["./paths.cpp"], data),
           ["./paths.cpp:3:5: twice: stone", "sub/area.hpp:4:12: area: stone"], "argument with ./")
    expect(lines(pork, [str(data / "paths.cpp")], data.parent),
           [f"{data}/paths.cpp:3:5: twice: stone", "short_output/sub/area.hpp:4:12: area: stone"],
           "absolute argument, header under the working directory")
    expect(lines(pork, [str(data / "paths.cpp")], "/"),
           [f"{data}/paths.cpp:3:5: twice: stone", f"{data}/sub/area.hpp:4:12: area: stone"],
           "absolute argument from /")

    for e in errors:
        print("FAIL", e)
    print("short_output: ok" if not errors else f"short_output: {len(errors)} failed")
    return 1 if errors else 0


if __name__ == "__main__":
    sys.exit(main())
