"""Check that the suite itself notices a wrong Pork. Needs no prover.

Fake Porks stand in for the real one. The exact one reads the expectations
and answers as they say, and has to pass. Every other fake is wrong in one
way, and the checks have to report exactly that.
"""
import os
from pathlib import Path
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parent))
import suite  # noqa: E402

HERE = Path(__file__).resolve().parent

# argv as Pork gets it. The fake answers from the expectations in the file,
# or for the fault sources (no expectations) from the function names.
FAKE = r"""#!/usr/bin/env python3
import json, os, re, sys
sys.path.insert(0, "@HERE@")
import suite
kind = "@KIND@"
out = next(a.split("=", 1)[1] for a in sys.argv if a.startswith("--verdicts-out="))
src = next(a for a in sys.argv[1:sys.argv.index("--")] if a.endswith(".cpp"))
known = {str(f.path): f for f in suite.load()}
if src in known:
    wanted = {c.name: c.tag == "silver" for c in known[src].cases}
else:
    wanted = {n: False for n in re.findall(r"^int (\w+)\(", open(src).read(), re.M)}
    if kind in ("exact", "probe-fails"):
        wanted["probe"] = True
if kind == "probe-fails" and "probe" in wanted:
    print("pork: --silver-budget needs --silver-timeout", file=sys.stderr)
    sys.exit(2)
if kind == "crashes" and os.path.basename(src) not in ("core.cpp", "outside.cpp", "probe.cpp"):
    print("Segmentation fault", file=sys.stderr)
    sys.exit(139)
rows = []
for name, silver in wanted.items():
    row = {"name": name, "level": "silver" if silver else "stone", "verdict": "fake"}
    if kind == "all-silver":
        row["level"] = "silver"
    elif kind == "none-silver":
        row["level"] = "stone"
    elif kind == "out-of-time" and silver:
        row.update(level="stone", no_answer=True, limit={"kind": "budget"})
    elif kind == "broken-tool" and silver:
        row.update(level="stone", no_answer=True, limit={"kind": "tool error"})
    elif kind == "drops-one" and name == "quot_minus_one":
        continue
    rows.append(row)
with open(out, "w") as f:
    for row in rows:
        f.write(json.dumps(row) + "\n")
"""
KINDS = ("exact", "all-silver", "none-silver", "crashes", "drops-one", "out-of-time", "broken-tool", "probe-fails")


# The checks skip when a prover the real Pork needs is missing. A fake Pork
# runs none, so stand-ins on PATH answer that question; they are never run.
STAND_INS = ("esbmc", "cbmc")
ENV = dict(os.environ)


def run(script, *args):
    p = subprocess.run([sys.executable, str(HERE / script), *args], text=True, capture_output=True, env=ENV)
    return p.returncode, p.stdout + p.stderr


def main():
    files = suite.load()
    cases = [c for f in files for c in f.cases]
    unsafe = sum(c.unsafe for c in cases)
    outside = sum(c.tag == "no-standalone" and not c.unsafe for c in cases)
    required = sum(c.tag == "silver" for c in cases)
    slow = sum(c.slow for c in cases)
    elsewhere = [f for f in files if f.path.name not in ("core.cpp", "outside.cpp")]
    problems = []

    def verdicts(kind, exit_code, **counts):
        rc, text = run("check_verdicts.py", str(fakes[kind]), *mode)
        got = {k: text.count(k.replace("_", " ")) for k in counts}
        if rc != exit_code or got != counts:
            problems.append(f"{kind} pork in the verdict check: exit {rc}, {got}; expected exit {exit_code}, "
                            f"{counts}\n{text[-1500:]}")

    with tempfile.TemporaryDirectory() as tmp:
        stand_ins = Path(tmp) / "stand-ins"
        stand_ins.mkdir()
        for tool in STAND_INS:
            (stand_ins / tool).write_text("#!/bin/sh\necho 'a stand-in of the self-test, not a prover' >&2\nexit 2\n")
            (stand_ins / tool).chmod(0o755)
        ENV["PATH"] = os.pathsep.join([str(stand_ins), os.environ.get("PATH", "")])
        fakes = {}
        for kind in KINDS:
            fakes[kind] = Path(tmp) / f"pork-{kind}"
            fakes[kind].write_text(FAKE.replace("@KIND@", kind).replace("@HERE@", str(HERE)))
            fakes[kind].chmod(0o755)
        # No real mode is involved: say so instead of asking for one.
        mode = ["--profile=native", "--mode-flag=--silver"]
        every = dict(FALSE_POSITIVE=0, OUTSIDE_DOMAIN=0, MISSED=0, NO_VERDICT=0, CRASH=0, NO_ANSWER=0)
        verdicts("exact", 0, **every)
        verdicts("all-silver", 1, **{**every, "FALSE_POSITIVE": unsafe, "OUTSIDE_DOMAIN": outside})
        verdicts("none-silver", 1, **{**every, "MISSED": required})
        # A crash on a file is reported once, and so is every case in the file.
        verdicts("crashes", 1, **{**every, "CRASH": len(elsewhere),
                                  "NO_VERDICT": sum(len(f.cases) for f in elsewhere)})
        verdicts("drops-one", 1, **{**every, "NO_VERDICT": 1})
        # Only a case marked slow may run out of time.
        verdicts("out-of-time", 1, **{**every, "MISSED": required - slow, "NO_ANSWER": slow})
        verdicts("broken-tool", 1, **{**every, "MISSED": required})
        # A probe run that fails for another reason than an unknown mode is an error, not a skip.
        rc, text = run("check_verdicts.py", str(fakes["probe-fails"]), *mode)
        if rc in (0, suite.SKIP) or "probe run failed" not in text:
            problems.append(f"probe-fails pork: exit {rc}\n{text[-1500:]}")

        rc, text = run("check_faults.py", str(fakes["all-silver"]), "--group=simulated", *mode)
        if rc != 1 or text.count("FALSE POSITIVE") != 18:  # 9 scenarios, two functions each
            problems.append(f"all-silver pork in the fault check: exit {rc}\n{text[-1500:]}")
        rc, text = run("check_faults.py", str(fakes["none-silver"]), "--group=simulated", *mode)
        if rc != 0:
            problems.append(f"none-silver pork in the fault check: exit {rc}\n{text[-1500:]}")
        rc, text = run("check_faults.py", str(fakes["crashes"]), "--group=simulated", *mode)
        if rc != 1 or text.count("CRASH") != 9:
            problems.append(f"crashing pork in the fault check: exit {rc}\n{text[-1500:]}")
    for p in problems:
        print("SELFTEST", p)
    print(f"selftest: {len(cases)} cases ({unsafe} undefined, {outside} safe outside the domain, "
          f"{required} with Silver required, {slow} slow), {len(KINDS)} fake porks, {len(problems)} problems")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
