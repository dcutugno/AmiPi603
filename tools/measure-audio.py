#!/usr/bin/env python3
"""MPL-2.0. Interactive host recorder; run later with the Amiga powered on.
No deployment or guest program execution: benchmark commands are run on the Amiga.
"""
import argparse
import csv
import pathlib
import re
import subprocess
import sys
import time

HERE = pathlib.Path(__file__).resolve()
ROOT = HERE.parents[1] if HERE.parent.name == 'tools' else HERE.parents[2]
VARIANTS = ('off', 'observer-only', 'silent', 'full', 'off-repeat', 'full-repeat')
WORK = ('w3dtest', 'quake')

def sequence(remote, ask, wait, record):
    """Injectable recorder: host tests supply a fake RC and never open sockets."""
    try:
        for variant in VARIANTS:
            mode = variant.removesuffix('-repeat')
            for work in WORK:
                ask(f'[{variant}/{work}] Close Quake and stop the music player. Press Enter. ')
                remote('paula-hdmi', 'off'); wait('off')
                if mode != 'off':
                    remote('paula-hdmi', 'mode', mode)
                    remote('paula-hdmi', 'on'); wait('running')
                if work == 'w3dtest':
                    instruction = 'Start ShellPlayer/AHI paula.audio with Elysium. In Amiga Shell run: w3dtest -bench 200'
                else:
                    instruction = 'Launch GLQuake OS4 with AHI sound, select 640x480. In its console run: timedemo demo1'
                ask(instruction + '\nRun once as warm-up, leave sound running, then press Enter. ')
                wait('off' if mode == 'off' else 'running')
                remote('v3d', '9'); remote('state', '1')
                remote('paula-hdmi', 'stats-reset')
                before = remote('paula-hdmi', 'state')
                values = ask(instruction + '\nRun THREE times with unchanged settings. Enter the three FPS values separated by spaces: ')
                fps = [float(v) for v in values.split()]
                if len(fps) != 3 or any(not 0 < v < 100000 for v in fps):
                    raise ValueError('Expected three positive finite FPS values; raw logs were preserved.')
                after = remote('paula-hdmi', 'state')
                remote('v3d', '9'); remote('state', '1')
                notes = ask('Gaps/clicks, graphics/input/storage problems, LED/filter or other observations (Enter for none): ')
                record(variant, work, fps, before, after, notes)
    finally:
        remote('paula-hdmi', 'off'); wait('off')
        remote('paula-hdmi', 'mode', 'full') # Next manual on restores the normal mode; leave copy OFF.

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('host', nargs='?', help='Pi RC IP, only contacted without --dry-run')
    parser.add_argument('--out', default='build/paula-hdmi/hardware-performance')
    parser.add_argument('--dry-run', action='store_true')
    args = parser.parse_args()
    if args.dry_run:
        print('Variants: ' + ', '.join(VARIANTS))
        print('Each: off -> wait off -> mode/on (except off) -> wait running/dma=1; warm-up; v3d 9; state 1; stats-reset; state; THREE runs; state; v3d 9; state 1.')
        print('w3dtest -bench 200 with ShellPlayer/Elysium; GLQuake AHI sound 640x480: timedemo demo1. Final off, mode full.')
        return
    if not args.host:
        parser.error('host is required unless --dry-run')
    out = pathlib.Path(args.out); out.mkdir(parents=True, exist_ok=True)
    # Never overwrite an earlier hardware session.
    log = (out/'console.txt').open('x')
    summary = (out/'results.csv').open('x', newline='')
    writer = csv.writer(summary)
    writer.writerow(('variant','work','fps1','fps2','fps3','median_fps','observer_calls_delta','samples_delta','estimated_observer_cycles_delta','notes'))
    def remote(*command):
        argv = [sys.executable,str(ROOT/'tools/amipi603-console.py'),args.host,*command]
        print('$ ' + ' '.join(argv), file=log, flush=True)
        result = subprocess.run(argv, text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=60)
        print(result.stdout, end=''); print(result.stdout, file=log, flush=True)
        if result.returncode:
            raise RuntimeError('RC command failed; inspect console.txt. Mutations are not retried.')
        return result.stdout
    def wait(phase):
        end = time.monotonic()+180
        while time.monotonic()<end:
            state = remote('paula-hdmi','state')
            if f'phase={phase} ' in state:
                if phase=='running' and 'dma=1 ' not in state:
                    raise RuntimeError('DMA is required for this measurement; fallback would invalidate the comparison.')
                return
            if 'phase=fault-muted ' in state:
                raise RuntimeError('Copy faulted; inspect console.txt.')
            time.sleep(.5)
        raise RuntimeError('Timed out waiting for '+phase)
    def record(variant,work,fps,before,after,notes):
        def number(text,key):
            match=re.search(r'\b'+key+r'=(\d+)\b',text)
            if not match: raise RuntimeError('New performance firmware/CLI required: missing '+key)
            return int(match[1])
        calls=number(after,'observer_calls')-number(before,'observer_calls')
        samples=number(after,'observer_samples')-number(before,'observer_samples')
        cycles=number(after,'observer_cycles')-number(before,'observer_cycles')
        estimate=round(calls*cycles/samples) if samples else ''
        writer.writerow((variant,work,*fps,sorted(fps)[1],calls,samples,estimate,notes)); summary.flush()
        print(f'{variant}/{work} median FPS={sorted(fps)[1]}; recorded, no performance conclusion inferred.')
    try:
        sequence(remote,input,wait,record)
    finally:
        summary.close(); log.close()

if __name__ == '__main__':
    main()
