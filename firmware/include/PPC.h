/*
    Copyright © 2025 Michal Schulz <michal.schulz@gmx.de>
    https://github.com/michalsc

    This Source Code Form is subject to the terms of the
    Mozilla Public License, v. 2.0. If a copy of the MPL was not distributed
    with this file, You can obtain one at http://mozilla.org/MPL/2.0/.
*/

#ifndef _PPC_H
#define _PPC_H

#include <stdint.h>
#include <stdarg.h>
#include <emu68/Node>

#include "config.h"
#include "A64.h"
#include "ppc_fast_indirect.h"
#if PPC_VIRTUAL_DEC
#include <emu68/ppc/decrementer.hpp>
#endif

#include <emu68/TranslatorContext>
#include <emu68/ppc/PPCTranslatorContext.hpp>
#include <emu68/ppc/Opcode.hpp>

namespace Emu68::PPC {

struct ExitBlock : public Emu68::Node
{
    uint32_t    eb_FixupCount;
    uint32_t    eb_InstructionCount;
    struct {
        uint32_t    type;
        uint32_t *  location;
    } *         eb_Fixup;
    uint32_t *  eb_ARMCode;
};

struct PPCState
{
    /* UISA - integer part */
    uint32_t GPR[32];
    uint32_t CR;    /* Must follow GPR immediately! */
    uint32_t XER;   /* Must follow CR immediately! */
    uint32_t LR;
    uint32_t CTR;   /* Must follow LR immediately! */
    uint32_t PC;

    /* UISA - FPU Part */
    uint32_t FPSCR;
    union {
        double FPR[32];
        uint64_t FPR_u64[32];
    } __attribute__((aligned(8)));

    /* VEA */
    uint64_t TB_offset;

    /* Async IRQ part */
    union {
        struct {
            volatile uint8_t ARM;
            volatile uint8_t ARM_err;
            volatile uint8_t EXT;
            volatile uint8_t RESET;
            volatile uint8_t DEC;
            volatile uint8_t FAULT;     /* System mode: a memory exception is waiting, see FAULT_VEC */
            volatile uint8_t MMU;       /* System mode: MMU operation to perform, see PPCMMUOp() */
        } INT;
        volatile uint64_t INT64;
    };

    /* OEA */
    uint32_t MSR;
    uint32_t SRR0;
    uint32_t SRR1;
    uint32_t SPRG[8];
    uint32_t DAR;
    uint32_t DSISR;

    uint64_t INSN_COUNT;
    uint32_t JIT_CACHE_MISS;
    uint32_t JIT_UNIT_COUNT;
    uint32_t JIT_CACHE_TOTAL;
    uint32_t JIT_CACHE_FREE;
    uint32_t JIT_CONTROL;
    uint32_t JIT_CONTROL2;
    uint32_t BASEREG;
    uint8_t * M68K_FLAG;

