"""Both the normal proof and fresh C++ safety and return queries must pass."""
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

pork = Path(sys.argv[1]).resolve()
if not shutil.which("esbmc") or not shutil.which("cbmc"):
    sys.exit(77)

with tempfile.TemporaryDirectory() as tmp:
    root = Path(tmp)
    src = root / "proof.cpp"
    src.write_text("""
int half(int x) { return x / DEN; }
int percent(int x) { return x % 100; }
int bounded_sum(int x, int y) { return x % 100 + y % 100; }
int unsafe(int x, int y) { return x / y; }
int add(int x, int y) { return x + y; }
int branch(int n) { if (n) return n; return 0; }
unsigned halfu(unsigned x) { return x / 2u; }
long long halfl(long long x) { return x / 2LL; }
unsigned long long mod64(unsigned long long x) { return x % 100ULL; }
int small(short a, unsigned char b) { return a+b; }
int guarded(int x, int n) { if (n <= 0) { return 0; } else { return x/n; } }
int dead(int n) { if (n == n) return 1; return 0; }
class Packed {
    int date = 0;
    mutable int cache = 0;
public:
    int month() const { return (date >> 5) & 15; }
};
struct Pair {
    int a, b;
    [[nodiscard]] int avg() const { return a/2 + b/2; }
    int bad() const { return a+b; }
    int guarded() const { if (b <= 0) return 0; return a/b; }
    int set(int x) { return a=x; }
    static int half(int n) { return n/2; }
};
""")
    report = root / "report"
    def run(*extra, den=2, rc=0):
        report.unlink(missing_ok=True)
        args = [pork, "--silver", "--silver-cpp-prove", "--silver-eva=false",
                "--silver-hunt=0", "--silver-fuzz-reach=false", "--silver-jobs=1",
                "--silver-cache="+str(root/"cache"), "--verdicts-out="+str(report),
                *extra, src, "--", "-std=c++23", "-DDEN="+str(den)]
        p = subprocess.run(args, text=True, capture_output=True, timeout=30,
                           env=dict(os.environ, PATH=tmp+os.pathsep+os.environ["PATH"]))
        print(p.stdout, p.stderr, flush=True)
        assert p.returncode == rc, p
        if not rc:
            return {r["name"]: r for r in map(json.loads, report.read_text().splitlines()) if "event" not in r}

    rows = run()
    for name in ("half", "percent", "bounded_sum", "branch", "halfu", "halfl", "mod64",
                 "small", "guarded", "Packed::month", "Pair::avg", "Pair::guarded", "Pair::half"):
        assert rows[name]["level"] == "silver", rows[name]
    for name in ("unsafe", "add", "Pair::bad"):
        assert "(error)" in rows[name]["verdict"], rows[name]
    assert rows["Pair::set"]["level"] == "silver", rows["Pair::set"]
    assert rows["dead"]["level"] != "silver" and rows["dead"]["limit"]["tool"] == "esbmc-cpp"
    assert "return 2" in rows["dead"]["verdict"], rows["dead"]
    run("--silver-cpp-observer", rc=2)
    run("--silver-cpp-model="+str(src), rc=2)
    chosen = "--silver-function=half"
    assert run(chosen, den=0)["half"]["level"] != "silver"
    # The ordinary proof is cached. A success-only tool must not suffice.
    shim = root / "esbmc"
    shim.write_text("#!/bin/sh\necho 'VERIFICATION SUCCESSFUL'\n")
    shim.chmod(0o755)
    rows = run(chosen)
    assert rows["half"]["level"] != "silver" and "(no answer)" in rows["half"]["verdict"]
    assert rows["percent"]["level"] != "silver"
    shim.unlink()
    assert run(chosen)["half"]["level"] == "silver"

    src.write_text("""
#include <vector>
int halve(int x) { return x / 2; }
int combine(int a, int b) { return halve(a) + halve(b); }
int nested(int x, int n) { if (n > 0) { if (x > 0) return x/n; return 0; } return 2; }
struct Account {
    int current;
    void reset(int x) { if (x < 0) current = 0; else current = x; }
    void bad(int x) { current = current + x; }
    int loop(int n) { while (n > 0) --n; return n; }
};
class Table {
    std::vector<int> src;
    std::vector<bool> dst;
    bool active;
public:
    void fit() { if (active) return; active = true; dst.assign(src.size(),false); }
    void empty() { if (!active) src.clear(); }
};
""")
    rows = run()
    for name in ("combine", "nested", "Account::reset", "Table::fit", "Table::empty"):
        assert rows[name]["level"] == "silver", rows[name]
    assert rows["Table::fit"]["size_bound"] == 16
    assert "(error)" in rows["Account::bad"]["verdict"]
    assert rows["Account::loop"]["level"] != "silver"
    # Block only the third path. Witnesses for the first two must not suffice.
    real = shutil.which("esbmc")
    shim.write_text("#!/bin/sh\nif grep -q 'path != 3' \"$1\"; then echo 'VERIFICATION SUCCESSFUL'; exit 0; fi\n"
                    + 'exec "' + real + '" "$@"\n')
    shim.chmod(0o755)
    for name in ("nested", "Table::fit"):
        row = run("--silver-function="+name)[name]
        assert row["level"] != "silver" and "return 3" in row["verdict"], row
