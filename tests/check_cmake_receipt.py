#!/usr/bin/env python3
"""Receipts in a CMake build (STN-228, cmake/Pork.cmake).

    check_cmake_receipt.py <pork> <tests/cmake_receipt> <pork's cmake dir>

The app fetches the library `clear` with FetchContent (a local source) and
links it; the library calls pork_receipt, the app pork_analyse. In two build
directories with different compiler flags, from empty, with parallel jobs:
  - building app_pork writes the receipt next to libclear.a first, and its
    SHA-256 is the one of that build's library file (the two differ),
  - the app's report: the call with a separate integer is Stone with the
    receipt, the one with an element of the vector it clears is rejected,
  - after a change of the library function (now not Stone) the next build
    of app_pork gives each configuration the new verdict,
  - a library file changed after its receipt was written, and a missing
    receipt, are errors when the app is analysed (exit 2).
Small generated projects check further forms:
  - a static and a shared library with the same name have a receipt each,
    in either build order, and the app gets the one it links,
  - the sources are chosen by language: `.C` and a LANGUAGE CXX property
    are analysed (also on a file without an extension), a file without an
    extension or language (LICENSE) is not, and a generator expression
    source gets a warning,
  - include(Pork) in two sibling directories, the library in one and the
    app in the other,
  - a change of a header in HEADERS writes the receipt again,
  - a library that links another with a receipt is analysed with it, in
    whatever order pork_receipt is called,
  - a link in a generator expression gives the receipt, and builds the
    library, only in the configurations where it holds,
  - a source added after pork_analyse, and one given by INTERFACE_SOURCES
    of a linked target, are analysed,
  - two libraries with receipts that link each other: no cycle in the
    build, a warning, and the app gets both receipts,
  - a link chosen through a property gives the receipt of the library it
    names,
  - with Unix Makefiles the receipt and the report are written too,
  - Ninja Multi-Config, Debug and Release in one build directory, with a
    library function that is Stone only without NDEBUG: each configuration
    has its own receipt (the SHA-256 of its own library file) and report,
    judged with its own compile commands only.
Exit 77 when cmake or ninja is missing.
"""
import hashlib
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

failures = []


def check(cond, what):
    if not cond:
        failures.append(what)


def sh(args, cwd):
    return subprocess.run(args, capture_output=True, text=True, cwd=cwd)


def verdict(report, name):
    m = re.search(r"^.*?:\d+:\d+: " + re.escape(name) + r": (.*)$", report, re.M)
    return m.group(1) if m else None


LEAF = {"lib.cpp": "int leaf(int a) { return a; }\n", "api.hpp": "int leaf(int);\n",
        "main.cpp": '#include "api.hpp"\nint client(int a) { return leaf(a); }\nint main() { return client(1); }\n'}


def small(d, name, files, top, pork, cmake_dir, build_type="Debug"):
    """A small project from files and the top CMakeLists.txt after project();
    configured in <name>/b. Returns (dir, run) where run(target) builds it."""
    root = d / name
    for f, body in files.items():
        (root / f).parent.mkdir(parents=True, exist_ok=True)
        (root / f).write_text(body)
    (root / "CMakeLists.txt").write_text("cmake_minimum_required(VERSION 3.28)\nproject(small CXX)\n" + top)
    p = sh(["cmake", "-S", ".", "-B", "b", "-G", "Ninja", f"-DCMAKE_BUILD_TYPE={build_type}",
            f"-DCMAKE_MODULE_PATH={cmake_dir}", f"-DPORK_EXECUTABLE={pork}"], root)
    check(p.returncode == 0, f"{name}: configure: {p.stdout}{p.stderr}")
    return root, lambda target: sh(["cmake", "--build", "b", "--target", target, "-j4"], root)


def report_of(root, name, rel="b/app.pork.txt"):
    path = root / rel
    check(path.exists(), f"{name}: no report {rel}")
    return path.read_text() if path.exists() else ""


