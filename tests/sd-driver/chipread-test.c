/* SPDX-License-Identifier: MPL-2.0. Execute the real Shell tool with deterministic Exec/DOS. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define _start chipread_start
#include "chipread.c"
#undef _start

static struct DOSIFace dos;
static struct Library library;
static struct RDArgs rdargs;
static char output[2048];
static unsigned output_n,opened,closed,position,allocs,freed;
static unsigned file_size=8193,clock_tick,clock_step=2,short_read,corrupt,fail_read,no_memory;
static void *chip_address;
static void say(struct DOSIFace *d,const char *s) {
    (void)d; size_t n=strlen(s); assert(output_n+n<sizeof(output));
    memcpy(output+output_n,s,n+1);output_n+=n;
}
static struct Library *open_lib(struct ExecIFace *e,const char *s,ULONG v) {
    (void)e;assert(!strcmp(s,"dos.library") && v==53);return &library;
}
static struct Interface *get_if(struct ExecIFace *e,struct Library *l,const char *s,ULONG v,const struct TagItem *t) {
    (void)e;assert(l==&library && !strcmp(s,"main") && v==1 && !t);return (struct Interface *)&dos;
}
static void drop_if(struct ExecIFace *e,struct Interface *i) { (void)e;assert(i==(struct Interface *)&dos); }
static void close_lib(struct ExecIFace *e,struct Library *l) { (void)e;assert(l==&library); }
static APTR allocate(struct ExecIFace *e,ULONG size,ULONG flags) {
    (void)e; assert(size==(file_size ? file_size : 1));
    assert(flags==MEMF_CHIP || flags==MEMF_SHARED);
    if (no_memory) return NULL;
    void *p=malloc(size);assert(p);allocs++;if(flags==MEMF_CHIP)chip_address=p;return p;
}
static void release_mem(struct ExecIFace *e,APTR p) { (void)e;assert(p);freed++;free(p); }
static ULONG kind(struct ExecIFace *e,const void *p) { (void)e;return p==chip_address ? MEMF_CHIP : MEMF_SHARED; }
static BPTR open_file(struct DOSIFace *d,const char *s,LONG mode) {
    (void)d;assert(!strcmp(s,"test module.mod") && mode==MODE_OLDFILE);position=0;return ++opened;
}
static int64_t size_file(struct DOSIFace *d,BPTR f) { (void)d;assert(f==1);return file_size; }
static void close_file(struct DOSIFace *d,BPTR f) { (void)d;assert(f==opened);closed++; }
static LONG read_bytes(struct DOSIFace *d,BPTR f,void *buffer,LONG n) {
    (void)d;assert(f==opened && f>=2 && n>0);
    if(fail_read) return -1;
    if((unsigned)n>file_size-position)n=file_size-position;
    if(short_read && n>129)n=129;
    for(LONG i=0;i<n;i++)((uint8_t *)buffer)[i]=(uint8_t)((position+i)*7+(corrupt && f==3));
    position+=n;return n;
}
static struct DateStamp *date(struct DOSIFace *d,struct DateStamp *t) {
    (void)d;t->ds_Days=2;t->ds_Minute=3;t->ds_Tick=clock_tick;clock_tick+=clock_step;return t;
}
static struct RDArgs *args(struct DOSIFace *d,const char *s,LONG *v,struct RDArgs *r) {
    (void)d;assert(!strcmp(s,"FILE/A") && !r);v[0]=(LONG)(uintptr_t)"test module.mod";return &rdargs;
}
static void free_args(struct DOSIFace *d,struct RDArgs *r) { (void)d;assert(r==&rdargs); }
int main(void) {
    struct ExecIFace e={.OpenLibrary=open_lib,.GetInterface=get_if,.DropInterface=drop_if,.CloseLibrary=close_lib,
        .AllocVec=allocate,.FreeVec=release_mem,.TypeOfMem=kind};
    struct ExecBase sys={.MainInterface=&e};
    dos=(struct DOSIFace){.PutStr=say,.Open=open_file,.Close=close_file,.Read=read_bytes,
        .GetFileSize=size_file,.DateStamp=date,.ReadArgs=args,.FreeArgs=free_args};
    for(unsigned test=0;test<6;test++) {
        output[0]=0;output_n=opened=closed=clock_tick=0;short_read=test==1;corrupt=test==2;
        fail_read=test==3;no_memory=test==4;clock_step=test==5 ? 0 : 2;
        int result=chipread_start(NULL,0,&sys);
        assert(result==((corrupt||fail_read||no_memory) ? 20 : 0));
        assert(allocs==freed && opened==closed);
        if(!result) {
            assert(strstr(output,"PASS 8193 bytes identical"));
            assert(strstr(output,test==5 ? ">= 409650 bytes/s" : "204825 bytes/s"));
        } else assert(strstr(output,"FAIL"));
    }
    puts("PASS: chipread real entrypoint, CHIP/SHARED compare, short reads, mismatch/read/allocation failures, timing and cleanup");
    return 0;
}
