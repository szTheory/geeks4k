#ifndef GEEKS4K_DIAGNOSTIC_H
#define GEEKS4K_DIAGNOSTIC_H

#include "geeks4k/gx4000.h"

enum { GX4000_TRACE_LENGTH = 16 };

/* Diagnostic-only rings, separate from the 16-entry saved-state trace. They
 * live inside the runtime-allocated gx4000_io_counter, which src/state.c
 * excludes from the saved-state payload, so GX4000_TRACE_LENGTH, machine.trace
 * and GX4000_STATE_SIZE stay unchanged. Capacities are compile-time constants
 * and every write indexes with an unsigned counter modulo the capacity. */
enum { GX4000_DIAGNOSTIC_PC_RING = 64, GX4000_DIAGNOSTIC_IO_RING = 64 };

typedef struct {
    uint64_t tick; /* The tick that released WAIT for this opcode fetch. */
    uint16_t address;
    uint8_t opcode;
} gx4000_fetch;

/* The last GX4000_DIAGNOSTIC_PC_RING released opcode fetches, oldest to
 * newest. count saturates at the capacity. */
typedef struct {
    gx4000_fetch entry[GX4000_DIAGNOSTIC_PC_RING];
    uint32_t next;
    uint32_t count;
} gx4000_pc_ring;

/* Direction and decode class of one ordered I/O access. The sentinel keeps the
 * kind name table sized and a kind index in range. */
typedef enum {
    GX4000_IO_RING_PORT_READ = 0,
    GX4000_IO_RING_PORT_WRITE,
    GX4000_IO_RING_PPI_READ,
    GX4000_IO_RING_PPI_WRITE,
    GX4000_IO_RING_CRTC_SELECT,
    GX4000_IO_RING_CRTC_WRITE,
    GX4000_IO_RING_CRTC_READ,
    GX4000_IO_RING_PSG_DRIVE,
    GX4000_IO_RING_GATE_ARRAY,
    GX4000_IO_RING_UPPER_BANK,
    GX4000_IO_RING_ASIC_READ,
    GX4000_IO_RING_ASIC_WRITE,
    GX4000_IO_RING_DMA,
    GX4000_IO_RING_AY,
    GX4000_IO_RING_KINDS
} gx4000_io_ring_kind;

/* One ordered I/O access. key is the same masked key the counter uses for a
 * device entry (PPI register, CRTC select, CRTC read source, AY index, DMA
 * kind) or the raw 16-bit port for a port entry. value is the byte read or
 * written; a DMA LOAD carries the low byte of the load word. */
typedef struct {
    uint64_t tick;
    unsigned fetch;
    unsigned line;
    uint8_t map;
    uint8_t kind;
    uint16_t key;
    uint8_t value;
} gx4000_io_access;

/* The last GX4000_DIAGNOSTIC_IO_RING decoded accesses, oldest to newest.
 * count saturates at the capacity. */
typedef struct {
    gx4000_io_access entry[GX4000_DIAGNOSTIC_IO_RING];
    uint32_t next;
    uint32_t count;
} gx4000_io_ring;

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
enum {
    GX4000_IO_COUNTER_PORTS = 256,           /* keyed on port >> 8 */
    GX4000_IO_COUNTER_CRTC_REGISTERS = 32,   /* select is value & 31 */
    GX4000_IO_COUNTER_CRTC_READ_SOURCES = 8, /* select & 7 */
    GX4000_IO_COUNTER_PPI_REGISTERS = 4,
    GX4000_IO_COUNTER_PSG_KINDS = 5,   /* 0/1 inactive, 2 data, 3 select, 4 off */
    GX4000_IO_COUNTER_GATE_KINDS = 4,  /* value >> 6 */
    GX4000_IO_COUNTER_ASIC_PAGES = 4,  /* 0x4000-0x7FFF, 4 KiB each */
    GX4000_IO_COUNTER_ASIC_REGISTERS = 1024, /* 0x6000-0x6FFF in 4-byte groups */
    GX4000_IO_COUNTER_VALUES = 256,
    GX4000_IO_COUNTER_AY_REGISTERS = 16,
    GX4000_IO_COUNTER_DMA_KINDS = 4 /* line, active line, slot, load */
};

