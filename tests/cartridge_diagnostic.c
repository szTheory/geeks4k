#include "geeks4k/gx4000.h"
#include "diagnostic.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(condition)                                                     \
    do {                                                                     \
        if (!(condition)) {                                                  \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #condition);   \
            exit(EXIT_FAILURE);                                              \
        }                                                                    \
    } while (0)

enum {
    FIXTURE_CAPACITY = 512,
    PAL_FRAME_TICKS = 64 * 312 * 4,
    FIRST_FRAME_DEADLINE = 3 * PAL_FRAME_TICKS,
    READBACK = 0x9000,
    PAD_READBACK = 0x9002
};

typedef struct {
    uint8_t bytes[FIXTURE_CAPACITY];
    size_t size;
} fixture;

static void put_little32(uint8_t *destination, uint32_t value)
{
    for (unsigned i = 0; i < 4; ++i)
        destination[i] = (uint8_t)(value >> (8 * i));
}

static void append(fixture *output, const void *bytes, size_t size)
{
    CHECK(size <= sizeof(output->bytes) - output->size);
    memcpy(output->bytes + output->size, bytes, size);
    output->size += size;
}

static void chunk(fixture *output, const char *name, const void *payload, size_t size)
{
    uint8_t length[4];
    put_little32(length, (uint32_t)size);
    append(output, name, 4);
    append(output, length, 4);
    append(output, payload, size);
    if ((size & 1) != 0) {
        const uint8_t pad = 0;
        append(output, &pad, 1);
    }
}

static void crtc_write(fixture *code, uint8_t reg, uint8_t value)
{
    const uint8_t instructions[] = {
        0x01, 0x00, 0xbc, /* LD BC,&BC00 */
        0x3e, reg, 0xed, 0x79,    /* LD A,reg; OUT (C),A */
        0x04,                     /* INC B, to &BD00 */
        0x3e, value, 0xed, 0x79  /* LD A,value; OUT (C),A */
    };
    append(code, instructions, sizeof(instructions));
}

static void out_byte(fixture *code, uint8_t high_port, uint8_t value)
{
    const uint8_t instructions[] = {
        0x01, 0x00, high_port, 0x3e, value, 0xed, 0x79
    };
    append(code, instructions, sizeof(instructions));
}

static void ay_select(fixture *code, uint8_t reg)
{
    out_byte(code, 0xf4, reg);
    out_byte(code, 0xf6, 0xc0);
    out_byte(code, 0xf6, 0);
}

static void ay_write(fixture *code, uint8_t reg, uint8_t value)
{
    ay_select(code, reg);
    out_byte(code, 0xf4, value);
    out_byte(code, 0xf6, 0x80);
    out_byte(code, 0xf6, 0);
}

