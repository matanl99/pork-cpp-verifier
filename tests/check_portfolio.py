"""CLI validation and isolation of portfolio cache entries."""
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile

pork = Path(sys.argv[1]).resolve()
with tempfile.TemporaryDirectory() as tmp:
    root = Path(tmp)
    src = root/'cases.cpp'
    src.write_text("""
int increment(int x) { return x < 42 ? x + 1 : x; }
int overflow(int x) { return x + 1; }
""")
    def run(mode, *args):
        p = subprocess.run([pork, '--silver', '--silver-solver='+mode, '--silver-eva=false',
            '--silver-hunt=0', '--silver-jobs=2', '--silver-timeout=5',
            '--silver-cache='+str(root/'cache'), *args, src, '--', '-std=c++23'],
            capture_output=True, text=True, timeout=30)
        print(mode, p.stdout, p.stderr, flush=True)
        return p

    def preset(*args):
        return subprocess.run([pork, *args, '--silver-eva=false', '--silver-hunt=0',
            '--silver-timeout=5', '--silver-cache='+str(root/'preset'), src, '--', '-std=c++23'],
            capture_output=True, text=True, timeout=30)

    for flags in [[], ['--silver', '--silver-prover=esbmc']]:
        bad = preset('--silver-auto', *flags)
        assert bad.returncode and '--silver-auto requires Silver with CBMC' in bad.stderr
    manual = preset('--silver', '--silver-solver=auto', '--silver-loop-generator=builtin',
                    '--silver-accumulator-induction', '--silver-slice-induction', '--silver-find-bound')
    combined = preset('--silver', '--silver-auto')
    default = preset('--silver')
    assert default.returncode == 0 and default.stdout == combined.stdout
    assert 'induction:' in default.stderr and 'auto: minisat-raw' in default.stderr
    assert 'function budget 30 s' in default.stderr
    legacy = preset('--silver', '--silver-auto=false')
    assert legacy.returncode == 0 and 'function budget' not in legacy.stderr
    assert 'induction:' not in legacy.stderr and 'auto: minisat-raw' not in legacy.stderr
    override = preset('--silver', '--silver-budget=45', '--silver-solver=minisat')
    assert 'function budget 45 s' in override.stderr and 'auto: minisat-raw' not in override.stderr
    assert 'function budget' not in preset('--silver', '--silver-budget=0').stderr
    assert manual.returncode == combined.returncode == 0
    assert manual.stdout == combined.stdout and 'not silver (error)' in combined.stdout
    assert 'induction:' in combined.stderr and 'auto: minisat-raw' in combined.stderr
    hits, total = map(int, re.search(r'(\d+) of (\d+) from cache', combined.stderr).groups())
    assert hits == total > 0
    disabled = preset('--silver', '--silver-solver=minisat', '--silver-loop-generator=off',
                      '--silver-auto', '--silver-accumulator-induction=false',
                      '--silver-slice-induction=false', '--silver-find-bound=false')
    assert disabled.returncode == 0 and 'induction:' not in disabled.stderr
    assert 'auto: minisat-raw' not in disabled.stderr
    if shutil.which('cadical'):
        limited = preset('--silver', '--silver-auto', '--silver-conflicts=100')
        assert limited.returncode == 0 and 'auto: minisat-raw' not in limited.stderr
        assert preset('--silver', '--silver-auto', '--silver-conflicts=100', '--silver-solver=auto').returncode

    for arg in ['--silver-prover=esbmc','--silver-conflicts=100']:
        bad = run('auto', arg)
        assert bad.returncode and '--silver-solver=auto requires' in bad.stderr
    for mode, cached in [('minisat', False), ('auto', False), ('auto', True), ('minisat-raw', False)]:
        result = run(mode)
        assert result.returncode == 0
        assert ': increment: silver' in result.stdout
        assert ': overflow: stone: not silver (error)' in result.stdout
        hits, total = map(int, re.search(r'(\d+) of (\d+) from cache', result.stderr).groups())
        assert total > 0 and hits == (total if cached else 0)
        if mode == 'auto':
            assert 'auto: minisat-raw answered 0 of 0' in result.stderr
        else:
            assert 'auto: minisat-raw' not in result.stderr

# Exercise equality checks at both levels, including cache hits and explicit overrides.
if shutil.which('cbmc') and shutil.which('bitwuzla'):
    include = Path(__file__).resolve().parents[1] / 'include'
    with tempfile.TemporaryDirectory() as tmp:
        folder = Path(tmp)
        source = folder / 'arithmetic.cpp'
        source.write_text("""#include <pork/annotations.hpp>
unsigned ref(unsigned x, unsigned y) { return x * y; }
PORK_EQUIVALENT(ref)
unsigned mul(unsigned x, unsigned y) { x *= y; return x; }
unsigned rem_ref(unsigned x, unsigned y) { return x % (y | 1); }
PORK_EQUIVALENT(rem_ref)
unsigned rem(unsigned x, unsigned y) { x %= (y | 1); return x; }
PORK_EQUIVALENT(rem_ref)
unsigned wrong(unsigned x, unsigned y) { return x % (y | 1) + 1; }
unsigned scale_ref(unsigned x) { return 10 * x; }
PORK_EQUIVALENT(scale_ref)
unsigned scale(unsigned x) { return x * 10; }
""")
        for level, solver, count in [('diamond', 'auto', 3), ('diamond', 'auto', 0),
                                     ('diamond', 'bitwuzla', 0), ('silver', 'auto', 3)]:
            p = subprocess.run([pork, '--'+level, '--silver-solver='+solver, '--silver-eva=false',
                                '--silver-hunt=0', '--silver-jobs=1', '--silver-timeout=5',
                                '--silver-cache='+str(folder/level), source, '--', '-std=c++23',
                                '-I'+str(include)], capture_output=True, text=True, timeout=90, check=True)
            for name in ('mul', 'rem', 'scale'):
                assert f': {name}: {level}' in p.stdout, p.stdout
            assert ': wrong: stone: not silver (error)' in p.stdout, p.stdout
            if count:
                assert f'unsigned products: {count}' in p.stderr, p.stderr
            else:
                assert 'Bitwuzla selections for' not in p.stderr, p.stderr
