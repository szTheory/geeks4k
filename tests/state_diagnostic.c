/* Portable C11: no unistd.h, dlfcn.h, clock_gettime or ssize_t. The save-state
 * size-pin and round-trip oracles. */

#include "diagnostic.h"
#include "fixture.h"
#include "machine.h"

#include <string.h>
#include <time.h>

/* Proves GX4000_STATE_SIZE is a compile-time array bound. */
static uint8_t buffer[GX4000_STATE_SIZE];

enum {
    STATE_MAGIC_BYTES = 8,
    STATE_VERSION_OFFSET = 8,
    STATE_PAYLOAD_SIZE_OFFSET = 12,
    STATE_DIGEST_OFFSET = 16,
    STATE_DIGEST_BYTES = 8,
    STATE_HEADER_BYTES = 24,
    STATE_ENVELOPE_BYTES = 28,
    STATE_CRC_BYTES = 4,
    STATE_FORMAT_VERSION = 1,
    COST_ITERATIONS = 8
};

static uint32_t be32(const uint8_t *bytes)
{
    return ((uint32_t)bytes[0] << 24) | ((uint32_t)bytes[1] << 16) |
           ((uint32_t)bytes[2] << 8) | bytes[3];
}

/* An independent bitwise CRC-32/ISO-HDLC, so a shared bug cannot hide. */
static uint32_t crc32_test(const uint8_t *bytes, size_t size)
{
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < size; ++i) {
        crc ^= bytes[i];
        for (unsigned bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ (0xEDB88320u & ((uint32_t)0 - (crc & 1u)));
    }
    return crc ^ 0xFFFFFFFFu;
}

static void expect_envelope(const uint8_t *state)
{
    CHECK(memcmp(state, "GX4KSTAT", STATE_MAGIC_BYTES) == 0);
    CHECK(be32(state + STATE_VERSION_OFFSET) == STATE_FORMAT_VERSION);
    CHECK(be32(state + STATE_PAYLOAD_SIZE_OFFSET) ==
          (uint32_t)(GX4000_STATE_SIZE - STATE_ENVELOPE_BYTES));
    CHECK(be32(state + GX4000_STATE_SIZE - STATE_CRC_BYTES) ==
          crc32_test(state, GX4000_STATE_SIZE - STATE_CRC_BYTES));
}

static void put_be(uint8_t *out, unsigned width, uint64_t value)
{
    for (unsigned i = 0; i < width; ++i)
        out[width - 1 - i] = (uint8_t)(value >> (8 * i));
}

/* Recompute the trailing CRC with the test-local implementation. */
static void reseal(uint8_t *state)
{
    put_be(state + GX4000_STATE_SIZE - STATE_CRC_BYTES, 4,
           crc32_test(state, GX4000_STATE_SIZE - STATE_CRC_BYTES));
}

/* Patch one wire field and recompute the trailing CRC with the test-local
 * implementation, so a field check is exercised rather than masked by
 * GX4000_STATE_CHECKSUM. The descriptor lookup supplies the field location. */
static void patch_field(uint8_t *state, const char *name, unsigned element,
                        size_t stride, size_t intra, unsigned width,
                        uint64_t value)
{
    size_t offset = 0, size = 0;
    CHECK(gx4000_diagnostic_state_field(name, &offset, &size));
    const size_t at = offset + (size_t)element * stride + intra;
    CHECK(at + width <= (size_t)GX4000_STATE_SIZE - STATE_CRC_BYTES);
    put_be(state + at, width, value);
    reseal(state);
}

static uint64_t read_field(const uint8_t *state, const char *name,
                           unsigned element, size_t stride, size_t intra,
                           unsigned width)
{
    size_t offset = 0, size = 0;
    CHECK(gx4000_diagnostic_state_field(name, &offset, &size));
    const size_t at = offset + (size_t)element * stride + intra;
    CHECK(at + width <= (size_t)GX4000_STATE_SIZE - STATE_CRC_BYTES);
    uint64_t value = 0;
    for (unsigned i = 0; i < width; ++i)
        value = (value << 8) | state[at + i];
    return value;
}

