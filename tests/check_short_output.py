#!/usr/bin/env python3
"""Kortare domrader: sökvägen som den gavs.

1. En fil som gavs relativt skrivs som den gavs (`paths.cpp:3:5:`,
   `./paths.cpp:3:5:`), en header under arbetskatalogen relativt den
   (`sub/area.hpp:4:12:`).
2. En fil som gavs absolut skrivs absolut, också när arbetskatalogen är en
   annan;
3. antagandena i kort form (standard) på riktiga std-typer: en klass med
   flera metoder blir en post, std::basic_string<char> blir std::string och
   <wchar_t> std::wstring (båda i samma funktion ger båda),
   std::allocator/std::char_traits försvinner med en ägande typ, och andra
   sorters antaganden (output) står kvar först;
4. --assumptions=full ger namnen som i trust-filerna.
Användning: check_short_output.py <pork> <katalog>
"""
import os
import subprocess
import sys
from pathlib import Path


def lines(pork, args, cwd, extra=()):
    env = {k: v for k, v in os.environ.items() if k != "NO_COLOR"}
    r = subprocess.run([pork, "--summary=no", *extra, *args, "--", "-std=c++23"], capture_output=True, text=True,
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

    expect(lines(pork, ["groups.cpp"], data), [
        "groups.cpp:8:13: both: stone: assuming std::string, std::wstring",
        "groups.cpp:11:5: last: stone: assuming std::vector",
        "groups.cpp:14:13: view_size: stone: assuming std::string_view",
        "groups.cpp:17:6: greet: stone: assuming output std::cout, std::operator+, std::string",
        "groups.cpp:20:5: first: stone: assuming std::array",
    ], "short assumptions")
    full = lines(pork, ["groups.cpp"], data, ["--assumptions=full"])
    want = {
        "both": ["std::basic_string::size", "type std::allocator", "type std::basic_string", "type std::char_traits"],
        "last": ["std::vector::back", "std::vector::empty", "type std::allocator", "type std::vector"],
    }
    for line in full:
        name = line.split(": ")[1]
        if name in want and not all(w in line for w in want[name]):
            errors.append(f"--assumptions=full lacks a trust name: {line}")
    bad = subprocess.run([pork, "--assumptions=x", str(data / "groups.cpp"), "--"], capture_output=True, text=True)
    if bad.returncode != 2:
        errors.append("--assumptions=x does not end with 2")

    for e in errors:
        print("FAIL", e)
    print("short_output: ok" if not errors else f"short_output: {len(errors)} failed")
    return 1 if errors else 0


if __name__ == "__main__":
    sys.exit(main())
