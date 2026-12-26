#!/usr/bin/env python3
"""SLV-21: a function has one contract.

    check_contract_twice.py <pork>

  - a --contracts file that defines a function of contracts/std.c stops
    --silver with one error that names the function and both files, and no
    verdict,
  - so do two --contracts files that define the same function,
  - and so does a definition that only the prover's reading of the file
    has, or that it knows under another name: an inline one, one inside
    #ifdef __CPROVER__ or #ifndef __clang__, one named by an asm label,
  - and so does a --contracts file that defines a function whose contract
    a receipt carries,
  - and so does a receipt alone whose contract has the name of a function
    of contracts/std.c (a library function `std__abs(int)` is
    std__abs__int, as std::abs(int) is), with --receipt in the message,
  - two receipts stop --silver when one function has different contracts
    in them (two versions of a library), or when the contracts of two
    functions have one C name (`a::b__c(int)` and `a__b::c(int)` are both
    a__b__c__int); the same receipt twice does not, nor the receipts of one
    library analysed in two directories (#line paths differ),
  - a saved reading is not used once a header only cbmc or Frama-C
    includes (#if __STDC_VERSION__, #ifdef __FRAMAC__) changes,
  - a library run whose receipt would carry a contract under a name
    std.c defines stops before it writes the receipt,
  - with Eva, a definition that only Frama-C's reading has (#ifdef
    __FRAMAC__) stops --silver too (Frama-C takes the first of two
    definitions); without Eva it changes nothing,
  - a contract file that cbmc does not read stops --silver when cbmc
    proves, and is named in a warning when another prover does,
  - a static helper of the same name in two files is no clash, and neither
    is a contract for a function that no other file defines.
"""
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

failures = []


def check(cond, what):
    if not cond:
        failures.append(what)


SOURCE = """#include <cmath>
double external(double x);
double half(double x) { return external(x) / 2.0; }
double rounded(double x) { return std::round(x); }
"""
TRUST = "external\nstd::round\n"
OWN = """#include "pork_contracts.h"
static double helper(double x) { return x; }
double external__double(double x) {
  double r = nondet_double();
  __CPROVER_assume(PORK_FINITE_D(r) && r == helper(r));
  return r;
}
"""
ROUND = """#include "pork_contracts.h"
static double helper(double x) { return x; }
double std__round__double(double x) {
  double r = nondet_double();
  __CPROVER_assume(PORK_FINITE_D(r) && r == helper(r));
  return r;
}
"""
# Spellings of a second definition of std__round__double.
SPELLINGS = {
    "inline": "inline double std__round__double(double x) { return 5.0; }\n",
    "gnu_inline": "__attribute__((gnu_inline)) inline double std__round__double(double x) { return 5.0; }\n",
    "ifdef __CPROVER__": "#ifdef __CPROVER__\ndouble std__round__double(double x) { return 5.0; }\n#endif\n",
    "ifndef __clang__": "#ifndef __clang__\ndouble std__round__double(double x) { return 5.0; }\n#endif\n",
    # A proof of a unit with plain char unsigned reads it so (SLV-2).
    "ifdef __CHAR_UNSIGNED__": "#ifdef __CHAR_UNSIGNED__\ndouble std__round__double(double x) { return 5.0; }\n#endif\n",
    "CHAR_MIN == 0": "#include <limits.h>\n#if CHAR_MIN == 0\ndouble std__round__double(double x) { return 5.0; }\n#endif\n",
    "asm label": 'double mine(double) __asm__("std__round__double");\ndouble mine(double x) { return 5.0; }\n',
}


def run(pork, work, *contracts):
    cmd = [pork, "--silver", "--no-silver-cache", "--silver-eva=false", "--color=never", "--no-std-trust",
           "--trust", str(work / "t.trust")]
    for c in contracts:
        cmd += ["--contracts", str(work / c)]
    cmd += [str(work / "a.cpp"), "--", "-std=c++23"]
    return subprocess.run(cmd, capture_output=True, text=True, timeout=300)


