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

/* The three PSG audio counters are validated relationally by the loader, so
 * they can only be patched as a mutually consistent (or deliberately
 * inconsistent) triple. */
static void patch_psg_triple(uint8_t *state, unsigned interval_ticks,
                             uint32_t sample_phase, int32_t mix_sum)
{
    patch_field(state, "psg.interval_ticks", 0, 0, 0, 1, interval_ticks);
    patch_field(state, "psg.sample_phase", 0, 0, 0, 4, sample_phase);
    patch_field(state, "psg.mix_sum", 0, 0, 0, 4,
                (uint64_t)(uint32_t)mix_sum);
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
    {"psg.envelope_attack", 0, 0, 0, 1, 15, true}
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

/* The fresh-machine oracle captures four frames of every published output and
 * the whole deterministic tail. Buffers are heap-allocated: the four RGB frames
 * alone are 2.5 MiB, far past a Windows stack. */
enum { FRESH_FRAMES = 4, FRESH_PCM_CAPACITY = 4096, FRESH_RAM_BYTES = 65536 };

typedef struct {
    uint8_t *frames; /* [FRESH_FRAMES][GX4000_FRAME_BYTES] */
    int16_t *pcm;    /* [FRESH_FRAMES][FRESH_PCM_CAPACITY] */
    size_t pcm_count[FRESH_FRAMES];
    uint64_t ticks;
    uint8_t *ram;
    z80_t cpu;
    gx4000_dma_channel dma[GX4000_DMA_CHANNELS];
    unsigned dma_delay;
    uint8_t dma_enabled;
    uint8_t dma_pending;
    uint8_t dma_irq;
    uint64_t frame_number;
} fresh_capture;

static void fresh_capture_init(fresh_capture *capture)
{
    capture->frames = malloc((size_t)FRESH_FRAMES * GX4000_FRAME_BYTES);
    capture->pcm =
        malloc((size_t)FRESH_FRAMES * FRESH_PCM_CAPACITY * sizeof(int16_t));
    capture->ram = malloc(FRESH_RAM_BYTES);
    CHECK(capture->frames != NULL && capture->pcm != NULL &&
          capture->ram != NULL);
}

static void fresh_capture_free(fresh_capture *capture)
{
    free(capture->frames);
    free(capture->pcm);
    free(capture->ram);
}

/* Advance until a frame is published, then four times more, capturing each
 * published frame's RGB and the PCM produced on the way to it. */
static void fresh_capture_run(gx4000 *machine, fresh_capture *capture)
{
    const uint64_t start = machine->hw.crtc.frame_number;
    for (unsigned frame = 0; frame < FRESH_FRAMES; ++frame) {
        const uint64_t target = start + frame + 1;
        size_t written = 0;
        unsigned guard = 0;
        while (machine->hw.crtc.frame_number < target) {
            CHECK(++guard < 200000);
            size_t chunk = 0;
            CHECK(gx4000_advance_audio(
                machine, 4,
                capture->pcm + (size_t)frame * FRESH_PCM_CAPACITY + written,
                FRESH_PCM_CAPACITY - written, &chunk));
            written += chunk;
            CHECK(written <= FRESH_PCM_CAPACITY);
        }
        capture->pcm_count[frame] = written;
        gx4000_frame published;
        CHECK(gx4000_get_frame(machine, &published));
        memcpy(capture->frames + (size_t)frame * GX4000_FRAME_BYTES,
               published.rgb, GX4000_FRAME_BYTES);
    }
    capture->ticks = machine->hw.ticks;
    memcpy(capture->ram, machine->hw.ram, FRESH_RAM_BYTES);
    capture->cpu = machine->hw.cpu;
    memcpy(capture->dma, machine->hw.asic.dma, sizeof(capture->dma));
    capture->dma_delay = machine->hw.asic.dma_delay;
    capture->dma_enabled = machine->hw.asic.dma_enabled;
    capture->dma_pending = machine->hw.asic.dma_pending;
    capture->dma_irq = machine->hw.asic.dma_irq;
    capture->frame_number = machine->hw.crtc.frame_number;
}

static void expect_same_cpu(const z80_t *expected, const z80_t *actual)
{
    CHECK(expected->step == actual->step);
    CHECK(expected->addr == actual->addr);
    CHECK(expected->dlatch == actual->dlatch);
    CHECK(expected->opcode == actual->opcode);
    CHECK(expected->hlx_idx == actual->hlx_idx);
    CHECK(expected->prefix_active == actual->prefix_active);
    CHECK(expected->pins == actual->pins);
    CHECK(expected->int_bits == actual->int_bits);
    CHECK(expected->pc == actual->pc);
    CHECK(expected->af == actual->af);
    CHECK(expected->bc == actual->bc);
    CHECK(expected->de == actual->de);
    CHECK(expected->hl == actual->hl);
    CHECK(expected->ix == actual->ix);
    CHECK(expected->iy == actual->iy);
    CHECK(expected->wz == actual->wz);
    CHECK(expected->sp == actual->sp);
    CHECK(expected->ir == actual->ir);
    CHECK(expected->af2 == actual->af2);
    CHECK(expected->bc2 == actual->bc2);
    CHECK(expected->de2 == actual->de2);
    CHECK(expected->hl2 == actual->hl2);
    CHECK(expected->im == actual->im);
    CHECK(expected->iff1 == actual->iff1);
    CHECK(expected->iff2 == actual->iff2);
}

/* Byte-exact, no tolerance: frame RGB, PCM, ticks, RAM, registers, DMA state
 * and frame number. */
static void expect_same_capture(const fresh_capture *expected,
                                const fresh_capture *actual)
{
    CHECK(memcmp(expected->frames, actual->frames,
                 (size_t)FRESH_FRAMES * GX4000_FRAME_BYTES) == 0);
    for (unsigned frame = 0; frame < FRESH_FRAMES; ++frame) {
        CHECK(expected->pcm_count[frame] == actual->pcm_count[frame]);
        CHECK(memcmp(expected->pcm + (size_t)frame * FRESH_PCM_CAPACITY,
                     actual->pcm + (size_t)frame * FRESH_PCM_CAPACITY,
                     expected->pcm_count[frame] * sizeof(int16_t)) == 0);
    }
    CHECK(expected->ticks == actual->ticks);
    CHECK(memcmp(expected->ram, actual->ram, FRESH_RAM_BYTES) == 0);
    expect_same_cpu(&expected->cpu, &actual->cpu);
    for (unsigned channel = 0; channel < GX4000_DMA_CHANNELS; ++channel) {
        CHECK(expected->dma[channel].address == actual->dma[channel].address);
        CHECK(expected->dma[channel].loop_address ==
              actual->dma[channel].loop_address);
        CHECK(expected->dma[channel].loops == actual->dma[channel].loops);
        CHECK(expected->dma[channel].pause == actual->dma[channel].pause);
        CHECK(expected->dma[channel].prescaler ==
              actual->dma[channel].prescaler);
        CHECK(expected->dma[channel].prescaler_count ==
              actual->dma[channel].prescaler_count);
        CHECK(expected->dma[channel].prescaler_written ==
              actual->dma[channel].prescaler_written);
    }
    CHECK(expected->dma_delay == actual->dma_delay);
    CHECK(expected->dma_enabled == actual->dma_enabled);
    CHECK(expected->dma_pending == actual->dma_pending);
    CHECK(expected->dma_irq == actual->dma_irq);
    CHECK(expected->frame_number == actual->frame_number);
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

    /* The PSG audio counters are validated relationally: interval_ticks <= 83,
     * 0 <= sample_phase - interval_ticks * GX4000_AUDIO_RATE < GX4000_AUDIO_RATE,
     * and |mix_sum| <= interval_ticks * 14790. A mutually consistent triple is
     * accepted; an inconsistent one is refused and leaves the machine intact. */
    memcpy(patched, valid, GX4000_STATE_SIZE);
    patch_psg_triple(patched, 83, 83u * GX4000_AUDIO_RATE + 15999u,
                     83 * 14790);
    expect_accepted(machine, patched);
    memcpy(patched, valid, GX4000_STATE_SIZE);
    patch_psg_triple(patched, 83, 83u * GX4000_AUDIO_RATE + 15999u,
                     -(83 * 14790));
    expect_accepted(machine, patched);

    /* interval_ticks 84 with a phase below GX4000_TICK_RATE and the full
     * scalar mix_sum: every old scalar bound passes, only the tightened
     * interval bound and the phase relation catch it. */
    memcpy(patched, valid, GX4000_STATE_SIZE);
    patch_psg_triple(patched, 84, 0, 1242360);
    expect_refusal(machine, patched, GX4000_STATE_SIZE, GX4000_STATE_FIELD);

    /* A phase at the static GX4000_TICK_RATE bound has residual 16,000 at
     * interval 83, so both relational checks pass and only the static bound
     * catches it. */
    memcpy(patched, valid, GX4000_STATE_SIZE);
    patch_psg_triple(patched, 83, GX4000_TICK_RATE, 0);
    expect_refusal(machine, patched, GX4000_STATE_SIZE, GX4000_STATE_FIELD);

    /* The accepted phase-residual endpoints: 0 and 47,999 are reachable and
     * must load. */
    memcpy(patched, valid, GX4000_STATE_SIZE);
    patch_psg_triple(patched, 83, 83u * GX4000_AUDIO_RATE, 0);
    expect_accepted(machine, patched);
    memcpy(patched, valid, GX4000_STATE_SIZE);
    patch_psg_triple(patched, 82,
                     82u * GX4000_AUDIO_RATE + GX4000_AUDIO_RATE - 1u, 0);
    expect_accepted(machine, patched);

    /* A negative phase residual is refused. */
    memcpy(patched, valid, GX4000_STATE_SIZE);
    patch_psg_triple(patched, 83, 83u * GX4000_AUDIO_RATE - 1u, 83 * 14790);
    expect_refusal(machine, patched, GX4000_STATE_SIZE, GX4000_STATE_FIELD);

    /* A residual equal to one full audio period is refused even though
     * sample_phase stays below GX4000_TICK_RATE, so only the relation catches
     * it. */
    memcpy(patched, valid, GX4000_STATE_SIZE);
    patch_psg_triple(patched, 82,
                     82u * GX4000_AUDIO_RATE + GX4000_AUDIO_RATE, 82 * 14790);
    expect_refusal(machine, patched, GX4000_STATE_SIZE, GX4000_STATE_FIELD);

    /* mix_sum one past interval_ticks * 14790 is refused in both directions. */
    memcpy(patched, valid, GX4000_STATE_SIZE);
    patch_psg_triple(patched, 83, 83u * GX4000_AUDIO_RATE + 15999u,
                     83 * 14790 + 1);
    expect_refusal(machine, patched, GX4000_STATE_SIZE, GX4000_STATE_FIELD);
    memcpy(patched, valid, GX4000_STATE_SIZE);
    patch_psg_triple(patched, 83, 83u * GX4000_AUDIO_RATE + 15999u,
                     -(83 * 14790 + 1));
    expect_refusal(machine, patched, GX4000_STATE_SIZE, GX4000_STATE_FIELD);

    /* Idempotency: a second load of the same refused triple is refused again
     * and the machine is still byte-identical. */
    memcpy(patched, valid, GX4000_STATE_SIZE);
    patch_psg_triple(patched, 83, 83u * GX4000_AUDIO_RATE - 1u, 83 * 14790);
    expect_refusal(machine, patched, GX4000_STATE_SIZE, GX4000_STATE_FIELD);
    expect_refusal(machine, patched, GX4000_STATE_SIZE, GX4000_STATE_FIELD);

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

    /* Native save refusals (SAVE-01 empty): a NULL machine or buffer, a short
     * or zero size, and a cart-less machine are each refused. The libretro
     * shim returns false before these native branches, so this is the only
     * place they execute. */
    CHECK(gx4000_save_state(NULL, patched, GX4000_STATE_SIZE) ==
          GX4000_STATE_LENGTH);
    CHECK(gx4000_save_state(machine, NULL, GX4000_STATE_SIZE) ==
          GX4000_STATE_LENGTH);
    CHECK(gx4000_save_state(machine, patched, 0) == GX4000_STATE_LENGTH);
    CHECK(gx4000_save_state(machine, patched, GX4000_STATE_SIZE - 1) ==
          GX4000_STATE_LENGTH);

    gx4000 *empty = gx4000_create();
    CHECK(empty != NULL);
    CHECK(gx4000_load_state(empty, valid, GX4000_STATE_SIZE) ==
          GX4000_NO_CARTRIDGE);
    CHECK(gx4000_save_state(empty, patched, GX4000_STATE_SIZE) ==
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

/* Stop on the tick that publishes the next frame: a true frame boundary. */
static void advance_to_frame_boundary(gx4000 *machine)
{
    const uint64_t start = machine->hw.crtc.frame_number;
    unsigned guard = 0;
    while (machine->hw.crtc.frame_number == start)
        CHECK(gx4000_advance(machine, 1) && ++guard < 200000);
}

static void fresh(void)
{
    const fixture image = state_fixture();
    gx4000 *control = boot(&image);
    advance_to_frame_boundary(control);

    uint8_t *saved = malloc(GX4000_STATE_SIZE);
    CHECK(saved != NULL);
    CHECK(gx4000_save_state(control, saved, GX4000_STATE_SIZE) == GX4000_OK);

    fresh_capture *expected = malloc(sizeof(*expected));
    CHECK(expected != NULL);
    fresh_capture_init(expected);
    fresh_capture_run(control, expected);
    gx4000_destroy(control);

    /* Restore into a fresh machine with the same cartridge bytes. */
    gx4000 *restored = gx4000_create();
    CHECK(restored != NULL);
    CHECK(gx4000_load(restored, image.bytes, image.size) == GX4000_OK);
    CHECK(gx4000_load_state(restored, saved, GX4000_STATE_SIZE) == GX4000_OK);
    fresh_capture *actual = malloc(sizeof(*actual));
    CHECK(actual != NULL);
    fresh_capture_init(actual);
    fresh_capture_run(restored, actual);
    expect_same_capture(expected, actual);
    gx4000_destroy(restored);

    /* SAVE-07 idempotency: the same state restored again serializes
     * byte-identically and produces the same four-frame run. */
    gx4000 *again = gx4000_create();
    CHECK(again != NULL);
    CHECK(gx4000_load(again, image.bytes, image.size) == GX4000_OK);
    CHECK(gx4000_load_state(again, saved, GX4000_STATE_SIZE) == GX4000_OK);
    uint8_t *resaved = malloc(GX4000_STATE_SIZE);
    CHECK(resaved != NULL);
    CHECK(gx4000_save_state(again, resaved, GX4000_STATE_SIZE) == GX4000_OK);
    CHECK(memcmp(saved, resaved, GX4000_STATE_SIZE) == 0);
    fresh_capture *second = malloc(sizeof(*second));
    CHECK(second != NULL);
    fresh_capture_init(second);
    fresh_capture_run(again, second);
    expect_same_capture(expected, second);
    gx4000_destroy(again);

    /* A state built from another cartridge is refused before any mutation. */
    const fixture other_image = state_fixture_variant();
    gx4000 *other = boot(&other_image);
    expect_refusal(other, saved, GX4000_STATE_SIZE, GX4000_STATE_CARTRIDGE);
    gx4000_destroy(other);

    fresh_capture_free(expected);
    fresh_capture_free(actual);
    fresh_capture_free(second);
    free(expected);
    free(actual);
    free(second);
    free(saved);
    free(resaved);
}

/* The eleven SAVE-06 predicates. Each is reached by advancing one tick at a
 * time, saved, restored into a fresh same-cartridge machine, compared as a
 * serialized state, then advanced to the next published frame and compared
 * again by RGB and PCM. The comparison is never a raw hw memcmp: psg.mix_stale
 * is intentionally set by a restore. */
enum {
    MID_TICK_BOUND = 200000, /* a bit more than two PAL frames */
    MID_PCM_CAPACITY = 4096,
    MID_VISIBLE_ROW_BYTES = 48 * 16 * 3
};

/* A standard-sync picture with the ASIC unlocked, a split on compare line 1 and
 * DMA channel 0 running a LOAD then an interrupt command from RAM. */
static fixture mid_fixture(void)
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
    store_byte(&code, 0x4000, 0x0f); /* LOAD: PSG reg 8 = 15 */
    store_byte(&code, 0x4001, 0x08);
    store_byte(&code, 0x4002, 0x10); /* Control: INT */
    store_byte(&code, 0x4003, 0x40);
    store_byte(&code, 0x4004, 0x10); /* Control: INT */
    store_byte(&code, 0x4005, 0x40);
    map_asic(&code);
    store_byte(&code, 0x6801, 0x01); /* split compare line 1 */
    store_byte(&code, 0x6802, 0x00); /* split address 0 */
    store_byte(&code, 0x6803, 0x00);
    store_byte(&code, 0x6c00, 0x00); /* channel 0 address = 0x4000 */
    store_byte(&code, 0x6c01, 0x40);
    store_byte(&code, 0x6c0f, 0x01); /* enable channel 0 */
    const uint8_t halt = 0x76;
    append(&code, &halt, 1);
    return wrap_cartridge(&code, 0);
}

/* The DD/FD case needs its own local fixture: no shared fixture uses a prefix.
 * LD IX,nn is followed by HALT; the standard sync still publishes a frame. */
static fixture dd_fixture(void)
{
    fixture code = {0};
    standard_sync(&code);
    crtc_write(&code, 1, 40);
    crtc_write(&code, 6, 25);
    const uint8_t ld_ix[] = {0xdd, 0x21, 0x34, 0x12};
    append(&code, ld_ix, sizeof(ld_ix));
    const uint8_t halt = 0x76;
    append(&code, &halt, 1);
    return wrap_cartridge(&code, 0);
}

static bool mid_pending_fetch(const gx4000 *machine)
{
    return machine->hw.fetch_pending;
}

static bool mid_dd_prefix(const gx4000 *machine)
{
    const z80_t *cpu = &machine->hw.cpu;
    return (cpu->step >= 1685 && cpu->step <= 1699) ||
           (cpu->prefix_active && cpu->hlx_idx != 0);
}

static bool mid_dma_delay(const gx4000 *machine)
{
    return machine->hw.asic.dma_delay != 0;
}

static bool mid_vsync(const gx4000 *machine)
{
    /* Reset leaves R7 = 0, so a pulse is already in progress on line 0; require
     * the monitor's vertical origin so this is the configured picture's VSYNC. */
    return machine->hw.crtc.vsync && machine->hw.crtc.retraced;
}

static bool mid_split_pending(const gx4000 *machine)
{
    return machine->hw.crtc.split_pending;
}

static bool mid_trace(const gx4000 *machine)
{
    return machine->hw.fetched > 0;
}

static bool mid_raster_irq(const gx4000 *machine)
{
    return machine->hw.asic.raster_pending;
}

static bool mid_dma_irq(const gx4000 *machine)
{
    return machine->hw.asic.dma_irq != 0;
}

static bool mid_interval_zero(const gx4000 *machine)
{
    return machine->hw.psg.interval_ticks == 0;
}

static bool mid_front_one(const gx4000 *machine)
{
    return machine->hw.crtc.front == 1;
}

/* The back buffer is zeroed at retrace and drawn from the first visible
 * character, so the first visible row is the cheapest nonzero probe; a full
 * scan then proves a zero remains elsewhere. */
static bool mid_partial_back_buffer(const gx4000 *machine)
{
    const uint8_t *back =
        machine->hw.crtc.pixels[machine->hw.crtc.front ^ 1u];
    bool nonzero = false;
    for (size_t i = 0; i < MID_VISIBLE_ROW_BYTES; ++i) {
        if (back[i] != 0) {
            nonzero = true;
            break;
        }
    }
    if (!nonzero)
        return false;
    for (size_t i = 0; i < GX4000_FRAME_BYTES; ++i)
        if (back[i] == 0)
            return true;
    return false;
}

typedef struct {
    uint8_t *frame; /* GX4000_FRAME_BYTES */
    int16_t *pcm;   /* MID_PCM_CAPACITY */
    size_t pcm_count;
    uint64_t frame_number;
} mid_capture;

static void mid_capture_init(mid_capture *capture)
{
    capture->frame = malloc(GX4000_FRAME_BYTES);
    capture->pcm = malloc((size_t)MID_PCM_CAPACITY * sizeof(int16_t));
    CHECK(capture->frame != NULL && capture->pcm != NULL);
    capture->pcm_count = 0;
    capture->frame_number = 0;
}

static void mid_capture_free(mid_capture *capture)
{
    free(capture->frame);
    free(capture->pcm);
}

/* Advance until the next frame is published, capturing its RGB and the PCM
 * produced on the way to it. */
static void mid_capture_next_frame(gx4000 *machine, mid_capture *capture)
{
    const uint64_t start = machine->hw.crtc.frame_number;
    size_t written = 0;
    unsigned guard = 0;
    while (machine->hw.crtc.frame_number == start) {
        CHECK(++guard < MID_TICK_BOUND);
        size_t chunk = 0;
        CHECK(gx4000_advance_audio(machine, 4, capture->pcm + written,
                                   MID_PCM_CAPACITY - written, &chunk));
        written += chunk;
        CHECK(written <= MID_PCM_CAPACITY);
    }
    capture->pcm_count = written;
    gx4000_frame published;
    CHECK(gx4000_get_frame(machine, &published));
    memcpy(capture->frame, published.rgb, GX4000_FRAME_BYTES);
    capture->frame_number = published.number;
}

static void expect_mid_frame(const char *name, const fixture *image,
                             bool (*holds)(const gx4000 *))
{
    gx4000 *control = boot(image);
    unsigned guard = 0;
    do {
        CHECK(++guard < MID_TICK_BOUND);
        CHECK(gx4000_advance(control, 1));
    } while (!holds(control));
    const uint64_t predicate_tick = control->hw.ticks;

    uint8_t *saved = malloc(GX4000_STATE_SIZE);
    uint8_t *resaved = malloc(GX4000_STATE_SIZE);
    CHECK(saved != NULL && resaved != NULL);
    CHECK(gx4000_save_state(control, saved, GX4000_STATE_SIZE) == GX4000_OK);

    gx4000 *restored = gx4000_create();
    CHECK(restored != NULL);
    CHECK(gx4000_load(restored, image->bytes, image->size) == GX4000_OK);
    CHECK(gx4000_load_state(restored, saved, GX4000_STATE_SIZE) == GX4000_OK);
    CHECK(gx4000_save_state(restored, resaved, GX4000_STATE_SIZE) == GX4000_OK);
    CHECK(memcmp(saved, resaved, GX4000_STATE_SIZE) == 0);

    mid_capture expected = {0}, actual = {0};
    mid_capture_init(&expected);
    mid_capture_init(&actual);
    mid_capture_next_frame(control, &expected);
    mid_capture_next_frame(restored, &actual);
    CHECK(expected.frame_number == actual.frame_number);
    CHECK(memcmp(expected.frame, actual.frame, GX4000_FRAME_BYTES) == 0);
    CHECK(expected.pcm_count == actual.pcm_count);
    CHECK(memcmp(expected.pcm, actual.pcm,
                 expected.pcm_count * sizeof(int16_t)) == 0);
    printf("MID-FRAME %s tick=%llu\n", name,
           (unsigned long long)predicate_tick);

    mid_capture_free(&expected);
    mid_capture_free(&actual);
    free(saved);
    free(resaved);
    gx4000_destroy(restored);
    gx4000_destroy(control);
}

typedef struct {
    const char *name;
    bool (*holds)(const gx4000 *);
} mid_predicate;

static void mid_frame(void)
{
    const fixture mid_image = mid_fixture();
    static const mid_predicate predicates[] = {
        {"pending-m1-fetch", mid_pending_fetch},
        {"nonzero-dma-delay", mid_dma_delay},
        {"vsync-in-progress", mid_vsync},
        {"pending-split", mid_split_pending},
        {"nonempty-trace", mid_trace},
        {"pending-raster-irq", mid_raster_irq},
        {"pending-dma-irq", mid_dma_irq},
        {"partial-back-buffer", mid_partial_back_buffer},
        {"interval-ticks-zero", mid_interval_zero},
        {"front-one", mid_front_one}
    };
    for (size_t i = 0; i < sizeof(predicates) / sizeof(predicates[0]); ++i)
        expect_mid_frame(predicates[i].name, &mid_image, predicates[i].holds);

    const fixture dd_image = dd_fixture();
    expect_mid_frame("dd-prefix", &dd_image, mid_dd_prefix);
}

/* Pre-fill the buffer with 0x5A and confirm the named descriptor's range is
 * untouched by a save with the omission hook set, while a control save differs.
 * A control that also equals the sentinel cannot prove anything, so it exits
 * loudly instead of passing. */
static void expect_omitted_range(gx4000 *machine, const char *name,
                                 uint8_t *omitted, uint8_t *control)
{
    size_t offset = 0, size = 0;
    CHECK(gx4000_diagnostic_state_field(name, &offset, &size));
    memset(omitted, 0x5A, GX4000_STATE_SIZE);
    CHECK(gx4000_diagnostic_state_omit(name));
    CHECK(gx4000_save_state(machine, omitted, GX4000_STATE_SIZE) == GX4000_OK);
    CHECK(gx4000_diagnostic_state_omit(NULL));
    CHECK(gx4000_save_state(machine, control, GX4000_STATE_SIZE) == GX4000_OK);

    bool sentinel = true, differs = false;
    for (size_t i = 0; i < size; ++i) {
        if (omitted[offset + i] != 0x5A)
            sentinel = false;
        if (control[offset + i] != 0x5A)
            differs = true;
    }
    CHECK(sentinel);
    if (!differs) {
        fprintf(stderr,
                "SENTINEL COLLISION: control save of %s equals 0x5A across "
                "%zu bytes\n", name, size);
        exit(EXIT_FAILURE);
    }
}

/* The omission hook makes a silently missing field observable: the omitted
 * field's byte range keeps the caller's prefill, the control save differs, and
 * restoring the omitted state is refused. */
static void omit(void)
{
    const fixture image = state_fixture();
    gx4000 *machine = boot(&image);
    CHECK(gx4000_advance(machine, 1024));

    uint8_t *omitted = malloc(GX4000_STATE_SIZE);
    uint8_t *control = malloc(GX4000_STATE_SIZE);
    CHECK(omitted != NULL && control != NULL);

    /* The descriptor count and names come from the serializer's table. */
    const size_t count = gx4000_diagnostic_state_field_count();
    CHECK(count > 0);
    CHECK(strcmp(gx4000_diagnostic_state_field_name(0), "z80.step") == 0);
    CHECK(gx4000_diagnostic_state_field_name(count) == NULL);
    /* An unknown name is refused and leaves the hook cleared. */
    CHECK(gx4000_diagnostic_state_omit(NULL));
    CHECK(!gx4000_diagnostic_state_omit("no.such.field"));

    /* Every descriptor is proven written: omitting it leaves the sentinel in
     * its exact range, and the control save differs. A control that equals the
     * sentinel would make the check vacuous, so expect_omitted_range exits
     * loudly instead of passing. */
    for (size_t i = 0; i < count; ++i) {
        const char *name = gx4000_diagnostic_state_field_name(i);
        CHECK(name != NULL);
        expect_omitted_range(machine, name, omitted, control);
    }

    /* The omitted z80.step is 0x5A5A, past the decoder's 1708 bound, so a
     * restore into a fresh same-cartridge machine is refused. */
    expect_omitted_range(machine, "z80.step", omitted, control);
    gx4000 *fresh = gx4000_create();
    CHECK(fresh != NULL);
    CHECK(gx4000_load(fresh, image.bytes, image.size) == GX4000_OK);
    CHECK(gx4000_load_state(fresh, omitted, GX4000_STATE_SIZE) ==
          GX4000_STATE_FIELD);
    gx4000_destroy(fresh);

    /* SAVE-08 idempotence: save, restore into a fresh machine, save again is
     * byte-identical for the full state. */
    CHECK(gx4000_diagnostic_state_omit(NULL));
    uint8_t *first = malloc(GX4000_STATE_SIZE);
    uint8_t *second = malloc(GX4000_STATE_SIZE);
    CHECK(first != NULL && second != NULL);
    gx4000 *idem = boot(&image);
    CHECK(gx4000_advance(idem, 4u * PAL_FRAME_TICKS));
    CHECK(gx4000_save_state(idem, first, GX4000_STATE_SIZE) == GX4000_OK);
    gx4000 *restored = gx4000_create();
    CHECK(restored != NULL);
    CHECK(gx4000_load(restored, image.bytes, image.size) == GX4000_OK);
    CHECK(gx4000_load_state(restored, first, GX4000_STATE_SIZE) == GX4000_OK);
    CHECK(gx4000_save_state(restored, second, GX4000_STATE_SIZE) == GX4000_OK);
    CHECK(memcmp(first, second, GX4000_STATE_SIZE) == 0);
    gx4000_destroy(restored);
    gx4000_destroy(idem);

    free(first);
    free(second);
    free(omitted);
    free(control);
    gx4000_destroy(machine);
}

/* A standard-sync picture with R7 raised past the 312-line frame, so no VSYNC
 * falls inside it and the first published frame is the monitor's forced
 * retrace beyond one retro_run of 79,872 ticks. Pen 0 is white, so a published
 * frame is nonzero and the xrgb clear is observable. */
static fixture late_retrace_fixture(void)
{
    fixture code = {0};
    const uint8_t di = 0xf3;
    append(&code, &di, 1);
    standard_sync(&code);
    crtc_write(&code, 1, 40);
    crtc_write(&code, 6, 25);
    crtc_write(&code, 7, 40);
    out_byte(&code, 0x7f, 0x4f); /* pen 0 ink 15 */
    const uint8_t halt = 0x76;
    append(&code, &halt, 1);
    return wrap_cartridge(&code, 0);
}

static void emit_state(const char *path)
{
    const fixture image = late_retrace_fixture();
    emit(&image, path);
}

/* QUAL-02: every state the core produces at a tick boundary reloads. A full PSG
 * interval is at most ceil(GX4000_TICK_RATE / GX4000_AUDIO_RATE) = 84 ticks, so
 * the sweep aligns to the start of an interval (interval_ticks 0) and then saves
 * at each of the 84 boundaries 0 through 83, both ends included. Each boundary
 * is saved, its envelope checked, then reloaded before the next tick. */
static void tick_sweep(void)
{
    const fixture image = state_fixture();
    gx4000 *machine = boot(&image);
    CHECK(gx4000_advance(machine, PAL_FRAME_TICKS));

    /* Align to the start of a PSG interval so the sweep covers the maximum
     * interval_ticks (83), not only the tail of an arbitrary one. */
    for (unsigned guard = 0; guard < 2 * GX4000_AUDIO_RATE; ++guard) {
        int32_t sum = 0;
        uint32_t ticks = 0;
        gx4000_diagnostic_interval(machine, &sum, &ticks);
        if (ticks == 0)
            break;
        CHECK(gx4000_advance(machine, 1));
    }

    uint8_t *state = malloc(GX4000_STATE_SIZE);
    CHECK(state != NULL);
    unsigned boundaries = 0;
    unsigned min_interval = 255, max_interval = 0;
    /* Two full intervals' worth of one-tick boundaries; interval_ticks runs
     * 0..83 across them, so both ends are exercised. */
    for (unsigned tick = 0; tick < 2 * 84; ++tick) {
        int32_t sum = 0;
        uint32_t ticks = 0;
        gx4000_diagnostic_interval(machine, &sum, &ticks);
        if (ticks < min_interval)
            min_interval = ticks;
        if (ticks > max_interval)
            max_interval = ticks;
        CHECK(gx4000_save_state(machine, state, GX4000_STATE_SIZE) == GX4000_OK);
        expect_envelope(state);
        CHECK(gx4000_load_state(machine, state, GX4000_STATE_SIZE) == GX4000_OK);
        ++boundaries;
        CHECK(gx4000_advance(machine, 1));
    }
    CHECK(min_interval == 0);
    CHECK(max_interval == 83);

    printf("TICK-SWEEP boundaries=%u last_tick=%llu\n", boundaries,
           (unsigned long long)machine->hw.ticks);
    free(state);
    gx4000_destroy(machine);
}

int main(int argc, char **argv)
{
    if (argc == 3 && strcmp(argv[1], "emit-state") == 0)
        emit_state(argv[2]);
    else if (argc == 2 && strcmp(argv[1], "size-pin") == 0)
        size_pin();
    else if (argc == 2 && strcmp(argv[1], "round-trip") == 0)
        round_trip();
    else if (argc == 2 && strcmp(argv[1], "hostile") == 0)
        hostile();
    else if (argc == 2 && strcmp(argv[1], "fresh") == 0)
        fresh();
    else if (argc == 2 && strcmp(argv[1], "omit") == 0)
        omit();
    else if (argc == 2 && strcmp(argv[1], "mid-frame") == 0)
        mid_frame();
    else if (argc == 2 && strcmp(argv[1], "tick-sweep") == 0)
        tick_sweep();
    else
        CHECK(false);
    return EXIT_SUCCESS;
}