/* The raw machine copy used to prove a refusal touched nothing. The counter
 * pointer is normalised because it is preserved, not part of the state. The
 * caller supplies heap memory: the two picture buffers make this too large for
 * a stack frame on Windows. */
static void snapshot(const gx4000 *machine, gx4000_hardware *out)
{
    *out = machine->hw;
    out->io_counter = NULL;
}

/* A refused load must leave the machine byte-identical: both the serialized
 * state and the raw hardware block are unchanged. */
static void expect_refusal(gx4000 *machine, const uint8_t *state, size_t size,
                           gx4000_status expected)
{
    uint8_t *before = malloc(GX4000_STATE_SIZE);
    uint8_t *after = malloc(GX4000_STATE_SIZE);
    gx4000_hardware *raw_before = malloc(sizeof(*raw_before));
    gx4000_hardware *raw_after = malloc(sizeof(*raw_after));
    CHECK(before != NULL && after != NULL && raw_before != NULL &&
          raw_after != NULL);
    CHECK(gx4000_save_state(machine, before, GX4000_STATE_SIZE) == GX4000_OK);
    snapshot(machine, raw_before);
    CHECK(gx4000_load_state(machine, state, size) == expected);
    CHECK(gx4000_save_state(machine, after, GX4000_STATE_SIZE) == GX4000_OK);
    CHECK(memcmp(before, after, GX4000_STATE_SIZE) == 0);
    snapshot(machine, raw_after);
    CHECK(memcmp(raw_before, raw_after, sizeof(*raw_before)) == 0);
    free(before);
    free(after);
    free(raw_before);
    free(raw_after);
}

static void expect_accepted(gx4000 *machine, const uint8_t *state)
{
    CHECK(gx4000_load_state(machine, state, GX4000_STATE_SIZE) == GX4000_OK);
}

/* A rich, deterministic machine: standard sync, palette, AY registers, a DMA
 * list in RAM and an ASIC mapping. */
static fixture state_fixture(void)
{
    fixture code = {0};
    const uint8_t di = 0xf3;
    append(&code, &di, 1);
    standard_sync(&code);
    crtc_write(&code, 1, 40);
    crtc_write(&code, 6, 25);
    out_byte(&code, 0x7f, 0x4f); /* pen 0 ink 15 */
    out_byte(&code, 0x7f, 0x13); /* select pen 3 */
    out_byte(&code, 0x7f, 0x5a); /* ink 3 */
    ay_write(&code, 0, 0x00);
    ay_write(&code, 1, 0x01);
    ay_write(&code, 7, 0x38);
    ay_write(&code, 8, 0x0f);
    /* The ASIC DMA reads hw->ram directly, so write the list before map_asic. */
    store_byte(&code, 0x4000, 0x0f);
    store_byte(&code, 0x4001, 0x08);
    store_byte(&code, 0x4002, 0x20);
    store_byte(&code, 0x4003, 0x40);
    map_asic(&code);
    store_byte(&code, 0x6c00, 0x00);
    store_byte(&code, 0x6c01, 0x40);
    store_byte(&code, 0x6c0f, 0x01);
    const uint8_t halt = 0x76;
    append(&code, &halt, 1);
    return wrap_cartridge(&code, 0);
}

