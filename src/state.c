#include "geeks4k/gx4000.h"

#include "cpr.h"
#include "machine.h"

#include <stdlib.h>
#include <string.h>

/* One saved state is the fixed envelope below followed by a field-wise,
 * big-endian payload. The live gx4000_hardware struct is never copied as the
 * state: pointers, padding and the cartridge bytes stay off the wire. */
enum {
    STATE_MAGIC_BYTES = 8,
    STATE_VERSION_BYTES = 4,
    STATE_PAYLOAD_SIZE_BYTES = 4,
    STATE_DIGEST_BYTES = 8,
    STATE_CRC_BYTES = 4,
    STATE_HEADER_BYTES = 24,
    STATE_ENVELOPE_BYTES = 28,
    STATE_FORMAT_VERSION = 1,
    STATE_PAYLOAD_BYTES = GX4000_STATE_SIZE - STATE_ENVELOPE_BYTES
};

_Static_assert(GX4000_STATE_SIZE == STATE_ENVELOPE_BYTES + STATE_PAYLOAD_BYTES,
               "state size is the envelope plus the payload");
_Static_assert(STATE_PAYLOAD_BYTES == 1323648, "payload size pin");

static const char state_magic[STATE_MAGIC_BYTES + 1] = "GX4KSTAT";

static void put_u16be(uint8_t *out, uint16_t value)
{
    out[0] = (uint8_t)(value >> 8);
    out[1] = (uint8_t)value;
}

static void put_u32be(uint8_t *out, uint32_t value)
{
    out[0] = (uint8_t)(value >> 24);
    out[1] = (uint8_t)(value >> 16);
    out[2] = (uint8_t)(value >> 8);
    out[3] = (uint8_t)value;
}

static void put_u64be(uint8_t *out, uint64_t value)
{
    for (unsigned i = 0; i < 8; ++i)
        out[i] = (uint8_t)(value >> (56 - 8 * i));
}

static uint16_t get_u16be(const uint8_t *in)
{
    return (uint16_t)(((uint16_t)in[0] << 8) | in[1]);
}

static uint32_t get_u32be(const uint8_t *in)
{
    return ((uint32_t)in[0] << 24) | ((uint32_t)in[1] << 16) |
           ((uint32_t)in[2] << 8) | in[3];
}

static uint64_t get_u64be(const uint8_t *in)
{
    uint64_t value = 0;
    for (unsigned i = 0; i < 8; ++i)
        value = (value << 8) | in[i];
    return value;
}

/* CRC-32/ISO-HDLC (the zlib/PNG polynomial), reflected, init and final XOR
 * all-ones. Project-owned so the state format has no dependency. */
static uint32_t crc32_ieee(const uint8_t *bytes, size_t size)
{
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < size; ++i) {
        crc ^= bytes[i];
        for (unsigned bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ (0xEDB88320u & ((uint32_t)0 - (crc & 1u)));
    }
    return crc ^ 0xFFFFFFFFu;
}

/* Ordered description of every payload field. The offsets are the wire
 * offsets used by write_payload/read_payload; the bounds are the documented
 * maxima and are checked by validate_fields. The diagnostic field lookup in
 * Plan 02 reads this table so a test never keeps a second name list. */
typedef enum {
    STATE_U8,
    STATE_U16,
    STATE_U32,
    STATE_U64,
    STATE_I32,
    STATE_BYTES
} state_kind;

typedef struct {
    const char *name;
    size_t offset;
    size_t size;
    size_t count;
    size_t stride;
    state_kind kind;
    uint64_t min;
    uint64_t max;
} state_descriptor;

