"""Real model-B programs, concrete fallbacks and negative controls."""
from pathlib import Path
import subprocess
import sys
import tempfile

pork = Path(sys.argv[1]).resolve()
include = Path(__file__).resolve().parents[1] / 'include'
src = """
#include <pork/annotations.hpp>
#include <vector>
#include <cstddef>
using Bytes = std::vector<unsigned char>;
void fill(Bytes& data, std::size_t from) {
  PORK_PRE(from <= data.size());
  PORK_UNCHANGED(data.size());
  PORK_POST(void, true);
  for (std::size_t k = 0; k < 4ul; ++k) {
    if (k >= data.size() - from) return;
    data[from + k] = 3;
  }
}
"""
read = """
#include <vector>
#include <cstddef>
#include <pork/annotations.hpp>
using Bytes = std::vector<unsigned char>;
bool same(const Bytes& data, std::size_t i) {
  PORK_PRE(i < data.size());
  PORK_POST(bool r, r);
  return data[i] == data[i];
}
"""

def run(name, code, enabled=True):
    with tempfile.TemporaryDirectory() as tmp:
        f = Path(tmp)/'case.cpp'
        f.write_text(code)
        keep = Path(tmp)/'keep'
        args = ['--silver-slice-induction=' + str(enabled).lower()]
        r = subprocess.run([pork, '--silver', '--silver-timeout=5', '--vector-bound=6',
            '--no-silver-cache','--silver-eva=false','--silver-hunt=0','--silver-jobs=1',
            '--silver-solver=minisat-raw','--keep-c',keep,*args,f,'--','-std=c++23','-I'+str(include)],
            text=True,capture_output=True,timeout=60,check=True)
        print(name, r.stdout, flush=True)
        files = [p.read_text() for p in keep.glob('*.c')]
        attempts = [s for s in files if '#define PORK_SLICE_' in s]
        assert all(s.startswith('#define PORK_VECTOR_B\n#define PORK_SLICE_') for s in attempts)
        concrete = [s for s in files if s.startswith('#define PORK_VECTOR_B\n') and s not in attempts]
        return r.stdout, attempts, concrete

text, steps, _ = run('valid', src)
assert ': fill: silver:' in text and 'PTRDIFF_MAX' in text
assert len(steps) == 1 and 'slice step' in steps[0] and 'slice base' in steps[0]
text, steps, _ = run('off', src, False)
assert not steps and ': fill: silver' in text
text, steps, _ = run('last', src.replace('from + k]', 'from + k + (k == 3)]'))
assert ': fill: stone: not silver (error)' in text and 'index' in text
text, steps, concrete = run('above', src.replace('from + k]', 'from + k + (data.size() > 272 && k == 3)]'))
assert steps and concrete and ': fill: stone: not silver (error)' in text and 'index' in text
text, steps, concrete = run('correlated', read)
assert steps and concrete and ': same: silver:' in text and 'PTRDIFF_MAX' in text
text, steps, _ = run('state', src.replace('  for (', '  unsigned j = 0; for (').replace('from + k]', 'from + j++]'))
assert not steps
text, steps, _ = run('changed counter', src.replace(' = 3;', ' = 3; ++k;'))
assert not steps
text, steps, concrete = run('repeated byte error', read.replace('data[i] == data[i]', 'data.size() <= 272 || data[i] != data[i]'))
assert steps and concrete and ': same: stone: not silver (error)' in text and 'postcondition' in text

prefix = src.split('void fill')[0] + """
void prefix(Bytes& data) {
  PORK_POST(void, true);
  if (data.size() < 4) return;
  for (int i = 0; i < 4; ++i) data[i] = 1;
}
"""
text, steps, _ = run('prefix', prefix)
assert ': prefix: silver:' in text and steps and '0 <= i && i <= 4' in steps[0]
text, _, _ = run('short prefix', prefix.replace('size() < 4', 'size() < 3'))
assert ': prefix: stone: not silver (error)' in text and 'index' in text

