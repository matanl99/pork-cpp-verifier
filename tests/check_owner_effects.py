"""Check caller obligations for STN-106.

    check_owner_effects.py <pork>            Stone verdicts (no prover needed)
    check_owner_effects.py <pork> --silver   Silver verdicts (ctest label silver;
                                             exit 77, a skip, without cbmc)
"""
from pathlib import Path
import shutil
import subprocess
import sys

data = Path(__file__).resolve().parent / "unique_owner"
command = [sys.argv[1], "--jobs=1", "--no-warnings", "--color=never", "--trust",
           str(data / "unique_owner.trust")]
silver_mode = sys.argv[2:] == ["--silver"]
if len(sys.argv) > 2 and not silver_mode:
    sys.exit(f"unknown arguments {sys.argv[2:]}: expected nothing or --silver")

# Seconds per pork process. A Stone run takes under a second; a Silver run
# (no cache, one job, no Eva, hunt or reachability runs) took 11 s and 7 s
# at a load of 31 on 24 threads, so 120 s leaves room for a busy machine.
STONE_TIMEOUT = 20
SILVER_TIMEOUT = 120
SILVER_FLAGS = ("--silver", "--no-silver-cache", "--silver-eva=false", "--silver-hunt=0",
                "--silver-fuzz-reach=false", "--silver-jobs=1")


def run(*flags, source="field_effects.cpp"):
    timeout = SILVER_TIMEOUT if "--silver" in flags else STONE_TIMEOUT
    p = subprocess.run([command[0], *flags, *command[1:], str(data / source), "--", "-std=c++23"],
                       text=True, capture_output=True, timeout=timeout)
    assert p.returncode in (0, 1), p
    return p.stdout


def expect(output, names, prefix, reason=""):
    for name in names.split():
        lines = [line for line in output.splitlines() if line.partition(": ")[2].startswith(name + ": ")]
        assert len(lines) == 1 and ": " + name + ": " + prefix in lines[0] and reason in lines[0], (name, lines)


def stone():
    flow = run()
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

    edges = run(source="exception_edges.cpp")
    expect(edges, "after_failed_renew through_a_call f3 Peer::replace", "not-stone",
           "exceptional exit changes owner occupancy")
    expect(edges, "safe_reset transferred normalReset", "stone")
    expect(edges, "after_clear after_transfer wrappedReset forwardedReset inlineReset", "not-stone: loans", "may be empty")

    handoff = run(source="handoff.cpp")
    expect(handoff, "acquire replace", "stone")
    expect(handoff, "emptyAcquire emptyReplace sourceRead twice unknown", "not-stone: loans", "may be empty")
    expect(handoff, "stale", "not-stone: loans", "borrows")
    expect(handoff, "arrayTarget wrongDelete", "not-stone", "takes ownership of a raw pointer")

    fields = run(source="field_paths.cpp")
    expect(fields, "stillLeft stillRight restored", "stone")
    expect(fields, "lostLeft independent", "not-stone: loans", "f.left")
    expect(fields, "lostRight", "not-stone: loans", "f.right")
    expect(fields, "bothEmpty", "not-stone")

    # These previously rejected forms become provable for record pointees.
    legacy = data.parents[1] / "corpus/156_raii_owner.cpp"
    changed = ("AssignedInBody::AssignedInBody AssignedInBody::~AssignedInBody "
               "ConditionalDelete::ConditionalDelete ConditionalDelete::~ConditionalDelete")
    expanded = run(source=legacy)
    expect(expanded, changed, "stone")
    expect(expanded, "DoubleDelete::~DoubleDelete", "not-stone")

    moves = run(source="field_move.cpp")
    expect(moves, "Pair::operator= full secondFull", "stone")
    expect(moves, "firstSource", "not-stone: loans", "b.a")
    expect(moves, "secondSource", "not-stone: loans", "b.b")
    expect(moves, "firstEmpty", "not-stone: loans", "a.a")
    expect(moves, "samePair Cross::operator=", "not-stone")
    expect(run(source=data.parents[1] / "corpus/160_owner_move.cpp"), "self_direct", "not-stone")

    # A Stone verdict alone can hide a non-empty source requirement.
    presence = run(source=data.parents[1] / "corpus" / "925_owner_presence.cpp")
    expect(presence, "sum sum_of_empty guarded_local move_empty_if assign_empty_if", "stone")
    moves = [line for line in presence.splitlines()
             if (": Owner::Owner: " in line or ": Owner::operator=: " in line) and "std::exchange" in line]
    assert len(moves) == 2 and all(": stone:" in line and "requires non-empty" not in line for line in moves), moves

    specializations = run(source="template_owner.cpp")
    expect(specializations, "guarded emptyMove assigned", "stone")
    expect(specializations, "moved", "not-stone: loans", "may be empty")
    expect(specializations, "partial", "not-stone", "missing method body")
    expect(specializations, "escaping", "not-stone", "untracked return")
    expect(specializations, "defaults", "not-stone", "default argument")
    expect(specializations, "statics", "not-stone", "static data member")
    expect(specializations, "partial", "not-stone", "template class Box<long>;")
    expect(specializations, "pointCopy", "stone")
    expect(specializations, "emptyPoint", "not-stone: loans", "may be empty")
    expect(specializations, "customCopy", "not-stone", "unsupported operation")


def silver():
    if not shutil.which("cbmc"):
        print("owner_effects_silver: SKIP (cbmc is missing)")
        sys.exit(77)
    out = run(*SILVER_FLAGS)
    # A release taken over at once is translated; through a local it is not.
    expect(out, "Box::take consumed", "silver")
    expect(out, "named", "stone: not silver", "other than deleted at once")
    # Swaps, a move through a local and replacement are translated.
    expect(out, "Temp::reset Box::flip swapGood moveGood resetGood sameFlip sameAssign sameMove", "silver")
    expect(out, "Box::read Temp::read", "stone: not silver (error)", "is not null")

    out = run(*SILVER_FLAGS, source="template_owner.cpp")
    expect(out, "Box<int>::read", "stone: not silver (error)", "owning field")
    expect(out, "guarded emptyMove assigned Box<int>::reset", "silver")
    expect(out, "pointCopy", "silver")
    expect(out, "emptyPoint customCopy partial", "not-stone")


silver() if silver_mode else stone()
print("owner_effects" + ("_silver" if silver_mode else "") + ": ok")
