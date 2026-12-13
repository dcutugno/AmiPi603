#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""Compile and execute the real startup and UDP U dispatch blocks."""
from pathlib import Path
import subprocess
import sys
root=Path(__file__).resolve().parents[2]
out=Path(sys.argv[1])
start=(root/'firmware/src/aarch64/start.c').read_text()
a=start.index('#ifdef PISTORM_ANY_MODEL',start.index('void secondary_boot(void)'))
b=start.index('\n    while(1)',a)
block=start[a:b]
program='''#include <assert.h>
#include <stdio.h>
#define PISTORM_ANY_MODEL
struct { int ppc_enable; } globals;
static int sd,usb,unavailable,logger,hk,ready;
void SDWorker(void){sd++;}
void SDWorkerReady(int enabled){assert(!enabled);ready++;}
void USBWorker(void){usb++;}
void USBUnavailable(void){unavailable++;}
void serial_writer(void){logger++;}
void ps_housekeeper(void){hk++;}
static void dispatch(int cpu_id,int async_log){
'''+block+'''
}
int main(void){
 for(int core=0;core<4;core++)for(int ppc=0;ppc<2;ppc++)for(int log=0;log<2;log++){
  sd=usb=unavailable=logger=hk=ready=0;globals.ppc_enable=ppc;dispatch(core,log);
  assert(usb==(PPC_BOARD && PPC_USB && core==1 && ppc && !log));
  assert(sd==(PPC_BOARD && !PPC_USB && core==1 && ppc && !log));
  assert(unavailable==(PPC_BOARD && PPC_USB && core==1 && ppc && log));
  assert(ready==(PPC_BOARD && core==1 && ppc && log));
  assert(hk==(core==2));assert(logger==(core==1 && log));
 }
 puts("PASS production core dispatch: USB/SD priority, async-log exclusion, core2 unchanged");
}
'''
(out/'dispatch.c').write_text(program)
for board in (0,1):
 for usb in (0,1):
  subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror',f'-DPPC_BOARD={board}',f'-DPPC_USB={usb}',str(out/'dispatch.c'),'-o',str(out/'dispatch')],check=True)
  subprocess.run([str(out/'dispatch')],check=True)
assert start.index('USBArm();')>start.index('BPPCInit(initramfs_loc')
rc=(root/'firmware/src/raspi/rc.c').read_text()
case=rc[rc.index("            case 'U':"):rc.index("            case 'P':")]
program='''#include <stdint.h>
#include <assert.h>
#include <stdio.h>
unsigned USBState(unsigned page,uint32_t* words){assert(page<=16);words[0]=1;words[1]=0;words[127]=0x12345678;return 128;}
static unsigned dispatch(uint8_t* f,unsigned n){uint8_t* p=f+42,*d=p+3;unsigned k=0;
switch(p[0]){
'''+case+'''
}return k;}
int main(void){uint8_t f[1514]={0};f[42]='U';f[39]=10;f[43]=16;assert(dispatch(f,44)==512);
#if PPC_USB
assert(f[45+508]==0x12 && f[45+511]==0x78 && !f[52]);
#else
assert(f[52]==255);
#endif
f[39]=9;assert(!dispatch(f,44));f[39]=11;assert(!dispatch(f,45));
f[39]=10;f[43]=17;assert(!dispatch(f,44));f[43]=0;assert(!dispatch(f,43));
puts("PASS production U datagrams: ON/OFF snapshot, exact UDP length, bad page, truncation, 512-byte bounded reply");}
'''
(out/'rc.c').write_text(program)
for usb in (0,1):
 subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-DPPC_BOARD=1',f'-DPPC_USB={usb}',str(out/'rc.c'),'-o',str(out/'rc')],check=True)
 subprocess.run([str(out/'rc')],check=True)
# Actual shared lock header, including the USB-only build with V3D disabled.
(out/'lock.c').write_text('''#include <assert.h>
#include "mailbox_lock.h"
unsigned rpi_mailbox_lock;
int main(void){assert(rpiMailboxTryAcquire());assert(!rpiMailboxTryAcquire());rpiMailboxRelease();assert(rpiMailboxTryAcquire());}
''')
for v3d in (0,1):
 subprocess.run(['cc','-std=c11','-DPPC_BOARD=1','-DPPC_USB=1',f'-DPPC_V3D={v3d}',
  '-I'+str(root/'firmware/include'),'-I'+str(root/'firmware/src/raspi'),str(out/'lock.c'),'-o',str(out/'lock')],check=True)
 subprocess.run([str(out/'lock')],check=True)
print('PASS shared mailbox lock: USB-only and USB+V3D builds')
