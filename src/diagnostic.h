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

/* I/O/ASIC access counter. It is off by default: only the diagnostic test
 * binary enables it, so the production core pays one NULL test per access and
 * keeps no counter memory. The first-seen fields are machine values, not wall
 * clock, so the report is deterministic. */
enum { GX4000_IO_COUNTER_PORTS = 256 }; /* keyed on port >> 8 */

typedef struct {
    uint32_t count;
    uint64_t first_tick;
    uint32_t first_fetch;
    uint32_t first_line;
    uint8_t first_map;
} gx4000_io_bucket;

typedef struct {
    uint64_t tick;
    unsigned fetch;
    unsigned line;
    uint8_t map;
} gx4000_io_counter_context;

typedef void (*gx4000_io_counter_emit)(void *context, const char *line);

typedef struct {
    gx4000_io_bucket port_write[GX4000_IO_COUNTER_PORTS];
    uint64_t total_port_write;
} gx4000_io_counter;

void gx4000_io_counter_port_write(gx4000_io_counter *counter, uint16_t port,
                                  const gx4000_io_counter_context *context);
void gx4000_io_counter_report(const gx4000_io_counter *counter, uint64_t ticks,
                              gx4000_io_counter_emit emit, void *emit_context);

bool gx4000_diagnostic_io_counter_enable(gx4000 *machine);
void gx4000_diagnostic_io_counter_disable(gx4000 *machine);
void gx4000_diagnostic_io_counter_reset(gx4000 *machine);
void gx4000_diagnostic_io_counter_report(const gx4000 *machine,
                                         gx4000_io_counter_emit emit,
                                         void *context);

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