    /* 603e OEA state, used with PPC_SYSTEM_MODE only. Kept at the end, the offsets above are used by the WarpOS ROM */
    uint32_t SR[16];
    uint32_t SDR1;
    uint32_t IBAT[8];   /* IBAT0U, IBAT0L, IBAT1U, ... as SPR 528..535 */
    uint32_t DBAT[8];   /* SPR 536..543 */
    uint32_t HID0;
    uint32_t HID1;
    uint32_t DMISS;
    uint32_t DCMP;
    uint32_t HASH1;
    uint32_t HASH2;
    uint32_t IMISS;
    uint32_t ICMP;
    uint32_t RPA;
    uint32_t IABR;
    uint32_t EAR;
    uint32_t TBW[2];    /* mtspr TBL/TBU: time base of the guest minus the scaled timer of the ARM, upper and lower half */
    uint32_t TGPR[4];   /* r0..r3 not in use at the moment: the shadows, or the normal ones while MSR[TGPR] is set */
    uint32_t MSR_APPLIED; /* MSR for which the address space, block cache key and r0..r3 are currently set up */
    uint32_t FAULT_VEC; /* Pending memory exception: vector and SRR1 cause bits */
    uint32_t ALIGN_DSISR;   /* DSISR of an alignment exception of the lwarx or stwcx. in flight */
    uint32_t FAULT_SRR1;
    uint32_t MMU_ARG;   /* Operand of the pending MMU operation */
    uint32_t MMU_ROOT;  /* Tree loaded in TTBR0: index to MMU_TTBR */
    uint64_t MMU_TTBR[4]; /* TTBR0 values: real mode, data in supervisor mode, data in user mode, fetch window */
#if PPC_M68K_HCALL
    uint32_t M68K_HCALL; /* 1: call, 2: probe; consumed at a translated-unit boundary */
#endif
#if PPC_FAST_INDIRECT_ACTIVE
    uint32_t fast_generation; // Single PPC-core writer. Zero permanently disables memo publication after wrap.
    uint32_t fast_msr; // Full MSR at the last C dispatch; checked defensively on memo misses.
#endif
    // Lazy FPRF: the final, widened result and its minimum normal binary64 exponent.
    // Zero means no pending result; 1 means double, 897 means single. Keep old ABI offsets intact.
    uint64_t fprf_result;
    uint32_t fprf_pending;
#if PPC_VIRTUAL_DEC
    Decrementer dec;
#endif
#if PPC_BRIDGE && PPC_BRIDGE_LOOP_POLL
    const volatile uint32_t *bridge_seq;
    uint32_t bridge_seen_raw;
#endif
};

#if PPC_FAST_INDIRECT_ACTIVE
// Also used while guest SIMD registers are live in PPCMainLoop: never introduce a C call here.
__attribute__((always_inline)) inline void invalidateFastMemos(PPCState* ctx, unsigned reason)
{
    // Zero is a permanent latch, not a recycled generation.
    if (ctx->fast_generation) {
        ctx->fast_generation++;
    }
#if PPC_FAST_INDIRECT_STATS
    ppc_fast_indirect_stats[reason] = ppc_fast_indirect_stats[reason] + 1;
#else
    (void)reason;
#endif
}
#endif

#define MSR_LE      0x000001
#define MSR_RI      0x000002
#define MSR_DR      0x000010
#define MSR_IR      0x000020
#define MSR_IP      0x000040
#define MSR_FE1     0x000100
#define MSR_BE      0x000200
#define MSR_SE      0x000400
#define MSR_FE0     0x000800
#define MSR_ME      0x001000
#define MSR_FP      0x002000
#define MSR_PR      0x004000
#define MSR_EE      0x008000
#define MSR_ILE     0x010000
#define MSR_TGPR    0x020000
#define MSR_POW     0x040000

#define REG_PC      18
#define REG_LR      28
#define REG_CTR     29
#define REG_GPR0    13
#define REG_GPR1    14
#define REG_GPR2    15
#define REG_GPR3    16
#define REG_GPR4    17
#define REG_GPR5    19
#define REG_GPR6    20
#define REG_GPR7    21
#define REG_GPR8    22
#define REG_GPR9    23
#define REG_GPR10   24
#define REG_GPR11   25
#define REG_GPR12   26
#define REG_GPR13   27

#define REG_FPR0    8
#define REG_FPR1    9
#define REG_FPR2    10
#define REG_FPR3    11
#define REG_FPR4    12
#define REG_FPR5    13
#define REG_FPR6    14
#define REG_FPR7    15
#define REG_FPR8    16
#define REG_FPR9    17
#define REG_FPR10   18
#define REG_FPR11   19
#define REG_FPR12   27
#define REG_FPR13   28
#define REG_FPR29   29
#define REG_FPR30   30
#define REG_FPR31   31

#define REG_FPSCR_VN 20
#define REG_FPSCR_SIZE TS_S
#define REG_FPSCR_POS 0
#define REG_FPSCR_ASM "v20.s[0]"

#define REG_FPSCR    REG_FPSCR_VN,REG_FPSCR_SIZE,REG_FPSCR_POS

#define EPOCH_VN 20
#define EPOCH_SIZE TS_S
#define EPOCH_POS 1
#define EPOCH_ASM "v20.s[1]"

#define EPOCH       EPOCH_VN,EPOCH_SIZE,EPOCH_POS

#undef CTX_LAST_PC_VN
#undef CTX_LAST_PC_SIZE
#undef CTX_LAST_PC_POS
#undef CTX_LAST_PC_ASM

#define CTX_LAST_PC_VN 20
#define CTX_LAST_PC_SIZE TS_S
#define CTX_LAST_PC_POS 3
#define CTX_LAST_PC_ASM "v20.s[3]"

#undef CTX_POINTER_VN
#undef CTX_POINTER_SIZE
#undef CTX_POINTER_POS
#undef CTX_POINTER_ASM

#define CTX_POINTER_VN 21
#define CTX_POINTER_SIZE TS_D
#define CTX_POINTER_POS 1
#define CTX_POINTER_ASM "v21.d[1]"

#undef CTX_INSN_COUNT_VN
#undef CTX_INSN_COUNT_ASM
#undef CTX_INSN_COUNT_SIZE
#undef CTX_INSN_COUNT_POS

#define CTX_INSN_COUNT_VN 21
#define CTX_INSN_COUNT_SIZE TS_D
#define CTX_INSN_COUNT_POS 0
#define CTX_INSN_COUNT_ASM "v21.d[0]"

#define CTX_POINTER     CTX_POINTER_VN,CTX_POINTER_SIZE,CTX_POINTER_POS
#define CTX_INSN_COUNT  CTX_INSN_COUNT_VN,CTX_INSN_COUNT_SIZE,CTX_INSN_COUNT_POS
#define CTX_LAST_PC     CTX_LAST_PC_VN,CTX_LAST_PC_SIZE,CTX_LAST_PC_POS

#define GPR14_VN 22
#define GPR14_SIZE TS_S
#define GPR14_POS 0
#define GPR14_ASM "v22.s[0]"

#define GPR15_VN 22
#define GPR15_SIZE TS_S
#define GPR15_POS 1
#define GPR15_ASM "v22.s[1]"

#define GPR16_VN 22
#define GPR16_SIZE TS_S
#define GPR16_POS 2
#define GPR16_ASM "v22.s[2]"

#define GPR17_VN 22
#define GPR17_SIZE TS_S
#define GPR17_POS 3
#define GPR17_ASM "v22.s[3]"

#define GPR18_VN 23
#define GPR18_SIZE TS_S
#define GPR18_POS 0
#define GPR18_ASM "v23.s[0]"

#define GPR19_VN 23
#define GPR19_SIZE TS_S
#define GPR19_POS 1
#define GPR19_ASM "v23.s[1]"

#define GPR20_VN 23
#define GPR20_SIZE TS_S
#define GPR20_POS 2
#define GPR20_ASM "v23.s[2]"

#define GPR21_VN 23
#define GPR21_SIZE TS_S
#define GPR21_POS 3
#define GPR21_ASM "v23.s[3]"

#define GPR22_VN 24
#define GPR22_SIZE TS_S
#define GPR22_POS 0
#define GPR22_ASM "v24.s[0]"

#define GPR23_VN 24
#define GPR23_SIZE TS_S
#define GPR23_POS 1
#define GPR23_ASM "v24.s[1]"

#define GPR24_VN 24
#define GPR24_SIZE TS_S
#define GPR24_POS 2
#define GPR24_ASM "v24.s[2]"

#define GPR25_VN 24
#define GPR25_SIZE TS_S
#define GPR25_POS 3
#define GPR25_ASM "v24.s[3]"

#define GPR26_VN 25
#define GPR26_SIZE TS_S
#define GPR26_POS 0
#define GPR26_ASM "v25.s[0]"

#define GPR27_VN 25
#define GPR27_SIZE TS_S
#define GPR27_POS 1
#define GPR27_ASM "v25.s[1]"

#define GPR28_VN 25
#define GPR28_SIZE TS_S
#define GPR28_POS 2
#define GPR28_ASM "v25.s[2]"

#define GPR29_VN 25
#define GPR29_SIZE TS_S
#define GPR29_POS 3
#define GPR29_ASM "v25.s[3]"

#define GPR30_VN 26
#define GPR30_SIZE TS_S
#define GPR30_POS 0
#define GPR30_ASM "v26.s[0]"

#define GPR31_VN 26
#define GPR31_SIZE TS_S
#define GPR31_POS 1
#define GPR31_ASM "v26.s[1]"

#define REG_CR_VN 26
#define REG_CR_SIZE TS_S
#define REG_CR_POS 2
#define REG_CR_ASM "v26.s[2]"

#define REG_XER_VN 26
#define REG_XER_SIZE TS_S
#define REG_XER_POS 3
#define REG_XER_ASM "v26.s[3]"

#define GPR14       GPR14_VN,GPR14_SIZE,GPR14_POS
#define GPR15       GPR15_VN,GPR15_SIZE,GPR15_POS
#define GPR16       GPR16_VN,GPR16_SIZE,GPR16_POS
#define GPR17       GPR17_VN,GPR17_SIZE,GPR17_POS
#define GPR18       GPR18_VN,GPR18_SIZE,GPR18_POS
#define GPR19       GPR19_VN,GPR19_SIZE,GPR19_POS
#define GPR20       GPR20_VN,GPR20_SIZE,GPR20_POS
#define GPR21       GPR21_VN,GPR21_SIZE,GPR21_POS
#define GPR22       GPR22_VN,GPR22_SIZE,GPR22_POS
#define GPR23       GPR23_VN,GPR23_SIZE,GPR23_POS
#define GPR24       GPR24_VN,GPR24_SIZE,GPR24_POS
#define GPR25       GPR25_VN,GPR25_SIZE,GPR25_POS
#define GPR26       GPR26_VN,GPR26_SIZE,GPR26_POS
#define GPR27       GPR27_VN,GPR27_SIZE,GPR27_POS
#define GPR28       GPR28_VN,GPR28_SIZE,GPR28_POS
#define GPR29       GPR29_VN,GPR29_SIZE,GPR29_POS
#define GPR30       GPR30_VN,GPR30_SIZE,GPR30_POS
#define GPR31       GPR31_VN,GPR31_SIZE,GPR31_POS
#define REG_CR      REG_CR_VN,REG_CR_SIZE,REG_CR_POS
#define REG_XER     REG_XER_VN,REG_XER_SIZE,REG_XER_POS

struct PPCTranslationUnit;
struct TranslationUnitLRU : public Emu68::Node {
    PPCTranslationUnit *unit;
    TranslationUnitLRU(PPCTranslationUnit *node = nullptr) : unit(node) {}
};

struct PPCTranslationUnit : public Emu68::Node
{
    /* Hot part of the structure shall preferably reside in one or at most two cache lines */
    //struct Node         ptu_HashNode;       /* 00: 2 x 8 bytes - prev and next pointer in the has table bucket */
    union {
        struct {
            uint32_t    ptu_Epoch;          /* 16: 2 x 4 bytes - first 32-bit epoch incremented after every cache flush */
            uint32_t    ptu_PPCAddress;     /*                   followed by 32-bit PPC entry address */
        };
        uint64_t        ptu_Key;            /*     1 x 8 bytes - match key, the two above combined */
    };
    void *              ptu_ARMEntryPoint;  /* 24: 1 x 8 bytes - entry point for AArch64 code */

