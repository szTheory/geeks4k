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
    GX4000_OUT_OF_MEMORY
} gx4000_status;

enum {
    GX4000_TICK_RATE = 4000000,
    GX4000_VIDEO_WIDTH = 640,
    GX4000_VIDEO_HEIGHT = 200,
    GX4000_RGB_STRIDE = GX4000_VIDEO_WIDTH * 3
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

/* Packed RGB24, one row per stride bytes. Borrow until next machine call
 * that can change state. A false return means no completed frame. */
bool gx4000_get_frame(const gx4000 *machine, gx4000_frame *out);

#endif
