#!/usr/bin/env python3
"""Receipts (STN-228, docs/reference.md#receipts).

    check_receipt.py <pork> <dir with tally.hpp, tally.cpp, app.cpp, app_global.cpp>

The library tally.cpp is analysed with --receipt-out for the archive built
from it (the receipt names it by its SHA-256 and keeps the functions it
defines; a function only the analysis read is left out), and the programs
app.cpp and app_global.cpp are analysed with --receipt, seeing only the
header. It checks
  - the receipt's levels, assumptions and dispatch lines,
  - the verdicts of the programs: a call of a Stone function of the library
    is Stone with the assumption `receipt libtally.a`; one of a function the
    receipt gives not-stone is not; an override of Sink::put that is not
    Stone makes the call of send_first not-stone; the loan check at the call
    stays (drain of an element of the vector it clears),
  - the loan summaries in the receipt (STN-62): a box that borrows a
    vector itself, cleared while the box lives, is Stone; a null pointer to
    a function that dereferences it is rejected with that reason,
  - the flow of a function in the receipt (BRZ-2, BRZ-7): split_sum's
    initialisations of what split overwrites have no effect,
  - the assumptions keep their class: the short form of drain_other names
    std::vector, not its members,
  - a receipt does not widen the trust of the run: with --no-std-trust,
    a call of a function whose receipt assumes std::array is not Stone,
  - a composition root whose constructor is in the library (STN-188): the
    receipt says whether it only binds its reference parameters, and the
    root has the level it has with the library's sources,
  - a local std::istringstream in the library (STN-171) carries pork's own
    `type std::basic_istringstream`, which every run accepts,
  - that without the receipt the calls have no definition,
  - the requirement of a function pointer parameter whose targets are not
    known (STN-234): what the program gives it shall not throw, also through
    the library, with the same levels as with the library's sources,
  - that a changed header (--receipt-header) is an error (exit 2),
  - that a changed library file, a missing one and a receipt of another
    version of pork are errors (exit 2),
  - that a function the library does not define stays out of the receipt
    (with a note), and that a --receipt-library that is no archive, object
    file or shared library is an error (exit 2),
  - that a trusted conversion operator (a name with a space,
    `chan::Channel::operator int`) is looked up in the client's trust list
    like any other trusted function.
"""
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

LINE = re.compile(r"^.*?:\d+:\d+: (.+?): ((?:stone|not-stone|trusted|bronze|silver)\b.*)$")
failures = []


def check(cond, what):
    if not cond:
        failures.append(what)


def run(pork, args, files, cwd, flags=()):
    p = subprocess.run([pork, "--hints=no", "--color=never", *args, *files, "--", "-std=c++23", "-I", str(cwd), *flags],
                       capture_output=True, text=True, cwd=cwd)
    verdicts = {}
    for line in p.stdout.splitlines():
        m = LINE.match(line)
        if m:
            verdicts[m.group(1)] = m.group(2)
    return p, verdicts


def expect(verdicts, name, start, contains=""):
    v = verdicts.get(name)
    check(v is not None and v.startswith(start) and contains in v,
          f"{name}: expected '{start}' with '{contains}', got {v!r}")


CHAN_HPP = """#pragma once
#include <pork/annotations.hpp>
namespace chan {
class Channel {
 public:
  PORK_TRUSTED explicit operator int() const;
  PORK_TRUSTED int count() const;
};
int conv(const Channel& c);
int counted(const Channel& c);
}  // namespace chan
"""
CHAN_CPP = """#include "chan.hpp"
namespace chan {
int conv(const Channel& c) { return static_cast<int>(c); }
int counted(const Channel& c) { return c.count(); }
}  // namespace chan
"""
CHAN_APP = """#include "chan.hpp"
int a1(const chan::Channel& c) { return chan::conv(c); }
int a2(const chan::Channel& c) { return chan::counted(c); }
"""


