"""Compare array method proofs with the shipped Stone rule."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile

base = """class X {
  int* p;
  size_t len;
public:
  X(size_t n) : p(new int[n]{}), len(n) {}
  X(const X&) = delete;
  X& operator=(const X&) = delete;
  ~X() { delete[] p; }
  int read(size_t i) const { return p[i]; }
  EXTRA
};
"""
init = 'p(new int[n]{}), len(n) {}'
move = 'X(X&& o) : p(std::exchange(o.p, nullptr)), len(std::exchange(o.len, 0)) {}'
assign = ('X& operator=(X&& o) { if (this != &o) { delete[] p; p = std::exchange(o.p, nullptr); '
          'len = std::exchange(o.len, 0); } return *this; }')
early = assign.replace('if (this != &o) {', 'if (&o == this) return *this;').replace('} return', 'return')
resize = 'void resize(size_t n) { int* q = new int[n]{}; delete[] p; p = q; len = n; }'
swap = 'void swap(X& o) { std::swap(p, o.p); std::swap(len, o.len); }'
clear = 'void clear() { delete[] p; p = nullptr; len = 0; }'
variants = {
    'Basic': '',
    'Reordered': ('int* p;\n  size_t len;', 'size_t len;\n  int* p;'),
    'LengthFirst': (init, 'p(nullptr), len(n) { p = new int[n]{}; }'),
    'LengthLast': (init, 'p(new int[n]{}), len(0) { len = n; }'),
    'Body': (init, 'p(nullptr), len(0) { p = new int[n]{}; len = n; }'),
    'FromLength': (init, 'p(nullptr), len(n) { p = new int[len]{}; }'),
    'CheckedDelete': ('delete[] p;', 'if (p) delete[] p;'),
    'BracedDelete': ('delete[] p;', 'if (p != nullptr) { delete[] p; }'),
    'EarlyExit': ('delete[] p;', 'if (!p) return; delete[] p;'),
    'Move': move,
    'Assignment': assign,
    'SelfReturn': early,
    'SelfReturnReversed': early.replace('&o == this', 'this == &o'),
    'SwapMove': swap.replace('void swap(X& o)', 'X& operator=(X&& o)').replace(' }', ' return *this; }'),
    'ThrowWithTemporary': 'void update(size_t n) { int* q = new int[n]{}; throw 1; }',
    'ReverseAssignment': assign.replace('p = std::exchange(o.p, nullptr); len = std::exchange(o.len, 0);',
                                        'len = std::exchange(o.len, 0); p = std::exchange(o.p, nullptr);'),
    'Clear': clear,
    'ClearLengthFirst': 'void clear() { len = 0; delete[] p; p = nullptr; }',
    'CheckedClear': 'void clear() { if (p) { delete[] p; p = nullptr; len = 0; } }',
    'Swap': swap,
    'ReverseSwap': 'void swap(X& o) { std::swap(len, o.len); std::swap(p, o.p); }',
    'GuardedSwap': 'void swap(X& o) { if (this != &o) { std::swap(p, o.p); std::swap(len, o.len); } }',
    'Resize': resize,
    'ResizeLengthFirst': resize.replace('p = q; len = n;', 'len = n; p = q;'),
    'ResizeAlias': resize.replace('int* q', 'const size_t count = n; int* q').replace('int[n]', 'int[count]'),
    'Empty': 'X() : p(nullptr), len(0) {}',
    'Size': 'size_t size() const { return len; }',
    'Full': move + assign + clear + resize + swap,
}
invalid = {
    'WrongReturnGuard': early.replace('&o == this', '&o != this'),
    'WrongTransferGuard': assign.replace('this != &o', 'this == &o'),
    'LiveTemporary': 'void update(size_t n) { int* q = new int[n]{}; }',
    'EmptyOnThrow': 'void resize(size_t n) { delete[] p; p = nullptr; len = 0; p = new int[n]{}; len = n; }',
    'WrongDelete': ('delete[] p;', 'delete p;'),
    'DoubleDelete': ('delete[] p;', 'delete[] p; delete[] p;'),
    'WrongLength': ('len(n)', 'len(n + 1)'),
    'StaleSource': move.replace('std::exchange(o.len, 0)', 'o.len'),
    'PartialSwap': 'void swap(X& o) { std::swap(p, o.p); }',
    'LostLength': clear.replace('len = 0;', ''),
    'WrongResize': resize.replace('len = n;', 'len = 1;'),
    'ThrowBetween': resize.replace('len = n;', 'throw 1;'),
    'DeleteFirst': 'void resize(size_t n) { delete[] p; p = new int[n]{}; len = n; }',
    'LengthBeforeThrow': resize.replace('int* q', 'len = n; int* q'),
    'WrongSource': assign.replace('std::exchange(o.len, 0)', 'o.len'),
    'WrongCount': 'void resize(size_t n, size_t k) { int* q = new int[n]{}; delete[] p; p = q; len = k; }',
}


def source(name, change):
    text = base.replace('EXTRA', change if isinstance(change, str) else '')
    if isinstance(change, tuple):
        assert change[0] in text
        text = text.replace(*change)
    return text.replace('X', name)


if __name__ == '__main__':
    with tempfile.TemporaryDirectory() as work:
        path = Path(work) / 'variants.cpp'
        path.write_text('#include <cstddef>\n#include <utility>\nusing std::size_t;\n' +
                        ''.join(source(k, v) for k, v in (variants | invalid).items()))
        trust = Path(__file__).resolve().parents[1] / 'examples/ownership/scalar.trust'
        cmd = [sys.argv[1], '--jobs=1', '--color=never', '--trust', str(trust), str(path), '--', '-std=c++23']
        result = subprocess.run(cmd, text=True, capture_output=True, timeout=30,
                                env=dict(os.environ, PORK_TEST_ARRAY_FLOW=''))
        assert result.returncode == 0, result.stderr
        fixed = {'Basic', 'Reordered', 'Move', 'Assignment'}
        assert 'array-flow ' not in result.stderr
        comparison = subprocess.run(cmd, text=True, capture_output=True, timeout=30,
                                    env=dict(os.environ, PORK_TEST_ARRAY_FLOW='compare'))
        assert comparison.returncode == result.returncode and comparison.stdout == result.stdout
        for name in variants | invalid:
            rows = {line for line in comparison.stderr.splitlines() if line.startswith(f'array-flow {name}::p ')}
            assert len(rows) == 1, (name, rows)
            line = rows.pop()
            assert ('fixed=yes' in line) == (name in fixed), line
            assert ('proof=yes' in line) == (name in variants), line
            if name == 'EmptyOnThrow':
                assert 'exceptional exit changes occupancy' in line, line
            if name == 'LiveTemporary':
                assert 'temporary still owns array' in line, line
        primary = subprocess.run(cmd, text=True, capture_output=True, timeout=30,
                                 env=dict(os.environ, PORK_TEST_ARRAY_FLOW='primary'))
        assert primary.returncode == 0, primary.stderr
        for name in variants | invalid:
            lines = [line for line in primary.stdout.splitlines() if f': {name}::' in line]
            assert lines, name
            for line in lines:
                if 'ThrowWithTemporary::update:' in line:
                    # The ownership proof allows an exceptional leak. The
                    # separate Stone rule on thrown types rejects throw 1.
                    assert 'throws something other' in line, line
                else:
                    assert (': stone' in line) == (name in variants), line
        print(f'{len(fixed)} fixed, {len(variants)} proved, {len(invalid)} rejected')
