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
    FIXTURE_CAPACITY = 32768,
    PAL_FRAME_TICKS = 64 * 312 * 4,
    FIRST_FRAME_DEADLINE = 3 * PAL_FRAME_TICKS,
    READBACK = 0x9000,
    PAD_READBACK = 0x9002,
    PAD2_READBACK = 0x9003,
    PAUSE_READBACK = 0x9004,
    LOCKED_RAM = 0x9005,
    FRESH_PALETTE = 0x9006,
    UNMAPPED_RAM = 0x9007,
    REMAPPED_PALETTE = 0x9008,
    INTERRUPT_COUNT = 0x9009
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

static fixture wrap_cartridge(const fixture *code, uint8_t bank_five)
{
    fixture image = {0};
    const uint8_t bank_one = 0x51, metadata = 0xa5;
    append(&image, "RIFF\0\0\0\0Ams!", 12);
    chunk(&image, "cb05", &bank_five, 1);
    chunk(&image, "cb00", code->bytes, code->size);
    chunk(&image, "cb01", &bank_one, 1);
    chunk(&image, "JUNK", &metadata, 1);
    put_little32(image.bytes + 4, (uint32_t)(image.size - 8));
    return image;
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

    return wrap_cartridge(&code, bank_five);
}

static void store_byte(fixture *code, uint16_t address, uint8_t value)
{
    const uint8_t instructions[] = {
        0x3e, value, 0x32, (uint8_t)address, (uint8_t)(address >> 8)
    };
    append(code, instructions, sizeof(instructions));
}

static void copy_byte(fixture *code, uint16_t source, uint16_t destination)
{
    const uint8_t instructions[] = {
        0x3a, (uint8_t)source, (uint8_t)(source >> 8),
        0x32, (uint8_t)destination, (uint8_t)(destination >> 8)
    };
    append(code, instructions, sizeof(instructions));
}

static void read_matrix(fixture *code, uint8_t row, uint16_t destination)
{
    out_byte(code, 0xf6, 0x40 | row);
    const uint8_t instructions[] = {
        0x01, 0, 0xf4, 0xed, 0x78, /* LD BC,&F400; IN A,(C) */
        0x32, (uint8_t)destination, (uint8_t)(destination >> 8)
    };
    append(code, instructions, sizeof(instructions));
}

static void marker_state(fixture *code, uint16_t source, uint8_t mask, unsigned sprite)
{
    const uint8_t reg = 4 + 8 * sprite;
    const uint8_t update[] = {
        0x3a, (uint8_t)source, (uint8_t)(source >> 8), /* LD A,(row result) */
        0xe6, mask, 0x3e, 0, 0x20, 2, 0x3e, 5, /* AND mask; select hidden or 1× */
        0x32, reg, 0x60 /* LD (magnification),A */
    };
    append(code, update, sizeof(update));
}

