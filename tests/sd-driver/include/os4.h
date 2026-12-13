/* SPDX-License-Identifier: MPL-2.0 */
#ifndef SD_DRIVER_OS4_STUBS_H
#define SD_DRIVER_OS4_STUBS_H
/* Only fields used by os4_device.c. Native layout, not an OS4 ABI emulator. */
#include <stdint.h>
#include <stddef.h>
typedef uint32_t uint32;
typedef uint32_t ULONG;
typedef intptr_t LONG; /* pointer-valued ReadArgs slots in the native harness */
typedef int BOOL;
typedef void VOID;
typedef uint16_t uint16;
typedef void *APTR;
typedef char *STRPTR;
typedef uintptr_t BPTR;
struct Node { struct Node *ln_Succ, *ln_Pred; uint8_t ln_Type; int8_t ln_Pri; STRPTR ln_Name; };
struct Task { uint32_t signals; APTR tc_SPLower, tc_SPUpper; };
struct List { struct Node *lh_Head, *lh_Tail, *lh_TailPred; };
struct ExceptionContext;
struct ExecBase { void *MainInterface; };
struct Interface { int unused; };
struct Interrupt { struct Node is_Node; APTR is_Data; VOID (*is_Code)(); };
struct TagItem;
struct MsgPort { struct Node mp_Node; uint8_t mp_Flags, mp_SigBit; struct Task *mp_SigTask; struct List mp_MsgList; };
struct Message { struct Node mn_Node; struct MsgPort *mn_ReplyPort; uint16_t mn_Length; };
struct Library {
    struct Node lib_Node;
    uint8_t lib_Flags;
    uint16_t lib_Version, lib_Revision;
    STRPTR lib_IdString;
    uint16_t lib_OpenCnt;
};
struct Device { struct Library dd_Library; };
struct Unit { int unused; };
#define IO_FIELDS \
    struct Message io_Message; struct Device *io_Device; struct Unit *io_Unit; \
    uint16_t io_Command; uint8_t io_Flags; int8_t io_Error
