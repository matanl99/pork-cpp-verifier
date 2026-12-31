"""Compare STN-244 paths against expected verdicts and optionally the prototype."""
from itertools import product
from pathlib import Path
import re
import subprocess
import sys
import tempfile

if len(sys.argv) not in (2, 3):
    sys.exit("usage: check_owner_paths.py PORK [PROTOTYPE]")

root = Path(__file__).resolve().parents[1]
cases = {}


def add(name, body, ok):
    cases[name] = (f"int {name}(bool a, bool b) {{ int* p = new int(42); {body} }}", ok)


# Enumerate both paths independently. A returned arm never reaches the suffix.
arms = {"keep": "{}", "free": "{ delete p; }", "exit": "{ delete p; return 0; }",
        "leak": "{ return 1; }"}
ends = {"release": "delete p; return 0;", "return": "return 0;",
        "read": "int x = *q; delete p; return x;"}
for left, right, end in product(arms, arms, ends):
    if left in ("exit", "leak") and right in ("exit", "leak"):
        continue  # no reachable suffix
    want = "free" if end == "return" else "keep"
    add(f"path_{left}_{right}_{end}",
        f"int* q = p; if (a) {arms[left]} else {arms[right]} {ends[end]}",
        all(arm in (want, "exit") for arm in (left, right)))

add("both_return", "if (a) { delete p; return 1; } else { delete p; return 2; }", True)
add("nested", "if (a) { if (b) { delete p; return 0; } } delete p; return 1;", True)
add("guard", "int& r = *p; delete p; if (r) return 1; return 0;", False)
add("alias", "int* q = p; const int& r = *q; if (a) { delete p; return 1; } "
    "int x = r; delete p; return x;", True)
add("copied", "int* q = p; int* r = q; delete p; return *r;", False)
add("shadow", "if (a) { int p = 0; } delete p; return 1;", True)
add("two_tests", "if (a) delete p; if (a) return 0; delete p; return 1;", False)
add("constant_true", "if (true) delete p; return 0;", False)
add("constant", "if (false) delete p; delete p; return 0;", False)


def verdicts(binary, files, jobs, enabled):
    args = [binary, "--color=never", "--no-warnings", f"--jobs={jobs}",
            "--trust", str(root / "examples/ownership/scalar.trust")]
    if enabled:
        args.append("--local-owners")
    result = subprocess.run([*args, *files, "--", "-std=c++23"], text=True,
                            capture_output=True, timeout=40)
    if result.returncode:
        sys.exit(result.stderr)
    matches = re.findall(r":\d+:\d+: (\w+): (not-stone|stone)\b", result.stdout)
    if len(matches) != len(cases) or set(dict(matches)) != set(cases):
        sys.exit("Incomplete verdicts: " + result.stdout)
    return {name: verdict == "stone" for name, verdict in matches}


with tempfile.TemporaryDirectory() as work:
    files = []
    for i in range(4):
        path = Path(work) / f"part{i}.cpp"
        path.write_text("\n".join(code for code, _ in list(cases.values())[i::4]) + "\n")
        files.append(str(path))
    # Keep the caller and definition in distinct translation units.
    cases["other_unit"] = ("", True)
    cases["callee"] = ("", True)
    with Path(files[0]).open("a") as caller:
        caller.write("int callee(); int other_unit() { return callee(); }\n")
    with Path(files[1]).open("a") as owner:
        owner.write("int callee() { int* p = new int(1); delete p; return 1; }\n")
    expected = {name: ok for name, (_, ok) in cases.items()}
    for binary in sys.argv[1:]:
        for jobs, enabled in ((1, True), (4, True), (4, False)):
            results = verdicts(binary, files, jobs, enabled)
            # STN-244 is part of Stone: the flag changes nothing.
            wrong = [name for name, ok in results.items() if ok != expected[name]]
            if wrong:
                sys.exit(f"{binary} jobs={jobs} enabled={enabled} unexpected: {wrong}")
    print(f"{len(cases)} cases, {len(sys.argv)-1} binaries, serial and parallel checks passed")
