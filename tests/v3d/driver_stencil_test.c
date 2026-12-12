/* MPL-2.0. Compile actual stencil callbacks using only documented API layouts needed here. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include "rtg3d_protocol.h"
#define W3D_SUCCESS 0
#define W3D_ILLEGALINPUT 11
#define W3D_NOSTENCILBUFFER 26
#define W3D_TRUE 1
#define W3D_FALSE 0
struct Interface { int unused; };
struct enc { int unused; };
struct dctx { struct enc e;unsigned stencil[8]; };
typedef struct { void* driver;unsigned stbufferalloc,width,height;struct {int left,top,width,height;} scissor; } W3D_Context;
static unsigned backend_caps=RTG3D_CAP_STENCIL,seen[9],calls;
static unsigned begin(W3D_Context* c,int* mine) { (void)c;*mine=0;return 0; }
static void end(W3D_Context* c,int mine) { (void)c;(void)mine; }
static unsigned enc_finish(struct enc* e) { (void)e;return 0; }
static unsigned enc_stencil_io(struct enc* e,const unsigned* a) { (void)e;for(unsigned i=0;i<9;i++)seen[i]=a[i];calls++;return 0; }
#include "stencil.h"
int main(void)
{
    struct dctx d={0};W3D_Context c={&d,0,64,64,{-2,3,7,9}};unsigned value=0x18a;
    assert(!W3DHW_AllocStencilBuffer(0,&c)&&c.stbufferalloc);
    assert(!W3DHW_SetWriteMask(0,&c,0x1af)&&d.stencil[4]==0xaf);
    assert(!W3DHW_ClearStencilBuffer(0,&c,&value));
    assert(seen[0]==0&&seen[1]==0&&seen[2]==3&&seen[3]==5&&seen[4]==9&&seen[6]==0x8a&&seen[8]==0xaf);
    unsigned cmp[]={0,0,7,1,3,2,6,4,5};
    for(unsigned i=1;i<=8;i++) {
        assert(!W3DHW_SetStencilFunc(0,&c,i,0x123,0x1f0));assert(d.stencil[1]==cmp[i]&&d.stencil[2]==0x23&&d.stencil[3]==0xf0);
        assert(!W3DHW_SetStencilOp(0,&c,i,i,i));assert(d.stencil[5]==(i<3?2-i:i-1)&&d.stencil[6]==d.stencil[5]&&d.stencil[7]==d.stencil[5]);
    }
    assert(W3DHW_SetStencilFunc(0,&c,9,0,0)==11&&W3DHW_SetStencilOp(0,&c,0,1,1)==11);
    assert(!W3DHW_FillStencilBuffer(0,&c,1,2,3,4,16,(void*)(uintptr_t)0x4000));assert(seen[0]==1&&seen[5]==16&&seen[6]==0x4000);
    assert(!W3DHW_WriteStencilSpan(0,&c,1,2,3,(uint32_t*)(uintptr_t)0x4000,(uint8_t*)(uintptr_t)0x8000));assert(seen[7]==0x8000&&seen[5]==32);
    assert(!W3DHW_ReadStencilSpan(0,&c,1,2,3,(uint32_t*)(uintptr_t)0x4000));assert(seen[0]==2&&seen[3]==3);
    assert(!W3DHW_ReadStencilPixel(0,&c,1,2,&value));assert(seen[0]==2&&seen[3]==1);
    assert(!W3DHW_WriteStencilPixel(0,&c,1,2,7));assert(seen[0]==1&&seen[3]==1);
    assert(!W3DHW_FreeStencilBuffer(0,&c)&&!c.stbufferalloc);
    assert(W3DHW_ReadStencilPixel(0,&c,1,2,&value)==26&&calls==6);
    puts("PASS actual stencil driver callbacks: ABI argument order, allocation, comparisons/ops, rectangle, mask and synchronous read/write spans");
    return 0;
}