def main():
    pork = str(Path(sys.argv[1]).resolve())
    with tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp)
        (work / "a.cpp").write_text(SOURCE)
        (work / "t.trust").write_text(TRUST)
        (work / "own.c").write_text(OWN)
        (work / "round.c").write_text(ROUND)
        (work / "again.c").write_text(OWN)

        ok = run(pork, work, "own.c")
        check(ok.returncode == 0 and "half: silver" in ok.stdout and "has a contract in both" not in ok.stderr,
              f"a contract of its own, with a static helper as in std.c: {ok.stdout}{ok.stderr}")

        std = run(pork, work, "own.c", "round.c")
        check(std.returncode != 0 and "--contracts: 'std__round__double' has a contract in both " in std.stderr and
              "std.c and " in std.stderr and "round.c" in std.stderr,
              f"a contract that std.c also has: {std.stdout}{std.stderr}")
        check("half:" not in std.stdout and "rounded:" not in std.stdout, f"no verdict after the error: {std.stdout}")

        two = run(pork, work, "own.c", "again.c")
        check(two.returncode != 0 and "--contracts: 'external__double' has a contract in both " in two.stderr and
              "own.c and " in two.stderr and "again.c" in two.stderr,
              f"the same contract in two files: {two.stdout}{two.stderr}")

        (work / "inline.c").write_text(OWN.replace("double external__double", "inline double external__double"))
        for order in (("own.c", "inline.c"), ("inline.c", "own.c")):
            mixed = run(pork, work, *order)
            check(mixed.returncode != 0 and "'external__double' has a contract in both " in mixed.stderr,
                  f"an inline definition beside a plain one, {order}: {mixed.stdout}{mixed.stderr}")

        spellings = dict(SPELLINGS)
        if shutil.which("cbmc"):
            # Only CBMC's own reading of the file has this one.
            spellings["ifndef __llvm__"] = ("#ifndef __llvm__\ndouble std__round__double(double x) "
                                            "{ return 5.0; }\n#endif\n")
        for what, text in spellings.items():
            (work / "spelled.c").write_text(text)
            out = run(pork, work, "own.c", "spelled.c")
            check(out.returncode != 0 and "'std__round__double' has a contract in both " in out.stderr and
                  "rounded:" not in out.stdout, f"{what}: {out.stdout}{out.stderr}")

        if shutil.which("frama-c"):
            (work / "framac.c").write_text("#ifdef __FRAMAC__\ndouble std__round__double(double x) "
                                           "{ return 5.0; }\n#endif\n")
            eva = subprocess.run([pork, "--silver", "--no-silver-cache", "--silver-eva=true", "--color=never",
                                  "--no-std-trust", "--trust", str(work / "t.trust"), "--contracts",
                                  str(work / "framac.c"), str(work / "a.cpp"), "--", "-std=c++23"],
                                 capture_output=True, text=True, timeout=300)
            check(eva.returncode != 0 and "'std__round__double' has a contract in both " in eva.stderr and
                  "rounded:" not in eva.stdout, f"ifdef __FRAMAC__ with Eva: {eva.stdout}{eva.stderr}")
            off = run(pork, work, "framac.c")
            check(off.returncode == 0 and "has a contract in both" not in off.stderr,
                  f"ifdef __FRAMAC__ without Eva: {off.stdout}{off.stderr}")

        if shutil.which("cbmc"):
            (work / "unread.c").write_text("#ifdef __CPROVER__\n#error not for cbmc\n#endif\n" + OWN)
            unread = run(pork, work, "unread.c")
            check(unread.returncode != 0 and "--contracts: cbmc cannot read " in unread.stderr and
                  "half:" not in unread.stdout, f"a file cbmc does not read: {unread.stdout}{unread.stderr}")
            if shutil.which("esbmc"):
                other = subprocess.run([pork, "--silver", "--no-silver-cache", "--silver-eva=false",
                                        "--silver-prover=esbmc", "--color=never", "--no-std-trust", "--trust",
                                        str(work / "t.trust"), "--contracts", str(work / "unread.c"),
                                        str(work / "a.cpp"), "--", "-std=c++23"],
                                       capture_output=True, text=True, timeout=300)
                check("pork: silver: cbmc cannot read " in other.stderr and "half:" in other.stdout,
                      f"a file cbmc does not read, with esbmc: {other.stdout}{other.stderr}")

        # A receipt's contract for lib::half, and a file that defines it too.
        (work / "lib.hpp").write_text("namespace lib { int half(int x); }\n")
        (work / "lib.cpp").write_text('#include "lib.hpp"\nint lib::half(int x) { return x / 2; }\n')
        (work / "app.cpp").write_text('#include "lib.hpp"\nint quarter(int x) { return lib::half(lib::half(x)); }\n')
        subprocess.run([shutil.which("clang++") or "c++", "-std=c++23", "-I", str(work), "-c", "lib.cpp", "-o", "lib.o"],
                       cwd=work, check=True, timeout=60)
        subprocess.run([shutil.which("llvm-ar") or "ar", "rcs", "liblib.a", "lib.o"], cwd=work, check=True, timeout=60)
        base = [pork, "--silver", "--no-silver-cache", "--silver-eva=false", "--color=never"]
        tail = ["--", "-std=c++23", "-I", str(work)]
        made = subprocess.run([*base, f"--receipt-out={work / 'lib.receipt'}", f"--receipt-library={work / 'liblib.a'}",
                               str(work / "lib.cpp"), *tail], capture_output=True, text=True, timeout=300)
        name = re.search(r"^  c #define f_\S+ (\S+)$", (work / "lib.receipt").read_text(), re.M) \
            if (work / "lib.receipt").exists() else None
        check(name is not None, f"a receipt with a contract: {made.stdout}{made.stderr}")
        if name:
            (work / "half.c").write_text(f"int {name.group(1)}(int x) {{ return 7; }}\n")
            plain = subprocess.run([*base, f"--receipt={work / 'lib.receipt'}", str(work / "app.cpp"), *tail],
                                   capture_output=True, text=True, timeout=300)
            check(plain.returncode == 0 and "quarter: silver" in plain.stdout,
                  f"the receipt alone: {plain.stdout}{plain.stderr}")
            both = subprocess.run([*base, f"--receipt={work / 'lib.receipt'}", f"--contracts={work / 'half.c'}",
                                   str(work / "app.cpp"), *tail], capture_output=True, text=True, timeout=300)
            check(both.returncode != 0 and f"'{name.group(1)}' has a contract in both " in both.stderr and
                  "the contracts of a receipt" in both.stderr and "quarter:" not in both.stdout,
                  f"a contract file against a receipt: {both.stdout}{both.stderr}")

        # Saved readings: a header only the provers include changes between
        # two runs with one cache.
        probe = work / "probe"
        probe.mkdir()
        (probe / "c.c").write_text('#ifdef __FRAMAC__\n#include "fx.h"\n#endif\n#if __STDC_VERSION__ < 201710L\n'
                                   '#include "sx.h"\n#endif\nint other_fn__int(int x) { return x; }\n')
        (probe / "g.cpp").write_text("#include <cstdlib>\n"
                                     "int g(int x) { return x < -9 || x > 9 ? 0 : 100 / (std::abs(x) - 6); }\n")
        clash = "int std__abs__int(int a) { (void)a; return 7; }\n"
        tools = [("sx.h", "false")] + ([("fx.h", "true")] if shutil.which("frama-c") else [])
        for header, eva in tools:
            (probe / "fx.h").write_text("")
            (probe / "sx.h").write_text("")

            def probe_run():
                return subprocess.run([pork, "--silver", f"--silver-cache={probe / 'cache'}", f"--silver-eva={eva}",
                                       "--color=never", "--contracts", str(probe / "c.c"), str(probe / "g.cpp"), "--",
                                       "-std=c++23"], capture_output=True, text=True, timeout=300)
            warm = probe_run()
            check("g: stone: not silver (error)" in warm.stdout, f"{header} before: {warm.stdout}{warm.stderr}")
            (probe / header).write_text(clash)
            after = probe_run()
            check(after.returncode != 0 and "'std__abs__int' has a contract in both " in after.stderr,
                  f"{header} changed, one cache: {after.stdout}{after.stderr}")

        # A library whose contract takes the name of std::abs(int): its own
        # run stops before it writes the receipt.
        (work / "abs.hpp").write_text("int std__abs(int a);\n")
        (work / "abs.cpp").write_text('#include "abs.hpp"\nint std__abs(int a) { return a < 0 ? 0 : 7; }\n')
        (work / "user.cpp").write_text("#include <cstdlib>\n"
                                       "int g(int x) { return x < -9 || x > 9 ? 0 : 100 / (std::abs(x) - 6); }\n")
        subprocess.run([shutil.which("clang++") or "c++", "-std=c++23", "-I", str(work), "-c", "abs.cpp", "-o", "abs.o"],
                       cwd=work, check=True, timeout=60)
        subprocess.run([shutil.which("llvm-ar") or "ar", "rcs", "libabs.a", "abs.o"], cwd=work, check=True, timeout=60)
        made = subprocess.run([*base, f"--receipt-out={work / 'abs.receipt'}", f"--receipt-library={work / 'libabs.a'}",
                               str(work / "abs.cpp"), *tail], capture_output=True, text=True, timeout=300)
        check(made.returncode != 0 and not (work / "abs.receipt").exists() and
              "--receipt-out: the contract of 'std__abs' is 'std__abs__int', which " in made.stderr,
              f"a library with the contract std__abs__int: {made.stdout}{made.stderr}")

        # A receipt alone (made elsewhere, with another std.c): the client
        # stops too. Made here from xstd__abs, its C name renamed.
        (work / "xabs.hpp").write_text("int xstd__abs(int a);\n")
        (work / "xabs.cpp").write_text('#include "xabs.hpp"\nint xstd__abs(int a) { return a < 0 ? 0 : 7; }\n')
        subprocess.run([shutil.which("clang++") or "c++", "-std=c++23", "-I", str(work), "-c", "xabs.cpp", "-o",
                        "xabs.o"], cwd=work, check=True, timeout=60)
        subprocess.run([shutil.which("llvm-ar") or "ar", "rcs", "libxabs.a", "xabs.o"], cwd=work, check=True,
                       timeout=60)
        made = subprocess.run([*base, f"--receipt-out={work / 'xabs.receipt'}",
                               f"--receipt-library={work / 'libxabs.a'}", str(work / "xabs.cpp"), *tail],
                              capture_output=True, text=True, timeout=300)
        text = (work / "xabs.receipt").read_text() if (work / "xabs.receipt").exists() else ""
        check(" xstd__abs__int\n" in text, f"a receipt with the contract xstd__abs__int: {made.stdout}{made.stderr}")
        (work / "xabs.receipt").write_text(text.replace("xstd__abs__int", "std__abs__int"))
        alone = subprocess.run([*base, f"--receipt={work / 'xabs.receipt'}", str(work / "user.cpp"), *tail],
                               capture_output=True, text=True, timeout=300)
        check(alone.returncode != 0 and "--receipt: 'std__abs__int' has a contract in both " in alone.stderr and
              "the contracts of a receipt" in alone.stderr and "g:" not in alone.stdout,
              f"a receipt alone against std.c: {alone.stdout}{alone.stderr}")

        # Two receipts: two versions of one function, and two functions
        # with one C name.
        def library(dirname, header, source, archive):
            d = work / dirname
            d.mkdir()
            (d / "lib.hpp").write_text(header)
            (d / "lib.cpp").write_text(source)
            include = str(Path(__file__).resolve().parent.parent / "include")
            subprocess.run([shutil.which("clang++") or "c++", "-std=c++23", "-I", str(d), "-I", include, "-c",
                            "lib.cpp", "-o", "lib.o"], cwd=d, check=True, timeout=60)
            subprocess.run([shutil.which("llvm-ar") or "ar", "rcs", archive, "lib.o"], cwd=d, check=True, timeout=60)
            subprocess.run([*base, f"--receipt-out={d / 'r.receipt'}", f"--receipt-library={d / archive}",
                            str(d / "lib.cpp"), "--", "-std=c++23", "-I", str(d), "-I", include],
                           capture_output=True, text=True, timeout=300)
            return d / "r.receipt"

        half = "namespace lib { int half(int x); }\n"
        v1 = library("v1", half, '#include "lib.hpp"\nint lib::half(int x) { return x / 2; }\n', "libhalf.a")
        # v2's contract differs from v1's (a precondition), not only by #line.
        v2 = library("v2", half, '#include "lib.hpp"\n#include <pork/annotations.hpp>\n'
                     'int lib::half(int x) { PORK_PRE(x != 3); return x / 4; }\n', "libhalf.a")
        n1 = library("n1", "namespace a { int b__c(int x); }\n",
                     '#include "lib.hpp"\nint a::b__c(int x) { return x / 2; }\n', "liba.a")
        n2 = library("n2", "namespace a__b { int c(int x); }\n",
                     '#include "lib.hpp"\nint a__b::c(int x) { return x / 4; }\n', "libab.a")
        (work / "v1" / "use.cpp").write_text('#include "lib.hpp"\nint use(int x) { return lib::half(x); }\n')
        (work / "n1" / "use.cpp").write_text('#include "lib.hpp"\nint use(int x) { return a::b__c(x); }\n')

        def with_receipts(receipts, source):
            return subprocess.run([*base, *(f"--receipt={r}" for r in receipts), str(source), "--", "-std=c++23",
                                   "-I", str(source.parent)], capture_output=True, text=True, timeout=300)

        same = with_receipts([v1, v1], work / "v1" / "use.cpp")
        check(same.returncode == 0 and "use: silver" in same.stdout, f"one receipt twice: {same.stdout}{same.stderr}")
        # The same library analysed in another directory: its receipt is
        # the same (#line names the source relative to the receipt), and
        # read, its contract differs only by the path in #line, resolved
        # against each receipt's directory.
        moved = library("moved", half, '#include "lib.hpp"\nint lib::half(int x) { return x / 2; }\n', "libhalf.a")
        check(moved.exists() and moved.read_text() == v1.read_text(), "a moved library's receipt differs")
        two = with_receipts([v1, moved], work / "v1" / "use.cpp")
        check(two.returncode == 0 and "use: silver" in two.stdout,
              f"one library in two directories: {two.stdout}{two.stderr}")
        versions = with_receipts([v1, v2], work / "v1" / "use.cpp")
        check(versions.returncode != 0 and "--receipt: 'lib::half' has different contracts in the receipts of "
              in versions.stderr and "use:" not in versions.stdout,
              f"two versions of one function: {versions.stdout}{versions.stderr}")
        names = with_receipts([n1, n2], work / "n1" / "use.cpp")
        check(names.returncode != 0 and "have one C name, 'a__b__c__int'" in names.stderr and
              "use:" not in names.stdout, f"two functions with one C name: {names.stdout}{names.stderr}")


main()
for f in failures:
    print("FAIL:", f)
sys.exit(1 if failures else 0)
