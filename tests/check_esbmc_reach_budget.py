"""Delay only the complete marker query, keeping real ESBMC answers."""
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

pork = Path(sys.argv[1]).resolve()
esbmc = shutil.which("esbmc")
if not esbmc:
    sys.exit(77)

with tempfile.TemporaryDirectory() as tmp:
    root = Path(tmp)
    shim = root / "esbmc"
    shim.write_text("""#!/bin/sh
case "$*" in
    *--multi-property*)
        for arg do
            case "$arg" in
                *.c) if grep -q '^#define PORK_REACH_' "$arg"; then
                         touch "$DELAYED"
                         exec sleep 45
                     fi ;;
            esac
        done ;;
esac
exec "$REAL_ESBMC" "$@"
""")
    shim.chmod(0o755)
    src = root / "probe.cpp"

    def run(condition, limit=None):
        src.write_text(f"""int probe(int x) {{
  if (x > 0) {{
    if ({condition}) return 42 / x;
  }}
  return x;
}}
""")
        env = os.environ.copy()
        verdicts = root / "verdicts.jsonl"
        args = [pork, "--silver-jobs=2", f"--verdicts-out={verdicts}", "--silver", "--silver-prover=esbmc", "--no-silver-cache"]
        if limit:
            delayed = root / limit
            env.update(PATH=tmp + os.pathsep + env["PATH"], REAL_ESBMC=esbmc, DELAYED=str(delayed))
            args.append(limit)
        result = subprocess.run([*args, src, "--", "-std=c++23"], env=env, text=True,
                                stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=30)
        out = result.stdout
        assert not limit or delayed.exists(), out
        if limit:
            assert "limit: reachability (" in out, out
            row, = [r for r in map(json.loads, verdicts.read_text().splitlines()) if "event" not in r]
            detail = row["limit"]
            assert detail["phase"] == "reachability" and detail["option"] == limit.split("=")[0], detail
        return out

    live = "x == 17293847"
    for flag, reason in [("--silver-budget=3", "budget exhausted"),
                         ("--silver-timeout=3", "timed out")]:
        report = run(live, flag)
        assert reason in report and "reachability self-test" in report, report
        assert "never reached" not in report and "probe: silver" not in report, report
    report = run(live)
    assert "probe: silver" in report, report
    report = run("x < 0")
    assert "line 3 is never reached" in report, report