static const state_descriptor state_descriptors[] = {
    /* Z80 decoder state, 55 bytes. hlx is a union alias of hl/ix/iy and is
     * never serialized. */
    {"z80.step", 0, 2, 1, 2, STATE_U16, 0, GX4000_Z80_STEP_MAX},
    {"z80.addr", 2, 2, 1, 2, STATE_U16, 0, 0xffff},
    {"z80.dlatch", 4, 1, 1, 1, STATE_U8, 0, 0xff},
    {"z80.opcode", 5, 1, 1, 1, STATE_U8, 0, 0xff},
    {"z80.hlx_idx", 6, 1, 1, 1, STATE_U8, 0, 2},
    {"z80.prefix_active", 7, 1, 1, 1, STATE_U8, 0, 1},
    {"z80.pins", 8, 8, 1, 8, STATE_U64, 0, UINT64_MAX},
    {"z80.int_bits", 16, 8, 1, 8, STATE_U64, 0, UINT64_MAX},
    {"z80.pc", 24, 2, 1, 2, STATE_U16, 0, 0xffff},
    {"z80.af", 26, 2, 1, 2, STATE_U16, 0, 0xffff},
    {"z80.bc", 28, 2, 1, 2, STATE_U16, 0, 0xffff},
    {"z80.de", 30, 2, 1, 2, STATE_U16, 0, 0xffff},
    {"z80.hl", 32, 2, 1, 2, STATE_U16, 0, 0xffff},
    {"z80.ix", 34, 2, 1, 2, STATE_U16, 0, 0xffff},
    {"z80.iy", 36, 2, 1, 2, STATE_U16, 0, 0xffff},
    {"z80.wz", 38, 2, 1, 2, STATE_U16, 0, 0xffff},
    {"z80.sp", 40, 2, 1, 2, STATE_U16, 0, 0xffff},
    {"z80.ir", 42, 2, 1, 2, STATE_U16, 0, 0xffff},
    {"z80.af2", 44, 2, 1, 2, STATE_U16, 0, 0xffff},
    {"z80.bc2", 46, 2, 1, 2, STATE_U16, 0, 0xffff},
    {"z80.de2", 48, 2, 1, 2, STATE_U16, 0, 0xffff},
    {"z80.hl2", 50, 2, 1, 2, STATE_U16, 0, 0xffff},
    {"z80.im", 52, 1, 1, 1, STATE_U8, 0, 2},
    {"z80.iff1", 53, 1, 1, 1, STATE_U8, 0, 1},
    {"z80.iff2", 54, 1, 1, 1, STATE_U8, 0, 1},

    /* Machine scalars, 254 bytes. */
    {"machine.pins", 55, 8, 1, 8, STATE_U64, 0, UINT64_MAX},
    {"machine.ticks", 63, 8, 1, 8, STATE_U64, 0, UINT64_MAX},
    {"machine.upper_bank", 71, 1, 1, 1, STATE_U8, 0, 31},
    {"machine.lower_rom", 72, 1, 1, 1, STATE_U8, 0, 1},
    {"machine.upper_rom", 73, 1, 1, 1, STATE_U8, 0, 1},
    {"machine.video_mode", 74, 1, 1, 1, STATE_U8, 0, 3},
    {"machine.pen", 75, 1, 1, 1, STATE_U8, 0, 16},
    {"machine.irq_scanlines", 76, 1, 1, 1, STATE_U8, 0, 51},
    {"machine.irq_vsync_delay", 77, 1, 1, 1, STATE_U8, 0, 2},
    {"machine.pad", 78, 1, 2, 1, STATE_U8, 0, 0x3f},
    {"machine.pause", 80, 1, 1, 1, STATE_U8, 0, 1},
    {"machine.fetch_pending", 81, 1, 1, 1, STATE_U8, 0, 1},
    {"machine.pending.tick", 82, 8, 1, 8, STATE_U64, 0, UINT64_MAX},
    {"machine.pending.address", 90, 2, 1, 2, STATE_U16, 0, 0xffff},
    {"machine.pending.opcode", 92, 1, 1, 1, STATE_U8, 0, 0xff},
    {"machine.released.tick", 93, 8, 1, 8, STATE_U64, 0, UINT64_MAX},
    {"machine.released.address", 101, 2, 1, 2, STATE_U16, 0, 0xffff},
    {"machine.released.opcode", 103, 1, 1, 1, STATE_U8, 0, 0xff},
    {"machine.fetched", 104, 1, 1, 1, STATE_U8, 0, GX4000_TRACE_LENGTH},
    {"machine.trace", 105, 176, 16, 11, STATE_BYTES, 0, 0},
    {"machine.raster_irq", 281, 28, 1, 28, STATE_BYTES, 0, 0},

    /* RAM, 65,536 bytes. */
    {"ram", 309, 65536, 1, 65536, STATE_BYTES, 0, 0},

    /* ASIC, 4,288 bytes. */
    {"asic.sprite", 65845, 80, 16, 5, STATE_BYTES, 0, 0},
    {"asic.tiles", 65925, 4096, 4096, 1, STATE_BYTES, 0, 15},
    {"asic.ink", 70021, 64, 32, 2, STATE_U16, 0, 0x0fff},
    {"asic.lock_progress", 70085, 1, 1, 1, STATE_U8, 0, 15},
    {"asic.unlocked", 70086, 1, 1, 1, STATE_U8, 0, 1},
    {"asic.rmr2", 70087, 1, 1, 1, STATE_U8, 0, 31},
    {"asic.pri", 70088, 1, 1, 1, STATE_U8, 0, 0xff},
    {"asic.split_line", 70089, 1, 1, 1, STATE_U8, 0, 0xff},
    {"asic.split_address", 70090, 2, 1, 2, STATE_U16, 0, 0x3fff},
    {"asic.sscr", 70092, 1, 1, 1, STATE_U8, 0, 0xff},
    {"asic.ivr", 70093, 1, 1, 1, STATE_U8, 0, 0xff},
    {"asic.raster_pending", 70094, 1, 1, 1, STATE_U8, 0, 1},
    {"asic.raster_acknowledged", 70095, 1, 1, 1, STATE_U8, 0, 1},
    {"asic.dma", 70096, 33, 3, 11, STATE_BYTES, 0, 0},
    {"asic.dma_delay", 70129, 1, 1, 1, STATE_U8, 0, 8},
    {"asic.dma_enabled", 70130, 1, 1, 1, STATE_U8, 0, 7},
    {"asic.dma_pending", 70131, 1, 1, 1, STATE_U8, 0, 7},
    {"asic.dma_irq", 70132, 1, 1, 1, STATE_U8, 0, 0x70},

    /* CRTC scalars, 88 bytes. */
    {"crtc.reg", 70133, 18, 18, 1, STATE_BYTES, 0, 0xff},
    {"crtc.select", 70151, 1, 1, 1, STATE_U8, 0, 31},
    {"crtc.column", 70152, 2, 1, 2, STATE_U16, 0, 0xffff},
    {"crtc.line", 70154, 2, 1, 2, STATE_U16, 0, 4126},
    {"crtc.vsync", 70156, 1, 1, 1, STATE_U8, 0, 1},
    {"crtc.vsync_count", 70157, 1, 1, 1, STATE_U8, 0, 15},
    {"crtc.hsync_remaining", 70158, 1, 1, 1, STATE_U8, 0, 16},
    {"crtc.start", 70159, 2, 1, 2, STATE_U16, 0, 0x3fff},
    {"crtc.start_row", 70161, 2, 1, 2, STATE_U16, 0, 4126},
    {"crtc.next_split_address", 70163, 2, 1, 2, STATE_U16, 0, 0x3fff},
    {"crtc.split_pending", 70165, 1, 1, 1, STATE_U8, 0, 1},
    {"crtc.hscroll", 70166, 1, 1, 1, STATE_U8, 0, 15},
    {"crtc.carry", 70167, 16, 16, 1, STATE_BYTES, 0, 16},
    {"crtc.front", 70183, 1, 1, 1, STATE_U8, 0, 1},
    {"crtc.frame_number", 70184, 8, 1, 8, STATE_U64, 0, UINT64_MAX},
    {"crtc.frame_start", 70192, 8, 1, 8, STATE_U64, 0, UINT64_MAX},
    {"crtc.armed", 70200, 1, 1, 1, STATE_U8, 0, 1},
    {"crtc.retraced", 70201, 1, 1, 1, STATE_U8, 0, 1},
    {"crtc.beam_character", 70202, 2, 1, 2, STATE_U16, 0, 1024},
    {"crtc.beam_row", 70204, 4, 1, 4, STATE_U32, 0, UINT32_MAX},
    {"crtc.vsync_lines", 70208, 1, 1, 1, STATE_U8, 0, 4},
    {"crtc.vsync_rows", 70209, 4, 1, 4, STATE_U32, 0, UINT32_MAX},
    {"crtc.retrace_tick", 70213, 8, 1, 8, STATE_U64, 0, UINT64_MAX},

    /* Both picture buffers, 626,688 bytes each. */
    {"crtc.pixels0", 70221, 626688, 1, 626688, STATE_BYTES, 0, 0},
    {"crtc.pixels1", 696909, 626688, 1, 626688, STATE_BYTES, 0, 0},

    /* PSG, 48 bytes. mix and mix_stale are re-derived and stay off the wire. */
    {"psg.reg", 1323597, 16, 16, 1, STATE_BYTES, 0, 0xff},
    {"psg.selected", 1323613, 1, 1, 1, STATE_U8, 0, 15},
    {"psg.tone_counter", 1323614, 6, 3, 2, STATE_U16, 0, 4095},
    {"psg.tone_high", 1323620, 3, 3, 1, STATE_BYTES, 0, 1},
    {"psg.noise_lfsr", 1323623, 4, 1, 4, STATE_U32, 1, 0x1ffff},
    {"psg.noise_counter", 1323627, 1, 1, 1, STATE_U8, 0, 31},
    {"psg.noise_prescale", 1323628, 1, 1, 1, STATE_U8, 0, 1},
    {"psg.envelope_counter", 1323629, 4, 1, 4, STATE_U32, 0, 131070},
    {"psg.envelope_step", 1323633, 1, 1, 1, STATE_U8, 0, 15},
    {"psg.envelope_attack", 1323634, 1, 1, 1, STATE_U8, 0, 15},
    {"psg.envelope_holding", 1323635, 1, 1, 1, STATE_U8, 0, 1},
    {"psg.sample_phase", 1323636, 4, 1, 4, STATE_U32, 0, GX4000_TICK_RATE - 1},
    {"psg.mix_sum", 1323640, 4, 1, 4, STATE_I32, 0, UINT64_MAX},
    {"psg.interval_ticks", 1323644, 1, 1, 1, STATE_U8, 0, 84},

    /* PPI, 3 bytes. */
    {"ppi.a", 1323645, 1, 1, 1, STATE_U8, 0, 0xff},
    {"ppi.c", 1323646, 1, 1, 1, STATE_U8, 0, 0xff},
    {"ppi.control", 1323647, 1, 1, 1, STATE_U8, 0, 0xff}
};