static fixture make_asic_cartridge(uint8_t target, bool markers)
{
    fixture code = {0};
    static const uint8_t zeros[256] = {0};
    const uint8_t start[] = {0xf3, 0xc3, 0x00, 0x01}; /* DI; JP &0100 */
    append(&code, start, sizeof(start));
    append(&code, zeros, 0x38 - code.size);
    const uint8_t push_af = 0xf5;
    append(&code, &push_af, 1);
    store_byte(&code, 0x6400, 0xf0); /* IRQ handler: pen 0 becomes bright red */
    store_byte(&code, 0x6401, 0x00);
    if (target == 0) {
        const uint8_t count[] = {
            0x3a, INTERRUPT_COUNT & 255, INTERRUPT_COUNT >> 8, /* LD A,(count) */
            0x3c, 0x32, INTERRUPT_COUNT & 255, INTERRUPT_COUNT >> 8 /* INC A; LD (count),A */
        };
        append(&code, count, sizeof(count));
    }
    const uint8_t reti[] = {0xf1, 0xfb, 0xed, 0x4d}; /* POP AF; EI; RETI */
    append(&code, reti, sizeof(reti));
    append(&code, zeros, 0x100 - code.size);

    const uint8_t initial[] = {0x31, 0x00, 0xbf, 0xed, 0x56}; /* SP=&BF00; IM 1 */
    append(&code, initial, sizeof(initial));
    out_byte(&code, 0x7f, 0xb8); /* Locked: ordinary MRER, no ASIC page */
    store_byte(&code, 0x6400, 0x6a);
    copy_byte(&code, 0x6400, LOCKED_RAM);

    const uint8_t unlock[] = {
        0xff, 0x00, 0xff, 0x77, 0xb3, 0x51, 0xa8, 0xd4, 0x62,
        0x39, 0x9c, 0x46, 0x2b, 0x15, 0x8a, 0xcd, 0xee
    };
    for (size_t i = 0; i < sizeof(unlock); ++i)
        out_byte(&code, 0xbc, unlock[i]);
    out_byte(&code, 0x7f, 0xb8);
    copy_byte(&code, 0x6400, FRESH_PALETTE);
    store_byte(&code, 0x6400, 0xa3); /* Pen 0 RGB AA 99 33 */
    store_byte(&code, 0x6401, 0x09);
    out_byte(&code, 0x7f, 0xa0);
    copy_byte(&code, 0x6400, UNMAPPED_RAM);
    out_byte(&code, 0x7f, 0xb8);
    copy_byte(&code, 0x6400, REMAPPED_PALETTE);

    store_byte(&code, 0x6423, 0x0f); /* Sprite pen 1 green */
    store_byte(&code, 0x6424, 0x0f); /* Sprite pen 2 blue */
    store_byte(&code, 0x4000, 1);    /* Sprite 0, leading texel */
    store_byte(&code, 0x6002, 12);
    store_byte(&code, 0x6004, 9);    /* 2× horizontal, 1× vertical */
    store_byte(&code, 0x4100, 2);    /* Sprite 1, overlapping at rest */
    store_byte(&code, 0x6008, 24);
    store_byte(&code, 0x600a, 12);
    store_byte(&code, 0x600c, 5);
    store_byte(&code, 0x4201, 2);    /* Sprite 2, visible second texel */
    store_byte(&code, 0x6010, 0xff);
    store_byte(&code, 0x6011, 3);    /* X = -1 in the ASIC coordinate field */
    store_byte(&code, 0x6012, 12);
    store_byte(&code, 0x6014, 5);
    if (markers) {
        for (unsigned i = 0; i < 5; ++i) {
            const unsigned sprite = i + 3;
            store_byte(&code, (uint16_t)(0x4000 + 256 * sprite), 1);
            store_byte(&code, (uint16_t)(0x6000 + 8 * sprite), (uint8_t)(80 + 16 * i));
            store_byte(&code, (uint16_t)(0x6002 + 8 * sprite), 16);
        }
    }

    out_byte(&code, 0x7f, 0x82);
    crtc_write(&code, 0, 63);
    crtc_write(&code, 2, 46);
    crtc_write(&code, 3, 0x8e);
    crtc_write(&code, 4, 38);
    crtc_write(&code, 7, 30);
    crtc_write(&code, 9, 7);
    crtc_write(&code, 12, 0x30);
    crtc_write(&code, 1, 40);
    crtc_write(&code, 6, 25);
    out_byte(&code, 0xf7, 0x82);
    ay_select(&code, 14);
    out_byte(&code, 0xf7, 0x92);
    const uint8_t wait_vsync[] = {
        0x01, 0x00, 0xf5, /* PPI port B */
        0xed, 0x78, 0xe6, 1, 0x28, 0xfa /* IN A,(C); AND 1; JR Z back */
    };
    append(&code, wait_vsync, sizeof(wait_vsync));
    out_byte(&code, 0x7f, 0x92); /* Clear any pending legacy IRQ and reset its divider. */
    store_byte(&code, 0x6800, target);
    const uint8_t enable_irq = 0xfb;
    append(&code, &enable_irq, 1);
    const uint16_t poll = (uint16_t)code.size;
    read_matrix(&code, 9, PAD_READBACK);
    const uint8_t move_sprite[] = {
        0xe6, 4, 0x3e, 24, 0x20, 2, 0x3e, 40, 0x32, 0x00, 0x60
    }; /* AND 4; LD A,24; JR NZ,+2; LD A,40; LD (&6000),A */
    append(&code, move_sprite, sizeof(move_sprite));
    read_matrix(&code, 6, PAD2_READBACK);
    read_matrix(&code, 3, PAUSE_READBACK);
    if (markers) {
        marker_state(&code, PAD_READBACK, 0x10, 3);
        marker_state(&code, PAD_READBACK, 0x20, 4);
        marker_state(&code, PAD2_READBACK, 0x10, 5);
        marker_state(&code, PAD2_READBACK, 0x20, 6);
        marker_state(&code, PAUSE_READBACK, 0x08, 7);
    }
    const uint8_t loop[] = {0xc3, (uint8_t)poll, (uint8_t)(poll >> 8)};
    append(&code, loop, sizeof(loop));
    return wrap_cartridge(&code, 0);
}

