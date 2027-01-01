#!/usr/bin/env python3
"""PORK_BRIEF=1 keeps failures and a timed summary. Explicit listings stay complete.

Acceptanstest: kör pork över corpus/ och jämför mot förväntningar i källan.

Varje funktion i korpusen ska ha en kommentar på raden ovanför sitt namn:

    // expect: stone
    // expect: not-stone
    // expect: not-stone: <delsträng som ska finnas i orsaken>

Flera besked på samma rad (template-instanser) anges med staplade
förväntningar som namnger funktionen:

    // expect: identity<int>: stone
    // expect: identity<Holder>: not-stone: <orsak>
    template <typename T> T identity(T x) { return x; }

En förväntning utan namn gäller alla funktioner på raden.

En förväntning för en viss bevisare ersätter den vanliga när korpusen körs
med den (`--silver-prover=esbmc`), för de fall där bevisarna hittar samma
fel men beskriver det olika:

    // expect: stone: not silver: floating-point division by zero
    // expect[esbmc]: stone: not silver: NaN on division

    // expect: stone                     inga antaganden tillåts
    // expect: stone: assuming <...>     delsträng av antagandelistan
                                      (the corpus runs with --assumptions=full; a
                                      list in the order of a run without the flag,
                                      other kinds before names, matches too)
    // expect: trusted                   pork::trusted, kroppen analyseras inte
    // expect: silver[: assuming <...>]  bevisat fri från körtidsfel (--silver)
    // expect: gold, expect: diamond     med --gold eller --diamond; en relation
                                      som inte håller: `expect: stone: not silver
                                      (error): PORK_EQUIVALENT: different observable results`
    // expect: stone: not silver: <...>  Stone, men inte bevisat Silver
    // expect-violation[: namn]          pork::stone- eller PORK_DEPENDS-krav som bryts (error, exit 1);
                                      för ett krav utanför en funktionskropp: raden före kravet
    // expect-warning: <meddelande>      varning på raden under (BRZ-7, t.ex. "the condition has no effect"; SLV-70);
                                      också inuti en funktionskropp
    // expect-allocates: <substring>     the line `  allocates: ...` under the function on the next line
                                      (--allocation, STN-270); `nothing` is the whole answer
    // expect-heap: <substring>          the line `  heap ...` under the function on the next line
                                      (--heap, SLV-261); expect-heap[esbmc]: for that prover instead
    // expect-note: <delsträng>          porks not (en hjälppost, `note: ... [HLP-…]` på stderr) på raden under;
                                      en not som inget expect-note väntar fäller fallet

Kontrakt för betrodda funktioner (Silver): `NN_namn.contracts.c` bredvid fallet
(`contracts.c` i en katalog), skickas som `--contracts`.

Stack bound (SLV-250 to SLV-253): a directory `NN_name.frames/` (`frames/` in a
case directory) with .su files is passed as `--stack-usage`, and
`NN_name.stack.txt` (`stack.txt`) as `--stack-summary`. Then every stack line
under a verdict needs `// expect-stack: <substring>` on a line above the
function (as expect-note), and each such line needs its stack line; each
`  thread at` line below it needs an `// expect-thread: <substring>`, in
order.

Standard: C++23 (C: c17), eller `// std: c++20` någonstans i filen (för regler
som beror på språkläget, t.ex. P2718).

Extra argument till pork: `// pork-args: --silver` någonstans i filen. Fall
med --silver hoppas över (SKIP) om bevisaren inte finns på PATH, fall med
--silver-conflicts om bevisaren inte är cbmc eller cadical saknas.
`--gold`, `--diamond` och `--all` räknas också som Silver-fall.

Argument efter korpuskatalogen läggs till i Silver-fallen, t.ex.
`--silver-prover=esbmc` för att köra samma spec med ESBMC. Då körs bara
Silver-fallen.

`--part=plain` kör bara fallen utan --silver, `--part=silver` bara fallen med
(ctest `corpus` och `corpus_silver`). Silver-fallen tar nästan all tid;
`ctest -LE silver` hoppar över dem när Silver inte är berört.

Single cases: `--only` followed by case paths (files or case directories,
as tools/corpus_for.py prints them; a name is looked up in the corpus) runs
just those, with their trust, summaries and contracts files as in a whole
run:

    check_corpus.py build/release/pork corpus --part=plain --only corpus/1037_trusted_field.cpp

`--jobs=N` (or PORK_CORPUS_JOBS) caps the cases without Silver that run at
once; the default is half the cores.

`--silver-cases=N` (or the environment variable PORK_SILVER_CASES) runs N
Silver cases at a time, each in its own memory cap; the default is one at a
time. Each pork run already proves several functions in parallel, about
three cores on average, so N = 3 suits a machine with 24 cores and 31 GB
that nothing else uses (tests/full_round.sh picks N). The output keeps the
corpus order.

Trust-fil: `<fall>.trust` bredvid en fil, eller `trust.txt` i en katalog.
Sammanfattningar (lånemodellen): `<fall>.summaries` bredvid en fil, eller
`summaries.txt` i en katalog, skickas som `--summaries` (ersätter rader i std.txt).

Ett fall är antingen en .cpp- eller .c-fil (C: -std=c17) eller en katalog (alla i den körs i
samma pork-anrop, för analys över flera översättningsenheter). I en katalog läses
förväntningar också i .hpp/.h (funktioner definierade i en header).

Testet fallerar om
  - en förväntning saknar motsvarande rad i utdata,
  - pork rapporterar en funktion som saknar förväntning,
  - beskedet eller orsaken inte stämmer,
  - förväntade och faktiska kravbrott eller varningar (stderr) skiljer sig,
  - exit-koden inte är 1 när kravbrott förväntas, annars 0.
"""

