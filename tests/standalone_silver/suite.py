"""Shared parts of the standalone Silver suite: the cases and how Pork is run.

A case is a function in cases/*.cpp with an expectation in the comment line
directly above it:

    // <tag>[ unchecked| slow][ [qualified::name]][: <call>] -- <reason>

    silver          safe and in the first domain: standalone Silver is required
    silver-allowed  safe; in the domain or not is a separate decision
    never-silver    undefined for <call>: Silver is wrong in every mode
    no-standalone   outside the domain: standalone Silver has to turn it down;
                    with a <call> the function is also undefined for it

`slow` marks a safe case the prover may not finish within the time limit:
only such a case may go without an answer. The name in brackets is the one in
Pork's report, where the line below does not start with `<type> <name>(`.
`unchecked` marks a case the oracle cannot run (the contract macros do
nothing at run time, a library call may crash instead of reporting). File-level lines:
`// flags: ...` (extra compiler flags) and `// oracle: compile-only`.
"""
from dataclasses import dataclass, field
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
CASES = HERE / "cases"
INCLUDE = HERE.parent.parent / "include"
TAGS = ("silver-allowed", "silver", "never-silver", "no-standalone")
SKIP = 77
# Everything else that can prove or solve for Pork. The standalone mode runs
# without all of them: ordinary Silver can answer through Eva (frama-c) when
# cbmc is missing, so removing cbmc alone shows nothing.
OTHER_PROVERS = ("cbmc", "goto-cc", "goto-instrument", "frama-c", "cadical", "minisat", "kissat", "z3",
                 "bitwuzla", "cvc5", "eld", "golem")

# The modes under test. `native` is the standalone mode: no other prover.
PROFILES = {
    "native": ["--silver", "--silver-prover=esbmc-cpp-native"],
    "cpp-prove": ["--silver", "--silver-cpp-prove"],
    "ordinary": ["--silver"],
}

_TAG = re.compile(r"\s*// (" + "|".join(TAGS) + r")( unchecked| slow)?(?: \[([\w:<>]+)\])?(?:: (.*?))? -- (.+)$")
NOT_NAMES = ("_BitInt", "__attribute__", "no_sanitize", "alignas", "decltype", "noexcept")
_NAME = re.compile(r"([A-Za-z_]\w*)\s*\(")


@dataclass
class Case:
    file: Path
    line: int
    tag: str
    name: str
    call: str | None
    checked: bool
    slow: bool
    reason: str
    signature: str

    @property
    def unsafe(self):
        return self.tag == "never-silver" or self.call is not None

    @property
    def int_params(self):
        """Number of parameters when all of them are plain `int`, else None."""
        m = re.search(r"\(([^()]*)\)", self.signature)
        if not m or not m.group(1).strip():
            return None
        params = [p.strip() for p in m.group(1).split(",")]
        return len(params) if all(re.fullmatch(r"int \w+", p) for p in params) else None


@dataclass
class CaseFile:
    path: Path
    flags: list = field(default_factory=list)
    compile_only: bool = False
    cases: list = field(default_factory=list)

    @property
    def compiler_args(self):
        return ["-std=c++23", f"-I{INCLUDE}", *self.flags]


