/*
    This Source Code Form is subject to the terms of the Mozilla Public
    License, v. 2.0. If a copy of the MPL was not distributed with this
    file, You can obtain one at http://mozilla.org/MPL/2.0/.
*/
#pragma once
#include "config.h"

#if (PPC_BOARD && (PPC_V3D || PPC_USB)) || defined(V3D_HOST_TEST)
// Covers the entire property transaction, including filling and reading its buffer.
extern unsigned rpi_mailbox_lock;

static inline int rpiMailboxTryAcquire(void)
{
    return !__atomic_exchange_n(&rpi_mailbox_lock, 1, __ATOMIC_ACQUIRE);
}

static inline void rpiMailboxRelease(void)
{
    __atomic_store_n(&rpi_mailbox_lock, 0, __ATOMIC_RELEASE);
}
#else
static inline void rpiMailboxRelease(void) {}
#endif