static void size_pin(void)
{
    const fixture image = state_fixture();
    gx4000 *machine = boot(&image);
    CHECK(gx4000_state_size() == (size_t)GX4000_STATE_SIZE);
    CHECK(gx4000_advance(machine, PAL_FRAME_TICKS));

    CHECK(gx4000_save_state(machine, buffer, GX4000_STATE_SIZE) == GX4000_OK);
    expect_envelope(buffer);

    /* The size is the same before and after a reset and a same-content load. */
    CHECK(gx4000_reset(machine));
    CHECK(gx4000_state_size() == (size_t)GX4000_STATE_SIZE);
    CHECK(gx4000_load(machine, image.bytes, image.size) == GX4000_OK);
    CHECK(gx4000_state_size() == (size_t)GX4000_STATE_SIZE);

    /* A larger buffer is accepted and the byte past the state is untouched. */
    CHECK(gx4000_save_state(machine, buffer, GX4000_STATE_SIZE) == GX4000_OK);
    uint8_t *larger = malloc((size_t)GX4000_STATE_SIZE + 1);
    CHECK(larger != NULL);
    larger[GX4000_STATE_SIZE] = 0xA5;
    CHECK(gx4000_save_state(machine, larger, (size_t)GX4000_STATE_SIZE + 1) ==
          GX4000_OK);
    CHECK(memcmp(larger, buffer, GX4000_STATE_SIZE) == 0);
    CHECK(larger[GX4000_STATE_SIZE] == 0xA5);
    free(larger);

    /* Non-gating CPU-time measurement: repeated save and restore. */
    const clock_t serialize_start = clock();
    for (unsigned i = 0; i < COST_ITERATIONS; ++i)
        CHECK(gx4000_save_state(machine, buffer, GX4000_STATE_SIZE) == GX4000_OK);
    const double serialize_us =
        (double)(clock() - serialize_start) * 1000000.0 /
        ((double)CLOCKS_PER_SEC * COST_ITERATIONS);

    const clock_t restore_start = clock();
    for (unsigned i = 0; i < COST_ITERATIONS; ++i)
        CHECK(gx4000_load_state(machine, buffer, GX4000_STATE_SIZE) == GX4000_OK);
    const double restore_us =
        (double)(clock() - restore_start) * 1000000.0 /
        ((double)CLOCKS_PER_SEC * COST_ITERATIONS);

    printf("STATE-COST bytes=%d serialize_us=%.1f restore_us=%.1f\n",
           GX4000_STATE_SIZE, serialize_us, restore_us);
    gx4000_destroy(machine);
}

static void round_trip(void)
{
    const fixture image = state_fixture();
    gx4000 *machine = boot(&image);
    gx4000_set_input(machine, 0x15, 0x2a, true);
    CHECK(gx4000_advance(machine, 4u * PAL_FRAME_TICKS));

    uint8_t *first = malloc(GX4000_STATE_SIZE);
    uint8_t *second = malloc(GX4000_STATE_SIZE);
    uint8_t *restored = malloc(GX4000_STATE_SIZE);
    CHECK(first != NULL && second != NULL && restored != NULL);

    /* Two saves of the same machine are byte-identical. */
    CHECK(gx4000_save_state(machine, first, GX4000_STATE_SIZE) == GX4000_OK);
    CHECK(gx4000_save_state(machine, second, GX4000_STATE_SIZE) == GX4000_OK);
    CHECK(memcmp(first, second, GX4000_STATE_SIZE) == 0);

    /* A fresh machine with the same cartridge restores and re-serializes to the
     * same bytes. */
    gx4000 *fresh = gx4000_create();
    CHECK(fresh != NULL);
    CHECK(gx4000_load(fresh, image.bytes, image.size) == GX4000_OK);
    CHECK(gx4000_load_state(fresh, first, GX4000_STATE_SIZE) == GX4000_OK);
    CHECK(gx4000_save_state(fresh, restored, GX4000_STATE_SIZE) == GX4000_OK);
    CHECK(memcmp(first, restored, GX4000_STATE_SIZE) == 0);
    gx4000_destroy(fresh);

    /* The diagnostic counter is excluded. Loading preserves the live pointer,
     * clears its contents and marks the cached mix stale. */
    gx4000 *counted = boot(&image);
    CHECK(gx4000_diagnostic_io_counter_enable(counted));
    CHECK(gx4000_advance(counted, 1024));
    gx4000_io_counter *live = counted->hw.io_counter;
    CHECK(live != NULL);
    CHECK(gx4000_save_state(counted, first, GX4000_STATE_SIZE) == GX4000_OK);
    CHECK(gx4000_load_state(counted, first, GX4000_STATE_SIZE) == GX4000_OK);
    CHECK(counted->hw.io_counter == live);
    gx4000_io_counter zeroed = {0};
    CHECK(memcmp(live, &zeroed, sizeof(zeroed)) == 0);
    CHECK(counted->hw.psg.mix_stale);
    gx4000_destroy(counted);

    /* The counter is excluded from the payload: two identical runs, one with
     * the counter enabled and one without, serialize to the same bytes. */
    gx4000 *plain = boot(&image);
    gx4000 *counted2 = boot(&image);
    CHECK(gx4000_diagnostic_io_counter_enable(counted2));
    CHECK(gx4000_advance(plain, 4u * PAL_FRAME_TICKS));
    CHECK(gx4000_advance(counted2, 4u * PAL_FRAME_TICKS));
    CHECK(gx4000_save_state(plain, first, GX4000_STATE_SIZE) == GX4000_OK);
    CHECK(gx4000_save_state(counted2, second, GX4000_STATE_SIZE) == GX4000_OK);
    CHECK(memcmp(first, second, GX4000_STATE_SIZE) == 0);
    gx4000_destroy(plain);
    gx4000_destroy(counted2);

    /* The digest lives outside hw, so a reset cannot change it. */
    CHECK(gx4000_save_state(machine, first, GX4000_STATE_SIZE) == GX4000_OK);
    CHECK(gx4000_reset(machine));
    CHECK(gx4000_save_state(machine, second, GX4000_STATE_SIZE) == GX4000_OK);
    CHECK(memcmp(first + STATE_DIGEST_OFFSET, second + STATE_DIGEST_OFFSET,
                 STATE_DIGEST_BYTES) == 0);

    /* Running well past the 16-entry trace window leaves two saves identical:
     * the trace is frozen and the tail beyond fetched is written as zero. */
    CHECK(gx4000_advance(machine, 4u * PAL_FRAME_TICKS));
    CHECK(gx4000_save_state(machine, first, GX4000_STATE_SIZE) == GX4000_OK);
    CHECK(gx4000_save_state(machine, second, GX4000_STATE_SIZE) == GX4000_OK);
    CHECK(memcmp(first, second, GX4000_STATE_SIZE) == 0);

    free(first);
    free(second);
    free(restored);
    gx4000_destroy(machine);
}

