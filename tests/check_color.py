#!/usr/bin/env python3
"""--color: färg bara på en terminal, per ström.

Kör pork på tests/data/color på fyra sätt och kontrollerar:
1. omdirigerat (auto): inga escape-sekvenser, samma text som --color=never;
2. --color=never i en pty: samma text som omdirigerat;
3. auto i en pty: färg på stdout; NO_COLOR=1 stänger av den; NO_COLOR=1
   --color=always slår på den;
4. auto med stdout i en pty och stderr till en fil: färg bara på stdout,
   och tvärtom;
5. 🐷 (porks märke): `--version` och `--help` med och utan emojier, och
   sammanfattningen sist på stdout med och utan färg, emoji och ord, och
   att --summary=no ger raderna utan den.
Användning: check_color.py <pork> <katalog>
"""
import os
import pty
import re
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


PIG = "\U0001F437"


def verdict_lines(text):
    """Domraderna (fil:rad:kolumn: ...), utan sammanfattningen."""
    return "\n".join(l for l in text.splitlines() if not l.startswith(("pork:", PIG)))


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
    if "\x1b[31mnot-stone\x1b[0m" not in out or "\x1b[32mstone\x1b[0m" not in out or "\U0001F5FF " not in out:
        errors.append(f"auto on a terminal is not coloured:\n{out!r}")
    out, _ = run_pty(cmd, {**env, "NO_COLOR": "1"})
    if ESC in out:
        errors.append("NO_COLOR=1 with auto on a terminal is coloured")
    always = subprocess.run([*cmd[:1], "--color=always", *cmd[1:]], capture_output=True, text=True,
                            env={**env, "NO_COLOR": "1"})
    if "\x1b[31mnot-stone" not in always.stdout or not any(
            l.startswith("\U0001F536 ") and "\x1b[1mwarning:" in l for l in always.stderr.splitlines()):
        errors.append("NO_COLOR=1 --color=always is not coloured")
    # The emoji stands first on the line, before the place.
    if not any(l.startswith("\U0001F5FF ") and ": \x1b[32mstone" in l for l in always.stdout.splitlines()):
        errors.append(f"a Stone verdict line does not start with the moai:\n{always.stdout}")

    out, err = run_pty(cmd, env, stdout_tty=True, stderr_tty=False)
    if ESC not in out or ESC in err or err != plain.stderr:
        errors.append("stdout on a terminal, stderr to a file: colour must go only to stdout")
    out, err = run_pty(cmd, env, stdout_tty=False, stderr_tty=True)
    if ESC in out or out != plain.stdout or "\x1b[1mwarning:" not in err:
        errors.append("stderr on a terminal, stdout to a file: colour must go only to stderr")

    # --verdict: utan färg alltid den vanliga raden; med färg emoji, ord eller båda.
    for style in ("both", "emoji", "word"):
        r = subprocess.run([*cmd[:1], f"--verdict={style}", *cmd[1:]], capture_output=True, text=True, env=env)
        if (r.stdout, r.stderr) != (plain.stdout, plain.stderr):
            errors.append(f"--verdict={style} without colour differs from the plain output")
    styled = {style: subprocess.run([*cmd[:1], "--color=always", f"--verdict={style}", *cmd[1:]],
                                    capture_output=True, text=True, env=env)
              for style in ("both", "emoji", "word")}
    if "\U0001F47A " not in styled["emoji"].stdout or "not-stone" in verdict_lines(styled["emoji"].stdout):
        errors.append(f"--verdict=emoji keeps the word or lacks the emoji:\n{styled['emoji'].stdout}")
    if "\U0001F47A" in styled["word"].stdout or "\x1b[31mnot-stone" not in styled["word"].stdout:
        errors.append(f"--verdict=word has an emoji or lacks the word:\n{styled['word'].stdout}")
    if "\U0001F536 " not in styled["emoji"].stderr or "warning:" in styled["emoji"].stderr:
        errors.append("--verdict=emoji on stderr keeps warning: or lacks the emoji")
    bad = subprocess.run([*cmd[:1], "--verdict=x", *cmd[1:]], capture_output=True, text=True, env=env)
    if bad.returncode != 2:
        errors.append("--verdict=x does not end with 2")

    # 🐷: --version och --help.
    def first(args, e=env):
        r = subprocess.run([pork, *args], capture_output=True, text=True, env=e)
        return r.stdout.splitlines()[0] if r.stdout else ""
    if not first(["--version", "--color=always"]).startswith(PIG + " pork "):
        errors.append("--version with emojis does not start with the pig")
    if not first(["--version", "--color=always", "--verdict=word"]).startswith("pork "):
        errors.append("--version --verdict=word does not start with 'pork '")
    if not first(["--version"]).startswith("pork "):
        errors.append("--version without colour does not start with 'pork '")
    out, _ = run_pty([pork, "--version"], env)
    if not out.startswith(PIG + " pork "):
        errors.append(f"--version on a terminal lacks the pig: {out[:40]!r}")
    if PIG + " pork: proves" not in first(["--help", "--color=always"]):
        errors.append("--help with emojis lacks the pig in the overview")
    if "OVERVIEW: pork: proves" not in first(["--help"]):
        errors.append("--help without colour lacks 'pork: proves'")

    # Sammanfattningen: sist på stdout, summan = antalet domrader, orden i
    # domarnas färger; --summary=no ger samma rader utan den.
    lines = plain.stdout.splitlines()
    verdicts = [l for l in lines if not l.startswith("pork:")]
    total = len([l for l in verdicts if ": " in l and not l.startswith("  ")])
    if not lines or not lines[-1].startswith(f"pork: {total} functions: "):
        errors.append(f"no summary for {total} functions last on stdout:\n{plain.stdout}")
    # stone counts bronze and silver too: stone, trusted and not-stone are
    # all the functions.
    whole = ("stone", "trusted", "not-stone")
    counted = sum(int(part.split()[0]) for part in lines[-1].split(": ", 2)[2].split(", ")
                  if part.split()[1] in whole) if lines else -1
    if counted != total:
        errors.append(f"the summary counts {counted}, the verdict lines are {total}")
    off = subprocess.run([*cmd[:1], "--summary=no", *cmd[1:]], capture_output=True, text=True, env=env)
    if off.stdout != "\n".join(verdicts) + "\n" or off.stderr != plain.stderr:
        errors.append("--summary=no differs from the output without the summary line")
    # With emojis the summary is the pig line and then one line per level,
    # its emoji first (`🥈 2 silver`); the counts add up to the verdict lines.
    def emoji_summary(text):
        lines = text.splitlines()
        head = [i for i, l in enumerate(lines) if l == PIG + f" {total} functions:"]
        return lines[head[-1] + 1:] if head else None
    levels = emoji_summary(styled["both"].stdout)
    if levels is None:
        errors.append(f"the summary with colour does not start with the pig:\n{styled['both'].stdout}")
    else:
        plain_word = lambda l: re.sub(r"\x1b\[[0-9;]*m", "", l).split()[2]
        if sum(int(l.split()[1]) for l in levels if plain_word(l) in whole) != total:
            errors.append(f"the summary's levels do not add up to {total}: {levels}")
        if not any(l.startswith("\U0001F47A ") and "\x1b[31mnot-stone\x1b[0m" in l for l in levels):
            errors.append(f"the summary's words are not coloured or lack their emoji: {levels}")
    if not styled["word"].stdout.splitlines()[-1].startswith(f"pork: {total} functions: "):
        errors.append("the summary with --verdict=word does not start with 'pork:'")
    levels = emoji_summary(styled["emoji"].stdout)
    if levels is None or any(len(l.split()) != 2 for l in levels):
        errors.append(f"the summary with --verdict=emoji lacks the pig or keeps the words:\n{styled['emoji'].stdout}")
    bad = subprocess.run([*cmd[:1], "--summary=x", *cmd[1:]], capture_output=True, text=True, env=env)
    if bad.returncode != 2:
        errors.append("--summary=x does not end with 2")
    # --summary=units: the classes and files come before the last line, the
    # verdict lines are unchanged, and no summary line starts with a path.
    units = subprocess.run([*cmd[:1], "--summary=units", *cmd[1:]], capture_output=True, text=True, env=env)
    ulines = units.stdout.splitlines()
    if [l for l in ulines if not l.startswith("pork:")] != verdicts or not ulines or ulines[-1] != lines[-1]:
        errors.append(f"--summary=units changes the verdict lines or the last line:\n{units.stdout}")
    if not any(l.startswith("pork: files: ") for l in ulines):  # the data has no classes
        errors.append(f"--summary=units lacks the files:\n{units.stdout}")

    # --progress on a terminal: clang's warnings start a line of their own
    # (the progress line is erased first), and redirected they are as with
    # --progress=no.
    prog = (data.parent / "color_progress").resolve()
    other, warning = str(prog / "other.cpp"), str(prog / "warning.cpp")
    pcmd = [pork, "--progress=yes", "--jobs=1", other, warning, "--compiler-warnings", "--", "-std=c++23",
            "-Wunused-function"]
    # Clang may print the full path without a bold prefix. Strip only
    # styling so the terminal's erase-line sequence remains observable.
    location = warning + ":3:12: warning:"
    for term in ("dumb", "xterm-256color"):
        for jobs in (1, 2):
            for files in ((other, warning), (warning, other)):
                args = [*pcmd[:2], f"--jobs={jobs}", *files, *pcmd[5:]]
                _, err = run_pty(args, {**env, "TERM": term})
                text = re.sub(r"\x1b\[[0-9;]*m", "", err)
                before, found, after = text.partition(location)
                case = f"--progress TERM={term} jobs={jobs} first={Path(files[0]).name}"
                if not found or "unused_helper" not in after.partition("\n")[0]:
                    errors.append(f"{case}: missing or interrupted clang warning:\n{err!r}")
                elif before and not before.endswith(("\n", "\r" + ESC + "K")):
                    errors.append(f"{case}: clang's warning does not start a line:\n{err!r}")
    quiet = subprocess.run([*pcmd[:1], "--progress=no", *pcmd[2:]], capture_output=True, text=True, env=env)
    piped = subprocess.run([*pcmd[:1], *pcmd[2:]], capture_output=True, text=True, env=env)
    if (piped.stdout, piped.stderr) != (quiet.stdout, quiet.stderr) or "unused_helper" not in piped.stderr:
        errors.append("--progress=auto redirected differs from --progress=no")

    for e in errors:
        print("FAIL", e)
    print("color: ok" if not errors else f"color: {len(errors)} failed")
    return 1 if errors else 0


if __name__ == "__main__":
    sys.exit(main())