/* The table is the payload's single source of truth; Plan 02 reads it for the
 * diagnostic field lookup. The assertion keeps a truncating edit visible. */
#define STATE_DESCRIPTOR_COUNT \
    (sizeof(state_descriptors) / sizeof(state_descriptors[0]))

_Static_assert(STATE_DESCRIPTOR_COUNT > 0, "state descriptor table is populated");

/* The payload ends at the farthest descriptor end. gx4000_state_size() reads
 * this so the table, not a second hand-maintained total, defines the size. */
static size_t state_payload_bytes(void)
{
    size_t end = 0;
    for (size_t i = 0; i < STATE_DESCRIPTOR_COUNT; ++i) {
        const size_t item = state_descriptors[i].offset + state_descriptors[i].size;
        if (item > end)
            end = item;
    }
    return end;
}

static const state_descriptor *find_state_descriptor(const char *name)
{
    for (size_t i = 0; i < STATE_DESCRIPTOR_COUNT; ++i)
        if (strcmp(state_descriptors[i].name, name) == 0)
            return &state_descriptors[i];
    return NULL;
}

/* The test-only omission hook. It is one static pointer; a save pays one null
 * check to resolve the offset, and the descriptor writes only compare that
 * offset while the hook is set. It is never set in a production path. */
static const char *state_omit_name;

/* The payload-relative offset of the omitted descriptor, or SIZE_MAX when no
 * hook is set. The lookup runs once per save, only while the hook is set. */
static size_t state_omit_offset(void)
{
    if (state_omit_name == NULL)
        return SIZE_MAX;
    const state_descriptor *field = find_state_descriptor(state_omit_name);
    return field == NULL ? SIZE_MAX : field->offset;
}

bool gx4000_diagnostic_state_omit(const char *name)
{
    if (name != NULL && find_state_descriptor(name) == NULL)
        return false;
    state_omit_name = name;
    return true;
}

size_t gx4000_diagnostic_state_field_count(void)
{
    return STATE_DESCRIPTOR_COUNT;
}

const char *gx4000_diagnostic_state_field_name(size_t index)
{
    return index < STATE_DESCRIPTOR_COUNT ? state_descriptors[index].name : NULL;
}

bool gx4000_diagnostic_state_field(const char *name, size_t *offset, size_t *size)
{
    if (name == NULL || offset == NULL || size == NULL)
        return false;
    const state_descriptor *field = find_state_descriptor(name);
    if (field == NULL)
        return false;
    /* The table holds payload-relative offsets; the caller patches the whole
     * state buffer, so add the envelope. */
    *offset = STATE_HEADER_BYTES + field->offset;
    *size = field->size;
    return true;
}

/* Write one fetch entry, zeroing the tail beyond the live trace so a stale
 * fetch cannot leak into the state. */
static void write_fetch(uint8_t *out, size_t *at, const gx4000_fetch *fetch)
{
    put_u64be(out + *at, fetch->tick);
    put_u16be(out + *at + 8, fetch->address);
    out[*at + 10] = fetch->opcode;
    *at += 11;
}

static void read_fetch(const uint8_t *in, size_t *at, gx4000_fetch *fetch)
{
    fetch->tick = get_u64be(in + *at);
    fetch->address = get_u16be(in + *at + 8);
    fetch->opcode = in[*at + 10];
    *at += 11;
}

/* The payload order is fixed: Z80, machine scalars, RAM, ASIC, CRTC scalars,
 * pixels[0], pixels[1], PSG, PPI. omit_offset is the payload-relative offset of
 * the one descriptor the test-only omission hook names, or SIZE_MAX. The guard
 * is one integer comparison per descriptor, so a save without the hook costs no
 * per-descriptor name comparison. */
