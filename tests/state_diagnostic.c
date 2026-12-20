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
    put_be(state + GX4000_STATE_SIZE - STATE_CRC_BYTES, 4,
           crc32_test(state, GX4000_STATE_SIZE - STATE_CRC_BYTES));
}

/* A refused load must leave the machine byte-identical. */
static void expect_refusal(gx4000 *machine, const uint8_t *state,
                           gx4000_status expected)
{
    uint8_t *before = malloc(GX4000_STATE_SIZE);
    uint8_t *after = malloc(GX4000_STATE_SIZE);
    CHECK(before != NULL && after != NULL);
    CHECK(gx4000_save_state(machine, before, GX4000_STATE_SIZE) == GX4000_OK);
    CHECK(gx4000_load_state(machine, state, GX4000_STATE_SIZE) == expected);
    CHECK(gx4000_save_state(machine, after, GX4000_STATE_SIZE) == GX4000_OK);
    CHECK(memcmp(before, after, GX4000_STATE_SIZE) == 0);
    free(before);
    free(after);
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

    /* One memory-safety bound end to end: 1709 is outside the decoder's
     * contiguous 0..1708 domain. The test-local CRC is recomputed so the
     * checksum cannot mask the field check. */
    memcpy(patched, valid, GX4000_STATE_SIZE);
    patch_field(patched, "z80.step", 0, 0, 0, 2, 1709);
    expect_refusal(machine, patched, GX4000_STATE_FIELD);

    /* The documented maximum itself is accepted. */
    memcpy(patched, valid, GX4000_STATE_SIZE);
    patch_field(patched, "z80.step", 0, 0, 0, 2, 1708);
    CHECK(gx4000_load_state(machine, patched, GX4000_STATE_SIZE) == GX4000_OK);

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
