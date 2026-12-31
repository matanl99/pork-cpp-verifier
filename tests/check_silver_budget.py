"""One Silver clock per root, including witnesses, races and solver retries."""
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

real = shutil.which("cbmc")
if not real:
    sys.exit(77)
pork = Path(sys.argv[1]).resolve()
include = Path(__file__).resolve().parents[1] / "include"
with tempfile.TemporaryDirectory() as tmp:
    d = Path(tmp)
    src = d / "clock.cpp"
    src.write_text("""
#include <pork/annotations.hpp>
int delayed(int x) { PORK_PRE(x >= 0); return x; }
int fresh(int x) { return x; }
""")
    shim = d / "cbmc"
    shim.write_text("""#!/bin/sh
if [ "$1" = --version ] && [ "$SLOW" = version ]; then
    echo version >>"$LOG"
    sleep 3
fi
if [ -f "$1" ] && grep -q 'f_delayed_' "$1" && [ "$SLOW" = yes ]; then
    echo query >>"$LOG"
    exec sleep 15
fi
exec "$REAL_CBMC" "$@"
""")
    shim.chmod(0o755)
    log = d / "calls"
    report = d / "verdicts"
    def run(jobs, limit, slow, *flags):
        log.write_text("")
        report.unlink(missing_ok=True)
        args = [pork, "--silver", "--silver-auto", "--silver-hunt=0", "--silver-check-c=false",
                "--silver-fuzz-reach=false", "--silver-timeout=8", f"--silver-budget={limit}",
                f"--silver-jobs={jobs}", "--silver-cache="+str(d/f"cache{jobs}-{slow == 'version'}"),
                "--verdicts-out="+str(report), *flags, src, "--", "-std=c++23", "-I"+str(include)]
        env = dict(os.environ, PATH=str(d)+os.pathsep+os.environ["PATH"], LOG=str(log),
                   REAL_CBMC=real, SLOW=slow)
        p = subprocess.run(args, env=env, text=True, capture_output=True, timeout=25, check=True)
        print(p.stdout, p.stderr, flush=True)
        if limit and slow == "yes":
            assert "--silver-budget=" + str(2 * limit) in p.stdout, p.stdout
        rows = {r["name"]: r for r in map(json.loads, report.read_text().splitlines()) if "event" not in r}
        assert rows["fresh"]["level"] == "silver"
        return rows["delayed"]

    for jobs in (1, 4):
        row = run(jobs, 2, "yes", "--silver-eva=false")
        assert row["no_answer"] and "raise --silver-budget" in row["verdict"], row
        # A sequential worker cannot spend another budget on the root.
        calls = log.read_text().count("query")
        assert calls == 1 if jobs == 1 else 1 <= calls <= 3, calls
        # No cached budget exhaustion, even at the same per-attempt limit.
        assert run(jobs, 0, "no", "--silver-eva=false")["level"] == "silver"

    # Shared initialization must not consume any root's budget on a cold cache.
    for jobs in (1, 4):
        row = run(jobs, 2, "version", "--silver-eva=false")
        assert row["level"] == "silver", row
        assert "version" in log.read_text()

    if shutil.which("frama-c"):
        eva = d / "frama-c"
        eva.write_text('#!/bin/sh\ncase "$1" in *version*) echo mock ;; *) exec sleep 15 ;; esac\n')
        eva.chmod(0o755)
        src.write_text("int delayed(int x) { return x; }\n")
        # No independent Eva timeout should outlive the shared clock.
        env = dict(os.environ, PATH=str(d)+os.pathsep+os.environ["PATH"], LOG=str(log),
                   REAL_CBMC=real, SLOW="yes")
        p = subprocess.run([pork, "--silver", "--silver-budget=1", "--silver-timeout=12",
                            "--silver-eva", "--silver-eva-order=race", "--silver-eva-timeout=12",
                            "--silver-hunt=0", "--silver-check-c=false", "--silver-fuzz-reach=false",
                            "--silver-cache="+str(d/"race"), src, "--", "-std=c++23"],
                           env=env, text=True, capture_output=True, timeout=9, check=True)
        assert "raise --silver-budget" in p.stdout, p.stdout + p.stderr