static fixture make_cartridge(uint8_t bank_five, uint8_t pixel_byte)
{
    fixture code = {0};
    const uint8_t start[] = {
        0xf3,                    /* DI */
        0x01, 0x00, 0xdf,        /* LD BC,&DF00 */
        0x3e, 0x81, 0xed, 0x79,  /* Map physical bank 1 at &C000 */
        0x3a, 0x00, 0xc0,        /* LD A,(&C000) */
        0x32, 0x00, 0x90,        /* LD (&9000),A */
        0x3e, 0x85, 0xed, 0x79,  /* Map physical bank 5 */
        0x3a, 0x00, 0xc0,
        0x32, 0x01, 0x90,
        0x3e, pixel_byte,
        0x32, 0x00, 0xc0         /* Write through upper ROM to video RAM */
    };
    append(&code, start, sizeof(start));
    out_byte(&code, 0x7f, 0x82); /* Mode 2, both ROM windows enabled */
    out_byte(&code, 0x7f, 0);    /* Pen 0 */
    out_byte(&code, 0x7f, 0x54); /* Black */
    out_byte(&code, 0x7f, 1);    /* Pen 1 */
    out_byte(&code, 0x7f, 0x4c); /* Bright red */
    crtc_write(&code, 0, 63);    /* 64 characters per line */
    crtc_write(&code, 4, 38);    /* 39 character rows per frame */
    crtc_write(&code, 9, 7);     /* 8 scanlines per character row */
    crtc_write(&code, 12, 0x30); /* Video at &C000 */
    crtc_write(&code, 1, 40);    /* 640 mode-2 visible dots */
    crtc_write(&code, 6, 25);    /* 200 displayed scanlines */
    out_byte(&code, 0xf7, 0x82); /* PPI A output, B input, C output */
    ay_write(&code, 0, 125);    /* 1 MHz / (16 * 125) = 500 Hz */
    ay_write(&code, 7, 0x3e);   /* Tone A only, noise off, port A input */
    ay_write(&code, 8, 15);     /* Fixed maximum volume on A */
    ay_select(&code, 14);       /* AY port A, the switch matrix */
    out_byte(&code, 0xf7, 0x92); /* PPI A input */
    out_byte(&code, 0xf6, 0x49); /* AY read, keyboard row 9 */
    const uint16_t poll = (uint16_t)code.size;
    const uint8_t read_pad[] = {
        0x01, 0x00, 0xf4,                        /* LD BC,&F400 */
        0xed, 0x78,                              /* IN A,(C) */
        0x32, PAD_READBACK & 255, PAD_READBACK >> 8, /* LD (&9002),A */
        0xc3, (uint8_t)poll, (uint8_t)(poll >> 8)  /* JP poll */
    };
    append(&code, read_pad, sizeof(read_pad));

    fixture image = {0};
    const uint8_t bank_one = 0x51, metadata = 0xa5;
    append(&image, "RIFF\0\0\0\0Ams!", 12);
    chunk(&image, "cb05", &bank_five, 1);
    chunk(&image, "cb00", code.bytes, code.size);
    chunk(&image, "cb01", &bank_one, 1);
    chunk(&image, "JUNK", &metadata, 1);
    put_little32(image.bytes + 4, (uint32_t)(image.size - 8));
    return image;
}

static gx4000 *boot(const fixture *image)
{
    gx4000 *machine = gx4000_create();
    CHECK(machine != NULL);
    CHECK(gx4000_load(machine, image->bytes, image->size) == GX4000_OK);
    return machine;
}

static void first_frame(gx4000 *machine, gx4000_frame *frame)
{
    CHECK(!gx4000_get_frame(machine, frame));
    uint32_t elapsed = 0;
    while (!gx4000_get_frame(machine, frame) && elapsed < FIRST_FRAME_DEADLINE) {
        CHECK(gx4000_advance(machine, 4));
        elapsed += 4;
    }
    CHECK(gx4000_get_frame(machine, frame));
    CHECK(frame->number == 1);
    CHECK(frame->width == 640 && frame->height == 200 && frame->stride == 1920);
}

static void same_trace(const gx4000_fetch *left, const gx4000_fetch *right, size_t count)
{
    for (size_t i = 0; i < count; ++i) {
        CHECK(left[i].tick == right[i].tick);
        CHECK(left[i].address == right[i].address);
        CHECK(left[i].opcode == right[i].opcode);
    }
}

static void boot_test(void)
{
    static const uint8_t red_black[] = {255, 0, 0, 0, 0, 0};
    static const uint8_t black_red[] = {0, 0, 0, 255, 0, 0};
    static uint8_t frame_copy[640 * 200 * 3];
    gx4000_fetch trace[GX4000_TRACE_LENGTH], repeat[GX4000_TRACE_LENGTH];
    fixture image = make_cartridge(0xb5, 0x80);

    gx4000 *machine = boot(&image);
    gx4000_frame frame;
    first_frame(machine, &frame);
    CHECK(gx4000_diagnostic_fetches(machine, trace) == GX4000_TRACE_LENGTH);
    CHECK(trace[0].tick == 0 && trace[0].address == 0 && trace[0].opcode == 0xf3);
    CHECK(trace[1].tick == 4 && trace[1].address == 1 && trace[1].opcode == 0x01);
    CHECK(gx4000_diagnostic_ram(machine, READBACK) == 0x51);
    CHECK(gx4000_diagnostic_ram(machine, READBACK + 1) == 0xb5);
    CHECK(memcmp(frame.rgb, red_black, sizeof(red_black)) == 0);
    memcpy(frame_copy, frame.rgb, sizeof(frame_copy));
    const uint64_t tick = gx4000_diagnostic_ticks(machine);

    CHECK(gx4000_reset(machine));
    first_frame(machine, &frame);
    CHECK(gx4000_diagnostic_fetches(machine, repeat) == GX4000_TRACE_LENGTH);
    same_trace(trace, repeat, GX4000_TRACE_LENGTH);
    CHECK(gx4000_diagnostic_ticks(machine) == tick);
    CHECK(memcmp(frame.rgb, frame_copy, sizeof(frame_copy)) == 0);

    image = make_cartridge(0x27, 0x40);
    CHECK(gx4000_load(machine, image.bytes, image.size) == GX4000_OK);
    first_frame(machine, &frame);
    CHECK(gx4000_diagnostic_ram(machine, READBACK) == 0x51);
    CHECK(gx4000_diagnostic_ram(machine, READBACK + 1) == 0x27);
    CHECK(memcmp(frame.rgb, black_red, sizeof(black_red)) == 0);
    printf("reset fetch %04x=%02x, first frame at tick %llu; banks and RGB verified\n",
           (unsigned)trace[0].address, (unsigned)trace[0].opcode,
           (unsigned long long)tick);
    gx4000_destroy(machine);
}

