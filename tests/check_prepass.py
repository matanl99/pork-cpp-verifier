"""Check actual CBMC outcomes and prepass counters independently."""
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

if not shutil.which("cbmc"):
    sys.exit(77)

source = """
#include <pork/annotations.hpp>
double tenth(double x) { return 1.0 / (x - 0.1); }
float quarter(float x) { return 1.0f / (x - 0.25f); }
double big(double x) { return 1.0 / (x - 16777217.0); }
double tiny(double x) { return 1.0 / (x - 5e-324); }
double spill(double x) { return x * x; }
double branch(double x) {
  PORK_PRE(x >= 1.0 && x <= 2.0);
  return x + 1e-12 > x ? 1.0 / (x - 1.0) : 1.0;
}
double safe(double x) {
  PORK_PRE(x >= 1.0 && x <= 2.0);
  return 1.0 / x;
}
int mixed(int i) { return i; }
"""
with tempfile.TemporaryDirectory() as tmp:
    path = Path(tmp) / 'cases.cpp'
    path.write_text(source)
    def run(mode):
        args = [sys.argv[1], '--silver', '--silver-eva=false', '--silver-hunt=0',
                '--silver-jobs=1', '--silver-cache=' + tmp + '/cache',
                '--silver-prepass=' + mode, str(path), '--', '-std=c++23',
                '-I' + str(Path(__file__).resolve().parents[1] / 'include')]
        r = subprocess.run(args, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
        assert bool(r.returncode) == (mode == 'invalid'), r.stdout
        return r.stdout
    assert '--silver-prepass' in run('invalid')
    for mode in ('off', 'samples', 'quick', 'interval'):
        out = run(mode)
        for name in ('tenth', 'quarter', 'big', 'tiny', 'spill', 'branch'):
            assert name + ': stone: not silver (error)' in out, out
        for name in ('mixed', 'safe'):
            assert name + ': silver' in out, out
        if mode in ('quick', 'samples'):
            assert '7 probes' in out, out
        if mode == 'off':
            assert 'prepass' not in out, out
    assert '0 probes' in run('samples')
