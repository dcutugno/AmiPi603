#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
import contextlib
import io
import os
from pathlib import Path
import runpy
import struct
import sys
from unittest.mock import patch
client=Path(__file__).resolve().parents[2]/'tools/amipi603-console.py'
class Nc:
 def __init__(self,reason=0,malformed=False,guest=False,read_only=0):
  fd,self.fd=os.pipe();self.stdout=os.fdopen(fd,'rb',buffering=0);self.stdin=self
  self.requests=[];self.reason=reason;self.malformed=malformed;self.guest=guest;self.read_only=read_only
 def write(self,request):
  assert request[:1]==b'U' and len(request)==2 and request[1]<=16
  self.requests.append(request);page=request[1];v=[0]*128;v[0]=1;v[1]=self.reason
  if not page:
   v[2:15]=[2,4,0xb0,0x100,5,11,45,0,1,2,0,3,16]
   v[15:28]=[77,102,0,0x21200000,0,0x21200000,2097152,0,0,0,0xc0000000,1,4]
   if self.guest:v[28:31]=[1,self.read_only,3]
  elif page==6:
   v[3:15]=[6,1,3,0x1234,0x5678,8,1,1,7,1,1,1]
   v[16:22]=[1,1,2,4096,3,0]
   v[112:127]=[4,3,14,0,17,12,3,0,3,1,4,2,0,100,1]
  body=b'' if self.malformed else struct.pack('>128I',*v)
  os.write(self.fd,b'U'+struct.pack('>H',len(body))+body)
 def kill(self):os.close(self.fd);self.stdout.close()
def run(args,**kw):
 nc=Nc(**kw);out=io.StringIO()
 with patch('subprocess.Popen',return_value=nc),patch.object(sys,'argv',[str(client),'test.invalid','usb']+args),contextlib.redirect_stdout(out):
  try:runpy.run_path(str(client),run_name='__main__')
  except SystemExit as e:code=e.code
  else:raise AssertionError('no exit')
 return nc.requests,out.getvalue(),code
requests,out,code=run(['state'])
assert code==0 and requests==[b'U'+bytes([p]) for p in range(17)]
assert 'pcie=ready link=0x000000b0 xhci=0x0100 ports=5' in out
assert 'VID:PID=1234:5678 class=0x08 configured=1 generation=7 root_port=1 hub_port=1' in out
assert 'blocks=4294967298 block_bytes=4096 capacity_bytes=17592186052608' in out
assert 'controller_resets=1 sense_errors=4 sd_checks=77 sd_max_gap_us=102' in out
assert 'DMA physical=0x21200000 bus=0x21200000 bytes=2097152 inbound_bus=0x0 inbound_bytes=3221225472' in out
for reason,text in ((304,'pcie-timeout'),(404,'xhci-timeout'),(701,'worker-unavailable'),(255,'build-disabled'),(9,'snapshot-busy')):
 _,out,code=run(['state'],reason=reason);assert code==0 and text in out
for args in ([],['on'],['state','extra']):
 requests,_,code=run(args);assert not requests and code!=0
_,_,code=run(['state'],malformed=True);assert code!=0
print('PASS real usb state CLI: all read-only pages, hub topology, 64-bit/4K capacities, counters, DMA mapping, reason codes, malformed/invalid requests')

requests,out,code=run(['state'])
assert code==0 and 'enumeration=failed attempts=3/3 retry_ms=0 last_step=configure-hub-slot detail=0x00000000 result=3 cc=17 cmd=12 failures=3 attachment=1' in out
assert 'hub_ports=4 ttt=2 mtt=0 power_good_ms=100 status=control-poll' in out
print('PASS usb state CLI: enumeration state, attempt limit, retry timer, precise step/CC/command and hub polling fields')

for ro in (0,1):
 _,out,code=run(['state'],guest=True,read_only=ro)
 assert code==0 and f'read_only={ro} guest_units=3' in out
print('PASS USB console reports guest write protection and stable unit count')