static void update_marker_bit(fixture *code, uint8_t bit, uint16_t address)
{
    const uint8_t test[] = {
        0x3a, 0x00, 0x90,          /* LD A,(progress) */
        0xe6, bit,                 /* AND bit */
        0x3e, 0xff,                /* LD A,&FF paints the marker cell */
        0x20, 2,                   /* JR NZ,+2 */
        0x3e, 0                    /* LD A,0 */
    };
    append(code, test, sizeof(test));
    for (unsigned raster = 0; raster < 8; ++raster) {
        const uint16_t row_address = (uint16_t)(address + (raster << 11));
        const uint8_t write[] = {0x32, (uint8_t)row_address, (uint8_t)(row_address >> 8)};
        append(code, write, sizeof(write));
    }
}

static size_t append_jump(fixture *code, uint8_t opcode)
{
    const uint8_t jump[] = {opcode, 0, 0};
    append(code, jump, sizeof(jump));
    return code->size - 2;
}

static void patch_jump(fixture *code, size_t operand, size_t destination)
{
    CHECK(destination <= UINT16_MAX && operand + 1 < code->size);
    code->bytes[operand] = (uint8_t)destination;
    code->bytes[operand + 1] = (uint8_t)(destination >> 8);
}

static fixture wrap_timing_cartridge(const fixture *code)
{
    fixture image = {0};
    uint8_t bank[16384] = {0};
    CHECK(code->size <= sizeof(bank));
    memcpy(bank, code->bytes, code->size);
    append(&image, "RIFF\0\0\0\0AMS!", 12);
    chunk(&image, "cb00", bank, sizeof(bank));
    put_little32(image.bytes + 4, (uint32_t)(image.size - 8));
    return image;
}