import os
import re
import shutil
import subprocess
from functools import cache
from concurrent.futures import ThreadPoolExecutor
from dataclasses import dataclass, field
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import pork_cache  # noqa: E402

EXPECT = re.compile(
    r"//\s*expect(?:\[(\w+)\])?:\s*(?:(?!(?:diamond|gold|silver|bronze|stone|not-stone|trusted)\b)(.+?):\s+)?(diamond|gold|silver|bronze|stone|not-stone|trusted)(?::\s*(.+?))?\s*$")
EXPECT_VIOLATION = re.compile(r"//\s*expect-violation(?::\s*(\S+))?\s*$")
EXPECT_WARNING = re.compile(r"//\s*expect-warning:\s*(.+?)\s*$")
EXPECT_NOTE = re.compile(r"//\s*expect-note:\s*(.+?)\s*$")
EXPECT_STACK = re.compile(r"//\s*expect-stack:\s*(.+?)\s*$")
EXPECT_THREAD = re.compile(r"//\s*expect-thread:\s*(.+?)\s*$")
EXPECT_ALLOCATES = re.compile(r"//\s*expect-allocates:\s*(.+?)\s*$")
EXPECT_HEAP = re.compile(r"//\s*expect-heap(?:\[(\w+)\])?:\s*(.+?)\s*$")
# Ett fel som stoppar körningen (STN-173: en trust-rad som typen bryter mot):
# pork slutar med 2 och skriver `fil:rad:kol: error: ...` för raden under.
EXPECT_ERROR = re.compile(r"//\s*expect-error:\s*(.+?)\s*$")
ERROR = re.compile(r"^(.*):(\d+):(\d+): error: (.+?)$")
# porks egna varningar (BRZ-7, SLV-70); clangs slutar med [-W...] och räknas inte.
WARNING = re.compile(r"^(.*):(\d+):(\d+): warning: (.+?)$")
# pork's own notes name a help entry; clang's notes (after its diagnostics) do not
NOTE = re.compile(r"^(.*):(\d+):(\d+): note: (.+ \[HLP-[A-Z0-9-]+\])$")
CLANG_WARNING = re.compile(r"\[-W[^\]]*\]$")
# Share the definition with the cache, which keeps no prover's answers.
proves = pork_cache.proves


# Sammanfattningen sist på stdout (`pork: 4 functions: 1 silver, 3 stone`).
SUMMARY = re.compile(r"^pork: (\d+) functions?: (.*)$")
# A verdict may carry a note in parentheses (SLV-119: "silver (no answer
# with inputs of up to 32 elements, above --vector-bound)").
NOT_SILVER_KIND = re.compile(r"not silver \((?:error|contradiction|model limit|no answer|not supported yet|outside Silver|not supported|callee)\): ")
OUTPUT = re.compile(r"^(.*):(\d+):(\d+): (.+?): (diamond|gold|silver|bronze|stone|not-stone|trusted)(?: \((?:[^()]|\([^()]*\))*\))?(?:: (.*))?$")
PORK_ARGS = re.compile(r"//\s*pork-args:\s*(.+?)\s*$")
STD = re.compile(r"//\s*std:\s*(c\+\+\d\d)\s*$")
RULES = re.compile(r"//\s*rules:\s*(.+?)\s*$")
LOANS = re.compile(r"//\s*loans:\s*(ok|rejected)(?::\s*(.+?))?\s*$")  # tests/check_loans.py
# En rubrik har två blanksteg efter id:t; en brödtextrad som börjar med ett id
# (radbrytning mitt i en mening) är ingen rubrik.
RULE_ID = re.compile(r"^((?:STN|SLV|BRZ|DIA|GLD|SHD)-\d+)\s{2,}(\S.*)$")
VIOLATION = re.compile(r"^(.*):(\d+):(\d+): error: (?:'(.+?)' (?:is marked pork::stone|is marked PORK_NO_ALLOC|does not meet PORK_DEPENDS)"
                       r"|PORK_DEPENDS in .+ (?:is outside a function body|must come before all other statements))")


def error_expectations(files):
    """(fil, rad, text) för varje `// expect-error:`; raden är den första
    raden under som inte själv är en förväntan."""
    out = set()
    for f in files:
        pending = []
        for n, line in enumerate(f.read_text().splitlines(), start=1):
            if m := EXPECT_ERROR.search(line):
                pending.append(m.group(1))
                continue
            if line.strip().startswith("//"):
                continue
            for p in pending:
                out.add((f.resolve(), n, p))
            pending = []
    return out


