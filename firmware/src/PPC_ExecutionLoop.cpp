/*
    Copyright © 2019-2025 Michal Schulz <michal.schulz@gmx.de>
    https://github.com/michalsc

    This Source Code Form is subject to the terms of the
    Mozilla Public License, v. 2.0. If a copy of the MPL was not distributed
    with this file, You can obtain one at http://mozilla.org/MPL/2.0/.
*/

#define _GNU_SOURCE 1

#define restrict __restrict__


#if PI5_RAMPERF
#include "ramperf.h"
#endif
#include <emu68/List>
#include <emu68/Node>
#include <emu68/LRUCache>
#include <emu68/ppc/fprf.hpp>

#include "PPC.h"
#include "ppc_fast_indirect.h"
#include "ppc_diagnostics.h"
#if PI5_RAMDIAG
#if !PI5_CONSOLE_MAC || !PI5_WATCH_HOST || !defined(BCM2712) || !PPC_BOARD
#error PI5_RAMDIAG requires a private CM5/Pi5 PMU1 build
#endif
extern "C" {
    alignas(64) uint32_t ramdiag_sample[20];
#if PI5_RAMPERF
    alignas(64) struct RamPerf rd_perf;
#if PI5_BLACKBOX
    alignas(64) struct BlackBox rdbb;
#endif
#endif

}
#endif
#include "A64.h"
#include "intc.h"
#include "disasm.h"
#include "DuffCopy.h"
#include "config.h"
#if PI5_TRANSFER_TRACE
#include <emu68/ppc/transfer_trace.h>
#endif

#include "support.h"
#include "tlsf.h"
#include "spinlock.h"
#include "doorbell.h"
#include "cache.h"
#include "mmu.h"
#if (PPC_FAST_INDIRECT_ACTIVE || PPC_BRIDGE_INLINE) && PPC_BRIDGE
#include "ppc_bridge.h"
#endif

#if PPC_PERF && PPC_BOARD
extern "C" uint64_t sd_vector_at;
#endif

#define jit_tlsf DO_NOT_USE_jit_tlsf

#if PPC_FAST_INDIRECT_STATS
extern "C" {
volatile uint32_t ppc_fast_indirect_stats[PPC_FI_WORDS] __attribute__((aligned(64)));
}
#endif