static void write_payload(const gx4000 *machine, uint8_t *out,
                          size_t omit_offset)
{
    const gx4000_hardware *hw = &machine->hw;
    const z80_t *cpu = &hw->cpu;
    const gx4000_asic *asic = &hw->asic;
    const gx4000_crtc *crtc = &hw->crtc;
    const gx4000_psg *psg = &hw->psg;
    size_t at = 0;

    if (omit_offset != at)
        put_u16be(out + at, cpu->step);
    at += 2;
    if (omit_offset != at)
        put_u16be(out + at, cpu->addr);
    at += 2;
    if (omit_offset != at)
        out[at] = cpu->dlatch;
    at += 1;
    if (omit_offset != at)
        out[at] = cpu->opcode;
    at += 1;
    if (omit_offset != at)
        out[at] = cpu->hlx_idx;
    at += 1;
    if (omit_offset != at)
        out[at] = cpu->prefix_active ? 1 : 0;
    at += 1;
    if (omit_offset != at)
        put_u64be(out + at, cpu->pins);
    at += 8;
    if (omit_offset != at)
        put_u64be(out + at, cpu->int_bits);
    at += 8;
    if (omit_offset != at)
        put_u16be(out + at, cpu->pc);
    at += 2;
    if (omit_offset != at)
        put_u16be(out + at, cpu->af);
    at += 2;
    if (omit_offset != at)
        put_u16be(out + at, cpu->bc);
    at += 2;
    if (omit_offset != at)
        put_u16be(out + at, cpu->de);
    at += 2;
    if (omit_offset != at)
        put_u16be(out + at, cpu->hl);
    at += 2;
    if (omit_offset != at)
        put_u16be(out + at, cpu->ix);
    at += 2;
    if (omit_offset != at)
        put_u16be(out + at, cpu->iy);
    at += 2;
    if (omit_offset != at)
        put_u16be(out + at, cpu->wz);
    at += 2;
    if (omit_offset != at)
        put_u16be(out + at, cpu->sp);
    at += 2;
    if (omit_offset != at)
        put_u16be(out + at, cpu->ir);
    at += 2;
    if (omit_offset != at)
        put_u16be(out + at, cpu->af2);
    at += 2;
    if (omit_offset != at)
        put_u16be(out + at, cpu->bc2);
    at += 2;
    if (omit_offset != at)
        put_u16be(out + at, cpu->de2);
    at += 2;
    if (omit_offset != at)
        put_u16be(out + at, cpu->hl2);
    at += 2;
    if (omit_offset != at)
        out[at] = cpu->im;
    at += 1;
    if (omit_offset != at)
        out[at] = cpu->iff1 ? 1 : 0;
    at += 1;
    if (omit_offset != at)
        out[at] = cpu->iff2 ? 1 : 0;
    at += 1;

    if (omit_offset != at)
        put_u64be(out + at, hw->pins);
    at += 8;
    if (omit_offset != at)
        put_u64be(out + at, hw->ticks);
    at += 8;
    if (omit_offset != at)
        out[at] = hw->upper_bank;
    at += 1;
    if (omit_offset != at)
        out[at] = hw->lower_rom ? 1 : 0;
    at += 1;
    if (omit_offset != at)
        out[at] = hw->upper_rom ? 1 : 0;
    at += 1;
    if (omit_offset != at)
        out[at] = hw->video_mode;
    at += 1;
    if (omit_offset != at)
        out[at] = hw->pen;
    at += 1;
    if (omit_offset != at)
        out[at] = (uint8_t)hw->irq_scanlines;
    at += 1;
    if (omit_offset != at)
        out[at] = (uint8_t)hw->irq_vsync_delay;
    at += 1;
    if (omit_offset != at) {
        out[at] = hw->pad[0];
        out[at + 1] = hw->pad[1];
    }
    at += 2;
    if (omit_offset != at)
        out[at] = hw->pause ? 1 : 0;
    at += 1;
    if (omit_offset != at)
        out[at] = hw->fetch_pending ? 1 : 0;
    at += 1;
    if (omit_offset != at)
        put_u64be(out + at, hw->pending.tick);
    at += 8;
    if (omit_offset != at)
        put_u16be(out + at, hw->pending.address);
    at += 2;
    if (omit_offset != at)
        out[at] = hw->pending.opcode;
    at += 1;
    if (omit_offset != at)
        put_u64be(out + at, hw->released.tick);
    at += 8;
    if (omit_offset != at)
        put_u16be(out + at, hw->released.address);
    at += 2;
    if (omit_offset != at)
        out[at] = hw->released.opcode;
    at += 1;
    if (omit_offset != at)
        out[at] = (uint8_t)hw->fetched;
    at += 1;
    if (omit_offset != at) {
        for (size_t i = 0; i < GX4000_TRACE_LENGTH; ++i) {
            if (i < hw->fetched)
                write_fetch(out, &at, &hw->trace[i]);
            else {
                const gx4000_fetch zero = {0, 0, 0};
                write_fetch(out, &at, &zero);
            }
        }
    } else {
        at += (size_t)GX4000_TRACE_LENGTH * 11;
    }
    if (omit_offset != at) {
        put_u64be(out + at, hw->raster_irq.frame_start);
        at += 8;
        put_u64be(out + at, hw->raster_irq.asserted);
        at += 8;
        put_u64be(out + at, hw->raster_irq.acknowledged);
        at += 8;
        put_u16be(out + at, (uint16_t)hw->raster_irq.line);
        at += 2;
        put_u16be(out + at, (uint16_t)hw->raster_irq.character);
        at += 2;
    } else {
        at += 28;
    }

    if (omit_offset != at)
        memcpy(out + at, hw->ram, sizeof(hw->ram));
    at += sizeof(hw->ram);

    if (omit_offset != at) {
        for (unsigned i = 0; i < GX4000_SPRITE_COUNT; ++i) {
            put_u16be(out + at, asic->sprite[i].x);
            at += 2;
            put_u16be(out + at, asic->sprite[i].y);
            at += 2;
            out[at++] = asic->sprite[i].magnification;
        }
    } else {
        at += GX4000_SPRITE_COUNT * 5;
    }
    if (omit_offset != at)
        memcpy(out + at, asic->tiles, sizeof(asic->tiles));
    at += sizeof(asic->tiles);
    if (omit_offset != at) {
        for (unsigned i = 0; i < 32; ++i) {
            put_u16be(out + at, asic->ink[i]);
            at += 2;
        }
    } else {
        at += 32 * 2;
    }
    if (omit_offset != at)
        out[at] = asic->lock_progress;
    at += 1;
    if (omit_offset != at)
        out[at] = asic->unlocked ? 1 : 0;
    at += 1;
    if (omit_offset != at)
        out[at] = asic->rmr2;
    at += 1;
    if (omit_offset != at)
        out[at] = asic->pri;
    at += 1;
    if (omit_offset != at)
        out[at] = asic->split_line;
    at += 1;
    if (omit_offset != at)
        put_u16be(out + at, asic->split_address);
    at += 2;
    if (omit_offset != at)
        out[at] = asic->sscr;
    at += 1;
    if (omit_offset != at)
        out[at] = asic->ivr;
    at += 1;
    if (omit_offset != at)
        out[at] = asic->raster_pending ? 1 : 0;
    at += 1;
    if (omit_offset != at)
        out[at] = asic->raster_acknowledged ? 1 : 0;
    at += 1;
    if (omit_offset != at) {
        for (unsigned i = 0; i < GX4000_DMA_CHANNELS; ++i) {
            put_u16be(out + at, asic->dma[i].address);
            at += 2;
            put_u16be(out + at, asic->dma[i].loop_address);
            at += 2;
            put_u16be(out + at, asic->dma[i].loops);
            at += 2;
            put_u16be(out + at, asic->dma[i].pause);
            at += 2;
            out[at++] = asic->dma[i].prescaler;
            out[at++] = asic->dma[i].prescaler_count;
            out[at++] = asic->dma[i].prescaler_written ? 1 : 0;
        }
    } else {
        at += GX4000_DMA_CHANNELS * 11;
    }
    if (omit_offset != at)
        out[at] = (uint8_t)asic->dma_delay;
    at += 1;
    if (omit_offset != at)
        out[at] = asic->dma_enabled;
    at += 1;
    if (omit_offset != at)
        out[at] = asic->dma_pending;
    at += 1;
    if (omit_offset != at)
        out[at] = asic->dma_irq;
    at += 1;

    if (omit_offset != at)
        memcpy(out + at, crtc->reg, sizeof(crtc->reg));
    at += sizeof(crtc->reg);
    if (omit_offset != at)
        out[at] = (uint8_t)crtc->select;
    at += 1;
    if (omit_offset != at)
        put_u16be(out + at, (uint16_t)crtc->column);
    at += 2;
    if (omit_offset != at)
        put_u16be(out + at, (uint16_t)crtc->line);
    at += 2;
    if (omit_offset != at)
        out[at] = crtc->vsync ? 1 : 0;
    at += 1;
    if (omit_offset != at)
        out[at] = (uint8_t)crtc->vsync_count;
    at += 1;
    if (omit_offset != at)
        out[at] = (uint8_t)crtc->hsync_remaining;
    at += 1;
    if (omit_offset != at)
        put_u16be(out + at, (uint16_t)crtc->start);
    at += 2;
    if (omit_offset != at)
        put_u16be(out + at, (uint16_t)crtc->start_row);
    at += 2;
    if (omit_offset != at)
        put_u16be(out + at, crtc->next_split_address);
    at += 2;
    if (omit_offset != at)
        out[at] = crtc->split_pending ? 1 : 0;
    at += 1;
    if (omit_offset != at)
        out[at] = crtc->hscroll;
    at += 1;
    if (omit_offset != at)
        memcpy(out + at, crtc->carry, sizeof(crtc->carry));
    at += sizeof(crtc->carry);
    if (omit_offset != at)
        out[at] = (uint8_t)crtc->front;
    at += 1;
    if (omit_offset != at)
        put_u64be(out + at, crtc->frame_number);
    at += 8;
    if (omit_offset != at)
        put_u64be(out + at, crtc->frame_start);
    at += 8;
    if (omit_offset != at)
        out[at] = crtc->armed ? 1 : 0;
    at += 1;
    if (omit_offset != at)
        out[at] = crtc->retraced ? 1 : 0;
    at += 1;
    if (omit_offset != at)
        put_u16be(out + at, (uint16_t)crtc->beam_character);
    at += 2;
    if (omit_offset != at)
        put_u32be(out + at, (uint32_t)crtc->beam_row);
    at += 4;
    if (omit_offset != at)
        out[at] = (uint8_t)crtc->vsync_lines;
    at += 1;
    if (omit_offset != at)
        put_u32be(out + at, (uint32_t)crtc->vsync_rows);
    at += 4;
    if (omit_offset != at)
        put_u64be(out + at, crtc->retrace_tick);
    at += 8;

    if (omit_offset != at)
        memcpy(out + at, crtc->pixels[0], GX4000_FRAME_BYTES);
    at += GX4000_FRAME_BYTES;
    if (omit_offset != at)
        memcpy(out + at, crtc->pixels[1], GX4000_FRAME_BYTES);
    at += GX4000_FRAME_BYTES;

    if (omit_offset != at)
        memcpy(out + at, psg->reg, sizeof(psg->reg));
    at += sizeof(psg->reg);
    if (omit_offset != at)
        out[at] = psg->selected;
    at += 1;
    if (omit_offset != at) {
        for (unsigned i = 0; i < 3; ++i) {
            put_u16be(out + at, psg->tone_counter[i]);
            at += 2;
        }
    } else {
        at += 3 * 2;
    }
    if (omit_offset != at) {
        for (unsigned i = 0; i < 3; ++i)
            out[at++] = psg->tone_high[i] ? 1 : 0;
    } else {
        at += 3;
    }
    if (omit_offset != at)
        put_u32be(out + at, psg->noise_lfsr);
    at += 4;
    if (omit_offset != at)
        out[at] = psg->noise_counter;
    at += 1;
    if (omit_offset != at)
        out[at] = psg->noise_prescale ? 1 : 0;
    at += 1;
    if (omit_offset != at)
        put_u32be(out + at, psg->envelope_counter);
    at += 4;
    if (omit_offset != at)
        out[at] = psg->envelope_step;
    at += 1;
    if (omit_offset != at)
        out[at] = psg->envelope_attack;
    at += 1;
    if (omit_offset != at)
        out[at] = psg->envelope_holding ? 1 : 0;
    at += 1;
    if (omit_offset != at)
        put_u32be(out + at, psg->sample_phase);
    at += 4;
    if (omit_offset != at)
        put_u32be(out + at, (uint32_t)psg->mix_sum);
    at += 4;
    if (omit_offset != at)
        out[at] = (uint8_t)psg->interval_ticks;
    at += 1;

    if (omit_offset != at)
        out[at] = hw->ppi.a;
    at += 1;
    if (omit_offset != at)
        out[at] = hw->ppi.c;
    at += 1;
    if (omit_offset != at)
        out[at] = hw->ppi.control;
    at += 1;

    (void)at;
}

