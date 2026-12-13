#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
from pathlib import Path
import subprocess,sys
root=Path(__file__).resolve().parents[2]
s=(root/'firmware/src/boards/blizzardppc.c').read_text()
a=s.index('    if (offset >= 0x70000)',s.index('static uint32_t board_access'))
b=s.index('    if (offset >= 0x60000)',a)
source='''#include <assert.h>
#include <stdint.h>
#include <stdio.h>
static unsigned port_off[2];
#define RTGPort(a,b,c,d) 1
#define WiFiPort(a,b,c,d) 2
#define SDPort(a,b,c,d) 3
#define USBPort(a,b,c,d) 4
static unsigned access(unsigned offset,int from_ppc) {
'''+s[a:b]+'''return 9;}
int main(void) {
 for(unsigned off=0;off<0x800;off+=4) {
 unsigned block=off&0xff00;
 unsigned expected=block==0x100?1:block==0x200?2:(PPC_USB && block==0x300)?4:3;
 assert(access(0x70000+off,1)==expected);assert(!access(0x70000+off,0));
 }
 port_off[0]=port_off[1]=1;assert(!access(0x70100,1));assert(!access(0x70200,1));
 assert(access(0x70000,1)==3);assert(access(0x70300,1)==(PPC_USB?4:3));
 puts("PASS actual board dispatch: USB conditional subwindow, SD/RTG/Wi-Fi unchanged, PPC only");
}
'''
out=Path(sys.argv[1]);(out/'dispatch.c').write_text(source)
for flag in (0,1):
 subprocess.run(['cc','-std=c11','-Wall','-Werror',f'-DPPC_USB={flag}',str(out/'dispatch.c'),'-o',str(out/'dispatch')],check=True)
 subprocess.run([str(out/'dispatch')],check=True)
