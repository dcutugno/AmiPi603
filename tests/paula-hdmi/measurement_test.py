#!/usr/bin/env python3
"""MPL-2.0. Recorder sequencing and cleanup, entirely fake RC; no network."""
import importlib.util
import pathlib
import subprocess
import sys
from unittest.mock import patch
path=pathlib.Path(__file__).resolve().parents[2]/'tools/measure-audio.py'
spec=importlib.util.spec_from_file_location('measurement',path)
m=importlib.util.module_from_spec(spec); spec.loader.exec_module(m)
commands=[]; records=[]; phase='off'; mode='full'
def remote(*args):
    global phase,mode
    commands.append(args)
    if args[:2]==('paula-hdmi','off'): phase='off'
    if args[:2]==('paula-hdmi','on'): phase='running'
    if args[:2]==('paula-hdmi','mode'):
        assert phase=='off'; mode=args[2]
    return 'fake state'
def wait(expected): assert phase==expected
def ask(question): return '27.5 28 27' if 'THREE' in question else ''
with patch('subprocess.run',side_effect=AssertionError('No real RC allowed')):
    m.sequence(remote,ask,wait,lambda *r:records.append(r))
assert len(records)==12 and phase=='off' and mode=='full'
assert sum(c==('paula-hdmi','on') for c in commands)==8
assert sum(c==('v3d','9') for c in commands)==24
assert sum(c==('paula-hdmi','stats-reset') for c in commands)==12
assert commands[-2:]==[('paula-hdmi','off'),('paula-hdmi','mode','full')]
try:
    m.sequence(remote,lambda _: (_ for _ in ()).throw(KeyboardInterrupt()),wait,lambda *r:None)
except KeyboardInterrupt: pass
else: raise AssertionError('Expected interrupt')
assert phase=='off' and mode=='full'
result=subprocess.run([sys.executable,str(path),'--dry-run'],capture_output=True,text=True,check=True)
assert 'timedemo demo1' in result.stdout and 'observer-only' in result.stdout
print('PASS hardware recorder: 12 paired workload variants, three runs each, warm-up/counters, abort cleanup, dry-run; no hardware contacted')