static void read_payload(const uint8_t *in, gx4000_hardware *hw)
{
    z80_t *cpu = &hw->cpu;
    gx4000_asic *asic = &hw->asic;
    gx4000_crtc *crtc = &hw->crtc;
    gx4000_psg *psg = &hw->psg;
    size_t at = 0;

    cpu->step = get_u16be(in + at);
    at += 2;
    cpu->addr = get_u16be(in + at);
    at += 2;
    cpu->dlatch = in[at++];
    cpu->opcode = in[at++];
    cpu->hlx_idx = in[at++];
    cpu->prefix_active = in[at++] != 0;
    cpu->pins = get_u64be(in + at);
    at += 8;
    cpu->int_bits = get_u64be(in + at);
    at += 8;
    cpu->pc = get_u16be(in + at);
    at += 2;
    cpu->af = get_u16be(in + at);
    at += 2;
    cpu->bc = get_u16be(in + at);
    at += 2;
    cpu->de = get_u16be(in + at);
    at += 2;
    cpu->hl = get_u16be(in + at);
    at += 2;
    cpu->ix = get_u16be(in + at);
    at += 2;
    cpu->iy = get_u16be(in + at);
    at += 2;
    cpu->wz = get_u16be(in + at);
    at += 2;
    cpu->sp = get_u16be(in + at);
    at += 2;
    cpu->ir = get_u16be(in + at);
    at += 2;
    cpu->af2 = get_u16be(in + at);
    at += 2;
    cpu->bc2 = get_u16be(in + at);
    at += 2;
    cpu->de2 = get_u16be(in + at);
    at += 2;
    cpu->hl2 = get_u16be(in + at);
    at += 2;
    cpu->im = in[at++];
    cpu->iff1 = in[at++] != 0;
    cpu->iff2 = in[at++] != 0;

    hw->pins = get_u64be(in + at);
    at += 8;
    hw->ticks = get_u64be(in + at);
    at += 8;
    hw->upper_bank = in[at++];
    hw->lower_rom = in[at++] != 0;
    hw->upper_rom = in[at++] != 0;
    hw->video_mode = in[at++];
    hw->pen = in[at++];
    hw->irq_scanlines = in[at++];
    hw->irq_vsync_delay = in[at++];
    hw->pad[0] = in[at++];
    hw->pad[1] = in[at++];
    hw->pause = in[at++] != 0;
    hw->fetch_pending = in[at++] != 0;
    read_fetch(in, &at, &hw->pending);
    read_fetch(in, &at, &hw->released);
    hw->fetched = in[at++];
    for (size_t i = 0; i < GX4000_TRACE_LENGTH; ++i)
        read_fetch(in, &at, &hw->trace[i]);
    hw->raster_irq.frame_start = get_u64be(in + at);
    at += 8;
    hw->raster_irq.asserted = get_u64be(in + at);
    at += 8;
    hw->raster_irq.acknowledged = get_u64be(in + at);
    at += 8;
    hw->raster_irq.line = get_u16be(in + at);
    at += 2;
    hw->raster_irq.character = get_u16be(in + at);
    at += 2;

    memcpy(hw->ram, in + at, sizeof(hw->ram));
    at += sizeof(hw->ram);

    for (unsigned i = 0; i < GX4000_SPRITE_COUNT; ++i) {
        asic->sprite[i].x = get_u16be(in + at);
        at += 2;
        asic->sprite[i].y = get_u16be(in + at);
        at += 2;
        asic->sprite[i].magnification = in[at++];
    }
    memcpy(asic->tiles, in + at, sizeof(asic->tiles));
    at += sizeof(asic->tiles);
    for (unsigned i = 0; i < 32; ++i) {
        asic->ink[i] = get_u16be(in + at);
        at += 2;
    }
    asic->lock_progress = in[at++];
    asic->unlocked = in[at++] != 0;
    asic->rmr2 = in[at++];
    asic->pri = in[at++];
    asic->split_line = in[at++];
    asic->split_address = get_u16be(in + at);
    at += 2;
    asic->sscr = in[at++];
    asic->ivr = in[at++];
    asic->raster_pending = in[at++] != 0;
    asic->raster_acknowledged = in[at++] != 0;
    for (unsigned i = 0; i < GX4000_DMA_CHANNELS; ++i) {
        asic->dma[i].address = get_u16be(in + at);
        at += 2;
        asic->dma[i].loop_address = get_u16be(in + at);
        at += 2;
        asic->dma[i].loops = get_u16be(in + at);
        at += 2;
        asic->dma[i].pause = get_u16be(in + at);
        at += 2;
        asic->dma[i].prescaler = in[at++];
        asic->dma[i].prescaler_count = in[at++];
        asic->dma[i].prescaler_written = in[at++] != 0;
    }
    asic->dma_delay = in[at++];
    asic->dma_enabled = in[at++];
    asic->dma_pending = in[at++];
    asic->dma_irq = in[at++];

    memcpy(crtc->reg, in + at, sizeof(crtc->reg));
    at += sizeof(crtc->reg);
    crtc->select = in[at++];
    crtc->column = get_u16be(in + at);
    at += 2;
    crtc->line = get_u16be(in + at);
    at += 2;
    crtc->vsync = in[at++] != 0;
    crtc->vsync_count = in[at++];
    crtc->hsync_remaining = in[at++];
    crtc->start = get_u16be(in + at);
    at += 2;
    crtc->start_row = get_u16be(in + at);
    at += 2;
    crtc->next_split_address = get_u16be(in + at);
    at += 2;
    crtc->split_pending = in[at++] != 0;
    crtc->hscroll = in[at++];
    memcpy(crtc->carry, in + at, sizeof(crtc->carry));
    at += sizeof(crtc->carry);
    crtc->front = in[at++];
    crtc->frame_number = get_u64be(in + at);
    at += 8;
    crtc->frame_start = get_u64be(in + at);
    at += 8;
    crtc->armed = in[at++] != 0;
    crtc->retraced = in[at++] != 0;
    crtc->beam_character = get_u16be(in + at);
    at += 2;
    crtc->beam_row = get_u32be(in + at);
    at += 4;
    crtc->vsync_lines = in[at++];
    crtc->vsync_rows = get_u32be(in + at);
    at += 4;
    crtc->retrace_tick = get_u64be(in + at);
    at += 8;

    memcpy(crtc->pixels[0], in + at, GX4000_FRAME_BYTES);
    at += GX4000_FRAME_BYTES;
    memcpy(crtc->pixels[1], in + at, GX4000_FRAME_BYTES);
    at += GX4000_FRAME_BYTES;

    memcpy(psg->reg, in + at, sizeof(psg->reg));
    at += sizeof(psg->reg);
    psg->selected = in[at++];
    for (unsigned i = 0; i < 3; ++i) {
        psg->tone_counter[i] = get_u16be(in + at);
        at += 2;
    }
    for (unsigned i = 0; i < 3; ++i)
        psg->tone_high[i] = in[at++] != 0;
    psg->noise_lfsr = get_u32be(in + at);
    at += 4;
    psg->noise_counter = in[at++];
    psg->noise_prescale = in[at++] != 0;
    psg->envelope_counter = get_u32be(in + at);
    at += 4;
    psg->envelope_step = in[at++];
    psg->envelope_attack = in[at++];
    psg->envelope_holding = in[at++] != 0;
    psg->sample_phase = get_u32be(in + at);
    at += 4;
    psg->mix_sum = (int32_t)get_u32be(in + at);
    at += 4;
    psg->interval_ticks = in[at++];

    hw->ppi.a = in[at++];
    hw->ppi.c = in[at++];
    hw->ppi.control = in[at++];

    (void)at;
}