namespace Emu68::PPC {

static inline void countFastIndirect(unsigned index)
{
#if PPC_FAST_INDIRECT_STATS
    ppc_fast_indirect_stats[index] = ppc_fast_indirect_stats[index] + 1;
#else
    (void)index;
#endif
}


LRUCache __used__ cache __attribute__((aligned(64)));

#if !PPC_SYSTEM_MODE
/* Upstream WarpUp-style PowerPC ROM, mapped at 0xfff00000 only without system mode. AmiPi603 runs in system mode:
   its PowerPC starts from the Blizzard PPC flash (our minirom in rom-bppc.bin), so neither is linked there. */
__attribute__((aligned(4096))) uint8_t ppc_tmp_stack[65536];
__attribute__((aligned(4096))) 
#include "boards/ppc_rom.h"
#endif

#if PPC_WATCHDOG
extern "C" void RCWatchToMemory(void);     /* three cache operations, no SIMD */
#endif

Emu68::List<PPCTranslationUnit> ICache[EMU68_HASHSIZE] __attribute__((aligned(256)));
Emu68::List<TranslationUnitLRU> LRU;
extern TLSF jit_ppc;
extern PPCTranslatorContext local_translator;
extern struct PPCLocalState *local_state;

PPCTranslationUnit *ppcVerifyUnit(PPCTranslationUnit *unit);
PPCTranslationUnit *PPC_GetTranslationUnit(uint32_t *ppccodeptr);

register uint32_t PC __asm__("w18");
#if PPC_PERF
extern "C" uint32_t ppc_pc_ring[128];
#endif
register void (*ARMCode)() __asm__("x12");

void loadContext(struct PPCState *ctx)
{
    __asm__ volatile("mov " CTX_POINTER_ASM ", %0\n"::"r"(ctx));

    __asm__ volatile("mov " CTX_INSN_COUNT_ASM ", %0"::"r"(ctx->INSN_COUNT));
    __asm__ volatile("mov " REG_FPSCR_ASM ", %w0"::"r"(ctx->FPSCR));

    __asm__ volatile("ldp w%0, w%1, %2"::"i"(INT_REG_MAPPING[0]),"i"(INT_REG_MAPPING[1]),"m"(ctx->GPR[0]));
    __asm__ volatile("ldp w%0, w%1, %2"::"i"(INT_REG_MAPPING[2]),"i"(INT_REG_MAPPING[3]),"m"(ctx->GPR[2]));
    __asm__ volatile("ldp w%0, w%1, %2"::"i"(INT_REG_MAPPING[4]),"i"(INT_REG_MAPPING[5]),"m"(ctx->GPR[4]));
    __asm__ volatile("ldp w%0, w%1, %2"::"i"(INT_REG_MAPPING[6]),"i"(INT_REG_MAPPING[7]),"m"(ctx->GPR[6]));
    __asm__ volatile("ldp w%0, w%1, %2"::"i"(INT_REG_MAPPING[8]),"i"(INT_REG_MAPPING[9]),"m"(ctx->GPR[8]));
    __asm__ volatile("ldp w%0, w%1, %2"::"i"(INT_REG_MAPPING[10]),"i"(INT_REG_MAPPING[11]),"m"(ctx->GPR[10]));
    __asm__ volatile("ldp w%0, w%1, %2"::"i"(INT_REG_MAPPING[12]),"i"(INT_REG_MAPPING[13]),"m"(ctx->GPR[12]));

    __asm__ volatile("ldr w%0, %1"::"i"(INT_REG_MAPPING[LRn]),"m"(ctx->LR));
    __asm__ volatile("ldr w%0, %1"::"i"(INT_REG_MAPPING[CTRn]),"m"(ctx->CTR));
    __asm__ volatile("ldr w%0, %1"::"i"(REG_PC),"m"(ctx->PC));

    __asm__ volatile("ld1 {v%0.4s}, [%1]"::"i"(GPR14_VN),"r"(&ctx->GPR[14]));
    __asm__ volatile("ld1 {v%0.4s}, [%1]"::"i"(GPR18_VN),"r"(&ctx->GPR[18]));
    __asm__ volatile("ld1 {v%0.4s}, [%1]"::"i"(GPR22_VN),"r"(&ctx->GPR[22]));
    __asm__ volatile("ld1 {v%0.4s}, [%1]"::"i"(GPR26_VN),"r"(&ctx->GPR[26]));
    __asm__ volatile("ld1 {v%0.4s}, [%1]"::"i"(GPR30_VN),"r"(&ctx->GPR[30]));

    /* FPU part... */
    __asm__ volatile("ldp d%0, d%1, %2"::"i"(REG_FPR0),"i"(REG_FPR1),"m"(ctx->FPR[0]));
    __asm__ volatile("ldp d%0, d%1, %2"::"i"(REG_FPR2),"i"(REG_FPR3),"m"(ctx->FPR[2]));
    __asm__ volatile("ldp d%0, d%1, %2"::"i"(REG_FPR4),"i"(REG_FPR5),"m"(ctx->FPR[4]));
    __asm__ volatile("ldp d%0, d%1, %2"::"i"(REG_FPR6),"i"(REG_FPR7),"m"(ctx->FPR[6]));
    __asm__ volatile("ldp d%0, d%1, %2"::"i"(REG_FPR8),"i"(REG_FPR9),"m"(ctx->FPR[8]));
    __asm__ volatile("ldp d%0, d%1, %2"::"i"(REG_FPR10),"i"(REG_FPR11),"m"(ctx->FPR[10]));
    __asm__ volatile("ldp d%0, d%1, %2"::"i"(REG_FPR12),"i"(REG_FPR13),"m"(ctx->FPR[12]));
    __asm__ volatile("ldp d%0, d%1, %2"::"i"(REG_FPR29),"i"(REG_FPR30),"m"(ctx->FPR[29]));
    __asm__ volatile("ldr d%0, %1"::"i"(REG_FPR31),"m"(ctx->FPR[31]));
}

void saveContext(struct PPCState *ctx)
{
    __asm__ volatile("mov x1, " CTX_INSN_COUNT_ASM "; str x1, %0"::"m"(ctx->INSN_COUNT):"x1");
    __asm__ volatile("mov w1, " REG_FPSCR_ASM "; str w1, %0":"=m"(ctx->FPSCR)::"x1");

    __asm__ volatile("stp w%0, w%1, %2"::"i"(INT_REG_MAPPING[0]),"i"(INT_REG_MAPPING[1]),"m"(ctx->GPR[0]));
    __asm__ volatile("stp w%0, w%1, %2"::"i"(INT_REG_MAPPING[2]),"i"(INT_REG_MAPPING[3]),"m"(ctx->GPR[2]));
    __asm__ volatile("stp w%0, w%1, %2"::"i"(INT_REG_MAPPING[4]),"i"(INT_REG_MAPPING[5]),"m"(ctx->GPR[4]));
    __asm__ volatile("stp w%0, w%1, %2"::"i"(INT_REG_MAPPING[6]),"i"(INT_REG_MAPPING[7]),"m"(ctx->GPR[6]));
    __asm__ volatile("stp w%0, w%1, %2"::"i"(INT_REG_MAPPING[8]),"i"(INT_REG_MAPPING[9]),"m"(ctx->GPR[8]));
    __asm__ volatile("stp w%0, w%1, %2"::"i"(INT_REG_MAPPING[10]),"i"(INT_REG_MAPPING[11]),"m"(ctx->GPR[10]));
    __asm__ volatile("stp w%0, w%1, %2"::"i"(INT_REG_MAPPING[12]),"i"(INT_REG_MAPPING[13]),"m"(ctx->GPR[12]));

    __asm__ volatile("str w%0, %1"::"i"(INT_REG_MAPPING[LRn]),"m"(ctx->LR));
    __asm__ volatile("str w%0, %1"::"i"(INT_REG_MAPPING[CTRn]),"m"(ctx->CTR));
    __asm__ volatile("str w%0, %1"::"i"(REG_PC),"m"(ctx->PC));

    __asm__ volatile("st1 {v%0.4s}, [%1]"::"i"(GPR14_VN),"r"(&ctx->GPR[14]));
    __asm__ volatile("st1 {v%0.4s}, [%1]"::"i"(GPR18_VN),"r"(&ctx->GPR[18]));
    __asm__ volatile("st1 {v%0.4s}, [%1]"::"i"(GPR22_VN),"r"(&ctx->GPR[22]));
    __asm__ volatile("st1 {v%0.4s}, [%1]"::"i"(GPR26_VN),"r"(&ctx->GPR[26]));
    __asm__ volatile("st1 {v%0.4s}, [%1]"::"i"(GPR30_VN),"r"(&ctx->GPR[30]));

    /* FPU part... */
    __asm__ volatile("stp d%0, d%1, %2"::"i"(REG_FPR0),"i"(REG_FPR1),"m"(ctx->FPR[0]));
    __asm__ volatile("stp d%0, d%1, %2"::"i"(REG_FPR2),"i"(REG_FPR3),"m"(ctx->FPR[2]));
    __asm__ volatile("stp d%0, d%1, %2"::"i"(REG_FPR4),"i"(REG_FPR5),"m"(ctx->FPR[4]));
    __asm__ volatile("stp d%0, d%1, %2"::"i"(REG_FPR6),"i"(REG_FPR7),"m"(ctx->FPR[6]));
    __asm__ volatile("stp d%0, d%1, %2"::"i"(REG_FPR8),"i"(REG_FPR9),"m"(ctx->FPR[8]));
    __asm__ volatile("stp d%0, d%1, %2"::"i"(REG_FPR10),"i"(REG_FPR11),"m"(ctx->FPR[10]));
    __asm__ volatile("stp d%0, d%1, %2"::"i"(REG_FPR12),"i"(REG_FPR13),"m"(ctx->FPR[12]));
    __asm__ volatile("stp d%0, d%1, %2"::"i"(REG_FPR29),"i"(REG_FPR30),"m"(ctx->FPR[29]));
    __asm__ volatile("str d%0, %1"::"i"(REG_FPR31),"m"(ctx->FPR[31]));

    // Resolve only after all live guest registers have been saved. C observers see architectural FPSCR.
    if (ctx->fprf_pending) {
        ctx->FPSCR = (ctx->FPSCR & ~0x0001f000u) |
                     (classifyFPRF(ctx->fprf_result, ctx->fprf_pending) << 12);
        ctx->fprf_pending = 0;
        __asm__ volatile("mov " REG_FPSCR_ASM ", %w0"::"r"(ctx->FPSCR));
    }
}

static __used__ void PrintContext(struct PPCState *ppc)
{
    kprintf("[PPC] PPC Context: ");

    for (int i=0; i < 32; i++) {
        if (i % 4 == 0)
            kprintf("\n[PPC] ");
        kprintf("   r%02d = 0x%08x", i, BE32(ppc->GPR[i]));
    }
    kprintf("\n[PPC]\n[PPC] ");

    kprintf("   PC = 0x%08x     LR = 0x%08x ", BE32(ppc->PC), BE32(ppc->LR));
    kprintf("\n[PPC] ");
    kprintf("   CR = 0x%08x    CTR = 0x%08x   XER = 0x%08x\n", BE32(ppc->CR), BE32(ppc->CTR), BE32(ppc->XER));
    
    kprintf("[PPC]\n[PPC] ");

    for (int i=0; i < 32; i++) {
        union {
            double d;
            uint64_t u64;
            uint32_t u[2];
        } u;
        if ((i != 0) && ((i & 1) == 0))
            kprintf("\n[PPC] ");
        u.u64 = ppc->FPR_u64[i];
        kprintf("   fr%02d = %08x%08x (%f)", i, u.u[0], u.u[1], u.d);
    }
    kprintf("\n[PPC]\n[PPC]    SRR0 = 0x%08x   SRR1 = 0x%08x   MSR = 0x%08x\n", BE32(ppc->SRR0), BE32(ppc->SRR1), BE32(ppc->MSR));
    kprintf("[PPC]    SPRG = { 0x%08x, 0x%08x, 0x%08x, 0x%08x,\n", BE32(ppc->SPRG[0]), BE32(ppc->SPRG[1]), BE32(ppc->SPRG[2]), BE32(ppc->SPRG[3]));
    kprintf("[PPC]             0x%08x, 0x%08x, 0x%08x, 0x%08x }\n", BE32(ppc->SPRG[4]), BE32(ppc->SPRG[5]), BE32(ppc->SPRG[6]), BE32(ppc->SPRG[7]));
}

/*
    In system mode the same address is different code with and without MSR[IR], and may be with and without MSR[PR]
    (IBATs and the keys of the segments depend on it). The epoch carries IR in bit 0 and PR in bit 1, which keeps the
    sets of units apart in the hash table, and the LRU cache gets the bits in the unused low bits of PC. A unit found
    under another mode goes through PPCMMUFetch() and the verification of its bytes before it is used.
*/
#if PPC_SYSTEM_MODE
#define LRU_KEY(pc) ((pc) | (GET_EPOCH() & 3))
#else
#define LRU_KEY(pc) (pc)
#endif

/* Exchange r0..r3 with the shadows, the register is in its fixed ARM register */
#define SWAP_STR_(x) #x
#define SWAP_STR(x) SWAP_STR_(x)
#define SWAP_TGPR(n, reg) do { \
        uint32_t shadow = ctx->TGPR[n], current; \
        __asm__ volatile("mov %w0, w" SWAP_STR(reg) "; mov w" SWAP_STR(reg) ", %w1":"=&r"(current):"r"(shadow)); \
        ctx->TGPR[n] = current; \
    } while(0)

