"""SLV-43: a proof event for a caller whose only failures are throws that a
handler of it catches is `no answer`, like its verdict (not supported yet),
not `error`. Controls keep `error` (an independent failed POST, an uncaught
route, a noexcept function on the way) and `no error`. Cold and warm cache,
the whole run and the caller alone, with each prover that is installed.

The same with --silver-racers (two cbmc solvers, and with esbmc installed
the native standalone participant): the final verdicts equal the ordinary
run's, also for corpus 1434's callers; one event per function, none from a
stopped participant. A dependency with a contract whose own proof fails
still decides the race for its caller (the race's rule): `error` there.

    check_caught_throw_events.py <pork>
"""
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

pork = sys.argv[1]
include = Path(__file__).resolve().parents[1] / "include"
SOURCE = """#include <pork/annotations.hpp>
#include <stdexcept>
int leaf(int x) {
  if (x == 7) throw std::invalid_argument("seven");
  return x;
}
int allowed(int x) noexcept(false) { return leaf(x); }
int stops(int x) noexcept { return leaf(x); }
int exact(int x) {
  try { return allowed(x); } catch (const std::invalid_argument&) { return 0; }
}
int with_post(int x) {
  PORK_POST(int r, r > 0);
  try { return allowed(x); } catch (const std::invalid_argument&) { return 0; }
}
int unmatched(int x) {
  try { return allowed(x); } catch (const std::out_of_range&) { return 0; }
}
int through_noexcept(int x) {
  try { return stops(x); } catch (...) { return 0; }
}
int safe(int x) {
  try { return x == 7 ? 0 : x; } catch (...) { return 0; }
}
"""
# The caller, its event, and the start of its verdict.
EXPECTED = {
    "exact": ("no answer", "stone: not silver (not supported yet): Silver does not handle a throw in 'leaf'"),
    "with_post": ("error", "stone: not silver (error): "),
    "unmatched": ("error", "stone: not silver (error): throw std::invalid_argument is reachable"),
    "through_noexcept": ("error", "stone: not silver (error): throw std::invalid_argument is reachable"),
    "safe": ("no error", "silver"),
}

provers = [p for p in ("cbmc", "esbmc") if shutil.which(p)]
if not provers:
    sys.exit(77)
failures = []
with tempfile.TemporaryDirectory() as work:
    d = Path(work)
    src = d / "caught.cpp"
    src.write_text(SOURCE)
    for prover in provers:
        cache = d / ("cache-" + prover)
        for run in ("cold", "warm", "caller"):
            report = d / f"{prover}-{run}.jsonl"
            chosen = [f"--silver-function={name}" for name in EXPECTED] if run == "caller" else []
            args = [pork, "--silver", "--silver-prover=" + prover, "--silver-jobs=2", "--color=never",
                    "--silver-cache=" + str(cache), "--verdicts-out=" + str(report), *chosen, str(src),
                    "--", "-std=c++23", "-I" + str(include)]
            subprocess.run(args, text=True, capture_output=True, timeout=300, check=True)
            rows = [json.loads(line) for line in report.read_text().splitlines()]
            events = {r["name"]: r["result"] for r in rows if "event" in r}
            verdicts = {r["name"]: r for r in rows if "event" not in r}
            for name, (event, verdict) in EXPECTED.items():
                where = f"{prover} {run} {name}"
                if events.get(name) != event:
                    failures.append(f"{where}: event {events.get(name)!r}, expected {event!r}")
                if not verdicts[name]["verdict"].startswith(verdict):
                    failures.append(f"{where}: verdict {verdicts[name]['verdict']!r}")
            if verdicts["exact"]["findings"]:
                failures.append(f"{prover} {run} exact: findings {verdicts['exact']['findings']}")
            # One event per function, before every verdict line.
            names = [r["name"] for r in rows if "event" in r]
            if len(names) != len(set(names)):
                failures.append(f"{prover} {run}: repeated events {names}")
            first = next(i for i, r in enumerate(rows) if "event" not in r)
            if any("event" in r for r in rows[first:]):
                failures.append(f"{prover} {run}: an event after a verdict line")

