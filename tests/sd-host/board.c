/* SPDX-License-Identifier: MPL-2.0 */
/* Native model around the complete production board source. Only platform
   services are stubbed; register, interrupt and reset logic is compiled intact. */
#include <assert.h>
#include <string.h>
#define LE32(x) (x)
#define PISTORM_BRIDGE 1
/* ELF section placement has no meaning in the native executable. */
#pragma GCC diagnostic ignored "-Wimplicit-fallthrough"   /* the fallthrough attribute is defined away below */
#define __attribute__(x)
#include "../../firmware/src/boards/blizzardppc.c"
#undef __attribute__

uint32_t ppc_host_fault_mask; // Normally owned by the RC crash recorder.

static struct M68KState cpu68;
struct M68KState *__m68k_state = &cpu68;
static uint32_t chipset_request;
static int service_iterations, leave_hold, resets;
volatile uint32_t rc_acc_left;
static unsigned model_read8(unsigned a)
{ return a == 0x00dff01f ? chipset_request : 0; }
static unsigned model_read16(unsigned a)
{ return a == 0x00dff01e ? chipset_request : 0; }
static unsigned model_read32(unsigned a)
{ return a == 0x00dff01c ? chipset_request : 0; }
static void model_write(unsigned a, unsigned v) { (void)a; (void)v; }
unsigned int (*ps_read_8)(unsigned int) = model_read8;
unsigned int (*ps_read_16)(unsigned int) = model_read16;
unsigned int (*ps_read_32)(unsigned int) = model_read32;
void (*ps_write_8)(unsigned int, unsigned int) = model_write;
void (*ps_write_16)(unsigned int, unsigned int) = model_write;
void (*ps_write_32)(unsigned int, unsigned int) = model_write;
void ps_send_reset(void) { resets++; }
uint32_t RTGPort(uint32_t o, int s, int w, uint32_t v) { (void)o; (void)s; (void)w; (void)v; return 0; }
uint32_t WiFiPort(uint32_t o, int s, int w, uint32_t v) { return RTGPort(o,s,w,v); }
uint32_t MonitorPort(uint32_t o, int s, int w, uint32_t v) { return RTGPort(o,s,w,v); }
uint32_t Pi5SensorPort(uint32_t o, int s, int w) { return RTGPort(o,s,w,0); }   /* Pi 5 build only */
int RTGFrame(void)
{
    service_iterations++;
    if (leave_hold) bppc_m68k_halt = 0;
    return 1;
}
int WiFiService(void) { return 0; }
void RTGReset(void) {}

void ModelBoardFresh(void)
{
    ppc_host_fault_mask = 0;
    (void)_hole;
    memset(bppc_page, 0, sizeof(bppc_page));
    memset(io, 0, sizeof(io)); memset(&cpu68, 0, sizeof(cpu68));
    io[REG_RESET] = 0x7f; io[REG_IRQ] = 0x7f; io[REG_IPL_EMU] = 7; /* PPC mask 0 */
    io[REG_INT_LVL] = 0x7f;
    inten = inten_chip = 1; port_irq_causes = board_lock = 0;
    sd_reset_pending = bppc_m68k_halt = bppc_m68k_reset = bppc_amiga_reset = 0;
    maprom = maprom_applied = lock_step = amiga_ipl = 0;
    chipset_request = service_iterations = leave_hold = resets = 0;
    put(BR_RUN, 1);
}

void ModelHostFaultLocked(void)
{
    ModelBoardFresh();
    __atomic_test_and_set(&board_lock, __ATOMIC_ACQUIRE);
    __atomic_store_n(&ppc_host_fault_mask, 8, __ATOMIC_RELEASE);
    const uint32_t seq = get(BR_EVENT_SEQ);
    BPPCSetIPL(2);
    BPPCNetIRQ(1);
    BPPCDump();
    assert(__atomic_load_n(&board_lock, __ATOMIC_ACQUIRE));
    assert(get(BR_EVENT_SEQ) == seq && amiga_ipl == 0 && !port_irq_causes);
    __atomic_clear(&board_lock, __ATOMIC_RELEASE);
    ModelBoardFresh();
}
int ModelSDIRQ(void) { return !!(port_irqs() & PORT_IRQ_SD); }
uint32_t ModelBoardWord(int word) { return get(word); }
void ModelBoardCause(int cia) { chipset_request = cia ? 8 : 0; BPPCSetIPL(cia ? 2 : 0); }
void ModelBoardMask(int which, int on)
{
    switch (which) {
        case 0: inten = !on; break;
        case 1: io[REG_INT] = on ? INT_MASTER : 0; break;
        case 2: io[REG_IPL_EMU] = on ? 7 | IPL_DISABLE : 7; break;
        case 3: io[REG_IPL_EMU] = on ? 5 : 7; break; /* PPC mask 2 */
        case 4: io[REG_INT] = on ? INT_NO_IPL : 0; break;
    }
    rethink();
}
void ModelPPCReset(int release)
{
    /* From the 68k, with SELF_RESET clear: ordinary board register path/lock. */
    board_access(0x00f60000, 1, 1, release ? 0x90 : 0x10, 0);
}
int ModelService(int held)
{
    bppc_m68k_halt = held;
    leave_hold = 1;
    const int r = BPPCHold68k();
    cpu68.INTF.RESET = 0; /* ExecutionLoop.c clears it after this call. */
    assert(!r); /* isolated PPC reset must not reset the Amiga/68k */
    return service_iterations;
}
void ModelAmigaReset(void)
{
    bppc_amiga_reset = 1;
    assert(BPPCHold68k());
    assert(io[REG_INT] & INT_MASTER);
    assert(resets == 1);
}

int ModelWakeDeferred(void)
{
    cpu68.INTF.RESET = 0;
    BPPCSetIPL(amiga_ipl); /* unchanged IPL must still wake a deferred release */
    return cpu68.INTF.RESET;
}

/* An idle pass of the service of core 0 must not touch board_lock (with the lock held it would hang here) */
void ModelServiceLocked(void)
{
    assert(!sd_reset_pending && !bppc_amiga_reset);
    __atomic_test_and_set(&board_lock, __ATOMIC_ACQUIRE);
    bppc_m68k_halt = 0;
    BPPCHold68k();
    assert(__atomic_load_n(&board_lock, __ATOMIC_ACQUIRE));
    __atomic_clear(&board_lock, __ATOMIC_RELEASE);
}

#if PPC_PERF
void ModelIRQDumpBusy(void)
{
    __atomic_test_and_set(&board_lock, __ATOMIC_ACQUIRE);
    irq_dump();
    assert(__atomic_load_n(&board_lock, __ATOMIC_ACQUIRE));
    __atomic_clear(&board_lock, __ATOMIC_RELEASE);
}
#endif