def small_projects(d, pork, cmake_dir):
    # A static and a shared library with the same OUTPUT_NAME: a receipt
    # each, whichever is built last; the app links the static one.
    for order in (["leaf", "other"], ["other", "leaf"]):
        name = "collision-" + "-".join(order)
        root, run = small(d, name, LEAF,
                          "include(Pork)\nadd_library(leaf STATIC lib.cpp)\npork_receipt(leaf HEADERS api.hpp)\n"
                          "add_library(other SHARED lib.cpp)\nset_target_properties(other PROPERTIES OUTPUT_NAME leaf)\n"
                          "pork_receipt(other)\nadd_executable(app main.cpp)\ntarget_link_libraries(app PRIVATE leaf)\n"
                          "pork_analyse(app)\n", pork, cmake_dir)
        for t in [o + "_receipt" for o in order] + ["app_pork"]:
            p = run(t)
            check(p.returncode == 0, f"{name}: build {t}: {p.stdout}{p.stderr}")
        v = verdict(report_of(root, name), "client") or ""
        check(v.startswith("stone") and "receipt libleaf.a" in v, f"{name}: client: {v!r}")
        check((root / "b" / "libleaf.a.receipt").exists() and (root / "b" / "libleaf.so.receipt").exists(),
              f"{name}: not a receipt for each library file")


def sources_case(d, pork, cmake_dir):
    # Sources by language: `.C` is C++ to CMake, and so is a file whose
    # LANGUAGE property says so; a generator expression source is named.
    files = dict(LEAF, **{"extra.C": "int extra(int b) { return b; }\n",
                          "more.inc": "int more(int b) { return b + 1; }\n",
                          "cond.cpp": "int cond(int b) { return b; }\n",
                          "LICENSE": "sample\n", "bare": "int bare(int b) { return b; }\n"})
    root, run = small(d, "sources", files,
                      "include(Pork)\nadd_library(leaf STATIC lib.cpp)\npork_receipt(leaf HEADERS api.hpp)\n"
                      "set_source_files_properties(more.inc bare PROPERTIES LANGUAGE CXX)\n"
                      "add_executable(app main.cpp extra.C more.inc LICENSE bare $<$<CONFIG:Debug>:cond.cpp>)\n"
                      "target_link_libraries(app PRIVATE leaf)\npork_analyse(app)\n", pork, cmake_dir)
    p = sh(["cmake", "-S", ".", "-B", "b"], root)
    check("the source '$<$<CONFIG:Debug>:cond.cpp>' is a generator expression" in " ".join(p.stderr.split()),
          f"sources: no warning for a generator expression source: {p.stderr}")
    p = run("app_pork")
    check(p.returncode == 0, f"sources: build app_pork: {p.stdout}{p.stderr}")
    report = report_of(root, "sources")
    for name in ("client", "extra", "more", "bare"):
        check((verdict(report, name) or "").startswith("stone"), f"sources: {name}: {verdict(report, name)!r}")


def siblings_case(d, pork, cmake_dir):
    # include(Pork) in two sibling directories: the library in one, the app
    # in the other; each finds the script and has compile commands.
    files = dict(LEAF, **{"first/CMakeLists.txt": "include(Pork)\nadd_library(leaf STATIC ../lib.cpp)\n"
                                                    "pork_receipt(leaf HEADERS ../api.hpp)\n",
                          "second/CMakeLists.txt": "include(Pork)\nadd_executable(app ../main.cpp)\n"
                                                     "target_link_libraries(app PRIVATE leaf)\npork_analyse(app)\n"})
    root, run = small(d, "siblings", files, "add_subdirectory(first)\nadd_subdirectory(second)\n", pork, cmake_dir)
    p = run("app_pork")
    check(p.returncode == 0, f"siblings: build app_pork: {p.stdout}{p.stderr}")
    v = verdict(report_of(root, "siblings", "b/second/app.pork.txt"), "client") or ""
    check(v.startswith("stone") and "receipt libleaf.a" in v, f"siblings: client: {v!r}")