/* Every bounded field from the roadmap table, checked against the scratch
 * after read_payload. A violation is refused, never clamped: an out-of-range
 * index would reach an out-of-bounds access in a later machine call. */
static gx4000_status validate_fields(const gx4000_hardware *hw)
{
    const uint64_t ticks = hw->ticks;

    /* Memory-safety bounds: a missed check is an out-of-bounds access. */
    if (hw->cpu.step > GX4000_Z80_STEP_MAX || hw->cpu.hlx_idx > 2 ||
        hw->cpu.im > 2 ||
        (hw->cpu.int_bits & ~(Z80_INT | Z80_NMI)) != 0)
        return GX4000_STATE_FIELD;
    if (hw->upper_bank > 31 || hw->pen > 16 ||
        hw->fetched > GX4000_TRACE_LENGTH)
        return GX4000_STATE_FIELD;
    for (unsigned i = 0; i < 4096; ++i)
        if (hw->asic.tiles[i] > 15)
            return GX4000_STATE_FIELD;
    for (unsigned i = 0; i < GX4000_SPRITE_COUNT; ++i)
        if (hw->asic.sprite[i].magnification > 15 ||
            hw->asic.sprite[i].x > 0x3ff || hw->asic.sprite[i].y > 0x1ff)
            return GX4000_STATE_FIELD;
    for (unsigned i = 0; i < 32; ++i)
        if (hw->asic.ink[i] > 0x0fff)
            return GX4000_STATE_FIELD;
    for (unsigned i = 0; i < GX4000_DMA_CHANNELS; ++i) {
        if ((hw->asic.dma[i].address & 1u) != 0 ||
            hw->asic.dma[i].address > 0xfffe ||
            (hw->asic.dma[i].loop_address & 1u) != 0 ||
            hw->asic.dma[i].loop_address > 0xfffe ||
            hw->asic.dma[i].loops > 0x0fff ||
            hw->asic.dma[i].pause > 0x0fff)
            return GX4000_STATE_FIELD;
    }
    if (hw->crtc.front > 1 || hw->crtc.hscroll > 15 || hw->crtc.select > 31 ||
        hw->crtc.line > 4126 || hw->crtc.hsync_remaining > 16 ||
        hw->crtc.beam_character > 1024 || hw->crtc.vsync_lines > 4)
        return GX4000_STATE_FIELD;
    for (unsigned i = 0; i < 16; ++i)
        if (hw->crtc.carry[i] > 16)
            return GX4000_STATE_FIELD;
    if (hw->psg.selected > 15 || hw->psg.envelope_step > 15 ||
        hw->psg.envelope_attack > 15 || hw->psg.noise_counter > 31 ||
        hw->psg.interval_ticks > 84)
        return GX4000_STATE_FIELD;
    for (unsigned i = 0; i < 3; ++i)
        if (hw->psg.tone_counter[i] > 4095)
            return GX4000_STATE_FIELD;
    if (hw->psg.noise_lfsr < 1 || hw->psg.noise_lfsr > 0x1ffff ||
        hw->psg.envelope_counter > 131070 ||
        hw->psg.sample_phase >= (uint32_t)GX4000_TICK_RATE)
        return GX4000_STATE_FIELD;
    if (hw->psg.mix_sum > 1242360 || hw->psg.mix_sum < -1242360)
        return GX4000_STATE_FIELD;

    /* Fidelity and determinism bounds. */
    if (hw->video_mode > 3 || hw->pad[0] > 0x3f || hw->pad[1] > 0x3f)
        return GX4000_STATE_FIELD;
    if (hw->crtc.column > 256 || hw->crtc.vsync_count > 15 ||
        hw->crtc.start > 0x3fff || hw->crtc.start_row > 4126 ||
        hw->crtc.next_split_address > 0x3fff)
        return GX4000_STATE_FIELD;
    if (hw->irq_scanlines > 51 || hw->irq_vsync_delay > 2)
        return GX4000_STATE_FIELD;
    if (hw->asic.split_address > 0x3fff || hw->asic.lock_progress > 15 ||
        hw->asic.rmr2 > 31 || hw->asic.dma_enabled > 7 ||
        hw->asic.dma_pending > 7 || hw->asic.dma_irq > 0x70 ||
        hw->asic.dma_delay > 8)
        return GX4000_STATE_FIELD;

    /* Relational checks: every stored tick is at or before the machine's own
     * free-running tick count, and a pending DMA delay implies a pending
     * channel for the bit scan to find. */
    if (hw->crtc.retrace_tick > ticks || hw->crtc.frame_start > ticks ||
        hw->raster_irq.asserted > ticks ||
        hw->raster_irq.acknowledged > ticks || hw->pending.tick > ticks ||
        hw->released.tick > ticks)
        return GX4000_STATE_FIELD;
    for (unsigned i = 0; i < GX4000_TRACE_LENGTH; ++i)
        if (hw->trace[i].tick > ticks)
            return GX4000_STATE_FIELD;
    if (hw->raster_irq.line > 4126 || hw->raster_irq.character > 255)
        return GX4000_STATE_FIELD;
    if (hw->asic.dma_delay != 0 && hw->asic.dma_pending == 0)
        return GX4000_STATE_FIELD;
    return GX4000_OK;
}