def conversion_operator(pork, d, compiler, archiver):
    include = str(Path(__file__).resolve().parent.parent / "include")
    d.mkdir()
    (d / "chan.hpp").write_text(CHAN_HPP)
    (d / "chan.cpp").write_text(CHAN_CPP)
    (d / "app.cpp").write_text(CHAN_APP)
    subprocess.run([compiler, "-std=c++23", "-I", include, "-c", "chan.cpp", "-o", "chan.o"], cwd=d, check=True,
                   timeout=60)
    subprocess.run([archiver, "rcs", "libchan.a", "chan.o"], cwd=d, check=True, timeout=60)
    p, _ = run(pork, ["--receipt-out=libchan.receipt", "--receipt-library=libchan.a", "--receipt-header=chan.hpp"],
               ["chan.cpp"], d, ["-I", include])
    check(p.returncode == 0, f"chan --receipt-out: {p.stderr}")
    (d / "none.trust").write_text("")
    (d / "op.trust").write_text("chan::Channel::operator int\n")
    _, v = run(pork, ["--trust=none.trust", "--receipt=libchan.receipt"], ["app.cpp"], d, ["-I", include])
    expect(v, "a1", "not-stone: calls 'chan::conv', whose receipt from libchan.a assumes "
                    "'chan::Channel::operator int', which is not trusted here (STN-228)")
    expect(v, "a2", "not-stone: calls 'chan::counted'")
    _, v = run(pork, ["--trust=op.trust", "--receipt=libchan.receipt"], ["app.cpp"], d, ["-I", include])
    expect(v, "a1", "stone: assuming receipt libchan.a")