    /* Less hot part - in case cache line is 32 bytes long, only */
    uint32_t            ptu_CRC32;          /* 32: 1 x 4 bytes - CRC32 of the whole block*/
    uint32_t            ptu_Fingerprint;    /* 36: 1 x 4 bytes - *mt_M68kAddress ^ *(mt_M68kAddress + 4) */
    uint32_t            ptu_PPCLow;        /* 40: 1 x 4 bytes - lowest m68k address in this block */
    uint32_t            ptu_PPCHigh;       /* 44: 1 x 4 bytes - highest m68k address in this block */
    TranslationUnitLRU  ptu_LRU;

    /* Cold part of the structure */
    uint32_t            ptu_PPCInsnCnt;
    uint32_t            ptu_ARMInsnCnt;
    uint32_t            ptu_CompileTime;
    uint32_t            ptu_VerifyTime;
    #if 0
    uint32_t        mt_PrologueSize;
    uint32_t        mt_EpilogueSize;
    uint32_t        mt_Conditionals;
    uint64_t        mt_UseCount;
    uint64_t        mt_FetchCount;
    #endif
    struct PPCLocalState * ptu_LocalState;
    uint32_t            ptu_FaultTable;     /* System mode: offset (in words) and length of the fault table in ptu_ARMCode */
    uint32_t            ptu_FaultCount;
#if PPC_SYSTEM_MODE
    uint32_t            ptu_TLBGeneration;
    uint32_t            ptu_TLBVerifiedModes; /* Bit 0: supervisor fetch verified, bit 1: user fetch verified */
#endif