def stack_expectations(files):
    """(file, line) -> substring for `// expect-stack:` (the line below, as
    expect-note): the stack line under the verdict there (SLV-253)."""
    out = {}
    for f in files:
        pending = None
        for n, line in enumerate(f.read_text().splitlines(), start=1):
            if m := EXPECT_STACK.search(line):
                pending = m.group(1)
                continue
            if pending is not None and not line.strip().startswith("//"):
                out[(f.resolve(), n)] = pending
                pending = None
    return out


def heap_expectations(files, prover="cbmc"):
    """(file, line) -> substring of `// expect-heap:` (above the function, as
    expect-stack): the heap line under the verdict there (SLV-261).
    `// expect-heap[esbmc]:` replaces it for that prover: a search whose
    prover gives no peak in its trace doubles b (SLV-260) and may stop at
    another bound."""
    out = {}
    for f in files:
        pending, chosen = None, None
        for n, line in enumerate(f.read_text().splitlines(), start=1):
            if m := EXPECT_HEAP.search(line):
                if m.group(1) is None and pending is None:
                    pending = m.group(2)
                elif m.group(1) == prover:
                    chosen = m.group(2)
                continue
            if (pending is not None or chosen is not None) and not line.strip().startswith("//"):
                want = chosen if chosen is not None else pending
                if want is not None:
                    out[(f.resolve(), n)] = want
                pending, chosen = None, None
    return out


def thread_expectations(files):
    """(file, line) -> [substring] for `// expect-thread:` lines (above the
    function, in order): the `  thread at` lines under its verdict
    (SLV-257)."""
    out = {}
    for f in files:
        pending = []
        for n, line in enumerate(f.read_text().splitlines(), start=1):
            if m := EXPECT_THREAD.search(line):
                pending.append(m.group(1))
                continue
            if pending and not line.strip().startswith("//"):
                out[(f.resolve(), n)] = pending
                pending = []
    return out


def note_expectations(files):
    """(fil, rad) -> [delsträng] för `// expect-note:` (raden under, som
    expect-warning)."""
    out = {}
    for f in files:
        pending = []
        for n, line in enumerate(f.read_text().splitlines(), start=1):
            if m := EXPECT_NOTE.search(line):
                pending.append(m.group(1))
                continue
            if pending and not line.strip().startswith("//"):
                out.setdefault((f.resolve(), n), []).extend(pending)
                pending = []
    return out


def allocation_expectations(files):
    """(file, line) -> substring of `// expect-allocates:` (STN-270): the
    `  allocates: ...` line under the verdict of the function on the line
    below (as expect-note). `nothing` is the whole answer."""
    out = {}
    for f in files:
        pending = None
        for n, line in enumerate(f.read_text().splitlines(), start=1):
            if m := EXPECT_ALLOCATES.search(line):
                pending = m.group(1)
                continue
            if pending is not None and not line.strip().startswith("//"):
                out[(f.resolve(), n)] = pending
                pending = None
    return out


def expectations(files, prover="cbmc"):
    """Returnerar (exp, violations, warnings).
    exp: (fil, rad, namn eller None) -> (besked, detalj).
    violations: mängd av (fil, rad, namn eller None).
    warnings: mängd av (fil, rad, meddelande).
    Raden är den första raden under förväntningarna som inte själv är en."""
    exp, violations, warnings = {}, set(), set()
    for f in files:
        pending, pending_v, pending_w = [], [], []
        for n, line in enumerate(f.read_text().splitlines(), start=1):
            if m := EXPECT.search(line):
                pending.append(m)
                continue
            if m := EXPECT_VIOLATION.search(line):
                pending_v.append(m)
                continue
            if m := EXPECT_WARNING.search(line):
                pending_w.append(m)
                continue
            if EXPECT_ALLOCATES.search(line):
                continue  # allocation_expectations
            if EXPECT_HEAP.search(line):
                continue  # heap_expectations
            if LOANS.search(line):
                continue  # lånemodellens förväntan, se check_loans.py
            # vanliga förväntningar först, så att den för bevisaren skriver över
            for p in sorted(pending, key=lambda p: p.group(1) is not None):
                if p.group(1) not in (None, prover):
                    continue
                exp[(f.resolve(), n, p.group(2))] = (p.group(3), p.group(4))
            for p in pending_v:
                violations.add((f.resolve(), n, p.group(1)))
            for p in pending_w:
                warnings.add((f.resolve(), n, p.group(1)))
            pending, pending_v, pending_w = [], [], []
    return exp, violations, warnings


MARK = re.compile(r"\s*\[(allows|rejects|test:[^\]]*)\]")


@dataclass
class Rule:
    title: str
    polarity: str = "both"  # allows: kräver godkänt fall, rejects: underkänt, both: båda
    tests: list = field(default_factory=list)  # tester utanför korpusen (GoogleTest Svit.Namn, ctest-namn)


