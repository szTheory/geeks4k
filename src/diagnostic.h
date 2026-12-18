#ifndef GEEKS4K_DIAGNOSTIC_H
#define GEEKS4K_DIAGNOSTIC_H

#include "geeks4k/gx4000.h"

enum { GX4000_TRACE_LENGTH = 16 };

typedef struct {
    uint64_t tick; /* The tick that released WAIT for this opcode fetch. */
    uint16_t address;
    uint8_t opcode;
} gx4000_fetch;

typedef struct {
    uint64_t frame_start;
    uint64_t asserted;
    uint64_t acknowledged;
    unsigned line;
    unsigned character;
} gx4000_raster_irq;

uint8_t gx4000_diagnostic_ram(const gx4000 *machine, uint16_t address);
uint64_t gx4000_diagnostic_ticks(const gx4000 *machine);
size_t gx4000_diagnostic_fetches(const gx4000 *machine, gx4000_fetch *out);
/* The most recently released opcode fetch. All zero before the first. */
gx4000_fetch gx4000_diagnostic_fetch(const gx4000 *machine);
gx4000_raster_irq gx4000_diagnostic_irq(const gx4000 *machine);
unsigned gx4000_diagnostic_character(const gx4000 *machine);
bool gx4000_diagnostic_asic_unlocked(const gx4000 *machine);
uint8_t gx4000_diagnostic_ay_volume_a(const gx4000 *machine);
/* A PSG register, or zero for an index of 16 and above. */
uint8_t gx4000_diagnostic_ay_register(const gx4000 *machine, unsigned reg);
/* The running sum and tick count of the PCM interval in progress. */
void gx4000_diagnostic_interval(const gx4000 *machine, int32_t *sum, uint32_t *ticks);

#endif
