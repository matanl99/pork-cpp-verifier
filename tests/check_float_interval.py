"""A complete interval proof needs the exact entry, precondition and all checks."""
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

if not shutil.which("cbmc"):
    sys.exit(77)

with tempfile.TemporaryDirectory() as t:
    src = Path(t) / 'interval.cpp'
    src.write_text("""
#include <pork/annotations.hpp>
double positive(double x) {
  PORK_PRE(x >= -1.0 && x <= 1.0);
  return x >= 0.25 ? 1.0 / x : x;
}
float scale(float v) {
  PORK_PRE(v >= -1.0f && v <= 1.0f);
  return v * 0.5f;
}
double sub(double x) {
  PORK_PRE(x >= -1e-307 && x <= 1e-307);
  return x * 0.5;
}
double next(double x) {
  PORK_PRE(x >= 1.0 && x <= 1.0000000000000002);
  return x > 1.0 ? 1.0 / (x - 1.0) : 0.0;
}
double dependent(double x) {
  PORK_PRE(x >= -1.0 && x <= 1.0);
  return 1.0 / ((x - x) + 1.0);
}
double bad(double x) {
  PORK_PRE(x >= -1.0 && x <= 1.0);
  return 1.0 / x;
}
double overflow(double x) {
  PORK_PRE(x >= 1e153 && x <= 1e155);
  return x * x;
}
double post(double x) {
  PORK_PRE(x >= 1.0 && x <= 2.0);
  PORK_POST(double r, r < 0.0);
  return x + 1.0;
}
""")
    for mode in ('off', 'interval'):
        args = [sys.argv[1], '--silver', '--silver-prepass=' + mode, '--no-silver-cache',
                '--silver-eva=false', '--silver-jobs=1', str(src), '--', '-std=c++23',
                '-I' + str(Path(__file__).resolve().parents[1] / 'include')]
        out = subprocess.check_output(args, stderr=subprocess.STDOUT, text=True)
        for name in ('positive', 'scale', 'sub', 'next', 'dependent'):
            assert name + ': silver' in out, out
        for name in ('bad', 'overflow', 'post'):
            assert name + ': stone: not silver (error)' in out, out
        if mode == 'interval':
            assert '4 proved' in out, out
