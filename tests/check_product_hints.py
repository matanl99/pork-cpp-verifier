"""Timeout diagnostics for simple factors and inlined products."""
from pathlib import Path
import os
import shutil
import subprocess
import sys
import tempfile

cbmc = shutil.which("cbmc")
if not cbmc:
    sys.exit(77)

with tempfile.TemporaryDirectory() as tmp:
    d = Path(tmp)
    (d / "factor.hpp").write_text("inline unsigned expensive(unsigned a, unsigned b) { return a * b; }\n")
    src = d / "check.cpp"
    src.write_text("""#include "factor.hpp"
unsigned digit(unsigned a, unsigned b) {
    const unsigned d = static_cast<unsigned>(a % 10);
    return d * (b % 2 == 0 ? 2 : 1);
}
unsigned remainder(unsigned a, unsigned b) {
    const unsigned d = static_cast<unsigned>(a % 10);
    return d * b;
}
unsigned choice(unsigned a, unsigned b) { return a * (b ? 1u : 2u); }
unsigned compare(unsigned a, unsigned b) { return a * (a < b); }
unsigned boolean(unsigned a, bool b) { return a * b; }
unsigned character(char a, unsigned b) { return (a - '0') * b; }
unsigned large(unsigned a, unsigned b) { return (a % 65536) * b; }
unsigned modified(unsigned a, unsigned b) { unsigned d = a % 10; d += a; return d * b; }
unsigned caller(unsigned a, unsigned b) { return expensive(a, b); }
""")
    shim = d / "cbmc"
    shim.write_text(r"""#!/bin/sh
case " $* " in *" --show-properties "*) exec "$REAL_CBMC" "$@" ;; esac
if [ -f "$1" ] && grep -q '__entry(' "$1" && ! grep -q '^#define PORK_REACH_' "$1"; then
    exec sleep 15
fi
exec "$REAL_CBMC" "$@"
""")
    shim.chmod(0o755)
    env = dict(os.environ, PATH=str(d)+os.pathsep+os.environ["PATH"], REAL_CBMC=cbmc)
    # Exercise the hint for one timed-out proof. Auto retries and bound
    # searches would repeat the artificial delay for every function.
    cmd = [sys.argv[1], "--silver", "--silver-auto=false", "--silver-eva=false", "--silver-hunt=0",
           "--silver-jobs=3",
           "--silver-timeout=1", "--silver-cache="+str(d/"cache"), src, "--", "-std=c++23"]
    p = subprocess.run(cmd, env=env, capture_output=True, text=True, timeout=60, check=True)
    print(p.stdout, p.stderr, flush=True)

    def verdict(name):
        return next(line for line in p.stdout.splitlines() if f": {name}: " in line)

    for name in ("digit", "remainder", "choice", "compare", "boolean", "character"):
        assert "HLP-TIMEOUT-1" in verdict(name) and "product at" not in verdict(name), name
    for name in ("large", "modified", "expensive"):
        assert "the product at line " in verdict(name), name
    assert "the product at factor.hpp:1 (in expensive)" in verdict("caller")
