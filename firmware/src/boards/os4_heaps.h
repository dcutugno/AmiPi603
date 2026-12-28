/*
    Copyright © 2026 itk80

    This Source Code Form is subject to the terms of the
    Mozilla Public License, v. 2.0. If a copy of the MPL was not distributed
    with this file, You can obtain one at http://mozilla.org/MPL/2.0/.
*/

#ifndef _OS4_HEAPS_H
#define _OS4_HEAPS_H

#include <stdint.h>

/*
    Larger heaps for AmigaOS 4.1 on the Blizzard PPC model (BPPC_OS4_HEAPS). The kernel gives programs 256 MiB of
    executable heap at 10000000 and 512 MiB of data heap at 20000000, whatever memory the board has. The words below
    replace those ranges in the copy of the kernel the boot loader has put into memory, when the PPC is started:
    128 MiB executable at 08000000, data heaps of 768 MiB at 10000000 and of 896 MiB at 48000000.
    No file of the system is changed. Nothing is written unless the words now at these addresses (and at the check
    addresses) add up to OS4_SUM, which is the case for one kernel only: 54.57 of AmigaOS 4.1 Final Edition Update 3,
    loaded at 40800000. Any other kernel starts as it is.
    Limit: one kernel version; a new version needs its own list and sum.
*/
static const struct { uint32_t addr, value; } os4_word[] = {
    /* the executable heap starts at 08000000 (a constant in the data, an address in the code) */
    { 0x410993fcu, 0x08000000u }, { 0x4080005cu, 0x3c600800u },
    /* the first data heap: 10000000, 768 MiB */
    { 0x4080013cu, 0x3cc01000u }, { 0x40800140u, 0x3d803000u }, { 0x408001a4u, 0x91890058u }, { 0x408001a8u, 0x910b9414u },
    /* the end of the table is written by new code: a branch to it */
    { 0x40800194u, 0x4800225cu },
    /* new code in a block this machine never runs: a second data heap, 48000000, 896 MiB, then the end of the table */
    { 0x408023f0u, 0x39490070u }, { 0x408023f4u, 0x91470010u }, { 0x408023f8u, 0x90aa0014u }, { 0x408023fcu, 0x908a0018u },
    { 0x40802400u, 0x900a0008u }, { 0x40802404u, 0x38a00000u }, { 0x40802408u, 0x90aa000cu }, { 0x4080240cu, 0x90aa0010u },
    { 0x40802410u, 0x90a70014u }, { 0x40802414u, 0x3ca04800u }, { 0x40802418u, 0x90aa0000u }, { 0x4080241cu, 0x3ca03800u },
    { 0x40802420u, 0x90aa0004u }, { 0x40802424u, 0x4bffdd74u },
};
static const uint32_t os4_check[] = { 0x40800078u };   /* not changed, part of the sum */
#ifndef OS4_SUM
#define OS4_SUM         0x79f0a46eu     /* FNV-1a over the bytes of the words at os4_check, then at os4_word */
#endif
#define OS4_BOOT_AREA   0x41080530u     /* boot information of that kernel: +52..+68 add up to the end of the free memory */

#endif /* _OS4_HEAPS_H */