def load_rules(spec):
    """Regelkatalogen i spec/*.txt: ID -> Rule. Rubrikraden kan sluta med
    `[allows]`/`[rejects]` och `[test: A.B, ctest_namn]`. Borttagna regler har
    rubriken "(removed)". Returnerar (regler, fel): samma id två gånger och en
    okänd tagg sist i rubriken (`[accepts]`) är fel."""
    rules, errors = {}, []
    for f in sorted(spec.glob("*.txt")):
        for n, line in enumerate(f.read_text().splitlines(), start=1):
            if m := RULE_ID.match(line):
                if m.group(1) in rules:
                    errors.append(f"{f.name}:{n}: {m.group(1)} has a second heading")
                rule = Rule(MARK.sub("", m.group(2)).strip())
                if tag := re.search(r"\[[^\]]*\]$", rule.title):
                    errors.append(f"{f.name}:{n}: {m.group(1)}: unknown tag {tag.group(0)}")
                for mark in MARK.findall(m.group(2)):
                    if mark.startswith("test:"):
                        rule.tests += [t.strip() for t in mark[5:].split(",") if t.strip()]
                    else:
                        rule.polarity = mark
                rules[m.group(1)] = rule
    return rules, errors


def known_tests(repo):
    """GoogleTest-namn (Svit.Namn) under tests/ och ctest-namn i CMakeLists.txt."""
    names = set()
    for f in (repo / "tests").rglob("*.cpp"):
        names |= {f"{a}.{b}" for a, b in re.findall(r"^TEST(?:_F)?\((\w+),\s*(\w+)\)", f.read_text(), re.M)}
    names |= set(re.findall(r"add_test\(NAME\s+(\w+)", (repo / "CMakeLists.txt").read_text()))
    return names


def rule_tags(files):
    """Fallen och deras regler: lista av (fil, rad, regler, besked, detalj).
    `// rules: A, B` gäller förväntningarna i samma kommentarsblock, ovanför
    nästa rad som inte är en kommentar (funktionen)."""
    cases = []
    for f in files:
        rules, expects = [], []
        for n, line in enumerate(f.read_text().splitlines(), start=1):
            stripped = line.strip()
            if m := RULES.search(line):
                rules += [r.strip() for r in m.group(1).split(",") if r.strip()]
                continue
            if m := EXPECT.search(line):
                expects.append(m)
                continue
            if stripped.startswith("//"):
                continue
            for e in expects:
                cases.append((f, n, list(rules), e.group(3), e.group(4) or "", e.group(1)))
            rules, expects = [], []
    return cases


def check_rules(corpus, spec):
    """--rules: omärkta fall och okända/borttagna regel-ID:n är fel; skriver täckningen."""
    start = time.monotonic()
    brief = os.environ.get("PORK_BRIEF") == "1"
    rules, errors = load_rules(spec)
    untagged = 0
    cover = {r: [0, 0, set()] for r in rules}  # godtas, underkänns, filer
    for case in sorted(corpus.iterdir()):
        files = case_files(case)
        if not files:
            continue
        for f, n, tags, verdict, detail, prover in rule_tags([*files, *header_files(case)]):
            if prover is not None:
                continue  # expect[esbmc]: samma fall som den vanliga raden
            if not tags:
                untagged += 1
                errors.append(f"{f.name}:{n}: case has no // rules: line")
            for t in tags:
                if t not in rules:
                    errors.append(f"{f.name}:{n}: unknown rule {t}")
                    continue
                if rules[t].title == "(removed)":
                    errors.append(f"{f.name}:{n}: removed rule {t}")
                    continue
                # Stone-regel: godtas = allt utom not-stone. Silver-regel: godtas = silver eller
                # högre. Bronze-regel: godtas = bronze eller högre (kraven håller).
                # Gold-regel: godtas = gold eller diamond. Diamond-regel: godtas = diamond.
                ok = (verdict == "diamond" if t.startswith("DIA") else
                      verdict in ("gold", "diamond") if t.startswith("GLD") else
                      verdict in ("silver", "gold", "diamond") if t.startswith("SLV") else
                      verdict in ("bronze", "silver", "gold", "diamond") if t.startswith("BRZ") else
                      verdict != "not-stone")
                cover[t][0 if ok else 1] += 1
                cover[t][2].add(case.name)
    tests = known_tests(spec.parent)
    for r, rule in rules.items():
        for t in rule.tests:
            if t not in tests:
                errors.append(f"{r}: unknown test {t}")
    for r, (ok, bad, where) in cover.items():
        rule = rules[r]
        if rule.title == "(removed)":
            continue
        missing = []
        if rule.polarity in ("both", "allows") and not ok:
            missing.append("accepted")
        if rule.polarity in ("both", "rejects") and not bad:
            missing.append("rejected")
        if rule.tests:
            flag = ""  # testerna utanför korpusen täcker det som saknas här
        elif not ok and not bad:
            flag = "  <- untested"
        else:
            flag = "".join(f"  <- no {m} case" for m in missing)
        pol = {"both": "", "allows": "+", "rejects": "-"}[rule.polarity]
        extra = f"  [+{len(rule.tests)} test]" if rule.tests else ""
        if not brief:
            print(f"{r:7}{pol:1} {ok:3} ok {bad:3} rejected  {rule.title[:48]:48}{extra}{flag}")
    if not brief:
        print(f"untagged cases: {untagged}")
    for e in errors:
        print(f"ERROR {e}")
    if brief:
        print(f"rules: {len(rules)} rules, {untagged} untagged, {len(errors)} errors in {time.monotonic()-start:.2f}s")
    return 1 if errors else 0