/* DMA bucket order and the AY bucket pair. */
enum {
    GX4000_DMA_LINE = 0,
    GX4000_DMA_ACTIVE_LINE = 1,
    GX4000_DMA_SLOT = 2,
    GX4000_DMA_LOAD = 3
};

enum { GX4000_IO_AY_SELECT = 0, GX4000_IO_AY_DATA = 1 };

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
    gx4000_io_bucket port_read[GX4000_IO_COUNTER_PORTS];
    gx4000_io_bucket port_write[GX4000_IO_COUNTER_PORTS];
    gx4000_io_bucket crtc_select[GX4000_IO_COUNTER_CRTC_REGISTERS];
    gx4000_io_bucket crtc_write[GX4000_IO_COUNTER_CRTC_REGISTERS];
    gx4000_io_bucket crtc_read[GX4000_IO_COUNTER_CRTC_READ_SOURCES];
    gx4000_io_bucket ppi_read[GX4000_IO_COUNTER_PPI_REGISTERS];
    gx4000_io_bucket ppi_write[GX4000_IO_COUNTER_PPI_REGISTERS];
    gx4000_io_bucket psg_drive[GX4000_IO_COUNTER_PSG_KINDS];
    gx4000_io_bucket gate_array[GX4000_IO_COUNTER_GATE_KINDS];
    gx4000_io_bucket upper_bank;
    gx4000_io_bucket asic_page_read[GX4000_IO_COUNTER_ASIC_PAGES];
    gx4000_io_bucket asic_page_write[GX4000_IO_COUNTER_ASIC_PAGES];
    gx4000_io_bucket asic_register_read[GX4000_IO_COUNTER_ASIC_REGISTERS];
    gx4000_io_bucket asic_register_write[GX4000_IO_COUNTER_ASIC_REGISTERS];
    gx4000_io_bucket r3[GX4000_IO_COUNTER_VALUES];
    gx4000_io_bucket r8[GX4000_IO_COUNTER_VALUES];
    gx4000_io_bucket r10[GX4000_IO_COUNTER_VALUES];
    gx4000_io_bucket r11[GX4000_IO_COUNTER_VALUES];
    gx4000_io_bucket ay_select[GX4000_IO_COUNTER_AY_REGISTERS];
    gx4000_io_bucket ay_data[GX4000_IO_COUNTER_AY_REGISTERS];
    gx4000_io_bucket dma[GX4000_IO_COUNTER_DMA_KINDS];
    uint64_t total_port_read, total_port_write;
    uint64_t total_crtc_select, total_crtc_write, total_crtc_read;
    uint64_t total_ppi_read, total_ppi_write, total_psg_drive;
    uint64_t total_gate_array, total_upper_bank;
    uint64_t total_asic_read, total_asic_write;
    uint64_t total_dma_line, total_dma_active_line, total_dma_slot, total_dma_load;
    gx4000_pc_ring pc_ring;
    gx4000_io_ring io_ring;
} gx4000_io_counter;

/* Additive diagnostic snapshot: CRTC/PPI/ASIC/ink at the current tick. It is
 * read-only, carries no saved-state field and changes no machine state. */
typedef struct {
    uint64_t tick;
    uint64_t frame_number;
    unsigned line;
    unsigned column;
    unsigned crtc_select;
    bool vsync;
    bool armed;
    uint8_t crtc_reg[18];
    uint8_t ppi_a;
    uint8_t ppi_c;
    uint8_t ppi_control;
    uint16_t ink[32];
    bool asic_unlocked;
    uint8_t asic_rmr2;
    uint8_t asic_ivr;
    uint8_t asic_pri;
    uint8_t asic_split_line;
    uint16_t asic_split_address;
} gx4000_diagnostic_state;

void gx4000_io_counter_port_read(gx4000_io_counter *counter, uint16_t port,
                                 const gx4000_io_counter_context *context);
void gx4000_io_counter_port_write(gx4000_io_counter *counter, uint16_t port,
                                  const gx4000_io_counter_context *context);
void gx4000_io_counter_crtc_select(gx4000_io_counter *counter, uint8_t value,
                                   const gx4000_io_counter_context *context);
