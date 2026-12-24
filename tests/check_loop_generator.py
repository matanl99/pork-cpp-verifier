"""Real CBMC, small arrays, deterministic solver substitutes."""
import os
from pathlib import Path
import subprocess as sp
import sys
import tempfile

root=Path(__file__).resolve().parents[1]
pork=Path(sys.argv[1]).resolve()
source="""
#include <array>
#include <pork/annotations.hpp>
constexpr int none = -1;
struct Weights { std::array<unsigned long long, 8> values; };
int choose(const Weights& t, int exclude) {
  PORK_POST(int r, r == none || (0 <= r && r < 8 && r != exclude));
  int found = none;
  unsigned long long score = 0;
  for (int i = 0; i < 8; ++i) {
    const unsigned long long x = t.values[i];
    if (i == exclude || x == 0) continue;
    if (found == none || x < score) {
      found = i;
      score = x;
    }
  }
  return found;
}
using Bytes = std::array<unsigned char, 8>;
void store(const Bytes& data, int length, int first, Bytes& out) {
  PORK_POST(void, true);
  int pos = first;
  for (int i = 0; i < 8; ++i) {
    if (data[i] != length) continue;
    if (pos < 0 || pos >= 8) return;
    out[pos] = static_cast<unsigned char>(i);
    pos += 1;
  }
}
"""
valid='(and (>= b (- 1)) (< b 8) (or (= b (- 1)) (not (= b k))))'


def run(label, code, mode='builtin', predicate=valid, command=None):
    f=folder/(label+'.cpp')
    f.write_text(code)
    keep=folder/label
    tool=folder/'eld'
    result='sat ((define-fun Reach ((i Int)(b Int)(k Int)) Bool '+predicate+'))'
    tool.write_text('#!/bin/sh\n'+(command or "echo '"+result+"'")+'\n')
    tool.chmod(0o700)
    env=dict(os.environ,PATH=str(folder)+':'+os.environ['PATH'])
    p=sp.run([pork,'--silver','--silver-timeout=5','--silver-jobs=1','--no-silver-cache',
              '--silver-hunt=0','--silver-eva=false','--silver-loop-generator='+mode,'--keep-c',keep,
              f,'--','-std=c++23','-I'+str(root/'include')],capture_output=True,env=env,text=True,timeout=60,check=True)
    programs=[x.read_text() for x in keep.glob('*.c')]
    print(label,p.stdout,flush=True)
    return p.stdout,programs


with tempfile.TemporaryDirectory() as tmp:
    folder=Path(tmp)
    for mode in ('off','builtin','eldarica'):
        text,files=run(mode,source,mode)
        assert ': choose: silver' in text and ': store: silver' in text
        assert sum('checked search' in f for f in files)==int(mode!='off')
        assert sum('checked store' in f for f in files)==int(mode!='off')
        assert not any('#define PORK_UNROLL ' in f for f in files)
    for label,bad in [('skip',source.replace('i == exclude || ','')),
                      ('index',source.replace('found = i;', 'found = i + 1;'))]:
        text,_=run(label,bad)
        assert ': choose: stone: not silver (error)' in text and 'postcondition' in text
    text,files=run('guard',source.replace('pos >= 8','pos > 8'))
    assert ': store: stone: not silver (error)' in text and 'index' in text
    assert any('checked store' in f for f in files)
    text,files=run('extra',source.replace('score = x;', 'score = x; ++exclude;'))
    assert not any('checked search' in f for f in files)
    for name,pred in [('false_base','(= b 0)'),('false_step','(= b (- 1))')]:
        text,files=run(name,source,'eldarica',pred)
        assert ': choose: silver' in text
        assert any('#define PORK_UNROLL ' in f and 'checked search' in f for f in files)
    for label,cmd in [('malformed','echo sat'),('unknown','echo unknown'),
                      ('unavailable','exit 127'),('timeout','sleep 4')]:
        text,files=run(label,source,'eldarica',command=cmd)
        assert ': choose: silver' in text and not any('checked search' in f for f in files)
