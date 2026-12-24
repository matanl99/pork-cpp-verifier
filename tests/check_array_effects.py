"""STN-106 caller checks for array owners."""
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

root = Path(__file__).resolve().parents[1]
src = root / 'tests/unique_owner/array_effects.cpp'


def run(*flags):
    cmd = [sys.argv[1], '--jobs=1', '--no-warnings', '--color=never',
           '--trust', str(root / 'examples/ownership/scalar.trust'), *flags, str(src), '--', '-std=c++23']
    r = subprocess.run(cmd, text=True, capture_output=True, timeout=40)
    assert r.returncode == 0, r
    return r.stdout


def expect(out, names, verdict, detail=''):
    for name in names.split():
        lines = [line for line in out.splitlines() if ': ' + name + ': ' in line]
        assert len(lines) == 1 and ': ' + name + ': ' + verdict in lines[0] and detail in lines[0], (name, lines)


out = run()
with tempfile.TemporaryDirectory() as work:
    dest = Path(work) / 'verdicts'
    assert run(f'--verdicts-out={dest}') == out
    assert dest.stat().st_size
expect(out, 'assigned Transfer::operator=', 'stone')
assert not any('Transfer::operator=:' in line and 'requires non-empty' in line for line in out.splitlines())
expect(out, 'unknown indirectEmpty movedFrom assignedEmpty catchEmpty catchCleared', 'not-stone: loans', 'may be empty')
expect(out, 'afterResize afterSwap swapTarget stillFull separate twice catchFull renew', 'stone')
expect(out, 'afterClear swapSource swapEmpty stillEmpty throughAlias indirectClear', 'not-stone: loans', 'may be empty')
expect(out, 'staleClear staleResize staleSwap stalePeer', 'not-stone: loans', 'borrows')
if shutil.which('cbmc'):
    silver = run('--silver', '--no-silver-cache', '--silver-jobs=1', '--silver-eva=false')
    expect(silver, 'Buffer::clear', 'silver')
    expect(silver, 'Buffer::resize', 'stone: not silver (model limit)', 'owning array')
    expect(silver, 'afterResize', 'silver')
    expect(silver, 'Buffer::swap', 'stone: not silver', 'array method proof')
    expect(silver, 'afterSwap swapTarget', 'stone: not silver')