void gx4000_io_counter_crtc_write(gx4000_io_counter *counter, unsigned select,
                                  uint8_t value,
                                  const gx4000_io_counter_context *context);
void gx4000_io_counter_crtc_read(gx4000_io_counter *counter, unsigned source,
                                 const gx4000_io_counter_context *context);
void gx4000_io_counter_ppi_read(gx4000_io_counter *counter, unsigned reg,
                                const gx4000_io_counter_context *context);
void gx4000_io_counter_ppi_write(gx4000_io_counter *counter, unsigned reg,
                                 const gx4000_io_counter_context *context);
void gx4000_io_counter_psg_drive(gx4000_io_counter *counter, unsigned kind,
                                 const gx4000_io_counter_context *context);
void gx4000_io_counter_gate_array(gx4000_io_counter *counter, uint8_t value,
                                  const gx4000_io_counter_context *context);
void gx4000_io_counter_upper_bank(gx4000_io_counter *counter,
                                  const gx4000_io_counter_context *context);
void gx4000_io_counter_asic_read(gx4000_io_counter *counter, uint16_t address,
                                 const gx4000_io_counter_context *context);
void gx4000_io_counter_asic_write(gx4000_io_counter *counter, uint16_t address,
                                  const gx4000_io_counter_context *context);
void gx4000_io_counter_value(gx4000_io_counter *counter, unsigned reg,
                             uint8_t value,
                             const gx4000_io_counter_context *context);
void gx4000_io_counter_ay(gx4000_io_counter *counter, unsigned kind,
                          unsigned index,
                          const gx4000_io_counter_context *context);
void gx4000_io_counter_dma(gx4000_io_counter *counter, unsigned kind,
                           const gx4000_io_counter_context *context);
void gx4000_io_counter_fetch_ring(gx4000_io_counter *counter,
                                  const gx4000_fetch *fetch,
                                  const gx4000_io_counter_context *context);
void gx4000_io_counter_io_ring(gx4000_io_counter *counter, unsigned kind,
                               unsigned key, uint8_t value,
                               const gx4000_io_counter_context *context);
void gx4000_io_counter_report(const gx4000_io_counter *counter, uint64_t ticks,
                              gx4000_io_counter_emit emit, void *emit_context);
void gx4000_io_counter_ring_report(const gx4000_io_counter *counter,
                                   gx4000_io_counter_emit emit,
                                   void *emit_context);

bool gx4000_diagnostic_io_counter_enable(gx4000 *machine);
void gx4000_diagnostic_io_counter_disable(gx4000 *machine);
void gx4000_diagnostic_io_counter_reset(gx4000 *machine);
void gx4000_diagnostic_io_counter_report(const gx4000 *machine,
                                         gx4000_io_counter_emit emit,
                                         void *context);
/* Emit the last-N rings oldest to newest. Emits nothing when the counter is
 * disabled or empty, so a reset machine yields zero ring lines. */
void gx4000_diagnostic_io_counter_ring_report(const gx4000 *machine,
                                              gx4000_io_counter_emit emit,
                                              void *context);

/* The absolute wire offset (including the 24-byte header, so it indexes the
 * whole state buffer) and the total wire size of a named saved-state
 * descriptor. This is the state test's only field-location source, so a patch
 * cannot drift from the serializer's table. Returns false for an unknown name
 * or a NULL out-pointer. */
bool gx4000_diagnostic_state_field(const char *name, size_t *offset, size_t *size);

/* Test-only omission hook: the next save skips the named descriptor, leaving
 * the caller's prefill in that byte range so a silently missing field becomes
 * observable. A NULL name clears the hook; an unknown name is refused and
 * leaves the hook unchanged. Never set in a production path. */
bool gx4000_diagnostic_state_omit(const char *name);
size_t gx4000_diagnostic_state_field_count(void);
/* The descriptor name at index, or NULL past the end. */
const char *gx4000_diagnostic_state_field_name(size_t index);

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
gx4000_diagnostic_state gx4000_diagnostic_snapshot(const gx4000 *machine);
/* The smallest period in 1, 2, 4, 8 or 16 that the last 2p PC-ring addresses
 * repeat, or 0 when none does. Requires the counter enabled. */
unsigned gx4000_diagnostic_loop_period(const gx4000 *machine);

#endif
