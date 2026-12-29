#!/usr/bin/env python3
"""DIA-8 with --silver-via-equivalent: a changed reference re-proves the
replacement.

    check_silver_via_cache.py <pork> <pork include dir>

The replacement total_by16 is `silver (via PORK_EQUIVALENT(total))` on a
fresh Silver cache. The same cache is then used after a change of the
reference alone, and the replacement must be decided anew:
  - the reference starts at 1 (the pair differs): the comparison fails
    ("stone: not silver ... PORK_EQUIVALENT: different observable results");
  - the reference adds x + 1 a round (the rounds differ): the same;
  - the reference written back as it was: the named form again.
(The receipt's `via` line is in tests/unit/ReceiptTest.cpp.)
Exit 77 when cbmc is missing.
"""
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

LINE = re.compile(r"^.*?:\d+:\d+: (.+?): ((?:stone|not-stone|trusted|bronze|silver)\b.*)$")
VIA = "silver (via PORK_EQUIVALENT(total))"
DIFFERENT = "PORK_EQUIVALENT: different observable results"
failures = []

SOURCE = """#include <cstddef>
#include <span>
#include <pork/annotations.hpp>

unsigned total(std::span<const unsigned> v) {
  unsigned acc = START;
  for (unsigned x : v) acc += ROUND;
  return acc;
}

PORK_EQUIVALENT(total) unsigned total_by16(std::span<const unsigned> v) {
  unsigned acc = 0;
  std::size_t k = 0;
  for (; k + 16 <= v.size(); k += 16)
    acc += v[k] + v[k + 1] + v[k + 2] + v[k + 3] + v[k + 4] + v[k + 5] + v[k + 6] + v[k + 7] + v[k + 8] +
           v[k + 9] + v[k + 10] + v[k + 11] + v[k + 12] + v[k + 13] + v[k + 14] + v[k + 15];
  for (; k < v.size(); ++k) acc += v[k];
  return acc;
}
"""


def check(cond, what):
    if not cond:
        failures.append(what)


def run(pork, include, d, cache, *extra):
    p = subprocess.run([pork, "--no-config", "--hints=no", "--color=never", "--no-warnings", "--silver",
                        "--silver-via-equivalent", "--silver-jobs=2", f"--silver-cache={cache}", *extra, "pair.cpp",
                        "--", "-std=c++23", "-I", include],
                       capture_output=True, text=True, cwd=d, timeout=900)
    verdicts = {}
    for line in p.stdout.splitlines():
        m = LINE.match(line)
        if m:
            verdicts[m.group(1)] = m.group(2)
    return verdicts


def write(d, start, round_):
    (d / "pair.cpp").write_text(SOURCE.replace("START", start).replace("ROUND", round_))


def main():
    if len(sys.argv) != 3:
        print(__doc__)
        return 2
    if shutil.which("cbmc") is None:
        print("silver_via_cache: SKIP (no cbmc)")
        return 77
    pork, include = str(Path(sys.argv[1]).resolve()), str(Path(sys.argv[2]).resolve())
    with tempfile.TemporaryDirectory() as tmp:
        d = Path(tmp)
        cache = d / "cache"
        cache.mkdir()
        write(d, "0", "x")
        v = run(pork, include, d, cache)
        check(v.get("total_by16", "").startswith(VIA), f"first run: total_by16 {v.get('total_by16')!r}")
        for start, round_, what in (("1", "x", "start"), ("0", "x + 1u", "round")):
            write(d, start, round_)
            v = run(pork, include, d, cache)
            got = v.get("total_by16", "")
            check(got.startswith("stone: not silver") and DIFFERENT in got,
                  f"reference changed ({what}): total_by16 {got!r}, expected the comparison to fail")
        write(d, "0", "x")
        v = run(pork, include, d, cache)
        check(v.get("total_by16", "").startswith(VIA), f"reference restored: total_by16 {v.get('total_by16')!r}")
    for f in failures:
        print("FAIL:", f)
    print("silver_via_cache:", "FAIL" if failures else "PASS")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