struct IORequest { IO_FIELDS; };
struct IOStdReq { IO_FIELDS; uint32_t io_Actual, io_Length; APTR io_Data; uint32_t io_Offset; };
struct SignalSemaphore { int held; };
struct sd_base;
struct ExecIFace {
    struct Library *(*OpenLibrary)(struct ExecIFace *, const char *, ULONG);
    struct Interface *(*GetInterface)(struct ExecIFace *, struct Library *, const char *, ULONG, const struct TagItem *);
    void (*DropInterface)(struct ExecIFace *, struct Interface *);
    void (*CloseLibrary)(struct ExecIFace *, struct Library *);
    APTR (*AllocVec)(struct ExecIFace *, ULONG, ULONG);
    void (*InitSemaphore)(struct ExecIFace *, struct SignalSemaphore *);
    void (*ObtainSemaphore)(struct ExecIFace *, struct SignalSemaphore *);
    void (*ReleaseSemaphore)(struct ExecIFace *, struct SignalSemaphore *);
    void (*ReplyMsg)(struct ExecIFace *, struct Message *);
    void (*Remove)(struct ExecIFace *, struct Node *);
    void (*DeleteLibrary)(struct ExecIFace *, struct Library *);
    int (*AllocSignal)(struct ExecIFace *, int);
    void (*FreeSignal)(struct ExecIFace *, int);
    struct Task *(*FindTask)(struct ExecIFace *, STRPTR);
    struct Task *(*CreateTask)(struct ExecIFace *, STRPTR, int, void (*)(struct sd_base *), ULONG, struct TagItem *);
    ULONG (*Wait)(struct ExecIFace *, ULONG);
    void (*Signal)(struct ExecIFace *, struct Task *, ULONG);
    void (*AddIntServer)(struct ExecIFace *, int, struct Interrupt *);
    void (*NewList)(struct ExecIFace *, struct List *);
    void (*AddTail)(struct ExecIFace *, struct List *, struct Node *);
    struct Node *(*RemHead)(struct ExecIFace *, struct List *);
    ULONG (*TypeOfMem)(struct ExecIFace *, const void *);
    APTR (*AllocVecTagList)(struct ExecIFace *, uint32, const struct TagItem *);
    void (*FreeVec)(struct ExecIFace *, APTR);
    void (*CopyMem)(struct ExecIFace *, const void *, void *, ULONG);
    BOOL (*LockMem)(struct ExecIFace *, APTR, ULONG);
    void (*UnlockMem)(struct ExecIFace *, APTR, ULONG);
    void (*Cause)(struct ExecIFace *, struct Interrupt *);
    int8_t (*DoIO)(struct ExecIFace *, struct IORequest *);
};
struct DateStamp { LONG ds_Days,ds_Minute,ds_Tick; };
struct RDArgs { int unused; };
struct DOSIFace {
    void (*PutStr)(struct DOSIFace *, const char *);
    BPTR (*Open)(struct DOSIFace *, const char *, LONG);
    LONG (*Read)(struct DOSIFace *, BPTR, void *, LONG);
    int64_t (*GetFileSize)(struct DOSIFace *, BPTR);
    void (*Close)(struct DOSIFace *, BPTR);
    struct DateStamp *(*DateStamp)(struct DOSIFace *, struct DateStamp *);
    struct RDArgs *(*ReadArgs)(struct DOSIFace *, const char *, LONG *, struct RDArgs *);
    void (*FreeArgs)(struct DOSIFace *, struct RDArgs *);
};
#define MODE_OLDFILE 1005
#define TICKS_PER_SECOND 50
struct DeviceManagerInterface { struct { uint32 RefCount; struct Library *LibBase; } Data; };
struct TagItem { uintptr_t ti_Tag, ti_Data; };
struct Resident {
    uint16_t rt_MatchWord; struct Resident *rt_MatchTag; APTR rt_EndSkip;
    uint8_t rt_Flags, rt_Version, rt_Type; int8_t rt_Pri;
    STRPTR rt_Name, rt_IdString; APTR rt_Init;
};
struct DriveGeometry {
    uint32_t dg_SectorSize, dg_TotalSectors, dg_Cylinders, dg_CylSectors;
    uint32_t dg_Heads, dg_TrackSectors, dg_BufMemType;
    uint8_t dg_DeviceType, dg_Flags; uint16_t dg_Reserved;
};
struct NSDeviceQueryResult {
    uint32_t DevQueryFormat, SizeAvailable;
    uint16_t DeviceType, DeviceSubType; uint16 *SupportedCommands;
};
struct SCSICmd {
    void *scsi_Data; uint32_t scsi_Length, scsi_Actual;
    uint8_t *scsi_Command; uint16_t scsi_CmdLength, scsi_CmdActual;
    uint8_t scsi_Flags, scsi_Status; uint8_t *scsi_SenseData;
    uint16_t scsi_SenseLength, scsi_SenseActual;
};
#define NT_DEVICE 3
#define NT_MSGPORT 4
#define NT_INTERRUPT 2
#define PA_SIGNAL 0
#define INTB_PORTS 3
#define INTB_VERTB 5
#define AT_Param1 100
#define NT_MESSAGE 5
#define NT_REPLYMSG 7
#define LIBF_CHANGED 2
#define LIBF_SUMUSED 4
#define LIBF_DELEXP 8
#define IOF_QUICK 1
#define IOERR_OPENFAIL (-1)
#define IOERR_ABORTED (-2)
#define IOERR_NOCMD (-3)
#define IOERR_BADLENGTH (-4)
#define IOERR_BADADDRESS (-5)
#define TDERR_WriteProt 28
#define TDERR_DiskChanged 29
#define TDERR_NotSpecified 20
#define HFERR_BadStatus 45
#define MEMF_PUBLIC 1
#define MEMF_CHIP 2
#define MEMF_SHARED 4096
#define AVT_Type 200
#define AVT_Alignment 201
#define AVT_Lock 202
#define DG_DIRECT_ACCESS 0
#define SCSIF_AUTOSENSE 2
#define CMD_READ 2
#define CMD_WRITE 3
#define CMD_UPDATE 4
#define CMD_CLEAR 5
#define TD_MOTOR 9
#define TD_SEEK 10
#define TD_FORMAT 11
#define TD_CHANGENUM 13
#define TD_CHANGESTATE 14
#define TD_PROTSTATUS 15
#define TD_ADDCHANGEINT 20
#define TD_REMCHANGEINT 21
#define TD_GETGEOMETRY 22
#define HD_SCSICMD 28
#define NSCMD_DEVICEQUERY 0x4000
#define NSCMD_TD_READ64 0xc000
#define NSCMD_TD_WRITE64 0xc001
#define NSCMD_TD_SEEK64 0xc002
#define NSCMD_TD_FORMAT64 0xc003
#define NSDEVTYPE_TRACKDISK 5
#define MIT_Name 1
#define MIT_VectorTable 2
#define MIT_Version 3
#define CLT_DataSize 4
#define CLT_Interfaces 5
#define CLT_InitFunc 6
#define TAG_END 0
#define RTC_MATCHWORD 0x4afc
#define RTF_NATIVE 0x10
#define RTF_AUTOINIT 0x80
#define RTF_COLDSTART 1
#endif