static void refusals(gx4000 *machine, const fixture *good)
{
    CHECK(gx4000_load(machine, NULL, 0) == GX4000_NO_CARTRIDGE);
    CHECK(gx4000_load(machine, NULL, 1) == GX4000_MALFORMED_CARTRIDGE);
    for (size_t end = 0; end < good->size; ++end)
        CHECK(gx4000_load(machine, good->bytes, end) == GX4000_MALFORMED_CARTRIDGE);

    fixture changed = *good;
    memcpy(changed.bytes + 8, "WAVE", 4);
    CHECK(gx4000_load(machine, changed.bytes, changed.size) == GX4000_UNSUPPORTED_CARTRIDGE);
    changed = *good;
    memcpy(changed.bytes + 12, "cb32", 4);
    CHECK(gx4000_load(machine, changed.bytes, changed.size) == GX4000_UNSUPPORTED_CARTRIDGE);
    changed = *good;
    memcpy(changed.bytes + 12, "cb00", 4);
    CHECK(gx4000_load(machine, changed.bytes, changed.size) == GX4000_MALFORMED_CARTRIDGE);
    changed = *good;
    put_little32(changed.bytes + 16, UINT32_MAX);
    CHECK(gx4000_load(machine, changed.bytes, changed.size) == GX4000_MALFORMED_CARTRIDGE);
    changed = *good;
    --changed.size;
    put_little32(changed.bytes + 4, (uint32_t)(changed.size - 8));
    CHECK(gx4000_load(machine, changed.bytes, changed.size) == GX4000_MALFORMED_CARTRIDGE);

    fixture bad_bank = {0};
    static const uint8_t oversized[16385] = {0xf3};
    uint8_t large_image[12 + 8 + sizeof(oversized) + 1];
    memcpy(large_image, "RIFF\0\0\0\0Ams!cb00", 16);
    put_little32(large_image + 4, (uint32_t)(sizeof(large_image) - 8));
    put_little32(large_image + 16, sizeof(oversized));
    memcpy(large_image + 20, oversized, sizeof(oversized));
    large_image[sizeof(large_image) - 1] = 0;
    CHECK(gx4000_load(machine, large_image, sizeof(large_image)) == GX4000_MALFORMED_CARTRIDGE);

    append(&bad_bank, "RIFF\0\0\0\0Ams!", 12);
    const uint8_t payload = 0xf3;
    chunk(&bad_bank, "cb01", &payload, 1);
    put_little32(bad_bank.bytes + 4, (uint32_t)(bad_bank.size - 8));
    CHECK(gx4000_load(machine, bad_bank.bytes, bad_bank.size) == GX4000_MALFORMED_CARTRIDGE);
}

