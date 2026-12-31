"""Experimental native diagnostics must stay separate from Silver verdicts."""
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

if not shutil.which("esbmc"):
    sys.exit(77)
pork = Path(sys.argv[1]).resolve()
with tempfile.TemporaryDirectory() as tmp:
    root = Path(tmp)
    src = root / "example.cpp"
    cache = root / "cache"
    (root / "value.hpp").write_text("constexpr int value = NUMBER;\n")
    src.write_text("""
#include <value.hpp>
namespace demo {
int divide(int x) { return value / x; }
int ok(int x) { return x; }
bool flip(bool x) { return !x; }
int over(int x) { return x; }
unsigned over(unsigned x) { return x; }
int loop(unsigned n) { while (n) --n; return n; }
struct X {
  int divisor = 2;
  int get() const { return 12 / divisor; }
  int get(int n) { return divisor = n; }
  static int twice(int n){return n&1;}
  int operator*(int n) const {return n/divisor;}
};
class Counter {
  int n;
public:
  Counter():n(2){}
  int read() const { return 14/n; }
private:
  int hidden() {return n;}
};
int byref(const X& x, int& y){return y / x.divisor;}
int byvalue(X x){return 6/x.divisor;}
int ptr(int* p){return *p;}
struct NeedsArg {
    explicit NeedsArg(int) {}
    int get() const { return 0; }
};
int alias(int& x, const int& y) { return &x == &y ? 1 / (x - y) : 0; }
}
int main() { return 0; }
""")
    native = "--silver-prover=esbmc-cpp"

    def run(*options, rc=0):
        cache_args = [] if native in options else ["--silver-cache="+str(cache)]
        p = subprocess.run([pork, "--silver", *cache_args, *options, src,
                            "--", "-std=c++23", "-I"+tmp, "-DNUMBER=34"],
                           env=dict(os.environ, PATH=tmp+os.pathsep+os.environ["PATH"]),
                           capture_output=True, text=True, timeout=15)
        if native in options and rc == 0:
            assert "No Silver verdicts" in p.stderr and "checked by --silver" not in p.stderr
        print(p.stderr, flush=True)
        assert p.returncode == rc, p
        return p.stderr

    original = src.read_text()
    log = run(native)
    assert "unconfirmed counterexample" in log and "division by zero" in log
    assert "demo::ok stage=1 unwind=20 bounded pass" in log
    assert "demo::flip stage=1 unwind=20 bounded pass" in log
    assert log.count("demo::over stage=1 unwind=20 bounded pass") == 2
    assert "demo::loop stage=1 unwind=20 unwind limit" in log
    assert "demo::X::get stage=1 unwind=20 unconfirmed counterexample" in log
    assert "demo::X::get stage=1 unwind=20 bounded pass [receiver=aggregate]" in log
    assert "demo::X::twice stage=1 unwind=20 bounded pass" in log
    assert "demo::X::operator* stage=1 unwind=20 unconfirmed counterexample" in log
    assert "demo::Counter::read stage=1 unwind=20 bounded pass [receiver=default state only]" in log
    assert "demo::byref stage=1 unwind=20 unconfirmed counterexample" in log
    assert "[arg0=aggregate] [distinct reference objects]" in log
    assert "demo::byvalue stage=1 unwind=20 unconfirmed counterexample" in log
    assert "demo::alias stage=1 unwind=20 bounded pass [distinct reference objects]" in log
    for name in ("ptr", "Counter::hidden", "NeedsArg::get"):
        assert "demo::"+name+" stage=1 unwind=20 skipped" in log
    methods = run(native, "--silver-function=demo::X::get")
    assert methods.count("(experimental)") == 2 and methods.count("[receiver=aggregate]") == 2
    assert not cache.exists()
    selected = "--silver-function=demo::ok"
    log = run(native, selected, "--unwind=7")
    assert log.count("(experimental)") == 1 and "unwind=7 bounded pass" in log
    run("--silver-racers=esbmc-cpp", rc=2)
    src.write_text("""
struct Demo {
    int selected(int x) const;
    int helper(int x) const;
    int unrelated() const;
};
int Demo::selected(int x) const { return helper(x); }
int Demo::helper(int x) const { return x & 1; }
int Demo::unrelated() const { return 7; }
""")
    chosen = "--silver-function=Demo::selected"
    run(native, "--silver-cpp-slice", rc=2)
    run("--silver-cpp-slice", chosen, rc=2)
    log = run(native, "--silver-cpp-slice", chosen)
    assert "bounded pass [omitted siblings=1]" in log
    assert "omitted siblings" not in run(native, chosen)
    import json
    report = root / "combined"
    proof = ["--silver-prover=esbmc", "--silver-eva=false", "--silver-hunt=0",
             "--silver-fuzz-reach=false", "--verdicts-out="+str(report), chosen]
    run(*proof)
    baseline = report.read_bytes()
    assert any(r["name"] == "Demo::selected" and r["level"] == "silver"
               for r in map(json.loads, report.read_text().splitlines()) if "event" not in r)
    report.unlink()
    log = run(*proof, "--silver-cpp-observer", "--silver-cpp-slice")
    assert "bounded pass [omitted siblings=1]" in log and report.read_bytes() == baseline
    model = root / "local model.hpp"
    run(native, "--silver-cpp-model="+str(model), rc=2)
    model.write_text("#error cpp_model_only\n")
    run("--silver-cpp-model="+str(model), rc=2)
    report.unlink()
    log = run(*proof, "--silver-cpp-observer", "--silver-cpp-model="+str(model))
    assert "experimental model=" in log and "cpp_model_only" in log
    assert report.read_bytes() == baseline
    src.write_text(original)
    # A success-only tool cannot witness that any execution reached the return.
    shim = root / "esbmc"
    shim.write_text("#!/bin/sh\necho 'VERIFICATION SUCCESSFUL'\n")
    shim.chmod(0o755)
    log = run(native, selected)
    assert "inconclusive (the answer is not about the submitted program)" in log and "bounded pass" not in log
    if shutil.which("cbmc"):
        shim = root / "esbmc"
        shim.write_text("#!/bin/sh\nexec sleep 40\n")
        shim.chmod(0o755)
        race = ["--silver-racers=esbmc-cpp,minisat", selected, "--silver-eva=false",
                "--silver-hunt=0", "--silver-fuzz-reach=false"]
        log = run(*race)
        assert "esbmc-cpp cancelled" in log and "winner=cbmc:minisat" in log
        shim.write_text("#!/bin/sh\necho 'VERIFICATION SUCCESSFUL'\n")
        log = run(*race)
        assert "preferred=cbmc:minisat" in log and "winner=esbmc" not in log
        report = root / "report"
        race[1] = "--silver-function=demo::divide"
        log = run(*race, "--verdicts-out="+str(report))
        assert "(error)" in report.read_text() and "stage=2" not in log

    for option in ("--silver-strict", "--silver-hunt=9", "--silver-jobs=3", "--vector-bound=4",
                   "--silver-eva=true", "--silver-auto=false", "--silver-conflicts=0",
                   "--silver-cache="+str(cache), "--no-silver-cache", "--vector-growth=5",
                   "--silver-findings=all", "--max-array-unwind=10", "--silver-prepass=off"):
        assert option.split("=")[0] in run(native, option, rc=2)
