"""Loop statistics count selected roots, even on cache hits and retries."""
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

cbmc = shutil.which("cbmc")
if not cbmc:
    sys.exit(77)
pork = Path(sys.argv[1]).resolve()
source = """
#include <string_view>
unsigned digits(std::string_view s) {
  unsigned n = 0;
  for (char c : s) {
    if (c < '0' || c > '9') return 0;
    n = 10u * n + static_cast<unsigned>(c - '0');
  }
  return n;
}
unsigned outer(std::string_view s) { return digits(s); }
unsigned pair(unsigned n) {
  unsigned x = 1;
  for (unsigned i=0; i<n; ++i) x ^= i; while (n > 0) { x += n; --n; }
  return x;
}
unsigned wrapper(unsigned n) { return pair(n); }
"""

with tempfile.TemporaryDirectory() as tmp:
    d = Path(tmp)
    src, report = d/"loops.cpp", d/"verdicts"
    src.write_text(source)
    shim = d/"cbmc"
    shim.write_text(r"""#!/bin/sh
case " $* " in *" --show-properties "*) exec "$REAL_CBMC" "$@" ;; esac
if [ -f "$1" ] && grep -q '__entry(' "$1" && ! grep -q '^#define PORK_REACH_' "$1"; then
    exec sleep 15
fi
exec "$REAL_CBMC" "$@"
""")
    shim.chmod(0o755)
    env = dict(os.environ, PATH=str(d)+os.pathsep+os.environ["PATH"], REAL_CBMC=cbmc)

    def run(*flags):
        cmd = [pork, "--silver", "--silver-auto=false", "--silver-eva=false", "--silver-hunt=0", "--silver-timeout=1",
               "--silver-jobs=2", "--silver-cache="+str(d/"cache"), "--verdicts-out="+str(report),
               *flags, src, "--", "-std=c++23"]
        p = subprocess.run(cmd, env=env, capture_output=True, text=True, timeout=70, check=True)
        text = p.stdout + p.stderr
        print(text, flush=True)
        rows = [json.loads(line) for line in report.read_text().splitlines()]
        return text, [(r["name"], r["level"], r["no_answer"]) for r in rows]

    stats = "--silver-induction-stats"
    plain, before = run()
    assert "induction:" not in plain
    measured, after = run(stats)
    assert before == after
    # The range-for in digits matches an existing form. Both attempts
    # time out. The two loops on one line in pair stay distinct.
    assert "1 of 3 loops matched a form" in measured
    assert "needed an unrolled retry" in measured and "2 loops did not match" in measured
    assert "a loop in pair did not match" in measured
    selected, _ = run(stats, "--silver-function=digits")
    assert "1 of 1 loop matched a form" in selected
    assert "a loop in pair" not in selected
    quiet, _ = run(stats, "--summary=no", "--hints=no")
    assert "induction:" not in quiet
    disabled, _ = run("--silver-accumulator-induction", stats+"=false")
    assert "induction:" not in disabled
