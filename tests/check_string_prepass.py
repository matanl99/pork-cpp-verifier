"""Input restrictions may never change the domain or turn a miss into Silver."""
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

if not shutil.which("cbmc"):
    sys.exit(77)

source = """
#include <string>
#include <string_view>
int owned(const std::string& s) { return s[s.size()]; }
int past(std::string_view v) { return v[v.size()]; }
int nul(std::string_view v) { return 1 / !(v.size() == 3 && v[1] == 0 && v[2] == '/'); }
int byte(const std::string& s) { return 1 / !(s.size() == 2 && (unsigned char)s[1] == 195); }
int separator(std::string_view v) { return 1 / !(v.size() == 5 && v[4] == ':'); }
int scan(std::string_view v) {
  size_t i = 0;
  while (i < v.size() && v[i] != 0) ++i;
  return v[i];
}
int hex(std::string_view s) { return 1 / !(s.size() == 1 && s[0] == 'F'); }
int digit(std::string_view s) { return s.size() && s[0] >= '0' && s[0] <= '9' ? 1 / (s[0] - '5') : 0; }
int xml(std::string_view s) { return 1 / !(s.size() == 2 && s[0] == '?' && s[1] == '>'); }
int utf(std::string_view s) { return 1 / !(s.size() == 2 && (unsigned char)s[0] == 195 && (unsigned char)s[1] == 169); }
"""
with tempfile.TemporaryDirectory() as t:
    src = Path(t) / 'strings.cpp'
    src.write_text(source)
    for mode in ('off', 'samples'):
        args = [sys.argv[1], '--silver', '--silver-prepass=' + mode, '--no-silver-cache',
                '--silver-eva=false', '--silver-jobs=1', str(src), '--', '-std=c++23']
        out = subprocess.check_output(args, stderr=subprocess.STDOUT, text=True)
        assert 'owned: silver' in out, out
        for name in ('past', 'nul', 'byte', 'separator', 'scan', 'hex', 'digit', 'xml', 'utf'):
            assert name + ': stone: not silver (error)' in out, out
        if mode == 'samples':
            assert 'prepass samples' in out and ', 0 probes' not in out, out
