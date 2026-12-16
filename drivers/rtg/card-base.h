/* SPDX-License-Identifier: MPL-2.0 */
#ifndef AMIGAPPC_CARD_BASE_H
#define AMIGAPPC_CARD_BASE_H
#include "p96.h"

struct card_base {
    struct Library library;
    struct ExecIFace *exec;
    struct BoardInfo *owner;
};

/* The chip hooks live in the card library itself. P96BD_ChipDriver needs
 * a live library base even though there is no separate .chip module. */
static inline void register_chip(struct BoardInfo *b, struct card_base *base)
{
    if (!b->ChipBase)
        b->ChipBase = (struct ChipBase *)&base->library;
}
#endif