def main():
    pork, src = str(Path(sys.argv[1]).resolve()), Path(sys.argv[2])
    with tempfile.TemporaryDirectory() as tmp:
        d = Path(tmp)
        for f in ["tally.hpp", "tally.cpp", "app.cpp", "app_global.cpp"]:
            shutil.copy(src / f, d / f)
        compiler, archiver = sys.argv[3:5] or ("c++", "ar")

        def build(*args):
            subprocess.run(args, cwd=d, check=True, timeout=60)

        lib = d / "libtally.a"
        build(compiler, "-std=c++23", "-c", "tally.cpp", "-o", "tally.o")
        build(archiver, "rcs", lib, "tally.o")
        receipt = d / "libtally.receipt"

        p, _ = run(pork, [f"--receipt-out={receipt}", f"--receipt-library={lib}", f"--receipt-header={d / 'tally.hpp'}"],
                   ["tally.cpp"], d)
        check(p.returncode == 0 and receipt.exists(), f"--receipt-out: exit {p.returncode}: {p.stderr}")
        text = receipt.read_text() if receipt.exists() else ""
        check("# contract " not in text, "receipt: contract hashes without Silver")
        check(text.startswith("pork-receipt 2\npork "), "receipt: no header")
        check(re.search(r"^library libtally\.a sha256 [0-9a-f]{64}$", text, re.M) is not None, "receipt: no library line")
        check(re.search(r"^header tally\.hpp sha256 [0-9a-f]{64}$", text, re.M) is not None, "receipt: no header line")
        check(re.search(r"^  assuming std::array::operator\[\]\tstd::array$", text, re.M) is not None,
              "receipt: an assumption without its class")
        entries = {}
        for block in re.split(r"^function ", text, flags=re.M)[1:]:
            name = re.search(r"^  name (.*)$", block, re.M).group(1)
            entries[name] = block
        check(set(entries) == {"tally::add", "tally::drain", "tally::send_first", "tally::remember", "tally::first_of",
                               "tally::split", "tally::read_at", "tally::Box::Box", "tally::Box::first", "tally::sum_to",
                               "tally::alternating", "tally::apply", "tally::halve", "tally::checked", "tally::square_area",
                               "tally::first_number", "tally::Feeder::Feeder", "tally::Feeder::feed",
                               "tally::Starter::Starter", "tally::Starter::feed"},
              f"receipt: functions {sorted(entries)}")
        for name, level in [("tally::add", "stone"), ("tally::drain", "stone"), ("tally::send_first", "stone"),
                            ("tally::remember", "not-stone")]:
            check(f"\n  level {level}\n" in entries.get(name, ""), f"receipt: {name} is not {level}")
        check("  signature int (std::vector<int, std::allocator<int>> &, const int &)\n" in entries.get("tally::drain", ""),
              "receipt: signature of tally::drain")
        check("  assuming dispatch tally::Sink::put\n" in entries.get("tally::send_first", "")
              and "\n  dispatch c:@N@tally@S@Sink@F@put#I#\n" in entries.get("tally::send_first", ""),
              "receipt: send_first does not name its dispatch")
        # A method with internal linkage has no override in a client, and its
        # USR holds the path of its file: no dispatch line, no path.
        check("  level stone\n" in entries.get("tally::square_area", "")
              and "\n  dispatch " not in entries.get("tally::square_area", "") and str(d) not in text,
              "receipt: square_area names a method with internal linkage")
        check("  reason uses variable 'tally::kept' with static storage\n" in entries.get("tally::remember", ""),
              "receipt: reason of tally::remember")
        check("  flow\tx\thi\tlo\n" in entries.get("tally::split", "")
              and "  flow-dep\thi\tx\n" in entries.get("tally::split", "")
              and "  flow-always\thi\n" in entries.get("tally::split", ""),
              "receipt: the flow of tally::split")
        check("  flow-dep\treturn\ta\n" in entries.get("tally::first_of", ""), "receipt: the flow of tally::first_of")
        check("\n  loans " in entries.get("tally::Box::Box", ""), "receipt: no loan summary of tally::Box::Box")
        check("\n  root-binds\n" in entries.get("tally::Feeder::Feeder", ""), "receipt: Feeder::Feeder only binds")
        check("\n  root-binding the constructor of Starter uses 's' other than to bind a reference field\n"
              in entries.get("tally::Starter::Starter", ""), "receipt: why Starter::Starter does more")
        check("\n  requires 'op' is a Stone function that does not throw\n" in entries.get("tally::apply", ""),
              "receipt: the requirement of tally::apply (STN-234)")

        p, v = run(pork, [f"--receipt={receipt}"], ["app.cpp"], d)
        check(p.returncode == 0, f"app.cpp with the receipt: exit {p.returncode}: {p.stderr}")
        expect(v, "sum_pair", "stone: assuming receipt libtally.a")
        expect(v, "drain_other", "stone: assuming receipt libtally.a")
        expect(v, "drain_own_element", "not-stone: loans: operands 'v' and 'v[*]' of the call to 'tally::drain'")
        expect(v, "keep_it", "not-stone: calls 'tally::remember', which the receipt of libtally.a gives not-stone",
               "(uses variable 'tally::kept' with static storage) (STN-228)")
        expect(v, "send_counted", "stone: assuming dispatch tally::Sink::put, receipt libtally.a")
        expect(v, "box_then_clear", "stone: assuming receipt libtally.a")
        expect(v, "use_alternating", "stone: assuming receipt libtally.a")
        expect(v, "sum_to_ten", "stone: assuming receipt libtally.a, std::array")
        # STN-171: a local string stream's assumption is pork's own rule, not
        # a trust line, so the program accepts it as the library's run did.
        expect(v, "parse_first", "stone: assuming receipt libtally.a, std::basic_istringstream, std::string")
        # STN-188: a composition root whose constructor the receipt says only
        # binds the port is Stone; the other has the reason the sources give.
        expect(v, "feed_root", "stone:", "receipt libtally.a")
        expect(v, "start_root", "not-stone: local variable of a composition root: the constructor of Starter uses 's' "
               "other than to bind a reference field (receipt libtally.a, STN-188)")
        check("std::vector::" not in v.get("drain_other", "") and "std::vector" in v.get("drain_other", ""),
              f"drain_other: the short form names members: {v.get('drain_other')!r}")
        expect(v, "read_null", "not-stone: loans: passes nullptr, which may be null, to 'tally::read_at', which dereferences it")
        expect(v, "use_halve", "stone: assuming receipt libtally.a")
        expect(v, "use_checked", "not-stone: gives 'tally::checked' to 'op' of 'tally::apply'",
               "'tally::checked' of libtally.a throws std::invalid_argument (STN-234)")
        expect(v, "use_via_checked", "not-stone: gives 'via_checked' to 'op' of 'tally::apply'",
               "'tally::checked' of libtally.a throws std::invalid_argument (STN-234)")
        receipted = dict(v)
        check("warning: the initialisation of 'hi' has no effect" in p.stderr,
              f"split_sum: no warning from the flow of tally::split: {p.stderr}")

        p, v = run(pork, [f"--receipt={receipt}"], ["app_global.cpp"], d)
        expect(v, "send_global",
               "not-stone: calls 'tally::send_first' of libtally.a, which may call 'Global::put', not stone (STN-228)")

        p, v = run(pork, [f"--receipt={receipt}", "--no-std-trust"], ["app.cpp"], d)
        expect(v, "sum_to_ten", "not-stone: calls 'tally::sum_to', whose receipt from libtally.a assumes "
               "'std::array::operator[]', which is not trusted here (STN-228)")
        expect(v, "sum_pair", "stone: assuming receipt libtally.a")
        expect(v, "parse_first", "not-stone: parameter 's' has type const std::string &")

        p, v = run(pork, [], ["app.cpp"], d)
        expect(v, "sum_pair", "not-stone: calls 'tally::add' with no definition in the analysed sources")
        expect(v, "feed_root", "not-stone: the constructor of a composition root has no definition in the analysed sources")

        # STN-234: the same levels as with the library's sources.
        p, v = run(pork, [], ["tally.cpp", "app.cpp"], d)
        for name in ["use_halve", "use_checked", "use_via_checked"]:
            check(v.get(name, "").split(":")[0] == receipted.get(name, "").split(":")[0],
                  f"{name}: {v.get(name)!r} with the sources, {receipted.get(name)!r} with the receipt")

        header = (d / "tally.hpp").read_text()
        (d / "tally.hpp").write_text(header + "// changed\n")
        p, v = run(pork, [f"--receipt={receipt}"], ["app.cpp"], d)
        check(p.returncode == 2 and "has changed since the receipt was written" in p.stderr and not v,
              f"changed header: exit {p.returncode}: {p.stderr}")
        (d / "tally.hpp").write_text(header)

        # A header outside the receipt's directory is named relative to it
        # too, so a copy of the tree checks its own header, not the original.
        tree = d / "tree"
        (tree / "build").mkdir(parents=True)
        (tree / "include").mkdir()
        (tree / "include" / "tally.hpp").write_text(header)
        (tree / "build" / "libtally.a").write_bytes(lib.read_bytes())
        outside = tree / "build" / "libtally.receipt"
        p, _ = run(pork, [f"--receipt-out={outside}", f"--receipt-library={tree / 'build' / 'libtally.a'}",
                          f"--receipt-header={tree / 'include' / 'tally.hpp'}"], ["tally.cpp"], d,
                   ["-I", str(tree / "include")])
        check(p.returncode == 0 and outside.exists(), f"receipt outside: exit {p.returncode}: {p.stderr}")
        named = outside.read_text() if outside.exists() else ""
        check(re.search(r"^header \.\./include/tally\.hpp sha256 [0-9a-f]{64}$", named, re.M) is not None,
              "receipt: a header outside the receipt's directory is not named relative to it")
        copy = d / "copy"
        shutil.copytree(tree, copy)
        for f in ["app.cpp"]:
            shutil.copy(d / f, copy / f)
        p, v = run(pork, [f"--receipt={copy / 'build' / 'libtally.receipt'}"], ["app.cpp"], copy,
                   ["-I", str(copy / "include")])
        expect(v, "sum_pair", "stone: assuming receipt libtally.a")
        (copy / "include" / "tally.hpp").write_text(header + "// changed\n")
        p, v = run(pork, [f"--receipt={copy / 'build' / 'libtally.receipt'}"], ["app.cpp"], copy,
                   ["-I", str(copy / "include")])
        check(p.returncode == 2 and "has changed since the receipt was written" in p.stderr and not v,
              f"changed header in a copy of the tree: exit {p.returncode}: {p.stderr}")

        # A definition the analysis reads but the library does not link in
        # (a specification): left out, so that a program that calls it does
        # not take its verdict from the receipt.
        (d / "spec_only.cpp").write_text('namespace tally { int only_in_spec(int a) { return a; } }\n')
        extra = d / "extra.receipt"
        p, _ = run(pork, [f"--receipt-out={extra}", f"--receipt-library={lib}"], ["tally.cpp", "spec_only.cpp"], d)
        extra_text = extra.read_text() if extra.exists() else ""
        check(p.returncode == 0 and "'tally::only_in_spec' is not defined in --receipt-library" in p.stderr and
              "only_in_spec" not in extra_text and "  name tally::add\n" in extra_text,
              f"a definition outside the library: exit {p.returncode}: {p.stderr}")
        # Data of the function's name in the library is no definition of it.
        (d / "as_data.cpp").write_text('extern "C" { int as_data = 3; }\n')
        (d / "spec_data.cpp").write_text('extern "C" int as_data(int a) { return a; }\n')
        build(compiler, "-std=c++23", "-c", "as_data.cpp", "-o", "as_data.o")
        build(archiver, "rcs", d / "libdata.a", "tally.o", "as_data.o")
        p, _ = run(pork, [f"--receipt-out={extra}", f"--receipt-library={d / 'libdata.a'}"],
                   ["tally.cpp", "spec_data.cpp"], d)
        extra_text = extra.read_text() if extra.exists() else ""
        check(p.returncode == 0 and "'as_data' is not defined in --receipt-library" in p.stderr and
              "as_data" not in extra_text, f"data of a function's name: exit {p.returncode}: {p.stderr}")
        (d / "stand-in.a").write_bytes(b"stand-in for the library file\n")
        p, _ = run(pork, [f"--receipt-out={extra}", f"--receipt-library={d / 'stand-in.a'}"], ["tally.cpp"], d)
        check(p.returncode == 2 and "--receipt-library=" in p.stderr,
              f"a library file that is none: exit {p.returncode}: {p.stderr}")

        lib.write_bytes(b"!<arch>\nanother build\n")
        p, v = run(pork, [f"--receipt={receipt}"], ["app.cpp"], d)
        check(p.returncode == 2 and "its SHA-256 differs" in p.stderr and not v,
              f"changed library: exit {p.returncode}: {p.stderr}")
        lib.unlink()
        p, v = run(pork, [f"--receipt={receipt}"], ["app.cpp"], d)
        check(p.returncode == 2 and "is not next to it" in p.stderr, f"missing library: exit {p.returncode}: {p.stderr}")
        old = d / "old" / "libtally.receipt"
        old.parent.mkdir()
        old.write_text(re.sub(r"^pork .*$", "pork 0.0.1", text, count=1, flags=re.M))
        (d / "old" / "libtally.a").write_bytes(b"!<arch>\nstand-in for the library file\n")
        p, v = run(pork, [f"--receipt={old}"], ["app.cpp"], d)
        check(p.returncode == 2 and "written by pork 0.0.1" in p.stderr, f"old receipt: exit {p.returncode}: {p.stderr}")

        # Identical header bytes can still produce different layouts.
        for f in ("geo.hpp", "geo.cpp", "geo_client.cpp"):
            shutil.copy(src / f, d / f)
        geo = d / "libgeo.a"
        proof = d / "geo.receipt"
        big = ("-DGEO_BIG",)
        build(compiler, "-std=c++23", *big, "-c", "geo.cpp", "-o", "geo.o")
        build(archiver, "rcs", geo, "geo.o")
        (d / "main.cpp").write_text("int write_it(); int main() { return write_it() == 7 ? 0 : 1; }")
        build(compiler, "-std=c++23", *big, "geo_client.cpp", "main.cpp", geo, "-o", "geo_app")
        build(d / "geo_app")
        p, _ = run(pork, [f"--receipt-out={proof}", f"--receipt-library={geo}",
                          f"--receipt-header={d / 'geo.hpp'}"], ["geo.cpp"], d, big)
        check(p.returncode == 0 and proof.exists(), p.stderr)
        for flags, problem in ((big, ""), ((), "geo::P"), ((*big, "-funsigned-char"), "target")):
            p, v = run(pork, [f"--receipt={proof}"], ["geo_client.cpp"], d, flags)
            check(p.returncode == 0, p.stderr)
            if problem:
                expect(v, "write_it", "not-stone: receipt mismatch", problem)
            else:
                expect(v, "write_it", "stone", "receipt libgeo.a")

        text = proof.read_text()
        for name in ("geo::Base", "geo::Color", "geo::Detail", "geo::Count"):
            check(any(name in line for line in text.splitlines() if line.startswith("  abi ")),
                  f"missing recursive ABI entry for {name}")
        p, v = run(pork, [f"--receipt={proof}"], ["geo_client.cpp"], d, (*big, "-DGEO_ALT"))
        expect(v, "inspect_it", "not-stone: receipt mismatch", "geo::")
        expect(v, "write_it", "stone", "receipt libgeo.a")
        proof.write_text(re.sub(r"^  abi .*\n", "", text, flags=re.M))
        p, v = run(pork, [f"--receipt={proof}"], ["geo_client.cpp"], d, big)
        expect(v, "write_it", "not-stone: receipt mismatch")

        # Header bytes are identical across these builds. Both the types
        # inside system template packs and shared bodies can still differ.
        packs = d / "packs"
        shutil.copytree(src / "packs", packs)
        build(compiler, "-std=c++23", *big, "-c", packs / "geo.cpp", "-o", "packs.o")
        build(archiver, "rcs", "libpacks.a", "packs.o")
        proof = d / "packs.receipt"
        p, _ = run(pork, [f"--receipt-out={proof}", f"--receipt-library={d / 'libpacks.a'}",
                          f"--receipt-header={packs / 'geo.hpp'}"], ["geo.cpp"], packs, big)
        check(p.returncode == 0 and proof.exists(), p.stderr)
        text = proof.read_text()
        check("header-bodies " in text and "divisor" in text, "missing header body inventory")
        for flags in (big, ()):
            p, v = run(pork, [f"--receipt={proof}"], ["app.cpp"], packs, flags)
            check(p.returncode == 0, p.stderr)
            for name in ("w_tuple", "w_variant"):
                if flags:
                    expect(v, name, "stone", "receipt libpacks.a")
                else:
                    expect(v, name, "not-stone: receipt mismatch", "geo::P")
            for name in ("w_inline", "w_constexpr", "w_template"):
                expect(v, name, "stone" if flags else "not-stone: calls non-stone")
            if not flags:
                for name in ("geo::divisor", "geo::offset", "geo::adjust<int>"):
                    expect(v, name, "not-stone: header definition differs from receipt")
        proof.write_text(re.sub(r"^body .*\n", "", text, count=1, flags=re.M))
        p, _ = run(pork, [f"--receipt={proof}"], ["app.cpp"], packs)
        check(p.returncode == 2 and "header body inventory" in p.stderr, p.stderr)

        conversion_operator(pork, d / "chan", compiler, archiver)

    for f in failures:
        print("FAIL " + f)
    print("receipt: " + ("FAIL" if failures else "PASS"))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
