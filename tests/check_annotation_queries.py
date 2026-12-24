#!/usr/bin/env python3
"""The adapter knows pork's annotations one way (STN-256).

A function is one of pork's contract functions, trusted, stone ... when
hasAnnotation (adapters/clang/PorkHeader.cpp) says so: by the annotation,
and for a contract marker only as written in pork's own header. A comparison
of a function's name with pork's names or a direct read of an annotation
elsewhere goes around that and is found by no other test.

What it finds: a name compared with a string "pork::..." or "pork_detail_..."
(==, != or starts_with, either side, also across lines), and getAnnotation()
outside the reads listed below. What a text search cannot find: a name kept
in a variable or a set and compared later, or a short name ("pre") compared
together with a separate check of the namespace. Review those by hand.

Usage: check_annotation_queries.py <adapters directory>
       check_annotation_queries.py --self-test
"""

import pathlib
import re
import sys

PORK = r'"pork(?:::|_detail_)[a-z_]*"'
NAME = re.compile(
    r'(?:get(?:Qualified)?NameAsString\(\)|getName\(\))\s*(?:[!=]=\s*' + PORK + r'|\.\s*starts_with\s*\(\s*' + PORK + r')'
    r'|' + PORK + r'\s*[!=]=\s*[\w>.-]*(?:get(?:Qualified)?NameAsString|getName)\(\)',
    re.S)
ANNOTATION = re.compile(r'getAnnotation\(\)')

# Direct reads of an annotation that are not about functions, with the reason.
ALLOWED = {
    ("clang/PorkHeader.cpp", 'std::string_view(a->getAnnotation()) == annotation'):
        "hasAnnotation itself",
    ("clang/QueuePorts.hpp", 'a->getAnnotation() == "pork::queue"'):
        "PORK_QUEUE marks a class, not a function",
    ("clang/ClangFactsSource.cpp", 'attr->getAnnotation() != "pork::equivalent"'):
        "PORK_EQUIVALENT: reads the reference function's argument of the attribute",
}

SUFFIXES = {".cpp", ".hpp", ".h", ".inc", ".in"}


def problems(rel, text):
    out = []
    for m in NAME.finditer(text):
        n = text.count("\n", 0, m.start()) + 1
        out.append(f"{rel}:{n}: compares a name with pork's; use hasAnnotation: {' '.join(m.group(0).split())}")
    for n, line in enumerate(text.splitlines(), 1):
        if ANNOTATION.search(line) and not any(rel == f and s in line for f, s in ALLOWED):
            out.append(f"{rel}:{n}: reads an annotation directly; use hasAnnotation: {line.strip()}")
    return out


def self_test():
    bad = [
        ('clang/X.cpp', 'if (f->getQualifiedNameAsString() == "pork::depends") return;'),
        ('clang/X.cpp', 'if (f->getNameAsString() != "pork::pre") return;'),
        ('clang/X.cpp', 'if (f->getQualifiedNameAsString() ==\n    "pork::depends_result") return;'),
        ('clang/X.cpp', 'if ("pork::post" == f->getQualifiedNameAsString()) return;'),
        ('clang/X.cpp', 'if (f->getQualifiedNameAsString().starts_with("pork::")) return;'),
        ('clang/X.cpp', 'if (f->getName() == "pork_detail_pre") return;'),
        ('clang/X.cpp', 'if (a->getAnnotation() == "pork::post") return true;'),
        ('clang/QueuePorts.hpp', 'if (a->getAnnotation() == "pork::pre") return true;'),
    ]
    good = [
        ('clang/X.cpp', 'if (hasAnnotation(*f, "pork::depends")) return;'),
        ('clang/QueuePorts.hpp', '      if (a->getAnnotation() == "pork::queue") return true;'),
        ('clang/X.cpp', 'if (rd->getQualifiedNameAsString() == "std::unique_ptr") return;'),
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
