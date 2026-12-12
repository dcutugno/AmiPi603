#!/usr/bin/env python3
"""MPL-2.0. Exercise the shipped client without opening a network socket."""
import contextlib
import io
import os
import pathlib
import runpy
import struct
import sys
from unittest.mock import patch
CLIENT = pathlib.Path(__file__).resolve().parents[2]/'tools/amipi603-console.py'
class Nc:
    def __init__(self, mode='ok'):
        fd,self.fd = os.pipe(); self.stdout = os.fdopen(fd,'rb',buffering=0)
        self.stdin = self; self.requests = []; self.mode = mode
    def write(self, request):
        self.requests.append(request)
        assert len(request)==2 and request[0]==ord('J') and request[1]<=6
        if self.mode == 'lost': os.close(self.fd); self.fd = None; return
        v = [0]*72; v[:6] = [1,255 if self.mode=='disabled' else 0,min(request[1],2),int(request[1]>=2),48000,3546895]
        v[6:24] = [524300,524299,0,0,0,0,0,2097152,524288,0,999,14,0,0,0,1,1,1]
        v[37] = 7; v[38] = 31
        if self.mode != 'legacy': v[0] = 2; v += [1, 0]
        if self.mode not in ('legacy','v2'): v[0] = 3; v += [1, 48000, 28000, 3, 0]
        if self.mode not in ('legacy','v2','v3'): v[0] = 4; v += [12,40,1,0x76400000,0x7000,104,0x7ef5,1,0x76400000,0,0xfe007c00]
        if self.mode not in ('legacy','v2','v3','v4'): v[0] = 5; v += [4]
        if self.mode not in ('legacy','v2','v3','v4','v5'): v[0]=6; v += [1,0,0,0xbfe001,1]
        if self.mode not in ('legacy','v2','v3','v4','v5','v6'): v[0]=7; v += [max(0,request[1]-3) if 3<=request[1]<=5 else 0,2]+[0]*10+[256,0]+[0]*28
        if self.mode=='busfail': v[1]=12; v[2]=4; v[3]=0; v[92]=3; v[93]=1
        if self.mode=='early': v[1]=11; v[2]=v[3]=0; v[91]=v[95]=0
        if self.mode=='waiting': v[2]=5; v[3]=1
        data = struct.pack('>'+str(len(v))+'I',*v) if self.mode != 'malformed' else b''
        os.write(self.fd,b'J'+struct.pack('>H',len(data))+data)
    def kill(self):
        if self.fd is not None: os.close(self.fd)
        self.stdout.close()
def run(args, mode='ok'):
    nc,out = Nc(mode),io.StringIO()
    with patch('subprocess.Popen',return_value=nc), patch.object(sys,'argv',[str(CLIENT),'test.invalid','paula-hdmi']+args), contextlib.redirect_stdout(out):
        try: runpy.run_path(str(CLIENT),run_name='__main__')
        except SystemExit as exc: code = exc.code
        else: raise AssertionError('no exit')
    return nc.requests,out.getvalue(),code
for name,n in (('on',1),('off',0),('state',2)):
    req,text,code = run([name]); assert req == [b'J'+bytes([n])] and code == 0
    for expected in ('sample_rate=48000','snapshot_reads=524288','snapshot_bytes=2097152','ring_overflows=0',
                     'external_dma_writes=unknown','ch0:','resyncs=7 setup_mask=0x1f','led_filter=1 filter_clips=0','dma=1 ring_lead_ms=48.000 ring_min_ms=28.000 recoveries=3',
                     'dma_channel=12 dma_bits=40 dma_phys=0x0176400000 dma_dt_mask=0x00007000',
                     'dma_legacy_reason=104:physical-range-or-alignment','auto_restarts=4','bus_ready=1 guest_rtg_ready=1 bus_result=0:ok bus_timeouts=0 bus_last=0xbfe001'):
        assert expected in text, text
for mode in ('lost','malformed','disabled'):
    req,text,code = run(['on'],mode); assert req == [b'J\1'] and code != 0
for args in ([],['takeover'],['on','extra']):
    req,text,code = run(args); assert not req and code != 0
print('PASS paula-hdmi CLI on/off/state, counters/channels, missing/disabled/malformed replies; no mutation retries')

req,text,code = run(['state'],'legacy'); assert code == 0 and 'led_filter=unavailable' in text

req,text,code = run(['state'],'v2'); assert code == 0 and 'led_filter=1 filter_clips=0' in text

req,text,code = run(['state'],'v3'); assert code == 0 and 'dma=1' in text and 'dma_phys=' not in text

req,text,code = run(['state'],'v4'); assert code == 0 and 'dma_phys=' in text and 'auto_restarts=' not in text
req,text,code = run(['state'],'waiting'); assert code == 0 and 'enabled=1 phase=waiting-hdmi' in text

req,text,code = run(['state'],'v5'); assert code == 0 and 'auto_restarts=4' in text and 'bus_ready=' not in text

req,text,code = run(['on'],'early'); assert code == 1 and req == [b'J\1'] and 'result=11:bus-not-ready' in text and 'bus_ready=0 guest_rtg_ready=0' in text

req,text,code = run(['state'],'busfail'); assert code == 1 and 'result=12:bus-access-failed' in text and 'bus_result=3:transaction-timeout' in text

for name,action in (('full',3),('silent',4),('observer-only',5)):
    req,text,code=run(['mode',name]); assert req==[b'J'+bytes([action])] and code==0 and f'mode={name} renderer_core=2' in text
    assert 'observer_mean_cycles=0.00' in text and 'core2 other_including_idle_us=0' in text and 'yield_delay_us=0' in text
req,text,code=run(['stats-reset']); assert req==[b'J\6'] and code==0
req,text,code=run(['state'],'v6'); assert code==0 and 'renderer_core=' not in text
for args in (['mode'],['mode','bogus'],['mode','full','extra'],['core','1']):
    req,text,code=run(args); assert not req and code!=0
print('PASS CLI runtime modes, perf counters, reset, v6 compatibility, invalid arguments')
