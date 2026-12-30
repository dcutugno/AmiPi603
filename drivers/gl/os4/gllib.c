/* SPDX-License-Identifier: MPL-2.0 */
/*
    GLLib [file]: AmigaOS 4. Loads a library from the file (RAM:minigl.library) and keeps it open, so that programs
    asking for it by name get this one until the next restart, without anything being installed. A library of that
    name that is in memory already is taken off the system's list first (it stays in memory for the programs that
    have it open), so a new build can be tried without a restart. Prints which library answers to the name.
    On a firmware without the GL host (an older firmware, or no archive of it on the card) nothing is loaded: the library that is installed
    under that name stays the one programs get. That is how the new library steps aside.
*/
#include <exec/execbase.h>
#include <exec/libraries.h>
#include <dos/dos.h>
#include <interfaces/exec.h>
#include <interfaces/dos.h>
#include <stdint.h>

int _start(char *args, int length, struct ExecBase *sys)
{
    struct ExecIFace *e = (struct ExecIFace *)sys->MainInterface;
    struct Library *dos = e->OpenLibrary(e, "dos.library", 50), *library;
    struct DOSIFace *d = dos ? (struct DOSIFace *)e->GetInterface(e, dos, "main", 1, 0) : 0;
    static char path[256] = "RAM:minigl.library";
    struct Node *old;
    char *name;
    int n = 0;

    if (!d) return 20;
    {   /* the firmware's monitor port, register 62: 'G' in the top byte and bit 0 when the host has its program */
        const uint32_t host = ((volatile uint32_t *)0x00f70400)[62];

        if (host >> 24 != 0x47 || !(host & 1)) {
            d->PutStr(d, "GLLib: this firmware has no GL host: nothing loaded, the installed library stays in use\n");
            return 0;
        }
    }
    while (n < length && n < 255 && args[n] != '\n' && args[n] != ' ' && args[n]) n++;
    if (n) { for (int i = 0; i < n; i++) path[i] = args[i]; path[n] = 0; }
    else while (path[n]) n++;
    for (name = path + n; name > path && name[-1] != ':' && name[-1] != '/'; name--)
        ;
    e->Forbid(e);
    old = e->FindName(e, &sys->LibList, name);
    if (old) e->Remove(e, old);
    e->Permit(e);
    if (old) d->PutStr(d, "one of that name was in memory: off the list\n");
    library = e->OpenLibrary(e, path, 0);
    if (!library) { d->PutStr(d, "GLLib: the library did not open: "); d->PutStr(d, path); d->PutStr(d, "\n"); return 10; }
    d->PutStr(d, "in memory: "); d->PutStr(d, (CONST_STRPTR)library->lib_IdString);
    return 0;
}
