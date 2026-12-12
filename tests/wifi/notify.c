/* SPDX-License-Identifier: MPL-2.0 */
/* Exercise the actual OS4 notification functions against a minimal Exec fixture. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
typedef uint32_t uint32, ULONG;
typedef void *APTR;
struct ExceptionContext; struct ExecBase;
struct Node { struct Node *ln_Succ, *ln_Pred; };
struct Message { struct Node mn_Node; };
struct IORequest { struct Message io_Message; int io_Error; };
struct IOSana2Req { struct IORequest ios2_Req; ULONG ios2_WireError; };
struct List { struct Node *lh_Head, *lh_Tail, *lh_TailPred; };
struct ExecIFace {
    void (*Remove)(struct ExecIFace *, struct Node *);
    void (*ReplyMsg)(struct ExecIFace *, struct Message *);
    void (*Signal)(struct ExecIFace *, void *, ULONG);
};
struct net_base {
    struct List events;
    struct ExecIFace *exec;
    void *rx_task;
    ULONG wake_mask;
    uint8_t online, link;
};
#define SELF(i) (i),
enum { PORT_STATE, PORT_IRQ, STATE_LINK = 2, STATE_RX = 16 };
static uint32_t regs[2];
#define PORT regs
#include "notify.inc"
static unsigned signals, pending, replies;
static void remove_node(struct ExecIFace *e, struct Node *n)
{ (void)e; n->ln_Pred->ln_Succ = n->ln_Succ; n->ln_Succ->ln_Pred = n->ln_Pred; }
static void reply(struct ExecIFace *e, struct Message *m)
{ (void)e; (void)m; replies++; }
static void signal_task(struct ExecIFace *e, void *t, ULONG mask)
{ (void)e; assert(t); signals++; pending |= mask; }
int main(void)
{
    struct ExecIFace exec = {remove_node, reply, signal_task};
    struct net_base b = {.exec = &exec, .rx_task = &exec, .wake_mask = 8, .online = 1, .link = 1};
    regs[0] = STATE_LINK;
    for (unsigned i = 0; i < 1000; i++) assert(!rx_interrupt(NULL, NULL, &b));
    assert(!signals); /* genuinely idle task is never signalled */
    regs[0] |= STATE_RX; rx_interrupt(NULL, NULL, &b); assert(pending == 8);
    pending = 0; /* Wait consumes the signal, but a failed guest map keeps RX asserted */
    rx_interrupt(NULL, NULL, &b); assert(pending == 8);
    pending = 0; regs[0] &= ~STATE_RX; rx_interrupt(NULL, NULL, &b); assert(!pending);
    regs[0] = 0; rx_interrupt(NULL, NULL, &b); assert(pending == 8); /* link loss */
    pending = 0; b.link = 0; rx_interrupt(NULL, NULL, &b); assert(!pending);
    b.online = 0; regs[0] = STATE_RX; rx_interrupt(NULL, NULL, &b); assert(!pending);
    /* Receive after the final empty check is signalled on the next VBlank, including after Wait. */
    b.online = 1; rx_interrupt(NULL, NULL, &b); assert(pending == 8);
    /* PORTS chain: not ours unless the port requests; ours takes the request back and wakes the task */
    pending = 0; regs[PORT_IRQ] = 1; assert(!ports_interrupt(NULL, NULL, &b) && !pending && regs[PORT_IRQ] == 1);
    regs[PORT_IRQ] = 3; assert(ports_interrupt(NULL, NULL, &b) == 1 && pending == 8 && regs[PORT_IRQ] == 0);
    struct IOSana2Req a = {.ios2_WireError = 1}, c = {.ios2_WireError = 2};
    b.events.lh_Head = &a.ios2_Req.io_Message.mn_Node;
    b.events.lh_Tail = NULL;
    b.events.lh_TailPred = &c.ios2_Req.io_Message.mn_Node;
    a.ios2_Req.io_Message.mn_Node.ln_Pred = (void *)&b.events.lh_Head;
    a.ios2_Req.io_Message.mn_Node.ln_Succ = &c.ios2_Req.io_Message.mn_Node;
    c.ios2_Req.io_Message.mn_Node.ln_Pred = &a.ios2_Req.io_Message.mn_Node;
    c.ios2_Req.io_Message.mn_Node.ln_Succ = (void *)&b.events.lh_Tail;
    report_events(&b, 2); assert(replies == 1 && a.ios2_Req.io_Message.mn_Node.ln_Succ == (void *)&b.events.lh_Tail);
    report_events(&b, 1); assert(replies == 2 && b.events.lh_Head == (void *)&b.events.lh_Tail);
    puts("PASS idle notification/level rearm/link/subscription masks");
    return 0;
}
