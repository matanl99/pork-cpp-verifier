#!/usr/bin/env python3
"""PORK_BRIEF=1 keeps failures and a timed summary. Explicit listings stay complete.

Körningsorakel för korpusen (P-e i docs/stone_model.md).

Ett korpusfall med körningar (`#ifdef PORK_RUN`, include/pork/run.hpp)
kompileras med -DPORK_RUN i två lägen och varje körning körs för sig:

    asan  -fsanitize=address,undefined -D_GLIBCXX_DEBUG -D_GLIBCXX_ASSERTIONS
    msan  -fsanitize=memory (bara fall utan std-headers: libstdc++ är inte
          instrumenterad och ger falska larm)
    tsan  -fsanitize=thread (bara fall som startar trådar: <thread>, <future>
          ...; inte <execution>, se uses_threads). Ett datarace är bara synligt när det händer, så
          varje körning görs tre gånger; ett larm i någon av dem räcker.

En körning prövar en funktion: körningens namn utan `#n` (en andra körning
av samma funktion), `namn@rad` när flera funktioner har samma namn
(överlagringar, raden där pork rapporterar funktionen). Ett namn som passar
flera funktioner är ett fel: en underkänd överlagring får inte dölja ett hål
i en godkänd. Domen kommer från pork med fallets egna argument (trust,
summaries, pork-args):

    HOLE      pork: stone/silver, körningen larmar      (fäller testet)
    caught    pork: not-stone, körningen larmar
    quiet     pork: not-stone, körningen larmar inte   (inget bevis åt något håll;
              fäller aldrig testet, `--list` visar dem)
    ok        pork: stone/silver, körningen är tyst

En Stone-dom som antar en strikt svag ordning ("strict weak order")
lämnar ordningen åt Silver, som ett index: ett larm där är caught.
Samma sak för ett förvillkor i domen ("precondition views::iota(a, b) with
a <= b"; "precondition operator<<(sys_time) ...").

I ett fall med `// pork-args: --silver` godkänns bara `silver`: en funktion som
är "stone: not silver" (t.ex. för ett indexfel) och vars körning larmar är
caught, inte HOLE. Stone-hål prövas i filerna utan `--silver`.

Ett namn som pork inte rapporterar fäller också testet (felstavat fall), liksom
ett program som inte går att lista (kraschar) eller inte har några körningar.

    check_runtime.py PORK CORPUS [--jobs N] [--summaries FIL] [--list]

--jobs: fall parallellt (standard: halva antalet kärnor).

--summaries ersätter fallens sammanfattningar (självtestet: en felaktig rad
ska ge HOLE).
"""

import os
import re
import shutil
import subprocess
import sys
import tempfile
import time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parent))
from check_corpus import OUTPUT, case_files, extra_args, stone_command, summaries_file, trust_file  # noqa: E402
import pork_cache  # noqa: E402

INCLUDE = Path(__file__).resolve().parent.parent / "include"
MODES = {
    "asan": ["-O0", "-fsanitize=address,undefined", "-fno-sanitize-recover=all", "-D_GLIBCXX_DEBUG",
             "-D_GLIBCXX_ASSERTIONS"],
    "msan": ["-O0", "-fsanitize=memory", "-fsanitize-memory-track-origins"],  # -O1 gör grenar till val
    # -O0: with -O1 the compiler may keep a value read through a pointer in
    # a register instead of reading it again, and a race through a shared
    # object shows no access for TSan to report.
    "tsan": ["-O0", "-fsanitize=thread"],
}
TSAN_RUNS = 3
# TSan needs a fixed memory layout: with many random bits of mmap
# (vm.mmap_rnd_bits) it may stop with "unexpected memory mapping".
NO_ASLR = ["setarch", "-R"] if shutil.which("setarch") else []
ENV = dict(os.environ, ASAN_OPTIONS="detect_leaks=0", UBSAN_OPTIONS="print_stacktrace=1")


# SLV-89: the tests run pork's default level (quick: search pass, Eva and random
# reachability runs where their tools are found, the prover for 10 s), as a user
# does. A case that needs more sets its own limits in pork-args.
SILVER_LEVEL = []


