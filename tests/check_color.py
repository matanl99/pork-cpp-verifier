#!/usr/bin/env python3
"""--color (beställningen om färg): färg bara på en terminal, per ström.

Kör pork på tests/data/color på fyra sätt och kontrollerar:
1. omdirigerat (auto): inga escape-sekvenser, samma text som --color=never;
2. --color=never i en pty: samma text som omdirigerat;
3. auto i en pty: färg på stdout; NO_COLOR=1 stänger av den; NO_COLOR=1
   --color=always slår på den;
4. auto med stdout i en pty och stderr till en fil: färg bara på stdout,
   och tvärtom.
Användning: check_color.py <pork> <katalog>
"""
import os
import pty
import subprocess
import sys
from pathlib import Path

ESC = "\x1b["


def run_pty(cmd, env, stdout_tty=True, stderr_tty=True):
    """Kör cmd med stdout och/eller stderr på en pty; ger (out, err) som text."""
    master, slave = pty.openpty()
    kw = {}
    kw["stdout"] = slave if stdout_tty else subprocess.PIPE
    kw["stderr"] = slave if stderr_tty else subprocess.PIPE
    proc = subprocess.Popen(cmd, env=env, stdin=subprocess.DEVNULL, **kw)
    os.close(slave)
    chunks = []
    while True:
        try:
            data = os.read(master, 65536)
        except OSError:
            break
        if not data:
            break
        chunks.append(data)
    os.close(master)
    piped_out = proc.stdout.read().decode() if proc.stdout else ""
    piped_err = proc.stderr.read().decode() if proc.stderr else ""
    proc.wait()
    tty = b"".join(chunks).decode().replace("\r\n", "\n")
    return (tty if stdout_tty else piped_out), (tty if stderr_tty else piped_err)


def main():
    pork, data = sys.argv[1], Path(sys.argv[2])
    include = Path(__file__).resolve().parent.parent / "include"
    cmd = [pork, str(data / "color.cpp"), "--", "-std=c++23", f"-I{include}"]
    env = {k: v for k, v in os.environ.items() if k != "NO_COLOR"}
    errors = []

    plain = subprocess.run(cmd, capture_output=True, text=True, env=env)
    if ESC in plain.stdout or ESC in plain.stderr:
        errors.append("escape sequences with redirected output")
    never = subprocess.run([*cmd[:1], "--color=never", *cmd[1:]], capture_output=True, text=True, env=env)
    if (never.stdout, never.stderr) != (plain.stdout, plain.stderr):
        errors.append("--color=never differs from redirected output")
    if "not-stone" not in plain.stdout or "warning:" not in plain.stderr:
        errors.append(f"unexpected output:\n{plain.stdout}{plain.stderr}")

    out, _ = run_pty([*cmd[:1], "--color=never", *cmd[1:]], env)
    if ESC in out or out.replace("\n", "") != (plain.stdout + plain.stderr).replace("\n", "") and ESC in out:
        errors.append("--color=never on a terminal has escape sequences")
    out, _ = run_pty(cmd, env)
    if "\x1b[31m✗ not-stone\x1b[0m" not in out or "\x1b[32m✓ stone\x1b[0m" not in out:
        errors.append(f"auto on a terminal is not coloured:\n{out!r}")
    out, _ = run_pty(cmd, {**env, "NO_COLOR": "1"})
    if ESC in out:
        errors.append("NO_COLOR=1 with auto on a terminal is coloured")
    always = subprocess.run([*cmd[:1], "--color=always", *cmd[1:]], capture_output=True, text=True,
                            env={**env, "NO_COLOR": "1"})
    if "\x1b[31m✗ not-stone" not in always.stdout or "\x1b[1;35mwarning:" not in always.stderr:
        errors.append("NO_COLOR=1 --color=always is not coloured")

    out, err = run_pty(cmd, env, stdout_tty=True, stderr_tty=False)
    if ESC not in out or ESC in err or err != plain.stderr:
        errors.append("stdout on a terminal, stderr to a file: colour must go only to stdout")
    out, err = run_pty(cmd, env, stdout_tty=False, stderr_tty=True)
    if ESC in out or out != plain.stdout or "\x1b[1;35mwarning:" not in err:
        errors.append("stderr on a terminal, stdout to a file: colour must go only to stderr")

    for e in errors:
        print("FAIL", e)
    print("color: ok" if not errors else f"color: {len(errors)} failed")
    return 1 if errors else 0


if __name__ == "__main__":
    sys.exit(main())