static inline uint32_t * FindUnitQuick()
{
#if EMU68_USE_LRU
    uint32_t *code = cache.findBlock(LRU_KEY(PC));

    if (likely(code != NULL)) {
#if PPC_SYSTEM_MODE
        const auto* unit = (const PPCTranslationUnit*)
            (((uintptr_t)code & ~0x0000001000000000ULL) - sizeof(PPCTranslationUnit));
        const uint32_t epoch = GET_EPOCH();
        /* Dispatch keys contain IR/PR, but a shared unit may since have been verified in another mode. */
        if (((unit->ptu_Epoch ^ epoch) & ~2u) ||
            ((epoch & 1) && (unit->ptu_TLBGeneration != ppc_itlb_generation[(PC >> 12) & 31] ||
                            !(unit->ptu_TLBVerifiedModes & (1u << ((epoch >> 1) & 1)))))) {
            /* The slow path reinserts this key; leave no duplicate pointing at a unit later freed. */
            cache.invalidateByAddress(LRU_KEY(PC));
            return nullptr;
        }
#endif
        countFastIndirect(PPC_FI_C_LRU_HIT);
        return code;
    }
#endif

    union {
        struct {
            uint32_t    ptu_Epoch;          /* 16: 2 x 4 bytes - first 32-bit epoch incremented after every cache flush */
            uint32_t    ptu_PPCAddress;     /*                   followed by 32-bit PPC entry address */
        };
        uint64_t        ptu_Key;            /*     1 x 8 bytes - match key, the two above combined */
    } u;

    u.ptu_Epoch = GET_EPOCH();
    u.ptu_PPCAddress = PC;

    uint64_t key = u.ptu_Key;

    /* Perform search */
    uint32_t hash = (PC >> EMU68_HASHSHIFT) & EMU68_HASHMASK;
    Emu68::List<PPCTranslationUnit> &bucket = ICache[hash];

    /* Go through the list of translated units */
    for(auto node: bucket)
    {
        /* Check if unit is found */
        /*
            User and supervisor differ in the epoch only by bit 1. Share a unit once both modes have fetched and
            verified its bytes in this epoch and TLB generation; switching privilege then needs no CRC again.
        */
        if (((node->ptu_Key ^ key) & ~2ull) == 0)
        {
#if PPC_SYSTEM_MODE
            if ((u.ptu_Epoch & 1) &&
                (node->ptu_TLBGeneration != ppc_itlb_generation[(PC >> 12) & 31] ||
                 !(node->ptu_TLBVerifiedModes & (1u << ((u.ptu_Epoch >> 1) & 1))))) {
                continue;
            }
#endif
            /* Tell CPU we are going to execute the code soon, give it time to prefetch eventually */
            asm volatile ("prfm plil1keep, [%0]"::"r"(node->ptu_ARMEntryPoint));

#if EMU68_USE_LRU
            cache.insertBlock(LRU_KEY(node->ptu_PPCAddress), (uint32_t*)node->ptu_ARMEntryPoint);
#endif
            countFastIndirect(PPC_FI_C_HASH_HIT);
            return (uint32_t *)(node->ptu_ARMEntryPoint);
        }
    }

    return nullptr;
}

#if PPC_FAST_INDIRECT_ACTIVE
static uintptr_t fast_indirect_entry;

uintptr_t fastIndirectEntry() { return fast_indirect_entry; }

