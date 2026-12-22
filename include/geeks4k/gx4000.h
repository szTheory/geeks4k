#ifndef GEEKS4K_GX4000_H
#define GEEKS4K_GX4000_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct gx4000 gx4000;

typedef enum {
    GX4000_OK,
    GX4000_NO_CARTRIDGE,
    GX4000_MALFORMED_CARTRIDGE,
    GX4000_UNSUPPORTED_CARTRIDGE,
    GX4000_OUT_OF_MEMORY,
    /* Save-state refusals. GX4000_STATE_LENGTH is the wrong-size refusal; the
     * compile-time size constant keeps the name GX4000_STATE_SIZE. */
    GX4000_STATE_LENGTH,
    GX4000_STATE_FORMAT,
    GX4000_STATE_CHECKSUM,
    GX4000_STATE_CARTRIDGE,
    GX4000_STATE_FIELD
} gx4000_status;

enum {
    GX4000_TICK_RATE = 4000000,
    GX4000_VIDEO_WIDTH = 768,
    GX4000_VIDEO_HEIGHT = 272,
    GX4000_RGB_STRIDE = GX4000_VIDEO_WIDTH * 3,
    GX4000_AUDIO_RATE = 48000,
    GX4000_PAD_UP = 1 << 0,
    GX4000_PAD_DOWN = 1 << 1,
    GX4000_PAD_LEFT = 1 << 2,
    GX4000_PAD_RIGHT = 1 << 3,
    GX4000_PAD_FIRE_1 = 1 << 4,
    GX4000_PAD_FIRE_2 = 1 << 5,
    /* One complete saved state: the 28-byte envelope plus the field-wise
     * payload. The two 626,688-byte picture buffers dominate it. */
    GX4000_STATE_SIZE = 1323676
};

typedef struct {
    const uint8_t *rgb;
    unsigned width;
    unsigned height;
    size_t stride;
    uint64_t number;
} gx4000_frame;

gx4000 *gx4000_create(void);
void gx4000_destroy(gx4000 *machine);

/* Borrows bytes only for this call. On success the machine owns a copy and
 * cold-boots it. On refusal it preserves the loaded cart and machine state. */
gx4000_status gx4000_load(gx4000 *machine, const void *bytes, size_t size);

/* Cold-reset the loaded cart and clear volatile machine state. */
bool gx4000_reset(gx4000 *machine);

/* Advances exactly ticks when a cart is loaded, including zero work. */
bool gx4000_advance(gx4000 *machine, uint32_t ticks);

/* Digital port 1, held until changed or cold reset. */
void gx4000_set_pad(gx4000 *machine, uint8_t buttons);

/* The console Pause switch is visible to the guest. It does not stop time. */
void gx4000_set_input(gx4000 *machine, uint8_t pad1, uint8_t pad2, bool pause);

/* Advances the same ticks and copies newly produced mono signed PCM. On
 * insufficient capacity or no loaded cart, returns false without advancing.
 * The caller supplies the output count. PCM may be null for zero samples. */
bool gx4000_advance_audio(gx4000 *machine, uint32_t ticks, int16_t *pcm,
                          size_t capacity, size_t *written);

/* Packed RGB24, one row per stride bytes. Borrow until next machine call
 * that can change state. A false return means no completed frame. */
bool gx4000_get_frame(const gx4000 *machine, gx4000_frame *out);

/* Writes exactly GX4000_STATE_SIZE bytes into buffer. A size smaller than that
 * is refused with GX4000_STATE_LENGTH and the machine is left unchanged; a
 * larger buffer is accepted and the extra bytes are untouched. Requires a
 * loaded cart, else GX4000_NO_CARTRIDGE. */
gx4000_status gx4000_save_state(const gx4000 *machine, void *buffer, size_t size);

/* Restores one saved state. Requires a loaded cart with the same cartridge
 * digest, else GX4000_NO_CARTRIDGE or GX4000_STATE_CARTRIDGE. Validates the
 * whole envelope and payload before mutating; every refusal leaves the machine
 * unchanged. */
gx4000_status gx4000_load_state(gx4000 *machine, const void *buffer, size_t size);

/* The exact byte count of one saved state: GX4000_STATE_SIZE. */
size_t gx4000_state_size(void);

#endif