def header_case(d, pork, cmake_dir):
    # A public header only the app includes changes: the next build of
    # app_pork writes the receipt again instead of stopping on a stale one.
    root, run = small(d, "header", LEAF,
                      "include(Pork)\nadd_library(leaf STATIC lib.cpp)\npork_receipt(leaf HEADERS api.hpp)\n"
                      "add_executable(app main.cpp)\ntarget_link_libraries(app PRIVATE leaf)\npork_analyse(app)\n",
                      pork, cmake_dir)
    p = run("app_pork")
    check(p.returncode == 0, f"header: first build: {p.stdout}{p.stderr}")
    (root / "api.hpp").write_text("int leaf(int);  // updated\n")
    p = run("app_pork")
    check(p.returncode == 0, f"header: build after the change: {p.stdout}{p.stderr}")
    v = verdict(report_of(root, "header"), "client") or ""
    check(v.startswith("stone") and "receipt libleaf.a" in v, f"header: client: {v!r}")


def chain_case(d, pork, cmake_dir):
    # app links mid, mid links leaf; mid calls pork_receipt before leaf
    # does. mid's receipt is written with leaf's, after it.
    files = dict(LEAF, **{"mid.cpp": '#include "api.hpp"\nint middle(int x) { return leaf(x); }\n',
                          "main.cpp": "int middle(int);\nint client(int a) { return middle(a); }\n"
                                      "int main() { return client(1); }\n"})
    root, run = small(d, "chain", files,
                      "include(Pork)\nadd_library(mid STATIC mid.cpp)\npork_receipt(mid)\n"
                      "add_library(leaf STATIC lib.cpp)\npork_receipt(leaf HEADERS api.hpp)\n"
                      "target_link_libraries(mid PUBLIC leaf)\nadd_executable(app main.cpp)\n"
                      "target_link_libraries(app PRIVATE mid)\npork_analyse(app)\n", pork, cmake_dir)
    p = run("app_pork")
    check(p.returncode == 0, f"chain: build app_pork: {p.stdout}{p.stderr}")
    mid = (root / "b" / "libmid.a.receipt.txt").read_text() if (root / "b" / "libmid.a.receipt.txt").exists() else ""
    v = verdict(mid, "middle") or ""
    check(v.startswith("stone") and "receipt libleaf.a" in v, f"chain: middle in mid's receipt: {v!r}")
    v = verdict(report_of(root, "chain"), "client") or ""
    check(v.startswith("stone") and "receipt libmid.a" in v, f"chain: client: {v!r}")


def genex_case(d, pork, cmake_dir):
    # A link in a generator expression: the receipt goes with the link, in
    # the configurations where it holds, and the build waits for it there
    # only: a library left out of ALL is not built where it is not linked.
    top = ("include(Pork)\nadd_library(leaf STATIC EXCLUDE_FROM_ALL lib.cpp)\npork_receipt(leaf HEADERS api.hpp)\n"
           "add_executable(app main.cpp)\ntarget_link_libraries(app PRIVATE $<$<CONFIG:Debug>:leaf>)\n"
           "pork_analyse(app)\n")
    for build_type, receipt in (("Debug", True), ("Release", False)):
        name = "genex-" + build_type
        root, run = small(d, name, LEAF, top, pork, cmake_dir, build_type)
        p = run("app_pork")
        check(p.returncode == 0, f"{name}: build app_pork: {p.stdout}{p.stderr}")
        check((root / "b" / "libleaf.a").exists() == receipt, f"{name}: libleaf.a built: {not receipt}")
        p = sh(["ninja", "-C", "b", "-t", "query", "all"], root)
        check(p.returncode == 0 and "leaf_receipt" not in p.stdout, f"{name}: leaf_receipt in all: {p.stdout}")
        v = verdict(report_of(root, name), "client") or ""
        if receipt:
            check(v.startswith("stone") and "receipt libleaf.a" in v, f"{name}: client: {v!r}")
        else:
            check(v.startswith("not-stone: calls 'leaf' with no definition"), f"{name}: client: {v!r}")


