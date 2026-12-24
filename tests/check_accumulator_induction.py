"""Exercise the generated proof, concrete reachability and fallback."""
from pathlib import Path
import subprocess
import sys
import tempfile

pork = Path(sys.argv[1]).resolve()
include = Path(__file__).resolve().parents[1] / "include"
source = r"""
#include <array>
#include <pork/annotations.hpp>
using Bytes = std::array<unsigned char, 8>;
int count(const Bytes& data, int key) {
  PORK_POST(int r, r >= 0 && r <= 8);
  int hits = 0;
  for (int i = 0; i < 8; ++i) {
    if (data[i] == key) hits += 1;
  }
  return hits;
}

bool weights(const Bytes& data) {
  unsigned long long total = 0;
  for (int i = 0; i < 8; ++i) {
    const int bits = data[i];
    if (bits == 0) continue;
    if (bits > 24) return false;
    total += 1ULL << (24 - bits);
  }
  return total <= (1ULL << 24);
}
"""


def run(path, case, code, enabled=True):
    cpp = path/(case+".cpp")
    cpp.write_text(code)
    kept = path/case
    args = [pork, "--silver", "--no-silver-cache", "--silver-timeout=5", "--silver-jobs=1",
            "--silver-eva=false", "--silver-hunt=0", "--keep-c", kept]
    if enabled:
        args.append("--silver-accumulator-induction")
    else:
        args.append("--silver-accumulator-induction=false")
    result = subprocess.run([*args, cpp, "--", "-std=c++23", "-I"+str(include)],
                            capture_output=True, text=True, timeout=60, check=True)
    programs = [p.read_text() for p in kept.glob("*.c")]
    text = result.stdout + result.stderr
    print(case, [line for line in text.splitlines() if ": count:" in line or ": weights:" in line])
    return text, programs


with tempfile.TemporaryDirectory() as folder:
    tmp = Path(folder)
    for enabled in (False, True):
        text, programs = run(tmp, "enabled" if enabled else "default", source, enabled)
        assert ": count: silver" in text and ": weights: silver" in text, text
        assert sum("accumulator induction" in c for c in programs) == 2*enabled, programs
        if enabled:
            assert "2 of 2 loops matched a form, 2 in Silver functions without an unrolled retry" in text, text
            assert all("!defined(PORK_REACH_" in c and "accumulator initial bound" in c
                       and "loop invariant: accumulator bound" in c for c in programs)

    text, programs = run(tmp, "bad", source.replace("r <= 8", "r <= 7")
                         .replace("bits > 24", "bits > 25"))
    assert ": count: stone: not silver (error)" in text and "postcondition" in text, text
    assert ": weights: stone: not silver (error)" in text and "shift" in text, text
    assert any("accumulator induction" in c for c in programs)

    # The assumed exit interval permits zero. The actual count is always eight.
    text, programs = run(tmp, "retry", source.replace("r >= 0 && r <= 8", "r == 8")
                         .replace("data[i] == key", "i < 8"))
    assert ": count: silver" in text, text
    assert any("#define PORK_UNROLL " in c for c in programs)
    assert "2 of 2 loops matched a form" in text and "1 retried by unrolling" in text, text

    text, programs = run(tmp, "extra_write", source.replace("if (data[i] == key)",
                          "key = i; if (data[i] == key)").replace("total = 0", "total = 1"))
    assert not any("accumulator induction" in c for c in programs)
    assert "0 of 2 loops matched a form" in text, text
    assert ": count: silver" in text and ": weights: silver" in text, text

    # An infeasible branch after the loop cannot be witnessed by a guessed exit.
    text, programs = run(tmp, "dead", source.replace("data[i] == key", "i < 8")
                         .replace("return hits;", "if (hits == 0) hits += 1; return hits;"))
    assert ": count: stone: not silver (model limit)" in text and "never reached" in text, text
