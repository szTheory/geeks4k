#include "geeks4k/gx4000.h"
#include "diagnostic.h"
#include "fixture.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
    AY_RUNS = 32,
    AY_CAPTURE_TICKS = AY_RUNS * PAL_FRAME_TICKS,
    AY_WRITE_TICKS = 6 * 36,
    FIRST_FRAME_DEADLINE = 4 * PAL_FRAME_TICKS,
    AY_MARKER = 0x9100,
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
    INTERRUPT_COUNT = 0x9009,
    PPI_PORT_B_DONE = 0x9010,
    PPI_PORT_B_PORT_C = 0x9011,
    C1_DONE = 0x9012,
    CRTC_READBACK = 0x9200,
    C1_DEADLINE = 4 * PAL_FRAME_TICKS
};

#define AY_CAPTURE_SAMPLES \
    ((size_t)((uint64_t)AY_CAPTURE_TICKS * GX4000_AUDIO_RATE / GX4000_TICK_RATE))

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
    crtc_write(&code, 2, 46);    /* HSYNC position */
    crtc_write(&code, 3, 0x8e);  /* Sync widths */
    crtc_write(&code, 7, 30);    /* VSYNC begins at line 240 */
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

static void ay_marker(fixture *code, uint8_t value)
{
    store_byte(code, AY_MARKER, value);
}

