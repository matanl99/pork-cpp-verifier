"""Check caller obligations in the isolated STN-106 integration mode."""
import os
from pathlib import Path
import shutil
import subprocess
import sys

data = Path(__file__).resolve().parent / "unique_owner"
command = [sys.argv[1], "--jobs=1", "--no-warnings", "--color=never", "--trust",
           str(data / "unique_owner.trust")]


def run(mode, *flags, source="field_effects.cpp"):
    p = subprocess.run([command[0], *flags, *command[1:], str(data / source), "--", "-std=c++23"],
                       env=dict(os.environ, PORK_TEST_OWNER_FLOW=mode),
                       text=True, capture_output=True, timeout=20)
    assert p.returncode in (0, 1), p
    return p.stdout


def expect(output, names, prefix, reason=""):
    for name in names.split():
        lines = [line for line in output.splitlines() if line.partition(": ")[2].startswith(name + ": ")]
        assert len(lines) == 1 and ": " + name + ": " + prefix in lines[0] and reason in lines[0], (name, lines)


expect(run("0"), "swapGood consumed resetGood", "not-stone")
flow = run("1")
expect(flow, "swapGood assignGood twiceGood beforeClear consumed named repeated consume flipBoth resetGood moveGood explicitGood",
       "stone")
expect(flow, "swapBad assignBad twiceBad viaAlias clearBad emptyAfterTake emptyAfterLocal emptyAfterCall "
       "emptyAfterFlip moveBad moveEmpty defaultEmpty explicitBad explicitEmpty", "not-stone: loans", "may be empty")
expect(flow, "staleClear staleSwap stalePeer staleAssign staleTake staleReset", "not-stone: loans", "borrows")
expect(flow, "lost lostLocal mixed doubleDelete useAfterDelete", "not-stone: released ownership")
expect(flow, "wrongDelete", "not-stone")
expect(flow, "sameFlip sameAssign sameMove", "stone")
expect(flow, "sameEmpty", "not-stone: loans", "may be empty")
expect(flow, "sameViaRef", "not-stone")

edges = run("1", source="exception_edges.cpp")
expect(edges, "after_failed_renew through_a_call f3 Peer::replace", "not-stone",
       "exceptional exit changes owner occupancy")
expect(edges, "safe_reset transferred normalReset", "stone")
expect(edges, "after_clear after_transfer wrappedReset forwardedReset inlineReset", "not-stone: loans", "may be empty")

expect(run("0", source="handoff.cpp"), "acquire replace", "not-stone")
handoff = run("1", source="handoff.cpp")
expect(handoff, "acquire replace", "stone")
expect(handoff, "emptyAcquire emptyReplace sourceRead twice unknown", "not-stone: loans", "may be empty")
expect(handoff, "stale", "not-stone: loans", "borrows")
expect(handoff, "arrayTarget wrongDelete", "not-stone", "takes ownership of a raw pointer")

fields = run("1", source="field_paths.cpp")
expect(fields, "stillLeft stillRight restored", "stone")
expect(fields, "lostLeft independent", "not-stone: loans", "f.left")
expect(fields, "lostRight", "not-stone: loans", "f.right")
expect(fields, "bothEmpty", "not-stone")

if shutil.which("cbmc"):
    silver = run("1", "--silver", "--no-silver-cache", "--silver-eva=false", "--silver-jobs=1")
    expect(silver, "Box::take Temp::reset", "stone: not silver", "method-based ownership proof")
    expect(silver, "consumed swapGood moveGood resetGood", "stone: not silver")

# These previously rejected forms become provable for record pointees.
legacy = data.parents[1] / "corpus/156_raii_owner.cpp"
changed = ("AssignedInBody::AssignedInBody AssignedInBody::~AssignedInBody "
           "ConditionalDelete::ConditionalDelete ConditionalDelete::~ConditionalDelete")
expect(run("0", source=legacy), changed, "not-stone")
expanded = run("1", source=legacy)
expect(expanded, changed, "stone")
expect(expanded, "DoubleDelete::~DoubleDelete", "not-stone")

# In primary mode the old shape check cannot rescue a failed proof.
moves = run("primary", source="field_move.cpp")
expect(moves, "Pair::operator= full secondFull", "stone")
expect(moves, "firstSource", "not-stone: loans", "b.a")
expect(moves, "secondSource", "not-stone: loans", "b.b")
expect(moves, "firstEmpty", "not-stone: loans", "a.a")
expect(moves, "samePair Cross::operator=", "not-stone")
expect(run("primary", source=legacy), changed, "stone")
expect(run("primary", source=data.parents[1] / "corpus/160_owner_move.cpp"), "self_direct", "not-stone")
