/* MPL-2.0. Actual tag parser, API constants only; no SDK/example source included. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#define TAG_DONE 0
#define TAG_IGNORE 1
#define TAG_MORE 2
#define TAG_SKIP 3
#define W3D_REPLACE 1
#define W3D_DECAL 2
#define W3D_MODULATE 3
#define W3D_BLEND 4
#define W3D_ADD 5
#define W3D_SUB 6
#define W3D_OFF 7
#define W3D_SUCCESS 0
#define W3D_ILLEGALINPUT 11
#define W3D_BLEND_STAGE 0x80204001u
#define W3D_COLOR_ARG_A 0x80204002u
#define W3D_ALPHA_ARG_C 0x80204007u
#define W3D_COLOR_COMBINE 0x80204008u
#define W3D_ALPHA_COMBINE 0x80204009u
#define W3D_BLEND_FACTOR 0x8020400au
#define W3D_COLOR_SCALE 0x8020400bu
#define W3D_ALPHA_SCALE 0x8020400cu
#define W3D_ENV_MODE 0x8020400du
struct TagItem { uintptr_t ti_Tag,ti_Data; };
typedef struct { float r,g,b,a; } W3D_Color;
static unsigned channel(float f) { return f>=1?255:f<=0?0:(unsigned)(f*255+.5f); }
static unsigned argb(float r,float g,float b,float a) { return channel(a)<<24|channel(r)<<16|channel(g)<<8|channel(b); }
#include "combine.h"
int main(void)
{
    uint32_t c[26],saved[26];rtg3dCombineDefault(c);
    assert(!setCombine(c,0));
    struct TagItem tags[]={{W3D_BLEND_STAGE,1},{W3D_ENV_MODE,W3D_MODULATE},{0,0}};
    assert(!setCombine(c,tags));assert(c[15]==4&&c[18]==3&&c[21]==11);
    assert(rtg3dCombineUses(c,2)&&rtg3dCombineUses(c,3));
    for (unsigned env=1;env<=7;env++) { tags[1].ti_Data=env;assert(setCombine(c,tags)==(env>=4&&env<=6?11u:0u)); }
    assert(!rtg3dCombineUses(c,3));
    for (unsigned stage=0;stage<2;stage++) for(unsigned arg=0;arg<63;arg++) for(unsigned part=0;part<2;part++) {
        unsigned group=arg/3,valid=(group<=4||group==20)&&(!part||arg%3!=0);
        for (unsigned complement=0;complement<2;complement++) {
            struct TagItem t[]={{W3D_BLEND_STAGE,stage},{W3D_COLOR_ARG_A+3*part,arg|(complement<<31)},{0,0}};
            memcpy(saved,c,sizeof(c));unsigned error=setCombine(c,t);
            assert(!!error==!valid);
            if(error)assert(!memcmp(saved,c,sizeof(c)));
            else { unsigned source=group==0?0:group==1?1:group==2?stage+2:group<=4?group-1:4;
                assert(c[4+11*stage+2+3*part]==(source|((arg%3==1||(part&&arg%3==2))?8:0)|(complement<<4))); }
        }
    }
    W3D_Color factor={.5f,.25f,.75f,1};
    struct TagItem t[]={{W3D_BLEND_STAGE,1},{W3D_BLEND_FACTOR,(uintptr_t)&factor},{W3D_COLOR_COMBINE,11},{W3D_COLOR_SCALE,4},{0,0}};
    assert(!setCombine(c,t));assert(c[25]==0xff8040bf&&c[15]==11&&c[23]==4);
    memcpy(saved,c,sizeof(c));t[3].ti_Data=3;assert(setCombine(c,t)==11&&!memcmp(c,saved,sizeof(c)));
    struct TagItem mixed[]={{W3D_BLEND_STAGE,0},{W3D_ENV_MODE,3},{W3D_COLOR_COMBINE,4},{0,0}};
    assert(setCombine(c,mixed)==11);assert(!memcmp(c,saved,sizeof(c)));
    struct TagItem loop[]={{TAG_MORE,0}};loop[0].ti_Data=(uintptr_t)loop;
    assert(setCombine(c,loop)==11);assert(!memcmp(c,saved,sizeof(c)));
    puts("PASS actual V5 combiner parser: stages/env, all argument groups/complements, factor/scales, atomic rejection and bounded tags");
    return 0;
}