// One permanent JIT allocation, outside the evictable unit lists. No C calls at runtime:
// x0..x7 and NZCV are scratch (also x8/x9 with statistics); x12/LastPC change together only on success.
// Cold path only: x10 is the site's writable memo, x11 its saved C return address, x30 its helper return address.
// x7 is zero on failure. Both outcomes return to the site, balancing the helper call on the return stack.
static void initializeFastIndirect()
{
    static_assert(EMU68_LRU_SET_COUNT > 1 &&
                  !(EMU68_LRU_SET_COUNT & (EMU68_LRU_SET_COUNT - 1)), "LRU sets must be a power of two");
    static_assert(!(EMU68_LRU_WAY_COUNT & (EMU68_LRU_WAY_COUNT - 1)), "LRU ways must be a power of two");
    static_assert(sizeof(Entry) == 16, "LRU entry layout");
    auto* code = (uint32_t*)jit_ppc.malloc_aligned(PPC_FAST_INDIRECT_STATS ? 2048 : 1024, 64);
    if (!code) {
        return; // emitUnitExit keeps the original return if allocation fails.
    }
    uint32_t* out = code;
    struct Fixup { uint32_t* at; uint8_t reason; } failures[16];
    struct Literal { uint32_t* at; uintptr_t value; uint8_t reg; } literals[8];
    unsigned literal_count = 0;
    unsigned failure_count = 0;
    auto emit = [&](std::initializer_list<uint32_t> words) {
        for (auto word : words) {
            *out++ = word;
        }
    };
    auto address = [&](uint8_t reg, uintptr_t value) {
        literals[literal_count++] = {out, value, reg};
        emit({ldr64_pcrel(reg, 0)});
    };
    auto fail = [&](uint32_t branch, uint8_t reason) {
        failures[failure_count++] = {out, reason};
        emit({branch});
    };

#if PPC_FAST_INDIRECT_STATS
    // x8/x9 are also scratch at a flushed boundary. Keep x0..x7 and NZCV intact while counting.
    address(8, (uintptr_t)ppc_fast_indirect_stats);
    auto count = [&](unsigned index) {
        emit({ldr_offset(8, 9, 4 * index), add_immed(9, 9, 1), str_offset(8, 9, 4 * index)});
    };
#endif
    // Poison before changing any certificate field. A failed validation must not leave the old key published.
    emit({mov64_immed_u16(1, 1, 0), str64_offset(10, 1, __builtin_offsetof(PPCFastMemo, key))});
    emit({mov_simd_to_reg(0, CTX_POINTER),
          ldr64_offset(0, 1, __builtin_offsetof(PPCState, INT64))});
    fail(cbnz_64(1, 0), PPC_FI_INT); // Includes masked EXT/DEC, FAULT, MMU and all other interrupt bytes.
#if PPC_M68K_HCALL
    emit({ldr_offset(0, 1, __builtin_offsetof(PPCState, M68K_HCALL))});
    fail(cbnz(1, 0), PPC_FI_HCALL);
#endif
    // Comparing the full snapshot is conservative and cheaper than constructing the IR/DR/PR/TGPR mask.
    // C refreshes it even when only other MSR bits changed, so this cannot cause perpetual rejection.
    emit({ldr_offset(0, 1, __builtin_offsetof(PPCState, MSR)),
          ldr_offset(0, 2, __builtin_offsetof(PPCState, fast_msr)), cmp_reg(1, 2, LSL, 0)});
    fail(b_cc(A64_CC_NE, 0), PPC_FI_MSR);
#if PPC_BRIDGE
    // Conservatively send the entire low/high vector area through tracing, halt and break checks.
    emit({bic_immed(1, REG_PC, 13, 0)});
    fail(cbz(1, 0), PPC_FI_VECTOR_LOW);
    emit({mov_immed_u16(2, 0xfff0, 1), cmp_reg(1, 2, LSL, 0)});
    fail(b_cc(A64_CC_EQ, 0), PPC_FI_VECTOR_HIGH);
    address(3, fastBridgePage());
    emit({ldr_offset(3, 1, BR_EVENT_SEQ * 4)});
#if PPC_BRIDGE_ORDERED
    emit({dmb_ish()}); // Load + full barrier is at least as strong as get()'s acquire load.
#endif
    emit({str_offset(10, 1, __builtin_offsetof(PPCFastMemo, event)), rev(1, 1)});
    address(4, fastBridgeSeenEvent());
    emit({ldr_offset(4, 2, 0), cmp_reg(1, 2, LSL, 0)});
    fail(b_cc(A64_CC_NE, 0), PPC_FI_EVENT);
#if PPC_BRIDGE_WATCH
    emit({ldr_offset(3, 1, BR_WATCH * 4)});
#if PPC_BRIDGE_ORDERED
    emit({dmb_ish()});
#endif
    emit({str_offset(10, 1, __builtin_offsetof(PPCFastMemo, watch)),
          rev(1, 1), sub_reg(1, REG_PC, 1, LSL, 0), cmp_immed(1, 512)});
    fail(b_cc(A64_CC_CC, 0), PPC_FI_WATCH); // Same unsigned subtraction/range test as PPCBridgeWatchAt().
#endif
#endif
#if PPC_FAST_INDIRECT_STATS
    count(PPC_FI_MEMO_MISSES);
#endif
    // Full validation on a miss, exactly as FindUnitQuick's LRU arm.
    emit({mov_simd_to_reg(2, EPOCH), and_immed(5, 2, 2, 0), orr_reg(5, REG_PC, 5, LSL, 0),
          ubfx(4, REG_PC, 2, __builtin_ctz(EMU68_LRU_SET_COUNT))});
    address(3, cache.cacheLoc());
    emit({add64_reg(3, 3, 4, LSL, 4 + __builtin_ctz(EMU68_LRU_WAY_COUNT))});
    // The C compiler unrolls findBlock(). Do the same: a missed way needs three instructions,
    // not a pointer increment, decrement and loop-back branch as well as the key comparison.
    uint32_t* hits[EMU68_LRU_WAY_COUNT];
    for (unsigned way = 0; way < EMU68_LRU_WAY_COUNT; way++) {
        emit({ldr64_offset(3, 6, way * sizeof(Entry)), cmp64_reg(6, 5, LSL, 0),
              b_cc(A64_CC_NE, 3), add64_immed(3, 3, way * sizeof(Entry))});
        hits[way] = out;
        emit({b(0)});
    }
    fail(b_cc(A64_CC_AL, 0), PPC_FI_MISS);
    for (unsigned way = 0; way < EMU68_LRU_WAY_COUNT; way++) {
        *hits[way] = b(out - hits[way]);
    }
    emit({ldr64_offset(3, 7, __builtin_offsetof(Entry, arm))});
    fail(cbz_64(7, 0), PPC_FI_NULL);

    // Avoid offsetof on the inherited (non-standard-layout) unit type.
    PPCTranslationUnit layout;
    const uintptr_t base = (uintptr_t)&layout;
    emit({bic64_immed(6, 7, 1, 28, 1), sub64_immed(6, 6, sizeof(PPCTranslationUnit)),
          ldr_offset(6, 1, (uintptr_t)&layout.ptu_Epoch - base),
          eor_reg(1, 1, 2, LSL, 0), bic_immed(1, 1, 1, 31)});
    fail(cbnz(1, 0), PPC_FI_EPOCH); // (unit epoch ^ current epoch) & ~2u, exactly as FindUnitQuick().
    uint32_t* real_mode = out;
    emit({tbz(2, 0, 0), ubfx(4, REG_PC, 12, 5)});
    address(3, (uintptr_t)ppc_itlb_generation);
    emit({ldr_regoffset(3, 1, 4, UXTW, 1),
          ldr_offset(6, 4, (uintptr_t)&layout.ptu_TLBGeneration - base), cmp_reg(1, 4, LSL, 0)});
    fail(b_cc(A64_CC_NE, 0), PPC_FI_GENERATION);
    emit({ldr_offset(6, 1, (uintptr_t)&layout.ptu_TLBVerifiedModes - base),
          ubfx(4, 2, 1, 1), lsrv(1, 1, 4)});
    fail(tbz(1, 0, 0), PPC_FI_MODE);
    *real_mode = tbz(2, 0, out - real_mode);

    // Publish only after ALL service and target checks. Retain the exact bridge values tested above, not re-reads.
    emit({str64_offset(10, 7, __builtin_offsetof(PPCFastMemo, arm)),
          ldr_offset(0, 4, __builtin_offsetof(PPCState, fast_generation)), cbz(4, 3),
          orr64_reg(1, 5, 4, LSL, 32), str64_offset(10, 1, __builtin_offsetof(PPCFastMemo, key))});  // w5: PC | IR/PR
    // LRU replacement bookkeeping is deliberately left to C; it affects hit rate, not validity.
#if PPC_FAST_INDIRECT_STATS
    count(PPC_FI_TRANSFERS);
#endif
    emit({mov64_reg(12, 7), mov_reg_to_simd(CTX_LAST_PC, REG_PC), bx_lr()});
    for (unsigned i = 0; i < failure_count; i++) {
        // B.cond, CBZ/CBNZ and TBZ all start their displacement at bit 5. All targets are forward
        // within this <=512-word allocation, comfortably inside even TBZ's 14-bit signed range.
        *failures[i].at = I32(I32(*failures[i].at) | ((out - failures[i].at) << 5));
#if PPC_FAST_INDIRECT_STATS
        // Each predicate has its own terminal block; no C call and no double-counted fallback.
        const unsigned reason = failures[i].reason;
        count(reason);
        emit({str_offset(8, REG_PC, 4 * PPC_FI_LAST_PC), mov_immed_u16(9, reason, 0),
              str_offset(8, 9, 4 * PPC_FI_LAST_REASON)});
        if (reason == PPC_FI_INT) {
            emit({lsr64(9, 1, 32), str_offset(8, 9, 4 * PPC_FI_INT_HIGH),
                  str_offset(8, 1, 4 * PPC_FI_INT_LOW)});
        }
        emit({mov64_immed_u16(7, 0, 0), bx_lr()});
#endif
    }
    emit({mov64_immed_u16(7, 0, 0), bx_lr()});
    // Constant pointers are data in host byte order, read through the executable alias. No literal is executed.
    if ((uintptr_t)out & 7) {
        emit({0});
    }
    for (unsigned i = 0; i < literal_count; i++) {
        *literals[i].at = ldr64_pcrel(literals[i].reg, out - literals[i].at);
        __builtin_memcpy(out, &literals[i].value, sizeof(uintptr_t));
        out += sizeof(uintptr_t) / sizeof(*out);
    }
    // Reserve 512 instructions with counters, 256 without; there are at most 13 fallback fixups.
    const uintptr_t length = (uintptr_t)out - (uintptr_t)code;
    arm_flush_cache((uintptr_t)code, length);
    fast_indirect_entry = (uintptr_t)code | 0x0000001000000000ULL;
    arm_icache_invalidate(fast_indirect_entry, length);
}
#endif

static inline uint32_t getLastPC()
{
    uint32_t lastPC;
    __asm__ volatile("mov %w0, " CTX_LAST_PC_ASM:"=r"(lastPC));
    return lastPC;
}

static inline struct PPCState *getCTX()
{
    struct PPCState *ctx;
    __asm__ volatile("mov %0, " CTX_POINTER_ASM:"=r"(ctx));
    return ctx;
}

static inline void setLastPC(uint32_t pc)
{
    __asm__ volatile("mov " CTX_LAST_PC_ASM ", %w0": :"r"(pc));
}

#if PPC_BRIDGE
/*
    Test bench: a ring of the latest exceptions which are not business as usual (no system calls, interrupts, TLB
    misses, and no privileged instruction traps: AmigaOS 4 enters supervisor mode that way). Only memory of the
    context is read here, so this is safe anywhere in the main loop; PPCBridgeTrace() prints the new records.
*/
static struct { uint32_t pc, srr0, srr1, msr, dar, dsisr, dmiss, imiss, lr, r1; } trace[64];
static uint32_t trace_count, trace_printed;

uint32_t ppc_vector_counts[32];     /* test bench: exceptions taken, by vector */

static inline void traceVector(struct PPCState *ctx, uint32_t pc)
{
    const uint32_t vector = pc & 0x1f00;

    ppc_vector_counts[vector >> 8]++;

    if (vector == 0xc00 || vector == 0x900 || vector == 0x500 || (vector >= 0x1000 && vector <= 0x1200) ||
        (vector == 0x700 && (ctx->SRR1 & 0x00040000)))
        return;

    trace[trace_count++ % 64] = { pc, ctx->SRR0, ctx->SRR1, ctx->MSR, ctx->DAR, ctx->DSISR, ctx->DMISS, ctx->IMISS, ctx->LR, 0 };
}

