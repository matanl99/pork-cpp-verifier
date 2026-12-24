"""Check STN-238 through ordinary Stone verdicts, including other applicable rules."""
from functools import cache
from pathlib import Path
import re
import subprocess
import sys

root = Path(__file__).resolve().parents[1]


@cache
def verdicts(*files):
    cmd = [sys.argv[1], '--jobs=1', '--no-warnings', '--color=never',
           *(str(root / name) for name in files), '--', '-std=c++23']
    run = subprocess.run(cmd, check=True, capture_output=True, text=True, timeout=60)
    rows = dict(re.findall(r': (\S+): ((?:not-)?stone\b.*)$', run.stdout, re.M))
    assert rows, run.stdout
    print(files[0], run.stdout.splitlines()[-1])
    return rows


def check(file, cls, accepted, rejected):
    rows = verdicts('tests/lock_regions/' + file + '.cpp')
    methods = {key.removeprefix(cls + '::'): value for key, value in rows.items()
               if key.startswith(cls + '::')}
    assert set(methods) == set((accepted + ' ' + rejected).split()), methods
    for name in accepted.split():
        assert methods[name].startswith('stone'), (name, methods[name])
    for name in rejected.split():
        assert methods[name].startswith('not-stone'), (name, methods[name])
    return methods


rows = verdicts('tests/lock_regions/variants.cpp')
expected = {'Counter::' + name for name in
            'read localBorrow basic choose checked unique copy twice helper separate'.split()}
expected.update(['Queue::push', 'Queue::first'])
assert len(rows) == 32, rows
assert {key for key, val in rows.items() if val.startswith('stone')} == expected, rows
assert "parameter 'f'" in rows['Counter::callback']
assert 'throws something other' in rows['Counter::reacquire']
assert 'std::unique_lock' in rows['Counter::unique']
assert 'unlocked field access' in rows['Counter::handler']
assert 'nested acquisition' in rows['Counter::badHelper']

rows = verdicts('corpus/823_self_locking_class.cpp')
assert 'takes the lock of Counter again' in rows['Counter::quadrupled']
for name in ('Waiter::direct', 'Waiter::indirect'):
    assert rows[name].startswith('not-stone') and 'thread' in rows[name], (name, rows)
rows = verdicts('corpus/824_self_locking_cross_tu/account.cpp', 'corpus/824_self_locking_cross_tu/ledger.cpp')
for name in ('Account::settle', 'Ledger::audit'):
    assert 'takes the lock of' in rows[name], (name, rows)

check('review', 'Counter',
      'read safe get finalCall span view outside lateGuard via after',
      'callback unlocked foreign cleanup temporary twoSteps indirect call leak leak2')
check('closures', 'Counter',
      'read length simpleLambda outside readCapture',
      'viaLambda nestedCapture caughtCapture wrapped emplaced vectorCase lateCall pass forwarded')
bindings = check('bindings', 'Bindings',
      'directAlias',
      'erasedCopy unchanged outside aliasCapture chain initCapture caughtInit erasedCapture erasedAlias erasedAssign '
      'invoke viaRef delegated')
for name in 'aliasCapture chain erasedCapture'.split():
    assert 'borrows from the receiver after unlocking' in bindings[name], bindings[name]
assert 'dispatches to non-stone' in bindings['erasedCopy']
assert 'STN-219' in bindings['unchanged']

invocations = check('invocation', 'Invocation', '', 'invoke wrapped algorithm both harmless outside')
for name in 'invoke wrapped algorithm both'.split():
    assert 'thread operation under lock' in invocations[name], invocations[name]
# Passing a local closure to invoke still falls outside Stone's lambda rules.
for name in 'harmless outside'.split():
    assert 'can only be called' in invocations[name], invocations[name]

exits = check('exits', 'Exits', 'reacquire before', 'unlocked')
assert 'unlocked field access' in exits['unlocked']

inputs = check('inputs', 'Box',
               'ref mut read increment span spanConst viewRef spanRef ptr vec',
               'viewOut helperOut escaped late lateMutable unlocked')
for name in 'viewOut helperOut'.split():
    assert 'potential output loan' in inputs[name], inputs[name]
for name in 'late lateMutable'.split():
    assert 'borrows from the receiver after unlocking' in inputs[name], inputs[name]
assert 'only values leave the lock' in inputs['escaped']
assert 'without the receiver' in inputs['unlocked']

copies = check('inputs', 'ViewCopies',
               'copyView copyString readView readString copyRef',
               'rebindAlias rebindAfterCopy')
for name in 'rebindAlias rebindAfterCopy'.split():
    assert 'potential output loan' in copies[name], copies[name]

uses = check('inputs', 'ViewUses',
             'refBraces stringBraces forward forwardRef copyAssign',
             'escape escapeCopy alias')
for name in 'escape escapeCopy alias'.split():
    assert 'potential output loan' in uses[name], uses[name]