/* Every documented fixed bound: the descriptor name, element, stride, the
 * intra-element byte offset, the wire width, the inclusive maximum, and
 * whether max + 1 is encodable. A u8 field bounded at 0xff has no max + 1, so
 * only "0xff accepted" is asserted for it. The bounds are hard-coded here as
 * the specification; only the field locations come from the descriptor table. */
typedef struct {
    const char *name;
    unsigned element;
    size_t stride;
    size_t intra;
    unsigned width;
    uint64_t max;
    bool plus_one;
} bound_row;

static const bound_row bound_rows[] = {
    {"z80.step", 0, 0, 0, 2, 1708, true},
    {"z80.hlx_idx", 0, 0, 0, 1, 2, true},
    {"z80.im", 0, 0, 0, 1, 2, true},
    {"machine.upper_bank", 0, 0, 0, 1, 31, true},
    {"machine.pen", 0, 0, 0, 1, 16, true},
    {"machine.video_mode", 0, 0, 0, 1, 3, true},
    {"machine.pad", 0, 1, 0, 1, 0x3f, true},
    {"machine.pad", 1, 1, 0, 1, 0x3f, true},
    {"machine.irq_scanlines", 0, 0, 0, 1, 51, true},
    {"machine.irq_vsync_delay", 0, 0, 0, 1, 2, true},
    {"machine.fetched", 0, 0, 0, 1, 16, true},
    {"machine.raster_irq", 0, 28, 24, 2, 4126, true}, /* line */
    {"machine.raster_irq", 0, 28, 26, 2, 255, true},  /* character */
    {"asic.tiles", 0, 1, 0, 1, 15, true},
    {"asic.tiles", 4095, 1, 0, 1, 15, true},
    {"asic.sprite", 0, 5, 0, 2, 0x3ff, true},  /* x */
    {"asic.sprite", 0, 5, 2, 2, 0x1ff, true},  /* y */
    {"asic.sprite", 15, 5, 4, 1, 15, true},    /* magnification */
    {"asic.ink", 0, 2, 0, 2, 0x0fff, true},
    {"asic.ink", 31, 2, 0, 2, 0x0fff, true},
    {"asic.split_address", 0, 0, 0, 2, 0x3fff, true},
    {"asic.lock_progress", 0, 0, 0, 1, 15, true},
    {"asic.rmr2", 0, 0, 0, 1, 31, true},
    {"asic.dma", 0, 11, 0, 2, 0xfffe, true},  /* address */
    {"asic.dma", 2, 11, 2, 2, 0xfffe, true},  /* loop_address */
    {"asic.dma", 0, 11, 4, 2, 0x0fff, true},  /* loops */
    {"asic.dma", 1, 11, 6, 2, 0x0fff, true},  /* pause */
    {"asic.dma", 0, 11, 8, 1, 0xff, false},   /* prescaler: full u8 domain */
    {"asic.dma", 1, 11, 9, 1, 0xff, false},   /* prescaler_count */
    {"asic.dma_enabled", 0, 0, 0, 1, 7, true},
    {"asic.dma_pending", 0, 0, 0, 1, 7, true},
    {"asic.dma_irq", 0, 0, 0, 1, 0x70, true},
    {"crtc.front", 0, 0, 0, 1, 1, true},
    {"crtc.hscroll", 0, 0, 0, 1, 15, true},
    {"crtc.select", 0, 0, 0, 1, 31, true},
    {"crtc.line", 0, 0, 0, 2, 4126, true},
    {"crtc.hsync_remaining", 0, 0, 0, 1, 16, true},
    {"crtc.beam_character", 0, 0, 0, 2, 1024, true},
    {"crtc.vsync_lines", 0, 0, 0, 1, 4, true},
    {"crtc.carry", 0, 1, 0, 1, 16, true},
    {"crtc.carry", 15, 1, 0, 1, 16, true},
    {"crtc.column", 0, 0, 0, 2, 256, true},
    {"crtc.vsync_count", 0, 0, 0, 1, 15, true},
    {"crtc.start", 0, 0, 0, 2, 0x3fff, true},
    {"crtc.start_row", 0, 0, 0, 2, 4126, true},
    {"crtc.next_split_address", 0, 0, 0, 2, 0x3fff, true},
    {"psg.selected", 0, 0, 0, 1, 15, true},
    {"psg.tone_counter", 0, 2, 0, 2, 4095, true},
    {"psg.tone_counter", 2, 2, 0, 2, 4095, true},
    {"psg.noise_counter", 0, 0, 0, 1, 31, true},
    {"psg.noise_lfsr", 0, 0, 0, 4, 0x1ffff, true},
    {"psg.envelope_counter", 0, 0, 0, 4, 131070, true},
    {"psg.envelope_step", 0, 0, 0, 1, 15, true},
    {"psg.envelope_attack", 0, 0, 0, 1, 15, true},
    {"psg.sample_phase", 0, 0, 0, 4, 3999999, true},
    {"psg.interval_ticks", 0, 0, 0, 1, 84, true}
};