static fixture make_timing_cartridge(void)
{
    fixture code = {0};
    const uint8_t start[] = {
        0xf3,                          /* DI */
        0x01, 0x00, 0xdf,             /* LD BC,&DF00 */
        0x3e, 0x81, 0xed, 0x79        /* Map physical bank one */
    };
    append(&code, start, sizeof(start));
    out_byte(&code, 0x7f, 0x8a);       /* Mode 2, upper ROM disabled for video RAM */
    out_byte(&code, 0x7f, 0x00); out_byte(&code, 0x7f, 0x54); /* Black */
    out_byte(&code, 0x7f, 0x01); out_byte(&code, 0x7f, 0x4c); /* Bright red */
    crtc_write(&code, 0, 63);          /* 64 characters per line */
    crtc_write(&code, 1, 40);          /* 640 visible dots */
    crtc_write(&code, 2, 40);
    crtc_write(&code, 3, 0x10);        /* One scanline of VSYNC */
    crtc_write(&code, 4, 39);          /* 40 rows */
    crtc_write(&code, 5, 0);           /* No vertical adjustment */
    crtc_write(&code, 6, 25);          /* 200 visible scanlines */
    crtc_write(&code, 7, 30);          /* VSYNC begins at line 240 */
    crtc_write(&code, 9, 7);           /* Eight scanlines per row */
    crtc_write(&code, 12, 0x30);       /* Video at &C000 */

    const uint8_t clear_video_ram[] = {
        0x3e, 0x00,                   /* LD A,0 */
        0x32, 0x00, 0xc0,             /* LD (&C000),A */
        0x21, 0x00, 0xc0,             /* LD HL,&C000 */
        0x11, 0x01, 0xc0,             /* LD DE,&C001 */
        0x01, 0xff, 0x3f,             /* LD BC,&3FFF */
        0xed, 0xb0                    /* LDIR fills the visible screen RAM */
    };
    append(&code, clear_video_ram, sizeof(clear_video_ram));

    out_byte(&code, 0xf7, 0x82);       /* PPI A output, B input, C output */
    ay_select(&code, 14);
    out_byte(&code, 0xf6, 0x49);       /* AY switch matrix, row 9 */
    out_byte(&code, 0xf7, 0x92);       /* PPI A input */

    store_byte(&code, 0x9000, 0);      /* Non-wrapping progress for this run */
    store_byte(&code, 0x9001, 0);      /* Sampled Fire 1 witness */
    for (unsigned bit = 0; bit < 6; ++bit)
        store_byte(&code, (uint16_t)(0xc000 + 2 * bit), 0);
    store_byte(&code, 0xc00c, 0);     /* Fire 1 marker */
    /* Stable eight-cell, five-red-bar signature at x=160..279. */
    static const uint8_t signature[] = {0xff, 0x00, 0xff, 0xff, 0x00, 0xff, 0xff, 0x00};
    for (unsigned raster = 0; raster < 8; ++raster) {
        for (unsigned i = 0; i < sizeof(signature); ++i) {
            const uint16_t address = (uint16_t)(0xc014 + (raster << 11) + 2 * i);
            store_byte(&code, address, signature[i]);
        }
    }

    const uint8_t port_b[] = {0x01, 0x00, 0xf5}; /* LD BC,&F500 */
    append(&code, port_b, sizeof(port_b));
    const size_t wait_low = code.size;
    const uint8_t read_vsync[] = {0xed, 0x78, 0xe6, 0x01}; /* IN A,(C); AND 1 */
    append(&code, read_vsync, sizeof(read_vsync));
    const size_t repeat_high = append_jump(&code, 0xc2); /* JP NZ,wait_low */
    const size_t wait_high = code.size;
    append(&code, read_vsync, sizeof(read_vsync));
    const size_t repeat_low = append_jump(&code, 0xca); /* JP Z,wait_high */

    const uint8_t read_fire[] = {
        0x01, 0x00, 0xf4, 0xed, 0x78, /* LD BC,&F400; IN A,(C) */
        0xe6, 0x10                    /* Fire 1 is active low on bit 4 */
    };
    append(&code, read_fire, sizeof(read_fire));
    const size_t released_jump = append_jump(&code, 0xca); /* JP Z,pressed */
    store_byte(&code, 0x9001, 0);    /* Released witness */
    const size_t display_jump = append_jump(&code, 0xc3); /* JP display */
    const size_t pressed = code.size;
    store_byte(&code, 0x9001, 1);
    const uint8_t increment[] = {0x3a, 0x00, 0x90, 0x3c, 0x32, 0x00, 0x90};
    append(&code, increment, sizeof(increment));
    const size_t display = code.size;
    patch_jump(&code, released_jump, pressed);
    patch_jump(&code, display_jump, display);

    const uint8_t marker_fire[] = {
        0x3a, 0x01, 0x90, 0xe6, 0x01,
        0x3e, 0xff, 0x20, 2, 0x3e, 0
    };
    append(&code, marker_fire, sizeof(marker_fire));
    for (unsigned raster = 0; raster < 8; ++raster) {
        const uint16_t address = (uint16_t)(0xc00c + (raster << 11));
        const uint8_t write[] = {0x32, (uint8_t)address, (uint8_t)(address >> 8)};
        append(&code, write, sizeof(write));
    }
    for (unsigned bit = 0; bit < 6; ++bit)
        update_marker_bit(&code, (uint8_t)(1u << bit), (uint16_t)(0xc000 + 2 * bit));
    const uint8_t restore_port_b[] = {0x01, 0x00, 0xf5};
    append(&code, restore_port_b, sizeof(restore_port_b));
    const size_t loop_jump = append_jump(&code, 0xc3);
    patch_jump(&code, repeat_high, wait_low);
    patch_jump(&code, repeat_low, wait_high);
    patch_jump(&code, loop_jump, wait_low);
    return wrap_timing_cartridge(&code);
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

static void expect_pixel(const gx4000_frame *frame, unsigned x, unsigned y,
                         uint8_t r, uint8_t g, uint8_t b)
{
    const uint8_t *rgb = frame->rgb + y * frame->stride + x * 3;
    if (rgb[0] != r || rgb[1] != g || rgb[2] != b) {
        fprintf(stderr, "pixel (%u,%u) got %02x%02x%02x, expected %02x%02x%02x\n",
                x, y, (unsigned)rgb[0], (unsigned)rgb[1], (unsigned)rgb[2],
                (unsigned)r, (unsigned)g, (unsigned)b);
        exit(EXIT_FAILURE);
    }
}

static void expect_switches(gx4000 *machine, uint8_t p1, uint8_t p2, bool pause,
                            uint8_t row9, uint8_t row6, uint8_t row3)
{
    const uint64_t now = gx4000_diagnostic_ticks(machine);
    gx4000_set_input(machine, p1, p2, pause);
    CHECK(gx4000_advance(machine, 1024));
    CHECK(gx4000_diagnostic_ticks(machine) == now + 1024);
    CHECK(gx4000_diagnostic_ram(machine, PAD_READBACK) == row9);
    CHECK(gx4000_diagnostic_ram(machine, PAD2_READBACK) == row6);
    CHECK(gx4000_diagnostic_ram(machine, PAUSE_READBACK) == row3);
}

static void expect_irq(gx4000 *machine, const gx4000_frame *frame, unsigned target)
{
    const gx4000_raster_irq irq = gx4000_diagnostic_irq(machine);
    const uint64_t expected_offset = 256u * target + 184u;
    if (irq.asserted != irq.frame_start + expected_offset ||
        irq.line != target || irq.character != 46) {
        fprintf(stderr, "raster IRQ leading edge: target=%u got line=%u character=%u offset=%llu\n",
                target, irq.line, irq.character,
                (unsigned long long)(irq.asserted - irq.frame_start));
        exit(EXIT_FAILURE);
    }
    CHECK(irq.acknowledged > irq.asserted);
    CHECK(irq.acknowledged < irq.frame_start + 256u * (target + 1));
    expect_pixel(frame, 0, target, 170, 153, 51);
    expect_pixel(frame, 639, target, 170, 153, 51);
    expect_pixel(frame, 0, target + 1, 255, 0, 0);
    expect_pixel(frame, 639, target + 1, 255, 0, 0);
    printf("PRI %u: HSYNC at frame offset %llu, CPU ack after %llu ticks, color from line %u\n",
           target, (unsigned long long)expected_offset,
           (unsigned long long)(irq.acknowledged - irq.asserted), target + 1);
}

static void asic_test(void)
{
    const fixture first = make_asic_cartridge(22, false);
    const fixture second = make_asic_cartridge(23, false);
    gx4000 *machine = boot(&first);
    gx4000_frame frame;
    first_frame(machine, &frame);
    expect_irq(machine, &frame, 22);
    CHECK(gx4000_diagnostic_ram(machine, LOCKED_RAM) == 0x6a);
    CHECK(gx4000_diagnostic_ram(machine, FRESH_PALETTE) == 0);
    CHECK(gx4000_diagnostic_ram(machine, UNMAPPED_RAM) == 0x6a);
    CHECK(gx4000_diagnostic_ram(machine, REMAPPED_PALETTE) == 0xa3);
    expect_pixel(&frame, 0, 12, 0, 0, 255);    /* Clipped sprite 2 */
    expect_pixel(&frame, 24, 12, 0, 255, 0);  /* Sprite 0 over sprite 1 */
    expect_pixel(&frame, 25, 12, 0, 255, 0);  /* Double-width first texel */
    expect_pixel(&frame, 26, 12, 170, 153, 51); /* Transparent second texel */
    expect_pixel(&frame, 24, 13, 170, 153, 51); /* Single-height first row */

    expect_switches(machine, 0, 0, false, 0xff, 0xff, 0xff);
    static const uint8_t buttons[] = {
        GX4000_PAD_UP, GX4000_PAD_DOWN, GX4000_PAD_LEFT,
        GX4000_PAD_RIGHT, GX4000_PAD_FIRE_1, GX4000_PAD_FIRE_2
    };
    static const uint8_t active_low[] = {0xfe, 0xfd, 0xfb, 0xf7, 0xef, 0xdf};
    for (size_t i = 0; i < sizeof(buttons); ++i) {
        expect_switches(machine, buttons[i], 0, false, active_low[i], 0xff, 0xff);
        expect_switches(machine, 0, buttons[i], false, 0xff, active_low[i], 0xff);
    }
    expect_switches(machine, 0, 0, true, 0xff, 0xff, 0xf7);
    expect_switches(machine, GX4000_PAD_LEFT, 0, false, 0xfb, 0xff, 0xff);
    CHECK(gx4000_advance(machine, 2 * PAL_FRAME_TICKS));
    CHECK(gx4000_get_frame(machine, &frame));
    expect_pixel(&frame, 24, 12, 0, 0, 255); /* Second sprite exposed */
    expect_pixel(&frame, 40, 12, 0, 255, 0); /* First sprite moved */

    CHECK(gx4000_load(machine, second.bytes, second.size) == GX4000_OK);
    first_frame(machine, &frame);
    expect_irq(machine, &frame, 23);
    gx4000_destroy(machine);
}

static void legacy_irq_test(void)
{
    const fixture image = make_asic_cartridge(0, false);
    gx4000 *machine = boot(&image);
    gx4000_frame frame;
    first_frame(machine, &frame);
    const gx4000_raster_irq before = gx4000_diagnostic_irq(machine);
    /* VSYNC starts on line 240. Its second falling HSYNC is on line 241.
     * The next 52 falling edges end on line 293, at character 46 + 14. */
    CHECK(before.line == 293 && before.character == 60);
    CHECK(before.asserted == before.frame_start + 293u * 256 + 60u * 4);
    CHECK(before.acknowledged > before.asserted);
    const uint8_t count = gx4000_diagnostic_ram(machine, INTERRUPT_COUNT);
    CHECK(count != 0);
    CHECK(gx4000_advance(machine, 35u * 256));
    const gx4000_raster_irq after = gx4000_diagnostic_irq(machine);
    CHECK(after.line == 33 && after.character == 60);
    CHECK(after.asserted - before.asserted == 52u * 256);
    CHECK(gx4000_diagnostic_ram(machine, INTERRUPT_COUNT) == count + 1);
    gx4000_destroy(machine);
}

static void emit(const fixture *image, const char *path)
{
    FILE *file = fopen(path, "wb");
    CHECK(file != NULL);
    const size_t written = fwrite(image->bytes, 1, image->size, file);
    const int closed = fclose(file);
    CHECK(written == image->size && closed == 0);
}

int main(int argc, char **argv)
{
    if (argc == 3 && strcmp(argv[1], "emit-av") == 0) {
        const fixture image = make_cartridge(0xb5, 0x80);
        emit(&image, argv[2]);
        return EXIT_SUCCESS;
    }
    if (argc == 3 && strcmp(argv[1], "emit-asic") == 0) {
        const fixture image = make_asic_cartridge(22, true);
        emit(&image, argv[2]);
        return EXIT_SUCCESS;
    }
    if (argc == 3 && strcmp(argv[1], "emit-timing") == 0) {
        const fixture image = make_timing_cartridge();
        emit(&image, argv[2]);
        return EXIT_SUCCESS;
    }
    CHECK(argc == 2);
    if (strcmp(argv[1], "boot") == 0)
        boot_test();
    else if (strcmp(argv[1], "refusal") == 0)
        refusal_test();
    else if (strcmp(argv[1], "av") == 0)
        av_test();
    else if (strcmp(argv[1], "asic") == 0)
        asic_test();
    else if (strcmp(argv[1], "legacy-irq") == 0)
        legacy_irq_test();
    else
        CHECK(false);
    return EXIT_SUCCESS;
}
