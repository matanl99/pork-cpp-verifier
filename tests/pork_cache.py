"""A shared pork pass for the corpus tests.

Several tests run pork over the whole corpus (check_corpus, check_reasons,
check_runtime, check_constexpr, check_analyzer). When they run the same
command on the same inputs, the output is the same, so `run()` keeps it in a
cache and the next test reads it instead of running pork again.

The key is everything the output depends on:
  - the pork binary (its content);
  - the arguments, in order;
  - the content of every file named in the arguments, and of the headers
    (.h, .hpp) in the directory of each such file;
  - the trees pork reads at run time: the repository's contracts/ and
    summaries/, and every -I directory;
  - the environment variables that start with PORK_.

Only commands with --no-config can be cached. Local TOML files are not in the key.
Not cached: a run of Silver (`--silver`: the provers have time limits and
their own cache) and a run that writes a file (`--reasons-out=`). Set
PORK_TEST_CACHE=off to run every command, or to a directory to keep the cache
there (default: test-cache/ next to the pork binary). Entries older than two
days are removed.
"""
import hashlib
import json
import os
import subprocess
import tempfile
import threading
import time
from functools import cache
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
MAX_AGE = 2 * 24 * 3600
_lock = threading.Lock()
_pruned = set()


@cache
def _file_digest(path, mtime_ns, size):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            h.update(block)
    return h.hexdigest()


def _digest(path):
    st = os.stat(path)
    return _file_digest(str(path), st.st_mtime_ns, st.st_size)


def _tree(root):
    """Digest of every file under root (names and content)."""
    h = hashlib.sha256()
    root = Path(root)
    if root.is_dir():
        for p in sorted(root.rglob("*")):
            if p.is_file() and "__pycache__" not in p.parts:
                h.update(str(p.relative_to(root)).encode() + b"\0" + _digest(p).encode())
    return h.hexdigest()


@cache
def _header_list(directory, mtime_ns):
    # The directory's mtime changes when an entry is added or removed.
    return tuple(sorted(p for p in Path(directory).iterdir() if p.suffix in (".h", ".hpp") and p.is_file()))


def _headers(directory):
    h = hashlib.sha256()
    for p in _header_list(str(directory), os.stat(directory).st_mtime_ns):
        h.update(p.name.encode() + b"\0" + _digest(p).encode())
    return h.hexdigest()


@cache
def _repo_trees():
    # Read once per test process: a test does not change contracts/ or summaries/.
    return _tree(REPO / "contracts") + _tree(REPO / "summaries")


@cache
def _include_tree(directory):
    return _tree(directory)


def _key(cmd):
    h = hashlib.sha256()
    h.update(_digest(cmd[0]).encode())
    for a in cmd[1:]:
        h.update(b"\0arg\0" + a.encode())
        p = Path(a)
        if p.is_file():
            h.update(b"\0file\0" + _digest(p).encode() + _headers(p.parent).encode())
        elif a.startswith("-I") and Path(a[2:]).is_dir():
            h.update(b"\0inc\0" + _include_tree(a[2:]).encode())
    h.update(b"\0repo\0" + _repo_trees().encode())
    for k in sorted(os.environ):
        if k.startswith("PORK_"):
            h.update(f"\0env\0{k}={os.environ[k]}".encode())
    return h.hexdigest()


def _directory(cmd):
    setting = os.environ.get("PORK_TEST_CACHE", "")
    if setting == "off":
        return None
    d = Path(setting) if setting else Path(cmd[0]).resolve().parent / "test-cache"
    d.mkdir(parents=True, exist_ok=True)
    with _lock:
        if d not in _pruned:
            _pruned.add(d)
            now = time.time()
            for p in d.glob("*.json"):
                try:
                    if now - p.stat().st_mtime > MAX_AGE:
                        p.unlink()
                except OSError:
                    pass
    return d


# These levels include Silver and require CBMC.
CBMC_ONLY = ("--gold", "--diamond", "--all")
PROVING = ("--silver", *CBMC_ONLY)


def proves(args):
    return any(a in PROVING for a in args)


def cacheable(cmd):
    args = cmd[:cmd.index("--")] if "--" in cmd else cmd
    return "--no-config" in args and not (
        proves(cmd) or any(a.startswith(("--silver-", "--reasons-out")) for a in cmd))


def run(cmd):
    """subprocess.run(cmd, capture_output=True, text=True), shared between
    tests when the command and its inputs are the same."""
    cmd = [str(c) for c in cmd]
    d = _directory(cmd) if cacheable(cmd) else None
    if d is None:
        return subprocess.run(cmd, capture_output=True, text=True)
    entry = d / (_key(cmd) + ".json")
    try:
        data = json.loads(entry.read_text())
        return subprocess.CompletedProcess(cmd, data["returncode"], data["stdout"], data["stderr"])
    except (OSError, ValueError, KeyError):
        pass
    proc = subprocess.run(cmd, capture_output=True, text=True)
    fd, tmp = tempfile.mkstemp(dir=d, suffix=".tmp")
    with os.fdopen(fd, "w") as f:
        json.dump({"returncode": proc.returncode, "stdout": proc.stdout, "stderr": proc.stderr}, f)
    os.replace(tmp, entry)
    return proc
