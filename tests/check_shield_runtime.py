"""pork's Shield runtime: built, proved for every length, linked and replayed."""
import importlib.util
import json
from pathlib import Path
import subprocess
import sys
import tempfile

builder = Path(__file__).resolve().parents[1] / "app/shield_build.py"


def call(*args, ok=True):
    p = subprocess.run([sys.executable, "-I", builder, *args], cwd=root, text=True, capture_output=True)
    assert p.returncode == (0 if ok else 1), p.stderr
    return p.stdout if ok else p.stderr


with tempfile.TemporaryDirectory() as tmp:
    root = Path(tmp)
    plan = root / "plan.json"
    # pork's runtime: assert, a struct copy (memcpy) and memmove without a C
    # library, each body proved for every length and calling nothing.
    (root / "main.c").write_text(
        "#include <assert.h>\n#include <string.h>\nstruct big { int v[32]; };\n"
        "int main(void) { struct big a = {0}; a.v[3] = 1; struct big b = a;\n"
        "  int buf[4] = {1, 2, 3, 4}; memmove(buf, buf + 1, 3 * sizeof buf[0]);\n"
        "  assert(buf[0] == 2 && b.v[3] == 1); return 0; }\n")
    plan.write_text(json.dumps(dict(language="c11", sources=["main.c"])))
    assert 'add "runtime": true' in call("bare", "--build", plan, ok=False)
    plan.write_text(json.dumps(dict(language="c11", sources=["main.c"], runtime=True)))
    call("runtime", "--build", plan)
    subprocess.run([root / "runtime/product"], check=True, timeout=5)
    rt = json.loads(call("runtime"))["runtime"]
    assert sorted(rt["functions"]) == ["__assert_fail", "memcpy", "memmove", "memset"]
    assert "-ffreestanding" in rt["command"] and rt["prover"]
    path = root / "runtime" / "runtime.o"
    original = path.read_bytes()
    path.write_bytes(b"changed")
    call("runtime", ok=False)
    path.write_bytes(original)
    plan.write_text(json.dumps(dict(language="c11", sources=["main.c"], runtime="yes")))
    assert "runtime is true or false" in call("yes", "--build", plan, ok=False)

    # SHD-7: the builder follows __assert_fail's own instructions from its
    # entry. A ud2 in memset does not stand for it: one that returns, or
    # traps on one path only, is refused; the epilogue -O0 writes behind
    # the ud2 is never reached.
    spec = importlib.util.spec_from_file_location("shield_build", builder)
    shield_build = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(shield_build)
    body = ("#include <stddef.h>\n"
            "void *memcpy(void *d, const void *s, size_t n) { (void)s; (void)n; return d; }\n"
            "void *memmove(void *d, const void *s, size_t n) { (void)s; (void)n; return d; }\n"
            "void *memset(void *d, int c, size_t n) { (void)c; if (n > 1000000) __builtin_trap(); return d; }\n"
            "@ASSERT@\nint main(void) { return 0; }\n")
    head = "void __assert_fail(const char *a, const char *f, unsigned l, const char *fn) "
    for name, text, refused in (
            ("traps", "_Noreturn " + head + "{ (void)a; (void)f; (void)l; (void)fn; __builtin_trap(); }", None),
            ("returns", head + "{ (void)a; (void)f; (void)l; (void)fn; }", "can return"),
            ("one_path", head + "{ (void)a; (void)f; (void)fn; if (l == 7) __builtin_trap(); }", "can return"),
            # loop branches without a j: its target, the ret, is a path.
            ("loop", "_Noreturn " + head + "{ (void)a; (void)f; (void)l; (void)fn;\n"
                     "  __asm__ volatile(\"mov $2, %%ecx\\n loop 1f\\n ud2\\n1: ret\" ::: \"ecx\");\n"
                     "  __builtin_trap(); }", "can return")):
        work = root / ("trap_" + name)
        work.mkdir()
        (work / "rt.c").write_text(body.replace("@ASSERT@", text))
        subprocess.run(["clang", "--target=x86_64-unknown-linux-gnu", "-O0", "-ffreestanding", "-nostdlib", "-static",
                        "-e", "main", "rt.c", "-o", "product"], cwd=work, check=True)
        try:
            shield_build.check_runtime_calls(work)
            assert refused is None, name
        except ValueError as error:
            assert refused is not None and refused in str(error), (name, error)
