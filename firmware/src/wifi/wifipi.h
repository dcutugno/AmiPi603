/*
    Copyright © 2021 Michal Schulz <michal.schulz@gmx.de>
    https://github.com/michalsc

    This Source Code Form is subject to the terms of the
    Mozilla Public License, v. 2.0. If a copy of the MPL was not distributed
    with this file, You can obtain one at http://mozilla.org/MPL/2.0/.
*/

/*
    wifipi.h of WiFiPi.device cut down to what the bus and chip code (upstream/sdio.c, upstream/wifipi.c) uses on the
    ARM side of the emulator: no device, no unit, no SANA-II. Register access takes addresses of the emulator.
*/
#ifndef _WIFIPI_H
#define _WIFIPI_H

#include "amiga.h"
#include "sdio.h"

struct NetworkConfig { UBYTE *nc_SSID, *nc_PSK; UBYTE nc_Open; };

struct WiFiBase
{
    struct ExecBase *   w_SysBase;
    APTR                w_SDIOBase;
    APTR                w_GPIOBase;
    APTR                w_MemPool;
    ULONG               w_SDIOClock;
    struct SDIO *       w_SDIO;
    struct NetworkConfig w_NetworkConfig;
};

struct Chip;
struct Core {
    struct MinNode      c_Node;
    struct Chip *       c_Chip;
    ULONG               c_BaseAddress;
    ULONG               c_WrapBase;
    UWORD               c_CoreID;
    UBYTE               c_CoreREV;
};

struct Chip {
    struct WiFiBase     *c_WiFiBase;
    struct SDIO         *c_SDIO;
    UWORD               c_ChipID;
    UWORD               c_ChipREV;
    ULONG               c_Caps;
    ULONG               c_CapsExt;
    ULONG               c_PMUCaps;
    ULONG               c_PMURev;
    APTR                c_FirmwareBase;
    ULONG               c_FirmwareSize;
    APTR                c_CLMBase;
    ULONG               c_CLMSize;
    APTR                c_ConfigBase;
    ULONG               c_ConfigSize;
    ULONG               c_RAMBase;
    ULONG               c_RAMSize;
    ULONG               c_SRSize;
    struct MinList      c_Cores;
    UBYTE               c_D11Type;

    struct Core *       (*GetCore)(struct Chip *chip, UWORD coreID);
    void                (*SetPassive)(struct Chip *);
    BOOL                (*SetActive)(struct Chip *, ULONG resetVector);
    BOOL                (*IsCoreUp)(struct Chip *, struct Core *);
    void                (*DisableCore)(struct Chip *, struct Core *, ULONG preReset, ULONG reset);
    void                (*ResetCore)(struct Chip *, struct Core *, ULONG preReset, ULONG reset, ULONG postReset);
};

#define ForeachNode(list, node)                        \
for                                                    \
(                                                      \
    node = (void *)(((struct MinList *)(list))->mlh_Head); \
    ((struct MinNode *)(node))->mln_Succ;                  \
    node = (void *)(((struct MinNode *)(node))->mln_Succ)  \
)

#ifndef WIFI_HAVE_LE    /* wifi.c takes these from support.h of the emulator, which is big-endian as well */
static inline uint64_t LE64(uint64_t x) { return __builtin_bswap64(x); }
static inline uint32_t LE32(uint32_t x) { return __builtin_bswap32(x); }
static inline uint16_t LE16(uint16_t x) { return __builtin_bswap16(x); }
#endif

static inline ULONG rd32(APTR addr, ULONG offset)
{
    return LE32(*(volatile ULONG *)((uintptr_t)addr + offset));
}

static inline void wr32(APTR addr, ULONG offset, ULONG val)
{
    *(volatile ULONG *)((uintptr_t)addr + offset) = LE32(val);
}

/* Arguments are 32-bit, as in the original (RawDoFmt). %s takes the lower half of an address of the emulator image */
void wifi_bug(const char *format, const ULONG *args);
#define bug(string, ...) \
    do { ULONG args[] = {0, __VA_ARGS__}; wifi_bug(string, &args[1]); } while(0)

void delay_us(ULONG us, struct WiFiBase *WiFiBase);
BOOL LoadFirmware(struct Chip *chip);
int chip_init(struct SDIO *sdio);
void _NewList(APTR listPTR);
void _bzero(APTR ptr, ULONG sz);
APTR _memcpy(APTR dst, CONST_APTR src, ULONG sz);

#endif /* _WIFIPI_H */
