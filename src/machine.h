#ifndef GEEKS4K_MACHINE_H
#define GEEKS4K_MACHINE_H

/* The deterministic machine model. src/gx4000.c includes the vendored decoder
 * implementation before this header; src/state.c includes it without the
 * implementation so it can see the model without pulling in the decoder. */

#include "asic.h"
#include "cpr.h"
#include "diagnostic.h"
#include "third_party/z80.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* RGB bytes in one 768x272 picture. Both CRTC buffers dominate the state. */
enum { GX4000_FRAME_BYTES = GX4000_RGB_STRIDE * GX4000_VIDEO_HEIGHT };

/* The vendored decoder's highest step. Z80_M1_T4 lives only inside the
 * decoder's implementation block, so src/state.c cannot name it; this
 * project-owned bound is pinned to it by a static assertion in src/gx4000.c. */
enum { GX4000_Z80_STEP_MAX = 1708 };

typedef struct {
    uint8_t reg[18];
    unsigned select;
    unsigned column;
    unsigned line;
    bool vsync;           /* A VSYNC pulse is in progress. */
    unsigned vsync_count; /* Its line starts so far, modulo 16. */
    unsigned hsync_remaining;
    unsigned start;
    unsigned start_row;
    uint16_t next_split_address;
    bool split_pending;
    uint8_t hscroll;   /* Horizontal soft scroll latched for this line. */
    uint8_t carry[16]; /* Unshifted pens of the previous character. */
    unsigned front;
    uint64_t frame_number;
    uint64_t frame_start;
    /* Monitor state. The CRTC frame reset leaves it alone. */
    bool armed;               /* R1 and R6 have both been non-zero. */
    bool retraced;            /* The beam has a vertical origin. */
    unsigned beam_character;  /* Characters since HSYNC start. */
    unsigned beam_row;        /* HSYNC starts since the vertical origin. */
    unsigned vsync_lines;     /* Consecutive line starts with VSYNC high. */
    unsigned vsync_rows;      /* HSYNC starts since the rising edge. */
    uint64_t retrace_tick;
    uint8_t pixels[2][GX4000_FRAME_BYTES];
} gx4000_crtc;

typedef struct {
    uint8_t reg[16];
    uint8_t selected;
    uint16_t tone_counter[3];
    bool tone_high[3];
    uint32_t noise_lfsr;
    uint8_t noise_counter;
    bool noise_prescale;
    uint32_t envelope_counter;
    uint8_t envelope_step;
    uint8_t envelope_attack;
    bool envelope_holding;
    uint32_t sample_phase;
    /* Box average of the mix over the current PCM interval. The worst case sum
     * is 84 x 14790 = 1,242,360, far inside 32 bits. sample_phase, mix_sum and
     * interval_ticks are part of the saved state; mix and mix_stale are
     * re-derived on load. */
    int32_t mix_sum;         /* Running sum of the mix over the interval. */
    uint32_t interval_ticks; /* Ticks accumulated so far in the interval. */
    int16_t mix;             /* Cached mixed output for the current tick. */
    bool mix_stale;          /* The cached mix must be recomputed. */
} gx4000_psg;

typedef struct {
    uint8_t a;
    uint8_t c;
    uint8_t control;
} gx4000_ppi;

typedef struct {
    z80_t cpu;
    uint64_t pins;
    uint64_t ticks;
    uint8_t ram[65536];
    uint8_t upper_bank;
    bool lower_rom;
    bool upper_rom;
    uint8_t video_mode;
    uint8_t pen;
    gx4000_asic asic;
    unsigned irq_scanlines;
    unsigned irq_vsync_delay;
    gx4000_crtc crtc;
    gx4000_psg psg;
    gx4000_ppi ppi;
    uint8_t pad[2];
    bool pause;
    bool fetch_pending; /* An M1 fetch is waiting for its release tick. */
    gx4000_fetch pending;
    gx4000_fetch released;
    size_t fetched;
    gx4000_fetch trace[GX4000_TRACE_LENGTH];
    gx4000_raster_irq raster_irq;
    gx4000_io_counter *io_counter; /* NULL unless the diagnostic enabled it. */
} gx4000_hardware;

struct gx4000 {
    cpr_cartridge *cart;
    /* FNV-1a-64 over the parsed banks, computed once in gx4000_load. It lives
     * outside hw so gx4000_reset, which memsets only hw, preserves it. */
    uint64_t cart_digest;
    gx4000_hardware hw;
};

#endif
