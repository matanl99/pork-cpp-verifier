"""Check the last round, counter overflow and unsupported shapes."""
from pathlib import Path
import tempfile
import subprocess
import sys

pork = Path(sys.argv[1]).resolve()
include = Path(__file__).resolve().parents[1] / 'include'
src = """
#include <pork/annotations.hpp>
int find_tick(int x) {
  PORK_POST(int r, r == 0 || (r >= 1 && r <= 8 && r == x));
  for (int tick = 1; tick <= 8; ++tick) {
    if (tick == x) return tick;
  }
  return 0;
}
"""

def check(name, code, expect, abstract, mode='builtin'):
    with tempfile.TemporaryDirectory() as tmp:
        path = Path(tmp)
        f = path/'case.cpp'
        f.write_text(code)
        keep = path/'kept'
        result = subprocess.run([pork, '--silver', '--silver-jobs=1', '--silver-hunt=0',
            '--silver-timeout=5', '--silver-eva=false', '--no-silver-cache',
            '--silver-loop-generator='+mode, '--silver-solver=minisat-raw',
            '--keep-c', keep, f, '--', '-std=c++23', '-I'+str(include)],
            capture_output=True, text=True, timeout=30, check=True)
        print(name, result.stdout, flush=True)
        assert ': find_tick: '+expect in result.stdout, name
        assert any('tick__pass' in c.read_text() for c in keep.glob('*.c')) == abstract, name

error = 'stone: not silver (error)'
check('inclusive', src, 'silver', True)
check('off', src, 'silver', False, 'off')
check('last', src.replace('r <= 8', 'r < 8'), error, True)
check('overflow', src.replace('1; tick <= 8', '2147483647; tick <= 2147483647').replace('return tick;', 'return 0;'), error, False)
check('mutable', src.replace('return tick;', 'return tick; else ++tick;'), 'silver', False)
check('stride', src.replace('++tick', 'tick += 2'), 'silver', False)