void PPCBridgeTrace()
{
    if (trace_count - trace_printed > 64)
        trace_printed = trace_count - 64;

    for (; trace_printed < trace_count; trace_printed++) {
        auto &t = trace[trace_printed % 64];
        kprintf("[PPC] Vector %08x #%d SRR0=%08x SRR1=%08x MSR=%08x DAR=%08x DSISR=%08x DMISS=%08x IMISS=%08x LR=%08x r1=%08x\n",
            t.pc, trace_printed, t.srr0, t.srr1, t.msr, t.dar, t.dsisr, t.dmiss, t.imiss, t.lr, t.r1);
    }
}
#endif

#if PPC_BRIDGE
struct PPCModeRecord { uint32_t pc, msr, old, srr0, srr1; } ppc_mode_ring[8];
uint32_t ppc_mode_count;
#endif

#if PPC_BRIDGE_INLINE
// Use the same live control page as the generated loop poll. No event
// acknowledgement here. Re-read after the watch path, which can block.
static inline uint32_t bridgeRaw(const PPCState *ctx, unsigned word)
{
    const volatile uint32_t *p = ctx->bridge_seq + (word - BR_EVENT_SEQ);
#if PPC_BRIDGE_ORDERED
    return __atomic_load_n(p, __ATOMIC_ACQUIRE);
#else
    return *p;
#endif
}
#endif

