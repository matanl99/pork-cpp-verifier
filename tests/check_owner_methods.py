"""Check ownership invariants using ordinary Stone verdicts."""
from pathlib import Path
import subprocess
import sys
import tempfile

root = Path(__file__).resolve().parents[1]
cases = {
    "Original": "",
    "DtorIf": "~X() { if (p) delete p; }",
    "Early": "~X() { if (!p) return; delete p; }",
    "Reset": "void reset() { delete p; p = nullptr; }",
    "Replace": "void reset(int v) { int* n = new int(v); delete p; p = n; }",
    "Renew": "void renew() { delete p; p = nullptr; p = new int(0); }",
    "Release": "int* release() { return std::exchange(p, nullptr); }",
    "Swap": "void swap(X& o) { std::swap(p, o.p); }",
    "MoveSwap": "X& operator=(X&& o) { std::swap(p, o.p); return *this; }",
    "ViaTemp": "X& operator=(X&& o) { int* n = std::exchange(o.p, nullptr); delete p; p = n; return *this; }",
    "Guard": "X& operator=(X&& o) { if (this != &o) { delete p; p = std::exchange(o.p, nullptr); } return *this; }",
    "Default": "X() = default;",
    "Twice": "~X() { delete p; delete p; }",
    "Leak": "void lose() { p = nullptr; }",
    "Throw": "void reset(int v) { delete p; p = new int(v); }",
    "ThrowAfterDelete": "void reset() { delete p; throw 1; }",
    "ThrowWithTemp": "void reset() { int* n = std::exchange(p, nullptr); throw 1; }",
    "CtorPeer": "X(X& o, int) : p(nullptr) { delete o.p; throw 1; }",
    "ThrowWithPeer": "void change(X& o) { delete o.p; throw 1; }",
    "Self": "X& operator=(X&& o) { delete p; p = std::exchange(o.p, nullptr); return *this; }",
    "Copy": "void copy(X& o) { p = o.p; }",
    "Dangling": "void bad() { delete p; if (p) p = nullptr; }",
    "Forgot": "~X() {}",
    "OnlyNull": "~X() { if (!p) delete p; }",
    "Missing": "X() {}",
    "Escape": "int** address() { return &p; }",
    "ReadFreed": "int bad() { delete p; return *p; }",
    "Join": "void bad() { if (p) delete p; }",
    "Skip": "void bad() { delete p; return; p = nullptr; }",
    "Unused": "void bad() { int* n = std::exchange(p, nullptr); }",
}
errors = {
    "Renew": "exceptional exit changes owner occupancy",
    "ThrowWithTemp": "no normal owner exit",
    "Twice": "released", "Leak": "overwrite", "Throw": "exceptional exit",
    "Self": "self-move", "Copy": "untracked", "Dangling": "released",
    "OnlyNull": "OnlyNull::~OnlyNull: exit:", "Missing": "uninitialized", "Escape": "untracked",
    "Unused": "temporary", "ReadFreed": "released", "Join": "released",
    "CtorPeer": "source possibly released",
    "Skip": "released", "ThrowAfterDelete": "exceptional exit", "ThrowWithPeer": "source possibly released",
}


def definition(name, body):
    dtor = "" if "~X" in body else "~X() { delete p; }"
    init = " = nullptr" if name == "Default" else ""
    return f"""class X {{
    int* p{init};
public:
    explicit X(int v) : p(new int(v)) {{}}
    X(const X&) = delete;
    X& operator=(const X&) = delete;
    {dtor}
    {body}
}};
""".replace("X", name)


def run(file):
    cmd = [sys.argv[1], "--jobs=1", "--no-warnings", "--color=never", "--trust",
           str(root / "tests/unique_owner/unique_owner.trust"), str(file), "--", "-std=c++23"]
    return subprocess.run(cmd, capture_output=True, text=True, timeout=20)


# Neither field outlives failed construction. A leak on that path is
# outside Stone's guarantee. The Throw case has a surviving receiver.
pair = """
class Pair {
    int* first;
    int* second;
public:
    Pair() : first(new int(1)), second(new int(2)) {}
    Pair(Pair&&) = delete;
    ~Pair() { delete first; delete second; }
};
"""

with tempfile.TemporaryDirectory() as tmp:
    path = Path(tmp) / "owners.cpp"
    path.write_text("#include <utility>\n" + "".join(definition(k, v) for k, v in cases.items()) + pair)
    result = run(path)
    assert result.returncode in (0, 1), result
    for name in [*cases, "Pair"]:
        lines = [line for line in result.stdout.splitlines()
                 if line.partition(": ")[2].startswith(name + "::")]
        assert lines, (name, result.stderr)
        if name == "Forgot":
            # Without any delete, the pointer can be an observing field.
            # The allocation must still be rejected at its source.
            assert any("Forgot::Forgot: not-stone: new-expression" in line for line in lines), lines
            continue
        for line in lines:
            if name in errors:
                assert ": not-stone:" in line and errors[name] in line, line
            else:
                assert ": stone" in line, line