def with_silver_level(args):
    """args med SILVER_LEVEL tillagt när --silver finns och fallet inte sätter en gräns själv."""
    own_limits = ("--silver-effort", "--silver-timeout", "--silver-eva", "--silver-fuzz-reach")
    own = any(a.startswith(own_limits) for a in args)
    return [*args, *SILVER_LEVEL] if "--silver" in args and not own else list(args)


def verdicts(pork, case, files, summaries):
    sm = ["--summaries", summaries] if summaries else summaries_file(case)
    args = extra_args(files)
    # Bronze är Stone med ett flöde: dess körningar prövas som Stones.
    passing = ("silver",) if "--silver" in args else ("stone", "bronze", "silver")
    if "--silver" in args:
        proc = subprocess.run([pork, "--no-config", *with_silver_level(args), *trust_file(case), *sm, *map(str, files), "--",
                               "-std=c++23", f"-I{INCLUDE}"], capture_output=True, text=True)
    else:  # the corpus test's own command: the pass is shared (pork_cache)
        proc = pork_cache.run(stone_command(pork, case, files, args, summaries))
    out = {}  # namn -> [(rad, stone)]
    for line in proc.stdout.splitlines():
        if m := OUTPUT.match(line):
            # a Stone verdict that assumes a strict weak order leaves the
            # order to Silver, as an index: an alarm there is Silver's
            # (and an equivalence relation, STN-177, is assumed the same way).
            # the same for a precondition of a view (views::iota(a, b)
            # with a <= b, views::take(n) with n >= 0), and any other
            # precondition in the verdict (sys_time output).
            ok = m.group(5) in passing and not (m.group(5) != "silver" and
                                                ("strict weak order" in line or "equivalence relation" in line or
                                                 "precondition " in line))
            out.setdefault(m.group(4), []).append((int(m.group(2)), ok))
    return out


def resolve(ver, name):
    """Domen för körningen `name` (namn, namn@rad, ...#n): (stone, fel)."""
    fn = name.split("#")[0]
    fn, _, line = fn.partition("@")
    found = ver.get(fn, [])
    if line:
        found = [f for f in found if f[0] == int(line)]
    if not found:
        return None, f"pork reports no function '{name.split('#')[0]}'"
    if len({f[0] for f in found}) > 1:
        lines = ", ".join(str(f[0]) for f in sorted(set(found)))
        return None, f"'{fn}' names functions on lines {lines}: use {fn}@<line>"
    # Samma rad: instanser av en mall. Stone bara om alla är det.
    return all(f[1] for f in found), None


def uses_std(files):
    # <cstring> är glibc:s string.h med using-deklarationer: ingen libstdc++-kod
    # som MSan skulle larma falskt på (STN-17, memset).
    return any(re.search(r"#\s*include\s*<(?!pork/|cstring>)", f.read_text()) for f in files)


def uses_threads(files):
    # Not <execution>: libstdc++ runs a parallel algorithm on TBB, whose
    # synchronization TSan does not see unless TBB is built with it; every
    # run warns, also a correct one.
    return any(re.search(r"#\s*include\s*<(thread|future|mutex|shared_mutex|atomic|stop_token|"
                         r"condition_variable|latch|barrier|semaphore)>", f.read_text()) for f in files)


def build(files, mode, exe):
    proc = subprocess.run(["clang++", "-std=c++23", "-g", "-w", "-DPORK_RUN", f"-I{INCLUDE}", *MODES[mode],
                           *map(str, files), "-o", exe], capture_output=True, text=True)
    return proc.returncode == 0, proc.stderr


def run(exe, name, mode="asan"):
    if mode == "tsan":
        for _ in range(TSAN_RUNS):
            alarm, what = run_once([*NO_ASLR, exe], name)
            if alarm:
                return alarm, what
        return False, ""
    return run_once([exe], name)