def late_case(d, pork, cmake_dir):
    # A source added after pork_analyse, and one an INTERFACE target gives
    # through another (INTERFACE_SOURCES, $<BUILD_INTERFACE:...>): both are
    # compiled into the app, so both are analysed.
    files = dict(LEAF, **{"late.cpp": "int late(int b) { return b; }\n",
                          "given.cpp": "int given(int b) { return b; }\n"})
    root, run = small(d, "late", files,
                      "include(Pork)\nadd_library(leaf STATIC lib.cpp)\npork_receipt(leaf HEADERS api.hpp)\n"
                      "add_executable(app main.cpp)\npork_analyse(app)\ntarget_sources(app PRIVATE late.cpp)\n"
                      "add_library(giver INTERFACE)\n"
                      "target_sources(giver INTERFACE $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/given.cpp>)\n"
                      "add_library(through INTERFACE)\ntarget_link_libraries(through INTERFACE giver)\n"
                      "target_link_libraries(app PRIVATE leaf through)\n", pork, cmake_dir)
    p = run("app_pork")
    check(p.returncode == 0, f"late: build app_pork: {p.stdout}{p.stderr}")
    report = report_of(root, "late")
    for name in ("client", "late", "given"):
        check((verdict(report, name) or "").startswith("stone"), f"late: {name}: {verdict(report, name)!r}")


def cycle_case(d, pork, cmake_dir):
    # Two static libraries with receipts that link each other: the project
    # is generated (no cycle between the receipt targets), with a warning,
    # and the app gets both receipts.
    files = dict(LEAF, **{"mid.cpp": "int middle(int x) { return x; }\n",
                          "main.cpp": '#include "api.hpp"\nint middle(int);\n'
                                      "int client(int a) { return leaf(middle(a)); }\nint main() { return client(1); }\n"})
    root, run = small(d, "cycle", files,
                      "include(Pork)\nadd_library(leaf STATIC lib.cpp)\nadd_library(mid STATIC mid.cpp)\n"
                      "target_link_libraries(leaf PUBLIC mid)\ntarget_link_libraries(mid PUBLIC leaf)\n"
                      "pork_receipt(mid)\npork_receipt(leaf HEADERS api.hpp)\nadd_executable(app main.cpp)\n"
                      "target_link_libraries(app PRIVATE mid)\npork_analyse(app)\n", pork, cmake_dir)
    p = sh(["cmake", "-S", ".", "-B", "b"], root)
    check(p.returncode == 0 and "'leaf' and 'mid' link each other" in " ".join(p.stderr.split()),
          f"cycle: configure: {p.returncode}: {p.stderr}")
    p = run("app_pork")
    check(p.returncode == 0, f"cycle: build app_pork: {p.stdout}{p.stderr}")
    v = verdict(report_of(root, "cycle"), "client") or ""
    check(v.startswith("stone") and "receipt libleaf.a" in v and "receipt libmid.a" in v, f"cycle: client: {v!r}")


def property_case(d, pork, cmake_dir):
    # A link chosen through a property ($<TARGET_PROPERTY:app,MYLIB>): the
    # receipt of the library it names, and not of another one.
    files = dict(LEAF, **{"other.cpp": "int other(int a) { return a; }\n"})
    root, run = small(d, "property", files,
                      "include(Pork)\nadd_library(leaf STATIC lib.cpp)\npork_receipt(leaf HEADERS api.hpp)\n"
                      "add_library(other STATIC other.cpp)\npork_receipt(other)\nadd_executable(app main.cpp)\n"
                      "set_property(TARGET app PROPERTY MYLIB leaf)\n"
                      "target_link_libraries(app PRIVATE \"$<TARGET_PROPERTY:app,MYLIB>\")\npork_analyse(app)\n",
                      pork, cmake_dir)
    p = run("app_pork")
    check(p.returncode == 0, f"property: build app_pork: {p.stdout}{p.stderr}")
    v = verdict(report_of(root, "property"), "client") or ""
    check(v.startswith("stone") and "receipt libleaf.a" in v, f"property: client: {v!r}")
    check(not (root / "b" / "libother.a").exists(), "property: libother.a built for the app")