/* Boolean fields are one byte on the wire and must be exactly 0 or 1. The
 * descriptor table marks them by their max of 1; read_payload converts
 * value != 0 afterwards. asic.dma[i].prescaler_written is a boolean inside the
 * DMA blob, so it is checked through the blob's descriptor. */
static gx4000_status validate_boolean_bytes(const uint8_t *bytes)
{
    for (size_t i = 0; i < STATE_DESCRIPTOR_COUNT; ++i) {
        const state_descriptor *field = &state_descriptors[i];
        if (field->max != 1)
            continue;
        const size_t per_element = field->size / field->count;
        for (size_t element = 0; element < field->count; ++element)
            for (size_t byte = 0; byte < per_element; ++byte)
                if (bytes[field->offset + element * field->stride + byte] > 1)
                    return GX4000_STATE_FIELD;
    }
    const state_descriptor *dma = find_state_descriptor("asic.dma");
    if (dma != NULL) {
        for (unsigned i = 0; i < GX4000_DMA_CHANNELS; ++i)
            if (bytes[dma->offset + i * dma->stride + 10] > 1)
                return GX4000_STATE_FIELD;
    }
    return GX4000_OK;
}

/* Validate one untrusted payload into the scratch. The envelope (size, magic,
 * version, payload size, CRC-32 and digest) is checked by gx4000_load_state
 * before this runs; this function handles the fields only. It never mutates the
 * live machine: the raw boolean bytes and every bound are checked before
 * read_payload fills the calloc'd scratch, and the live commit happens only
 * after this returns GX4000_OK. */