STD_TRUST = re.compile(r"//\s*std-trust:\s*builtin\s*$", re.M)


def builtin_std_trust(case):
    """Fallet använder den inbyggda std-trust (`// std-trust: builtin` i en fil)."""
    files = sorted(case.glob("*.cpp")) if case.is_dir() else [case]
    return any(STD_TRUST.search(f.read_text(errors="replace")) for f in files if f.is_file())


def trust_file(case):
    """Fallet prövar bara det det självt säger: utan den inbyggda std-trust,
    med `<fall>.trust` (eller `trust.txt`) om den finns."""
    t = case / "trust.txt" if case.is_dir() else case.with_suffix(".trust")
    std = [] if builtin_std_trust(case) else ["--no-std-trust"]
    return [*std, *(["--trust", str(t)] if t.exists() else [])]


def summaries_file(case):
    s = case / "summaries.txt" if case.is_dir() else case.with_suffix(".summaries")
    return ["--summaries", str(s)] if s.exists() else []


def stack_files(case):
    """--stack-usage and --stack-summary for a case with frames (SLV-250)."""
    d = case / "frames" if case.is_dir() else case.with_suffix(".frames")
    s = case / "stack.txt" if case.is_dir() else case.with_suffix(".stack.txt")
    out = ["--stack-usage", str(d)] if d.is_dir() else []
    return out + (["--stack-summary", str(s)] if s.exists() else [])


def contracts_file(case):
    c = case / "contracts.c" if case.is_dir() else case.with_suffix(".contracts.c")
    return ["--contracts", str(c)] if c.exists() else []


def extra_args(files):
    args = []
    for f in files:
        for line in f.read_text().splitlines():
            if m := PORK_ARGS.search(line):
                args += m.group(1).split()
    return args


def std_flag(files):
    """-std för fallet: c17 för C, annars `// std: ...` eller c++23."""
    if all(f.suffix == ".c" for f in files):
        return "-std=c17"
    for f in files:
        for line in f.read_text().splitlines():
            if m := STD.search(line):
                return f"-std={m.group(1)}"
    return "-std=c++23"


def is_case_file(f):
    """Ett fall i C++ (.cpp) eller C (.c, men inte NN.contracts.c)."""
    return f.suffix == ".cpp" or (f.suffix == ".c" and not f.name.endswith(".contracts.c"))


def case_files(case):
    if case.is_dir():
        return sorted(f for f in case.iterdir() if is_case_file(f) and f.name != "contracts.c")
    return [case] if is_case_file(case) else []


def header_files(case):
    """Headers i ett katalogfall: kompileras inte själva, men funktioner som
    definieras i dem rapporteras på deras rader, så förväntningarna kan stå där."""
    return sorted(f for f in case.iterdir() if f.suffix in (".hpp", ".h")) if case.is_dir() else []


@cache
def memory_cap():
    """Minnestak för bevisaren (cbmc/esbmc): utan det dödar oomd terminalen.
    systemd-run --user kräver en användarsession, som saknas i containrar och CI;
    då körs bevisaren utan tak."""
    cap = ["systemd-run", "--user", "--scope", "-q", "-p", "MemoryMax=8G", "-p", "MemorySwapMax=0"]
    if shutil.which("systemd-run") is None:
        return []
    probe = subprocess.run([*cap[:4], "true"], capture_output=True)
    return cap if probe.returncode == 0 else []


# SLV-89: the tests run pork's default level (quick: search pass, Eva and random
# reachability runs where their tools are found, the prover for 10 s), as a user
# does. A case that needs more sets its own limits in pork-args.
SILVER_LEVEL = []


def with_silver_level(args):
    """args med SILVER_LEVEL tillagt när --silver finns och fallet inte sätter en gräns själv."""
    own_limits = ("--silver-effort", "--silver-timeout", "--silver-eva", "--silver-fuzz-reach")
    own = any(a.startswith(own_limits) for a in args)
    return [*args, *SILVER_LEVEL] if proves(args) and not own else list(args)


def stone_command(pork, case, files, extra, summaries=None):
    """The pork command for a case that the corpus tests share (pork_cache):
    the same command on the same inputs runs once. --assumptions=full: the
    expect lines name the assumptions as the trust files do
    (`std::vector::size`), so they can be looked up; the short form is tested
    in tests/check_short_output.py and AssumptionsTest."""
    include = Path(__file__).resolve().parent.parent / "include"
    sm = ["--summaries", summaries] if summaries else summaries_file(case)
    # Also isolate standalone runs. The flag is part of the shared cache key.
    return [str(pork), "--no-config", "--assumptions=full", *extra, *trust_file(case), *sm, *contracts_file(case),
            *stack_files(case),
            *map(str, files), "--", std_flag(files), f"-I{include}"]


ASSUMING = re.compile(r"assuming (.*?)(?=; |$)")


def split_list(text):
    """The entries of an assumption list, split at ", " outside <...>,
    (...) and quotes."""
    out, depth, quoted, start = [], 0, False, 0
    for i, c in enumerate(text):
        if c == "'":
            quoted = not quoted
        elif not quoted and c in "<(":
            depth += 1
        elif not quoted and c in ">)":
            depth -= 1
        elif not quoted and depth == 0 and text.startswith(", ", i):
            out.append(text[start:i])
            start = i + 2
    out.append(text[start:])
    return out