def makefiles_case(d, pork, cmake_dir):
    # Make does not make the directory of a custom command's OUTPUT.
    if shutil.which("make") is None:
        return
    root = d / "makefiles"
    shutil.copytree(d / "app", root / "app")
    shutil.copytree(d / "clear", root / "clear")
    cpp = root / "clear" / "src" / "clear.cpp"  # without the static counter main() added
    cpp.write_text(cpp.read_text().replace("  static int calls = 0;\n  calls = calls + 1;\n", ""))
    p = sh(["cmake", "-S", "app", "-B", "b", "-G", "Unix Makefiles", "-DCMAKE_BUILD_TYPE=Release",
            f"-DCMAKE_MODULE_PATH={cmake_dir}", f"-DPORK_EXECUTABLE={pork}", f"-DCLEAR_SOURCE_DIR={root / 'clear'}"],
           root)
    check(p.returncode == 0, f"makefiles: configure: {p.stdout}{p.stderr}")
    p = sh(["cmake", "--build", "b", "--target", "app_pork", "-j4"], root)
    check(p.returncode == 0, f"makefiles: build app_pork: {p.stdout}{p.stderr}")
    v = verdict(report_of(root, "makefiles"), "separate") or ""
    check(v.startswith("stone") and "receipt libclear.a" in v, f"makefiles: separate: {v!r}")


def multi_config_case(d, pork, cmake_dir):
    # Debug and Release in one build directory. Release (NDEBUG) counts the
    # calls in a static variable, so its library function is not Stone:
    # analysed with the other configuration's commands too, the two would
    # share a verdict.
    root = d / "multi"
    shutil.copytree(d / "app", root / "app")
    shutil.copytree(d / "clear", root / "clear")
    (root / "clear" / "src" / "clear.cpp").write_text(
        '#include "clear.hpp"\n\nnamespace clear {\n\nint clear_and_read(std::vector<int>& v, const int& keep) {\n'
        "#ifdef NDEBUG\n  static int calls = 0;\n  calls = calls + 1;\n#endif\n  v.clear();\n  return keep;\n}\n\n"
        "}  // namespace clear\n")
    p = sh(["cmake", "-S", "app", "-B", "b", "-G", "Ninja Multi-Config", f"-DCMAKE_MODULE_PATH={cmake_dir}",
            f"-DPORK_EXECUTABLE={pork}", f"-DCLEAR_SOURCE_DIR={root / 'clear'}"], root)
    check(p.returncode == 0, f"multi: configure: {p.stdout}{p.stderr}")
    expected = {"Debug": "stone", "Release": "not-stone: calls 'clear::clear_and_read', which the receipt of "
                                             "libclear.a gives not-stone"}
    for config, want in expected.items():
        p = sh(["cmake", "--build", "b", "--config", config, "--target", "app_pork", "-j4"], root)
        check(p.returncode == 0, f"multi {config}: build app_pork: {p.stdout}{p.stderr}")
    for config, want in expected.items():
        lib = root / "b" / "_deps" / "clear-build" / config / "libclear.a"
        receipt = Path(str(lib) + ".receipt")
        check(lib.exists() and receipt.exists(), f"multi {config}: no libclear.a or its receipt")
        if lib.exists() and receipt.exists():
            sha = hashlib.sha256(lib.read_bytes()).hexdigest()
            check(f"\nlibrary libclear.a sha256 {sha}\n" in receipt.read_text(),
                  f"multi {config}: the receipt is not for this configuration's library file")
        report = report_of(root, f"multi {config}", f"b/{config}/app.pork.txt")
        check("Processing file" not in report or "(2/" not in report,
              f"multi {config}: a file analysed more than once: {report}")
        v = verdict(report, "separate") or ""
        check(v.startswith(want), f"multi {config}: separate: {v!r}")