void PPCMainLoop()
{
#if PI5_RAMCOST
    static RdTrace trace;
    uint64_t probeFreq;
    __asm__ volatile("mrs %0, CNTFRQ_EL0":"=r"(probeFreq));
    const uint32_t probePeriod=probeFreq/1000;
#endif
    uint32_t LastPC;
    struct PPCState *ctx = GET_HOST_CTX();

#if PPC_FAST_INDIRECT_ACTIVE
    invalidateFastMemos(ctx, PPC_FI_GEN_CODE);
#endif
    cache.invalidateAll();

    loadContext(ctx);

    /* The JIT loop is running forever */
    while(1)
    {   
        /* Load m68k context and last used PC counter into temporary register */ 
        countFastIndirect(PPC_FI_C_TURNS);
        LastPC = getLastPC();
        ctx = GET_HOST_CTX();

#if PPC_BOARD
        // Guest SIMD state is live: no C call. One timer read and three stores per C turn.
        uint64_t heartbeat_ticks;
        __asm__ volatile("mrs %0, CNTPCT_EL0" : "=r"(heartbeat_ticks));
        __atomic_store_n(&ppc_heartbeat.pc, PC, __ATOMIC_RELAXED);
        __atomic_store_n(&ppc_heartbeat.msr, ctx->MSR, __ATOMIC_RELAXED);
        __atomic_store_n(&ppc_heartbeat.ticks, heartbeat_ticks, __ATOMIC_RELEASE);
#if PI5_RAMCOST
        rd_probe(&trace,heartbeat_ticks,probePeriod,PC,ctx->MSR);
#endif
#if PI5_RAMDIAG
        /* One publisher, one request per thermal tick. Never call C with live SIMD state.
           Word 0 is the request. Word 1 acknowledges a fully published snapshot.
           The consumer requests the next sample only after copying this one. */
        static uint32_t published;
        const uint32_t request = __atomic_load_n(ramdiag_sample, __ATOMIC_ACQUIRE);
        if (unlikely(request != published)) {
            uint32_t lr, ctr, cr, xer;
            __asm__ volatile("mov %w0, w%1" : "=r"(lr) : "i"(REG_LR));
            __asm__ volatile("mov %w0, w%1" : "=r"(ctr) : "i"(REG_CTR));
            __asm__ volatile("mov %w0, " REG_CR_ASM : "=r"(cr));
            __asm__ volatile("mov %w0, " REG_XER_ASM : "=r"(xer));
            ramdiag_sample[2] = PC;
            ramdiag_sample[3] = lr;
            ramdiag_sample[4] = ctr;
            ramdiag_sample[5] = cr;
            ramdiag_sample[6] = xer;
            ramdiag_sample[7] = ctx->MSR;
            ramdiag_sample[8] = ctx->SRR0;
            ramdiag_sample[9] = ctx->SRR1;
            ramdiag_sample[10] = ctx->DAR;
            ramdiag_sample[11] = ctx->DSISR;
            ramdiag_sample[12] = ctx->MMU_ROOT;
            ramdiag_sample[13] = ctx->FAULT_VEC;
            ramdiag_sample[14] = ctx->INT.DEC;
            ramdiag_sample[15] = ctx->INT.EXT;
            ramdiag_sample[16] = ctx->JIT_CACHE_MISS;
            ramdiag_sample[17] = ctx->JIT_UNIT_COUNT;
            ramdiag_sample[18] = ctx->DMISS;
            ramdiag_sample[19] = ctx->IMISS;
            published = request;
            __atomic_store_n(ramdiag_sample + 1, request, __ATOMIC_RELEASE);
        }
#endif
#if PPC_WATCHDOG == 1 || PPC_WATCHDOG == 3
        {
            static uint64_t written;
            if (heartbeat_ticks - written > 10000000) { written = heartbeat_ticks; RCWatchToMemory(); }
        }
#endif
#endif

#if !defined(PISTORM_ANY_MODEL) && !PPC_SYSTEM_MODE
        if (unlikely(PC == 0)) {
            saveContext(ctx);
            return;
        }
#endif

#if PPC_BRIDGE
        /* Test bench: show the first exceptions after each reset of the PPC (those raised by translated code) */
        if (unlikely((PC & 0x000fe0ff) == 0 && (PC & 0x1f00) && ((PC >> 20) == 0xfff || (PC >> 20) == 0))) {
            traceVector(ctx, PC);
            PPCBridgeWatchVector(ctx, PC);

            /* System call from the address the bench asked about: show who called */
            /* Exception at the address the bench asked about: registers, and the PPC stops */
            if ((PC & 0x1f00) != 0xc00 && (PC & 0x1f00) < 0x1000 && PPCBridgeHaltAt(ctx->SRR0)) {
                saveContext(ctx);
                PPCBridgeHalt(ctx);
            }

            if ((PC & 0x1f00) == 0xc00 && PPCBridgeBreakAt(ctx->SRR0)) {
                saveContext(ctx);
                PPCBridgeBreak(ctx);
                loadContext(ctx);
            }
        }

#if PPC_BRIDGE_WATCH
#if PPC_BRIDGE_INLINE
        if (unlikely(PC - LE32(bridgeRaw(ctx, BR_WATCH)) < 512u)) {
#else
        if (unlikely(PPCBridgeWatchAt(PC))) {
#endif
            countFastIndirect(PPC_FI_C_WATCH);
            saveContext(ctx);
            PPCBridgeWatch(ctx, PC);
            loadContext(ctx);
        }
#endif

        /* Commands of the emulator on the other side of the test bench: map change, pause, reset, interrupt line */
#if PPC_BRIDGE_INLINE
        if (unlikely(bridgeRaw(ctx, BR_EVENT_SEQ) != ctx->bridge_seen_raw)) {
#else
        if (unlikely(PPCBridgeEventPending())) {
#endif
            saveContext(ctx);
            PPCBridgeEvents(ctx);
            loadContext(ctx);
            LastPC = 0xffffffff;
        }
#endif


#if PI5_TRANSFER_TRACE
        if (xfer.step && !(++xfer.turns & 127)) tr_sample(&xfer, tr_now(), PC);
#endif
#if PPC_PERF
        /* every 16384th turn leaves its address for the remote console (command H): where the guest spends its turns */
        { extern uint32_t ppc_perf[12]; if (!(++ppc_perf[11] & 0x3fff)) ppc_pc_ring[(ppc_perf[11] >> 14) & 127] = PC; }
#endif

#if PPC_M68K_HCALL
        if (unlikely(ctx->M68K_HCALL)) {
            saveContext(ctx);
            ppcM68kHypercall(ctx);
            loadContext(ctx);
            LastPC = 0xffffffff;
        }
#endif

        /* If any interrupts are pending */
        if (unlikely(ctx->INT64))
        {
            uint32_t vector = 0;
#if PPC_SYSTEM_MODE
            uint32_t srr1_bits = 0;

            /* C code may use the vector registers the PPC FP registers live in, hence saveContext/loadContext */
            if (ctx->INT.MMU) {
                uint8_t op = ctx->INT.MMU;
                ctx->INT.MMU = 0;
#if PPC_IRQ_SPANS
                const uint64_t mmuStart = ppcSpanStart();
#endif
                saveContext(ctx);
#if PPC_PERF
                {
                    extern uint64_t ppc_time[4]; extern uint32_t ppc_time_n[4];
                    uint64_t t0; __asm__ volatile("mrs %0, CNTPCT_EL0":"=r"(t0));
                    PPCMMUOp(ctx, op);
                    uint64_t t1; __asm__ volatile("mrs %0, CNTPCT_EL0":"=r"(t1));
                    ppc_time[1] += t1 - t0; ppc_time_n[1]++;
                }
#elif PPC_IRQ_LAT
                {
                    /* diagnostic, printed with the [IRQ] line: MMU operations and tlbie alone, count and timer ticks */
                    uint64_t t0; __asm__ volatile("mrs %0, CNTPCT_EL0":"=r"(t0));
                    PPCMMUOp(ctx, op);
                    uint64_t t1; __asm__ volatile("mrs %0, CNTPCT_EL0":"=r"(t1));
                    mmu_lat[0]++; mmu_lat[1] += t1 - t0;
                    if (op == MMU_OP_TLBIE) { mmu_lat[2]++; mmu_lat[3] += t1 - t0; }
                }
#else
                PPCMMUOp(ctx, op);
#endif
#if PPC_IRQ_SPANS
                ppcSpanEnd(mmuStart, PPC_SPAN_MMU, op);
#endif
                loadContext(ctx);
                LastPC = 0xffffffff;
            }

#if PPC_IRQ_TIMING
            // Capture only the first deferral. No clock read for a held level
            // already taken or for an immediately deliverable request.
            const uint32_t blocked = ((ctx->MSR & MSR_EE) ? 0u : (uint32_t)PPC_IRQ_MASKED)
                                   | (ctx->INT.FAULT ? (uint32_t)PPC_IRQ_FAULT : 0u);
            if (ctx->INT.EXT && ppc_ext_observed != ppc_ext_taken)
                ppcIrqDefer(&ppc_irq_ext, ppc_ext_observed, PC, blocked);
            if (ctx->INT.DEC)
                ppcIrqDefer(&ppc_irq_dec, ppc_dec_due, PC,
                            blocked | (ctx->INT.EXT ? (uint32_t)PPC_IRQ_EXTERNAL : 0u));
#endif
            /* Memory exception of the instruction at PC. Synchronous, so it goes before the interrupts */
            if (ctx->INT.FAULT) {
                ctx->INT.FAULT = 0;
                vector = ctx->FAULT_VEC;
                srr1_bits = ctx->FAULT_SRR1;

                /* TLB miss: CR0 is saved in SRR1, r0..r3 are replaced by the shadows while MSR[TGPR] is set */
                if (vector >= 0x1000) {
                    uint32_t cr;
                    __asm__ volatile("mov %w0, " REG_CR_ASM:"=r"(cr));
                    srr1_bits |= cr & 0xf0000000;
                }
            }
            else
#endif
            /* Check flags by the priority */
            if (ctx->INT.EXT) {
                if (ctx->MSR & MSR_EE) {
                    vector = 0x500;
#if PPC_IRQ_TIMING
                    // A held line can re-enter after rfi. Count only its first delivery.
                    if (ppc_ext_observed && ppc_ext_observed != ppc_ext_taken) {
                        ppc_ext_taken = ppc_ext_observed;
                        ppcIrqSample(&ppc_irq_ext, ppc_ext_taken, PC);
                    }
#endif
                }
#if PPC_IRQ_LAT
                // No C call here. 54 ticks per microsecond on the Pi 4.
                if (ppc_irq_lat.raised) {
                    if (!vector) ppc_irq_lat.waited_ee = 1;
                    else {
                        const uint64_t d = heartbeat_ticks - ppc_irq_lat.raised;
                        const uint32_t us = heartbeat_ticks < ppc_irq_lat.raised ? 0 : d / 54;
                        const unsigned b = us < 100 ? 0 : us < 1000 ? 1 : us < 5000 ? 2 : us < 20000 ? 3 : us < 50000 ? 4 : 5;
                        ppc_irq_lat.bucket[b]++; ppc_irq_lat.ee[b] += ppc_irq_lat.waited_ee;
                        if (us > ppc_irq_lat.worst) { ppc_irq_lat.worst = us; ppc_irq_lat.worst_pc = PC; ppc_irq_lat.worst_ee = ppc_irq_lat.waited_ee; }
                        ppc_irq_lat.waited_ee = 0; ppc_irq_lat.raised = 0;
                    }
                }
#endif
            }
            else if (ctx->INT.DEC) {
                if (ctx->MSR & MSR_EE) {
#if PPC_IRQ_TIMING
                    ppcIrqSample(&ppc_irq_dec, ppc_dec_due, PC);
#endif

#if PI5_RAMPERF
                    uint64_t stamp, freq;
                    __asm__ volatile("mrs %0, CNTPCT_EL0; mrs %1, CNTFRQ_EL0" : "=r"(stamp),"=r"(freq));
                    rd_delivery(stamp,(uint32_t)freq);
#endif
                    ctx->INT.DEC = 0;
                    vector = 0x900;
                }
            }

#if !PPC_BRIDGE
            /* On the test bench the flag is the level of the interrupt line, the board lowers it */
            if (vector == 0x500) ctx->INT.EXT = 0;
#endif

            if (vector) {
#if PPC_PERF && PPC_BOARD && SD_VECTOR_TIME   /* off: suspect of the development build/development build boot hang, being isolated */
                /* No C call with the live PPC registers. SD samples this at IRQ acknowledgement. */
                if (vector == 0x500) {
                    uint64_t ticks, freq;
                    __asm__ volatile("mrs %0, CNTPCT_EL0; mrs %1, CNTFRQ_EL0" : "=r"(ticks), "=r"(freq));
                    sd_vector_at = ticks / (freq / 1000000);
                }
#endif
                /* 
                    When entering interrupt or exception:
                    - remember PC and MSR in SRR0 and SRR1
                    - clear almost all MSR flags, keep IP and ILE
                    - copy ILE bit to LE bit
                    - if IP is set, put vector into 0xfff0xxxx space
                    - Load PC with new address
                    - reset LastPC to avoid short JIT path
                */

                /* Store SRR1 (MSR) and SRR0 (PC) */

#if PI5_RAMPERF
                rd_vector(vector);
#if PI5_BLACKBOX
                bb_vector(vector,PC);
#endif
#endif
                ctx->SRR0 = PC;
#if PPC_SYSTEM_MODE
                ctx->SRR1 = (ctx->MSR & 0xffff) | srr1_bits;
#else
                ctx->SRR1 = ctx->MSR;
#endif

                /* IP == 1 -> use high vectors, low vectors otherwise */
                if (ctx->MSR & MSR_IP) {
                    vector |= 0xfff00000;
                }

                /* MSR is almost entirely cleared, keep IP and ILE */
#if PPC_SYSTEM_MODE
                ctx->MSR &= MSR_IP | MSR_ILE | MSR_ME;
                if ((vector & 0xffff) >= 0x1000 && (vector & 0xffff) <= 0x1200)
                    ctx->MSR |= MSR_TGPR;
#else
                ctx->MSR &= MSR_IP | MSR_ILE;
#endif

                /* Normally ILE should be copied to LE to set endian mode. we ignore that */
                //ctx->MSR |= (ctx->MSR >> 16) & 1;

                /* Set PC to new vector */
                LastPC = 0xffffffff;
                PC = vector;
#if PPC_BRIDGE
                traceVector(ctx, vector);
                PPCBridgeWatchVector(ctx, vector);
#endif
            }
        }

#if PPC_SYSTEM_MODE
        /* MSR changed (mtmsr, rfi, exception): address space, IR bit of the epoch, shadow registers */
        if (unlikely((ctx->MSR ^ ctx->MSR_APPLIED) & (MSR_IR | MSR_DR | MSR_PR | MSR_TGPR)))
        {
            /* Fast memos stay valid (#19): their key carries the IR/PR bits of EPOCH, like the LRU key, so a unit
               shared by supervisor and user mode does not reuse a target certified in the other one. DR and TGPR do
               not change translated code. */
            /* No C calls here: r0..r3 live in ARM registers, the PPC FP registers in vector registers */
            if ((ctx->MSR ^ ctx->MSR_APPLIED) & MSR_TGPR)
            {
                SWAP_TGPR(0, REG_GPR0);
                SWAP_TGPR(1, REG_GPR1);
                SWAP_TGPR(2, REG_GPR2);
                SWAP_TGPR(3, REG_GPR3);
            }

#if PPC_BRIDGE
            /* Test bench: the latest switches into user mode (PC is where the PPC goes on) */
            if ((ctx->MSR & ~ctx->MSR_APPLIED) & MSR_PR) {
                auto &m = ppc_mode_ring[ppc_mode_count++ & 7];
                m.pc = PC; m.msr = ctx->MSR; m.old = ctx->MSR_APPLIED; m.srr0 = ctx->SRR0; m.srr1 = ctx->SRR1;
            }
#endif
            PPCMMUSelect(ctx);
            ctx->MSR_APPLIED = ctx->MSR;
            __asm__ volatile("mov " EPOCH_ASM ", %w0"::"r"((GET_EPOCH() & ~3) | ((ctx->MSR & MSR_IR) ? 1 : 0) | ((ctx->MSR & MSR_PR) ? 2 : 0)));
            LastPC = 0xffffffff;
        }
#endif

#if PPC_FAST_INDIRECT_ACTIVE
        ctx->fast_msr = ctx->MSR;
#endif
        /* The last PC is the same as currently set PC? */
        if (LastPC == PC)
        {
            countFastIndirect(PPC_FI_C_LAST_PC);
#if PI5_RAMCOST
            rd_inc(RD_LAST);
#endif
            /* Jump to the code now */
            ARMCode();
            continue;
        }
        else
        {
            /* Find unit in the hashtable based on the PC value */
            uint32_t *code = FindUnitQuick();

            /* Unit exists ? */
            if (likely(code != NULL))
            {
#if PI5_RAMCOST
                rd_inc(RD_QUICK);
#endif
                /* Store m68k PC of corresponding ARM code in CTX_LAST_PC */
                __asm__ volatile("mov " CTX_LAST_PC_ASM ", %w0": :"r"(PC));

                /* This is the case, load entry point into x12 */
                ARMCode = (void (*)())code;
                
                ARMCode();

                /* Go back to beginning of the loop */
                continue;
            }

            countFastIndirect(PPC_FI_C_SLOW);
            /* If we are that far there was no JIT unit found */
#if PPC_PERF
            { extern uint32_t ppc_perf[12]; ppc_perf[8]++; }
#endif
            saveContext(ctx);
#if PPC_PERF
            uint64_t slow_t0; __asm__ volatile("mrs %0, CNTPCT_EL0":"=r"(slow_t0));
#endif

            uint32_t copyPC = getCTX()->PC;
#if PPC_IRQ_SPANS
            const uint64_t jitStart = ppcSpanStart();
#endif

#if PPC_SYSTEM_MODE
            /* Translate the address of the code. On failure the exception is pending and taken in the next round */
            if (!PPCMMUFetch(getCTX(), copyPC)) {
#if PPC_IRQ_SPANS
                ppcSpanEnd(jitStart, PPC_SPAN_JIT, copyPC);
#endif
#if PPC_PERF
                { extern uint64_t ppc_time[4]; extern uint32_t ppc_time_n[4]; uint64_t t1; __asm__ volatile("mrs %0, CNTPCT_EL0":"=r"(t1)); ppc_time[0] += t1 - slow_t0; ppc_time_n[0]++; }
#endif
                loadContext(GET_HOST_CTX());
                continue;
            }
#endif

            /* Perform search without testing Epoch */
            PPCTranslationUnit *node = nullptr;
            uint32_t hash = (copyPC >> EMU68_HASHSHIFT) & EMU68_HASHMASK;
            auto bucket = &ICache[hash];

            /* Go through the list of translated units */
            for(auto n: *bucket)
            {
                /* Check if unit is found */
                if (n->ptu_PPCAddress == copyPC)
                {
                    /* Node found, most likely Epoch broken */
                    {
#if PPC_PERF
                        extern uint32_t ppc_perf[12], ppc_verified[32][3];
                        uint32_t *v = ppc_verified[ppc_perf[9]++ & 31];
                        v[0] = copyPC; v[1] = n->ptu_Epoch; v[2] = GET_EPOCH();
#endif
                    }
                    countFastIndirect(PPC_FI_C_VERIFY);
                    node = ppcVerifyUnit(n);
#if PI5_RAMCOST
                    if (node) rd_inc(RD_REUSE);
#endif
                    break;
                }
            }

            if (node == NULL) {
                /* Get the code. This never fails */
#if PPC_PERF
                { extern uint32_t ppc_perf[12]; ppc_perf[10]++; }
#endif
                countFastIndirect(PPC_FI_C_TRANSLATE);

#if PI5_TRANSFER_TRACE
                uint32_t started = tr_now();
#endif
                node = PPC_GetTranslationUnit((uint32_t *)(uintptr_t)copyPC);
#if PI5_TRANSFER_TRACE
                uint32_t elapsed=tr_now()-started;
                xfer.jit++; xfer.jit_ticks += elapsed;
                if (xfer.step && elapsed>xfer.stats[3]) {
                    xfer.stats[3]=elapsed;
                    xfer.stats[4]=node->ptu_CompileTime;
                    xfer.stats[5]=node->ptu_VerifyTime;
                    xfer.stats[6]=node->ptu_PPCInsnCnt;
                }
#endif

            }

#if EMU68_USE_LRU
            cache.insertBlock(LRU_KEY(node->ptu_PPCAddress), (uint32_t *)node->ptu_ARMEntryPoint);
#endif
#if PPC_SYSTEM_MODE
            /* Back from the fetch window to the address space of data */
            PPCMMUSelect(getCTX());
#endif
#if PPC_PERF
            { extern uint64_t ppc_time[4]; extern uint32_t ppc_time_n[4]; uint64_t t1; __asm__ volatile("mrs %0, CNTPCT_EL0":"=r"(t1)); ppc_time[0] += t1 - slow_t0; ppc_time_n[0]++; }
#endif
#if PPC_IRQ_SPANS
            ppcSpanEnd(jitStart, PPC_SPAN_JIT, copyPC);
#endif
            /* Load CPU context */
            loadContext(GET_HOST_CTX());
            __asm__ volatile("mov " CTX_LAST_PC_ASM ", %w0": :"r"(PC));
            /* Prepare ARM pointer in x12 and call it */
            ARMCode = (void (*)())node->ptu_ARMEntryPoint;
            ARMCode();
        }
    }
}

uint64_t arm_cycle_counter_start;

} // Emu68::PPC

spinlock_t PPCStart;

extern "C" void InitPPC()
{
    kprintf("[PPC] InitPPC()\n");

    kprintf("[PPC] Setting up LRU\n");

    kprintf("[PPC] LRU Cache @ %p\n", &Emu68::PPC::cache);

    asm volatile("mov " EPOCH_ASM ", %w0"::"r"(0));

    kprintf("[PPC] Setting up ICache\n");

    Emu68::PPC::local_translator.tc_CodeStart = (uint32_t *)Emu68::PPC::jit_ppc.malloc((JCCB_INSN_DEPTH_MASK + 1) * 16 * 64);
    kprintf("[PPC] Temporary code at %p\n", Emu68::PPC::local_translator.tc_CodeStart);
    Emu68::PPC::local_state = (struct Emu68::PPC::PPCLocalState *)tlsf_malloc(tlsf, sizeof(Emu68::PPC::PPCLocalState)*(JCCB_INSN_DEPTH_MASK + 1)*2);
    kprintf("[PPC] ICache array at %p\n", Emu68::PPC::ICache);
#if PPC_FAST_INDIRECT_ACTIVE
    Emu68::PPC::initializeFastIndirect();
#endif
#if PPC_FAST_INDIRECT_STATS
    // The kernel relocates at boot: let the QEMU runner locate the counters without guessing its physical base.
    const uintptr_t stats_phys = mmu_virt2phys((uintptr_t)ppc_fast_indirect_stats);
    kprintf("[PPC] FI-STATS phys=%08x%08x words=%u active=%u\n",
        (uint32_t)(stats_phys >> 32), (uint32_t)stats_phys, (unsigned)PPC_FI_WORDS,
        (unsigned)PPC_FAST_INDIRECT_ACTIVE);
#endif

#if !PPC_SYSTEM_MODE
    kprintf("[PPC] Mapping PPC ROM at 0x%08x - 0x%08x\n", 0xfff00000, 0xfff00000 + Emu68::PPC::ppc_rom_img_len - 1);
    kprintf("[PPC] Mapping PPC boot stack at 0x%08x - 0x%08x\n", 0xfff00000 - sizeof(Emu68::PPC::ppc_tmp_stack), 0xfff00000 - 1);
    mmu_map(mmu_virt2phys((uintptr_t)Emu68::PPC::ppc_rom_img), 0xfff00000, Emu68::PPC::ppc_rom_img_len, MMU_ACCESS | MMU_ISHARE | MMU_ALLOW_EL0 | MMU_READ_ONLY | MMU_ATTR_CACHED, 0);
    mmu_map(mmu_virt2phys((uintptr_t)Emu68::PPC::ppc_tmp_stack), 0xfff00000 - sizeof(Emu68::PPC::ppc_tmp_stack), sizeof(Emu68::PPC::ppc_tmp_stack), MMU_ACCESS | MMU_ISHARE | MMU_ALLOW_EL0 | MMU_ATTR_CACHED, 0);
#endif
}


extern struct M68KState * volatile __m68k_state;
uint32_t ppc_boot_addr;

extern "C" void StartupPPC()
{
    static struct Emu68::PPC::PPCState ppc;

    /* Init spinlock as busy */
    PPCStart.lock = 1;

    /* Init PPCState */
    bzero(&ppc, sizeof(ppc));
#if PPC_BOARD
    __atomic_store_n(&ppc_diagnostic_msr, &ppc.MSR, __ATOMIC_RELEASE);
#endif
#if PPC_FAST_INDIRECT_ACTIVE
    ppc.fast_generation = 1;
#endif

    /* Init FPR with NAN */
    for (int fp=0; fp < 32; fp++) {
        ppc.FPR_u64[fp] = 0x7fffffffffffffffULL;
    }

#if PPC_SYSTEM_MODE
    ppc.MSR = MSR_IP;
#else
    ppc.MSR = MSR_IP | MSR_RI;
#endif

    ppc.JIT_CACHE_TOTAL = Emu68::PPC::jit_ppc.total_size();
    ppc.JIT_CACHE_FREE = Emu68::PPC::jit_ppc.free_size();
    ppc.JIT_UNIT_COUNT = 0;
    ppc.JIT_CONTROL = 0;
    ppc.JIT_CONTROL |= (EMU68_M68K_INSN_DEPTH & JCCB_INSN_DEPTH_MASK) << JCCB_INSN_DEPTH;
    ppc.JIT_CONTROL |= (EMU68_BRANCH_INLINE_DISTANCE & JCCB_INLINE_RANGE_MASK) << JCCB_INLINE_RANGE;
    ppc.JIT_CONTROL |= (EMU68_MAX_LOOP_COUNT & JCCB_LOOP_COUNT_MASK) << JCCB_LOOP_COUNT;
    ppc.JIT_CONTROL2 = 0;
    
    /* Start at reset vector */
    ppc.PC = 0xfff00100;

    /* Put some start parameters for now, remove later */
    extern uint16_t *framebuffer;
    extern uint32_t pitch;
    extern uint32_t fb_width;
    extern uint32_t fb_height;

    /* Set PPC context pointer */
    __asm__ volatile("mov " CTX_POINTER_ASM ", %0\n"::"r"(&ppc));

#if PPC_BRIDGE
    Emu68::PPC::PPCBridgeInit(&ppc);
#else
    kprintf("[PPC] Waiting for startup\n");

    spinlock_acquire(&PPCStart);
#endif

    kprintf("[PPC] Starting up!\n");

    ppc.GPR[3] = BE32((uint32_t)(intptr_t)framebuffer);
    ppc.GPR[4] = BE32((uint32_t)fb_width);
    ppc.GPR[5] = BE32((uint32_t)fb_height);
    ppc.GPR[6] = BE32((uint32_t)pitch);
    ppc.CTR = BE32((uint32_t)ppc_boot_addr);

    Emu68::PPC::PrintContext(&ppc);

#if PPC_SYSTEM_MODE
    Emu68::PPC::PPCMMUInit(&ppc);
#endif

    /* It is time to enable the non-secure physical timer on GIC, if available */
    if (gic_available()) {
        gic_local_init();
        gic_set_priority(GIC_PPI_NPTIMER, 0x80);
        gic_irq_eanble(GIC_PPI_NPTIMER);
    }

    /* Enable external interrupts on ARM - it doesn't mean PPC will get them */
    __asm__ volatile("msr daifclr, #7");
#if PPC_BRIDGE
    {
        uint64_t daif;
        __asm__ volatile("mrs %0, DAIF":"=r"(daif));
        kprintf("[PPC] interrupts enabled on the PPC core, DAIF=%x\n", (uint32_t)daif);
    }
#endif

    /* Get arm cycle counter on start - debug only, can go away later */
    __asm__ volatile("mrs %0, PMCCNTR_EL0":"=r"(Emu68::PPC::arm_cycle_counter_start));

    /* Chain pointers to flag causing interrupt on the counterpart */
    /* The 68k may not be set up yet (system mode starts the PPC core at once); the board model does not use these */
    if (__m68k_state) {
        __m68k_state->PPC_EE_FLAG = &ppc.INT.EXT;
        ppc.M68K_FLAG = &__m68k_state->INTF.PPC;
    }

    Emu68::PPC::PPCMainLoop();

    Emu68::PPC::PrintContext(&ppc);
}

extern "C" void PPCReportInterrupt(int interrupt)
{
    struct Emu68::PPC::PPCState * ctx = Emu68::PPC::GET_HOST_CTX();

    switch (interrupt)
    {
        case 0x900:
#if PPC_VIRTUAL_DEC
            if (ctx->dec.scale) {
                uint64_t now;
                __asm__ volatile("mrs %0, CNTPCT_EL0" : "=r"(now));
#if PPC_IRQ_TIMING || PI5_RAMPERF
                const uint64_t due = ctx->dec.deadline;
#endif
                if (ctx->dec.expire(now)) {
#if PI5_RAMPERF
                    if (!ctx->INT.DEC) rd_deadline(due);
#endif

#if PPC_IRQ_TIMING
                    if (!ctx->INT.DEC) {
                        ppc_dec_due = due;
#if PPC_IRQ_SPANS
                        ppcIrqSeen(&ppc_irq_dec, due, now, PPC_IRQ_TIMER);
#endif
                    }
#endif
                    ctx->INT.DEC = 1;
                }
                __asm__ volatile("msr CNTP_CVAL_EL0, %0; msr CNTP_CTL_EL0, %1; isb"
                                 :: "r"(ctx->dec.deadline), "r"(1ULL) : "memory");
            }
#else
            ctx->INT.DEC = 1;
#endif
            break;
        case 0x500:
            ctx->INT.EXT = 1;
            break;
    }
}

/* Read by start.c when it reserves the address space below the PPC ROM */
extern "C" {
    uint32_t powerpc_stack_size = 65536;          /* ppc_tmp_stack of the !PPC_SYSTEM_MODE build */
    uint32_t powerpc_rom_size = 0x80000;          /* the 512 KiB window of the board flash at 0xfff00000 */
}
