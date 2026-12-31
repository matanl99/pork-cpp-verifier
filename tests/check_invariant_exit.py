"""Invariants of the objects inside a const object are not checked again on exit."""
from pathlib import Path
import re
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
struct Tray {
  std::vector<Part> parts;
  int phase{1};
  PORK_INVARIANT(phase >= 0);
};
void clear_phase(Tray& t) {
  PORK_POST(void, t.phase == 0);
  t.phase = 0;
}
int after_clear(Tray& t) { clear_phase(t); return t.phase; }
struct Tag { int number; };
struct Linked {
  Tag& tag;
  Part part;
  int phase;
  PORK_INVARIANT(phase >= 0);
};
void set_link(Linked& l) { l.part.level = 3; }
struct Range {
  float level;
  float unused;
  PORK_INVARIANT(level >= 0.0f);
};
struct Context {
  Range& range;
  int& spare;
  PORK_INVARIANT(true);
};
struct Indirect {
  int value;
  bool valid() const {
    if (value < 0) return false;
    return value <= 7;
  }
  PORK_INVARIANT(valid());
};
struct Other {
  Indirect part;
  int phase;
  PORK_INVARIANT(phase >= 0);
};
void set_other(Other& o) { o.part.value = 3; }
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
# SLV-19: reuse across an adjacent pair only. A contract has a fresh
# result at exit, and a normal call of the invariant still checks itself.
for name in ('clear_phase', 'after_clear', 'set_link', 'set_other'):
    assert f': {name}: silver' in r.stdout, name
for name in ('Linked', 'Other'):
    assert f': {name}::pork_invariant: silver' in r.stdout, name
    assert f"inside '*this' on entry to '{name}::pork_invariant'" in c, name
    assert f'PORK_INSIDE_f_{name}__' not in c, name

# SLV-19, SLV-36, SLV-98: only the generated checks reach range.
# Bind its target and constrain the float read by its predicate alone.
assert ': Context::pork_invariant: silver' in r.stdout
assert re.search(r'__CPROVER_assume\(f_Range__pork_invariant_.*\(self\)\.range', c)
assert "invariant of 'Range' inside '*this' on exit from 'Context::pork_invariant'" in c
assert re.search(r'__CPROVER_isnanf\(pork_r\d+\.level\)', c)
assert re.search(r'self\.range = &pork_r\d+;', c)
assert not re.search(r'pork_r\d+\.unused|self\.spare =', c)

prefix = r'f_Tray__pork_invariant_[0-9a-f]+'
assert re.search(r'#define PORK_INSIDE_' + prefix + r' 1', c)
assert re.search(r'__CPROVER_assert\(pork_inside, "invariant of .Part. inside .\*this.', c)
assert re.search(r'__CPROVER_assert\(' + prefix + r'__inside\(\*t, pork_inside\),', c)
assert re.search(r'__CPROVER_assume\(' + prefix + r'__inside\(\*t, pork_inside\)\);', c)
assert re.search(r'return ' + prefix + r'__inside\(self, .*f_Part__pork_invariant_', c)
assert '&& !defined(PORK_FREE_INSIDE)' in c
assert '!defined(PORK_REACH_f_Tray__pork_invariant_' in c
assert '!defined(PORK_VECTOR_B)' in c
print('ok')
