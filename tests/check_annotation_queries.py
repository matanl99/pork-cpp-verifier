#!/usr/bin/env python3
"""The adapter knows pork's annotations one way (STN-256).

Pork's annotations are the enum Annotation (adapters/clang/PorkHeader.hpp);
their texts stand only in PorkHeader.cpp, which alone reads an attribute's
annotation (hasAnnotation, isAnnotation). A misspelled enum value does not
compile; a string "pork::..." (or the C header's "pork_detail_...") or a
direct read of an annotation elsewhere would go around both and is found by
no other test. What a text search cannot find: such a name put together
from pieces, or a short name ("pre") compared together with a separate
check of the namespace. Review those by hand.

Usage: check_annotation_queries.py <adapters directory>
       check_annotation_queries.py --self-test
"""

import pathlib
import re
import sys

NAME = re.compile(r'"pork(?:::|_detail_)[a-z_]*"')
ANNOTATION = re.compile(r'getAnnotation\(\)')
HOME = "clang/PorkHeader.cpp"
SUFFIXES = {".cpp", ".hpp", ".h", ".inc", ".in"}


def problems(rel, text):
    if rel == HOME:
        return []
    out = []
    for n, line in enumerate(text.splitlines(), 1):
        if NAME.search(line):
            out.append(f"{rel}:{n}: names a pork annotation by its text; use Annotation: {line.strip()}")
        elif ANNOTATION.search(line):
            out.append(f"{rel}:{n}: reads an annotation directly; use isAnnotation or hasAnnotation: {line.strip()}")
    return out


def self_test():
    bad = [
        ('clang/X.cpp', 'if (f->getQualifiedNameAsString() == "pork::depends") return;'),
        ('clang/X.cpp', 'if (hasAnnotation(*f, "pork::post")) return;'),
        ('clang/X.cpp', 'if (a->getAnnotation() == text) return true;'),
        ('clang/X.cpp', 'if (f->getName() == "pork_detail_pre") return;'),
        ('clang/X.cpp', 'if (f->getQualifiedNameAsString().starts_with("pork::")) return;'),
        ('clang/QueuePorts.hpp', 'if (a->getAnnotation() == "pork::queue") return true;'),
    ]
    good = [
        ('clang/X.cpp', 'if (hasAnnotation(*f, Annotation::depends)) return;'),
        ('clang/QueuePorts.hpp', '      if (isAnnotation(*a, Annotation::queue)) return true;'),
        ('clang/X.cpp', 'if (rd->getQualifiedNameAsString() == "std::unique_ptr") return;'),
        (HOME, '    case Annotation::pre: return "pork::pre";'),
    ]
    ok = all(problems(f, t) for f, t in bad) and not any(problems(f, t) for f, t in good)
    print("self-test", "OK" if ok else "FAILED")
    return 0 if ok else 1


def main():
    if sys.argv[1:] == ["--self-test"]:
        return self_test()
    if len(sys.argv) != 2:
        print(__doc__)
        return 2
    root = pathlib.Path(sys.argv[1])
    found = []
    for p in sorted(root.rglob("*")):
        if p.is_file() and p.suffix in SUFFIXES:
            found += problems(p.relative_to(root).as_posix(), p.read_text(errors="replace"))
    for line in found:
        print(line)
    print(f"{len(found)} problems")
    return 1 if found else 0


if __name__ == "__main__":
    sys.exit(main())
