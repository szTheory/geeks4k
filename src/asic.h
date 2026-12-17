#ifndef GEEKS4K_ASIC_H
#define GEEKS4K_ASIC_H

#include <stdbool.h>
#include <stdint.h>

enum { GX4000_SPRITE_COUNT = 16, GX4000_SPRITE_SIZE = 16 };
enum { GX4000_DMA_CHANNELS = 3 };

typedef struct {
    uint16_t x;
    uint16_t y;
    uint8_t magnification;
} gx4000_sprite;

typedef struct {
    uint16_t address;
    uint16_t loop_address;
    uint16_t loops; /* Jumps LOOP still has to take. */
    uint16_t pause; /* Prescaled units left before the next instruction. */
    uint8_t prescaler;
    uint8_t prescaler_count;
    bool prescaler_written; /* A 6C02h write not yet seen by HSYNC. */
} gx4000_dma_channel;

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
    uint8_t sscr; /* Soft scroll: bits 0-3 right, 4-6 up, 7 wider border. */
    uint8_t ivr;
    bool raster_pending;
    bool raster_acknowledged;
    gx4000_dma_channel dma[GX4000_DMA_CHANNELS];
    unsigned dma_delay; /* Characters until the next pending channel runs. */
    uint8_t dma_enabled; /* Bit c is channel c. */
    uint8_t dma_pending; /* Channels with a slot on this line not yet run. */
    uint8_t dma_irq; /* Pending interrupts in their 6C0Fh bits: 40h, 20h, 10h. */
} gx4000_asic;

void gx4000_asic_crtc_select(gx4000_asic *asic, uint8_t value);
bool gx4000_asic_mapped(const gx4000_asic *asic, uint16_t address);
uint8_t gx4000_asic_read(const gx4000_asic *asic, uint16_t address);
void gx4000_asic_write(gx4000_asic *asic, uint16_t address, uint8_t value);
void gx4000_asic_dma_hsync(gx4000_asic *asic);
bool gx4000_asic_dma_clock(gx4000_asic *asic, const uint8_t *ram, uint16_t *load);
/* Interrupt acknowledge: returns the vector and sets raster when the source
 * served is the raster interrupt. */
uint8_t gx4000_asic_acknowledge(gx4000_asic *asic, bool *raster);
void gx4000_asic_overlay(const gx4000_asic *asic, unsigned x, unsigned y,
                         uint8_t pens[16]);

#endif