/* Boolean wire bytes: exactly 0 or 1, including the DMA blob's
 * prescaler_written byte. */
typedef struct {
    const char *name;
    unsigned element;
    size_t stride;
    size_t intra;
} bool_row;

static const bool_row bool_rows[] = {
    {"z80.prefix_active", 0, 0, 0},
    {"z80.iff1", 0, 0, 0},
    {"z80.iff2", 0, 0, 0},
    {"machine.lower_rom", 0, 0, 0},
    {"machine.upper_rom", 0, 0, 0},
    {"machine.pause", 0, 0, 0},
    {"machine.fetch_pending", 0, 0, 0},
    {"asic.unlocked", 0, 0, 0},
    {"asic.raster_pending", 0, 0, 0},
    {"asic.raster_acknowledged", 0, 0, 0},
    {"crtc.vsync", 0, 0, 0},
    {"crtc.split_pending", 0, 0, 0},
    {"crtc.armed", 0, 0, 0},
    {"crtc.retraced", 0, 0, 0},
    {"psg.tone_high", 0, 1, 0},
    {"psg.tone_high", 1, 1, 0},
    {"psg.tone_high", 2, 1, 0},
    {"psg.noise_prescale", 0, 0, 0},
    {"psg.envelope_holding", 0, 0, 0},
    {"asic.dma", 0, 11, 10},
    {"asic.dma", 2, 11, 10}
};

