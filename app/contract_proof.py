"""Unbounded proofs of C functions with cbmc contracts (goto-instrument --dfcc).

A proof file holds, for each function f it proves:
- f's contract on a declaration: requires, assigns, ensures;
- a harness `pork_proof_f(void)` that calls f with arbitrary arguments;
- a `main` that calls `PORK_PROOF()` (the chain passes
  -DPORK_PROOF=pork_proof_f);
and then includes the source. The source writes its loop contracts inside
`#ifdef PORK_RT_PROOF`, which the chain defines (goto-cc defines no macro
of its own for this). A universal statement is written with an arbitrary
index and value (`size_t pork_j; unsigned char pork_v;`): what the
contract says of them holds for every index and value. Quantifiers are
refused: with them the solvers answered SAT or did not end.

prove() runs goto-cc, goto-instrument and cbmc, and refuses the ways a
proof can be empty or never end: a harness that does not call f, a main
that does not call the harness, a loop of f without a contract, a
quantifier. Then it runs the same proof on each mutant, a changed body of
f, and requires that every one fails: a proof that a broken body also
passes proves nothing.
"""
from pathlib import Path
import re
import shutil
import subprocess

PROOF_MACRO = "PORK_RT_PROOF"
CHECKS = ["--pointer-check", "--bounds-check", "--unsigned-overflow-check", "--signed-overflow-check",
          "--pointer-overflow-check"]
QUANTIFIERS = ("__CPROVER_forall", "__CPROVER_exists")


class ProofError(ValueError):
    pass


def require(condition, reason):
    if not condition:
        raise ProofError(reason)


def _run(directory, args, timeout):
    """Output (stdout and stderr) and exit code; a missing tool or a timeout is an error."""
    try:
        p = subprocess.run(args, cwd=directory, capture_output=True, timeout=timeout)
    except subprocess.TimeoutExpired:
        raise ProofError(f"{args[0]} did not end within {timeout} s")
    return (p.stdout + p.stderr).decode(errors="replace"), p.returncode


def body(text, name):
    """The span of f's body in the source text: from the definition's `{` to the `}` at column 0."""
    m = re.search(r"^[^\n;{}]*\b" + re.escape(name) + r"\s*\([^;{}]*\)\s*\{", text, re.M)
    require(m is not None, f"no definition of {name}")
    end = text.find("\n}", m.end())
    require(end >= 0, f"no end of the definition of {name}")
    return m.end(), end + 2


def mutate(text, name, mutant):
    """The source with one change in f's body; its text occurs there exactly once."""
    start, end = body(text, name)
    old, new = mutant["from"], mutant["to"]
    require(old != new, f"mutant of {name} changes nothing: {old!r}")
    require(text[start:end].count(old) == 1, f"mutant of {name}: {old!r} does not occur exactly once in its body")
    return text[:start] + text[start:end].replace(old, new) + text[end:]


def chain(directory, proof, name, timeout):
    """Run the proof of `name` in directory; the cbmc output and whether it succeeded."""
    harness = "pork_proof_" + name
    out, code = _run(directory, ["goto-cc", "-D" + PROOF_MACRO + "=1", "-DPORK_PROOF=" + harness, str(proof),
                                 "-o", name + ".goto"], timeout)
    require(code == 0, f"goto-cc failed for {name}: {out}")
    graph, code = _run(directory, ["goto-instrument", "--reachable-call-graph", name + ".goto"], timeout)
    require(code == 0, f"goto-instrument failed for {name}: {graph}")
    edges = set(re.findall(r"^(\S+) -> (\S+)$", graph, re.M))
    require(("__CPROVER__start", "main") in edges, f"the proof of {name} has no main")
    require(("main", harness) in edges, f"main does not call {harness}")
    require((harness, name) in edges, f"{harness} does not call {name}: the proof would be empty")
    out, code = _run(directory, ["goto-instrument", "--dfcc", "main", "--enforce-contract", name,
                                 "--apply-loop-contracts", name + ".goto", name + ".proof.goto"], timeout)
    require(code == 0, f"goto-instrument --dfcc failed for {name}: {out}")
    missing = re.findall(r"loop (\S+) does not have a contract", out)
    require(not missing, f"{', '.join(missing)} of {name} has no loop contract (is it under #ifdef {PROOF_MACRO}?)")
    out, code = _run(directory, ["cbmc", name + ".proof.goto", *CHECKS], timeout)
    if "VERIFICATION SUCCESSFUL" in out and code == 0:
        return out, True
    require("VERIFICATION FAILED" in out, f"cbmc gave no verdict for {name}: {out[-2000:]}")
    return out, False


def prove(work, proof, source, name, mutants, timeout=600):
    """Prove `name` from `proof` (which includes `source` by its file name), then fail every mutant.

    work is a scratch directory; the proof runs in work/name, each mutant in
    work/name.mutant<k>, with copies of the two files side by side.
    """
    # chain runs in the attempt's directory: every path absolute, so a
    # caller may pass them relative to its own directory.
    proof, source, work = Path(proof).resolve(), Path(source).resolve(), Path(work).resolve()
    text = source.read_text()
    for path, content in ((proof, proof.read_text()), (source, text)):
        for q in QUANTIFIERS:
            require(q not in content,
                    f"{path.name} uses {q}: write it with an arbitrary index (pork_j) instead")
    require(mutants, f"no mutants for {name}: a proof nothing can make fail is not checked")

    def attempt(directory, source_text):
        if directory.exists():
            shutil.rmtree(directory)
        directory.mkdir(parents=True)
        shutil.copyfile(proof, directory / proof.name)
        (directory / source.name).write_text(source_text)
        return chain(directory, directory / proof.name, name, timeout)

    out, ok = attempt(work / name, text)
    require(ok, f"proof of {name} failed: {out[-2000:]}")
    for k, mutant in enumerate(mutants):
        changed = mutate(text, name, mutant)
        _, ok = attempt(work / f"{name}.mutant{k}", changed)
        require(not ok, f"mutant {k} of {name} ({mutant['from']!r} -> {mutant['to']!r}) is proved too: "
                        "the proof does not check what that line does")