def load(directory=CASES):
    files = []
    for path in sorted(directory.glob("*.cpp")):
        cf = CaseFile(path)
        lines = path.read_text().splitlines()
        for i, text in enumerate(lines):
            if text.startswith("// flags: "):
                cf.flags = text[len("// flags: "):].split()
            elif text.startswith("// oracle: compile-only"):
                cf.compile_only = True
            elif any(text.strip().startswith("// " + t) for t in TAGS):
                m = _TAG.match(text)
                if not m:
                    raise SystemExit(f"{path.name}:{i + 1}: malformed expectation: {text.strip()}")
                tag, mark, name, call, reason = m.groups()
                unchecked, slow = mark == " unchecked", mark == " slow"
                signature = lines[i + 1].strip()
                if not name:
                    head = signature.split("(")[0] + "("
                    found = _NAME.findall(head)
                    if not found:
                        raise SystemExit(f"{path.name}:{i + 2}: no function after the expectation")
                    name = found[-1]
                    if name in NOT_NAMES or "template" in signature:
                        raise SystemExit(f"{path.name}:{i + 2}: give the reported name in brackets: {signature}")
                if tag == "never-silver" and not call:
                    raise SystemExit(f"{path.name}:{i + 1}: never-silver needs a call")
                if tag in ("silver", "silver-allowed") and call:
                    raise SystemExit(f"{path.name}:{i + 1}: a safe case cannot have a failing call")
                cf.cases.append(Case(path, i + 1, tag, name, call, not unchecked, slow, reason, signature))
        names = [c.name for c in cf.cases]
        if len(names) != len(set(names)):
            raise SystemExit(f"{path.name}: two cases share a name")
        if not cf.cases:
            raise SystemExit(f"{path.name}: no cases")
        files.append(cf)
    return files


def run_pork(pork, source, mode_flags, compiler_args, cache, env=None, extra=(), timeout=600):
    """Run Pork on one file. Returns (process, {function name: row})."""
    with tempfile.TemporaryDirectory() as tmp:
        report = Path(tmp) / "verdicts"
        command = [str(pork), *mode_flags, f"--silver-cache={cache}", f"--verdicts-out={report}",
                   *extra, str(source), "--", *compiler_args]
        p = subprocess.run(command, text=True, capture_output=True, timeout=timeout, env=env)
        rows = {}
        if report.exists():
            for line in report.read_text().splitlines():
                row = json.loads(line)
                if "event" not in row:  # a proof event, not a verdict (docs/verdicts.md)
                    rows[row["name"]] = row
        return p, rows


def is_silver(row):
    """Silver or anything above it. Unknown levels count as Silver: a new
    level name must not hide a false positive."""
    return row is not None and row.get("level") not in ("not-stone", "stone", "bronze")


def out_of_time(row):
    """No answer because a time limit was reached, and for no other reason."""
    return bool(row) and (row.get("limit") or {}).get("kind") in ("timeout", "budget")


def crashed(p):
    """Killed by a signal, directly or as a shell would report it."""
    return p.returncode < 0 or p.returncode >= 126


def mode_missing(pork, mode_flags, env=None):
    """The message when this Pork says that it does not know the mode, else
    None. Any other failure on the probe file is an error, not a skip."""
    with tempfile.TemporaryDirectory() as tmp:
        src = Path(tmp) / "probe.cpp"
        src.write_text("int probe(int x) { return x / 2; }\n")
        p, rows = run_pork(pork, src, mode_flags, ["-std=c++23"], Path(tmp) / "cache", env=env, timeout=120)
        if rows.keys() == {"probe"} and not crashed(p):
            return None
        last = (p.stderr.strip().splitlines() or [f"exit {p.returncode}"])[-1]
        if p.returncode == 2 and not rows and re.search(r"unknown (prover|command line argument)", last, re.I):
            return last
        raise SystemExit(f"error: the probe run failed (exit {p.returncode}, {len(rows)} rows): {last}")


def path_without(*tools):
    """A PATH on which the named tools are missing and everything else is
    kept. Returns (PATH, directory to remove afterwards)."""
    scratch = Path(tempfile.mkdtemp(prefix="standalone-path-"))
    entries = []
    for n, entry in enumerate(os.environ.get("PATH", "").split(os.pathsep)):
        d = Path(entry)
        if not entry or not d.is_dir() or not any((d / t).exists() for t in tools):
            entries.append(entry)
            continue
        mirror = scratch / str(n)
        mirror.mkdir()
        for item in d.iterdir():
            if item.name not in tools:
                (mirror / item.name).symlink_to(item.resolve())
        entries.append(str(mirror))
    path = os.pathsep.join(entries)
    for t in tools:
        assert shutil.which(t, path=path) is None, t
    return path, scratch