/* Stored ticks may not exceed the machine's own free-running tick count. */
typedef struct {
    const char *name;
    unsigned element;
    size_t stride;
    size_t intra;
} tick_row;

static const tick_row tick_rows[] = {
    {"crtc.retrace_tick", 0, 0, 0},
    {"crtc.frame_start", 0, 0, 0},
    {"machine.raster_irq", 0, 28, 8},  /* asserted */
    {"machine.raster_irq", 0, 28, 16}, /* acknowledged */
    {"machine.pending.tick", 0, 0, 0},
    {"machine.released.tick", 0, 0, 0},
    {"machine.trace", 0, 11, 0},
    {"machine.trace", 15, 11, 0}
};

static uint64_t read_be(const uint8_t *bytes, unsigned width)
{
    uint64_t value = 0;
    for (unsigned i = 0; i < width; ++i)
        value = (value << 8) | bytes[i];
    return value;
}

/* A second cartridge whose bytes differ, for the digest refusal. */
static fixture state_fixture_variant(void)
{
    fixture code = {0};
    const uint8_t nops[] = {0x00, 0x00};
    append(&code, nops, sizeof(nops));
    standard_sync(&code);
    const uint8_t halt = 0x76;
    append(&code, &halt, 1);
    return wrap_cartridge(&code, 0);
}

