/*
    This Source Code Form is subject to the terms of the
    Mozilla Public License, v. 2.0. If a copy of the MPL was not distributed
    with this file, You can obtain one at http://mozilla.org/MPL/2.0/.
*/

/*
    The parts of AmigaOS the code of WiFiPi.device (upstream/) needs, for the bare-metal ARM side of the emulator:
    types, lists, memory from the heap of the emulator. No tasks, no messages: everything runs in the caller.
    Every exec/, proto/ and devices/ header the upstream files ask for is a one-line file including this one.
*/
#ifndef WIFI_COMPAT_AMIGA_H
#define WIFI_COMPAT_AMIGA_H

#include <stdint.h>
#include <stddef.h>

typedef uint8_t UBYTE;
typedef int8_t BYTE;
typedef uint16_t UWORD;
typedef int16_t WORD;
typedef uint32_t ULONG;
typedef int32_t LONG;
typedef int16_t BOOL;
typedef void *APTR;
typedef const void *CONST_APTR;
typedef char *STRPTR;
typedef const char *CONST_STRPTR;
typedef ULONG BPTR;
#ifndef TRUE
#define TRUE 1
#define FALSE 0
#endif
#define REGARG(arg, reg) arg

struct MinNode { struct MinNode *mln_Succ, *mln_Pred; };
struct MinList { struct MinNode *mlh_Head, *mlh_Tail, *mlh_TailPred; };
struct ExecBase;
struct Task;
struct MsgPort;
struct IOSana2Req;
struct SignalSemaphore { int unused; };

static inline void NewMinList(struct MinList *l)
{
    l->mlh_Head = (struct MinNode *)&l->mlh_Tail;
    l->mlh_Tail = NULL;
    l->mlh_TailPred = (struct MinNode *)&l->mlh_Head;
}
static inline void AddTail(struct MinList *l, struct MinNode *n)
{
    n->mln_Succ = (struct MinNode *)&l->mlh_Tail;
    n->mln_Pred = l->mlh_TailPred;
    l->mlh_TailPred->mln_Succ = n;
    l->mlh_TailPred = n;
}
static inline struct MinNode *RemHead(struct MinList *l)
{
    struct MinNode *n = l->mlh_Head;
    if (!n->mln_Succ) return NULL;
    l->mlh_Head = n->mln_Succ;
    n->mln_Succ->mln_Pred = (struct MinNode *)&l->mlh_Head;
    return n;
}
#define AddTail(l, n) AddTail((struct MinList *)(l), (struct MinNode *)(n))
#define RemHead(l) RemHead((struct MinList *)(l))

/* One core, one caller at a time */
#define InitSemaphore(s) ((void)(s))
#define ObtainSemaphore(s) ((void)(s))
#define ReleaseSemaphore(s) ((void)(s))

void *wifi_alloc(ULONG size, int clear);
void wifi_free(void *p);
#define AllocPooled(pool, size) wifi_alloc(size, 0)
#define AllocPooledClear(pool, size) wifi_alloc(size, 1)
#define AllocVecPooled(pool, size) wifi_alloc(size, 0)
#define AllocVecPooledClear(pool, size) wifi_alloc(size, 1)
#define FreePooled(pool, p, size) wifi_free(p)
#define FreeVecPooled(pool, p) wifi_free(p)

#endif
