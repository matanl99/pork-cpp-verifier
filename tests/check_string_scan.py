"""A guessed scan index must never supply a reachability witness or a diagnosis."""
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

if not shutil.which("cbmc"):
    sys.exit(77)

source = """
#include <string_view>
#include <string>
#include <cctype>
size_t skip(std::string_view s) { size_t pos=0; while(pos<s.size() && std::isspace(static_cast<unsigned char>(s[pos])) != 0) ++pos; return pos; }
size_t owned(const std::string& s) { size_t pos=0; while(pos<s.size() && s[pos]==' ') ++pos; return pos; }
size_t look(std::string_view s) { size_t pos=0; while(pos<s.size() && pos+1<s.size() && s[pos+1]==' ') ++pos; return pos; }
size_t bad(std::string_view s) { size_t pos=0; while(pos<s.size() && s[pos+1]==' ') ++pos; return pos; }
size_t inclusive(std::string_view s) { size_t pos=0; while(pos<=s.size() && s[pos]==' ') ++pos; return pos; }
size_t unguarded(std::string_view s) { size_t pos=0; while(s[pos]==' ') ++pos; return pos; }
size_t beyond(std::string_view s, size_t pos) { while(pos<s.size() && s[pos]==' ') ++pos; return pos; }
int after(std::string_view s) { size_t pos=0; while(pos<s.size() && s[pos]==' ') ++pos; return s[pos]; }
size_t grows(std::string_view s) { std::string out; size_t pos=0; while(pos<s.size() && s[pos]==' ') { out.push_back('a'); ++pos; } return out.size(); }
size_t alters(std::string s) { size_t pos=0; while(pos<s.size() && s[pos]==' ') { s.clear(); ++pos; } return pos; }
int ending(const std::string& s) { size_t pos=0; while(pos<s.size() && s[pos]==' ') ++pos; return s[pos]; }
void write(std::string& s) { size_t pos=0; while(pos<s.size() && s[pos]==' ') ++pos; s[pos]='a'; }
size_t wraps(std::string_view s) { size_t pos=~size_t{0}; while(pos<s.size() && s[pos]==' ') ++pos; return pos; }
"""
with tempfile.TemporaryDirectory() as t:
    src = Path(t) / 'scan.cpp'
    src.write_text(source)
    for mode in ('off', 'interval'):
        args = [sys.argv[1], '--silver', '--silver-prepass=' + mode, '--no-silver-cache',
                '--silver-induction-stats', '--silver-eva=false', '--silver-jobs=1',
                str(src), '--', '-std=c++23']
        out = subprocess.check_output(args, stderr=subprocess.STDOUT, text=True)
        for name in ('skip', 'owned', 'look', 'beyond', 'grows', 'alters', 'ending'):
            assert name + ': silver' in out, out
        for name in ('bad', 'inclusive', 'unguarded', 'after', 'write'):
            assert name + ': stone: not silver (error)' in out, out
        assert 'wraps: stone: not silver (model limit)' in out, out
        count = 9 if mode == 'interval' else 0
        assert f'induction: {count} of 13 loops matched' in out, out
