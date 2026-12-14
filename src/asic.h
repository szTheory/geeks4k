#ifndef GEEKS4K_ASIC_H
#define GEEKS4K_ASIC_H

#include <stdbool.h>
#include <stdint.h>

enum { GX4000_SPRITE_COUNT = 16, GX4000_SPRITE_SIZE = 16 };

typedef struct {
    uint16_t x;
    uint16_t y;
    uint8_t magnification;
} gx4000_sprite;

typedef struct {
    gx4000_sprite sprite[GX4000_SPRITE_COUNT];
    uint8_t tiles[GX4000_SPRITE_COUNT * GX4000_SPRITE_SIZE * GX4000_SPRITE_SIZE];
    uint16_t ink[32];
    uint8_t lock_progress;
    bool unlocked;
    uint8_t rmr2;
    uint8_t pri;
    uint8_t split_line;
    uint16_t split_address;
    uint8_t ivr;
    bool raster_pending;
    bool raster_acknowledged;
    uint16_t dma_address;
    unsigned dma_delay;
    bool dma_enabled;
} gx4000_asic;

void gx4000_asic_crtc_select(gx4000_asic *asic, uint8_t value);
bool gx4000_asic_mapped(const gx4000_asic *asic, uint16_t address);
uint8_t gx4000_asic_read(const gx4000_asic *asic, uint16_t address);
void gx4000_asic_write(gx4000_asic *asic, uint16_t address, uint8_t value);
void gx4000_asic_dma_hsync(gx4000_asic *asic);
bool gx4000_asic_dma_clock(gx4000_asic *asic, const uint8_t *ram, uint16_t *load);
void gx4000_asic_overlay(const gx4000_asic *asic, unsigned x, unsigned y,
                         uint8_t pens[16]);

#endif