    uint32_t            ptu_ARMCode[0] __attribute__((aligned(64)));
};

#if 0
uint8_t AllocARMRegister(TranslatorContext *tc);
void FreeARMRegister(TranslatorContext *, uint8_t arm_reg);
uint8_t AllocFPRegister(PPCTranslatorContext *tc);
void FreeFPRegister(PPCTranslatorContext *, uint8_t arm_reg);
void SetDirtyGPR(struct TranslatorContext *, uint8_t reg);
void SetDirtyFPR(struct TranslatorContext *, uint8_t reg);

uint8_t GetCTX(PPCTranslatorContext *tc);
uint8_t TryCTX(struct TranslatorContext *);

uint8_t MapGPRForRead(PPCTranslatorContext *tc, uint8_t reg);
uint8_t MapGPRForReadAndWrite(PPCTranslatorContext *tc, uint8_t reg);
uint8_t MapGPRForWrite(PPCTranslatorContext *tc, uint8_t reg);
uint8_t IsGPRMapped(PPCTranslatorContext *, uint8_t reg);
uint8_t MapFPRForRead(PPCTranslatorContext *tc, uint8_t reg);
uint8_t MapFPRForReadAndWrite(PPCTranslatorContext *tc, uint8_t reg);
uint8_t MapFPRForWrite(PPCTranslatorContext *tc, uint8_t reg);
uint8_t IsFPRMapped(PPCTranslatorContext *, uint8_t reg);

void ResetReturnStack();
uint32_t *PopReturnAddress(uint8_t *success);
void PushReturnAddress(uint32_t *ret_addr);
#endif
/* System mode address translation, PPC_MMU.cpp */
enum { MMU_OP_TLBIE = 1, MMU_OP_TLBLD, MMU_OP_TLBLI, MMU_OP_SR, MMU_OP_BAT, MMU_OP_STRING, MMU_OP_DEC };
#if PPC_VIRTUAL_DEC
namespace Emit { void writeDEC(PPCState *ctx, uint32_t value); }
#endif
#if PPC_M68K_HCALL
void ppcM68kHypercall(struct PPCState* ctx);
#endif
void PPCMMUInit(struct PPCState *ctx);
void PPCMMUOp(struct PPCState *ctx, uint8_t op);
bool PPCMMUFetch(struct PPCState *ctx, uint32_t pc);
extern uint32_t ppc_itlb_generation[32];

/* Test bench, PPC_Bridge.cpp */
void PPCBridgeInit(struct PPCState *ctx);
bool PPCBridgeEventPending();
#if PPC_FAST_INDIRECT_ACTIVE
uintptr_t fastIndirectEntry();
#if PPC_BRIDGE
uintptr_t fastBridgePage();
uintptr_t fastBridgeSeenEvent();
#endif
#endif
void PPCBridgeEvents(struct PPCState *ctx);
bool PPCBridgeHost(uint32_t pa, uint64_t *host, uint32_t *first, uint32_t *last);
void PPCMMUDescribe(struct PPCState *ctx, uint32_t ea);
void PPCBridgeBreak(struct PPCState *ctx);
bool PPCBridgeBreakAt(uint32_t srr0);
bool PPCBridgeWatchAt(uint32_t pc);
bool PPCBridgeHaltAt(uint32_t srr0);
void PPCBridgeHalt(struct PPCState *ctx);
void PPCBridgeWatch(struct PPCState *ctx, uint32_t pc);
void PPCBridgeWatchVector(struct PPCState *ctx, uint32_t vector);
bool PPCMMUPeek(struct PPCState *ctx, uint32_t ea, uint32_t *value);

/* Load the tree for data accesses of translated code, by MSR[DR,PR] */
static inline void PPCMMUSelect(struct PPCState *ctx)
{
    const uint32_t root = !(ctx->MSR & MSR_DR) ? 0 : ((ctx->MSR & MSR_PR) ? 2 : 1);

    if (root != ctx->MMU_ROOT) {
        __asm__ volatile("msr TTBR0_EL1, %0; isb"::"r"(ctx->MMU_TTBR[root]));
        ctx->MMU_ROOT = root;
    }
}

/* Utility inlines */
/*
    Instruction bytes of the PPC, as they are in memory. Not through cache_read_32(): below 16MB that is the model of
    the 68k instruction cache, which neither icbi nor a change of the PPC translations invalidates.
*/
#define PPC_FETCH32(address) (*(const uint32_t *)(uintptr_t)(address))

static inline uint32_t GET_EPOCH()
{
    uint32_t epoch;
    __asm__ volatile("mov %w0, " EPOCH_ASM :"=r"(epoch));
    return epoch;
}

static inline struct PPCState *GET_HOST_CTX()
{
    struct PPCState *ctx;
    __asm__ volatile("mov %0, " CTX_POINTER_ASM:"=r"(ctx));
    return ctx;
}

/* Map between PPC integer/special purpose registers and AArch64 registers */

#define GPRn(n) (n)
#define FPRn(n) (n)
#define CRn     32
#define XERn    33
#define LRn     34
#define CTRn    35
#define FPSCRn  36
#define PCn     37

// Mapping for fixed PPC registers, all -1 regs are dynamically allocated
constexpr uint8_t INT_REG_MAPPING[] = {
     REG_GPR0,  REG_GPR1,  REG_GPR2,  REG_GPR3,  REG_GPR4,  REG_GPR5,  REG_GPR6,  REG_GPR7, // GPR00 .. GPR07
     REG_GPR8,  REG_GPR9, REG_GPR10, REG_GPR11, REG_GPR12, REG_GPR13,       255,       255, // GPR08 .. GPR15
          255,       255,       255,       255,       255,       255,       255,       255, // GPR16 .. GPR23
          255,       255,       255,       255,       255,       255,       255,       255, // GPR24 .. GPR31
          255,       255,    REG_LR,   REG_CTR,       255,    REG_PC                        // CR, XER, LR, CTR, FPSCR, PC
};

constexpr uint8_t FP_REG_MAPPING[] = {
     REG_FPR0,  REG_FPR1,  REG_FPR2,  REG_FPR3,  REG_FPR4,  REG_FPR5,  REG_FPR6,  REG_FPR7, // FPR00 .. FPR07
     REG_FPR8,  REG_FPR9, REG_FPR10, REG_FPR11, REG_FPR12, REG_FPR13,       255,       255, // FPR08 .. FPR15
          255,       255,       255,       255,       255,       255,       255,       255, // FPR16 .. FPR23
          255,       255,       255,       255,       255, REG_FPR29, REG_FPR30, REG_FPR31, // FPR24 .. FPR31
};


namespace Emit {

class MSRCheck {
    PPCTranslatorContext *tc;
    uint32_t *exception_data;
    uint32_t exception_size;
    uint32_t *fixup_location;
    uint32_t fixup_type;
public:
    MSRCheck(PPCTranslatorContext *t, bool *checked, uint8_t bit, bool fault_if_set, uint16_t vector, uint32_t srr1_bit);
    ~MSRCheck();
};

/* Floating point instruction with MSR[FP] clear: FP unavailable exception */
struct FPCheck : MSRCheck {
    FPCheck(PPCTranslatorContext *t) : MSRCheck(t, &t->tc_FPChecked, 13, false, 0x800, 0) {}
};

void setCRnLogic(PPCTranslatorContext *tc, uint8_t cr);
void setCRnLogicNoMinus(PPCTranslatorContext *tc, uint8_t cr);
void setCRnUnsigned(PPCTranslatorContext *tc, uint8_t cr);
void setCRnSigned(PPCTranslatorContext *tc, uint8_t cr);

int wait(PPCTranslatorContext *tc, uint32_t opcode);
int addi(PPCTranslatorContext *tc, uint32_t opcode);
int addis(PPCTranslatorContext *tc, uint32_t opcode);
int cmpi(PPCTranslatorContext *tc, uint32_t opcode);
int cmpli(PPCTranslatorContext *tc, uint32_t opcode);
int ori(PPCTranslatorContext *tc, uint32_t opcode);
int oris(PPCTranslatorContext *tc, uint32_t opcode);
int andi_dot(PPCTranslatorContext *tc, uint32_t opcode);
int andis_dot(PPCTranslatorContext *tc, uint32_t opcode);
int xori(PPCTranslatorContext *tc, uint32_t opcode);
int xoris(PPCTranslatorContext *tc, uint32_t opcode);
int rlwimix(PPCTranslatorContext *tc, uint32_t opcode);
int rlwinmx(PPCTranslatorContext *tc, uint32_t opcode);
int rlwnmx(PPCTranslatorContext *tc, uint32_t opcode);
int orx(PPCTranslatorContext *tc, uint32_t opcode);
int cntlzwx(PPCTranslatorContext *tc, uint32_t opcode);
int mulhwux(PPCTranslatorContext *tc, uint32_t opcode);
int mulhwx(PPCTranslatorContext *tc, uint32_t opcode);
int andx(PPCTranslatorContext *tc, uint32_t opcode);
int norx(PPCTranslatorContext *tc, uint32_t opcode);
int andcx(PPCTranslatorContext *tc, uint32_t opcode);
int eqvx(PPCTranslatorContext *tc, uint32_t opcode);
int xorx(PPCTranslatorContext *tc, uint32_t opcode);
int orcx(PPCTranslatorContext *tc, uint32_t opcode);
int nandx(PPCTranslatorContext *tc, uint32_t opcode);
int mulli(PPCTranslatorContext *tc, uint32_t opcode);
int addx(PPCTranslatorContext *tc, uint32_t opcode);
int addic(PPCTranslatorContext *tc, uint32_t opcode);
int addic_dot(PPCTranslatorContext *tc, uint32_t opcode);
int subfx(PPCTranslatorContext *tc, uint32_t opcode);
int subfic(PPCTranslatorContext *tc, uint32_t opcode);
int subfcx(PPCTranslatorContext *tc, uint32_t opcode);
int addcx(PPCTranslatorContext *tc, uint32_t opcode);
int addex(PPCTranslatorContext *tc, uint32_t opcode);
int subfex(PPCTranslatorContext *tc, uint32_t opcode);
int addzex(PPCTranslatorContext *tc, uint32_t opcode);
int addmex(PPCTranslatorContext *tc, uint32_t opcode);
int subfzex(PPCTranslatorContext *tc, uint32_t opcode);
int subfmex(PPCTranslatorContext *tc, uint32_t opcode);
int cmp(PPCTranslatorContext *tc, uint32_t opcode);
int cmpl(PPCTranslatorContext *tc, uint32_t opcode);
int negx(PPCTranslatorContext *tc, uint32_t opcode);
int divwux(PPCTranslatorContext *tc, uint32_t opcode);
int divwx(PPCTranslatorContext *tc, uint32_t opcode);
int mullwx(PPCTranslatorContext *tc, uint32_t opcode);
int srwx(PPCTranslatorContext *tc, uint32_t opcode);
int slwx(PPCTranslatorContext *tc, uint32_t opcode);
int srawix(PPCTranslatorContext *tc, uint32_t opcode);
int srawx(PPCTranslatorContext *tc, uint32_t opcode);
int extsbx(PPCTranslatorContext *tc, uint32_t opcode);
int extshx(PPCTranslatorContext *tc, uint32_t opcode);

int lbz(PPCTranslatorContext *tc, uint32_t opcode);
int lbzx(PPCTranslatorContext *tc, uint32_t opcode);
int lbzu(PPCTranslatorContext *tc, uint32_t opcode);
int lbzux(PPCTranslatorContext *tc, uint32_t opcode);

int lha(PPCTranslatorContext *tc, uint32_t opcode);
int lhax(PPCTranslatorContext *tc, uint32_t opcode);
int lhau(PPCTranslatorContext *tc, uint32_t opcode);
int lhaux(PPCTranslatorContext *tc, uint32_t opcode);

int lhz(PPCTranslatorContext *tc, uint32_t opcode);
int lhzx(PPCTranslatorContext *tc, uint32_t opcode);
int lhzu(PPCTranslatorContext *tc, uint32_t opcode);
int lhzux(PPCTranslatorContext *tc, uint32_t opcode);
int lhbrx(PPCTranslatorContext *tc, uint32_t opcode);

int lwz(PPCTranslatorContext *tc, uint32_t opcode);
int lwzx(PPCTranslatorContext *tc, uint32_t opcode);
int lwzu(PPCTranslatorContext *tc, uint32_t opcode);
int lwzux(PPCTranslatorContext *tc, uint32_t opcode);
int lwbrx(PPCTranslatorContext *tc, uint32_t opcode);
int lwarx(PPCTranslatorContext *tc, uint32_t opcode);

int stb(PPCTranslatorContext *tc, uint32_t opcode);
int stbx(PPCTranslatorContext *tc, uint32_t opcode);
int stbu(PPCTranslatorContext *tc, uint32_t opcode);
int stbux(PPCTranslatorContext *tc, uint32_t opcode);

int sth(PPCTranslatorContext *tc, uint32_t opcode);
int sthx(PPCTranslatorContext *tc, uint32_t opcode);
int sthu(PPCTranslatorContext *tc, uint32_t opcode);
int sthux(PPCTranslatorContext *tc, uint32_t opcode);
int sthbrx(PPCTranslatorContext *tc, uint32_t opcode);

int stw(PPCTranslatorContext *tc, uint32_t opcode);
int lmw(PPCTranslatorContext *tc, uint32_t opcode);
int stmw(PPCTranslatorContext *tc, uint32_t opcode);
int lswi(PPCTranslatorContext *tc, uint32_t opcode);
int stswi(PPCTranslatorContext *tc, uint32_t opcode);
int lswx(PPCTranslatorContext *tc, uint32_t opcode);
int stswx(PPCTranslatorContext *tc, uint32_t opcode);
int stwx(PPCTranslatorContext *tc, uint32_t opcode);
int stwu(PPCTranslatorContext *tc, uint32_t opcode);
int stwux(PPCTranslatorContext *tc, uint32_t opcode);
int stwcx_dot(PPCTranslatorContext *tc, uint32_t opcode);
int stwbrx(PPCTranslatorContext *tc, uint32_t opcode);

int stfd(PPCTranslatorContext *tc, uint32_t opcode);
int stfs(PPCTranslatorContext *tc, uint32_t opcode);
int stfdu(PPCTranslatorContext *tc, uint32_t opcode);
int stfsu(PPCTranslatorContext *tc, uint32_t opcode);
int stfdx(PPCTranslatorContext *tc, uint32_t opcode);
int stfsx(PPCTranslatorContext *tc, uint32_t opcode);
int stfdux(PPCTranslatorContext *tc, uint32_t opcode);
int stfsux(PPCTranslatorContext *tc, uint32_t opcode);
int stfiwx(PPCTranslatorContext *tc, uint32_t opcode);

int lfd(PPCTranslatorContext *tc, uint32_t opcode);
int lfs(PPCTranslatorContext *tc, uint32_t opcode);
int lfdu(PPCTranslatorContext *tc, uint32_t opcode);
int lfsu(PPCTranslatorContext *tc, uint32_t opcode);
int lfdx(PPCTranslatorContext *tc, uint32_t opcode);
int lfsx(PPCTranslatorContext *tc, uint32_t opcode);
int lfdux(PPCTranslatorContext *tc, uint32_t opcode);
int lfsux(PPCTranslatorContext *tc, uint32_t opcode);

int fmadd(PPCTranslatorContext *tc, uint32_t opcode);
int fcmpu(PPCTranslatorContext *tc, uint32_t opcode);
int fmrx(PPCTranslatorContext *tc, uint32_t opcode);
int fctiwzx(PPCTranslatorContext *tc, uint32_t opcode);
int fdivx(PPCTranslatorContext *tc, uint32_t opcode);
int fmulx(PPCTranslatorContext *tc, uint32_t opcode);
int faddx(PPCTranslatorContext *tc, uint32_t opcode);
int fsubx(PPCTranslatorContext *tc, Opcode opcode);
int fsqrtx(PPCTranslatorContext *tc, uint32_t opcode);
int fselx(PPCTranslatorContext *tc, uint32_t opcode);
int fresx(PPCTranslatorContext *tc, uint32_t opcode);
int frsqrtex(PPCTranslatorContext *tc, uint32_t opcode);
int fmsubx(PPCTranslatorContext *tc, uint32_t opcode);
int fnmaddx(PPCTranslatorContext *tc, uint32_t opcode);
int fnmsubx(PPCTranslatorContext *tc, uint32_t opcode);
int faddsx(PPCTranslatorContext *tc, uint32_t opcode);
int fsubsx(PPCTranslatorContext *tc, uint32_t opcode);
int fmulsx(PPCTranslatorContext *tc, uint32_t opcode);
int fdivsx(PPCTranslatorContext *tc, uint32_t opcode);
int fsqrtsx(PPCTranslatorContext *tc, uint32_t opcode);
int fmaddsx(PPCTranslatorContext *tc, uint32_t opcode);
int fmsubsx(PPCTranslatorContext *tc, uint32_t opcode);
int fnmaddsx(PPCTranslatorContext *tc, uint32_t opcode);
int fnmsubsx(PPCTranslatorContext *tc, uint32_t opcode);
int fctiwx(PPCTranslatorContext *tc, uint32_t opcode);
int frspx(PPCTranslatorContext *tc, uint32_t opcode);
int fnegx(PPCTranslatorContext *tc, uint32_t opcode);
int fabsx(PPCTranslatorContext *tc, uint32_t opcode);
int fnabsx(PPCTranslatorContext *tc, uint32_t opcode);
int mffsx(PPCTranslatorContext *tc, uint32_t opcode);
int mtfsfx(PPCTranslatorContext *tc, uint32_t opcode);
int mtfsfix(PPCTranslatorContext *tc, uint32_t opcode);
int mtfsb0x(PPCTranslatorContext *tc, uint32_t opcode);
int mtfsb1x(PPCTranslatorContext *tc, uint32_t opcode);
int mcrfs(PPCTranslatorContext *tc, uint32_t opcode);

int mftb(PPCTranslatorContext *tc, uint32_t opcode);
int mtspr(PPCTranslatorContext *tc, uint32_t opcode);
int mfspr(PPCTranslatorContext *tc, uint32_t opcode);
int mtmsr(PPCTranslatorContext *tc, uint32_t opcode);
int mfmsr(PPCTranslatorContext *tc, uint32_t opcode);
int tw(PPCTranslatorContext *tc, uint32_t opcode);
int twi(PPCTranslatorContext *tc, uint32_t opcode);
int sync(PPCTranslatorContext *tc, uint32_t opcode);
int icbi(PPCTranslatorContext *tc, uint32_t opcode);
int eieio(PPCTranslatorContext *tc, uint32_t opcode);
int isync(PPCTranslatorContext *tc, uint32_t opcode);
int dcbi(PPCTranslatorContext *tc, uint32_t opcode);
int dcba(PPCTranslatorContext *tc, uint32_t opcode);
int dcbz(PPCTranslatorContext *tc, uint32_t opcode);
int dcbf(PPCTranslatorContext *tc, uint32_t opcode);
int dcbt(PPCTranslatorContext *tc, uint32_t opcode);
int dcbtst(PPCTranslatorContext *tc, uint32_t opcode);
int dcbst(PPCTranslatorContext *tc, uint32_t opcode);
int sc(PPCTranslatorContext *tc, uint32_t opcode);
int rfi(PPCTranslatorContext *tc, uint32_t opcode);
int mtsr(PPCTranslatorContext *tc, uint32_t opcode);
int mtsrin(PPCTranslatorContext *tc, uint32_t opcode);
int mfsr(PPCTranslatorContext *tc, uint32_t opcode);
int mfsrin(PPCTranslatorContext *tc, uint32_t opcode);
int tlbie(PPCTranslatorContext *tc, uint32_t opcode);
int tlbsync(PPCTranslatorContext *tc, uint32_t opcode);
int tlbld(PPCTranslatorContext *tc, uint32_t opcode);
int tlbli(PPCTranslatorContext *tc, uint32_t opcode);

} // Emit

} // Emu68::PPC

#endif /* _PPC_H */
