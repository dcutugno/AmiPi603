/* SPDX-License-Identifier: MPL-2.0 */
/*
    r3dpoke <step>: one operation on the 3D registers of the card per run, to find which one a fault comes from.
      1  read the card id and the protocol version          2  submit a buffer of length 0 (expect status 1)
      3  SET_TARGET 64x64 at the start of the video memory + CLEAR of 8x8 pixels (draws 8x8 dots on the screen)
      4  as 3, then one flat triangle     5  the triangle outside the target     6  one point instead
    Prints the status register after the step. Built by build-driver.sh's compiler line (see the end of this file).
*/
#include <exec/execbase.h>
#include <interfaces/exec.h>
#include <interfaces/dos.h>
#include <stdint.h>
#include "rtg3d_protocol.h"
#define CARD(o) (*(volatile uint32_t *)(0x00f70000 + (o)))
static uint32_t buf[64] __attribute__((aligned(4096)));
static uint32_t vtx[24] __attribute__((aligned(4096)));
static uint32_t f(float x) { union { float f; uint32_t u; } v = { x }; return v.u; }

int _start(char *args, int length, struct ExecBase *sys)
{
    struct ExecIFace *e = (struct ExecIFace *)sys->MainInterface;
    struct Library *dos = e->OpenLibrary(e, "dos.library", 50);
    struct DOSIFace *d = (struct DOSIFace *)e->GetInterface(e, dos, "main", 1, 0);
    int step = args[0] - '0', n = 0;
    uint32_t a[4];
    if (step >= 1) {
        a[0] = CARD(0x100); CARD(RTG3D_REG_QUERY) = RTG3D_QUERY_VERSION; a[1] = CARD(RTG3D_REG_QUERY);
        d->VPrintf(d, "id %08lx version %ld\n", a);
    }
    if (step == 2) { CARD(RTG3D_REG_ADDRESS) = (uint32_t)buf; CARD(RTG3D_REG_SUBMIT) = 0; }
    if (step >= 3) {
        buf[n++] = RTG3D_SET_TARGET; buf[n++] = 7; buf[n++] = 0; buf[n++] = 64; buf[n++] = 64; buf[n++] = 4096; buf[n++] = RTG3D_RGB565_LE;
        buf[n++] = RTG3D_CLEAR; buf[n++] = 9; buf[n++] = RTG3D_CLEAR_COLOR | RTG3D_CLEAR_DEPTH; buf[n++] = 0; buf[n++] = 0;
        buf[n++] = 8; buf[n++] = 8; buf[n++] = 0xffff0000; buf[n++] = f(1.0f);
    }
    if (step >= 4) {
        static const float xy[3][2] = { { 2, 2 }, { 30, 4 }, { 6, 28 } };
        for (int i = 0; i < 3; i++) {
            uint32_t *v = vtx + 8 * i;
            v[0] = f(xy[i][0]); v[1] = f(xy[i][1]); v[2] = f(0.5f); v[3] = f(1.0f); v[4] = v[5] = 0; v[6] = 0xff00ff00; v[7] = 0;
        }
        if (step == 5) for (int i = 0; i < 3; i++) vtx[8 * i] = f(200.0f + 10 * i);    /* 5: triangle outside the target */
        buf[n++] = RTG3D_DRAW; buf[n++] = 7; buf[n++] = step == 6 ? RTG3D_POINTS : RTG3D_TRIANGLES; buf[n++] = step == 6 ? 1 : 3;   /* 6: one point */ buf[n++] = (uint32_t)vtx; buf[n++] = 0; buf[n++] = 0;
    }
    if (step >= 3 && step != 7) { CARD(RTG3D_REG_ADDRESS) = (uint32_t)buf; CARD(RTG3D_REG_SUBMIT) = n * 4; }   /* 7: build the buffer of 4, do not submit */
    if (step == 7) { a[0] = n; a[1] = vtx[0]; a[2] = vtx[8]; a[3] = buf[n - 3]; d->VPrintf(d, "built %ld words, x0 %08lx x1 %08lx, vertex address %08lx\n", a); }
    a[0] = CARD(RTG3D_REG_STATUS); a[1] = step;
    d->VPrintf(d, "status %08lx after step %ld\n", a);
    return 0;
}
