/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/. */
#pragma once
#include <stdint.h>
#define HA_DMA_BLOCK_FRAMES 192u
#define HA_DMA_BLOCKS 16u
#define HA_DMA_FRAMES (HA_DMA_BLOCK_FRAMES * HA_DMA_BLOCKS)
#define HA_DMA_TARGET 2304u /* 48 ms */
#define HA_DMA_LOW 1536u /* 32 ms */
#define HA_DMA_CHANNEL 12u
#define HA_DMA_DIAG_WORDS 11u
// Map failures are separate from runtime reasons 2=busy, 3=fault, 4=stop, 5=off.
enum { HA_DMA_REG_MAP=101, HA_DMA_DT_NODE, HA_DMA_CHANNEL_MASK,
       HA_DMA_PHYSICAL_RANGE, HA_DMA_CONTIGUITY, HA_DMA_BUS_RANGE };
struct HdmiDmaMap {
    uint64_t physical, bus, peripheral, registers, legacy_registers;
    unsigned mask, legacy_mask, node, legacy_node, contiguous, translated;
};
// Pure validation shared by firmware and host fault-injection tests.
unsigned hdmiDmaValidateMap(const struct HdmiDmaMap*, unsigned bytes, unsigned legacy);
// Decode an SCB dma-ranges property with 2 child, 2 parent, 2 size cells (BE).
int hdmiDmaTranslate(const void* ranges, unsigned length, uint64_t physical,
                     unsigned bytes, uint64_t* bus);
void hdmiDmaDiagnostics(uint32_t state[HA_DMA_DIAG_WORDS]);
struct HdmiDmaProgress {
    uint64_t consumed, produced, last_us;
    unsigned position, lead, minimum;
};
// Pure ring accounting: position is the DMA consumer frame modulo ring size.
unsigned hdmiDmaProgress(struct HdmiDmaProgress* p, unsigned position, uint64_t us);
// Return 1: prepared, 0: unavailable (safe for fallback), -1: failed stop.
int hdmiDmaPrepare(void);
void hdmiDmaBegin(void (*render)(uint32_t*, unsigned));
int hdmiDmaStop(void);
// -1 hardware fault, 1 starvation recovered, 0 normal. Renders if below low water.
int hdmiDmaService(void (*render)(uint32_t*, unsigned));
unsigned hdmiDmaLead(unsigned* minimum);
// Cached DMA progress extrapolated by elapsed time; no MMIO on a high-lead yield.
unsigned hdmiDmaNeedsRender(unsigned threshold);
unsigned hdmiDmaReason(void);
uint64_t hdmiDmaConsumed(void);