def main():
    if shutil.which("cmake") is None or shutil.which("ninja") is None:
        print("cmake_receipt: SKIP (no cmake or ninja)")
        return 77
    pork, src, cmake_dir = (str(Path(a).resolve()) for a in sys.argv[1:4])
    configs = {"release": ["-DCMAKE_BUILD_TYPE=Release", "-DCMAKE_CXX_FLAGS=-O2"],
               "debug": ["-DCMAKE_BUILD_TYPE=Debug", "-DCMAKE_CXX_FLAGS=-O0 -DCLEAR_CHECKED=1"]}
    with tempfile.TemporaryDirectory() as tmp:
        d = Path(tmp)
        shutil.copytree(Path(src) / "clear", d / "clear")
        shutil.copytree(Path(src) / "app", d / "app")
        hashes = {}
        for name, flags in configs.items():
            b = d / f"build-{name}"
            p = sh(["cmake", "-S", "app", "-B", str(b), "-G", "Ninja", *flags, f"-DCMAKE_MODULE_PATH={cmake_dir}",
                    f"-DPORK_EXECUTABLE={pork}", f"-DCLEAR_SOURCE_DIR={d / 'clear'}"], d)
            check(p.returncode == 0, f"{name}: configure: {p.stdout}{p.stderr}")
            p = sh(["cmake", "--build", str(b), "--target", "app_pork", "-j4"], d)
            check(p.returncode == 0, f"{name}: build app_pork: {p.stdout}{p.stderr}")
            lib = b / "_deps" / "clear-build" / "libclear.a"
            receipt = b / "_deps" / "clear-build" / "libclear.a.receipt"
            check(lib.exists() and receipt.exists(), f"{name}: no libclear.a or libclear.a.receipt")
            if not (lib.exists() and receipt.exists()):
                continue
            sha = hashlib.sha256(lib.read_bytes()).hexdigest()
            hashes[name] = sha
            check(f"\nlibrary libclear.a sha256 {sha}\n" in receipt.read_text(),
                  f"{name}: the receipt is not for this build's library file")
            check(re.search(r"^header .*clear\.hpp sha256 [0-9a-f]{64}$", receipt.read_text(), re.M) is not None,
                  f"{name}: the receipt names no header")
            report = (b / "app.pork.txt").read_text() if (b / "app.pork.txt").exists() else ""
            v = verdict(report, "separate") or ""
            check(v.startswith("stone") and "receipt libclear.a" in v, f"{name}: separate: {v!r}")
            v = verdict(report, "overlapping") or ""
            check(v.startswith("not-stone: loans: operands 'v' and 'v[*]' of the call to 'clear::clear_and_read'"),
                  f"{name}: overlapping: {v!r}")
        check(len(set(hashes.values())) == len(configs), f"the two builds have the same library file: {hashes}")

        # The library function changes: a static counter makes it not Stone.
        cpp = d / "clear" / "src" / "clear.cpp"
        cpp.write_text(cpp.read_text().replace("  v.clear();", "  static int calls = 0;\n  calls = calls + 1;\n  v.clear();"))
        for name in configs:
            b = d / f"build-{name}"
            p = sh(["cmake", "--build", str(b), "--target", "app_pork", "-j4"], d)
            check(p.returncode == 0, f"{name}: rebuild app_pork: {p.stdout}{p.stderr}")
            report = (b / "app.pork.txt").read_text() if (b / "app.pork.txt").exists() else ""
            v = verdict(report, "separate") or ""
            check(v.startswith("not-stone: calls 'clear::clear_and_read', which the receipt of libclear.a gives "
                               "not-stone"), f"{name}: separate after the change: {v!r}")

        # A library file changed after its receipt, and a missing receipt.
        b = d / "build-release"
        lib = b / "_deps" / "clear-build" / "libclear.a"
        receipt = b / "_deps" / "clear-build" / "libclear.a.receipt"
        args = [pork, "--color=never", f"--receipt={receipt}", "-p", str(b), str(d / "app" / "main.cpp")]
        with open(lib, "ab") as f:
            f.write(b"\n")
        p = sh(args, d)
        check(p.returncode == 2 and "its SHA-256 differs" in p.stderr, f"stale receipt: exit {p.returncode}: {p.stderr}")
        receipt.unlink()
        p = sh(args, d)
        check(p.returncode == 2 and "cannot read the file" in p.stderr, f"missing receipt: exit {p.returncode}: {p.stderr}")

        small_projects(d, pork, cmake_dir)
        sources_case(d, pork, cmake_dir)
        siblings_case(d, pork, cmake_dir)
        header_case(d, pork, cmake_dir)
        chain_case(d, pork, cmake_dir)
        genex_case(d, pork, cmake_dir)
        late_case(d, pork, cmake_dir)
        cycle_case(d, pork, cmake_dir)
        property_case(d, pork, cmake_dir)
        makefiles_case(d, pork, cmake_dir)
        multi_config_case(d, pork, cmake_dir)

    for f in failures:
        print("FAIL " + f)
    print("cmake_receipt: " + ("FAIL" if failures else "PASS"))
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