def is_name(entry):
    """A class or free function, as core/Assumptions.cpp isName: no space
    outside <...>, except after `operator`; a `type` line counts with them.
    A copy: it must follow isName and shortAssumptions, or a line pork never
    prints could pass (in_text_order)."""
    if entry.startswith("type "):
        return True
    # STN-258: a trusted function's declared claim after its name
    # (`Channel::send (reads its arguments, keeps no loan)`) stays a name.
    if entry.endswith(")") and " (" in entry:
        entry = entry[:entry.index(" (")]
    depth = 0
    for i, c in enumerate(entry):
        if c == "<":
            depth += 1
        elif c == ">":
            depth -= 1
        elif c == " " and depth == 0 and not entry[:i].endswith("operator"):
            return False
    return True


def in_text_order(detail):
    """The detail with each assumption list (the corpus runs with
    --assumptions=full, in alphabetical order) in the order a run without
    the flag prints it: other kinds of assumption first, then the names. An
    expect line copied from that run then matches as well."""
    def reorder(m):
        entries = split_list(m.group(1))
        return "assuming " + ", ".join([e for e in entries if not is_name(e)] + [e for e in entries if is_name(e)])
    return ASSUMING.sub(reorder, detail)


def run_case(pork, case, files, extra, prover):
    cmd = stone_command(pork, case, files, with_silver_level(extra))
    if proves(extra):
        cmd = [*memory_cap(), *cmd]
    proc = pork_cache.run(cmd)
    want_errors = error_expectations([*files, *header_files(case)])
    if want_errors:
        if proc.returncode != 2:
            return [f"pork exited {proc.returncode}, expected 2 (expect-error):\n{proc.stderr}"]
        errors, got = [], set()
        for line in proc.stderr.splitlines():
            if m := ERROR.match(line):
                where = (Path(m.group(1)).resolve(), int(m.group(2)))
                hit = [e for e in want_errors if (e[0], e[1]) == where and e[2] in m.group(4)]
                if not hit:
                    errors.append(f"unexpected error: {line}")
                got.update(hit)
        for e in want_errors - got:
            errors.append(f"no error at {e[0]}:{e[1]}: {e[2]}")
        return errors
    exp, violations, warnings = expectations([*files, *header_files(case)], prover)
    want_alloc = allocation_expectations([*files, *header_files(case)])
    seen_alloc = set()
    last_where = None
    want_rc = 1 if violations else 0
    if proc.returncode != want_rc:
        return [f"pork exited {proc.returncode}, expected {want_rc}:\n{proc.stderr}"]

    errors = []
    seen = set()
    want_stack = stack_expectations([*files, *header_files(case)])
    seen_stack = set()
    want_heap = heap_expectations([*files, *header_files(case)], prover)
    seen_heap = set()
    want_threads = {k: list(v) for k, v in thread_expectations([*files, *header_files(case)]).items()}
    last_where = None  # the verdict line above a stack line
    counted = {}  # domord -> antal domrader, mot sammanfattningen
    summary = None
    difference = False  # under a verdict whose reason is a PORK_EQUIVALENT difference
    relation = False  # under the `  equivalent to` line of a Diamond relation
    for line in proc.stdout.splitlines():
        # Sammanfattningen sist (`pork: 4 functions: 1 stone, 3 not-stone`):
        # ingen dom, men dess tal ska stämma med domraderna.
        if sm := SUMMARY.match(line):
            # `61 silver (40 of them only up to a size bound)`: the note is no level.
            levels = re.sub(r" \([^)]*\)", "", sm.group(2))
            # `0 not-stone` always stands there: a level with none is no count.
            summary = {w: int(n) for n, w in re.findall(r"(\d+) ([a-z-]+)", levels) if int(n) > 0}
            # stone counts bronze and silver too: stone, trusted and
            # not-stone are all the functions.
            if sum(summary.get(w, 0) for w in ("stone", "trusted", "not-stone")) != int(sm.group(1)):
                errors.append(f"summary does not add up: {line}")
            continue
        # SLV-150: what a function without a proof of its own left unchecked,
        # under its verdict line: no verdict.
        if line.startswith(("  unchecked: ", "  unchecked beyond the model: ")):
            continue
        # SLV-188: what stopped Silver, under the verdict line: no verdict.
        if line.startswith("  limit: "):
            continue
        # STN-270: whether the function above allocates (--allocation).
        if line.startswith("  allocates: "):
            got = line[len("  allocates: "):]
            want = want_alloc.get(last_where)
            if want is None:
                errors.append(f"no expect-allocates for: {line} (under {last_where})")
            elif (want.split(" (assuming ")[0] == "nothing") != (got.split(" (assuming ")[0] == "nothing") or want not in got:
                errors.append(f"expected allocates containing '{want}': {line} (under {last_where})")
            else:
                seen_alloc.add(last_where)
            continue
        # What the induction did not match after a timeout, under the verdict
        # line: no verdict.
        if line.startswith("  induction: "):
            continue
        # SLV-261: the heap bound under a Silver verdict line.
        if line.startswith("  heap "):
            want = want_heap.get(last_where)
            if want is None:
                errors.append(f"no expect-heap for: {line}")
            elif want not in line:
                errors.append(f"expected heap line containing '{want}': {line}")
            seen_heap.add(last_where)
            continue
        # SLV-253: the stack bound under a Silver verdict line.
        if line.startswith("  stack "):
            want = want_stack.get(last_where)
            if want is None:
                errors.append(f"no expect-stack for: {line}")
            elif want not in line:
                errors.append(f"expected stack line containing '{want}': {line}")
            seen_stack.add(last_where)
            continue
        # SLV-257: a place that starts a thread, under the stack line.
        if line.startswith("  thread at "):
            want = want_threads.get(last_where)
            if not want:
                errors.append(f"no expect-thread for: {line}")
            else:
                w = want.pop(0)
                if w not in line:
                    errors.append(f"expected thread line containing '{w}': {line}")
            continue
        # GLD-5: how many results the postcondition admits, under the
        # verdict line, with an example below it: no verdict.
        if line.startswith("  POST return values per input: "):
            relation = True
            continue
        # DIA-4: the relation under a verdict line (`  equivalent to ...`),
        # and under a PORK_EQUIVALENT reason the input and the two results
        # of a difference, ending in an empty line: no verdict.
        if line.startswith("  equivalent to "):
            relation = True
            continue
        # The lines under the relation (`  shared helper f`, `  size bound
        # limits coverage`, DIA-8's rounds and their inputs): no verdict.
        if relation and line.startswith("  "):
            continue
        relation = False
        if difference and (line.startswith("    ") or not line):
            continue
        m = OUTPUT.match(line)
        if not m:
            errors.append(f"unparsable output: {line}")
            continue
        difference = "PORK_EQUIVALENT: " in (m.group(6) or "")
        counted[m.group(5)] = counted.get(m.group(5), 0) + 1
        where = (Path(m.group(1)).resolve(), int(m.group(2)))
        last_where = where
        key = (*where, m.group(4))
        if key not in exp:
            key = (*where, None)
        if key not in exp:
            errors.append(f"no expectation for: {line}")
            continue
        seen.add(key)
        verdict, reason = exp[key]
        actual = m.group(6)
        # SLV-149: `not silver (model limit): ...`. An expectation that
        # names no kind is read against the line without it.
        if actual and reason and "not silver (" not in reason:
            actual = NOT_SILVER_KIND.sub("not silver: ", actual)
        if m.group(5) != verdict:
            errors.append(f"expected {verdict}: {line}")
        elif verdict in ("stone", "bronze", "silver", "gold", "diamond") and not reason and actual:
            errors.append(f"expected {verdict} without detail: {line}")
        elif reason and reason not in (actual or "") and reason not in in_text_order(actual or ""):
            errors.append(f"expected detail containing '{reason}': {line}")
    # the summary counts a level with every higher one (a silver function is
    # also bronze and stone); the verdict lines say the highest
    reached = dict(counted)
    order = ("stone", "bronze", "silver", "gold", "diamond")
    for i, level in enumerate(order[:-1]):
        higher = order[i + 1:]
        n = counted.get(level, 0) + sum(counted.get(h, 0) for h in higher)
        if n:
            reached[level] = n
    if counted and summary != reached:
        errors.append(f"summary {summary} differs from the verdict lines {counted}")
    for key in exp.keys() - seen:
        name = f" ({key[2]})" if key[2] else ""
        errors.append(f"no output for expectation at {key[0]}:{key[1]}{name}")
    for where, left in want_threads.items():
        for w in left:
            errors.append(f"no thread line '{w}' at {where[0]}:{where[1]}")
    for where in want_stack.keys() - seen_stack:
        errors.append(f"no stack line at {where[0]}:{where[1]}")
    for where in want_heap.keys() - seen_heap:
        errors.append(f"no heap line at {where[0]}:{where[1]}")
    for key in want_alloc.keys() - seen_alloc:
        errors.append(f"no allocates line for expectation at {key[0]}:{key[1]}")

    seen_v = set()
    for line in proc.stderr.splitlines():
        m = VIOLATION.match(line)
        if not m:
            continue
        where = (Path(m.group(1)).resolve(), int(m.group(2)))
        key = (*where, m.group(4))
        if key not in violations:
            key = (*where, None)
        if key not in violations:
            errors.append(f"unexpected violation: {line}")
            continue
        seen_v.add(key)
    for key in violations - seen_v:
        name = f" ({key[2]})" if key[2] else ""
        errors.append(f"no violation reported at {key[0]}:{key[1]}{name}")

    got_w = set()
    for line in proc.stderr.splitlines():
        if (m := WARNING.match(line)) and not CLANG_WARNING.search(line):
            key = (Path(m.group(1)).resolve(), int(m.group(2)), m.group(4))
            got_w.add(key)
            if key not in warnings:
                errors.append(f"unexpected warning: {line}")
    for key in warnings - got_w:
        errors.append(f"no warning at {key[0]}:{key[1]}: {key[2]}")

    want_n = note_expectations([*files, *header_files(case)])
    got_n = set()
    for line in proc.stderr.splitlines():
        if not (m := NOTE.match(line)):
            continue
        where = (Path(m.group(1)).resolve(), int(m.group(2)))
        hit = [s for s in want_n.get(where, []) if s in m.group(4)]
        if not hit:
            errors.append(f"unexpected note: {line}")
        got_n.update((*where, s) for s in hit)
    for where, subs in want_n.items():
        for s in subs:
            if (*where, s) not in got_n:
                errors.append(f"no note at {where[0]}:{where[1]}: {s}")
    return errors