# The race. Its participants run the ordinary Silver, so the verdicts are
# the ordinary run's; the event is the race's decision.
DEPENDENCY = """#include <pork/annotations.hpp>
#include <stdexcept>
int dep(int x) {
  PORK_POST(int r, r > 0);
  if (x == 7) throw std::invalid_argument("seven");
  return x;
}
int relying(int x) {
  try { return dep(x); } catch (const std::invalid_argument&) { return 1; }
}
"""
corpus = Path(__file__).resolve().parents[1] / "corpus" / "1434_silver_caught_callee_throw.cpp"
racers = ["minisat,minisat-raw"] + (["minisat,esbmc-cpp-native"] if shutil.which("esbmc") else [])


def verdicts_of(source, extra, report):
    args = [pork, "--silver", "--silver-jobs=2", "--silver-hunt=0", "--silver-eva=false",
            "--silver-fuzz-reach=false", "--no-silver-cache", "--color=never", "--verdicts-out=" + str(report),
            *extra, str(source), "--", "-std=c++23", "-I" + str(include)]
    run = subprocess.run(args, text=True, capture_output=True, timeout=300, check=True)
    rows = [json.loads(line) for line in report.read_text().splitlines()]
    events = [r for r in rows if "event" in r]
    finals = {r["name"]: r for r in rows if "event" not in r}
    return run.stdout, events, finals


with tempfile.TemporaryDirectory() as work:
    d = Path(work)
    (d / "caught.cpp").write_text(SOURCE)
    (d / "dep.cpp").write_text(DEPENDENCY)
    cases = [(d / "caught.cpp", list(EXPECTED)), (d / "dep.cpp", ["relying"]),
             (corpus, ["catch_all", "catch_base_deep", "catch_other_type", "also_unguarded",
                       "caught_noexcept_callee", "caught_noexcept_between"])]
    for source, callers in cases:
        _, _, ordinary = verdicts_of(source, [], d / "ordinary.jsonl")
        for race in racers:
            for chosen in ([], [f"--silver-function={c}" for c in callers]):
                where = f"{source.name} racers={race}{' filtered' if chosen else ''}"
                stdout, events, finals = verdicts_of(source, ["--silver-racers=" + race, *chosen],
                                                     d / "race.jsonl")
                names = [e["name"] for e in events]
                if len(names) != len(set(names)):
                    failures.append(f"{where}: repeated events {names}")
                byName = {e["name"]: e["result"] for e in events}
                for name in callers:
                    if finals[name]["verdict"] != ordinary[name]["verdict"]:
                        failures.append(f"{where} {name}: verdict {finals[name]['verdict']!r}, "
                                        f"ordinary {ordinary[name]['verdict']!r}")
                    if f": {name}: {finals[name]['verdict']}" not in stdout:
                        failures.append(f"{where} {name}: the text report differs from the JSON verdict")
                    caught = "(not supported yet)" in finals[name]["verdict"]
                    if caught and (byName.get(name) != "no answer" or finals[name]["findings"]):
                        failures.append(f"{where} {name}: caught only, event {byName.get(name)!r}, "
                                        f"findings {finals[name]['findings']}")
                    if not caught and "(error)" in finals[name]["verdict"] and byName.get(name) != "error":
                        failures.append(f"{where} {name}: an error, event {byName.get(name)!r}")
                if source.name == "dep.cpp" and byName.get("relying") != "error":
                    failures.append(f"{where}: a failed dependency did not decide relying: {byName}")
if failures:
    sys.exit("\n".join(failures))
print(f"caught throw events: {len(provers)} provers, cold, warm and the callers alone; "
      f"racers {', '.join(racers)}, whole and filtered")
