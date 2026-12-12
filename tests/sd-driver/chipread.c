/* SPDX-License-Identifier: MPL-2.0
 * OS4 Shell: chipread FILE. Explicit interface Self, no variadic OS calls or C runtime. */
#include <dos/dos.h>
#include <exec/execbase.h>
#include <exec/memory.h>
#include <interfaces/exec.h>
#include <interfaces/dos.h>
#include <stdint.h>

static void number(struct DOSIFace *d, uint64_t value)
{
    char text[24]; unsigned at=sizeof(text)-1;
    text[at]=0;
    do { text[--at]='0'+value%10; value/=10; } while (value);
    d->PutStr(d,text+at);
}
static int64_t ticks(const struct DateStamp *t)
{
    return ((int64_t)t->ds_Days*24*60+t->ds_Minute)*60*TICKS_PER_SECOND+t->ds_Tick;
}
static int read_file(struct DOSIFace *d, const char *path, uint8_t *data, uint32_t size, const char *kind)
{
    BPTR file=d->Open(d,path,MODE_OLDFILE);
    if (!file) return 0;
    struct DateStamp first,last;
    d->DateStamp(d,&first);
    uint32_t done=0;
    while (done<size) {
        LONG n=d->Read(d,file,data+done,size-done);
        if (n<=0 || (uint32_t)n>size-done) { d->Close(d,file); return 0; }
        done+=(uint32_t)n;
    }
    /* Detect a file growing between the size query and either read. */
    uint8_t extra;
    LONG more=d->Read(d,file,&extra,1);
    d->DateStamp(d,&last);
    d->Close(d,file);
    if (more!=0) return 0;
    int64_t elapsed=ticks(&last)-ticks(&first);
    d->PutStr(d,kind); d->PutStr(d,": "); number(d,done); d->PutStr(d," bytes, ");
    if (elapsed<0) d->PutStr(d,"clock changed; bytes/s unavailable\n");
    else {
        if (!elapsed) d->PutStr(d,">= ");
        number(d,(uint64_t)done*TICKS_PER_SECOND/(elapsed ? (uint64_t)elapsed : 1));
        d->PutStr(d,elapsed ? " bytes/s\n" : " bytes/s (less than one timer tick)\n");
    }
    return 1;
}

int _start(char *args, int length, struct ExecBase *sys)
{
    (void)args; (void)length;
    struct ExecIFace *e=(struct ExecIFace *)sys->MainInterface;
    struct Library *lib=e->OpenLibrary(e,"dos.library",53);
    struct DOSIFace *d=lib ? (struct DOSIFace *)e->GetInterface(e,lib,"main",1,0) : 0;
    if (!d) { if (lib) e->CloseLibrary(e,lib); return 20; }
    LONG options[1]={0};
    struct RDArgs *rd=d->ReadArgs(d,"FILE/A",options,0);
    uint8_t *chip=0,*fast=0;
    int result=20;
    if (!rd) { d->PutStr(d,"Usage: chipread <file>\n"); goto out; }
    const char *path=(const char *)(uintptr_t)options[0];
    BPTR file=d->Open(d,path,MODE_OLDFILE);
    if (!file) { d->PutStr(d,"FAIL cannot open file\n"); goto out; }
    int64_t size=d->GetFileSize(d,file);
    d->Close(d,file);
    if (size<0 || (uint64_t)size>0x7fffffffu) { d->PutStr(d,"FAIL cannot determine file size\n"); goto out; }
    chip=e->AllocVec(e,size ? size : 1,MEMF_CHIP);
    fast=e->AllocVec(e,size ? size : 1,MEMF_SHARED);
    if (!chip || !fast || !(e->TypeOfMem(e,chip)&MEMF_CHIP) || (e->TypeOfMem(e,fast)&MEMF_CHIP)) {
        d->PutStr(d,"FAIL cannot allocate CHIP and SHARED buffers; try a smaller file\n"); goto out;
    }
    if (!read_file(d,path,chip,size,"CHIP") || !read_file(d,path,fast,size,"SHARED")) {
        d->PutStr(d,"FAIL Read/EOF or file size changed\n"); goto out;
    }
    for (uint32_t i=0;i<(uint32_t)size;i++) if (chip[i]!=fast[i]) {
        d->PutStr(d,"FAIL mismatch at byte "); number(d,i); d->PutStr(d,"\n"); goto out;
    }
    d->PutStr(d,"PASS "); number(d,size); d->PutStr(d," bytes identical\n"); result=0;
out:
    if (fast) e->FreeVec(e,fast);
    if (chip) e->FreeVec(e,chip);
    if (rd) d->FreeArgs(d,rd);
    e->DropInterface(e,(struct Interface *)d); e->CloseLibrary(e,lib);
    return result;
}
