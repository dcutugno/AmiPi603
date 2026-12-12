#!/usr/bin/env python3
"""MPL-2.0. Compile unmodified Mesa layout functions from the local MIT snapshot as an oracle."""
import pathlib, subprocess, tempfile, os
root=pathlib.Path(__file__).resolve().parents[2]
mesa=pathlib.Path(os.environ.get('MESA_SOURCE', root/'tests/reference/mesa/src'))
import sys
if not mesa.is_dir():
    print('SKIP optional Mesa layout oracle: MESA_SOURCE not supplied')
    sys.exit(0)
r=(mesa/'gallium/drivers/v3d/v3d_resource.c').read_text()
t=(mesa/'broadcom/common/v3d_tiling.c').read_text()
ours=(root/'firmware/src/raspi/v3d_job.c').read_text()
def function(s,name):
    start=s.index(name+'(');start=s.rfind('\n',0,start)+1
    opening=s.index('{',start);end=opening+1;depth=1
    while depth:
        depth+=(s[end]=='{')-(s[end]=='}');end+=1
    return s[start:end]
source=r'''
#include <assert.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdlib.h>
#include <stdio.h>
#include "v3d_job.h"
#include "rtg3d_protocol.h"
#define align(v,a) (((v)+(a)-1)&~((a)-1))
#define DIV_ROUND_UP(v,a) (((v)+(a)-1)/(a))
#define PAGE_CACHE_UB_ROWS 32
#define PAGE_UB_ROWS_TIMES_1_5 6
#define PAGE_CACHE_MINUS_1_5_UB_ROWS 26
#define V3D_PAGE_CACHE_SIZE 32768
#define V3D_UIFBLOCK_ROW_SIZE 1024
#define V3D_UIFCFG_PAGE_SIZE 4096
#define PIPE_TEXTURE_1D 1
#define PIPE_TEXTURE_1D_ARRAY 2
#define PIPE_TEXTURE_3D 3
#define V3D_TILING_RASTER 0
#define V3D_TILING_LINEARTILE 1
#define V3D_TILING_UBLINEAR_1_COLUMN 2
#define V3D_TILING_UBLINEAR_2_COLUMN 3
#define V3D_TILING_UIF_NO_XOR 4
#define V3D_TILING_UIF_XOR 5
struct pipe_resource { unsigned width0,height0,depth0,array_size,nr_samples,last_level,target,format; };
struct v3d_resource_slice { unsigned tiling,ub_pad,offset,stride,padded_height,size; };
struct v3d_resource { struct pipe_resource base; unsigned cpp,tiled,size,cube_map_stride; struct v3d_resource_slice slices[12]; };
struct v3d_screen { unsigned unused; };
static unsigned u_minify(unsigned v,unsigned l) { v>>=l;return v?v:1; }
static unsigned util_next_power_of_two(unsigned v) { unsigned p=1;while(p<v)p*=2;return p; }
static unsigned util_format_get_blockwidth(unsigned f) { (void)f;return 1; }
static unsigned util_format_get_blockheight(unsigned f) { (void)f;return 1; }
static unsigned v3d_utile_width(unsigned cpp) { assert(cpp==4);return 4; }
static unsigned v3d_utile_height(unsigned cpp) { assert(cpp==4);return 4; }
'''
for name,ret in [('v3d_get_ub_pad','uint32_t'),('v3d_get_dimension_mpad','uint32_t'),('v3d_setup_slices','void')]:
    source+='\nstatic '+ret+'\n'+function(r,name)+'\n'
for name in ['v3d_get_utile_pixel_offset','v3d_get_lt_pixel_offset','v3d_get_ublinear_pixel_offset','v3d_get_uif_pixel_offset']:
    source+='\nstatic uint32_t\n'+function(t,name)+'\n'
source+=ours[ours.index('unsigned v3dUifOffset('):ours.index('\nvoid v3dJobStart(')]
source+=r'''
int main(void) {
    const unsigned dims[][2]={{1,1},{2,2048},{2048,2},{9,7},{64,64},{128,256},{641,479},{1024,1024},{1920,1080}};
    for (unsigned d=0;d<sizeof(dims)/sizeof(dims[0]);d++) {
        unsigned w=dims[d][0],h=dims[d][1];struct V3dMip own[12];
        unsigned bytes=v3dMipLayout(w,h,own);
        struct v3d_resource ref={0};ref.base=(struct pipe_resource){w,h,1,1,1,11,0,0};ref.cpp=4;ref.tiled=1;
        v3d_setup_slices(0,&ref,0,true);
        assert(own[0].offset==ref.slices[0].offset);
        uint8_t* used=calloc(1,bytes/4);assert(used);
        for(unsigned l=0;l<12;l++) {
            struct v3d_resource_slice* s=&ref.slices[l];
            assert(own[l].offset==s->offset&&own[l].width*4==s->stride);
            if(l)assert(own[l].height==s->padded_height);
            unsigned lw=u_minify(w,l),lh=u_minify(h,l);
            for(unsigned y=0;y<lh;y++)for(unsigned x=0;x<lw;x++) {
                unsigned at=v3dMipOffset(own+l,x,y),want;
                if(own[l].tiling==1)want=v3d_get_lt_pixel_offset(4,own[l].height,x,y);
                else if(own[l].tiling<4)want=v3d_get_ublinear_pixel_offset(4,x,y,own[l].tiling-1);
                else want=v3d_get_uif_pixel_offset(4,own[l].height,x,y,false);
                assert(at==own[l].offset+want&&at+4<=bytes&&!(at&3));
                assert(!used[at/4]);used[at/4]=1;
            }
        }
        free(used);
    }
    puts("PASS mip layouts against unmodified Mesa: 12 levels, NPOT/rectangular, LT/UB/UIF, padding, no overlap");
}
'''
# The extracted UIF helper uses ffs for powers of two.
source=source.replace('#include <stdio.h>','#include <stdio.h>\n#include <strings.h>')
with tempfile.TemporaryDirectory(prefix='v3d-mip-') as tmp:
    p=pathlib.Path(tmp);(p/'t.c').write_text(source)
    subprocess.run([os.environ.get('CC','cc'),'-std=gnu11','-O2','-Wall','-Wextra','-Werror','-Wno-unused-parameter','-Wno-sign-compare',
        '-I'+str(root/'firmware/src/raspi'),'-I'+str(root/'firmware/include'),str(p/'t.c'),'-o',str(p/'t')],check=True)
    subprocess.run([str(p/'t')],check=True)