static void refusal_test(void)
{
    fixture image = make_cartridge(0xb5, 0x80);
    memcpy(image.bytes + 8, "AMS!", 4);
    gx4000 *control = boot(&image), *machine = boot(&image);
    CHECK(gx4000_advance(control, 39));
    CHECK(gx4000_advance(machine, 39));
    refusals(machine, &image);
    CHECK(gx4000_diagnostic_ticks(machine) == 39);
    CHECK(gx4000_advance(control, FIRST_FRAME_DEADLINE));
    CHECK(gx4000_advance(machine, FIRST_FRAME_DEADLINE));

    gx4000_fetch a[GX4000_TRACE_LENGTH], b[GX4000_TRACE_LENGTH];
    CHECK(gx4000_diagnostic_fetches(control, a) == GX4000_TRACE_LENGTH);
    CHECK(gx4000_diagnostic_fetches(machine, b) == GX4000_TRACE_LENGTH);
    same_trace(a, b, GX4000_TRACE_LENGTH);
    gx4000_frame left, right;
    CHECK(gx4000_get_frame(control, &left) && gx4000_get_frame(machine, &right));
    CHECK(left.number == right.number);
    CHECK(gx4000_diagnostic_ticks(control) == gx4000_diagnostic_ticks(machine));
    CHECK(memcmp(left.rgb, right.rgb, left.stride * left.height) == 0);
    CHECK(gx4000_diagnostic_ram(control, READBACK + 1) ==
          gx4000_diagnostic_ram(machine, READBACK + 1));
    gx4000_destroy(control);
    gx4000_destroy(machine);
}

static void av_test(void)
{
    enum { TICKS = 200000, SAMPLES = 2400 };
    const fixture image = make_cartridge(0xb5, 0x80);
    int16_t first[SAMPLES], second[SAMPLES];
    gx4000 *whole = boot(&image), *partitioned = boot(&image);
    gx4000_set_pad(whole, GX4000_PAD_LEFT);
    gx4000_set_pad(partitioned, GX4000_PAD_LEFT);

    size_t count = 0;
    CHECK(gx4000_advance_audio(whole, 0, NULL, 0, &count) && count == 0);
    CHECK(!gx4000_advance_audio(whole, TICKS, first, SAMPLES - 1, &count));
    CHECK(gx4000_diagnostic_ticks(whole) == 0);
    CHECK(gx4000_advance_audio(whole, TICKS, first, SAMPLES, &count));
    CHECK(count == SAMPLES);
    size_t used = 0;
    const uint32_t partitions[] = {83, 1, 15031, 65001, TICKS - 80116};
    for (size_t i = 0; i < sizeof(partitions) / sizeof(*partitions); ++i) {
        CHECK(gx4000_advance_audio(partitioned, partitions[i], second + used,
                                   SAMPLES - used, &count));
        used += count;
        if (i == 2)
            refusals(partitioned, &image);
    }

    CHECK(used == SAMPLES && memcmp(first, second, sizeof(first)) == 0);
    CHECK(gx4000_diagnostic_ticks(whole) == TICKS);
    CHECK(gx4000_diagnostic_ticks(partitioned) == TICKS);
    CHECK(gx4000_diagnostic_ram(whole, PAD_READBACK) == 0xfb);
    CHECK(gx4000_diagnostic_ram(partitioned, PAD_READBACK) == 0xfb);
    gx4000_fetch a[GX4000_TRACE_LENGTH], b[GX4000_TRACE_LENGTH];
    CHECK(gx4000_diagnostic_fetches(whole, a) == GX4000_TRACE_LENGTH);
    CHECK(gx4000_diagnostic_fetches(partitioned, b) == GX4000_TRACE_LENGTH);
    same_trace(a, b, GX4000_TRACE_LENGTH);
    gx4000_frame left, right;
    CHECK(gx4000_get_frame(whole, &left) && gx4000_get_frame(partitioned, &right));
    CHECK(left.number == right.number);
    CHECK(memcmp(left.rgb, right.rgb, left.stride * left.height) == 0);

    /* A 20 ms settled window has 20 sign changes at 500 Hz. */
    unsigned transitions = 0;
    for (unsigned i = 481; i <= 1440; ++i) {
        CHECK(first[i] == -4930 || first[i] == 4930);
        if ((first[i] < 0) != (first[i - 1] < 0))
            ++transitions;
    }
    CHECK(transitions == 20);
    gx4000_set_pad(whole, 0);
    CHECK(gx4000_advance(whole, 200));
    CHECK(gx4000_diagnostic_ram(whole, PAD_READBACK) == 0xff);
    printf("active-low pad and inferred 500 Hz tone verified; %zu partitioned samples agree\n", used);
    gx4000_destroy(whole);
    gx4000_destroy(partitioned);
}

int main(int argc, char **argv)
{
    CHECK(argc == 2);
    if (strcmp(argv[1], "boot") == 0)
        boot_test();
    else if (strcmp(argv[1], "refusal") == 0)
        refusal_test();
    else if (strcmp(argv[1], "av") == 0)
        av_test();
    else
        CHECK(false);
    return EXIT_SUCCESS;
}
