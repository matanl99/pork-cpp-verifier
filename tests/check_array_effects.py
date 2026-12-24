"""STN-106 caller checks in the experimental array mode."""
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

root = Path(__file__).resolve().parents[1]
src = root / 'tests/unique_owner/array_effects.cpp'


def run(*flags, mode='primary', code=0):
    cmd = [sys.argv[1], '--jobs=1', '--no-warnings', '--color=never',
           '--trust', str(root / 'examples/ownership/scalar.trust'), *flags, str(src), '--', '-std=c++23']
    r = subprocess.run(cmd, text=True, capture_output=True, timeout=40,
                       env=dict(os.environ, PORK_TEST_ARRAY_FLOW=mode))
    assert r.returncode == code, r
    if mode == 'primary':
        assert 'experimental array method proofs' in r.stderr, r.stderr
    return r.stdout


def expect(out, names, verdict, detail=''):
    for name in names.split():
        lines = [line for line in out.splitlines() if ': ' + name + ': ' in line]
        assert len(lines) == 1 and ': ' + name + ': ' + verdict in lines[0] and detail in lines[0], (name, lines)


normal = run(mode='')
assert run(mode='compare') == normal
expect(normal, 'afterResize', 'not-stone')
run(mode='yes', code=2)
with tempfile.TemporaryDirectory() as work:
    run(f'--shield={work}', code=2)
    for option in ('receipt', 'receipt-out', 'verdicts-out'):
        dest = Path(work) / 'out'
        run(f'--{option}={dest}', code=2)
        assert not dest.exists()
out = run()
expect(out, 'assigned Transfer::operator=', 'stone')
assert not any('Transfer::operator=:' in line and 'requires non-empty' in line for line in out.splitlines())
expect(out, 'unknown indirectEmpty movedFrom assignedEmpty catchEmpty catchCleared', 'not-stone: loans', 'may be empty')
expect(out, 'afterResize afterSwap swapTarget stillFull separate twice catchFull renew', 'stone')
expect(out, 'afterClear swapSource swapEmpty stillEmpty throughAlias indirectClear', 'not-stone: loans', 'may be empty')
expect(out, 'staleClear staleResize staleSwap stalePeer', 'not-stone: loans', 'borrows')
if shutil.which('cbmc'):
    silver = run('--silver', '--no-silver-cache', '--silver-jobs=1', '--silver-eva=false')
    expect(silver, 'Buffer::resize Buffer::clear Buffer::swap', 'stone: not silver', 'array method proof')
    expect(silver, 'afterResize afterSwap swapTarget', 'stone: not silver')