def run_once(cmd, name):
    try:
        p = subprocess.run([*cmd, name], capture_output=True, text=True, timeout=10, env=ENV)
    except subprocess.TimeoutExpired:
        return True, "timeout"
    err = p.stderr
    alarm = p.returncode != 0 or "runtime error" in err or "Sanitizer" in err or "Error:" in err
    first = next((l for l in err.splitlines() if "ERROR" in l or "WARNING" in l or "runtime error" in l
                  or "Error:" in l), f"exit {p.returncode}")
    return alarm, first.strip()


def judge(pork, case, summaries, tmp, listing):
    """Ett fall: domar, bygge och körningar. Ger (rader, antal, fel); main
    skriver ut raderna i fallens ordning, så utdatan beror inte på --jobs."""
    lines, counts, errors = [], {"HOLE": 0, "caught": 0, "quiet": 0, "ok": 0}, 0
    files = case_files(case)
    ver = verdicts(pork, case, files, summaries)
    modes = ["asan"] + ([] if uses_std(files) else ["msan"]) + (["tsan"] if uses_threads(files) else [])
    for mode in modes:
        exe = str(Path(tmp) / f"{case.stem}.{mode}")
        ok, err = build(files, mode, exe)
        if not ok:
            lines.append(f"ERROR {case.name} [{mode}]: does not compile\n{err[:2000]}")
            errors += 1
            continue
        listing_proc = subprocess.run([*(NO_ASLR if mode == "tsan" else []), exe], capture_output=True, text=True, env=ENV)
        names = listing_proc.stdout.split()
        if listing_proc.returncode != 0 or not names:
            lines.append(f"ERROR {case.name} [{mode}]: listing the runs failed (exit {listing_proc.returncode}, "
                         f"{len(names)} runs)\n{listing_proc.stderr[:2000]}")
            errors += 1
            continue
        for name in names:
            alarm, what = run(exe, name, mode)
            stone, err = resolve(ver, name)
            if err:
                lines.append(f"ERROR {case.name} [{mode}] {name}: {err}")
                errors += 1
                continue
            kind = ("HOLE" if alarm else "ok") if stone else ("caught" if alarm else "quiet")
            counts[kind] += 1
            if kind == "HOLE" or listing:
                lines.append(f"{kind} {case.name} [{mode}] {name}" + (f": {what}" if alarm else ""))
    return lines, counts, errors


def main():
    start = time.monotonic()
    brief = os.environ.get("PORK_BRIEF") == "1"
    args = sys.argv[1:]
    # Fallen körs parallellt (domar, bygge med ASan/MSan, körningar); inget av
    # det kör en bevisare, och en process tar som mest ett par hundra MB.
    jobs, summaries, listing = max(1, (os.cpu_count() or 2) // 2), None, "--list" in args
    args = [a for a in args if a != "--list"]
    if "--jobs" in args:
        i = args.index("--jobs"); jobs = int(args[i + 1]); del args[i:i + 2]
    if "--summaries" in args:
        i = args.index("--summaries"); summaries = args[i + 1]; del args[i:i + 2]
    pork, corpus = args[0], Path(args[1])
    cases = [c for c in sorted(corpus.iterdir()) if (fs := case_files(c)) and
             any("PORK_RUN" in f.read_text() for f in fs)]
    counts = {"HOLE": 0, "caught": 0, "quiet": 0, "ok": 0}
    errors = 0
    with tempfile.TemporaryDirectory() as tmp, ThreadPoolExecutor(jobs) as pool:
        for lines, c, e in pool.map(lambda case: judge(pork, case, summaries, tmp, listing), cases):
            for line in lines:
                print(line)
            for k, v in c.items():
                counts[k] += v
            errors += e
    summary = (f"runtime oracle: {len(cases)} cases, " + ", ".join(f"{k} {v}" for k, v in counts.items()))
    # --list is also input to generator reports. Keep that protocol intact.
    if brief and not listing:
        summary += f", {errors} errors in {time.monotonic()-start:.2f}s"
    print(summary)
    return 1 if counts["HOLE"] or errors else 0


if __name__ == "__main__":
    sys.exit(main())
