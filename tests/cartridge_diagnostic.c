#include "geeks4k/gx4000.h"
#include "diagnostic.h"
#include "asic.h"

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
    AY_RUNS = 32,
    PAL_FRAME_TICKS = 64 * 312 * 4,
    AY_CAPTURE_TICKS = AY_RUNS * PAL_FRAME_TICKS,
    AY_WRITE_TICKS = 6 * 36,
    FIRST_FRAME_DEADLINE = 3 * PAL_FRAME_TICKS,
    AY_MARKER = 0x9100,
    DMA_MARKER = 0x9110,
    DMA_ACTIVE = 0x9111,
    DMA_INACTIVE = 0x9112,
    DMA_RESUMED = 0x9113,
    DMA_FINISHED = 0x9114,
    DMA_SELECTED_AY = 0x9115,
    DMA_LINE_TICKS = 64 * 4,
    DMA_MUTE_COMMAND = 32,
    DMA_CAPTURE_TICKS = 4 * PAL_FRAME_TICKS,
    DMA_LIST_STATUS = 0x9120,
    DMA_LIST_STATUSES = 5,
    DMA_LIST_SEGMENTS = 3,
    DMA_LIST_CAPTURE_TICKS = 20 * PAL_FRAME_TICKS,
    DMA_CHANNELS_STATUS = 0x9130,
    DMA_CHANNELS_STATUS_BYTES = 11,
    DMA_CHANNELS_MARKERS = 6,
    DMA_CHANNELS_LOADS0 = 50,
    DMA_CHANNELS_LOADS1 = 32,
    DMA_CHANNELS_LOADS2 = 36,
    DMA_CHANNELS_WAIT = 100,
    DMA_CHANNELS_PAD = 12,
    DMA_CHANNELS_CAPTURE_TICKS = 4 * PAL_FRAME_TICKS,
    SCROLL_STAGE = 0x3000,
    SCROLL_LANDED = 0x3001,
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

#define AY_CAPTURE_SAMPLES \
    ((size_t)((uint64_t)AY_CAPTURE_TICKS * GX4000_AUDIO_RATE / GX4000_TICK_RATE))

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

enum {
    AY_SILENCE = 1,
    AY_NOISE_ONE,
    AY_NOISE_TWO,
    AY_NOISE_ZERO,
    AY_MIXED,
    AY_SLOW_DIVIDER,
    AY_SLOW_DECAY,
    AY_ZERO_DIVIDER,
    AY_ZERO_SAW,
    AY_NORMAL_DIVIDER,
    AY_ATTACK_HOLD,
    AY_TRIANGLE,
    AY_SAW,
    AY_RETRIGGER,
    AY_DECAY,
    AY_FIXED_B,
    AY_END,
    AY_MARKER_COUNT
};

static void ay_wait_loops(fixture *code, uint16_t loops)
{
    const uint8_t begin[] = {0x01, (uint8_t)loops, (uint8_t)(loops >> 8)};
    const uint8_t repeat[] = {0x0b, 0x78, 0xb1, 0x20, 0xfb};
    append(code, begin, sizeof(begin));
    append(code, repeat, sizeof(repeat));
}

static void ay_marker(fixture *code, uint8_t value)
{
    store_byte(code, AY_MARKER, value);
}