dynamic = src.split('void fill')[0] + """
struct State { unsigned value; };
void entire(Bytes& data) {
  PORK_POST(void, true);
  State s{1};
  for (std::size_t k = 0; k < data.size(); ++k) {
    data[k] = static_cast<unsigned char>(s.value);
    s.value = 2;
  }
}
"""
text, steps, _ = run('dynamic', dynamic)
assert ': entire: silver:' in text and steps and 'pork_slice_limit' in steps[0]
text, _, _ = run('dynamic last', dynamic.replace('data[k]', 'data[k + 1]'))
assert ': entire: stone: not silver (error)' in text and 'index' in text

record = dynamic.replace('unsigned value;', 'unsigned value; PORK_INVARIANT(value <= 2);')
text, steps, _ = run('local invariant', record)
assert ': entire: silver:' in text and steps
record = record.replace('entire(Bytes& data)', 'entire(Bytes& data, State& s)').replace('State s{1};', '')
text, steps, _ = run('record', record)
assert ': entire: silver:' in text and steps
assert any('pork_invariant' in line and 'slice step' in line for line in steps[0].splitlines())
text, _, _ = run('record last', record.replace('s.value = 2;', 's.value = 2; if (k == 3) data[data.size()] = 1;'))
assert ': entire: stone: not silver (error)' in text and 'index' in text
text, _, _ = run('broken invariant', record.replace('s.value = 2;', 's.value = 3;'))
assert ': entire: stone: not silver (error)' in text and 'invariant' in text

# A prepared nested table and two independent writable locals.
nested = src.split('void fill')[0] + """
struct Part { unsigned value; };
struct Table { Part part; };
struct Cursor { unsigned pos; };
unsigned read_table(const Table& t) {
  PORK_POST(unsigned r, true);
  return t.part.value;
}
void walk(Bytes& data, const Part& part) {
  PORK_POST(void, true);
  Table t{};
  t.part = part;
  Cursor a{0};
  Cursor b{0};
  for (std::size_t k = 0; k < data.size(); ++k) {
    a.pos = read_table(t);
    b.pos = a.pos;
    data[k] = static_cast<unsigned char>(b.pos);
  }
}
"""
text, steps, _ = run('nested', nested)
assert ': walk: silver:' in text and steps and 'pork_slice_limit' in steps[0]
text, steps, _ = run('mutable table', nested.replace('const Table& t', 'Table& t').replace(
    'return t.part.value;', 't.part.value = 2; return t.part.value;'))
assert ': walk: silver (up to 6 elements)' in text
assert not any('pork_slice_limit' in c for c in steps)
text, steps, _ = run('direct write', nested.replace('b.pos = a.pos;', 'b.pos = a.pos; t.part.value = 0;'))
assert ': walk: silver (up to 6 elements)' in text
assert not any('pork_slice_limit' in c for c in steps)
text, _, _ = run('late error', nested.replace('data[k]', 'data[k + (k == 5)]'))
assert ': walk: stone: not silver (error)' in text and 'index' in text
text, _, _ = run('second state carries error', nested.replace(
    'b.pos = a.pos;', 'if (b.pos == 1) data[data.size()] = 0; b.pos = 1;'))
assert ': walk: stone: not silver (error)' in text and 'index' in text

# A symbolic size still covers the last live element. The limit must follow
# the model when a push grows the input beyond its initial size bound.
elements = """
#include <vector>
#include <pork/annotations.hpp>
struct Item { int x; PORK_INVARIANT(x >= 0); };
void append(std::vector<Item>& v) {
  if (v.size() == 6) v.push_back(Item{1});
}
"""
text, _, _ = run('element growth', elements, False)
assert ': append: silver (up to 6 elements)' in text
text, _, _ = run('invalid last element', elements.replace('Item{1}', 'Item{-1}'), False)
assert ': append: stone: not silver (error)' in text and 'invariant' in text
