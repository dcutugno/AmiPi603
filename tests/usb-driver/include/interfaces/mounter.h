/* SPDX-License-Identifier: MPL-2.0 */
#pragma once
/* Native host test declarations of the used SDK ABI facts; not Hyperion code. */
#include <os4.h>
#define MNTA_DosNamePrefixHint 0x80001002u
#define NSCMD_TD_GETGEOMETRY64 0xa004
struct DriveGeometry64 {
    uint32_t dg_SectorSize;
    uint64_t dg_Reserved1,dg_TotalSectors;
    const struct TagItem* dg_BufMemTags;
    uint8_t dg_DeviceType,dg_Flags;
    uint16_t dg_Reserved2;
};
struct MounterIFace {
    BOOL (*AnnounceDevice)(struct MounterIFace*,const char*,uint32_t,struct TagItem*);
    void (*DenounceDevice)(struct MounterIFace*,const char*,uint32_t);
};