static fixture make_ay_cartridge(void)
{
    fixture code = {0};
    const uint8_t disable_interrupts = 0xf3;
    append(&code, &disable_interrupts, 1);
    standard_sync(&code);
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
    wait_vsync_edges(&code, 10); /* Time for the picture to settle on the new sync. */
    scroll_show(&code, 11);

    crtc_write(&code, 4, 38);
    crtc_write(&code, 5, 0);
    crtc_write(&code, 7, 30);
    crtc_write(&code, 9, 7);
    crtc_write(&code, 1, 40);
    crtc_write(&code, 6, 25);
    store_byte(&code, 0x6804, 0xb5); /* Still set when the test resets. */
    wait_vsync_edges(&code, 10);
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
    /* The hardware relock: a zero re-syncs the unlock pointer, the key runs
     * through cd (relock), and a trailing zero holds it so the next CRTC
     * select does not complete a fresh unlock. */
    const uint8_t relock[] = {
        0x00, 0xff, 0x77, 0xb3, 0x51, 0xa8, 0xd4, 0x62,
        0x39, 0x9c, 0x46, 0x2b, 0x15, 0x8a, 0xcd, 0x00
    };
    for (size_t i = 0; i < sizeof(relock); ++i)
        out_byte(&code, 0xbc, relock[i]);
    scroll_show(&code, 2);
    append(&code, &di, 1);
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
    /* An edge, not the level: the pulse under way at reset outlasts the R7
     * write above, and the first interrupt must come after a picture. */
    wait_vsync_edges(&code, 1);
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
    crtc_write(&code, 2, 46);          /* HSYNC position */
    crtc_write(&code, 3, 0x8e);        /* Sync widths */
    /* 320 lines is deliberate, not standard: the cadence witness needs a guest
     * frame longer than the 312-line host run. */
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

/* Waits for the second frame: the first one may be published before the
 * picture has a position, so no test reads it. */
static void first_frame(gx4000 *machine, gx4000_frame *frame)
{
    CHECK(!gx4000_get_frame(machine, frame));
    uint32_t elapsed = 0;
    while ((!gx4000_get_frame(machine, frame) || frame->number < 2) &&
           elapsed < FIRST_FRAME_DEADLINE) {
        CHECK(gx4000_advance(machine, 4));
        elapsed += 4;
    }
    CHECK(gx4000_get_frame(machine, frame));
    CHECK(frame->number == 2);
    CHECK(frame->width == 768 && frame->height == 272 && frame->stride == 2304);
}

/* Waits for the acknowledged raster interrupt on the target line, then for the
 * next frame to be published, which is the one that shows it. */
static void irq_frame(gx4000 *machine, gx4000_frame *frame, unsigned target)
{
    uint32_t elapsed = 0;
    gx4000_raster_irq irq = gx4000_diagnostic_irq(machine);
    while (irq.line != target || irq.character != 46 || irq.acknowledged == 0) {
        CHECK(elapsed < FIRST_FRAME_DEADLINE);
        CHECK(gx4000_advance(machine, 4));
        elapsed += 4;
        irq = gx4000_diagnostic_irq(machine);
    }
    const uint64_t shown = gx4000_get_frame(machine, frame) ? frame->number : 0;
    while (!gx4000_get_frame(machine, frame) || frame->number == shown) {
        CHECK(elapsed < FIRST_FRAME_DEADLINE);
        CHECK(gx4000_advance(machine, 4));
        elapsed += 4;
    }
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
    static uint8_t frame_copy[GX4000_RGB_STRIDE * GX4000_VIDEO_HEIGHT];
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
    CHECK(memcmp(frame.rgb + 39 * frame.stride + 64 * 3, red_black, sizeof(red_black)) == 0);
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
    CHECK(memcmp(frame.rgb + 39 * frame.stride + 64 * 3, black_red, sizeof(black_red)) == 0);
    printf("reset fetch %04x=%02x, frame 2 at tick %llu; banks and RGB verified\n",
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

typedef struct {
    uint64_t period_tick; /* R0 first reads 125. */
    uint64_t volume_tick; /* R8 first reads 15. */
} tone_model;

/* The 500 Hz tone of make_cartridge. Silent until the volume write, then a
 * square wave whose period write leaves the earlier per-event toggle. */
static int32_t tone_model_at(const void *context, uint64_t tick)
{
    const tone_model *model = context;
    if (tick < model->volume_tick)
        return 0;
    const uint64_t events = tick / 32;
    bool high;
    if (tick >= model->period_tick) {
        const uint64_t before = (model->period_tick - 1) / 32;
        high = ((before + (events - before) / 125) & 1) != 0;
    } else {
        high = (events & 1) != 0;
    }
    return high ? 4930 : -4930;
}

static unsigned ay_full_level(int16_t value)
{
    return value == 4930 || value == -4930;
}

/* ay_round_mean against a brute-force search for the nearest integer. */
static void ay_round_mean_test(void)
{
    const uint32_t counts[] = {83, 84};
    for (size_t c = 0; c < sizeof(counts) / sizeof(*counts); ++c) {
        const uint32_t count = counts[c];
        for (int32_t sum = -(int32_t)(3 * count); sum <= (int32_t)(3 * count); ++sum) {
            int32_t expected = 0;
            int64_t best = -1;
            for (int32_t candidate = -4; candidate <= 4; ++candidate) {
                int64_t distance = (int64_t)sum - (int64_t)candidate * count;
                if (distance < 0)
                    distance = -distance;
                if (best < 0 || distance < best ||
                    (distance == best && abs(candidate) > abs(expected))) {
                    best = distance;
                    expected = candidate;
                }
            }
            CHECK(ay_round_mean(sum, count) == expected);
        }
    }
}

static uint32_t av_completed_intervals(uint32_t ticks)
{
    return (uint32_t)(((uint64_t)ticks * GX4000_AUDIO_RATE) / GX4000_TICK_RATE);
}

static uint64_t av_interval_last_tick(uint32_t completed)
{
    return completed == 0 ? 0 : ay_sample_tick(completed - 1);
}

static int64_t av_interval_sum(const tone_model *model, uint32_t ticks)
{
    const uint64_t last = av_interval_last_tick(av_completed_intervals(ticks));
    int64_t sum = 0;
    for (uint64_t tick = last + 1; tick <= ticks; ++tick)
        sum += tone_model_at(model, tick);
    return sum;
}

/* A discarded-audio advance must integrate too: the accessor's tick count is
 * the ticks since the last completed interval and its sum is the model over
 * exactly those ticks. */
static void av_check_interval(gx4000 *machine, const tone_model *model, uint32_t ticks)
{
    CHECK(gx4000_reset(machine));
    CHECK(gx4000_advance(machine, ticks));
    int32_t sum = 0;
    uint32_t count = 0;
    gx4000_diagnostic_interval(machine, &sum, &count);
    const uint64_t last = av_interval_last_tick(av_completed_intervals(ticks));
    CHECK(count == (uint32_t)(ticks - last));
    CHECK(sum == av_interval_sum(model, ticks));
}

/* A discarded prefix followed by audio must give exactly the tail of the
 * unsplit run, offset by the samples the prefix completed. */
static void av_check_split(gx4000 *machine, uint32_t split,
                           const int16_t *first, size_t samples, uint32_t ticks)
{
    static int16_t tail[2400];
    CHECK(gx4000_reset(machine));
    CHECK(gx4000_advance(machine, split));
    size_t written = 0;
    CHECK(gx4000_advance_audio(machine, ticks - split, tail, samples, &written));
    const uint32_t completed = av_completed_intervals(split);
    CHECK(written == samples - completed);
    CHECK(memcmp(tail, first + completed, written * sizeof(*first)) == 0);
}

/* A reset zeroes the running sum and the tick count together, so the PCM after
 * a mid-interval reset equals a fresh machine's. */
static void av_check_reset(gx4000 *machine, uint32_t split,
                           const int16_t *first, size_t samples, uint32_t ticks)
{
    static int16_t buffer[2400];
    size_t written = 0;
    CHECK(gx4000_reset(machine));
    CHECK(gx4000_advance_audio(machine, split, buffer, samples, &written));
    int32_t sum = 0;
    uint32_t count = 0;
    gx4000_diagnostic_interval(machine, &sum, &count);
    CHECK(sum != 0 && count != 0);
    CHECK(gx4000_reset(machine));
    gx4000_diagnostic_interval(machine, &sum, &count);
    CHECK(sum == 0 && count == 0);
    written = 0;
    CHECK(gx4000_advance_audio(machine, ticks, buffer, samples, &written));
    CHECK(written == samples && memcmp(buffer, first, samples * sizeof(*first)) == 0);
}

static void av_interval_test(const fixture *image, const tone_model *model,
                             const int16_t *first, size_t samples, uint32_t ticks)
{
    const uint32_t fixed[] = {1, 83, 84, 85, 167, 168, 169};

    /* Two settled-window intervals whose model changes inside. */
    size_t change[2] = {0, 0};
    unsigned found = 0;
    for (size_t sample = 481; sample <= 1440 && found < 2; ++sample) {
        if (tone_model_at(model, ay_interval_first_tick(sample)) !=
            tone_model_at(model, ay_sample_tick(sample)))
            change[found++] = sample;
    }
    CHECK(found == 2);
    const uint64_t boundary = ay_sample_tick(change[0]);
    const uint32_t audible[] = {
        (uint32_t)(boundary - 1), (uint32_t)boundary, (uint32_t)(boundary + 1),
        (uint32_t)(ay_interval_first_tick(change[0]) + 40),
        (uint32_t)(ay_interval_first_tick(change[1]) + 40)
    };
    CHECK(boundary > 1 && boundary + 1 < ticks);

    gx4000 *machine = boot(image);
    gx4000_set_pad(machine, GX4000_PAD_LEFT);
    for (size_t i = 0; i < sizeof(fixed) / sizeof(*fixed); ++i)
        av_check_interval(machine, model, fixed[i]);
    for (size_t i = 0; i < sizeof(audible) / sizeof(*audible); ++i)
        av_check_interval(machine, model, audible[i]);
    for (size_t i = 0; i < sizeof(audible) / sizeof(*audible); ++i)
        av_check_split(machine, audible[i], first, samples, ticks);
    av_check_reset(machine, audible[3], first, samples, ticks);
    gx4000_destroy(machine);
}

static void av_test(void)
{
    enum { TICKS = 200000, SAMPLES = 2400 };
    ay_round_mean_test();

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

    /* Find when each guest write reaches the AY, as the cartridge test does. */
    gx4000 *probe = boot(&image);
    uint64_t period_tick = 0, volume_tick = 0;
    while (period_tick == 0 || volume_tick == 0) {
        CHECK(gx4000_advance(probe, 1));
        CHECK(gx4000_diagnostic_ticks(probe) < TICKS);
        if (period_tick == 0 && gx4000_diagnostic_ay_register(probe, 0) == 125)
            period_tick = gx4000_diagnostic_ticks(probe);
        if (volume_tick == 0 && gx4000_diagnostic_ay_register(probe, 8) == 15)
            volume_tick = gx4000_diagnostic_ticks(probe);
    }
    gx4000_destroy(probe);

    /* Every sample, including the interval holding the volume write, is the
     * integrated model averaged over its ticks. */
    const tone_model model = {period_tick, volume_tick};
    for (size_t sample = 0; sample < SAMPLES; ++sample)
        CHECK(first[sample] == ay_oracle_sample(tone_model_at, &model, sample));

    /* A 20 ms settled window: recompute sign changes and full-level samples
     * from the oracle and from the core, so averaging is exercised. */
    unsigned core_changes = 0, oracle_changes = 0;
    unsigned core_full = 0, oracle_full = 0, between = 0;
    for (unsigned i = 481; i <= 1440; ++i) {
        const int16_t expected = ay_oracle_sample(tone_model_at, &model, i);
        const int16_t previous = ay_oracle_sample(tone_model_at, &model, i - 1);
        if ((first[i] < 0) != (first[i - 1] < 0))
            ++core_changes;
        if ((expected < 0) != (previous < 0))
            ++oracle_changes;
        core_full += ay_full_level(first[i]);
        oracle_full += ay_full_level(expected);
        if (first[i] != 4930 && first[i] != -4930)
            ++between;
    }
    CHECK(core_changes == oracle_changes);
    CHECK(core_full == oracle_full);
    CHECK(core_full >= 900);
    CHECK(between >= 1);
    gx4000_set_pad(whole, 0);
    CHECK(gx4000_advance(whole, 200));
    CHECK(gx4000_diagnostic_ram(whole, PAD_READBACK) == 0xff);
    printf("active-low pad and averaged 500 Hz tone verified; %zu partitioned samples agree\n", used);
    av_interval_test(&image, &model, first, SAMPLES, TICKS);
    printf("interval state verified at boundaries and 40 ticks inside two changing intervals; "
           "discard, split and reset agree\n");
    gx4000_destroy(whole);
    gx4000_destroy(partitioned);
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

typedef struct {
    uint64_t r8_full;      /* R8 = 15 */
    uint64_t r7_noise;     /* R7 = 0x37 */
    uint64_t r6_two;       /* R6 = 0xe2 */
    uint64_t r6_zero;      /* R6 = 0xe0 */
    uint64_t r0_125;       /* R0 = 125 */
    uint64_t r7_mixed;     /* R7 = 0x36 */
    uint64_t r8_env;       /* R8 = 16 */
    uint64_t r13_decay0;   /* R13 = 0 at SLOW_DECAY */
    uint64_t r12_zero;     /* R12 = 0 at ZERO_DIVIDER */
    uint64_t r13_saw;      /* R13 = 8 at ZERO_SAW */
    uint64_t r11_50;       /* R11 = 50 */
    uint64_t r13_attack;   /* R13 = 0x0d */
    uint64_t r13_triangle; /* R13 = 0x0e */
    uint64_t r13_saw2;     /* R13 = 8 at SAW */
    uint64_t r13_retrig;   /* R13 = 8 at RETRIGGER */
    uint64_t r13_decay;    /* R13 = 0 at DECAY */
    uint64_t r9_5;         /* R9 = 5 */
    uint64_t r7_b;         /* R7 = 0x3d */
    uint64_t r2_125;       /* R2 = 125 */
    const uint8_t *noise;  /* Output bit per LFSR shift. */
    size_t noise_shifts;
} ay_schedule;

static uint64_t ay_events(uint64_t tick)
{
    return tick / 32;
}

static int16_t ay_level(unsigned index)
{
    static const int16_t levels[] = {
        0, 24, 36, 53, 77, 112, 164, 240,
        350, 510, 745, 1088, 1587, 2316, 3379, 4930
    };
    return levels[index];
}

/* Tone state for a channel whose period becomes `period` at period_tick;
 * before that write the zero period toggles once per PSG event. */
static bool ay_tone_high(uint64_t tick, uint64_t period_tick, unsigned period)
{
    const uint64_t events = ay_events(tick);
    const uint64_t before = (period_tick - 1) / 32;
    if (tick < period_tick)
        return (events & 1) != 0;
    return ((before + (events - before) / period) & 1) != 0;
}

/* Output bit of the 17-stage noise register after the shifts so far. */
static bool ay_noise_bit(const ay_schedule *schedule, uint64_t tick)
{
    const uint64_t before_two = (schedule->r6_two - 1) / 32;
    const uint64_t before_zero = (schedule->r6_zero - 1) / 32;
    const uint64_t events = ay_events(tick);
    uint64_t divider_edges = events;
    if (events > before_zero)
        divider_edges -= (before_zero - before_two + 1) / 2;
    else if (events > before_two)
        divider_edges -= (events - before_two + 1) / 2;
    const uint64_t shifts = divider_edges / 2;
    CHECK(shifts < schedule->noise_shifts);
    return schedule->noise[shifts] != 0;
}

/* Per-tick model of the authored AY program, selected by the effective tick
 * of each guest write (ay_write_tick, less AY_WRITE_TICKS per earlier write of
 * the same group). Each stretch is named with the register values in effect
 * there. No core code is called and no core state is read. */
static int32_t ay_cartridge_at(const void *context, uint64_t tick)
{
    const ay_schedule *s = context;
    if (tick < s->r8_full)
        return 0; /* Every channel has a zero volume. */
    if (tick < s->r7_noise)
        return 4930; /* R7 = 0x3f disables every input; A fixed at 15. */
    if (tick < s->r7_mixed)
        return ay_noise_bit(s, tick) ? 4930 : -4930; /* Noise A only. */
    if (tick < s->r8_env) { /* Tone A AND noise A. */
        const bool tone = ay_tone_high(tick, s->r0_125, 125);
        return tone && ay_noise_bit(s, tick) ? 4930 : -4930;
    }
    if (tick < s->r13_decay0)
        return 0; /* Envelope volume on A, still held at level 0. */
    if (tick < s->r12_zero) { /* Shape 0 descending, period 256. */
        const uint32_t steps = (uint32_t)
            ((ay_events(tick) - (s->r13_decay0 - 1) / 32) / 512);
        return ay_level(ay_envelope_level(0, steps));
    }
    if (tick < s->r13_saw) {
        /* Period 0 from the R12 = 0 write: one step per PSG event, from the
         * level reached under period 256. */
        const uint64_t origin = (s->r12_zero - 1) / 32;
        const uint32_t base = (uint32_t)
            ((origin - (s->r13_decay0 - 1) / 32) / 512);
        const uint32_t steps = (uint32_t)(base + (ay_events(tick) - origin));
        return ay_level(ay_envelope_level(0, steps));
    }
    if (tick < s->r11_50) { /* Shape 8 saw, period 0. */
        const uint32_t steps = (uint32_t)
            (ay_events(tick) - (s->r13_saw - 1) / 32);
        return ay_level(ay_envelope_level(8, steps));
    }
    if (tick < s->r13_attack) {
        /* Period 50; no step completes before the R13 write, so the saw level
         * is frozen at the value it held at the R11 write. */
        const uint32_t frozen = (uint32_t)
            ((s->r11_50 - 1) / 32 - (s->r13_saw - 1) / 32);
        return ay_level(ay_envelope_level(8, frozen));
    }
    if (tick < s->r13_triangle) { /* Shape 13 attack, period 50. */
        const uint64_t origin = (s->r11_50 - 1) / 32;
        const uint32_t before = (uint32_t)
            (((s->r13_attack - 1) / 32 - origin) / 100);
        const uint32_t steps = (uint32_t)
            ((ay_events(tick) - origin) / 100) - before;
        return ay_level(ay_envelope_level(13, steps));
    }
    if (tick < s->r13_saw2) { /* Shape 14 triangle, period 50. */
        const uint32_t steps = (uint32_t)
            ((ay_events(tick) - (s->r13_triangle - 1) / 32) / 100);
        return ay_level(ay_envelope_level(14, steps));
    }
    if (tick < s->r13_retrig) { /* Shape 8 saw, period 50. */
        const uint64_t origin = (s->r13_triangle - 1) / 32;
        const uint32_t before = (uint32_t)
            (((s->r13_saw2 - 1) / 32 - origin) / 100);
        const uint32_t steps = (uint32_t)
            ((ay_events(tick) - origin) / 100) - before;
        return ay_level(ay_envelope_level(8, steps));
    }
    if (tick < s->r13_decay) { /* Shape 8 retriggered, period 50. */
        const uint64_t origin = (s->r13_triangle - 1) / 32;
        const uint32_t before = (uint32_t)
            (((s->r13_retrig - 1) / 32 - origin) / 100);
        const uint32_t steps = (uint32_t)
            ((ay_events(tick) - origin) / 100) - before;
        return ay_level(ay_envelope_level(8, steps));
    }
    if (tick < s->r9_5) { /* Shape 0 descending to hold, period 50. */
        const uint64_t origin = (s->r13_triangle - 1) / 32;
        const uint32_t before = (uint32_t)
            (((s->r13_decay - 1) / 32 - origin) / 100);
        const uint32_t steps = (uint32_t)
            ((ay_events(tick) - origin) / 100) - before;
        return ay_level(ay_envelope_level(0, steps));
    }
    if (tick < s->r7_b)
        return 112; /* B fixed at 5 with its tone disabled. */
    return ay_tone_high(tick, s->r2_125, 125) ? 112 : -112;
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
    const size_t compared = ay_samples_before(marker[AY_END]);

    /* Effective tick of each write: ay_write_tick for the last write before a
     * marker, less AY_WRITE_TICKS for each earlier write of the same group. */
    ay_schedule schedule = {
        .r8_full = ay_write_tick(marker[AY_NOISE_ONE]) - AY_WRITE_TICKS,
        .r7_noise = ay_write_tick(marker[AY_NOISE_ONE]),
        .r6_two = ay_write_tick(marker[AY_NOISE_TWO]),
        .r6_zero = ay_write_tick(marker[AY_NOISE_ZERO]),
        .r0_125 = ay_write_tick(marker[AY_MIXED]) - AY_WRITE_TICKS,
        .r7_mixed = ay_write_tick(marker[AY_MIXED]),
        .r8_env = ay_write_tick(marker[AY_SLOW_DECAY]) - 2 * AY_WRITE_TICKS,
        .r13_decay0 = ay_write_tick(marker[AY_SLOW_DECAY]),
        .r12_zero = ay_write_tick(marker[AY_ZERO_DIVIDER]),
        .r13_saw = ay_write_tick(marker[AY_ZERO_SAW]),
        .r11_50 = ay_write_tick(marker[AY_NORMAL_DIVIDER]),
        .r13_attack = ay_write_tick(marker[AY_ATTACK_HOLD]),
        .r13_triangle = ay_write_tick(marker[AY_TRIANGLE]),
        .r13_saw2 = ay_write_tick(marker[AY_SAW]),
        .r13_retrig = ay_write_tick(marker[AY_RETRIGGER]),
        .r13_decay = ay_write_tick(marker[AY_DECAY]),
        .r9_5 = ay_write_tick(marker[AY_FIXED_B]) - AY_WRITE_TICKS,
        .r7_b = ay_write_tick(marker[AY_FIXED_B]),
        .r2_125 = ay_write_tick(marker[AY_FIXED_B]) - 3 * AY_WRITE_TICKS,
    };

    /* The noise output bit per LFSR shift, from the 17-stage recurrence. */
    static uint8_t noise[1 << 17];
    noise[0] = 1;
    {
        const uint64_t before_two = (schedule.r6_two - 1) / 32;
        const uint64_t before_zero = (schedule.r6_zero - 1) / 32;
        const uint64_t events = ay_sample_tick(compared) / 32;
        uint64_t edges = events;
        if (events > before_zero)
            edges -= (before_zero - before_two + 1) / 2;
        else if (events > before_two)
            edges -= (events - before_two + 1) / 2;
        schedule.noise_shifts = (size_t)(edges / 2) + 1;
    }
    CHECK(schedule.noise_shifts < sizeof(noise));
    schedule.noise = noise;
    for (size_t i = 17; i < schedule.noise_shifts; ++i)
        noise[i] = noise[i - 17] ^ noise[i - 14];

    for (size_t sample = 0; sample < ay_samples_before(marker[AY_SILENCE]); ++sample)
        CHECK(reference[sample] == 0);

    /* Every sample, including each interval that holds a guest write, is the
     * model averaged over its ticks. */
    for (size_t sample = 0; sample <= compared; ++sample) {
        const int16_t expected = ay_oracle_sample(ay_cartridge_at, &schedule, sample);
        if (reference[sample] != expected) {
            fprintf(stderr, "AY sample %zu at tick %llu: got %d, expected %d\n",
                    sample, (unsigned long long)ay_sample_tick(sample),
                    reference[sample], expected);
            exit(EXIT_FAILURE);
        }
    }

    /* Each named region needs a sample whose interval holds a model change. */
    const struct {
        const char *name;
        uint64_t first, last;
    } regions[] = {
        {"noise", schedule.r7_noise, schedule.r7_mixed},
        {"mixed", schedule.r7_mixed, schedule.r8_env},
        {"shape 0 slow", schedule.r13_decay0, schedule.r12_zero},
        {"shape 0 fast", schedule.r12_zero, schedule.r13_saw},
        {"shape 8 saw", schedule.r13_saw, schedule.r11_50},
        {"shape 13 attack", schedule.r11_50, schedule.r13_triangle},
        {"shape 14 triangle", schedule.r13_triangle, schedule.r13_saw2},
        {"shape 8 again", schedule.r13_saw2, schedule.r13_decay},
        {"fixed B", schedule.r9_5, marker[AY_END]},
    };
    for (size_t r = 0; r < sizeof(regions) / sizeof(*regions); ++r) {
        unsigned changes = 0;
        for (size_t sample = ay_samples_before(regions[r].first);
             sample < ay_samples_before(regions[r].last); ++sample) {
            if (ay_cartridge_at(&schedule, ay_interval_first_tick(sample)) !=
                ay_cartridge_at(&schedule, ay_sample_tick(sample)))
                ++changes;
        }
        if (changes == 0) {
            fprintf(stderr, "AY region %s has no averaged interval\n", regions[r].name);
            exit(EXIT_FAILURE);
        }
    }
    gx4000_destroy(machine);
    puts("authored averaged AY noise, envelope, mixer and fixed-B PCM verified");
}

/* Spectrum evidence for AVG-01. A test-generated tone cartridge (no bundled
 * entry) is sampled through the core and through a point reading of the same
 * per-tick model; a plain C DFT then measures the share of power above 12 kHz
 * and the RMS of each. Thresholds were measured in C first and are pinned
 * below with the measured figures. */
enum { SPECTRUM_WINDOW = 2400, SPECTRUM_FRAMES = 5 };
#define SPECTRUM_TICKS (SPECTRUM_FRAMES * PAL_FRAME_TICKS)
#define SPECTRUM_SAMPLES \
    ((size_t)((uint64_t)SPECTRUM_TICKS * GX4000_AUDIO_RATE / GX4000_TICK_RATE))
#define SPECTRUM_PI 3.14159265358979323846

static fixture make_spectrum_cartridge(uint8_t period, uint8_t volume)
{
    fixture code = {0};
    const uint8_t disable_interrupts = 0xf3, halt = 0x76;
    append(&code, &disable_interrupts, 1);
    standard_sync(&code);
    out_byte(&code, 0xf7, 0x82); /* PPI A output, B input, C output. */
    ay_write(&code, 7, 0x3e);    /* Tone A only, noise inputs held high. */
    ay_write(&code, 8, volume);
    ay_write(&code, 0, period);
    ay_marker(&code, 1);
    append(&code, &halt, 1);
    return wrap_cartridge(&code, 0);
}

static uint64_t spectrum_marker_tick(const fixture *image)
{
    gx4000 *machine = boot(image);
    while (gx4000_diagnostic_ram(machine, AY_MARKER) != 1) {
        CHECK(gx4000_diagnostic_ticks(machine) < PAL_FRAME_TICKS);
        CHECK(gx4000_advance(machine, 1));
    }
    const uint64_t tick = gx4000_diagnostic_ticks(machine);
    gx4000_destroy(machine);
    return tick;
}

typedef struct {
    uint64_t volume_tick; /* The R8 write is in effect from this tick. */
    uint64_t period_tick; /* The R0 write is in effect from this tick. */
    uint8_t volume;
    unsigned period;
} spectrum_model;

/* The test's own per-tick model: silent before the volume write, then the
 * square wave at the volume register's level. The phase arithmetic is the
 * test's, not the core's tone state. */
static int32_t spectrum_at(const void *context, uint64_t tick)
{
    const spectrum_model *model = context;
    if (tick < model->volume_tick)
        return 0;
    const int level = ay_level(model->volume);
    const uint64_t events = tick / 32;
    bool high;
    if (tick < model->period_tick) {
        high = (events & 1) != 0; /* A zero period toggles on every event. */
    } else {
        const uint64_t before = (model->period_tick - 1) / 32;
        high = ((before + (events - before) / model->period) & 1) != 0;
    }
    return high ? level : -level;
}

/* The final write before the marker is the period write, and the volume write
 * is one AY write earlier (36 ticks each), as make_ay_cartridge has it. */
static spectrum_model spectrum_model_for(const fixture *image, uint8_t volume,
                                         unsigned period, uint64_t *marker_tick)
{
    *marker_tick = spectrum_marker_tick(image);
    const uint64_t period_tick = ay_write_tick(*marker_tick);
    return (spectrum_model){period_tick - AY_WRITE_TICKS, period_tick, volume, period};
}

static void spectrum_capture(const fixture *image, int16_t *pcm, size_t *count)
{
    gx4000 *machine = boot(image);
    CHECK(gx4000_advance_audio(machine, SPECTRUM_TICKS, pcm, SPECTRUM_SAMPLES, count));
    gx4000_destroy(machine);
}

/* Hann window of 2400 samples, bin spacing 20 Hz, power summed over bins 0 to
 * 1200 and the power above 12 kHz taken from bins 601 to 1200. The powers are
 * absolute; the caller normalises both signals to the point reference's total
 * unit-amplitude power, which is the research table's normalisation. */
static void spectrum_power(const int16_t *signal, double *high, double *total, double *rms)
{
    static double windowed[SPECTRUM_WINDOW];
    for (size_t j = 0; j < SPECTRUM_WINDOW; ++j) {
        const double window = 0.5 - 0.5 * cos(2.0 * SPECTRUM_PI * (double)j /
                                              (double)(SPECTRUM_WINDOW - 1));
        windowed[j] = (double)signal[j] * window;
    }
    *total = 0.0;
    *high = 0.0;
    for (unsigned bin = 0; bin <= SPECTRUM_WINDOW / 2; ++bin) {
        double real = 0.0, imaginary = 0.0;
        for (size_t j = 0; j < SPECTRUM_WINDOW; ++j) {
            const double angle = 2.0 * SPECTRUM_PI * (double)bin * (double)j /
                                 (double)SPECTRUM_WINDOW;
            real += windowed[j] * cos(angle);
            imaginary -= windowed[j] * sin(angle);
        }
        const double power = real * real + imaginary * imaginary;
        *total += power;
        if (bin * 20 > 12000)
            *high += power;
    }
    double sum = 0.0;
    for (size_t j = 0; j < SPECTRUM_WINDOW; ++j)
        sum += (double)signal[j] * (double)signal[j];
    *rms = sqrt(sum / (double)SPECTRUM_WINDOW);
}

static int64_t spectrum_interval_sum(const spectrum_model *model, size_t sample)
{
    const uint64_t first = ay_interval_first_tick(sample);
    const uint64_t last = ay_sample_tick(sample);
    int64_t sum = 0;
    for (uint64_t tick = first; tick <= last; ++tick)
        sum += spectrum_at(model, tick);
    return sum;
}

/* An exact half: twice the magnitude is an odd multiple of the tick count. */
static bool spectrum_tie(int64_t sum, uint64_t count)
{
    const uint64_t magnitude = sum < 0 ? (uint64_t)(-sum) : (uint64_t)sum;
    return (2 * magnitude) % (2 * count) == count;
}

static void spectrum_tie_counts(const spectrum_model *model, size_t first_sample,
                                size_t samples, unsigned *positive, unsigned *negative)
{
    *positive = *negative = 0;
    for (size_t sample = first_sample; sample < first_sample + samples; ++sample) {
        const int64_t sum = spectrum_interval_sum(model, sample);
        if (!spectrum_tie(sum, ay_sample_tick(sample) - ay_interval_first_tick(sample) + 1))
            continue;
        if (sum > 0)
            ++*positive;
        else
            ++*negative;
    }
}

/* Measured 2026-12-18 in C on macOS arm64 before any threshold was pinned.
 * Method: Hann window of 2400 samples, naive DFT, 20 Hz bins, power in bins 601
 * to 1200 above 12 kHz, both signals normalised by the point reference's total
 * power (the research table's unit-amplitude normalisation). Period 1: point
 * 0.8752, averaged 0.0321, RMS ratio 0.1793 (4930.0 to 883.9). Period 2: point
 * 0.8773, averaged 0.1536, RMS ratio 0.3920 (4930.0 to 1932.4). The bounds
 * carry a 10 percent margin below the point share and 25 percent above the
 * averaged share and RMS ratio. The measured point share exceeds the research
 * estimates and the period 2 averaged share exceeds the 0.15 estimate, so the
 * measured values are pinned instead of the estimates. */
static const double spectrum_point_min[] = {0.787, 0.789};
static const double spectrum_averaged_max[] = {0.041, 0.193};
static const double spectrum_rms_ratio_max[] = {0.225, 0.491};

/* Measured 2026-12-18 in C before any threshold was pinned: the following
 * assertions record the point-sampled and averaged shares and the RMS ratio. */
static void spectrum_test(void)
{
    static int16_t pcm[SPECTRUM_SAMPLES];
    static int16_t point[SPECTRUM_WINDOW];
    const unsigned periods[] = {1, 2};

    for (size_t p = 0; p < sizeof(periods) / sizeof(*periods); ++p) {
        const unsigned period = periods[p];
        const fixture image = make_spectrum_cartridge((uint8_t)period, 15);
        uint64_t marker_tick = 0;
        const spectrum_model model = spectrum_model_for(&image, 15, period, &marker_tick);
        size_t count = 0;
        spectrum_capture(&image, pcm, &count);
        CHECK(count == SPECTRUM_SAMPLES);
        const size_t start = (size_t)ay_samples_before(marker_tick) + 1000;
        CHECK(start + SPECTRUM_WINDOW <= count);
        for (size_t k = 0; k < SPECTRUM_WINDOW; ++k) {
            const size_t sample = start + k;
            CHECK(pcm[sample] == ay_oracle_sample(spectrum_at, &model, sample));
            point[k] = (int16_t)spectrum_at(&model, ay_sample_tick(sample));
        }
        double point_high = 0.0, point_total = 0.0, point_rms = 0.0;
        double averaged_high = 0.0, averaged_total = 0.0, averaged_rms = 0.0;
        spectrum_power(point, &point_high, &point_total, &point_rms);
        spectrum_power(pcm + start, &averaged_high, &averaged_total, &averaged_rms);
        /* Both signals are normalised by the point reference's total, the
         * research table's unit-amplitude normalisation. */
        const double point_share = point_high / point_total;
        const double averaged_share = averaged_high / point_total;
        const double rms_ratio = averaged_rms / point_rms;
        CHECK(averaged_total <= point_total);
        printf("spectrum period %u: point share %.4f rms %.1f, averaged share %.4f rms %.1f, "
               "rms ratio %.4f\n",
               period, point_share, point_rms, averaged_share, averaged_rms, rms_ratio);
        CHECK(point_share > spectrum_point_min[p]);
        CHECK(averaged_share < spectrum_averaged_max[p]);
        CHECK(rms_ratio < spectrum_rms_ratio_max[p]);
        /* The premise of the phase: period 1 must be at least 4x lower. */
        CHECK(point_share >= 4.0 * averaged_share);
    }

    /* Rounding ties: volume 3 is level 53 (odd), so an 84-tick interval split
     * 63/21 has an exact mean of 26.5. Scan periods 3 to 12 over the window and
     * pin the first period with a tie of each sign. The scan found period 3
     * first, with 16 positive and 17 negative ties in the 2400-sample window. */
    unsigned chosen = 0, chosen_positive = 0, chosen_negative = 0;
    for (unsigned period = 3; period <= 12 && chosen == 0; ++period) {
        const fixture image = make_spectrum_cartridge((uint8_t)period, 3);
        uint64_t marker_tick = 0;
        const spectrum_model model = spectrum_model_for(&image, 3, period, &marker_tick);
        const size_t start = (size_t)ay_samples_before(marker_tick) + 1000;
        unsigned positive = 0, negative = 0;
        spectrum_tie_counts(&model, start, SPECTRUM_WINDOW, &positive, &negative);
        printf("tie scan period %u: %u positive, %u negative\n", period, positive, negative);
        if (positive != 0 && negative != 0) {
            chosen = period;
            chosen_positive = positive;
            chosen_negative = negative;
        }
    }
    CHECK(chosen != 0);

    const fixture image = make_spectrum_cartridge((uint8_t)chosen, 3);
    uint64_t marker_tick = 0;
    const spectrum_model model = spectrum_model_for(&image, 3, chosen, &marker_tick);
    size_t count = 0;
    spectrum_capture(&image, pcm, &count);
    CHECK(count == SPECTRUM_SAMPLES);
    const size_t start = (size_t)ay_samples_before(marker_tick) + 1000;
    CHECK(start + SPECTRUM_WINDOW <= count);
    unsigned positive = 0, negative = 0;
    for (size_t k = 0; k < SPECTRUM_WINDOW; ++k) {
        const size_t sample = start + k;
        CHECK(pcm[sample] == ay_oracle_sample(spectrum_at, &model, sample));
        const int64_t sum = spectrum_interval_sum(&model, sample);
        if (!spectrum_tie(sum, ay_sample_tick(sample) - ay_interval_first_tick(sample) + 1))
            continue;
        if (sum > 0)
            ++positive;
        else
            ++negative;
    }
    CHECK(positive == chosen_positive && negative == chosen_negative);
    CHECK(positive >= 1 && negative >= 1);
    printf("spectrum rounding tie period %u: %u positive, %u negative\n", chosen, positive,
           negative);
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
    standard_sync(&code);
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
    /* Canvas = screen + (64, 39): line target is canvas row target + 39. */
    expect_pixel(frame, 64, target + 39, 170, 153, 51);
    expect_pixel(frame, 703, target + 39, 170, 153, 51);
    expect_pixel(frame, 64, target + 40, 255, 153, 0);
    expect_pixel(frame, 16 * c + 63, target + 40, 255, 153, 0);
    expect_pixel(frame, 16 * c + 64, target + 40, 255, 0, 0);
    expect_pixel(frame, 703, target + 40, 255, 0, 0);
    expect_pixel(frame, 64, target + 41, 255, 0, 0);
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
    irq_frame(machine, &frame, 22);
    expect_irq(machine, &first, &frame, 22);
    CHECK(gx4000_diagnostic_ram(machine, LOCKED_RAM) == 0x6a);
    CHECK(gx4000_diagnostic_ram(machine, FRESH_PALETTE) == 0);
    CHECK(gx4000_diagnostic_ram(machine, UNMAPPED_RAM) == 0x6a);
    CHECK(gx4000_diagnostic_ram(machine, REMAPPED_PALETTE) == 0xa3);
    expect_pixel(&frame, 64, 51, 0, 0, 255);    /* Clipped sprite 2 */
    expect_pixel(&frame, 88, 51, 0, 255, 0);  /* Sprite 0 over sprite 1 */
    expect_pixel(&frame, 89, 51, 0, 255, 0);  /* Double-width first texel */
    expect_pixel(&frame, 90, 51, 170, 153, 51); /* Transparent second texel */
    expect_pixel(&frame, 88, 52, 170, 153, 51); /* Single-height first row */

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
    expect_pixel(&frame, 88, 51, 0, 0, 255); /* Second sprite exposed */
    expect_pixel(&frame, 104, 51, 0, 255, 0); /* First sprite moved */

    CHECK(gx4000_load(machine, second.bytes, second.size) == GX4000_OK);
    irq_frame(machine, &frame, 23);
    expect_irq(machine, &second, &frame, 23);
    gx4000_destroy(machine);
}

/* Emit a read of &BExx/&BFxx without re-selecting a register, so the read
 * observes whatever the guest's last select left latched. */
static void read_port(fixture *code, uint8_t high_port, uint16_t destination)
{
    const uint8_t instructions[] = {
        0x01, 0x00, high_port,        /* LD BC,&Bx00 */
        0xed, 0x78,                   /* IN A,(C) */
        0x32, (uint8_t)destination, (uint8_t)(destination >> 8)
    };
    append(code, instructions, sizeof(instructions));
}

static fixture make_crtc_read_cartridge(void)
{
    fixture code = {0};
    const uint8_t di = 0xf3;
    append(&code, &di, 1);

    /* Cold state: no select write, then the status entries. */
    read_port(&code, 0xbf, CRTC_READBACK + 0);   /* select 0 -> R16 = 0 */
    crtc_read(&code, 2, 0xbf, CRTC_READBACK + 1);/* 0x40 */
    crtc_read(&code, 3, 0xbf, CRTC_READBACK + 2);/* 0x10 */

    /* Distinctive values. */
    crtc_write(&code, 8, 0xaa);
    crtc_write(&code, 9, 0x55);
    crtc_write(&code, 10, 0x11);
    crtc_write(&code, 11, 0x22);
    crtc_write(&code, 12, 0xc5);
    crtc_write(&code, 13, 0xb4);
    crtc_write(&code, 14, 0x15);
    crtc_write(&code, 15, 0x67);

    /* Alias table and both read ports. */
    crtc_read(&code, 12, 0xbf, CRTC_READBACK + 3);   /* 0xc5 */
    crtc_read(&code, 12, 0xbe, CRTC_READBACK + 4);   /* 0xc5 */
    crtc_read(&code, 13, 0xbf, CRTC_READBACK + 5);   /* 0xb4 */
    crtc_read(&code, 4,  0xbf, CRTC_READBACK + 6);   /* 0xc5 */
    crtc_read(&code, 20, 0xbf, CRTC_READBACK + 7);   /* 0xc5 */
    crtc_read(&code, 5,  0xbf, CRTC_READBACK + 8);   /* 0xb4 */
    crtc_read(&code, 6,  0xbf, CRTC_READBACK + 9);   /* 0x15 */
    crtc_read(&code, 7,  0xbf, CRTC_READBACK + 10);  /* 0x67 */
    crtc_read(&code, 31, 0xbf, CRTC_READBACK + 11);  /* 0x67 */
    crtc_read(&code, 0,  0xbf, CRTC_READBACK + 12);  /* 0x00 */
    crtc_read(&code, 8,  0xbf, CRTC_READBACK + 13);  /* 0x00 */
    crtc_read(&code, 1,  0xbf, CRTC_READBACK + 14);  /* 0x00 */
    crtc_read(&code, 9,  0xbf, CRTC_READBACK + 15);  /* 0x00 */
    crtc_read(&code, 2,  0xbf, CRTC_READBACK + 16);  /* 0x40 */
    crtc_read(&code, 10, 0xbf, CRTC_READBACK + 17);  /* 0x40 */
    crtc_read(&code, 3,  0xbf, CRTC_READBACK + 18);  /* 0x10 */
    crtc_read(&code, 11, 0xbf, CRTC_READBACK + 19);  /* 0x10 */
    crtc_read(&code, 0x2c, 0xbf, CRTC_READBACK + 20);/* 44 & 31 = 12 -> 0xc5 */
    crtc_read(&code, 0xff, 0xbf, CRTC_READBACK + 21);/* 31 -> 0x67 */

    /* Widths and read-only registers. */
    crtc_write(&code, 14, 0xff);
    crtc_read(&code, 14, 0xbf, CRTC_READBACK + 22);  /* 0x3f */
    crtc_write(&code, 15, 0xff);
    crtc_read(&code, 15, 0xbf, CRTC_READBACK + 23);  /* 0xff */
    crtc_write(&code, 16, 0xff);
    crtc_read(&code, 16, 0xbf, CRTC_READBACK + 24);  /* 0x00 */
    crtc_write(&code, 17, 0xff);
    crtc_read(&code, 17, 0xbf, CRTC_READBACK + 25);  /* 0x00 */

    /* BCxx/BDxx and the two windows that must not be shadowed. */
    out_byte(&code, 0xbc, 12);                       /* select R12 */
    read_port(&code, 0xbc, CRTC_READBACK + 26);      /* 0xff */
    read_port(&code, 0xbd, CRTC_READBACK + 27);      /* 0xff */
    out_byte(&code, 0xf6, 0x55);                     /* PPI port C latch */
    read_port(&code, 0xf6, CRTC_READBACK + 28);      /* 0x55, not 0xc5 */
    read_port(&code, 0x7e, CRTC_READBACK + 29);      /* 0xff, not 0xc5 */

    /* Unlock selects R14; re-select restores R12. */
    crtc_write(&code, 14, 0x15);
    map_asic(&code);
    read_port(&code, 0xbe, CRTC_READBACK + 30);      /* 0x15 */
    crtc_read(&code, 12, 0xbf, CRTC_READBACK + 31);  /* 0xc5 */

    /* Relock (a zero re-sync, the key through cd, then a zero to hold it)
     * selects R16. */
    const uint8_t relock[] = {
        0x00, 0xff, 0x77, 0xb3, 0x51, 0xa8, 0xd4, 0x62,
        0x39, 0x9c, 0x46, 0x2b, 0x15, 0x8a, 0xcd, 0x00
    };
    for (size_t i = 0; i < sizeof(relock); ++i)
        out_byte(&code, 0xbc, relock[i]);
    read_port(&code, 0xbf, CRTC_READBACK + 32);      /* 0x00 */
    crtc_read(&code, 12, 0xbf, CRTC_READBACK + 33);  /* 0xc5 */

    store_byte(&code, CRTC_READBACK + 34, 0x5a);     /* done marker */
    const uint8_t halt = 0x76;
    append(&code, &halt, 1);
    return wrap_cartridge(&code, 0);
}

static void crtc_read_test(void)
{
    static const uint8_t expected[] = {
        0x00, 0x40, 0x10,
        0xc5, 0xc5, 0xb4, 0xc5, 0xc5, 0xb4,
        0x15, 0x67, 0x67, 0x00, 0x00, 0x00,
        0x00, 0x40, 0x40, 0x10, 0x10,
        0xc5, 0x67, 0x3f, 0xff,
        0x00, 0x00, 0xff, 0xff,
        0x55, 0xff, 0x15,
        0xc5, 0x00, 0xc5
    };
    const fixture image = make_crtc_read_cartridge();
    gx4000 *machine = boot(&image);
    while (gx4000_diagnostic_ram(machine, CRTC_READBACK + 34) != 0x5a) {
        CHECK(gx4000_diagnostic_ticks(machine) < FIRST_FRAME_DEADLINE);
        CHECK(gx4000_advance(machine, 4));
    }
    for (size_t i = 0; i < sizeof(expected); ++i)
        CHECK(gx4000_diagnostic_ram(machine, (uint16_t)(CRTC_READBACK + i)) == expected[i]);
    CHECK(!gx4000_diagnostic_asic_unlocked(machine)); /* after the relock */
    gx4000_destroy(machine);
}

/* PPI control 0x90 leaves the port-B direction bit clear (A input, C output).
 * This is the QUAL-04 case: port B must still read the CRTC VSYNC level as an
 * input, independent of the direction bit. It is not the C1 reproduction, whose
 * recorded controls all have bit 1 set. The poll sits before map_asic and every
 * gate-array ink write, so a stalled port-B read also leaves the ink table
 * empty. */
static fixture make_ppi_port_b_cartridge(void)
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
        0x3e, 0x80,
        0x32, 0x00, 0xc0         /* Write through upper ROM to video RAM */
    };
    append(&code, start, sizeof(start));
    crtc_write(&code, 0, 63);    /* 64 characters per line */
    crtc_write(&code, 4, 38);    /* 39 character rows per frame */
    crtc_write(&code, 9, 7);     /* 8 scanlines per character row */
    crtc_write(&code, 12, 0x30); /* Video at &C000 */
    crtc_write(&code, 1, 40);    /* 640 mode-2 visible dots */
    crtc_write(&code, 6, 25);    /* 200 displayed scanlines */
    crtc_write(&code, 2, 46);    /* HSYNC position */
    crtc_write(&code, 3, 0x8e);  /* Sync widths */
    crtc_write(&code, 7, 30);    /* VSYNC begins at line 240 */
    out_byte(&code, 0xf7, 0x90); /* A input, port-B direction bit clear, C output */
    wait_vsync_edges(&code, 1);  /* Poll port B bit 0 before any ASIC or ink write */
    map_asic(&code);             /* Unlock and map the ASIC */
    out_byte(&code, 0x7f, 0x82); /* Mode 2, both ROM windows enabled */
    out_byte(&code, 0x7f, 0);    /* Pen 0 */
    out_byte(&code, 0x7f, 0x54); /* Black */
    out_byte(&code, 0x7f, 1);    /* Pen 1 */
    out_byte(&code, 0x7f, 0x4c); /* Bright red */
    out_byte(&code, 0xf6, 0x5a); /* Port C stays an output */
    read_port(&code, 0xf6, PPI_PORT_B_PORT_C);
    store_byte(&code, PPI_PORT_B_DONE, 0x5a);
    const uint8_t halt = 0x76;
    append(&code, &halt, 1);
    return wrap_cartridge(&code, 0xb5);
}

static void ppi_port_b_test(void)
{
    static const uint8_t red_black[] = {255, 0, 0, 0, 0, 0};
    const fixture image = make_ppi_port_b_cartridge();
    gx4000 *machine = boot(&image);
    uint32_t elapsed = 0;
    while (gx4000_diagnostic_ram(machine, PPI_PORT_B_DONE) != 0x5a) {
        CHECK(elapsed < FIRST_FRAME_DEADLINE);
        CHECK(gx4000_advance(machine, 4));
        elapsed += 4;
    }
    const gx4000_diagnostic_state snapshot = gx4000_diagnostic_snapshot(machine);
    CHECK(snapshot.ink[1] == 0x0f0);
    CHECK(snapshot.asic_unlocked);
    CHECK(gx4000_diagnostic_ram(machine, PPI_PORT_B_PORT_C) == 0x5a);
    /* The guest passes the poll after the first frame's VSYNC retrace, so a
     * frame is already published here; first_frame's no-frame precondition
     * cannot hold. Wait for the next published frame, which shows the ink
     * written after that retrace. */
    gx4000_frame frame;
    while (!gx4000_get_frame(machine, &frame) || frame.number < 2) {
        CHECK(elapsed < FIRST_FRAME_DEADLINE);
        CHECK(gx4000_advance(machine, 4));
        elapsed += 4;
    }
    CHECK(frame.width == 768 && frame.height == 272 && frame.stride == 2304);
    CHECK(memcmp(frame.rgb + 39 * frame.stride + 64 * 3, red_black, sizeof(red_black)) == 0);
    printf("ppi port B: frame %llu at tick %llu, ink[1]=%03x, port C readback %02x\n",
           (unsigned long long)frame.number,
           (unsigned long long)gx4000_diagnostic_ticks(machine),
           (unsigned)snapshot.ink[1],
           (unsigned)gx4000_diagnostic_ram(machine, PPI_PORT_B_PORT_C));
    gx4000_destroy(machine);
}

/* C1 reproduction. The guest programs the CRTC, whose final selects are a
 * nonzero register followed by register 0 (a zero write), then writes the
 * standard ASIC unlock sequence. The hardware unlock pointer re-syncs on the
 * zero, so the sequence still unlocks; a core that keeps a poisoned pointer
 * stays locked. The guest then maps the ASIC and waits for the mapped tile
 * readback to show the ASIC's four-bit mask. A locked ASIC leaves the write in
 * RAM and the readback stays FFh, so the wait never ends and the test reaches
 * C1_DEADLINE. A fixed core unlocks, the tile readback reads 0Fh, and the guest
 * sets pen 1 bright red and writes one pixel at the screen origin. */
static fixture make_c1_cartridge(void)
{
    fixture code = {0};
    const uint8_t disable_interrupts = 0xf3;
    append(&code, &disable_interrupts, 1);
    crtc_write(&code, 0, 63);    /* 64 characters per line */
    crtc_write(&code, 4, 38);    /* 39 character rows per frame */
    crtc_write(&code, 9, 7);     /* 8 scanlines per character row */
    crtc_write(&code, 12, 0x30); /* Video at &C000 */
    crtc_write(&code, 1, 40);    /* 640 mode-2 visible dots */
    crtc_write(&code, 6, 25);    /* 200 displayed scanlines */
    crtc_write(&code, 2, 46);    /* HSYNC position */
    crtc_write(&code, 3, 0x8e);  /* Sync widths */
    crtc_write(&code, 7, 30);    /* VSYNC begins at line 240 */
    /* The C1 condition: a nonzero CRTC select, then register 0 (the zero). */
    out_byte(&code, 0xbc, 0x0f);
    out_byte(&code, 0xbc, 0x00);
    const uint8_t unlock[] = {
        0xff, 0x00, 0xff, 0x77, 0xb3, 0x51, 0xa8, 0xd4, 0x62,
        0x39, 0x9c, 0x46, 0x2b, 0x15, 0x8a, 0xcd, 0xee
    };
    for (size_t i = 0; i < sizeof(unlock); ++i)
        out_byte(&code, 0xbc, unlock[i]);
    out_byte(&code, 0x7f, 0xb8); /* RMR2 = 18h with bit 5: map the ASIC */
    out_byte(&code, 0x7f, 0x82); /* Mode 2, both ROM windows enabled */
    const uint8_t tile[] = {
        0x3e, 0xff,              /* LD A,FFh */
        0x32, 0x00, 0x40         /* LD (&4000),A */
    };
    append(&code, tile, sizeof(tile));
    const uint8_t check[] = {
        0x3a, 0x00, 0x40,        /* LD A,(&4000) */
        0xfe, 0x0f,              /* CP 0Fh */
        0x20, 0xf9               /* JR NZ, back to the LD A */
    };
    append(&code, check, sizeof(check));
    out_byte(&code, 0x7f, 0x01); /* Pen 1 */
    out_byte(&code, 0x7f, 0x4c); /* Bright red */
    store_byte(&code, 0xc000, 0x80); /* Pen 1 at the screen origin */
    store_byte(&code, C1_DONE, 0x5a);
    const uint8_t halt = 0x76;
    append(&code, &halt, 1);
    return wrap_cartridge(&code, 0xb5);
}

static void c1_fix_test(void)
{
    static const uint8_t red_black[] = {255, 0, 0, 0, 0, 0};
    const fixture image = make_c1_cartridge();
    gx4000 *machine = boot(&image);
    uint32_t elapsed = 0;
    while (gx4000_diagnostic_ram(machine, C1_DONE) != 0x5a) {
        CHECK(elapsed < C1_DEADLINE);
        CHECK(gx4000_advance(machine, 4));
        elapsed += 4;
    }
    const gx4000_diagnostic_state snapshot = gx4000_diagnostic_snapshot(machine);
    CHECK(snapshot.asic_unlocked);
    CHECK(snapshot.ink[1] == 0x0f0);
    gx4000_frame frame;
    while (!gx4000_get_frame(machine, &frame) || frame.number < 2) {
        CHECK(elapsed < C1_DEADLINE);
        CHECK(gx4000_advance(machine, 4));
        elapsed += 4;
    }
    CHECK(frame.width == 768 && frame.height == 272 && frame.stride == 2304);
    CHECK(memcmp(frame.rgb + 39 * frame.stride + 64 * 3, red_black, sizeof(red_black)) == 0);
    printf("C1 fix: ASIC unlocked, ink[1]=%03x, red pen at canvas (64,39)\n",
           (unsigned)snapshot.ink[1]);
    gx4000_destroy(machine);
}

static void legacy_irq_test(void)
{
    const fixture image = make_asic_cartridge(0, false);
    gx4000 *machine = boot(&image);
    gx4000_raster_irq before = gx4000_diagnostic_irq(machine);
    for (uint32_t elapsed = 0; before.line != 293 || before.acknowledged == 0; elapsed += 4) {
        CHECK(elapsed < FIRST_FRAME_DEADLINE);
        CHECK(gx4000_advance(machine, 4));
        before = gx4000_diagnostic_irq(machine);
    }
    CHECK(gx4000_advance(machine, 256)); /* The handler has counted it. */
    /* VSYNC starts on line 240. Its second falling HSYNC is on line 241.
     * The next 52 falling edges end on line 293, at character 46 + 14. */
    CHECK(before.line == 293 && before.character == 60);
    CHECK(before.asserted == before.frame_start + 293u * 256 + 60u * 4);
    CHECK(before.acknowledged > before.asserted);
    const uint8_t count = gx4000_diagnostic_ram(machine, INTERRUPT_COUNT);
    CHECK(count != 0);
    CHECK(gx4000_advance(machine, 52u * 256));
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
    /* Count CRTC frames from 0; the VSYNC edge the guest waits for is on line
     * 240 of each. The guest writes 6802h=30h (buffer switch) after its 5th
     * edge, in frame 4, and 6801h=0 (split off) after its 10th, in frame 9. The
     * split address is latched at column R1 of line 10, so a write made on line
     * 240 of frame N first shows in the picture of frame N+1: frame 5 for the
     * buffer, frame 10 for the removal. Sample i is taken i x 312 lines after
     * reset, and CRTC line 0 starts a few lines after reset, so the sample falls
     * in CRTC frame i-1 after line 242 and before that frame ends. A picture is
     * presented at the third VSYNC line, line 242, so sample i sees the picture
     * of frame i-1: the first buffer while i-1 <= 4 (i < 6), the split while
     * i-1 <= 9 (i < 11). Coordinates are canvas = screen + (64, 39). */
    for (unsigned interval = 4; interval <= 14; ++interval) {
        CHECK(gx4000_advance(machine, PAL_FRAME_TICKS));
        CHECK(gx4000_get_frame(machine, &frame));
        const bool first_buffer = interval < 6;
        const bool split = interval < 11;
        const uint8_t structure = split ? 255 : 0;
        expect_pixel(&frame, 64, 49, 255, 0, 0); /* Last line above the split. */
        expect_pixel(&frame, 64, 50, 255, 0, 0); /* Control below the split. */
        expect_pixel(&frame, 80, 49, 0, 0, 0);
        for (unsigned x = 80; x < 128; ++x)
            expect_pixel(&frame, x, 50, structure, 0, 0); /* Beam */
        for (unsigned y = 51; y < 53; ++y) {
            expect_pixel(&frame, 80, y, structure, 0, 0);
            expect_pixel(&frame, 96, y, 0, 0, 0);
            expect_pixel(&frame, 127, y, structure, 0, 0);
        }
        expect_pixel(&frame, 64, 55, first_buffer ? 255 : 0, 0, 0);
        expect_pixel(&frame, 65, 55, split && !first_buffer ? 255 : 0, 0, 0);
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

/* The 640x200 screen of a standard-sync cartridge lies at canvas = screen +
 * (64, 39). */
enum {
    SCREEN_X = 64,
    SCREEN_Y = 39,
    SCREEN_WIDTH = 640,
    SCREEN_HEIGHT = 200
};

static void expect_rgb(const gx4000_frame *frame, unsigned x, unsigned y, unsigned rgb)
{
    expect_pixel(frame, x, y, (uint8_t)(rgb >> 16), (uint8_t)(rgb >> 8), (uint8_t)rgb);
}

static void expect_display(const gx4000_frame *frame, unsigned x, unsigned y, unsigned rgb)
{
    expect_rgb(frame, x + SCREEN_X, y + SCREEN_Y, rgb);
}

/* Every canvas pixel around the screen. */
static void expect_surround(const gx4000_frame *frame, unsigned rgb)
{
    for (unsigned y = 0; y < GX4000_VIDEO_HEIGHT; ++y)
        for (unsigned x = 0; x < GX4000_VIDEO_WIDTH; ++x)
            if (x < SCREEN_X || x >= SCREEN_X + SCREEN_WIDTH ||
                y < SCREEN_Y || y >= SCREEN_Y + SCREEN_HEIGHT)
                expect_rgb(frame, x, y, rgb);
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

/* The screen pixel (x, y) of a whole-canvas copy. */
static unsigned frame_rgb(const uint8_t *rgb, unsigned x, unsigned y)
{
    const uint8_t *pixel = rgb + (y + SCREEN_Y) * GX4000_RGB_STRIDE + (x + SCREEN_X) * 3;
    return (unsigned)pixel[0] << 16 | (unsigned)pixel[1] << 8 | pixel[2];
}

/* Every line but the sprite's: h border pixels, then the base frame moved right. */
static void expect_shifted(const gx4000_frame *frame, const uint8_t *base, unsigned h)
{
    for (unsigned y = 0; y < SCREEN_HEIGHT; ++y) {
        if (y == 100)
            continue;
        for (unsigned x = 0; x < SCREEN_WIDTH; ++x)
            expect_display(frame, x, y, x < h ? (unsigned)SCROLL_B : frame_rgb(base, x - h, y));
    }
}

/* The wider border over the base frame moved right by h. The sprite line is
 * left to the literals when the playfield moves, since the sprite does not. */
static void expect_masked(const gx4000_frame *frame, const uint8_t *base, unsigned h)
{
    for (unsigned y = 0; y < SCREEN_HEIGHT; ++y) {
        for (unsigned x = 0; x < SCREEN_WIDTH; ++x) {
            if (x < 16)
                expect_display(frame, x, y, SCROLL_B);
            else if (h == 0 || y != 100)
                expect_display(frame, x, y, frame_rgb(base, x - h, y));
        }
    }
}

/* Line y shows unscrolled line y + v, except where either holds the sprite. */
static void expect_raised(const gx4000_frame *frame, const uint8_t *base, unsigned v)
{
    for (unsigned y = 0; y + v < SCREEN_HEIGHT; ++y) {
        if (y == 100 || y + v == 100)
            continue;
        for (unsigned x = 0; x < SCREEN_WIDTH; ++x)
            expect_display(frame, x, y, frame_rgb(base, x, y + v));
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
        expect_display(&frame, 0, 0, SCROLL_B);
        expect_display(&frame, 15, 0, SCROLL_B);
        expect_display(&frame, 35, 0, SCROLL_K);
        expect_display(&frame, 40, 0, SCROLL_R);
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
    expect_display(&frame, 32, 0, SCROLL_R);
    expect_display(&frame, 0, 24, SCROLL_R);
    expect_display(&frame, 15, 24, SCROLL_R);
    expect_display(&frame, 634, 24, SCROLL_R);
    expect_display(&frame, 639, 24, SCROLL_R);
    expect_display(&frame, 7, 100, SCROLL_K);
    expect_display(&frame, 8, 100, SCROLL_G);
    expect_display(&frame, 23, 100, SCROLL_G);
    expect_display(&frame, 24, 100, SCROLL_K);
    for (unsigned y = 0; y < GX4000_VIDEO_HEIGHT; ++y)
        memcpy(base + y * GX4000_RGB_STRIDE, frame.rgb + y * frame.stride, GX4000_RGB_STRIDE);

    scroll_stage(machine, 2, &frame); /* 05h */
    expect_display(&frame, 0, 24, SCROLL_B);
    expect_display(&frame, 4, 24, SCROLL_B);
    expect_display(&frame, 5, 24, SCROLL_R);
    expect_display(&frame, 15, 24, SCROLL_K);
    expect_display(&frame, 20, 24, SCROLL_R);
    expect_display(&frame, 634, 24, SCROLL_K);
    expect_display(&frame, 639, 24, SCROLL_R);
    expect_display(&frame, 0, 25, SCROLL_B);
    expect_display(&frame, 37, 0, SCROLL_R);
    expect_display(&frame, 8, 100, SCROLL_G);
    expect_display(&frame, 23, 100, SCROLL_G);
    expect_shifted(&frame, base, 5);
    expect_surround(&frame, SCROLL_B);

    scroll_stage(machine, 3, &frame); /* 0Fh */
    expect_display(&frame, 0, 24, SCROLL_B);
    expect_display(&frame, 14, 24, SCROLL_B);
    expect_display(&frame, 15, 24, SCROLL_R);
    expect_display(&frame, 16, 24, SCROLL_K);
    expect_display(&frame, 30, 24, SCROLL_R);
    expect_display(&frame, 8, 100, SCROLL_G);
    expect_shifted(&frame, base, 15);
    expect_surround(&frame, SCROLL_B);

    scroll_stage(machine, 4, &frame); /* 8Fh */
    expect_display(&frame, 0, 24, SCROLL_B);
    expect_display(&frame, 14, 24, SCROLL_B);
    expect_display(&frame, 15, 24, SCROLL_B);
    expect_display(&frame, 16, 24, SCROLL_K);
    expect_display(&frame, 30, 24, SCROLL_R);
    expect_display(&frame, 8, 100, SCROLL_B);
    expect_display(&frame, 15, 100, SCROLL_B);
    expect_display(&frame, 16, 100, SCROLL_G);
    expect_display(&frame, 23, 100, SCROLL_G);
    expect_masked(&frame, base, 15);
    expect_surround(&frame, SCROLL_B);

    scroll_stage(machine, 5, &frame); /* 80h */
    expect_display(&frame, 0, 24, SCROLL_B);
    expect_display(&frame, 15, 24, SCROLL_B);
    expect_display(&frame, 16, 24, SCROLL_K);
    expect_display(&frame, 32, 0, SCROLL_R);
    expect_display(&frame, 634, 24, SCROLL_R);
    expect_display(&frame, 639, 24, SCROLL_R);
    expect_display(&frame, 8, 100, SCROLL_B);
    expect_display(&frame, 16, 100, SCROLL_G);
    expect_masked(&frame, base, 0);
    expect_surround(&frame, SCROLL_B);

    scroll_stage(machine, 6, &frame); /* 30h */
    expect_display(&frame, 35, 0, SCROLL_R);
    expect_display(&frame, 39, 4, SCROLL_R);
    expect_display(&frame, 48, 5, SCROLL_R); /* First line from the next row */
    expect_display(&frame, 50, 7, SCROLL_R);
    expect_display(&frame, 51, 8, SCROLL_R);
    expect_display(&frame, 0, 21, SCROLL_R);
    expect_display(&frame, 0, 199, SCROLL_R);
    expect_display(&frame, 8, 97, SCROLL_K);
    expect_display(&frame, 8, 100, SCROLL_G);
    expect_raised(&frame, base, 3);
    expect_surround(&frame, SCROLL_B);

    scroll_stage(machine, 7, &frame); /* 70h */
    expect_display(&frame, 39, 0, SCROLL_R);
    expect_display(&frame, 48, 1, SCROLL_R);
    expect_display(&frame, 54, 7, SCROLL_R);
    expect_display(&frame, 0, 195, SCROLL_R);
    expect_display(&frame, 0, 199, SCROLL_K);
    expect_display(&frame, 8, 100, SCROLL_G);
    expect_raised(&frame, base, 7);
    expect_surround(&frame, SCROLL_B);

    scroll_stage(machine, 8, &frame); /* B5h, split after line 39 */
    expect_display(&frame, 0, 0, SCROLL_B);
    expect_display(&frame, 40, 0, SCROLL_R);
    expect_display(&frame, 15, 39, SCROLL_B);
    expect_display(&frame, 0, 40, SCROLL_B);
    expect_display(&frame, 64, 40, SCROLL_K);
    expect_display(&frame, 69, 40, SCROLL_R);
    expect_display(&frame, 85, 45, SCROLL_R);
    expect_display(&frame, 69, 43, SCROLL_K);

    scroll_stage(machine, 9, &frame); /* 60h, split after line 10 */
    expect_display(&frame, 38, 0, SCROLL_R);
    /* Inference, not measured on hardware: MAME and Caprice32 carry into
     * SSA + R1 here and CPCEC does not. If hardware proves to follow CPCEC,
     * (96,11) becomes K, and this literal (here and in the libretro test)
     * changes together with the renderer. */
    expect_display(&frame, 96, 11, SCROLL_R);

    /* Write timing is an inference: see the renderer. */
    scroll_mid_line(machine, &frame);
    expect_display(&frame, 0, 63, SCROLL_K);
    expect_display(&frame, 0, 64, SCROLL_K);
    expect_display(&frame, 16, 64, SCROLL_R);  /* Drawn before the write */
    expect_display(&frame, 592, 64, SCROLL_R); /* New raster, old shift */
    expect_display(&frame, 597, 64, SCROLL_K);
    expect_display(&frame, 0, 65, SCROLL_B);
    expect_display(&frame, 592, 65, SCROLL_K);
    expect_display(&frame, 597, 65, SCROLL_R);

    /* D0h with 16-line characters. Inference, not measured on hardware: the
     * carry is taken above R9, not above raster 7, and adds R1. Line y reads
     * row (y / 16) at raster y % 16 + 5, one row on when that exceeds 15, from
     * C000h + (raster & 7) * 800h + (row * 32 + character) * 2 + byte. */
    scroll_stage(machine, 11, &frame);
    expect_display(&frame, 96, 4, SCROLL_R);   /* Raster 9: still row 0 */
    expect_display(&frame, 112, 4, SCROLL_K);
    expect_display(&frame, 160, 10, SCROLL_R); /* Raster 15: last without carry */
    expect_display(&frame, 288, 11, SCROLL_R); /* Raster 16: first from row 1 */
    expect_display(&frame, 112, 12, SCROLL_R); /* Raster 17: row 1 is 32 characters on */
    expect_display(&frame, 96, 12, SCROLL_K);

    scroll_stage(machine, 12, &frame); /* B5h, split off */
    expect_display(&frame, 0, 0, SCROLL_B);
    expect_display(&frame, 40, 0, SCROLL_R);
    expect_display(&frame, 15, 100, SCROLL_B);
    expect_display(&frame, 16, 100, SCROLL_G);

    CHECK(gx4000_reset(machine));
    first_frame(machine, &frame);
    CHECK(memcmp(frame.rgb, base, sizeof(base)) == 0);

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
    standard_sync(&code);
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
    else if (strcmp(argv[1], "crtc-read") == 0)
        crtc_read_test();
    else if (strcmp(argv[1], "ppi-port-b") == 0)
        ppi_port_b_test();
    else if (strcmp(argv[1], "c1-fix") == 0)
        c1_fix_test();
    else if (strcmp(argv[1], "rom-select") == 0)
        rom_select_native_test(NULL);
    else if (strcmp(argv[1], "spectrum") == 0)
        spectrum_test();
    else
        CHECK(false);
    return EXIT_SUCCESS;
}
