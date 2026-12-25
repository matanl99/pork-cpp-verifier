"""STN-67: code in std's namespaces is the standard library's only in the
implementation's own headers. A header the command line names as a
system header (-isystem, as CMake gives a SYSTEM include directory) is
the program's: a specialization of a std template there is analysed as
it is with -I. Other code in such a header is not trusted silently: it
needs a trust file, as before."""
import os
import subprocess
import sys
import tempfile
from pathlib import Path

pork = str(Path(sys.argv[1]).resolve())

USE = """#include <algorithm>
#include <array>
#include "mine.hpp"
int order(std::array<Mine, 4>& a) {
  std::sort(a.begin(), a.end(), std::less<Mine>{});
  return a[0].v;
}
"""

SPECIALIZATION = """#pragma once
#include <functional>
inline int g_calls = 0;
struct Mine {{ int v; }};
template <> struct std::less<Mine> {{
  bool operator()(const Mine& a, const Mine& b) const {{ {body} }}
}};
"""


def verdicts(root, include, env=None):
    p = subprocess.run([pork, "--no-config", "--color=never", "use.cpp", "--", "-std=c++23", *include],
                       cwd=root, capture_output=True, text=True, env={**os.environ, **(env or {})})
    # Each verdict without its location: the header's path is spelled as
    # the include flag gives it, and the report orders by it.
    lines = [line for line in p.stdout.splitlines() if not line.startswith("pork:")]
    return "\n".join(sorted(line.split(": ", 1)[1] if ".cpp:" in line or ".hpp:" in line else line for line in lines))


with tempfile.TemporaryDirectory() as tmp:
    root = Path(tmp)
    (root / "third").mkdir()
    (root / "use.cpp").write_text(USE)
    cases = {
        # The item's case: a global written, and a <= order.
        "global": ("++g_calls; return a.v <= b.v;", "calls non-stone 'std::less<Mine>::operator()'"),
        # No strict weak order: STN-177 sees the comparator's body.
        "order": ("return a.v <= b.v;", "not a strict weak ordering (STN-177"),
        # A sound specialization stays Stone.
        "sound": ("return a.v < b.v;", "order: stone"),
    }
    for name, (body, expected) in cases.items():
        (root / "third" / "mine.hpp").write_text(SPECIALIZATION.format(body=body))
        quoted = verdicts(root, ["-Ithird"])
        # Every way to make it a system header that is not the
        # implementation's: only the directories the driver adds are.
        third = str(root / "third")
        for include, env in ((["-isystemthird"], None), (["-isystem", "third"], None), (["-isystem", third], None),
                             (["-cxx-isystem", "third"], None), (["-idirafter", "third"], None),
                             (["-iprefix", str(root) + "/", "-iwithprefix", "third"], None),
                             (["-Xclang", "-isystem", "-Xclang", "third"], None),
                             # cc1's own flags for the toolchain's directories,
                             # passed by the command line: still not the toolchain's.
                             (["-Xclang", "-internal-isystem", "-Xclang", "third"], None),
                             (["-Xclang", "-internal-externc-isystem", "-Xclang", third], None),
                             (["-Xclang=-internal-isystem", "-Xclang=third"], None),
                             (["-Ithird", "--system-header-prefix=mine.hpp"], None),
                             ([], {"CPLUS_INCLUDE_PATH": third})):
            system = verdicts(root, include, env)
            assert system == quoted, (name, include, env, system, quoted)
        assert expected in quoted, (name, quoted)

    # Other code in a system header the command line names is not
    # trusted for being there: a call needs a trust file.
    (root / "third" / "mine.hpp").write_text("#pragma once\ninline int g = 0;\n"
                                            "inline int bump(int x) { ++g; return x; }\n"
                                            "struct Mine { int v; };\n")
    (root / "use.cpp").write_text('#include "mine.hpp"\nint order(int x) { return bump(x); }\n')
    text = verdicts(root, ["-isystemthird"])
    assert "calls 'bump' with no definition in the analysed sources" in text, text

print("ok")
