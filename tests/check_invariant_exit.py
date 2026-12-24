"""Invariants of the objects inside a const object are not checked again on exit."""
from pathlib import Path
import subprocess
import sys
import tempfile

pork = Path(sys.argv[1]).resolve()
include = Path(__file__).resolve().parents[1] / 'include'
src = """
#include <array>
#include <vector>
#include <pork/annotations.hpp>
struct Part {
  int level{1};
  PORK_INVARIANT(level >= 0 && level <= 20);
};
struct Fixed { std::array<Part, 4> parts{}; int phase{1}; };
struct Grown { std::vector<Part> parts; int phase{1}; };
int read_fixed(const Fixed& w) { return w.phase; }
int read_grown(const Grown& w) { return w.phase; }
void write_fixed(Fixed& w) { w.parts[0].level = 2; }
void write_grown(Grown& w) { w.phase = 2; }
"""

with tempfile.TemporaryDirectory() as tmp:
    f = Path(tmp) / 'case.cpp'
    f.write_text(src)
    keep = Path(tmp) / 'keep'
    r = subprocess.run([pork, '--silver', '--no-silver-cache', '--silver-jobs=1', '--keep-c', keep, f,
                        '--', '-std=c++23', '-I' + str(include)],
                       text=True, capture_output=True, timeout=300, check=True)
    print(r.stdout, flush=True)
    c = '\n'.join(p.read_text() for p in keep.glob('*.c'))

for name in ('read_fixed', 'read_grown', 'write_fixed', 'write_grown'):
    assert f': {name}: silver' in r.stdout, name
    assert f"inside 'w' on entry to '{name}'" in c, name
for name in ('read_fixed', 'read_grown'):
    assert f"inside 'w' on exit from '{name}'" not in c, name
for name in ('write_fixed', 'write_grown'):
    assert f"inside 'w' on exit from '{name}'" in c, name
print('ok')
