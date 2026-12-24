"""CLI validation and isolation of portfolio cache entries."""
from pathlib import Path
import re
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