static void hostile(void)
{
    const fixture image = state_fixture();
    gx4000 *machine = boot(&image);
    CHECK(gx4000_advance(machine, PAL_FRAME_TICKS));

    uint8_t *valid = malloc(GX4000_STATE_SIZE);
    uint8_t *patched = malloc(GX4000_STATE_SIZE);
    CHECK(valid != NULL && patched != NULL);
    CHECK(gx4000_save_state(machine, valid, GX4000_STATE_SIZE) == GX4000_OK);
    CHECK(gx4000_load_state(machine, valid, GX4000_STATE_SIZE) == GX4000_OK);

    /* The descriptor lookup is the test's only field-location source. */
    size_t offset = 0, size = 0;
    CHECK(gx4000_diagnostic_state_field("z80.step", &offset, &size));
    CHECK(size == 2);
    CHECK(offset >= STATE_HEADER_BYTES);
    CHECK(!gx4000_diagnostic_state_field("no.such.field", &offset, &size));
    CHECK(!gx4000_diagnostic_state_field(NULL, &offset, &size));
    CHECK(!gx4000_diagnostic_state_field("z80.step", NULL, &size));
    CHECK(!gx4000_diagnostic_state_field("z80.step", &offset, NULL));

    /* Every fixed bound: max + 1 is refused with GX4000_STATE_FIELD and max is
     * accepted. The CRC is recomputed with the test-local implementation so the
     * checksum cannot mask a field check. */
    for (size_t i = 0; i < sizeof(bound_rows) / sizeof(bound_rows[0]); ++i) {
        const bound_row *row = &bound_rows[i];
        if (row->plus_one) {
            memcpy(patched, valid, GX4000_STATE_SIZE);
            patch_field(patched, row->name, row->element, row->stride,
                        row->intra, row->width, row->max + 1);
            expect_refusal(machine, patched, GX4000_STATE_SIZE,
                           GX4000_STATE_FIELD);
        }
        memcpy(patched, valid, GX4000_STATE_SIZE);
        patch_field(patched, row->name, row->element, row->stride, row->intra,
                    row->width, row->max);
        expect_accepted(machine, patched);
    }
    printf("HOSTILE u8-full-domain accepted=asic.dma[i].prescaler,"
           "asic.dma[i].prescaler_count\n");

    /* Boolean wire bytes are exactly 0 or 1. */
    for (size_t i = 0; i < sizeof(bool_rows) / sizeof(bool_rows[0]); ++i) {
        const bool_row *row = &bool_rows[i];
        memcpy(patched, valid, GX4000_STATE_SIZE);
        patch_field(patched, row->name, row->element, row->stride, row->intra,
                    1, 2);
        expect_refusal(machine, patched, GX4000_STATE_SIZE, GX4000_STATE_FIELD);
        memcpy(patched, valid, GX4000_STATE_SIZE);
        patch_field(patched, row->name, row->element, row->stride, row->intra,
                    1, 1);
        expect_accepted(machine, patched);
    }

    /* int_bits may carry only Z80_INT and Z80_NMI. */
    memcpy(patched, valid, GX4000_STATE_SIZE);
    patch_field(patched, "z80.int_bits", 0, 0, 0, 8, Z80_INT | Z80_NMI);
    expect_accepted(machine, patched);
    memcpy(patched, valid, GX4000_STATE_SIZE);
    patch_field(patched, "z80.int_bits", 0, 0, 0, 8, 1ULL << 1);
    expect_refusal(machine, patched, GX4000_STATE_SIZE, GX4000_STATE_FIELD);

    /* Relational tick bounds: the value itself is accepted, one past it is not. */
    const uint64_t ticks = read_field(valid, "machine.ticks", 0, 0, 0, 8);
    for (size_t i = 0; i < sizeof(tick_rows) / sizeof(tick_rows[0]); ++i) {
        const tick_row *row = &tick_rows[i];
        memcpy(patched, valid, GX4000_STATE_SIZE);
        patch_field(patched, row->name, row->element, row->stride, row->intra,
                    8, ticks + 1);
        expect_refusal(machine, patched, GX4000_STATE_SIZE, GX4000_STATE_FIELD);
        memcpy(patched, valid, GX4000_STATE_SIZE);
        patch_field(patched, row->name, row->element, row->stride, row->intra,
                    8, ticks);
        expect_accepted(machine, patched);
    }

    /* noise_lfsr is 1..0x1ffff: zero is the one refused minimum. */
    memcpy(patched, valid, GX4000_STATE_SIZE);
    patch_field(patched, "psg.noise_lfsr", 0, 0, 0, 4, 0);
    expect_refusal(machine, patched, GX4000_STATE_SIZE, GX4000_STATE_FIELD);

    /* A DMA address must be even. */
    memcpy(patched, valid, GX4000_STATE_SIZE);
    patch_field(patched, "asic.dma", 2, 11, 0, 2, 0x0101);
    expect_refusal(machine, patched, GX4000_STATE_SIZE, GX4000_STATE_FIELD);

    /* mix_sum is -1,242,360..+1,242,360. */
    memcpy(patched, valid, GX4000_STATE_SIZE);
    patch_field(patched, "psg.mix_sum", 0, 0, 0, 4, 1242361u);
    expect_refusal(machine, patched, GX4000_STATE_SIZE, GX4000_STATE_FIELD);
    memcpy(patched, valid, GX4000_STATE_SIZE);
    patch_field(patched, "psg.mix_sum", 0, 0, 0, 4,
                (uint64_t)(uint32_t)(int32_t)-1242361);
    expect_refusal(machine, patched, GX4000_STATE_SIZE, GX4000_STATE_FIELD);
    memcpy(patched, valid, GX4000_STATE_SIZE);
    patch_field(patched, "psg.mix_sum", 0, 0, 0, 4, 1242360u);
    expect_accepted(machine, patched);
    memcpy(patched, valid, GX4000_STATE_SIZE);
    patch_field(patched, "psg.mix_sum", 0, 0, 0, 4,
                (uint64_t)(uint32_t)(int32_t)-1242360);
    expect_accepted(machine, patched);

    /* dma_delay <= 8 and a nonzero delay implies a pending channel. */
    memcpy(patched, valid, GX4000_STATE_SIZE);
    patch_field(patched, "asic.dma_delay", 0, 0, 0, 1, 9);
    expect_refusal(machine, patched, GX4000_STATE_SIZE, GX4000_STATE_FIELD);
    memcpy(patched, valid, GX4000_STATE_SIZE);
    patch_field(patched, "asic.dma_pending", 0, 0, 0, 1, 1);
    patch_field(patched, "asic.dma_delay", 0, 0, 0, 1, 8);
    expect_accepted(machine, patched);
    memcpy(patched, valid, GX4000_STATE_SIZE);
    patch_field(patched, "asic.dma_pending", 0, 0, 0, 1, 0);
    patch_field(patched, "asic.dma_delay", 0, 0, 0, 1, 1);
    expect_refusal(machine, patched, GX4000_STATE_SIZE, GX4000_STATE_FIELD);

    /* Envelope refusals. */
    expect_refusal(machine, valid, GX4000_STATE_SIZE - 1, GX4000_STATE_LENGTH);
    expect_refusal(machine, valid, GX4000_STATE_SIZE + 1, GX4000_STATE_LENGTH);
    expect_refusal(machine, valid, 0, GX4000_STATE_LENGTH);
    expect_refusal(machine, NULL, GX4000_STATE_SIZE, GX4000_STATE_LENGTH);

    gx4000 *empty = gx4000_create();
    CHECK(empty != NULL);
    CHECK(gx4000_load_state(empty, valid, GX4000_STATE_SIZE) ==
          GX4000_NO_CARTRIDGE);
    gx4000_destroy(empty);

    memcpy(patched, valid, GX4000_STATE_SIZE);
    patched[0] = 'X';
    reseal(patched);
    expect_refusal(machine, patched, GX4000_STATE_SIZE, GX4000_STATE_FORMAT);

    memcpy(patched, valid, GX4000_STATE_SIZE);
    put_be(patched + STATE_VERSION_OFFSET, 4, STATE_FORMAT_VERSION + 1);
    reseal(patched);
    expect_refusal(machine, patched, GX4000_STATE_SIZE, GX4000_STATE_FORMAT);

    memcpy(patched, valid, GX4000_STATE_SIZE);
    put_be(patched + STATE_PAYLOAD_SIZE_OFFSET, 4,
           (uint32_t)(GX4000_STATE_SIZE - STATE_ENVELOPE_BYTES) + 1);
    reseal(patched);
    expect_refusal(machine, patched, GX4000_STATE_SIZE, GX4000_STATE_FORMAT);

    /* A flipped payload byte with the original CRC is a checksum refusal. */
    memcpy(patched, valid, GX4000_STATE_SIZE);
    patched[STATE_HEADER_BYTES] ^= 0xff;
    expect_refusal(machine, patched, GX4000_STATE_SIZE, GX4000_STATE_CHECKSUM);

    /* A patched digest is a cartridge refusal even with a valid CRC. */
    memcpy(patched, valid, GX4000_STATE_SIZE);
    put_be(patched + STATE_DIGEST_OFFSET, STATE_DIGEST_BYTES,
           read_be(valid + STATE_DIGEST_OFFSET, STATE_DIGEST_BYTES) ^ 1);
    reseal(patched);
    expect_refusal(machine, patched, GX4000_STATE_SIZE, GX4000_STATE_CARTRIDGE);

    /* Cart A's state loaded into cart B is refused before any mutation. */
    const fixture other_image = state_fixture_variant();
    gx4000 *other = boot(&other_image);
    expect_refusal(other, valid, GX4000_STATE_SIZE, GX4000_STATE_CARTRIDGE);
    gx4000_destroy(other);

    free(valid);
    free(patched);
    gx4000_destroy(machine);
}

int main(int argc, char **argv)
{
    if (argc == 2 && strcmp(argv[1], "size-pin") == 0)
        size_pin();
    else if (argc == 2 && strcmp(argv[1], "round-trip") == 0)
        round_trip();
    else if (argc == 2 && strcmp(argv[1], "hostile") == 0)
        hostile();
    else
        CHECK(false);
    return EXIT_SUCCESS;
}
