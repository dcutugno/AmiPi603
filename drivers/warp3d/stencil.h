/* This Source Code Form is subject to the Mozilla Public License, v. 2.0.
 * If a copy was not distributed with this file, see http://mozilla.org/MPL/2.0/.
 * Original stencil transfer implementation. */
#pragma once
static uint32_t stencilTransfer(W3D_Context* c, unsigned op, unsigned x, unsigned y,
                               unsigned width, unsigned height, unsigned bits, uintptr_t data, uintptr_t mask)
{
    if (!c->stbufferalloc) return W3D_NOSTENCILBUFFER;
    int mine; unsigned error = begin(c, &mine);
    if (error) return error;
    struct dctx* d = c->driver;
    unsigned a[9] = { op, x, y, width, height, bits, data, mask, d->stencil[4] };
    error = enc_stencil_io(&d->e, a);
    end(c, mine);
    return error ? W3D_ILLEGALINPUT : W3D_SUCCESS;
}
static uint32_t W3DHW_AllocStencilBuffer(struct Interface* self, W3D_Context* c)
{
    (void)self;
    if (!(backend_caps & RTG3D_CAP_STENCIL)) return W3D_NOSTENCILBUFFER;
    c->stbufferalloc = W3D_TRUE;
    return W3D_SUCCESS;
}
static uint32_t W3DHW_FreeStencilBuffer(struct Interface* self, W3D_Context* c)
{
    (void)self;
    unsigned error = enc_finish(&((struct dctx*)c->driver)->e);
    c->stbufferalloc = W3D_FALSE;
    return error ? W3D_ILLEGALINPUT : W3D_SUCCESS;
}
static uint32_t W3DHW_ClearStencilBuffer(struct Interface* self, W3D_Context* c, uint32_t* value)
{
    (void)self;
    int x=c->scissor.left,y=c->scissor.top,w=c->scissor.width,h=c->scissor.height;
    if(x<0) { w+=x;x=0; } if(y<0) { h+=y;y=0; }
    if(x>(int)c->width||y>(int)c->height||w<=0||h<=0) return W3D_SUCCESS;
    if(w>(int)c->width-x) w=c->width-x;
    if(h>(int)c->height-y) h=c->height-y;
    return stencilTransfer(c,0,x,y,w,h,8,value?*value&255:0,0);
}
static uint32_t W3DHW_FillStencilBuffer(struct Interface* self,W3D_Context* c,uint32_t x,uint32_t y,
                                      uint32_t w,uint32_t h,uint32_t depth,void* data)
{
    (void)self;
    return stencilTransfer(c,1,x,y,w,h,depth,(uintptr_t)data,0);
}
static uint32_t W3DHW_ReadStencilSpan(struct Interface* self,W3D_Context* c,uint32_t x,uint32_t y,uint32_t n,uint32_t* data)
{
    (void)self;return stencilTransfer(c,2,x,y,n,1,32,(uintptr_t)data,0);
}
static uint32_t W3DHW_ReadStencilPixel(struct Interface* self,W3D_Context* c,uint32_t x,uint32_t y,uint32_t* data)
{
    return W3DHW_ReadStencilSpan(self,c,x,y,1,data);
}
static uint32_t W3DHW_WriteStencilSpan(struct Interface* self,W3D_Context* c,uint32_t x,uint32_t y,uint32_t n,uint32_t* data,uint8_t* mask)
{
    (void)self;return stencilTransfer(c,1,x,y,n,1,32,(uintptr_t)data,(uintptr_t)mask);
}
static uint32_t W3DHW_WriteStencilPixel(struct Interface* self,W3D_Context* c,uint32_t x,uint32_t y,uint32_t value)
{
    return W3DHW_WriteStencilSpan(self,c,x,y,1,&value,0);
}
static uint32_t W3DHW_SetStencilFunc(struct Interface* self,W3D_Context* c,uint32_t func,uint32_t ref,uint32_t mask)
{
    (void)self;
    static const unsigned compare_st[9]={0,0,7,1,3,2,6,4,5};
    if(func<1||func>8) return W3D_ILLEGALINPUT;
    struct dctx* d=c->driver;d->stencil[1]=compare_st[func];d->stencil[2]=ref&255;d->stencil[3]=mask&255;
    return W3D_SUCCESS;
}
static uint32_t W3DHW_SetStencilOp(struct Interface* self,W3D_Context* c,uint32_t fail,uint32_t zfail,uint32_t zpass)
{
    (void)self;struct dctx* d=c->driver;
    if(!fail||fail>8||!zfail||zfail>8||!zpass||zpass>8) return W3D_ILLEGALINPUT;
    d->stencil[5]=fail<=2?2-fail:fail-1;d->stencil[6]=zfail<=2?2-zfail:zfail-1;d->stencil[7]=zpass<=2?2-zpass:zpass-1;
    return W3D_SUCCESS;
}
static uint32_t W3DHW_SetWriteMask(struct Interface* self,W3D_Context* c,uint32_t mask)
{
    (void)self;((struct dctx*)c->driver)->stencil[4]=mask&255;return W3D_SUCCESS;
}