static gx4000_status parse_and_validate(const uint8_t *bytes,
                                        gx4000_hardware *scratch)
{
    const gx4000_status raw = validate_boolean_bytes(bytes);
    if (raw != GX4000_OK)
        return raw;
    read_payload(bytes, scratch);
    return validate_fields(scratch);
}

gx4000_status gx4000_save_state(const gx4000 *machine, void *buffer, size_t size)
{
    if (machine == NULL || buffer == NULL || size < (size_t)GX4000_STATE_SIZE)
        return GX4000_STATE_LENGTH;
    if (machine->cart == NULL)
        return GX4000_NO_CARTRIDGE;
    uint8_t *bytes = buffer;
    memcpy(bytes, state_magic, STATE_MAGIC_BYTES);
    put_u32be(bytes + 8, STATE_FORMAT_VERSION);
    put_u32be(bytes + 12, STATE_PAYLOAD_BYTES);
    put_u64be(bytes + 16, machine->cart_digest);
    write_payload(machine, bytes + STATE_HEADER_BYTES, state_omit_offset());
    put_u32be(bytes + STATE_HEADER_BYTES + STATE_PAYLOAD_BYTES,
              crc32_ieee(bytes, STATE_HEADER_BYTES + STATE_PAYLOAD_BYTES));
    return GX4000_OK;
}

gx4000_status gx4000_load_state(gx4000 *machine, const void *buffer, size_t size)
{
    if (machine == NULL || buffer == NULL)
        return GX4000_STATE_LENGTH;
    if (size != (size_t)GX4000_STATE_SIZE)
        return GX4000_STATE_LENGTH;
    if (machine->cart == NULL)
        return GX4000_NO_CARTRIDGE;
    const uint8_t *bytes = buffer;
    if (memcmp(bytes, state_magic, STATE_MAGIC_BYTES) != 0 ||
        get_u32be(bytes + 8) != STATE_FORMAT_VERSION ||
        get_u32be(bytes + 12) != STATE_PAYLOAD_BYTES)
        return GX4000_STATE_FORMAT;
    if (crc32_ieee(bytes, STATE_HEADER_BYTES + STATE_PAYLOAD_BYTES) !=
        get_u32be(bytes + STATE_HEADER_BYTES + STATE_PAYLOAD_BYTES))
        return GX4000_STATE_CHECKSUM;
    if (get_u64be(bytes + 16) != machine->cart_digest)
        return GX4000_STATE_CARTRIDGE;

    /* Validate into a heap scratch; the live machine is not touched until
     * every check passes. The scratch is a fixed size, never attacker-sized. */
    gx4000_hardware *scratch = calloc(1, sizeof(*scratch));
    if (scratch == NULL)
        return GX4000_OUT_OF_MEMORY;
    const gx4000_status status =
        parse_and_validate(bytes + STATE_HEADER_BYTES, scratch);
    if (status != GX4000_OK) {
        free(scratch);
        return status;
    }

    /* Preserve the live diagnostic counter pointer, clear its contents exactly
     * as gx4000_reset does, and mark the cached mix stale. */
    gx4000_io_counter *counter = machine->hw.io_counter;
    machine->hw = *scratch;
    machine->hw.io_counter = counter;
    if (counter != NULL)
        memset(counter, 0, sizeof(*counter));
    machine->hw.psg.mix_stale = true;
    free(scratch);
    return GX4000_OK;
}

size_t gx4000_state_size(void)
{
    return (size_t)STATE_ENVELOPE_BYTES + state_payload_bytes();
}