def main():
    start = time.monotonic()
    brief = os.environ.get("PORK_BRIEF") == "1"
    if sys.argv[1] == "--rules":  # check_corpus.py --rules <korpus> <spec>
        return check_rules(Path(sys.argv[2]), Path(sys.argv[3]))
    pork, corpus, silver_args = sys.argv[1], Path(sys.argv[2]), sys.argv[3:]
    part = "all"
    for a in silver_args:
        if a.startswith("--part="):
            part = a.split("=", 1)[1]
            if part not in ("plain", "silver"):
                sys.exit(f"--part must be plain or silver, not {part}")
    silver_cases = int(os.environ.get("PORK_SILVER_CASES") or 1)
    for a in silver_args:
        if a.startswith("--silver-cases="):
            silver_cases = int(a.split("=", 1)[1])
    if silver_cases < 1:
        sys.exit("--silver-cases must be at least 1")
    jobs_cap = int(os.environ.get("PORK_CORPUS_JOBS") or max(1, (os.cpu_count() or 2) // 2))
    for a in silver_args:
        if a.startswith("--jobs="):
            jobs_cap = int(a.split("=", 1)[1])
    if jobs_cap < 1:
        sys.exit("--jobs must be at least 1")
    only = None
    if "--only" in silver_args:
        # The cases are the arguments after --only up to the next flag.
        at = silver_args.index("--only")
        end = at + 1
        while end < len(silver_args) and not silver_args[end].startswith("-"):
            end += 1
        names = silver_args[at + 1:end]
        if not names:
            sys.exit("--only needs at least one case")
        silver_args = silver_args[:at] + silver_args[end:]
        stray = [a for a in silver_args if not a.startswith("-")]
        if stray:
            sys.exit(f"--only: cases after a flag ({' '.join(stray)}); give them all after --only")
        only = []
        for n in names:
            case = Path(n) if Path(n).exists() else corpus / n
            if not case.exists() or (case.is_file() and not is_case_file(case)):
                sys.exit(f"--only: no case {n}")
            only.append(case)
    silver_args = [a for a in silver_args if not a.startswith(("--part=", "--silver-cases=", "--jobs="))]
    prover = "cbmc"
    for a in silver_args:
        if a.startswith("--silver-prover="):
            prover = a.split("=", 1)[1]
    failed = skipped = 0
    jobs = []  # (case, files, extra)
    for case in only if only is not None else sorted(corpus.iterdir()):
        files = case_files(case)
        if not files:
            continue
        extra = extra_args(files)
        if silver_args and not proves(extra):
            continue  # bara Silver beror på bevisaren; resten körs redan utan silver_args
        if (part == "plain") == proves(extra) and part != "all":
            continue  # --part: den andra halvan är ett eget ctest
        if proves(extra) and shutil.which(prover) is None:
            skipped += 1
            if not brief:
                print(f"SKIP {case.name} ({prover} not on PATH)")
            continue
        if prover != "cbmc" and any(a in pork_cache.CBMC_ONLY for a in extra):
            skipped += 1
            if not brief:
                print(f"SKIP {case.name} (--gold, --diamond and --all need cbmc)")
            continue
        if any(a.startswith("--silver-conflicts") for a in extra) and (prover != "cbmc" or shutil.which("cadical") is None):
            skipped += 1
            if not brief:
                print(f"SKIP {case.name} (--silver-conflicts needs cbmc with cadical)")
            continue
        if proves(extra):
            # specen gäller bevisaren, inte cachen
            extra = extra + ["--no-silver-cache", *silver_args]
        jobs.append((case, files, extra))
    # A targeted run that runs nothing is no green result.
    if only is not None and not jobs:
        sys.exit("--only: none of the cases runs in this part (--part, the prover)")
    # Först fallen utan Silver parallellt; Silver-fallen sedan, --silver-cases
    # åt gången (förvalt ett) och först när poolen är klar, så att bevisaren
    # inte delar minnet med den.
    plain = [j for j in jobs if not proves(j[2])]
    silver = [j for j in jobs if proves(j[2])]
    with ThreadPoolExecutor(jobs_cap) as pool:
        results = dict(zip((j[0] for j in plain), pool.map(lambda j: run_case(pork, *j, prover), plain)))
    with ThreadPoolExecutor(silver_cases) as pool:
        results.update(zip((j[0] for j in silver), pool.map(lambda j: run_case(pork, *j, prover), silver)))
    for case, _, _ in jobs:
        errors = results[case]
        if errors or not brief:
            print(f"{'FAIL' if errors else 'PASS'} {case.name}")
        for e in errors:
            print(f"    {e}")
        failed += bool(errors)
    if brief:
        print(f"corpus: {len(jobs)-failed} passed, {failed} failed, {skipped} skipped in {time.monotonic()-start:.2f}s")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
