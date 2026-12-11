#ifndef GEEKS4K_DIAGNOSTIC_H
#define GEEKS4K_DIAGNOSTIC_H

#include "geeks4k/gx4000.h"

enum { GX4000_TRACE_LENGTH = 16 };

typedef struct {
    uint64_t tick;
    uint16_t address;
    uint8_t opcode;
} gx4000_fetch;

uint8_t gx4000_diagnostic_ram(const gx4000 *machine, uint16_t address);
uint64_t gx4000_diagnostic_ticks(const gx4000 *machine);
size_t gx4000_diagnostic_fetches(const gx4000 *machine, gx4000_fetch *out);

#endif