static fixture make_ay_cartridge(void)
{
    fixture code = {0};
    const uint8_t disable_interrupts = 0xf3;
    append(&code, &disable_interrupts, 1);
    out_byte(&code, 0xf7, 0x82); /* PPI A output, B input, C output */

    ay_write(&code, 7, 0x3f); /* All mixer inputs disabled; fixed volume is zero. */
    ay_write(&code, 8, 0);
    ay_write(&code, 6, 0xe1); /* R6 is five bits; initially period one. */
    ay_marker(&code, AY_SILENCE);
    ay_wait_loops(&code, 100);

    ay_write(&code, 8, 15);
    ay_write(&code, 7, 0x37); /* Noise only on A, both inputs disabled on B/C. */
    ay_marker(&code, AY_NOISE_ONE);
    ay_wait_loops(&code, 500);
    ay_write(&code, 6, 0xe2); /* High bits must not alter period two. */
    ay_marker(&code, AY_NOISE_TWO);
    ay_wait_loops(&code, 500);
    ay_write(&code, 6, 0xe0); /* Zero uses the one-period divider. */
    ay_marker(&code, AY_NOISE_ZERO);
    ay_wait_loops(&code, 500);

    ay_write(&code, 0, 125);
    ay_write(&code, 7, 0x36); /* Tone AND noise on A. */
    ay_marker(&code, AY_MIXED);
    ay_wait_loops(&code, 500);

    ay_write(&code, 11, 0);
    ay_write(&code, 12, 1); /* High byte is part of the 16-bit envelope period. */
    ay_marker(&code, AY_SLOW_DIVIDER);
    ay_write(&code, 8, 16); /* A uses the shared envelope. */
    ay_write(&code, 7, 0x3f); /* Both disabled mixer inputs pass envelope A. */
    ay_write(&code, 13, 0x0); /* Descend, then hold at zero. */
    ay_marker(&code, AY_SLOW_DECAY);
    ay_wait_loops(&code, 2200);

    ay_write(&code, 11, 0);
    ay_write(&code, 12, 0); /* Zero envelope period advances each PSG event. */
    ay_marker(&code, AY_ZERO_DIVIDER);
    ay_write(&code, 13, 0x08);
    ay_marker(&code, AY_ZERO_SAW);
    ay_wait_loops(&code, 200);

    ay_write(&code, 11, 50);
    ay_marker(&code, AY_NORMAL_DIVIDER);
    ay_write(&code, 12, 0);
    ay_write(&code, 13, 0x0d); /* Attack, then hold at maximum. */
    ay_marker(&code, AY_ATTACK_HOLD);
    ay_wait_loops(&code, 2200);
    ay_write(&code, 13, 0x0e); /* Alternating attack/decay triangle. */
    ay_marker(&code, AY_TRIANGLE);
    ay_wait_loops(&code, 4000);
    ay_write(&code, 13, 0x08); /* Repeating descending saw. */
    ay_marker(&code, AY_SAW);
    ay_wait_loops(&code, 1100);
    ay_write(&code, 13, 0x08); /* Same value retriggers without resetting phase. */
    ay_marker(&code, AY_RETRIGGER);
    ay_wait_loops(&code, 2200);

    ay_write(&code, 13, 0x00); /* Held zero leaves B independently audible. */
    ay_marker(&code, AY_DECAY);
    ay_wait_loops(&code, 2200);
    ay_write(&code, 2, 125);
    ay_write(&code, 3, 0);
    ay_write(&code, 9, 5); /* Fixed B volume remains independent of A's envelope. */
    ay_write(&code, 7, 0x3d); /* B tone, noise disabled. */
    ay_marker(&code, AY_FIXED_B);
    ay_wait_loops(&code, 500);
    ay_marker(&code, AY_END);
    const uint8_t halt = 0x76;
    append(&code, &halt, 1);
    return wrap_cartridge(&code, 0xb5);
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

static void map_asic(fixture *code)
{
    const uint8_t unlock[] = {
        0xff, 0x00, 0xff, 0x77, 0xb3, 0x51, 0xa8, 0xd4, 0x62,
        0x39, 0x9c, 0x46, 0x2b, 0x15, 0x8a, 0xcd, 0xee
    };
    for (size_t i = 0; i < sizeof(unlock); ++i)
        out_byte(code, 0xbc, unlock[i]);
    out_byte(code, 0x7f, 0xb8);
}

static void wait_vsync_edges(fixture *code, unsigned count)
{
    const uint8_t port[] = {0x01, 0x00, 0xf5}; /* LD BC,&F500 */
    const uint8_t edge[] = {
        0xed, 0x78, 0xe6, 1, 0x20, 0xfa, /* Wait while VSYNC is high. */
        0xed, 0x78, 0xe6, 1, 0x28, 0xfa  /* Wait until VSYNC is high. */
    };
    append(code, port, sizeof(port));
    for (unsigned i = 0; i < count; ++i)
        append(code, edge, sizeof(edge));
}

static void split_structure(fixture *code, uint16_t beam, bool present)
{
    for (unsigned byte = 2; byte < 8; ++byte)
        store_byte(code, beam + byte, present ? 0xff : 0);
    for (unsigned raster = 1; raster <= 2; ++raster) {
        const uint16_t posts = beam + raster * 0x800;
        store_byte(code, posts + 2, present ? 0x80 : 0); /* x=16 */
        store_byte(code, posts + 7, present ? 0x01 : 0); /* x=63 */
    }
}

static fixture make_split_cartridge(void)
{
    fixture code = {0};
    const uint8_t di = 0xf3, halt = 0x76;
    append(&code, &di, 1);
    map_asic(&code);
    out_byte(&code, 0x7f, 0x82); /* Mode 2 */
    store_byte(&code, 0x6402, 0xf0); /* Bright red pen 1 */

    /* The primary screen is at &C000. Controls straddle the split. */
    store_byte(&code, 0xd050, 0x80); /* x=0, y=10, primary row 1, raster 2 */
    store_byte(&code, 0xd850, 0x80); /* x=0, y=11 when split is disabled */
    split_structure(&code, 0xd850, true);
    for (unsigned bank = 0; bank < 2; ++bank) {
        /* SSA=&2041 or &3041. Line 11 keeps CRTC raster 3. */
        const uint16_t beam = (uint16_t)(0x9882 + 0x4000 * bank);
        store_byte(&code, beam, 0x80); /* x=0 control */
        split_structure(&code, beam, true);
        /* y=16 advances one character row from SSA at raster 0. */
        store_byte(&code, (uint16_t)(0x80d2 + 0x4000 * bank),
                   bank == 0 ? 0x80 : 0x40);
    }
    store_byte(&code, 0x6801, 10);
    store_byte(&code, 0x6802, 0x20);
    store_byte(&code, 0x6803, 0x41);
    crtc_write(&code, 0, 63);
    crtc_write(&code, 2, 46);
    crtc_write(&code, 3, 0x8e);
    crtc_write(&code, 4, 38);
    crtc_write(&code, 7, 30);
    crtc_write(&code, 9, 7);
    crtc_write(&code, 12, 0x30);
    crtc_write(&code, 1, 40);
    crtc_write(&code, 6, 25);

    wait_vsync_edges(&code, 2);
    /* Rewrite the area below the control in the hidden primary screen. */
    for (unsigned byte = 2; byte < 8; ++byte)
        store_byte(&code, 0xd850 + byte, 0); /* Remove the beam first. */
    wait_vsync_edges(&code, 1);
    split_structure(&code, 0xd850, false);
    wait_vsync_edges(&code, 1);
    split_structure(&code, 0xd850, true);
    wait_vsync_edges(&code, 1);
    store_byte(&code, 0x6802, 0x30); /* Switch to the other complete buffer. */
    wait_vsync_edges(&code, 5);
    split_structure(&code, 0xd850, false);
    store_byte(&code, 0x6801, 0); /* The structure leaves the authored scene. */
    append(&code, &halt, 1);
    return wrap_cartridge(&code, 0);
}

static fixture make_dma_cartridge(void)
{
    fixture code = {0};
    const uint8_t di = 0xf3;
    append(&code, &di, 1);
    crtc_write(&code, 0, 63);
    crtc_write(&code, 2, 46);
    crtc_write(&code, 3, 0x8e);

    /* Channel A is a 500 Hz tone. Only DMA sets its volume. */
    out_byte(&code, 0xf7, 0x82);
    ay_write(&code, 0, 125);
    ay_write(&code, 7, 0x3e);
    ay_select(&code, 0);
    out_byte(&code, 0xf7, 0x92);

    /* Base RAM remains the source after this page is covered by ASIC RAM. */
    for (unsigned i = 0; i <= DMA_MUTE_COMMAND + 2; ++i) {
        uint16_t command = 0x4000;
        switch (i) {
        case 0: command = 0x080f; break;
        case 2: command = 0x0809; break;
        case DMA_MUTE_COMMAND: command = 0x0800; break;
        case DMA_MUTE_COMMAND + 1: command = 0x4020; break;
        case DMA_MUTE_COMMAND + 2: command = 0x080f; break;
        }
        const uint16_t address = 0x4000 + 2 * i;
        store_byte(&code, address, (uint8_t)command);
        store_byte(&code, address + 1, (uint8_t)(command >> 8));
    }
    store_byte(&code, DMA_INACTIVE, 0xff);
    store_byte(&code, DMA_FINISHED, 0xff);
    map_asic(&code);
    store_byte(&code, 0x6c00, 1); /* The ASIC ignores the odd address bit. */
    store_byte(&code, 0x6c01, 0x40);
    store_byte(&code, DMA_MARKER, 1);
    store_byte(&code, 0x6c0f, 1);
    copy_byte(&code, 0x6c0f, DMA_ACTIVE);
    ay_wait_loops(&code, 40);
    store_byte(&code, DMA_MARKER, 2);
    store_byte(&code, 0x6c0f, 0);
    copy_byte(&code, 0x6c0f, DMA_INACTIVE);
    read_matrix(&code, 0, DMA_SELECTED_AY);
    out_byte(&code, 0xf6, 0);
    ay_wait_loops(&code, 6000);
    store_byte(&code, DMA_MARKER, 3);
    store_byte(&code, 0x6c0f, 1);
    copy_byte(&code, 0x6c0f, DMA_RESUMED);
    ay_wait_loops(&code, 600);
    copy_byte(&code, 0x6c0f, DMA_FINISHED);
    const uint8_t halt = 0x76;
    append(&code, &halt, 1);
    return wrap_cartridge(&code, 0);
}

static void dma_wait_stopped(fixture *code)
{
    const uint8_t poll[] = {
        0x3a, 0x0f, 0x6c, /* LD A,(&6C0F) */
        0xe6, 1,          /* AND 1 */
        0x20, 0xf9        /* JR NZ,poll */
    };
    append(code, poll, sizeof(poll));
}

static fixture make_dma_list_cartridge(void)
{
    static const uint16_t list[] = {
        /* Segment 1, prescaler 0. */
        0x080f, 0x1000, 0x080c, 0x1001, 0x080f, 0x1005, 0x0809,
        0x2000, 0x4001, 0x080f, /* REPEAT 0; LOOP falls through. */
        0x2002, 0x080c, 0x0809, 0x4001, 0x080f,
        0x1fff, 0x0809, 0x4020,
        /* Segment 2, prescaler 255: the list continues after STOP. */
        0x1001, 0x080c, 0x1002, 0x0800, 0x4020,
        /* Segment 3, prescaler 3: a pause inside a repeated section. */
        0x2001, 0x1003, 0x080f, 0x0809, 0x4001, 0x0800, 0x4020
    };
    fixture code = {0};
    const uint8_t di = 0xf3, halt = 0x76;
    append(&code, &di, 1);
    crtc_write(&code, 0, 63);
    crtc_write(&code, 2, 46);
    crtc_write(&code, 3, 0x8e);

    out_byte(&code, 0xf7, 0x82);
    ay_write(&code, 0, 125);
    ay_write(&code, 7, 0x3e);
    ay_select(&code, 0);
    out_byte(&code, 0xf7, 0x92);

    for (size_t i = 0; i < sizeof(list) / sizeof(*list); ++i) {
        const uint16_t address = (uint16_t)(0x4000 + 2 * i);
        store_byte(&code, address, (uint8_t)list[i]);
        store_byte(&code, address + 1, (uint8_t)(list[i] >> 8));
    }
    for (unsigned i = 0; i < DMA_LIST_STATUSES; ++i)
        store_byte(&code, (uint16_t)(DMA_LIST_STATUS + i), 0xff);
    map_asic(&code);
    store_byte(&code, 0x6c00, 0);
    store_byte(&code, 0x6c01, 0x40);

    store_byte(&code, DMA_MARKER, 1);
    store_byte(&code, 0x6c0f, 1);
    copy_byte(&code, 0x6c0f, DMA_LIST_STATUS);
    ay_wait_loops(&code, 16000); /* Lands inside the long pause. */
    copy_byte(&code, 0x6c0f, DMA_LIST_STATUS + 1);
    dma_wait_stopped(&code);
    copy_byte(&code, 0x6c0f, DMA_LIST_STATUS + 2);

    store_byte(&code, 0x6c02, 255);
    store_byte(&code, DMA_MARKER, 2);
    store_byte(&code, 0x6c0f, 1);
    dma_wait_stopped(&code);
    copy_byte(&code, 0x6c0f, DMA_LIST_STATUS + 3);

    store_byte(&code, 0x6c02, 3);
    store_byte(&code, DMA_MARKER, 3);
    store_byte(&code, 0x6c0f, 1);
    dma_wait_stopped(&code);
    copy_byte(&code, 0x6c0f, DMA_LIST_STATUS + 4);
    append(&code, &halt, 1);
    return wrap_cartridge(&code, 0);
}

static void dma_wait_idle(fixture *code, uint8_t mask)
{
    const uint8_t poll[] = {
        0x3a, 0x0f, 0x6c, /* LD A,(&6C0F) */
        0xe6, mask,       /* AND mask */
        0x20, 0xf9        /* JR NZ,poll */
    };
    append(code, poll, sizeof(poll));
}

static void append_nops(fixture *code, unsigned count)
{
    const uint8_t nop = 0x00;
    for (unsigned i = 0; i < count; ++i)
        append(code, &nop, 1);
}

/* A stage writes its registers, then its number, then holds for four frames. */
static void scroll_show(fixture *code, uint8_t stage)
{
    store_byte(code, SCROLL_STAGE, stage);
    wait_vsync_edges(code, 4);
}

/* The soft scroll scene. Mode 2, so one bit is one pixel. Expected pixels are
 * calculated from these addresses: C000h + raster * 800h + character * 2 + byte. */
static fixture make_scroll_cartridge(void)
{
    fixture code = {0};
    static const uint8_t zeros[256] = {0};
    const uint8_t start[] = {0xf3, 0xc3, 0x00, 0x01}; /* DI; JP &0100 */
    append(&code, start, sizeof(start));
    append(&code, zeros, 0x38 - code.size);
    /* Only stage 10 takes interrupts, and only while the main code halts. The
     * PRI interrupt and these NOPs place the write mid-line on the next line. */
    append_nops(&code, 27);
    store_byte(&code, 0x6804, 0xb5);
    const uint8_t landed_and_return[] = {
        0x32, SCROLL_LANDED & 255, SCROLL_LANDED >> 8, /* LD (&3001),A */
        0xfb, 0xed, 0x4d                               /* EI; RETI */
    };
    append(&code, landed_and_return, sizeof(landed_and_return));
    append(&code, zeros, 0x100 - code.size);
    const uint8_t initial[] = {0x31, 0x00, 0xc0, 0xed, 0x56}; /* SP=&C000; IM 1 */
    append(&code, initial, sizeof(initial));

    map_asic(&code);
    out_byte(&code, 0x7f, 0x82);     /* Mode 2 */
    store_byte(&code, 0x6402, 0xf0); /* Pen 1 bright red */
    store_byte(&code, 0x6420, 0x0f); /* Border blue */
    store_byte(&code, 0x6421, 0x00);
    store_byte(&code, 0x6422, 0x00); /* Sprite pen 1 green */
    store_byte(&code, 0x6423, 0x0f);
    for (unsigned texel = 0; texel < 16; ++texel) /* Sprite 0, one line */
        store_byte(&code, (uint16_t)(0x4000 + texel), 1);
    store_byte(&code, 0x6000, 8);
    store_byte(&code, 0x6002, 100);
    store_byte(&code, 0x6004, 5);

    for (unsigned r = 0; r < 8; ++r) {
        const uint8_t dot = (uint8_t)(0x80 >> r);
        store_byte(&code, (uint16_t)(0xc004 + r * 0x800), dot); /* (32+r, r) */
        store_byte(&code, (uint16_t)(0xc056 + r * 0x800), dot); /* (48+r, 8+r) */
    }
    store_byte(&code, 0xc0f0, 0x80); /* (0, 24) */
    store_byte(&code, 0xc0f1, 0x01); /* (15, 24) */
    store_byte(&code, 0xc13f, 0x21); /* (634, 24) and (639, 24) */
    store_byte(&code, 0xd7d0, 0x80); /* Row 25, raster 2: below the window */
    /* The split screen, SSA=&2000: C000h above becomes 8000h. */
    store_byte(&code, 0x9808, 0x80); /* Row 0, raster 3, x=64 */
    store_byte(&code, 0x805a, 0x80); /* Row 1, raster 0, x=80 */
    store_byte(&code, 0x885c, 0x80); /* Row 1, raster 1, x=96 */
    /* The mid-line write of stage 10, on row 8. */
    store_byte(&code, 0xc282, 0x80); /* Raster 0, x=16 */
    store_byte(&code, 0xdaca, 0x80); /* Raster 3, x=592 */
    store_byte(&code, 0xe2ca, 0x80); /* Raster 4, x=592 */
    /* Stage 11, with 16-line characters and R1=32: row 1 starts at byte 64. */
    store_byte(&code, 0xc80c, 0x80); /* Row 0, raster 1, x=96 */
    store_byte(&code, 0xc84e, 0x80); /* Row 1, raster 1, x=112 */
    store_byte(&code, 0xf814, 0x80); /* Row 0, raster 7, x=160 */
    store_byte(&code, 0xc064, 0x80); /* Row 1, raster 0, x=288 */

    crtc_write(&code, 0, 63);
    crtc_write(&code, 2, 46);
    crtc_write(&code, 3, 0x8e);
    crtc_write(&code, 4, 38);
    crtc_write(&code, 7, 30);
    crtc_write(&code, 9, 7);
    crtc_write(&code, 12, 0x30);
    crtc_write(&code, 1, 40);
    crtc_write(&code, 6, 25);
    wait_vsync_edges(&code, 2);

    scroll_show(&code, 1);
    store_byte(&code, 0x6804, 0x05);
    scroll_show(&code, 2);
    store_byte(&code, 0x6804, 0x0f);
    scroll_show(&code, 3);
    store_byte(&code, 0x6804, 0x8f);
    scroll_show(&code, 4);
    store_byte(&code, 0x6804, 0x80);
    scroll_show(&code, 5);
    store_byte(&code, 0x6804, 0x30);
    scroll_show(&code, 6);
    store_byte(&code, 0x6804, 0x70);
    scroll_show(&code, 7);
    store_byte(&code, 0x6801, 39); /* Row 4, raster 7: a row boundary */
    store_byte(&code, 0x6802, 0x20);
    store_byte(&code, 0x6803, 0x00);
    store_byte(&code, 0x6804, 0xb5);
    scroll_show(&code, 8);
    store_byte(&code, 0x6801, 10); /* Row 1, raster 2 */
    store_byte(&code, 0x6804, 0x60);
    scroll_show(&code, 9);

    /* Stage 10: four frames that start unscrolled and receive B5h mid-line. */
    store_byte(&code, 0x6801, 0);
    store_byte(&code, 0x6804, 0);
    store_byte(&code, 0x6800, 63);
    out_byte(&code, 0x7f, 0x92); /* Drop any pending legacy interrupt. */
    store_byte(&code, SCROLL_STAGE, 10);
    for (unsigned frame = 0; frame < 4; ++frame) {
        store_byte(&code, 0x6804, 0);
        store_byte(&code, SCROLL_LANDED, 0);
        const uint8_t wait_for_line[] = {0xfb, 0x76}; /* EI; HALT */
        append(&code, wait_for_line, sizeof(wait_for_line));
        wait_vsync_edges(&code, 1);
    }
    const uint8_t di = 0xf3;
    append(&code, &di, 1);
    store_byte(&code, 0x6800, 0);
    store_byte(&code, 0x6801, 0);

    /* Stage 11: a second geometry, R9=15 and R1=32 in a 312-line frame. */
    crtc_write(&code, 4, 18);
    crtc_write(&code, 5, 8);
    crtc_write(&code, 7, 15);
    crtc_write(&code, 9, 15);
    crtc_write(&code, 1, 32);
    crtc_write(&code, 6, 12);
    store_byte(&code, 0x6804, 0xd0); /* Bit 7 and five lines up. */
    wait_vsync_edges(&code, 2);
    scroll_show(&code, 11);

    crtc_write(&code, 4, 38);
    crtc_write(&code, 5, 0);
    crtc_write(&code, 7, 30);
    crtc_write(&code, 9, 7);
    crtc_write(&code, 1, 40);
    crtc_write(&code, 6, 25);
    store_byte(&code, 0x6804, 0xb5); /* Still set when the test resets. */
    wait_vsync_edges(&code, 2);
    scroll_show(&code, 12);

    const uint8_t stop[] = {0xf3, 0x76}; /* DI; HALT */
    append(&code, stop, sizeof(stop));
    return wrap_cartridge(&code, 0);
}

/* B5h written while unlocked, then the ASIC relocked. A cartridge of its own,
 * so that the bundled scroll cartridge does not change. */
static fixture make_scroll_relock_cartridge(void)
{
    fixture code = {0};
    const uint8_t di = 0xf3, halt = 0x76;
    append(&code, &di, 1);
    map_asic(&code);
    out_byte(&code, 0x7f, 0x82);     /* Mode 2 */
    store_byte(&code, 0x6402, 0xf0); /* Pen 1 bright red */
    store_byte(&code, 0x6420, 0x0f); /* Border blue */
    store_byte(&code, 0x6421, 0x00);
    for (unsigned r = 0; r < 8; ++r) /* (32+r, r) */
        store_byte(&code, (uint16_t)(0xc004 + r * 0x800), (uint8_t)(0x80 >> r));

    crtc_write(&code, 0, 63);
    crtc_write(&code, 2, 46);
    crtc_write(&code, 3, 0x8e);
    crtc_write(&code, 4, 38);
    crtc_write(&code, 7, 30);
    crtc_write(&code, 9, 7);
    crtc_write(&code, 12, 0x30);
    crtc_write(&code, 1, 40);
    crtc_write(&code, 6, 25);
    wait_vsync_edges(&code, 2);

    store_byte(&code, 0x6804, 0xb5);
    scroll_show(&code, 1);
    /* The unlock sequence of map_asic with 00h in place of CDh: a relock. */
    const uint8_t relock[] = {
        0xff, 0x00, 0xff, 0x77, 0xb3, 0x51, 0xa8, 0xd4, 0x62,
        0x39, 0x9c, 0x46, 0x2b, 0x15, 0x8a, 0x00
    };
    for (size_t i = 0; i < sizeof(relock); ++i)
        out_byte(&code, 0xbc, relock[i]);
    scroll_show(&code, 2);
    append(&code, &di, 1);
    append(&code, &halt, 1);
    return wrap_cartridge(&code, 0);
}

static void store_words(fixture *code, uint16_t address, const uint16_t *words, size_t count)
{
    for (size_t i = 0; i < count; ++i) {
        store_byte(code, (uint16_t)(address + 2 * i), (uint8_t)words[i]);
        store_byte(code, (uint16_t)(address + 2 * i + 1), (uint8_t)(words[i] >> 8));
    }
}

/* Three lists, one per channel, each loading its own AY volume register. */
static const uint16_t dma_channels_list0[] = {
    0x080f, 0x4000, 0x080c, 0x1004, 0x0809, 0x0800, 0x4020
};
static const uint16_t dma_channels_list1[] = {
    0x090f, 0x1002, 0x090c, 0x2001, 0x0909, 0x090f, 0x4001, 0x0900, 0x4020
};
static const uint16_t dma_channels_list2[] = {
    0x1001, 0x0a0f, 0x4000, 0x0a0c, 0x4020
};

/* Stage 4 values, cycled per channel. */
static const uint8_t dma_channels_cycle[3][4] = {{15, 12, 9, 12}, {14, 11, 8, 11}, {13, 10, 7, 10}};
static const unsigned dma_channels_loads[3] = {DMA_CHANNELS_LOADS0, DMA_CHANNELS_LOADS1,
                                               DMA_CHANNELS_LOADS2};

static void dma_channels_address(fixture *code, unsigned channel, uint16_t address)
{
    store_byte(code, (uint16_t)(0x6c00 + 4 * channel), (uint8_t)address);
    store_byte(code, (uint16_t)(0x6c01 + 4 * channel), (uint8_t)(address >> 8));
}

static fixture make_dma_channels_cartridge(void)
{
    fixture code = {0};
    const uint8_t di = 0xf3, halt = 0x76;
    append(&code, &di, 1);
    crtc_write(&code, 0, 63);
    crtc_write(&code, 2, 46);
    crtc_write(&code, 3, 0x8e);

    /* Every tone and noise input is held high, so each register only sets a
     * level and the PCM is the sum of the three levels. */
    out_byte(&code, 0xf7, 0x82);
    ay_write(&code, 7, 0x3f);
    ay_write(&code, 8, 0);
    ay_write(&code, 9, 0);
    ay_write(&code, 10, 0);
    ay_select(&code, 0);
    out_byte(&code, 0xf7, 0x92);

    /* Base RAM remains the source after this page is covered by ASIC RAM. */
    store_words(&code, 0x4000, dma_channels_list0, sizeof(dma_channels_list0) / sizeof(*dma_channels_list0));
    store_words(&code, 0x4040, dma_channels_list1, sizeof(dma_channels_list1) / sizeof(*dma_channels_list1));
    store_words(&code, 0x4080, dma_channels_list2, sizeof(dma_channels_list2) / sizeof(*dma_channels_list2));
    /* Stage 4 lists are straight LOADs of one register, then STOP. */
    for (unsigned c = 0; c < 3; ++c) {
        const uint16_t base = (uint16_t)(0x4100 + 0x100 * c);
        for (unsigned i = 0; i < dma_channels_loads[c]; ++i) {
            const uint16_t word = (uint16_t)(0x0800 + 0x100 * c + dma_channels_cycle[c][i % 4]);
            store_words(&code, (uint16_t)(base + 2 * i), &word, 1);
        }
        const uint16_t stop = 0x4020;
        store_words(&code, (uint16_t)(base + 2 * dma_channels_loads[c]), &stop, 1);
    }
    for (unsigned i = 0; i < DMA_CHANNELS_STATUS_BYTES; ++i)
        store_byte(&code, (uint16_t)(DMA_CHANNELS_STATUS + i), 0xff);
    map_asic(&code);

    /* Stage 1: three lists with prescalers 0, 1 and 2 play at once. */
    dma_channels_address(&code, 0, 0x4000);
    dma_channels_address(&code, 1, 0x4040);
    dma_channels_address(&code, 2, 0x4080);
    store_byte(&code, 0x6c02, 0);
    store_byte(&code, 0x6c06, 1);
    store_byte(&code, 0x6c0a, 2);
    store_byte(&code, DMA_MARKER, 1);
    store_byte(&code, 0x6c0f, 7);
    copy_byte(&code, 0x6c0f, DMA_CHANNELS_STATUS);
    dma_wait_idle(&code, 4);
    copy_byte(&code, 0x6c0f, DMA_CHANNELS_STATUS + 1);
    dma_wait_idle(&code, 1);
    copy_byte(&code, 0x6c0f, DMA_CHANNELS_STATUS + 2);
    dma_wait_idle(&code, 7);
    copy_byte(&code, 0x6c0f, DMA_CHANNELS_STATUS + 3);

    /* Stage 2: restart channel 1 alone. */
    dma_channels_address(&code, 1, 0x4040);
    store_byte(&code, 0x6c06, 0);
    store_byte(&code, DMA_MARKER, 2);
    store_byte(&code, 0x6c0f, 2);
    copy_byte(&code, 0x6c0f, DMA_CHANNELS_STATUS + 4);
    dma_wait_idle(&code, 2);
    copy_byte(&code, 0x6c0f, DMA_CHANNELS_STATUS + 5);

    /* Stage 3: restart the other two. */
    dma_channels_address(&code, 0, 0x4000);
    dma_channels_address(&code, 2, 0x4080);
    store_byte(&code, DMA_MARKER, 3);
    store_byte(&code, 0x6c0f, 5);
    copy_byte(&code, 0x6c0f, DMA_CHANNELS_STATUS + 6);
    dma_wait_idle(&code, 5);
    copy_byte(&code, 0x6c0f, DMA_CHANNELS_STATUS + 7);

    /* Stage 4: the CPU stops channel 1 while the others play, then restarts it. */
    dma_channels_address(&code, 0, 0x4100);
    dma_channels_address(&code, 1, 0x4200);
    dma_channels_address(&code, 2, 0x4300);
    store_byte(&code, DMA_MARKER, 4);
    store_byte(&code, 0x6c0f, 7);
    ay_wait_loops(&code, DMA_CHANNELS_WAIT);
    append_nops(&code, DMA_CHANNELS_PAD);
    store_byte(&code, DMA_MARKER, 5);
    store_byte(&code, 0x6c0f, 5);
    copy_byte(&code, 0x6c0f, DMA_CHANNELS_STATUS + 8);
    ay_wait_loops(&code, DMA_CHANNELS_WAIT);
    store_byte(&code, DMA_MARKER, 6);
    store_byte(&code, 0x6c0f, 7);
    copy_byte(&code, 0x6c0f, DMA_CHANNELS_STATUS + 9);
    dma_wait_idle(&code, 7);
    copy_byte(&code, 0x6c0f, DMA_CHANNELS_STATUS + 10);
    append(&code, &halt, 1);
    return wrap_cartridge(&code, 0);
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

    map_asic(&code);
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
    CHECK(trace[0].tick == 4 && trace[0].address == 0 && trace[0].opcode == 0xf3);
    CHECK(trace[1].tick == 8 && trace[1].address == 1 && trace[1].opcode == 0x01);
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

static uint64_t ay_sample_tick(size_t index)
{
    return ((uint64_t)(index + 1) * GX4000_TICK_RATE + GX4000_AUDIO_RATE - 1) /
           GX4000_AUDIO_RATE;
}

static size_t ay_samples_before(uint64_t tick)
{
    return ((tick - 1) * GX4000_AUDIO_RATE) / GX4000_TICK_RATE;
}

static unsigned ay_envelope_level(unsigned shape, unsigned steps)
{
    switch (shape) {
    case 0: return steps < 16 ? 15 - steps : 0;
    case 8: return 15 - steps % 16;
    case 13: return steps < 16 ? steps : 15;
    case 14: return steps % 32 < 16 ? steps % 16 : 15 - steps % 16;
    default: CHECK(false); return 0;
    }
}

static uint64_t ay_write_tick(uint64_t marker_tick)
{
    /* The PSG write is the strobe's port write at tick w, and the next
     * instruction releases at w + 8. The final OUT sequence takes 36 ticks
     * (LD BC,nn 3 us, LD A,n 2 us, OUT (C),A 4 us), the marker's LD A,n 8,
     * and LD (nn),A writes RAM 12 ticks in. The marker is observed one tick
     * after that write at w + 64, and this returns w + 1. */
    return marker_tick - 64;
}

static void ay_check_noise(const int16_t *pcm, const uint64_t marker[AY_MARKER_COUNT])
{
    /* Represent the shift register as an output bit sequence. Taps 0 and 3
     * produce the bit entering the tail of the 17-stage register. */
    uint8_t bits[1024] = {1};
    for (size_t i = 17; i < sizeof(bits); ++i)
        bits[i] = bits[i - 17] ^ bits[i - 14];

    const uint64_t before_period_two = (ay_write_tick(marker[AY_NOISE_TWO]) - 1) / 32;
    const uint64_t before_zero = (ay_write_tick(marker[AY_NOISE_ZERO]) - 1) / 32;
    const uint64_t before_tone_period = (ay_write_tick(marker[AY_MIXED]) - AY_WRITE_TICKS - 1) / 32;
    const uint64_t tone_mixed_at = ay_write_tick(marker[AY_MIXED]);
    for (size_t sample = ay_samples_before(marker[AY_NOISE_ONE]);
         sample < ay_samples_before(marker[AY_SLOW_DIVIDER]); ++sample) {
        const uint64_t tick = ay_sample_tick(sample);
        const uint64_t events = tick / 32;
        uint64_t divider_edges = events;
        if (events > before_zero)
            divider_edges -= (before_zero - before_period_two + 1) / 2;
        else if (events > before_period_two)
            divider_edges -= (events - before_period_two + 1) / 2;
        const uint64_t shifts = divider_edges / 2;
        CHECK(shifts < sizeof(bits));
        const bool tone_passes = tick < tone_mixed_at ||
            ((before_tone_period + (events - before_tone_period) / 125) & 1) != 0;
        CHECK(pcm[sample] == (bits[shifts] && tone_passes ? 4930 : -4930));
    }
}

static void ay_check_envelope(const int16_t *pcm, uint64_t start, uint64_t end,
                              uint64_t divider_start, unsigned period, unsigned shape)
{
    static const int16_t levels[] = {
        0, 24, 36, 53, 77, 112, 164, 240,
        350, 510, 745, 1088, 1587, 2316, 3379, 4930
    };
    const uint64_t origin = (ay_write_tick(divider_start) - 1) / 32;
    const uint64_t divider = period != 0 ? 2 * period : 1;
    const uint64_t steps_before = ((ay_write_tick(start) - 1) / 32 - origin) / divider;
    const size_t first = ay_samples_before(start);
    const size_t after = ay_samples_before(ay_write_tick(end));
    CHECK(after > first);
    for (size_t sample = first; sample < after; ++sample) {
        const uint64_t steps = (ay_sample_tick(sample) / 32 - origin) / divider;
        const unsigned value = ay_envelope_level(shape, (unsigned)(steps - steps_before));
        if (pcm[sample] != levels[value]) {
            fprintf(stderr, "AY envelope %u at tick %llu: got %d, expected %d\n",
                    shape, (unsigned long long)ay_sample_tick(sample), pcm[sample], levels[value]);
            exit(EXIT_FAILURE);
        }
    }
}

static fixture read_fixture(const char *path)
{
    fixture image = {0};
    FILE *file = fopen(path, "rb");
    CHECK(file != NULL);
    image.size = fread(image.bytes, 1, sizeof(image.bytes), file);
    CHECK(image.size > 0 && image.size < sizeof(image.bytes) && feof(file));
    CHECK(!ferror(file));
    CHECK(fclose(file) == 0);
    return image;
}

static uint64_t dma_first_slot(const gx4000 *machine, uint64_t marker_tick)
{
    /* R2=46, one character every four ticks. Each guest marker store
     * precedes its DCSR store by LD A,n + LD (nn),A, 2 + 4 = 6 us from
     * write to write. */
    const unsigned column = gx4000_diagnostic_character(machine);
    uint64_t edge = marker_tick - marker_tick % 4 + ((46 + 64 - column) % 64) * 4;
    if (edge < marker_tick + 24)
        edge += DMA_LINE_TICKS;
    return edge + 8;
}

static void dma_native_test(const char *path)
{
    enum { PCM_CAPACITY = DMA_CAPTURE_TICKS * 48 / 4000 };
    const fixture image = read_fixture(path);
    const fixture generated = make_dma_cartridge();
    CHECK(image.size == generated.size && memcmp(image.bytes, generated.bytes, image.size) == 0);
    gx4000 *machine = boot(&image);
    int16_t pcm[PCM_CAPACITY], replay[PCM_CAPACITY];
    size_t count = 0;
    unsigned marker = 0;
    uint64_t loud = 0, quiet = 0, mute = 0;
    unsigned commands_before_stop = 0;

    for (uint64_t tick = 1; tick <= DMA_CAPTURE_TICKS; ++tick) {
        size_t n;
        CHECK(gx4000_advance_audio(machine, 1, pcm + count, PCM_CAPACITY - count, &n));
        count += n;
        const unsigned next_marker = gx4000_diagnostic_ram(machine, DMA_MARKER);
        if (next_marker != marker) {
            CHECK(next_marker == marker + 1 && next_marker <= 3);
            marker = next_marker;
            if (marker == 1) {
                loud = dma_first_slot(machine, tick);
                quiet = loud + 2 * DMA_LINE_TICKS;
            } else if (marker == 2) {
                CHECK(quiet < tick);
                /* The marker is seen one tick after its write, and the DCSR
                 * store follows that write by 24 ticks. */
                commands_before_stop = 1 + (unsigned)((tick + 23 - loud) / DMA_LINE_TICKS);
                CHECK(commands_before_stop <= DMA_MUTE_COMMAND);
            } else {
                mute = dma_first_slot(machine, tick) +
                       (DMA_MUTE_COMMAND - commands_before_stop) * DMA_LINE_TICKS;
            }
        }
        const uint8_t expected = loud == 0 || tick < loud || (mute != 0 && tick >= mute)
                               ? 0 : tick < quiet ? 15 : 9;
        const uint8_t actual = gx4000_diagnostic_ay_volume_a(machine);
        if (actual != expected) {
            fprintf(stderr, "DMA AY volume at tick %llu: got %u, expected %u\n",
                    (unsigned long long)tick, (unsigned)actual, (unsigned)expected);
            exit(EXIT_FAILURE);
        }
    }
    CHECK(marker == 3 && mute < DMA_CAPTURE_TICKS);
    CHECK(gx4000_diagnostic_ram(machine, DMA_ACTIVE) == 1);
    CHECK(gx4000_diagnostic_ram(machine, DMA_INACTIVE) == 0);
    CHECK(gx4000_diagnostic_ram(machine, DMA_RESUMED) == 1);
    CHECK(gx4000_diagnostic_ram(machine, DMA_FINISHED) == 0);
    CHECK(gx4000_diagnostic_ram(machine, DMA_SELECTED_AY) == 125);
    CHECK(count == PCM_CAPACITY);

    bool positive = false, negative = false;
    for (size_t i = 0; i < count; ++i) {
        const uint64_t tick = ay_sample_tick(i);
        const int expected = tick < loud || tick >= mute ? 0 : tick < quiet ? 4930 : 510;
        CHECK(abs(pcm[i]) == expected);
        positive |= pcm[i] == 510;
        negative |= pcm[i] == -510;
    }
    CHECK(positive && negative);

    /* Reset while channel 0 is enabled after a discarded-audio advance. */
    CHECK(gx4000_reset(machine));
    CHECK(gx4000_advance(machine, (uint32_t)loud));
    CHECK(gx4000_diagnostic_ay_volume_a(machine) == 15);
    CHECK(gx4000_reset(machine));
    size_t first, second;
    CHECK(gx4000_advance_audio(machine, DMA_CAPTURE_TICKS, replay, PCM_CAPACITY, &first));
    CHECK(first == count && memcmp(pcm, replay, count * sizeof(*pcm)) == 0);
    CHECK(gx4000_reset(machine));
    const uint32_t split = (uint32_t)loud + 1;
    CHECK(gx4000_advance_audio(machine, split, replay, PCM_CAPACITY, &first));
    CHECK(gx4000_advance_audio(machine, DMA_CAPTURE_TICKS - split, replay + first,
                               PCM_CAPACITY - first, &second));
    CHECK(first + second == count && memcmp(pcm, replay, count * sizeof(*pcm)) == 0);
    gx4000_destroy(machine);
    printf("ASIC DMA verified AY changes at ticks %llu, %llu and %llu with guest stop and resume\n",
           (unsigned long long)loud, (unsigned long long)quiet, (unsigned long long)mute);
}

typedef struct {
    uint16_t line; /* Enabled lines after the segment's first command. */
    uint8_t volume;
} dma_list_change;

/* Expected AY volume changes, written out by hand from the list. The PAUSE 1
 * row at prescaler 255 (segment 2) follows the specification formula and is
 * unmeasured on hardware. */
static const dma_list_change dma_list_first[] = {
    {0, 15}, {2, 12}, {4, 15}, {10, 9}, {13, 15},
    {15, 12}, {16, 9}, {18, 12}, {19, 9}, {21, 12}, {22, 9},
    {24, 15}, {4120, 9}
};
static const dma_list_change dma_list_second[] = {{256, 12}, {769, 0}};
static const dma_list_change dma_list_third[] = {
    {13, 15}, {14, 9}, {28, 15}, {29, 9}, {31, 0}
};

static unsigned dma_list_volume(const uint64_t anchor[DMA_LIST_SEGMENTS], uint64_t tick)
{
    static const struct {
        const dma_list_change *change;
        size_t count;
    } segment[DMA_LIST_SEGMENTS] = {
        {dma_list_first, sizeof(dma_list_first) / sizeof(*dma_list_first)},
        {dma_list_second, sizeof(dma_list_second) / sizeof(*dma_list_second)},
        {dma_list_third, sizeof(dma_list_third) / sizeof(*dma_list_third)}
    };
    unsigned volume = 0;
    for (unsigned s = 0; s < DMA_LIST_SEGMENTS; ++s)
        for (size_t i = 0; anchor[s] != 0 && i < segment[s].count; ++i)
            if (tick >= anchor[s] + (uint64_t)segment[s].change[i].line * DMA_LINE_TICKS)
                volume = segment[s].change[i].volume;
    return volume;
}

static void dma_list_replay(gx4000 *machine, uint32_t split, const int16_t *pcm, size_t count)
{
    enum { PCM_CAPACITY = DMA_LIST_CAPTURE_TICKS * 48 / 4000 };
    int16_t replay[PCM_CAPACITY];
    size_t first, second = 0;
    CHECK(gx4000_reset(machine));
    CHECK(gx4000_advance_audio(machine, split, replay, PCM_CAPACITY, &first));
    if (split < DMA_LIST_CAPTURE_TICKS)
        CHECK(gx4000_advance_audio(machine, DMA_LIST_CAPTURE_TICKS - split, replay + first,
                                   PCM_CAPACITY - first, &second));
    CHECK(first + second == count && memcmp(pcm, replay, count * sizeof(*pcm)) == 0);
}

static void dma_list_native_test(const char *path)
{
    enum { PCM_CAPACITY = DMA_LIST_CAPTURE_TICKS * 48 / 4000 };
    const fixture image = read_fixture(path);
    const fixture generated = make_dma_list_cartridge();
    CHECK(image.size == generated.size && memcmp(image.bytes, generated.bytes, image.size) == 0);
    gx4000 *machine = boot(&image);
    int16_t pcm[PCM_CAPACITY];
    size_t count = 0;
    unsigned marker = 0;
    uint64_t anchor[DMA_LIST_SEGMENTS] = {0};
    uint64_t long_pause_seen = 0, second_marker = 0, third_marker = 0;

    for (uint64_t tick = 1; tick <= DMA_LIST_CAPTURE_TICKS; ++tick) {
        size_t n;
        CHECK(gx4000_advance_audio(machine, 1, pcm + count, PCM_CAPACITY - count, &n));
        count += n;
        const unsigned next_marker = gx4000_diagnostic_ram(machine, DMA_MARKER);
        if (next_marker != marker) {
            CHECK(next_marker == marker + 1 && next_marker <= DMA_LIST_SEGMENTS);
            marker = next_marker;
            anchor[marker - 1] = dma_first_slot(machine, tick);
            if (marker == 2)
                second_marker = tick;
            else if (marker == 3)
                third_marker = tick;
        }
        if (long_pause_seen == 0 && anchor[0] != 0 &&
            gx4000_diagnostic_ram(machine, DMA_LIST_STATUS + 1) != 0xff)
            long_pause_seen = tick;
        const unsigned expected = dma_list_volume(anchor, tick);
        const unsigned actual = gx4000_diagnostic_ay_volume_a(machine);
        if (actual != expected) {
            const unsigned segment = marker != 0 ? marker - 1 : 0;
            fprintf(stderr, "DMA list AY volume at tick %llu (segment %u line %llu): "
                            "got %u, expected %u\n",
                    (unsigned long long)tick, segment + 1,
                    (unsigned long long)((tick - anchor[segment]) / DMA_LINE_TICKS),
                    actual, expected);
            exit(EXIT_FAILURE);
        }
    }
    CHECK(marker == DMA_LIST_SEGMENTS);
    CHECK(gx4000_diagnostic_ram(machine, DMA_LIST_STATUS) == 1);
    CHECK(gx4000_diagnostic_ram(machine, DMA_LIST_STATUS + 1) == 1);
    CHECK(gx4000_diagnostic_ram(machine, DMA_LIST_STATUS + 2) == 0);
    CHECK(gx4000_diagnostic_ram(machine, DMA_LIST_STATUS + 3) == 0);
    CHECK(gx4000_diagnostic_ram(machine, DMA_LIST_STATUS + 4) == 0);
    /* Status 1 was read inside the long pause. The STOP commands ran on
     * lines 4121 and 770, which the next segment markers follow. */
    CHECK(long_pause_seen > anchor[0] + 25 * DMA_LINE_TICKS &&
          long_pause_seen < anchor[0] + 4120 * DMA_LINE_TICKS);
    CHECK(second_marker > anchor[0] + 4121 * DMA_LINE_TICKS &&
          second_marker < anchor[0] + 4123 * DMA_LINE_TICKS);
    CHECK(third_marker > anchor[1] + 770 * DMA_LINE_TICKS &&
          third_marker < anchor[1] + 772 * DMA_LINE_TICKS);
    CHECK(count == PCM_CAPACITY);

    bool positive = false, negative = false;
    for (size_t i = 0; i < count; ++i) {
        const unsigned volume = dma_list_volume(anchor, ay_sample_tick(i));
        const int expected = volume == 15 ? 4930 : volume == 12 ? 1587 : volume == 9 ? 510 : 0;
        CHECK(abs(pcm[i]) == expected);
        positive |= pcm[i] > 0;
        negative |= pcm[i] < 0;
    }
    CHECK(positive && negative);

    /* Reset inside the long pause, then replay whole and in two advances. */
    const uint32_t inside = (uint32_t)(anchor[0] + 1000 * DMA_LINE_TICKS);
    CHECK(gx4000_reset(machine));
    CHECK(gx4000_advance(machine, inside));
    CHECK(gx4000_diagnostic_ay_volume_a(machine) == 15);
    dma_list_replay(machine, DMA_LIST_CAPTURE_TICKS, pcm, count);
    dma_list_replay(machine, inside + 1, pcm, count);

    /* Reset inside the active loop. */
    CHECK(gx4000_reset(machine));
    CHECK(gx4000_advance(machine, (uint32_t)(anchor[0] + 19 * DMA_LINE_TICKS)));
    CHECK(gx4000_diagnostic_ay_volume_a(machine) == 9);
    dma_list_replay(machine, DMA_LIST_CAPTURE_TICKS, pcm, count);
    gx4000_destroy(machine);
    printf("ASIC DMA list verified pause and repeat timing from ticks %llu, %llu and %llu\n",
           (unsigned long long)anchor[0], (unsigned long long)anchor[1],
           (unsigned long long)anchor[2]);
}

typedef struct {
    uint16_t line;
    uint8_t offset;
    uint8_t reg;
    uint8_t value;
} dma_channels_change;

/* Expected AY changes, written out by hand from the lists and the slot rule:
 * a character offset after the HSYNC, first execution at 1 + n for n active
 * channels, then 8 after a LOAD and 1 after anything else. Unmeasured on
 * hardware except for one and three channels with one-cycle instructions. */
static const dma_channels_change dma_channels_stage1[] = {
    {0, 4, 8, 15}, {0, 12, 9, 15}, {2, 2, 8, 12}, {3, 4, 10, 15},
    {5, 3, 9, 12}, {5, 11, 10, 12}, {7, 3, 8, 9}, {7, 11, 9, 9},
    {8, 3, 8, 0}, {8, 11, 9, 15}, {10, 2, 9, 9}, {11, 2, 9, 15},
    {13, 2, 9, 0}
};

static const dma_channels_change dma_channels_stage2[] = {
    {0, 2, 9, 15}, {3, 2, 9, 12}, {5, 2, 9, 9}, {6, 2, 9, 15},
    {8, 2, 9, 9}, {9, 2, 9, 15}, {11, 2, 9, 0}
};
static const dma_channels_change dma_channels_stage3[] = {
    {0, 3, 8, 15}, {2, 2, 8, 12}, {3, 4, 10, 15}, {5, 2, 10, 12},
    {7, 2, 8, 9}, {8, 2, 8, 0}
};

static uint8_t dma_channels_seen[3][DMA_CHANNELS_CAPTURE_TICKS + 1];
static uint8_t dma_channels_want[3][DMA_CHANNELS_CAPTURE_TICKS + 1];
static uint64_t dma_channels_edge[DMA_CHANNELS_MARKERS + 1];
static uint64_t dma_channels_marker_tick[DMA_CHANNELS_MARKERS + 1];

static void dma_channels_apply(unsigned stage, const dma_channels_change *change)
{
    const uint64_t tick = dma_channels_edge[stage] +
                          (uint64_t)change->line * DMA_LINE_TICKS + 4u * change->offset;
    CHECK(change->reg >= 8 && change->reg <= 10 && tick <= DMA_CHANNELS_CAPTURE_TICKS);
    for (uint64_t t = tick; t <= DMA_CHANNELS_CAPTURE_TICKS; ++t)
        dma_channels_want[change->reg - 8][t] = change->value;
}

static void dma_channels_table(unsigned stage, const dma_channels_change *table, size_t count)
{
    for (size_t i = 0; i < count; ++i)
        dma_channels_apply(stage, &table[i]);
}

static int dma_channels_level(unsigned volume)
{
    switch (volume) {
    case 0: return 0;
    case 7: return 240;
    case 8: return 350;
    case 9: return 510;
    case 10: return 745;
    case 11: return 1088;
    case 12: return 1587;
    case 13: return 2316;
    case 14: return 3379;
    case 15: return 4930;
    default: CHECK(false); return 0;
    }
}

/* Stage 4: the CPU stops channel 1 between lines l5 and l6 while the others
 * play. The expectation uses the list contents, the observed marker edges and
 * the literal character offsets for one, two and three active LOAD channels. */
static void dma_channels_stage4(uint32_t *stop_before, uint32_t *stop_after)
{
    static const uint8_t offset[4][3] = {{0, 0, 0}, {2, 0, 0}, {3, 11, 0}, {4, 12, 20}};
    const uint64_t edge4 = dma_channels_edge[4];
    CHECK((dma_channels_edge[5] - edge4) % DMA_LINE_TICKS == 0);
    CHECK((dma_channels_edge[6] - edge4) % DMA_LINE_TICKS == 0);
    const uint32_t l5 = (uint32_t)((dma_channels_edge[5] - edge4) / DMA_LINE_TICKS);
    const uint32_t l6 = (uint32_t)((dma_channels_edge[6] - edge4) / DMA_LINE_TICKS);
    /* The oracle holds only while the disable and enable land well inside
     * lines and the stops come in the order 2, 1, 0. */
    CHECK(l5 >= 8 && l6 - l5 >= 8 && l6 - l5 <= 16);
    *stop_before = l5;
    *stop_after = l6;
    unsigned next[3] = {0, 0, 0};
    bool stopped[3] = {false, false, false};
    uint32_t stop_line[3] = {0, 0, 0};
    for (uint32_t line = 0; line < 100; ++line) {
        bool on[3];
        unsigned active = 0;
        for (unsigned c = 0; c < 3; ++c) {
            on[c] = !stopped[c] && (c != 1 || line < l5 || line >= l6);
            active += on[c];
        }
        unsigned rank = 0;
        bool stop_seen = false;
        for (unsigned c = 0; c < 3; ++c) {
            if (!on[c])
                continue;
            if (next[c] < dma_channels_loads[c]) {
                /* The all-LOAD offsets hold only if no STOP ran before it. */
                CHECK(!stop_seen);
                const dma_channels_change change = {
                    (uint16_t)line, offset[active][rank], (uint8_t)(8 + c),
                    dma_channels_cycle[c][next[c] % 4]
                };
                dma_channels_apply(4, &change);
            } else {
                stopped[c] = true;
                stop_line[c] = line;
                stop_seen = true;
            }
            ++next[c];
            ++rank;
        }
    }
    CHECK(stopped[0] && stopped[1] && stopped[2]);
    CHECK(stop_line[2] < stop_line[1] && stop_line[1] < stop_line[0]);
    CHECK(l6 < stop_line[2]);
}

static void dma_channels_replay(gx4000 *machine, uint32_t split, const int16_t *pcm, size_t count)
{
    enum { PCM_CAPACITY = DMA_CHANNELS_CAPTURE_TICKS * 48 / 4000 };
    static int16_t replay[PCM_CAPACITY];
    size_t first, second = 0;
    CHECK(gx4000_reset(machine));
    CHECK(gx4000_advance_audio(machine, split, replay, PCM_CAPACITY, &first));
    if (split < DMA_CHANNELS_CAPTURE_TICKS)
        CHECK(gx4000_advance_audio(machine, DMA_CHANNELS_CAPTURE_TICKS - split, replay + first,
                                   PCM_CAPACITY - first, &second));
    CHECK(first + second == count && memcmp(pcm, replay, count * sizeof(*pcm)) == 0);
}

static void dma_channels_native_test(const char *path)
{
    enum { PCM_CAPACITY = DMA_CHANNELS_CAPTURE_TICKS * 48 / 4000 };
    static int16_t pcm[PCM_CAPACITY];
    const fixture image = read_fixture(path);
    const fixture generated = make_dma_channels_cartridge();
    CHECK(image.size == generated.size && memcmp(image.bytes, generated.bytes, image.size) == 0);
    gx4000 *machine = boot(&image);
    size_t count = 0;
    unsigned marker = 0;

    /* Pass 1: record the machine. The stage edge is the HSYNC that follows
     * each marker, so the live CRTC column has to be read at the marker. */
    for (uint64_t tick = 1; tick <= DMA_CHANNELS_CAPTURE_TICKS; ++tick) {
        size_t n;
        CHECK(gx4000_advance_audio(machine, 1, pcm + count, PCM_CAPACITY - count, &n));
        count += n;
        for (unsigned r = 0; r < 3; ++r)
            dma_channels_seen[r][tick] = gx4000_diagnostic_ay_register(machine, 8 + r);
        const unsigned next_marker = gx4000_diagnostic_ram(machine, DMA_MARKER);
        if (next_marker != marker) {
            CHECK(next_marker == marker + 1 && next_marker <= DMA_CHANNELS_MARKERS);
            marker = next_marker;
            dma_channels_marker_tick[marker] = tick;
            dma_channels_edge[marker] = dma_first_slot(machine, tick) - 8;
        }
    }
    CHECK(marker == DMA_CHANNELS_MARKERS && count == PCM_CAPACITY);

    /* Pass 2: the literal tables and every tick. */
    dma_channels_table(1, dma_channels_stage1, sizeof(dma_channels_stage1) / sizeof(*dma_channels_stage1));
    dma_channels_table(2, dma_channels_stage2, sizeof(dma_channels_stage2) / sizeof(*dma_channels_stage2));
    dma_channels_table(3, dma_channels_stage3, sizeof(dma_channels_stage3) / sizeof(*dma_channels_stage3));
    /* The disabling and enabling writes follow their marker by 24 ticks. Keep
     * the next HSYNC clear of them, and the disable after every slot. */
    for (unsigned m = 4; m <= 6; ++m)
        CHECK(dma_channels_edge[m] >= dma_channels_marker_tick[m] + 24 + 8);
    CHECK(dma_channels_edge[5] <= dma_channels_marker_tick[5] + 24 + 160);
    uint32_t l5, l6;
    dma_channels_stage4(&l5, &l6);
    for (uint64_t tick = 1; tick <= DMA_CHANNELS_CAPTURE_TICKS; ++tick)
        for (unsigned r = 0; r < 3; ++r)
            if (dma_channels_seen[r][tick] != dma_channels_want[r][tick]) {
                unsigned stage = 0;
                for (unsigned s = 1; s <= DMA_CHANNELS_MARKERS; ++s)
                    if (dma_channels_edge[s] <= tick)
                        stage = s;
                fprintf(stderr, "DMA channels tick %llu (stage %u line %llu): register %u "
                                "got %u, expected %u\n",
                        (unsigned long long)tick, stage,
                        (unsigned long long)(stage == 0 ? 0 : (tick - dma_channels_edge[stage]) / DMA_LINE_TICKS),
                        8 + r, (unsigned)dma_channels_seen[r][tick],
                        (unsigned)dma_channels_want[r][tick]);
                exit(EXIT_FAILURE);
            }
    static const uint8_t status[DMA_CHANNELS_STATUS_BYTES] = {
        7, 3, 2, 0, 2, 0, 5, 0, 5, 7, 0
    };
    for (unsigned i = 0; i < DMA_CHANNELS_STATUS_BYTES; ++i)
        CHECK(gx4000_diagnostic_ram(machine, (uint16_t)(DMA_CHANNELS_STATUS + i)) == status[i]);

    bool varied = false;
    for (size_t i = 0; i < count; ++i) {
        const uint64_t tick = ay_sample_tick(i);
        const int expected = dma_channels_level(dma_channels_want[0][tick]) +
                             dma_channels_level(dma_channels_want[1][tick]) +
                             dma_channels_level(dma_channels_want[2][tick]);
        CHECK(pcm[i] == expected);
        varied |= pcm[i] != pcm[0];
    }
    CHECK(varied);

    /* Reset while channels 0 and 1 are both inside a pause. */
    const uint32_t inside = (uint32_t)(dma_channels_edge[1] + 4 * DMA_LINE_TICKS + 100);
    CHECK(gx4000_reset(machine));
    CHECK(gx4000_advance(machine, inside));
    for (unsigned r = 0; r < 3; ++r)
        CHECK(gx4000_diagnostic_ay_register(machine, 8 + r) == dma_channels_want[r][inside]);
    dma_channels_replay(machine, DMA_CHANNELS_CAPTURE_TICKS, pcm, count);
    dma_channels_replay(machine, inside + 1, pcm, count);

    /* Reset in stage 4 while channel 1 is stopped. */
    const uint32_t stopped = (uint32_t)(dma_channels_edge[4] + (uint64_t)(l5 + 2) * DMA_LINE_TICKS);
    CHECK(gx4000_reset(machine));
    CHECK(gx4000_advance(machine, stopped));
    for (unsigned r = 0; r < 3; ++r)
        CHECK(gx4000_diagnostic_ay_register(machine, 8 + r) == dma_channels_want[r][stopped]);
    dma_channels_replay(machine, DMA_CHANNELS_CAPTURE_TICKS, pcm, count);
    dma_channels_replay(machine, stopped + 1, pcm, count);
    CHECK(l6 > l5 + 2);
    gx4000_destroy(machine);
    printf("ASIC DMA channels verified three lists from tick %llu, a mid-play stop at line %u "
           "and restart at line %u, %zu PCM samples\n",
           (unsigned long long)dma_channels_edge[1], l5, l6, count);
}

/* The device test uses only the public asic.h functions. One line is one
 * HSYNC followed by two character clocks, and line 0 runs the first command. */
enum { DMA_A = 0x0801, DMA_B = 0x0802, DMA_C = 0x0803, DMA_NO_LOAD = -1 };

static gx4000_asic dma_device;
static uint8_t dma_ram[65536];

typedef struct {
    uint32_t line;
    int load;
} dma_event;

#define COUNT(array) (sizeof(array) / sizeof(*(array)))

static void dma_state_enable(bool enable)
{
    gx4000_asic_write(&dma_device, 0x6c0f, enable);
}

static void dma_state_start(const uint16_t *list, size_t count, uint8_t prescaler)
{
    memset(&dma_device, 0, sizeof(dma_device));
    memset(dma_ram, 0, sizeof(dma_ram));
    for (size_t i = 0; i < count; ++i) {
        dma_ram[0x4000 + 2 * i] = (uint8_t)list[i];
        dma_ram[0x4001 + 2 * i] = (uint8_t)(list[i] >> 8);
    }
    gx4000_asic_write(&dma_device, 0x6c00, 0);
    gx4000_asic_write(&dma_device, 0x6c01, 0x40);
    gx4000_asic_write(&dma_device, 0x6c02, prescaler);
    dma_state_enable(true);
}

static bool dma_state_active(void)
{
    return (gx4000_asic_read(&dma_device, 0x6c0f) & 1) != 0;
}

static int dma_state_line(void)
{
    int result = DMA_NO_LOAD;
    gx4000_asic_dma_hsync(&dma_device);
    for (unsigned character = 0; character < 2; ++character) {
        uint16_t load;
        if (gx4000_asic_dma_clock(&dma_device, dma_ram, &load)) {
            CHECK(result == DMA_NO_LOAD);
            result = load;
        }
    }
    return result;
}

static void dma_state_check(const char *name, uint32_t line, int expected, bool active)
{
    const int load = dma_state_line();
    if (load != expected || dma_state_active() != active) {
        fprintf(stderr, "DMA state %s, line %lu: got load %d active %d, expected %d and %d\n",
                name, (unsigned long)line, load, dma_state_active(), expected, active);
        exit(EXIT_FAILURE);
    }
}

/* Run lines with exactly the listed loads. The channel stays active on every
 * line, except that STOP on the last line clears it when stops is set. */
static void dma_state_expect(const char *name, uint32_t lines, const dma_event *event,
                             size_t count, bool stops)
{
    size_t next = 0;
    for (uint32_t line = 0; line < lines; ++line) {
        int expected = DMA_NO_LOAD;
        if (next < count && event[next].line == line)
            expected = event[next++].load;
        dma_state_check(name, line, expected, !stops || line + 1 < lines);
    }
    CHECK(next == count);
}

static void dma_state_idle(const char *name, uint32_t lines)
{
    for (uint32_t line = 0; line < lines; ++line)
        dma_state_check(name, line, DMA_NO_LOAD, false);
}

static void dma_state_pause(const char *name, uint16_t pause, uint8_t prescaler,
                            uint32_t next_line)
{
    const uint16_t list[] = {pause, DMA_A, 0x4020};
    const dma_event event = {next_line, DMA_A};
    dma_state_start(list, COUNT(list), prescaler);
    dma_state_expect(name, next_line + 1, &event, 1, false);
    dma_state_check(name, next_line + 1, DMA_NO_LOAD, false);
}

/* PAUSE 6, then write 6C02h after the given line. */
static void dma_state_rewrite(const char *name, uint8_t prescaler, uint32_t after,
                              uint8_t value, uint32_t next_line)
{
    const uint16_t list[] = {0x1006, DMA_A, 0x4020};
    const dma_event event = {next_line - after - 1, DMA_A};
    dma_state_start(list, COUNT(list), prescaler);
    dma_state_expect(name, after + 1, NULL, 0, false);
    gx4000_asic_write(&dma_device, 0x6c02, value);
    dma_state_expect(name, next_line - after, &event, 1, false);
}

/* Multi-channel device cases. One observed line is one HSYNC followed by 24
 * character clocks; a hit is the character (1 is the first clock after the
 * HSYNC) at which a LOAD returned, and the status is the 6C0Fh read after the
 * line. Every expectation is a literal worked out from the slot rule: with n
 * active channels the first one runs at character 1 + n, the next 8 after a
 * LOAD and 1 after anything else. Channel c reads its list at 4000h + 100h * c
 * and every other word is STOP. */
typedef struct {
    const uint16_t *word;
    size_t count;
} dma_list;

typedef struct {
    uint16_t line;
    uint8_t character;
    uint16_t load;
} dma_hit;

typedef struct {
    uint16_t line; /* From this line on, until the next entry. */
    uint8_t status;
} dma_status;

typedef struct {
    bool used;
    uint32_t line;
    unsigned after; /* Clocks of that line before the write. */
    uint16_t address;
    uint8_t value;
} dma_hook;

static uint32_t dma_multi_line_number;
static dma_hook dma_hooks[4];

#define LIST(array) {(array), COUNT(array)}
#define NONE {NULL, 0}

static void dma_multi_start(const dma_list list[3], const uint8_t prescaler[3], uint8_t mask)
{
    memset(&dma_device, 0, sizeof(dma_device));
    memset(dma_hooks, 0, sizeof(dma_hooks));
    dma_multi_line_number = 0;
    for (size_t i = 0; i < sizeof(dma_ram); i += 2) {
        dma_ram[i] = 0x20;
        dma_ram[i + 1] = 0x40;
    }
    for (unsigned c = 0; c < 3; ++c) {
        const uint16_t base = (uint16_t)(0x4000 + 0x100 * c);
        for (size_t i = 0; i < list[c].count; ++i) {
            dma_ram[base + 2 * i] = (uint8_t)list[c].word[i];
            dma_ram[base + 2 * i + 1] = (uint8_t)(list[c].word[i] >> 8);
        }
        gx4000_asic_write(&dma_device, (uint16_t)(0x6c00 + 4 * c), 0);
        gx4000_asic_write(&dma_device, (uint16_t)(0x6c01 + 4 * c), (uint8_t)(base >> 8));
        gx4000_asic_write(&dma_device, (uint16_t)(0x6c02 + 4 * c), prescaler[c]);
    }
    gx4000_asic_write(&dma_device, 0x6c0f, mask);
}

static void dma_multi_at(unsigned slot, uint32_t line, unsigned after, uint16_t address,
                         uint8_t value)
{
    dma_hooks[slot] = (dma_hook){true, line, after, address, value};
}

static void dma_multi_hooks(uint32_t line, unsigned after)
{
    for (unsigned i = 0; i < COUNT(dma_hooks); ++i)
        if (dma_hooks[i].used && dma_hooks[i].line == line && dma_hooks[i].after == after)
            gx4000_asic_write(&dma_device, dma_hooks[i].address, dma_hooks[i].value);
}

static void dma_multi_run(const char *name, uint32_t until, const dma_hit *hit, size_t hits,
                          const dma_status *status, size_t statuses)
{
    while (dma_multi_line_number < until) {
        const uint32_t line = dma_multi_line_number++;
        dma_hit got[4] = {{0, 0, 0}}, want[4] = {{0, 0, 0}};
        size_t got_count = 0, want_count = 0;
        gx4000_asic_dma_hsync(&dma_device);
        dma_multi_hooks(line, 0);
        for (unsigned character = 1; character <= 24; ++character) {
            uint16_t load;
            if (gx4000_asic_dma_clock(&dma_device, dma_ram, &load)) {
                CHECK(got_count < COUNT(got));
                got[got_count++] = (dma_hit){(uint16_t)line, (uint8_t)character, load};
            }
            dma_multi_hooks(line, character);
        }
        for (size_t i = 0; i < hits; ++i)
            if (hit[i].line == line) {
                CHECK(want_count < COUNT(want));
                want[want_count++] = hit[i];
            }
        uint8_t expected = 0xff;
        for (size_t i = 0; i < statuses; ++i)
            if (status[i].line <= line)
                expected = status[i].status;
        const uint8_t actual = gx4000_asic_read(&dma_device, 0x6c0f);
        bool same = got_count == want_count && actual == expected;
        for (size_t i = 0; same && i < got_count; ++i)
            same = got[i].character == want[i].character && got[i].load == want[i].load;
        if (!same) {
            fprintf(stderr, "DMA channels state %s, line %lu: got status %u and %zu loads",
                    name, (unsigned long)line, actual, got_count);
            for (size_t i = 0; i < got_count; ++i)
                fprintf(stderr, " (%u, %04X)", got[i].character, got[i].load);
            fprintf(stderr, ", expected status %u and %zu loads", expected, want_count);
            for (size_t i = 0; i < want_count; ++i)
                fprintf(stderr, " (%u, %04X)", want[i].character, want[i].load);
            fputc('\n', stderr);
            exit(EXIT_FAILURE);
        }
    }
}

static void dma_multi_case(const char *name, const dma_list list[3], const uint8_t prescaler[3],
                           uint8_t mask, uint32_t lines, const dma_hit *hit, size_t hits,
                           const dma_status *status, size_t statuses)
{
    dma_multi_start(list, prescaler, mask);
    dma_multi_run(name, lines, hit, hits, status, statuses);
}

#define RUN(name, lines, hit, st) \
    dma_multi_run(name, lines, hit, COUNT(hit), st, COUNT(st))

static void dma_multi_write(uint16_t address, uint8_t value)
{
    gx4000_asic_write(&dma_device, address, value);
}

/* The Phase 13 disabled-pause and disabled-write cases on channel 1 or 2. */
static void dma_multi_disabled(const char *name, unsigned channel)
{
    static const uint8_t zero[3] = {0, 0, 0};
    const uint16_t word = (uint16_t)(0x0810 + 0x100 * channel);
    const uint16_t words[] = {0x1002, word, 0x4020};
    const dma_list none[3] = {NONE, NONE, NONE};
    dma_list list[3];
    memcpy(list, none, sizeof(list));
    list[channel] = (dma_list)LIST(words);
    uint8_t prescaler[3];
    memcpy(prescaler, zero, sizeof(prescaler));
    prescaler[channel] = 3;
    const uint8_t bit = (uint8_t)(1u << channel);
    const uint16_t prescaler_address = (uint16_t)(0x6c02 + 4 * channel);
    const dma_hit pause_hit[] = {{18, 2, word}};
    const dma_status pause_status[] = {{0, bit}, {3, 0}, {13, bit}};
    dma_multi_start(list, prescaler, bit);
    dma_multi_run(name, 3, pause_hit, COUNT(pause_hit), pause_status, COUNT(pause_status));
    dma_multi_write(0x6c0f, 0);
    dma_multi_run(name, 13, pause_hit, COUNT(pause_hit), pause_status, COUNT(pause_status));
    dma_multi_write(0x6c0f, bit);
    dma_multi_run(name, 19, pause_hit, COUNT(pause_hit), pause_status, COUNT(pause_status));

    const dma_hit write_hit[] = {{9, 2, word}};
    const dma_status write_status[] = {{0, bit}, {2, 0}, {3, bit}};
    dma_multi_start(list, prescaler, bit);
    dma_multi_run(name, 2, write_hit, COUNT(write_hit), write_status, COUNT(write_status));
    dma_multi_write(0x6c0f, 0);
    dma_multi_write(prescaler_address, 3);
    dma_multi_run(name, 3, write_hit, COUNT(write_hit), write_status, COUNT(write_status));
    dma_multi_write(0x6c0f, bit);
    dma_multi_run(name, 10, write_hit, COUNT(write_hit), write_status, COUNT(write_status));

    const dma_hit same_hit[] = {{8, 2, word}};
    const dma_status same_status[] = {{0, bit}};
    dma_multi_start(list, prescaler, bit);
    dma_multi_run(name, 2, same_hit, COUNT(same_hit), same_status, COUNT(same_status));
    dma_multi_write(0x6c0f, 0);
    dma_multi_write(prescaler_address, 3);
    dma_multi_write(0x6c0f, bit);
    dma_multi_run(name, 9, same_hit, COUNT(same_hit), same_status, COUNT(same_status));
}

static void dma_multi_test(void)
{
    static const uint8_t zero[3] = {0, 0, 0};
    static const uint16_t stop[] = {0x4020};

    /* Three channels, every word a LOAD, then STOP. */
    {
        static const uint16_t a[] = {0x0810, 0x0811, 0x4020}, b[] = {0x0910, 0x0911, 0x4020},
                              c[] = {0x0a10, 0x0a11, 0x4020};
        static const dma_list list[3] = {LIST(a), LIST(b), LIST(c)};
        static const dma_hit hit[] = {{0, 4, 0x0810}, {0, 12, 0x0910}, {0, 20, 0x0a10},
                                      {1, 4, 0x0811}, {1, 12, 0x0911}, {1, 20, 0x0a11}};
        static const dma_status st[] = {{0, 7}, {2, 0}};
        dma_multi_case("three loads", list, zero, 7, 3, hit, COUNT(hit), st, COUNT(st));
    }

    /* A no-op takes 1 character, a LOAD 8, whichever channel runs it. */
    {
        static const uint16_t nop[] = {0x4000, 0x4020}, l1[] = {0x0910, 0x4020},
                              l0[] = {0x0810, 0x4020}, l2[] = {0x0a10, 0x4020};
        static const dma_status st[] = {{0, 7}, {1, 0}};
        static const dma_list middle[3] = {LIST(nop), LIST(l1), LIST(nop)};
        static const dma_hit middle_hit[] = {{0, 5, 0x0910}};
        dma_multi_case("no-op, LOAD, no-op", middle, zero, 7, 2, middle_hit, COUNT(middle_hit),
                       st, COUNT(st));
        static const dma_list outer[3] = {LIST(l0), LIST(nop), LIST(l2)};
        static const dma_hit outer_hit[] = {{0, 4, 0x0810}, {0, 13, 0x0a10}};
        dma_multi_case("LOAD, no-op, LOAD", outer, zero, 7, 2, outer_hit, COUNT(outer_hit),
                       st, COUNT(st));

        /* Two channels: their slots are 3 and then 4 or 11. */
        static const dma_status two_01[] = {{0, 3}, {1, 0}}, two_02[] = {{0, 5}, {1, 0}},
                                two_12[] = {{0, 6}, {1, 0}};
        static const dma_list n01[3] = {LIST(nop), LIST(l1), NONE};
        static const dma_hit n01_hit[] = {{0, 4, 0x0910}};
        dma_multi_case("channels 0 and 1, no-op then LOAD", n01, zero, 3, 2, n01_hit,
                       COUNT(n01_hit), two_01, COUNT(two_01));
        static const dma_list l02[3] = {LIST(l0), NONE, LIST(l2)};
        static const dma_hit l02_hit[] = {{0, 3, 0x0810}, {0, 11, 0x0a10}};
        dma_multi_case("channels 0 and 2, LOAD, LOAD", l02, zero, 5, 2, l02_hit,
                       COUNT(l02_hit), two_02, COUNT(two_02));
        static const dma_list n12[3] = {NONE, LIST(nop), LIST(l2)};
        static const dma_hit n12_hit[] = {{0, 4, 0x0a10}};
        dma_multi_case("channels 1 and 2, no-op then LOAD", n12, zero, 6, 2, n12_hit,
                       COUNT(n12_hit), two_12, COUNT(two_12));
        static const dma_list l01[3] = {LIST(l0), LIST(l1), NONE};
        static const dma_hit l01_hit[] = {{0, 3, 0x0810}, {0, 11, 0x0910}};
        dma_multi_case("channels 0 and 1, LOAD, LOAD", l01, zero, 3, 2, l01_hit,
                       COUNT(l01_hit), two_01, COUNT(two_01));

        /* One channel alone runs at character 2 whichever it is. */
        static const dma_list only1[3] = {NONE, LIST(l1), NONE}, only2[3] = {NONE, NONE, LIST(l2)};
        static const dma_hit only1_hit[] = {{0, 2, 0x0910}}, only2_hit[] = {{0, 2, 0x0a10}};
        static const dma_status one_1[] = {{0, 2}, {1, 0}}, one_2[] = {{0, 4}, {1, 0}};
        dma_multi_case("channel 1 alone", only1, zero, 2, 2, only1_hit, COUNT(only1_hit),
                       one_1, COUNT(one_1));
        dma_multi_case("channel 2 alone", only2, zero, 4, 2, only2_hit, COUNT(only2_hit),
                       one_2, COUNT(one_2));
    }

    /* A paused channel takes no slot and is not counted. */
    {
        static const uint16_t a[] = {0x0810, 0x0811, 0x0812, 0x4020},
                              b[] = {0x1002, 0x0910, 0x4020},
                              c[] = {0x0a10, 0x0a11, 0x0a12, 0x4020};
        static const dma_list list[3] = {LIST(a), LIST(b), LIST(c)};
        static const uint8_t slow[3] = {0, 255, 0};
        static const dma_hit hit[] = {{0, 4, 0x0810}, {0, 13, 0x0a10}, {1, 3, 0x0811},
                                      {1, 11, 0x0a11}, {2, 3, 0x0812}, {2, 11, 0x0a12}};
        static const dma_status st[] = {{0, 7}};
        dma_multi_case("paused channel 1", list, slow, 7, 3, hit, COUNT(hit), st, COUNT(st));
    }

    /* A channel whose pause ends on a line takes a slot on that line. */
    {
        static const uint16_t a[] = {0x0810, 0x0811, 0x0812, 0x4020},
                              b[] = {0x1001, 0x0910, 0x4020},
                              c[] = {0x0a10, 0x0a11, 0x0a12, 0x4020};
        static const dma_list list[3] = {LIST(a), LIST(b), LIST(c)};
        static const dma_hit hit[] = {{0, 4, 0x0810}, {0, 13, 0x0a10}, {1, 4, 0x0811},
                                      {1, 12, 0x0910}, {1, 20, 0x0a11}, {2, 4, 0x0812},
                                      {2, 13, 0x0a12}};
        static const dma_status st[] = {{0, 7}, {2, 5}};
        dma_multi_case("pause ends on a line", list, zero, 7, 3, hit, COUNT(hit), st, COUNT(st));
    }

    /* PAUSE 2 on every channel, prescalers 0, 1 and 2. */
    {
        static const uint16_t a[] = {0x1002, 0x0810, 0x4020}, b[] = {0x1002, 0x0910, 0x4020},
                              c[] = {0x1002, 0x0a10, 0x4020};
        static const dma_list list[3] = {LIST(a), LIST(b), LIST(c)};
        static const uint8_t pre[3] = {0, 1, 2};
        static const dma_hit hit[] = {{2, 2, 0x0810}, {4, 2, 0x0910}, {6, 2, 0x0a10}};
        static const dma_status st[] = {{0, 7}, {3, 6}, {5, 4}, {7, 0}};
        dma_multi_case("three prescalers", list, pre, 7, 8, hit, COUNT(hit), st, COUNT(st));
    }

    /* A prescaler write on channel 1 leaves channels 0 and 2 alone. */
    {
        static const uint16_t a[] = {0x1006, 0x0810, 0x4020}, b[] = {0x1006, 0x0910, 0x4020},
                              c[] = {0x1006, 0x0a10, 0x4020};
        static const dma_list list[3] = {LIST(a), LIST(b), LIST(c)};
        static const uint8_t pre[3] = {5, 5, 5};
        static const dma_hit hit[] = {{33, 2, 0x0910}, {36, 3, 0x0810}, {36, 11, 0x0a10}};
        static const dma_status st[] = {{0, 7}, {34, 5}, {37, 0}};
        dma_multi_start(list, pre, 7);
        dma_multi_run("prescaler write on channel 1", 3, hit, COUNT(hit), st, COUNT(st));
        dma_multi_write(0x6c06, 5);
        dma_multi_run("prescaler write on channel 1", 38, hit, COUNT(hit), st, COUNT(st));
    }

    /* STOP first on each channel in turn, the others run no-op, no-op, STOP. */
    for (unsigned c = 0; c < 3; ++c) {
        static const uint16_t run[] = {0x4000, 0x4000, 0x4020};
        const dma_list list[3] = {c == 0 ? (dma_list)LIST(stop) : (dma_list)LIST(run),
                                  c == 1 ? (dma_list)LIST(stop) : (dma_list)LIST(run),
                                  c == 2 ? (dma_list)LIST(stop) : (dma_list)LIST(run)};
        const dma_status st[] = {{0, (uint8_t)(7 & ~(1u << c))}, {2, 0}};
        dma_multi_case("STOP on one channel", list, zero, 7, 3, NULL, 0, st, COUNT(st));
    }

    /* Registers with no function change nothing, before or during play. */
    {
        static const uint16_t a[] = {0x1002, 0x0810, 0x4020}, b[] = {0x1002, 0x0910, 0x4020},
                              c[] = {0x1002, 0x0a10, 0x4020};
        static const dma_list list[3] = {LIST(a), LIST(b), LIST(c)};
        static const uint8_t pre[3] = {2, 2, 2};
        static const dma_hit hit[] = {{6, 4, 0x0810}, {6, 12, 0x0910}, {6, 20, 0x0a10}};
        static const dma_status st[] = {{0, 7}, {7, 0}};
        static const uint16_t unused[] = {0x6c03, 0x6c07, 0x6c0b, 0x6c0c, 0x6c0d, 0x6c0e};
        dma_multi_start(list, pre, 7);
        for (uint32_t line = 0; line < 8; ++line) {
            for (size_t i = 0; i < COUNT(unused); ++i)
                dma_multi_write(unused[i], 0xff);
            dma_multi_run("unused registers", line + 1, hit, COUNT(hit), st, COUNT(st));
        }
    }

    /* The mask reads back its low three bits only; 6C04h reads as unmapped. */
    memset(&dma_device, 0, sizeof(dma_device));
    dma_multi_write(0x6c0f, 0xff);
    CHECK(gx4000_asic_read(&dma_device, 0x6c0f) == 7);
    dma_multi_write(0x6c0f, 0x78);
    CHECK(gx4000_asic_read(&dma_device, 0x6c0f) == 0);
    dma_multi_write(0x6c0f, 0x05);
    CHECK(gx4000_asic_read(&dma_device, 0x6c0f) == 5);
    CHECK(gx4000_asic_read(&dma_device, 0x6c04) == 0xff);

    /* Disable channel 0 after the HSYNC and before its slot, then enable it. */
    {
        static const uint16_t a[] = {0x0810, 0x0811, 0x4020}, b[] = {0x0910, 0x0911, 0x4020},
                              c[] = {0x0a10, 0x0a11, 0x4020};
        static const dma_list list[3] = {LIST(a), LIST(b), LIST(c)};
        static const dma_hit hit[] = {{0, 4, 0x0910}, {0, 12, 0x0a10}, {1, 4, 0x0810},
                                      {1, 12, 0x0911}, {1, 20, 0x0a11}};
        static const dma_status st[] = {{0, 6}, {1, 7}};
        dma_multi_start(list, zero, 7);
        dma_multi_at(0, 0, 0, 0x6c0f, 6);
        dma_multi_run("disable before the slot", 1, hit, COUNT(hit), st, COUNT(st));
        dma_multi_write(0x6c0f, 7);
        dma_multi_run("enable again", 2, hit, COUNT(hit), st, COUNT(st));

        /* Disable channel 1 after channel 0 ran; channel 2 takes its slot. */
        static const dma_hit later[] = {{0, 4, 0x0810}, {0, 12, 0x0a10}};
        static const dma_status later_status[] = {{0, 5}};
        dma_multi_start(list, zero, 7);
        dma_multi_at(0, 0, 5, 0x6c0f, 5);
        dma_multi_run("disable the middle channel", 1, later, COUNT(later), later_status,
                      COUNT(later_status));

        /* Disable every pending channel after channel 0 ran. */
        static const dma_hit last[] = {{0, 4, 0x0810}, {1, 2, 0x0811}};
        static const dma_status last_status[] = {{0, 1}, {2, 0}};
        dma_multi_start(list, zero, 7);
        dma_multi_at(0, 0, 5, 0x6c0f, 1);
        dma_multi_run("disable the last pending channels", 3, last, COUNT(last), last_status,
                      COUNT(last_status));

        /* Disable everything after the HSYNC. */
        static const dma_hit none_hit[] = {{1, 4, 0x0810}, {1, 12, 0x0910}, {1, 20, 0x0a10}};
        static const dma_status none_status[] = {{0, 0}, {1, 7}};
        dma_multi_start(list, zero, 7);
        dma_multi_at(0, 0, 0, 0x6c0f, 0);
        dma_multi_run("disable all", 1, none_hit, COUNT(none_hit), none_status, COUNT(none_status));
        dma_multi_write(0x6c0f, 7);
        dma_multi_run("enable all", 2, none_hit, COUNT(none_hit), none_status, COUNT(none_status));

        /* Writing the same mask again, in any slot, changes nothing. */
        static const dma_hit same_hit[] = {{0, 4, 0x0810}, {0, 12, 0x0910}, {0, 20, 0x0a10},
                                           {1, 4, 0x0811}, {1, 12, 0x0911}, {1, 20, 0x0a11}};
        static const dma_status same_status[] = {{0, 7}, {2, 0}};
        dma_multi_start(list, zero, 7);
        dma_multi_at(0, 0, 0, 0x6c0f, 7);
        dma_multi_at(1, 0, 6, 0x6c0f, 7);
        dma_multi_at(2, 1, 0, 0x6c0f, 7);
        dma_multi_at(3, 1, 13, 0x6c0f, 7);
        dma_multi_run("mask rewrite", 3, same_hit, COUNT(same_hit), same_status,
                      COUNT(same_status));
    }

    /* Writing the enable bit again does not cut a pause short. */
    {
        static const uint16_t a[] = {0x1003, 0x0810, 0x4020};
        static const dma_list list[3] = {LIST(a), NONE, NONE};
        static const uint8_t pre[3] = {5, 0, 0};
        static const dma_hit hit[] = {{18, 2, 0x0810}};
        static const dma_status st[] = {{0, 1}, {19, 0}};
        dma_multi_start(list, pre, 1);
        for (uint32_t line = 0; line < 19; ++line) {
            dma_multi_run("enable on every line", line + 1, hit, COUNT(hit), st, COUNT(st));
            dma_multi_write(0x6c0f, 1);
        }
        dma_multi_run("enable on every line", 20, hit, COUNT(hit), st, COUNT(st));
    }

    /* Start, stop and restart one channel at a time. */
    {
        static const uint16_t a[] = {0x0810, 0x0811, 0x4020},
                              b[] = {0x0910, 0x4020, 0x0911, 0x4020},
                              c[] = {0x0a10, 0x4020, 0x0a11, 0x4020, 0x0a12, 0x4020};
        static const dma_list list[3] = {LIST(a), LIST(b), LIST(c)};
        static const dma_hit hit[] = {{0, 2, 0x0910}, {2, 2, 0x0911}, {4, 2, 0x0910},
                                      {6, 2, 0x0a10}, {8, 3, 0x0810}, {8, 11, 0x0a11},
                                      {9, 3, 0x0811}};
        static const dma_status st[] = {{0, 2}, {1, 0}, {2, 2}, {3, 0}, {4, 2}, {5, 0},
                                        {6, 4}, {7, 0}, {8, 5}, {9, 1}, {10, 0}};
        dma_multi_start(list, zero, 2);
        dma_multi_run("start channel 1", 2, hit, COUNT(hit), st, COUNT(st));
        dma_multi_write(0x6c0f, 2);
        dma_multi_run("restart channel 1", 4, hit, COUNT(hit), st, COUNT(st));
        dma_multi_write(0x6c04, 0);
        dma_multi_write(0x6c05, 0x41);
        dma_multi_write(0x6c0f, 2);
        dma_multi_run("restart from the start", 6, hit, COUNT(hit), st, COUNT(st));
        dma_multi_write(0x6c0f, 4);
        dma_multi_run("start channel 2", 8, hit, COUNT(hit), st, COUNT(st));
        dma_multi_write(0x6c0f, 5);
        dma_multi_run("start channels 0 and 2", 11, hit, COUNT(hit), st, COUNT(st));
    }

    dma_multi_disabled("channel 1", 1);
    dma_multi_disabled("channel 2", 2);

    /* Known limit: rewriting an address keeps pause and loop state. */
    {
        static const uint16_t b[] = {0x1003, 0x0910, 0x4020};
        static const dma_list list[3] = {NONE, LIST(b), NONE};
        static const dma_hit hit[] = {{3, 2, 0x0911}};
        static const dma_status st[] = {{0, 2}, {4, 0}};
        dma_multi_start(list, zero, 2);
        dma_ram[0x4180] = 0x11;
        dma_ram[0x4181] = 0x09;
        dma_multi_run("address rewrite in a pause", 2, hit, COUNT(hit), st, COUNT(st));
        dma_multi_write(0x6c04, 0x80);
        dma_multi_write(0x6c05, 0x41);
        dma_multi_run("address rewrite in a pause", 5, hit, COUNT(hit), st, COUNT(st));

        static const uint16_t a[] = {0x2001, 0x0810, 0x4001, 0x0811, 0x4020};
        static const dma_list loop[3] = {LIST(a), NONE, NONE};
        static const dma_hit loop_hit[] = {{1, 2, 0x0810}, {3, 2, 0x0810}, {5, 2, 0x0811}};
        static const dma_status loop_status[] = {{0, 1}, {6, 0}};
        dma_multi_start(loop, zero, 1);
        dma_ram[0x4080] = 0x01;
        dma_ram[0x4081] = 0x40;
        dma_ram[0x4082] = 0x12;
        dma_ram[0x4083] = 0x08;
        dma_multi_run("address rewrite in a loop", 2, loop_hit, COUNT(loop_hit), loop_status,
                      COUNT(loop_status));
        dma_multi_write(0x6c00, 0x80);
        dma_multi_write(0x6c01, 0x40);
        dma_multi_run("address rewrite in a loop", 7, loop_hit, COUNT(loop_hit), loop_status,
                      COUNT(loop_status));
    }

    /* Reset in the middle of a sequence. */
    {
        static const uint16_t a[] = {0x0810, 0x0811, 0x0812, 0x4020},
                              b[] = {0x0910, 0x0911, 0x0912, 0x4020},
                              c[] = {0x0a10, 0x0a11, 0x0a12, 0x4020};
        static const dma_list list[3] = {LIST(a), LIST(b), LIST(c)};
        static const dma_hit hit[] = {{0, 4, 0x0810}, {0, 12, 0x0910}, {0, 20, 0x0a10},
                                      {1, 4, 0x0811}, {1, 12, 0x0911}, {1, 20, 0x0a11}};
        static const dma_status st[] = {{0, 7}, {2, 0}};
        dma_multi_start(list, zero, 7);
        dma_multi_run("before reset", 2, hit, COUNT(hit), st, COUNT(st));
        memset(&dma_device, 0, sizeof(dma_device));
        CHECK(gx4000_asic_read(&dma_device, 0x6c0f) == 0);
        dma_multi_run("after reset", 6, hit, COUNT(hit), st, COUNT(st));
    }
}

static void dma_state_test(void)
{
    dma_state_pause("PAUSE 4095 prescaler 255", 0x1fff, 255, 1048320);
    dma_state_pause("PAUSE 1 prescaler 255", 0x1001, 255, 256); /* Unmeasured. */
    dma_state_pause("PAUSE 0 prescaler 255", 0x1000, 255, 1);
    dma_state_pause("PAUSE 1 prescaler 0", 0x1001, 0, 1);

    const uint16_t most[] = {0x2fff, DMA_A, 0x4001, DMA_B, 0x4020};
    dma_state_start(most, COUNT(most), 0);
    for (uint32_t line = 0; line <= 8194; ++line) {
        const int expected = line % 2 != 0 && line <= 8191 ? DMA_A
                           : line == 8193 ? DMA_B : DMA_NO_LOAD;
        dma_state_check("REPEAT 4095", line, expected, line < 8194);
    }

    const uint16_t once[] = {0x2001, DMA_A, 0x4001, DMA_B, 0x4020};
    const dma_event once_loads[] = {{1, DMA_A}, {3, DMA_A}, {5, DMA_B}};
    dma_state_start(once, COUNT(once), 0);
    dma_state_expect("REPEAT 1", 7, once_loads, COUNT(once_loads), true);

    const uint16_t zero[] = {0x2001, DMA_A, 0x2000, 0x4001, DMA_B, 0x4020};
    const dma_event zero_loads[] = {{1, DMA_A}, {4, DMA_A}, {7, DMA_B}};
    dma_state_start(zero, COUNT(zero), 0);
    dma_state_expect("REPEAT 0 inside a loop", 9, zero_loads, COUNT(zero_loads), true);

    const uint16_t second[] = {0x2005, DMA_A, 0x2001, DMA_B, 0x4001, DMA_C, 0x4020};
    const dma_event second_loads[] = {{1, DMA_A}, {3, DMA_B}, {5, DMA_B}, {7, DMA_C}};
    dma_state_start(second, COUNT(second), 0);
    dma_state_expect("second REPEAT", 9, second_loads, COUNT(second_loads), true);

    const uint16_t both[] = {0x2001, DMA_A, 0x4021, DMA_B, 0x4020};
    const dma_event first_run = {1, DMA_A}, second_run = {0, DMA_A}, third_run = {0, DMA_B};
    dma_state_start(both, COUNT(both), 0);
    dma_state_expect("LOOP with STOP", 3, &first_run, 1, true);
    dma_state_idle("LOOP with STOP", 4);
    dma_state_enable(true);
    dma_state_expect("LOOP with STOP again", 2, &second_run, 1, true);
    dma_state_enable(true);
    dma_state_expect("after LOOP with STOP", 2, &third_run, 1, true);

    const uint16_t int_loop[] = {0x2001, DMA_A, 0x4011, DMA_B, 0x4020};
    dma_state_start(int_loop, COUNT(int_loop), 0);
    dma_state_expect("4011h", 7, once_loads, COUNT(once_loads), true);

    const uint16_t int_stop[] = {DMA_A, 0x4030, DMA_B};
    dma_state_start(int_stop, COUNT(int_stop), 0);
    dma_state_expect("4030h", 2, &second_run, 1, true);
    dma_state_idle("4030h", 4);

    const uint16_t unlisted[] = {0x3001, 0x4002, 0x5001, 0x8f00, DMA_A, 0x4020};
    const dma_event unlisted_load = {4, DMA_A};
    dma_state_start(unlisted, COUNT(unlisted), 0);
    dma_state_expect("unlisted words", 6, &unlisted_load, 1, true);

    dma_state_rewrite("equal prescaler write", 5, 2, 5, 33);
    dma_state_rewrite("larger prescaler write", 2, 4, 6, 33);
    dma_state_rewrite("smaller prescaler write", 7, 3, 1, 14);

    const uint16_t paused[] = {0x1002, DMA_A, 0x4020};
    const dma_event sixth = {5, DMA_A}, seventh = {6, DMA_A};
    dma_state_start(paused, COUNT(paused), 3);
    dma_state_expect("disabled pause", 3, NULL, 0, false);
    dma_state_enable(false);
    dma_state_idle("disabled pause", 10);
    dma_state_enable(true);
    dma_state_expect("resumed pause", 6, &sixth, 1, false);

    dma_state_start(paused, COUNT(paused), 3);
    dma_state_expect("disabled write", 2, NULL, 0, false);
    dma_state_enable(false);
    gx4000_asic_write(&dma_device, 0x6c02, 3);
    dma_state_idle("disabled write", 1);
    dma_state_enable(true);
    dma_state_expect("after disabled write", 7, &seventh, 1, false);

    /* The same with no HSYNC between the disable and the enable. */
    dma_state_start(paused, COUNT(paused), 3);
    dma_state_expect("same-line disabled write", 2, NULL, 0, false);
    dma_state_enable(false);
    gx4000_asic_write(&dma_device, 0x6c02, 3);
    dma_state_enable(true);
    dma_state_expect("after same-line disabled write", 7, &seventh, 1, false);

    /* A write between HSYNC and the slot that runs PAUSE precedes the pause. */
    dma_state_start(paused, COUNT(paused), 255);
    gx4000_asic_dma_hsync(&dma_device);
    gx4000_asic_write(&dma_device, 0x6c02, 255);
    for (unsigned clock = 0; clock < 2; ++clock) {
        uint16_t load;
        CHECK(!gx4000_asic_dma_clock(&dma_device, dma_ram, &load));
    }
    const dma_event whole = {511, DMA_A};
    dma_state_expect("write before PAUSE", 512, &whole, 1, false);

    const dma_event before = {1, DMA_A}, after[] = {{1, DMA_A}, {3, DMA_B}};
    dma_state_start(once, COUNT(once), 0);
    dma_state_expect("disabled loop", 2, &before, 1, false);
    dma_state_enable(false);
    dma_state_idle("disabled loop", 4);
    dma_state_enable(true);
    dma_state_expect("resumed loop", 5, after, COUNT(after), true);

    dma_multi_test();

    puts("ASIC DMA channel state verified pause, repeat and control-bit boundaries");
}

static void ay_marker_ticks(const fixture *image, uint64_t ticks[AY_MARKER_COUNT])
{
    gx4000 *machine = boot(image);
    for (unsigned marker = AY_SILENCE; marker < AY_MARKER_COUNT; ++marker) {
        while (gx4000_diagnostic_ram(machine, AY_MARKER) != marker &&
               gx4000_diagnostic_ticks(machine) < AY_CAPTURE_TICKS)
            CHECK(gx4000_advance(machine, 1));
        CHECK(gx4000_diagnostic_ram(machine, AY_MARKER) == marker);
        ticks[marker] = gx4000_diagnostic_ticks(machine);
    }
    gx4000_destroy(machine);
}

static void ay_native_test(const char *path)
{
    const fixture generated = make_ay_cartridge();
    const fixture image = read_fixture(path);
    CHECK(image.size == generated.size);
    CHECK(memcmp(image.bytes, generated.bytes, image.size) == 0);

    int16_t reference[AY_CAPTURE_SAMPLES], capture[AY_CAPTURE_SAMPLES];
    gx4000 *machine = boot(&image);
    size_t count = 0;
    CHECK(gx4000_advance_audio(machine, AY_CAPTURE_TICKS, reference, AY_CAPTURE_SAMPLES, &count));
    CHECK(count == AY_CAPTURE_SAMPLES);

    CHECK(gx4000_reset(machine));
    CHECK(gx4000_advance_audio(machine, AY_CAPTURE_TICKS, capture, AY_CAPTURE_SAMPLES, &count));
    CHECK(count == AY_CAPTURE_SAMPLES && memcmp(reference, capture, sizeof(reference)) == 0);

    CHECK(gx4000_reset(machine));
    const uint32_t partitions[] = {83, 1, 31, 97, 32771, 65519, 131071};
    uint32_t advanced = 0;
    size_t used = 0;
    for (size_t i = 0; i < sizeof(partitions) / sizeof(*partitions); ++i) {
        CHECK(gx4000_advance_audio(machine, partitions[i], capture + used,
                                   AY_CAPTURE_SAMPLES - used, &count));
        advanced += partitions[i];
        used += count;
    }
    CHECK(gx4000_advance_audio(machine, AY_CAPTURE_TICKS - advanced, capture + used,
                               AY_CAPTURE_SAMPLES - used, &count));
    CHECK(used + count == AY_CAPTURE_SAMPLES && memcmp(reference, capture, sizeof(reference)) == 0);

    CHECK(gx4000_reset(machine));
    const uint32_t prefix = 123457;
    CHECK(gx4000_advance(machine, prefix));
    const size_t prefix_samples = ay_samples_before(prefix + 1);
    CHECK(gx4000_advance_audio(machine, AY_CAPTURE_TICKS - prefix, capture,
                               AY_CAPTURE_SAMPLES - prefix_samples, &count));
    CHECK(count == AY_CAPTURE_SAMPLES - prefix_samples &&
          memcmp(capture, reference + prefix_samples, count * sizeof(*reference)) == 0);

    uint64_t marker[AY_MARKER_COUNT] = {0};
    ay_marker_ticks(&image, marker);
    for (size_t sample = 0; sample < ay_samples_before(marker[AY_SILENCE]); ++sample)
        CHECK(reference[sample] == 0);
    ay_check_noise(reference, marker);
    ay_check_envelope(reference, marker[AY_SLOW_DECAY], marker[AY_ZERO_DIVIDER], marker[AY_SLOW_DECAY], 256, 0);
    ay_check_envelope(reference, marker[AY_ZERO_SAW], marker[AY_NORMAL_DIVIDER], marker[AY_ZERO_SAW], 0, 8);
    ay_check_envelope(reference, marker[AY_ATTACK_HOLD], marker[AY_TRIANGLE], marker[AY_NORMAL_DIVIDER], 50, 13);
    ay_check_envelope(reference, marker[AY_TRIANGLE], marker[AY_SAW], marker[AY_TRIANGLE], 50, 14);
    ay_check_envelope(reference, marker[AY_SAW], marker[AY_RETRIGGER], marker[AY_TRIANGLE], 50, 8);
    ay_check_envelope(reference, marker[AY_RETRIGGER], marker[AY_DECAY], marker[AY_TRIANGLE], 50, 8);
    ay_check_envelope(reference, marker[AY_DECAY], marker[AY_FIXED_B] - 3 * AY_WRITE_TICKS, marker[AY_TRIANGLE], 50, 0);

    const size_t fixed_first = ay_samples_before(marker[AY_FIXED_B]);
    const size_t fixed_after = ay_samples_before(marker[AY_END]);
    const uint64_t before_fixed_period = (ay_write_tick(marker[AY_FIXED_B]) - 3 * AY_WRITE_TICKS - 1) / 32;
    for (size_t sample = fixed_first; sample < fixed_after; ++sample) {
        const uint64_t events = ay_sample_tick(sample) / 32;
        const bool tone_high = ((before_fixed_period + (events - before_fixed_period) / 125) & 1) != 0;
        CHECK(reference[sample] == (tone_high ? 112 : -112));
    }
    gx4000_destroy(machine);
    puts("authored AY noise, envelope timing, restart, and deterministic PCM verified");
}

typedef struct {
    const char *name;
    uint8_t bytes[3];
    uint8_t size;
    uint8_t fetches; /* M1 cycles: two for a prefixed opcode. */
    uint8_t us;      /* Published duration. */
} wait_row;

/* Program and expectations come from one table so they cannot drift.
 * Durations are the published Amstrad CPC timings (CPC timing cheat sheet, from
 * cpctech instrtim data, and ACCC 1.11 section 26). Applying them to the GX4000
 * is an inference. BC stays &FFFF up to LDI and is &FEFE after OUTI, so the
 * port writes decode to no device. */
static const wait_row wait_rows[] = {
    {"NOP", {0x00}, 1, 1, 1},
    {"LD r,n", {0x06, 0xff}, 2, 1, 2},
    {"INC rr", {0x13}, 1, 1, 2},
    {"LD rr,nn", {0x01, 0xff, 0xff}, 3, 1, 3},
    {"ADD HL,rr", {0x09}, 1, 1, 3},
    {"JR", {0x18, 0x00}, 2, 1, 3},
    /* The next four rows are the unaligned sequence from ACCC 1.11. */
    {"OUT (n),A", {0xd3, 0xff}, 2, 1, 3},
    {"OUT (n),A again", {0xd3, 0xff}, 2, 1, 3},
    {"NOP after OUT", {0x00}, 1, 1, 1},
    {"second NOP after OUT", {0x00}, 1, 1, 1},
    {"LD (nn),A", {0x32, 0x00, 0x80}, 3, 1, 4},
    {"OUT (C),r", {0xed, 0x79}, 2, 2, 4},
    {"PUSH rr", {0xc5}, 1, 1, 4},
    {"LDI", {0xed, 0xa0}, 2, 2, 5},
    {"OUTI", {0xed, 0xa3}, 2, 2, 5},
    {"EX (SP),HL", {0xe3}, 1, 1, 6},
    {"CALL nn", {0xcd}, 3, 1, 5} /* To the following instruction. */
};

enum {
    WAIT_ROWS = sizeof(wait_rows) / sizeof(wait_rows[0]),
    WAIT_SLED = 4096,
    WAIT_DEADLINE = 60000
};

typedef struct {
    uint16_t row[WAIT_ROWS + 1]; /* Each row, then the address after the last. */
    uint16_t halt;
    uint16_t sled;
} wait_layout;

static fixture make_wait_cartridge(wait_layout *layout)
{
    fixture code = {0};
    static const uint8_t zeros[256] = {0};
    const uint8_t start[] = {0xf3, 0xc3, 0x00, 0x01}; /* DI; JP &0100 */
    append(&code, start, sizeof(start));
    append(&code, zeros, 0x38 - code.size);
    const uint8_t handler = 0xc9; /* IM 1 handler: RET */
    append(&code, &handler, 1);
    append(&code, zeros, 0x100 - code.size);

    const uint8_t setup[] = {
        0x31, 0x00, 0x90, /* LD SP,&9000 */
        0x21, 0x00, 0x80, /* LD HL,&8000 */
        0x11, 0x00, 0x81, /* LD DE,&8100 */
        0x01, 0xff, 0xff, /* LD BC,&FFFF */
        0x3e, 0xff        /* LD A,&FF */
    };
    append(&code, setup, sizeof(setup));
    for (size_t i = 0; i < WAIT_ROWS; ++i) {
        layout->row[i] = (uint16_t)code.size;
        uint8_t bytes[sizeof(wait_rows[i].bytes)];
        memcpy(bytes, wait_rows[i].bytes, sizeof(bytes));
        if (bytes[0] == 0xcd) {
            const uint16_t next = (uint16_t)(code.size + wait_rows[i].size);
            bytes[1] = (uint8_t)next;
            bytes[2] = (uint8_t)(next >> 8);
        }
        append(&code, bytes, wait_rows[i].size);
    }
    layout->row[WAIT_ROWS] = (uint16_t)code.size;

    /* Raster interrupts every 52 lines of 64 us. */
    crtc_write(&code, 0, 63);
    crtc_write(&code, 2, 46);
    crtc_write(&code, 3, 0x8e);
    const uint8_t mode[] = {0xed, 0x56}; /* IM 1 */
    append(&code, mode, sizeof(mode));
    out_byte(&code, 0x7f, 0x92); /* Clear the divider and pending IRQ. */
    const uint8_t enable = 0xfb, halt = 0x76, inc_bc = 0x03;
    append(&code, &enable, 1);
    layout->halt = (uint16_t)code.size;
    append(&code, &halt, 1);
    append(&code, &enable, 1);
    layout->sled = (uint16_t)code.size;
    for (unsigned i = 0; i < WAIT_SLED; ++i)
        append(&code, &inc_bc, 1);
    append(&code, &halt, 1);
    return wrap_timing_cartridge(&code);
}

/* Advance one tick and report whether an opcode fetch was released. */
static bool next_release(gx4000 *machine, gx4000_fetch *out)
{
    const uint64_t tick = gx4000_diagnostic_ticks(machine);
    CHECK(gx4000_advance(machine, 1));
    *out = gx4000_diagnostic_fetch(machine);
    return tick != 0 && out->tick == tick;
}

/* IM1 acknowledge is 5 us in the published general case. It is 4 us after
 * INC/DEC rr, LD SP,HL, EX (SP),HL, not-taken RET cc, LD I,A, LD R,A, LD A,I,
 * LD A,R, LDI, LDD and repeating LDIR/LDDR/CPIR/CPDR iterations. That list is
 * the vendored core's opcode sweep and agrees with emulator rules. Real CPC
 * loop counts cover only part of it (INC HL, LD A,R, LDI and EX (SP),HL were
 * measured) and SHAKER photographs, as read by the bemu author, add DEC HL,
 * DEC IY, LD A,I and LD A,R. The loop counts used IM 2, so applying them to
 * IM1 is an inference. No direct Plus or GX4000 duration measurement of the
 * 4 us case was found. Real-machine disagreements remain open: non-repeating
 * CPI, and the NOP loop counts in the IM 2 probe. CPI and CPD are not
 * asserted here. */
static void wait_test(void)
{
    wait_layout layout;
    const fixture image = make_wait_cartridge(&layout);
    gx4000 *machine = boot(&image);
    size_t row = 0;
    unsigned releases = 0, arrivals = 0;
    gx4000_fetch fetch, previous = {0}, row_fetch = {0};
    uint64_t unaligned = 0; /* First release tick off the 4 tick grid. */
    while (arrivals < 2 && gx4000_diagnostic_ticks(machine) < WAIT_DEADLINE) {
        if (!next_release(machine, &fetch))
            continue;
        if (fetch.tick % 4 != 0 && unaligned == 0)
            unaligned = fetch.tick;
        if (row <= WAIT_ROWS && fetch.address == layout.row[row]) {
            if (row > 0) {
                const wait_row *done = &wait_rows[row - 1];
                const uint64_t ticks = fetch.tick - row_fetch.tick;
                if (ticks != 4u * done->us) {
                    fprintf(stderr, "wait row %s: got %llu ticks, expected %u\n",
                            done->name, (unsigned long long)ticks, 4u * done->us);
                    exit(EXIT_FAILURE);
                }
                if (releases != done->fetches) {
                    fprintf(stderr, "wait row %s: got %u fetches, expected %u\n",
                            done->name, releases, (unsigned)done->fetches);
                    exit(EXIT_FAILURE);
                }
            }
            row_fetch = fetch;
            releases = 1;
            ++row;
        } else if (row <= WAIT_ROWS) {
            ++releases;
        } else if (fetch.address == 0x38) {
            /* Both cases total 24 ticks: 1 + 5 us from the last halted fetch,
             * and 2 + 4 us from the last INC BC fetch. The preceding address
             * and opcode tell them apart. */
            const char *name = arrivals == 0 ? "IM1 after HALT" : "IM1 after INC BC";
            if (arrivals == 0)
                CHECK(previous.address == layout.halt && previous.opcode == 0x76);
            else
                CHECK(previous.address >= layout.sled &&
                      previous.address < layout.sled + WAIT_SLED &&
                      previous.opcode == 0x03);
            const uint64_t ticks = fetch.tick - previous.tick;
            if (ticks != 24) {
                fprintf(stderr, "wait row %s: got %llu ticks, expected 24\n",
                        name, (unsigned long long)ticks);
                exit(EXIT_FAILURE);
            }
            ++arrivals;
        }
        previous = fetch;
    }
    if (arrivals < 2) {
        fprintf(stderr, "wait row %s: never completed\n",
                row == 0 ? wait_rows[0].name
                         : row <= WAIT_ROWS ? wait_rows[row - 1].name
                         : arrivals == 0 ? "IM1 after HALT" : "IM1 after INC BC");
        exit(EXIT_FAILURE);
    }
    /* Checked after the durations, so missing waits fail on a named row. */
    if (unaligned != 0) {
        fprintf(stderr, "wait release at tick %llu is not a multiple of 4\n",
                (unsigned long long)unaligned);
        exit(EXIT_FAILURE);
    }
    printf("wait states verified for %u instructions, unaligned OUT and NOP pairs, "
           "and IM1 after HALT and INC BC\n", (unsigned)WAIT_ROWS);
    gx4000_destroy(machine);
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

/* Replay the fixture to the acknowledge tick. Return the tick at which the
 * interrupted instruction would have been followed by the next opcode fetch,
 * from the last released fetch and the published CPC durations. */
static uint64_t poll_instruction_end(gx4000 *replay, gx4000_raster_irq irq)
{
    while (gx4000_diagnostic_ticks(replay) < irq.acknowledged)
        CHECK(gx4000_advance(replay, 1));
    const gx4000_fetch last = gx4000_diagnostic_fetch(replay);
    uint64_t start = last.tick;
    unsigned remaining = 0; /* Microseconds still to run from that fetch. */
    switch (last.opcode) {
    case 0x01: remaining = 3; break; /* LD BC,nn */
    case 0x3e: remaining = 2; break; /* LD A,n */
    case 0x32: remaining = 4; break; /* LD (nn),A */
    case 0xe6: remaining = 2; break; /* AND n */
    case 0x20: remaining = 3; break; /* JR NZ, taken */
    case 0xc3: remaining = 3; break; /* JP nn */
    case 0x79:                       /* second fetch of OUT (C),A */
    case 0x78:                       /* second fetch of IN A,(C) */
        remaining = 3;
        start -= 4;
        break;
    default:
        CHECK(!"unexpected opcode in the poll loop");
    }
    const uint64_t end = last.tick + 4u * remaining;
    /* The interrupt is taken at the first instruction boundary after it. */
    CHECK(start <= irq.asserted && irq.asserted < end);
    return end;
}

static void expect_irq(gx4000 *machine, const fixture *image,
                       const gx4000_frame *frame, unsigned target)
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

    gx4000 *replay = boot(image);
    const uint64_t end = poll_instruction_end(replay, irq);
    CHECK(irq.acknowledged == end);
    /* No poll loop instruction shortens the acknowledge, so it takes 5 us and
     * the handler's first opcode releases 20 ticks on. */
    gx4000_fetch fetch = gx4000_diagnostic_fetch(replay);
    while (fetch.address != 0x38 && gx4000_diagnostic_ticks(replay) < end + 64) {
        CHECK(gx4000_advance(replay, 1));
        fetch = gx4000_diagnostic_fetch(replay);
    }
    CHECK(fetch.address == 0x38 && fetch.tick == end + 20);
    gx4000_destroy(replay);

    /* The handler stores the colour in two bytes. The second write is 60
     * ticks after its first fetch: PUSH AF 16, LD A,n 8, LD (nn),A 16,
     * LD A,n 8, then 12 into the second LD (nn),A. Characters drawn before it
     * on the next line show the old colour with only the first byte changed. */
    const uint64_t write = end + 20 + 60;
    const uint64_t line = irq.frame_start + 256u * (target + 1);
    CHECK(write > line && write < line + 40u * 4);
    const unsigned c = (unsigned)((write - line) / 4);
    expect_pixel(frame, 0, target, 170, 153, 51);
    expect_pixel(frame, 639, target, 170, 153, 51);
    expect_pixel(frame, 0, target + 1, 255, 153, 0);
    expect_pixel(frame, 16 * c - 1, target + 1, 255, 153, 0);
    expect_pixel(frame, 16 * c, target + 1, 255, 0, 0);
    expect_pixel(frame, 639, target + 1, 255, 0, 0);
    expect_pixel(frame, 0, target + 2, 255, 0, 0);
    printf("PRI %u: HSYNC at frame offset %llu, CPU ack after %llu ticks, "
           "color from line %u character %u\n",
           target, (unsigned long long)expected_offset,
           (unsigned long long)(irq.acknowledged - irq.asserted), target + 1, c);
}

static void asic_test(void)
{
    const fixture first = make_asic_cartridge(22, false);
    const fixture second = make_asic_cartridge(23, false);
    gx4000 *machine = boot(&first);
    gx4000_frame frame;
    first_frame(machine, &frame);
    expect_irq(machine, &first, &frame, 22);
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
    expect_irq(machine, &second, &frame, 23);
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

static void split_native_test(const char *path)
{
    const fixture image = read_fixture(path);
    gx4000 *machine = boot(&image);
    gx4000_frame frame;
    CHECK(gx4000_advance(machine, 3 * PAL_FRAME_TICKS));
    for (unsigned interval = 4; interval <= 14; ++interval) {
        CHECK(gx4000_advance(machine, PAL_FRAME_TICKS));
        CHECK(gx4000_get_frame(machine, &frame));
        const bool first_buffer = interval < 7;
        const bool split = interval < 12;
        const uint8_t structure = split ? 255 : 0;
        expect_pixel(&frame, 0, 10, 255, 0, 0); /* Last line above the split. */
        expect_pixel(&frame, 0, 11, 255, 0, 0); /* Control below the split. */
        expect_pixel(&frame, 16, 10, 0, 0, 0);
        for (unsigned x = 16; x < 64; ++x)
            expect_pixel(&frame, x, 11, structure, 0, 0); /* Beam */
        for (unsigned y = 12; y < 14; ++y) {
            expect_pixel(&frame, 16, y, structure, 0, 0);
            expect_pixel(&frame, 32, y, 0, 0, 0);
            expect_pixel(&frame, 63, y, structure, 0, 0);
        }
        expect_pixel(&frame, 0, 16, first_buffer ? 255 : 0, 0, 0);
        expect_pixel(&frame, 1, 16, split && !first_buffer ? 255 : 0, 0, 0);
    }
    gx4000_destroy(machine);
    puts("authored ASIC screen split, buffer switch and ordinary removal verified");
}

enum {
    SCROLL_FRAME_BYTES = GX4000_RGB_STRIDE * GX4000_VIDEO_HEIGHT,
    SCROLL_R = 0xff0000,
    SCROLL_K = 0x000000,
    SCROLL_B = 0x0000ff,
    SCROLL_G = 0x00ff00
};

static void expect_rgb(const gx4000_frame *frame, unsigned x, unsigned y, unsigned rgb)
{
    expect_pixel(frame, x, y, (uint8_t)(rgb >> 16), (uint8_t)(rgb >> 8), (uint8_t)rgb);
}

/* Returns a frame drawn entirely with the given stage. */
static void scroll_stage(gx4000 *machine, unsigned stage, gx4000_frame *frame)
{
    for (unsigned i = 0; i < 16 && gx4000_diagnostic_ram(machine, SCROLL_STAGE) != stage; ++i)
        CHECK(gx4000_advance(machine, PAL_FRAME_TICKS));
    CHECK(gx4000_diagnostic_ram(machine, SCROLL_STAGE) == stage);
    CHECK(gx4000_advance(machine, 2 * PAL_FRAME_TICKS));
    CHECK(gx4000_diagnostic_ram(machine, SCROLL_STAGE) == stage);
    CHECK(gx4000_get_frame(machine, frame));
}

/* Every line but the sprite's: h border pixels, then the base frame moved right. */
static void expect_shifted(const gx4000_frame *frame, const uint8_t *base, unsigned h)
{
    for (unsigned y = 0; y < GX4000_VIDEO_HEIGHT; ++y) {
        if (y == 100)
            continue;
        for (unsigned x = 0; x < GX4000_VIDEO_WIDTH; ++x) {
            const uint8_t *from = base + y * GX4000_RGB_STRIDE + (x < h ? 0 : x - h) * 3;
            const unsigned rgb = x < h ? (unsigned)SCROLL_B
                                       : (unsigned)from[0] << 16 | (unsigned)from[1] << 8 | from[2];
            expect_rgb(frame, x, y, rgb);
        }
    }
}

static unsigned frame_rgb(const uint8_t *rgb, unsigned x, unsigned y)
{
    const uint8_t *pixel = rgb + y * GX4000_RGB_STRIDE + x * 3;
    return (unsigned)pixel[0] << 16 | (unsigned)pixel[1] << 8 | pixel[2];
}

/* The wider border over the base frame moved right by h. The sprite line is
 * left to the literals when the playfield moves, since the sprite does not. */
static void expect_masked(const gx4000_frame *frame, const uint8_t *base, unsigned h)
{
    for (unsigned y = 0; y < GX4000_VIDEO_HEIGHT; ++y) {
        for (unsigned x = 0; x < GX4000_VIDEO_WIDTH; ++x) {
            if (x < 16)
                expect_rgb(frame, x, y, SCROLL_B);
            else if (h == 0 || y != 100)
                expect_rgb(frame, x, y, frame_rgb(base, x - h, y));
        }
    }
}

/* Line y shows unscrolled line y + v, except where either holds the sprite. */
static void expect_raised(const gx4000_frame *frame, const uint8_t *base, unsigned v)
{
    for (unsigned y = 0; y + v < GX4000_VIDEO_HEIGHT; ++y) {
        if (y == 100 || y + v == 100)
            continue;
        for (unsigned x = 0; x < GX4000_VIDEO_WIDTH; ++x)
            expect_rgb(frame, x, y, frame_rgb(base, x, y + v));
    }
}

/* Stage 10: find a frame whose mid-line write landed well clear of the pixels
 * that are asserted, at columns 1 and 37 of line 64. */
static void scroll_mid_line(gx4000 *machine, gx4000_frame *frame)
{
    scroll_stage(machine, 10, frame);
    static const uint8_t awaited[] = {0, 0xb5};
    uint32_t elapsed = 0;
    for (unsigned i = 0; i < sizeof(awaited); ++i) {
        while (gx4000_diagnostic_ram(machine, SCROLL_LANDED) != awaited[i]) {
            CHECK(elapsed < 2 * PAL_FRAME_TICKS);
            CHECK(gx4000_advance(machine, 4));
            elapsed += 4;
        }
    }
    const gx4000_raster_irq irq = gx4000_diagnostic_irq(machine);
    CHECK(irq.line == 63);
    /* The interrupt is asserted at character 46 of 64, and the marker store
     * follows the register store by four characters: 46 - 64 - 4. */
    const int column = (int)((gx4000_diagnostic_ticks(machine) - irq.asserted) / 4) - 22;
    if (column < 4 || column > 30) {
        fprintf(stderr, "stage 10 write timing: landed at character %d, expected 4 to 30\n",
                column);
        exit(EXIT_FAILURE);
    }
    printf("stage 10 write landed at character %d\n", column);
    CHECK(gx4000_advance(machine, PAL_FRAME_TICKS));
    CHECK(gx4000_get_frame(machine, frame));
}

static void scroll_relock_test(void)
{
    const fixture image = make_scroll_relock_cartridge();
    gx4000 *machine = boot(&image);
    gx4000_frame frame;

    for (unsigned stage = 1; stage <= 2; ++stage) { /* Unlocked, then locked */
        scroll_stage(machine, stage, &frame);
        CHECK(gx4000_diagnostic_asic_unlocked(machine) == (stage == 1));
        expect_rgb(&frame, 0, 0, SCROLL_B);
        expect_rgb(&frame, 15, 0, SCROLL_B);
        expect_rgb(&frame, 35, 0, SCROLL_K);
        expect_rgb(&frame, 40, 0, SCROLL_R);
    }

    gx4000_destroy(machine);
    puts("authored soft scroll after ASIC relock verified");
}

static void scroll_native_test(const char *path)
{
    const fixture image = read_fixture(path);
    gx4000 *machine = boot(&image);
    gx4000_frame frame;
    static uint8_t base[SCROLL_FRAME_BYTES];

    scroll_stage(machine, 1, &frame); /* Never written */
    expect_rgb(&frame, 32, 0, SCROLL_R);
    expect_rgb(&frame, 0, 24, SCROLL_R);
    expect_rgb(&frame, 15, 24, SCROLL_R);
    expect_rgb(&frame, 634, 24, SCROLL_R);
    expect_rgb(&frame, 639, 24, SCROLL_R);
    expect_rgb(&frame, 7, 100, SCROLL_K);
    expect_rgb(&frame, 8, 100, SCROLL_G);
    expect_rgb(&frame, 23, 100, SCROLL_G);
    expect_rgb(&frame, 24, 100, SCROLL_K);
    for (unsigned y = 0; y < GX4000_VIDEO_HEIGHT; ++y)
        memcpy(base + y * GX4000_RGB_STRIDE, frame.rgb + y * frame.stride, GX4000_RGB_STRIDE);

    scroll_stage(machine, 2, &frame); /* 05h */
    expect_rgb(&frame, 0, 24, SCROLL_B);
    expect_rgb(&frame, 4, 24, SCROLL_B);
    expect_rgb(&frame, 5, 24, SCROLL_R);
    expect_rgb(&frame, 15, 24, SCROLL_K);
    expect_rgb(&frame, 20, 24, SCROLL_R);
    expect_rgb(&frame, 634, 24, SCROLL_K);
    expect_rgb(&frame, 639, 24, SCROLL_R);
    expect_rgb(&frame, 0, 25, SCROLL_B);
    expect_rgb(&frame, 37, 0, SCROLL_R);
    expect_rgb(&frame, 8, 100, SCROLL_G);
    expect_rgb(&frame, 23, 100, SCROLL_G);
    expect_shifted(&frame, base, 5);

    scroll_stage(machine, 3, &frame); /* 0Fh */
    expect_rgb(&frame, 0, 24, SCROLL_B);
    expect_rgb(&frame, 14, 24, SCROLL_B);
    expect_rgb(&frame, 15, 24, SCROLL_R);
    expect_rgb(&frame, 16, 24, SCROLL_K);
    expect_rgb(&frame, 30, 24, SCROLL_R);
    expect_rgb(&frame, 8, 100, SCROLL_G);
    expect_shifted(&frame, base, 15);

    scroll_stage(machine, 4, &frame); /* 8Fh */
    expect_rgb(&frame, 0, 24, SCROLL_B);
    expect_rgb(&frame, 14, 24, SCROLL_B);
    expect_rgb(&frame, 15, 24, SCROLL_B);
    expect_rgb(&frame, 16, 24, SCROLL_K);
    expect_rgb(&frame, 30, 24, SCROLL_R);
    expect_rgb(&frame, 8, 100, SCROLL_B);
    expect_rgb(&frame, 15, 100, SCROLL_B);
    expect_rgb(&frame, 16, 100, SCROLL_G);
    expect_rgb(&frame, 23, 100, SCROLL_G);
    expect_masked(&frame, base, 15);

    scroll_stage(machine, 5, &frame); /* 80h */
    expect_rgb(&frame, 0, 24, SCROLL_B);
    expect_rgb(&frame, 15, 24, SCROLL_B);
    expect_rgb(&frame, 16, 24, SCROLL_K);
    expect_rgb(&frame, 32, 0, SCROLL_R);
    expect_rgb(&frame, 634, 24, SCROLL_R);
    expect_rgb(&frame, 639, 24, SCROLL_R);
    expect_rgb(&frame, 8, 100, SCROLL_B);
    expect_rgb(&frame, 16, 100, SCROLL_G);
    expect_masked(&frame, base, 0);

    scroll_stage(machine, 6, &frame); /* 30h */
    expect_rgb(&frame, 35, 0, SCROLL_R);
    expect_rgb(&frame, 39, 4, SCROLL_R);
    expect_rgb(&frame, 48, 5, SCROLL_R); /* First line from the next row */
    expect_rgb(&frame, 50, 7, SCROLL_R);
    expect_rgb(&frame, 51, 8, SCROLL_R);
    expect_rgb(&frame, 0, 21, SCROLL_R);
    expect_rgb(&frame, 0, 199, SCROLL_R);
    expect_rgb(&frame, 8, 97, SCROLL_K);
    expect_rgb(&frame, 8, 100, SCROLL_G);
    expect_raised(&frame, base, 3);

    scroll_stage(machine, 7, &frame); /* 70h */
    expect_rgb(&frame, 39, 0, SCROLL_R);
    expect_rgb(&frame, 48, 1, SCROLL_R);
    expect_rgb(&frame, 54, 7, SCROLL_R);
    expect_rgb(&frame, 0, 195, SCROLL_R);
    expect_rgb(&frame, 0, 199, SCROLL_K);
    expect_rgb(&frame, 8, 100, SCROLL_G);
    expect_raised(&frame, base, 7);

    scroll_stage(machine, 8, &frame); /* B5h, split after line 39 */
    expect_rgb(&frame, 0, 0, SCROLL_B);
    expect_rgb(&frame, 40, 0, SCROLL_R);
    expect_rgb(&frame, 15, 39, SCROLL_B);
    expect_rgb(&frame, 0, 40, SCROLL_B);
    expect_rgb(&frame, 64, 40, SCROLL_K);
    expect_rgb(&frame, 69, 40, SCROLL_R);
    expect_rgb(&frame, 85, 45, SCROLL_R);
    expect_rgb(&frame, 69, 43, SCROLL_K);

    scroll_stage(machine, 9, &frame); /* 60h, split after line 10 */
    expect_rgb(&frame, 38, 0, SCROLL_R);
    /* Inference, not measured on hardware: MAME and Caprice32 carry into
     * SSA + R1 here and CPCEC does not. If hardware proves to follow CPCEC,
     * (96,11) becomes K, and this literal (here and in the libretro test)
     * changes together with the renderer. */
    expect_rgb(&frame, 96, 11, SCROLL_R);

    /* Write timing is an inference: see the renderer. */
    scroll_mid_line(machine, &frame);
    expect_rgb(&frame, 0, 63, SCROLL_K);
    expect_rgb(&frame, 0, 64, SCROLL_K);
    expect_rgb(&frame, 16, 64, SCROLL_R);  /* Drawn before the write */
    expect_rgb(&frame, 592, 64, SCROLL_R); /* New raster, old shift */
    expect_rgb(&frame, 597, 64, SCROLL_K);
    expect_rgb(&frame, 0, 65, SCROLL_B);
    expect_rgb(&frame, 592, 65, SCROLL_K);
    expect_rgb(&frame, 597, 65, SCROLL_R);

    /* D0h with 16-line characters. Inference, not measured on hardware: the
     * carry is taken above R9, not above raster 7, and adds R1. Line y reads
     * row (y / 16) at raster y % 16 + 5, one row on when that exceeds 15, from
     * C000h + (raster & 7) * 800h + (row * 32 + character) * 2 + byte. */
    scroll_stage(machine, 11, &frame);
    expect_rgb(&frame, 96, 4, SCROLL_R);   /* Raster 9: still row 0 */
    expect_rgb(&frame, 112, 4, SCROLL_K);
    expect_rgb(&frame, 160, 10, SCROLL_R); /* Raster 15: last without carry */
    expect_rgb(&frame, 288, 11, SCROLL_R); /* Raster 16: first from row 1 */
    expect_rgb(&frame, 112, 12, SCROLL_R); /* Raster 17: row 1 is 32 characters on */
    expect_rgb(&frame, 96, 12, SCROLL_K);

    scroll_stage(machine, 12, &frame); /* B5h, split off */
    expect_rgb(&frame, 0, 0, SCROLL_B);
    expect_rgb(&frame, 40, 0, SCROLL_R);
    expect_rgb(&frame, 15, 100, SCROLL_B);
    expect_rgb(&frame, 16, 100, SCROLL_G);

    CHECK(gx4000_reset(machine));
    first_frame(machine, &frame);
    for (unsigned y = 0; y < GX4000_VIDEO_HEIGHT; ++y)
        for (unsigned x = 0; x < GX4000_VIDEO_WIDTH; ++x)
            expect_rgb(&frame, x, y, frame_rgb(base, x, y));

    gx4000_destroy(machine);
    puts("authored ASIC soft scroll verified");
    scroll_relock_test();
}

/* Upper ROM select: the guest writes each value to port DFxx and copies the
 * byte at C000h to a log. Banks 1 to 8 and 31 carry their number as a tag. */
enum {
    ROM_SELECT_LOG = 0x9200,
    ROM_SELECT_COUNT = 16,
    ROM_SELECT_CLEAR = 0xff
};

static const uint8_t rom_select_value[ROM_SELECT_COUNT] = {
    0, 1, 6, 7, 8, 127, 128, 129, 130, 131, 135, 136, 137, 159, 160, 255
};

/* Expected C000h byte, with the reset default first (page 1). */
static const uint8_t rom_select_expected[ROM_SELECT_COUNT + 1] = {
    0xa1,
    0xa1, 0xa1, 0xa1, 0xa1, 0xa1, 0xa1,
    0xf3,
    0xa1, 0xa2, 0xa3, 0xa7, 0xa8,
    0x00,
    0xbf, 0xf3, 0xbf
};

static fixture make_rom_select_cartridge(void)
{
    static const uint8_t halt = 0x76, di = 0xf3;
    fixture code = {0};
    append(&code, &di, 1);
    for (unsigned i = 0; i <= ROM_SELECT_COUNT; ++i)
        store_byte(&code, (uint16_t)(ROM_SELECT_LOG + i), ROM_SELECT_CLEAR);
    copy_byte(&code, 0xc000, ROM_SELECT_LOG);
    for (unsigned i = 0; i < ROM_SELECT_COUNT; ++i) {
        out_byte(&code, 0xdf, rom_select_value[i]);
        copy_byte(&code, 0xc000, (uint16_t)(ROM_SELECT_LOG + 1 + i));
    }
    append(&code, &halt, 1);

    fixture image = {0};
    append(&image, "RIFF\0\0\0\0Ams!", 12);
    chunk(&image, "cb00", code.bytes, code.size);
    static const uint8_t banks[] = {1, 2, 3, 4, 5, 6, 7, 8, 31};
    for (size_t i = 0; i < sizeof(banks); ++i) {
        const uint8_t tag[2] = {(uint8_t)(0xa0 + banks[i]), (uint8_t)(0x50 + banks[i])};
        const char name[5] = {'c', 'b', (char)('0' + banks[i] / 10), (char)('0' + banks[i] % 10), 0};
        chunk(&image, name, tag, sizeof(tag));
    }
    put_little32(image.bytes + 4, (uint32_t)(image.size - 8));
    return image;
}

static void rom_select_run(gx4000 *machine, const char *label)
{
    for (uint32_t tick = 0; tick < PAL_FRAME_TICKS; tick += 4)
        CHECK(gx4000_advance(machine, 4));
    for (unsigned i = 0; i <= ROM_SELECT_COUNT; ++i) {
        const unsigned got = gx4000_diagnostic_ram(machine, (uint16_t)(ROM_SELECT_LOG + i));
        const unsigned expected = rom_select_expected[i];
        const unsigned select = i == 0 ? 0 : rom_select_value[i - 1];
        if (got != expected) {
            fprintf(stderr, "%s: log %u (%s select %u): got %02X, expected %02X\n", label, i,
                    i == 0 ? "reset" : "after", select, got, expected);
            exit(EXIT_FAILURE);
        }
        CHECK(got != ROM_SELECT_CLEAR);
    }
}

static void rom_select_native_test(const char *path)
{
    const fixture generated = make_rom_select_cartridge();
    if (path != NULL) {
        const fixture image = read_fixture(path);
        CHECK(image.size == generated.size && memcmp(image.bytes, generated.bytes, image.size) == 0);
    }
    gx4000 *machine = boot(&generated);
    rom_select_run(machine, "first run");

    /* Reset must bring back page 1. The log is stale RAM, so wait for the
     * guest to clear it and to write the first byte again. */
    CHECK(gx4000_reset(machine));
    uint32_t waited = 0;
    while (gx4000_diagnostic_ram(machine, ROM_SELECT_LOG) != ROM_SELECT_CLEAR && waited < 4096) {
        CHECK(gx4000_advance(machine, 4));
        waited += 4;
    }
    CHECK(gx4000_diagnostic_ram(machine, ROM_SELECT_LOG) == ROM_SELECT_CLEAR);
    waited = 0;
    while (gx4000_diagnostic_ram(machine, ROM_SELECT_LOG) == ROM_SELECT_CLEAR && waited < 4096) {
        CHECK(gx4000_advance(machine, 4));
        waited += 4;
    }
    CHECK(gx4000_diagnostic_ram(machine, ROM_SELECT_LOG) == rom_select_expected[0]);
    rom_select_run(machine, "after reset");
    gx4000_destroy(machine);
    puts("upper ROM select 7 reads page 1; selections 128 to 255 read pages 0 to 31");
}

/* Write the native PCM of a fixture, little-endian whatever the host. */
static void pcm_dump(const char *fixture_path, const char *out_path, const char *frames_text)
{
    char *end = NULL;
    const unsigned long frames = strtoul(frames_text, &end, 10);
    CHECK(end != frames_text && *end == '\0' && frames >= 1 && frames <= 64);
    const fixture image = read_fixture(fixture_path);
    gx4000 *machine = boot(&image);
    const size_t capacity = (size_t)frames * PAL_FRAME_TICKS * GX4000_AUDIO_RATE / GX4000_TICK_RATE + 64;
    int16_t *pcm = malloc(capacity * sizeof(*pcm));
    uint8_t *bytes = malloc(capacity * 2);
    CHECK(pcm != NULL && bytes != NULL);
    size_t count = 0;
    for (unsigned long frame = 0; frame < frames; ++frame) {
        size_t n;
        CHECK(gx4000_advance_audio(machine, PAL_FRAME_TICKS, pcm + count, capacity - count, &n));
        count += n;
    }
    for (size_t i = 0; i < count; ++i) {
        bytes[2 * i] = (uint8_t)((uint16_t)pcm[i] & 0xff);
        bytes[2 * i + 1] = (uint8_t)((uint16_t)pcm[i] >> 8);
    }
    FILE *file = fopen(out_path, "wb");
    CHECK(file != NULL);
    const size_t written = fwrite(bytes, 1, count * 2, file);
    const int closed = fclose(file);
    CHECK(written == count * 2 && closed == 0);
    free(bytes);
    free(pcm);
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
    if (argc == 3 && strcmp(argv[1], "emit-split") == 0) {
        const fixture image = make_split_cartridge();
        emit(&image, argv[2]);
        return EXIT_SUCCESS;
    }
    if (argc == 3 && strcmp(argv[1], "split") == 0) {
        split_native_test(argv[2]);
        return EXIT_SUCCESS;
    }
    if (argc == 3 && strcmp(argv[1], "emit-scroll") == 0) {
        const fixture image = make_scroll_cartridge();
        emit(&image, argv[2]);
        return EXIT_SUCCESS;
    }
    if (argc == 3 && strcmp(argv[1], "scroll") == 0) {
        scroll_native_test(argv[2]);
        return EXIT_SUCCESS;
    }
    if (argc == 3 && strcmp(argv[1], "emit-dma") == 0) {
        const fixture image = make_dma_cartridge();
        emit(&image, argv[2]);
        return EXIT_SUCCESS;
    }
    if (argc == 3 && strcmp(argv[1], "dma") == 0) {
        dma_native_test(argv[2]);
        return EXIT_SUCCESS;
    }
    if (argc == 3 && strcmp(argv[1], "emit-dma-list") == 0) {
        const fixture image = make_dma_list_cartridge();
        emit(&image, argv[2]);
        return EXIT_SUCCESS;
    }
    if (argc == 3 && strcmp(argv[1], "dma-list") == 0) {
        dma_list_native_test(argv[2]);
        return EXIT_SUCCESS;
    }
    if (argc == 3 && strcmp(argv[1], "emit-dma-channels") == 0) {
        const fixture image = make_dma_channels_cartridge();
        emit(&image, argv[2]);
        return EXIT_SUCCESS;
    }
    if (argc == 3 && strcmp(argv[1], "dma-channels") == 0) {
        dma_channels_native_test(argv[2]);
        return EXIT_SUCCESS;
    }
    if (argc == 3 && strcmp(argv[1], "emit-rom-select") == 0) {
        const fixture image = make_rom_select_cartridge();
        emit(&image, argv[2]);
        return EXIT_SUCCESS;
    }
    if (argc == 3 && strcmp(argv[1], "rom-select") == 0) {
        rom_select_native_test(argv[2]);
        return EXIT_SUCCESS;
    }
    if (argc == 5 && strcmp(argv[1], "pcm") == 0) {
        pcm_dump(argv[2], argv[3], argv[4]);
        return EXIT_SUCCESS;
    }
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
    if (argc == 3 && strcmp(argv[1], "emit-ay") == 0) {
        const fixture image = make_ay_cartridge();
        emit(&image, argv[2]);
        return EXIT_SUCCESS;
    }
    if (argc == 3 && strcmp(argv[1], "ay") == 0) {
        ay_native_test(argv[2]);
        return EXIT_SUCCESS;
    }
    CHECK(argc == 2);
    if (strcmp(argv[1], "boot") == 0)
        boot_test();
    else if (strcmp(argv[1], "wait") == 0)
        wait_test();
    else if (strcmp(argv[1], "refusal") == 0)
        refusal_test();
    else if (strcmp(argv[1], "av") == 0)
        av_test();
    else if (strcmp(argv[1], "asic") == 0)
        asic_test();
    else if (strcmp(argv[1], "legacy-irq") == 0)
        legacy_irq_test();
    else if (strcmp(argv[1], "dma-state") == 0)
        dma_state_test();
    else if (strcmp(argv[1], "rom-select") == 0)
        rom_select_native_test(NULL);
    else
        CHECK(false);
    return EXIT_SUCCESS;
}
