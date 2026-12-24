"""Compare the lexical lock proof without changing production verdicts."""
import os
from pathlib import Path
import re
import subprocess
import sys

root = Path(__file__).resolve().parents[1]


def compare(*files):
    cmd = [sys.argv[1], '--jobs=1', '--no-warnings', '--color=never',
           *(str(root / name) for name in files), '--', '-std=c++23']
    env = os.environ.copy()
    env.pop('PORK_TEST_LOCK_FLOW', None)
    old = subprocess.run(cmd, check=True, capture_output=True, env=env, text=True, timeout=60)
    env['PORK_TEST_LOCK_FLOW'] = 'compare'
    new = subprocess.run(cmd, check=True, capture_output=True, env=env, text=True, timeout=60)
    assert old.stdout == new.stdout, files
    assert 'lock-flow ' not in old.stderr
    rows = dict(re.findall(r'^lock-flow (\S+) proof=(.*)$', new.stderr, re.M))
    assert rows, new.stderr
    for name in re.findall(r': (\S+): stone(?:$|:)', old.stdout, re.M):
        if name in rows:
            assert rows[name].startswith('yes '), (name, rows[name])
    print(files[0], old.stdout.splitlines()[-1])
    return rows


rows = compare('tests/lock_regions/variants.cpp')
for name in 'read localBorrow basic choose checked unique copy twice helper separate callback reacquire'.split():
    assert rows['Counter::' + name].startswith('yes '), (name, rows)
for name in ('push', 'first'):
    assert rows['Queue::' + name].startswith('yes '), (name, rows)
for name in ('iterator', 'view'):
    assert rows['Queue::' + name].startswith('no '), (name, rows)
for name in ('before after unlocked badHelper indirect early deferred raw lambda reference '
             'pointer output thrown nested blocked handler').split():
    assert rows['Counter::' + name].startswith('no '), (name, rows)
assert 'entry=held normal=held exceptional=held' in rows['Counter::read']
assert 'entry=free normal=free exceptional=free' in rows['Counter::reacquire']
assert len(rows) == 32
print('variants:', len(rows), 'methods,', sum(r.startswith('yes ') for r in rows.values()), 'proved')
rows = compare('corpus/823_self_locking_class.cpp')
assert 'nested acquisition' in rows['Counter::quadrupled']
for name in ('Waiter::direct', 'Waiter::indirect'):
    assert 'thread operation' in rows[name], (name, rows)
rows = compare('corpus/824_self_locking_cross_tu/account.cpp', 'corpus/824_self_locking_cross_tu/ledger.cpp')
for name in ('Account::settle', 'Ledger::audit'):
    assert 'nested acquisition' in rows[name], (name, rows)

rows = compare('tests/lock_regions/review.cpp')
for name in 'read safe get finalCall span view outside lateGuard via after callback'.split():
    assert rows['Counter::' + name].startswith('yes '), (name, rows['Counter::' + name])
for name, reason in {
    'unlocked': 'private helper',
    'foreign': 'private helper',
    'cleanup': 'thread operation',
    'temporary': 'thread operation',
    'twoSteps': 'thread operation',
    'indirect': 'thread operation',
    'call': 'indirect call',
    'leak': 'potential output loan',
    'leak2': 'potential output loan',
}.items():
    row = rows['Counter::' + name]
    assert row.startswith('no ') and reason in row, (name, row)

rows = compare('tests/lock_regions/closures.cpp')
for name in 'read length simpleLambda outside readCapture'.split():
    row = rows['Counter::' + name]
    assert row.startswith('yes '), (name, row)
for names, reason in [
    ('viaLambda nestedCapture caughtCapture', 'borrows from the receiver after unlocking'),
    ('wrapped emplaced vectorCase lateCall', 'thread operation under lock'),
    ('pass forwarded', 'indirect call under lock'),
]:
    for name in names.split():
        row = rows['Counter::' + name]
        assert row.startswith('no ') and reason in row, (name, row)

rows = compare('tests/lock_regions/bindings.cpp')
for name in 'erasedCopy directAlias unchanged outside'.split():
    row = rows['Bindings::' + name]
    assert row.startswith('yes '), (name, row)
for names, reason in [
    ('aliasCapture chain initCapture caughtInit erasedCapture erasedAlias erasedAssign',
     'borrows from the receiver after unlocking'),
    ('invoke viaRef delegated', 'indirect call under lock'),
]:
    for name in names.split():
        row = rows['Bindings::' + name]
        assert row.startswith('no ') and reason in row, (name, row)

rows = compare('tests/lock_regions/invocation.cpp')
for name in 'invoke wrapped algorithm both'.split():
    row = rows['Invocation::' + name]
    assert row.startswith('no ') and 'thread operation under lock' in row, (name, row)
for name in 'harmless outside'.split():
    row = rows['Invocation::' + name]
    assert row.startswith('yes '), (name, row)
