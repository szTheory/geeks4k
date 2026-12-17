#ifndef GEEKS4K_TESTS_DMA_IRQ_LOG_H
#define GEEKS4K_TESTS_DMA_IRQ_LOG_H

/* What the interrupt cartridge must log, shared by the native and libretro
 * checks. Every value is written out by hand. */

#include <stdint.h>

enum {
    DMA_IRQ_LOG = 0x9200,   /* Pairs of tag and 6C0Fh byte. */
    DMA_IRQ_DONE = 0x9f00,
    DMA_IRQ_DONE_VALUE = 0xaa,
    DMA_IRQ_COUNT = 0x9f01, /* Interrupts taken. */
    DMA_IRQ_NEXT = 0x9f02,  /* Two-byte write pointer. */
    DMA_IRQ_CLEAR = 0x9f04, /* The 6C0Fh value each handler of channel 0, 1, 2 writes. */
    DMA_IRQ_RUNS = 40
};

/* Tags: F6h raster, F0h channel 2, F2h channel 1, F4h channel 0, EEh wrong
 * vector, E1h the IM 1 handler, 81h main code. */
static const uint8_t dma_irq_log[][2] = {
    {0x81, 0x00}, /*  0: Reset state, before any list ran. */
    {0x81, 0x00}, /*  1: After a list without INT. */
    {0xe1, 0xf0}, /*  2: IM 1: raster acknowledged, all three pending. */
    {0xe1, 0x70}, /*  3: IM 1: DMA, reset IVR clears nothing. */
    {0x81, 0x00}, /*  4: IM 1 handler cleared all three. */
    {0xf4, 0x00}, /*  5: Channel 0 alone: auto-cleared, STOP already applied. */
    {0xf2, 0x00}, /*  6: Channel 1 alone. */
    {0xf0, 0x00}, /*  7: Channel 2 alone. */
    {0xf6, 0xf0}, /*  8: Auto-clear: raster first, three pending. */
    {0xf0, 0x60}, /*  9: Channel 2. */
    {0xf2, 0x40}, /* 10: Channel 1. */
    {0xf4, 0x00}, /* 11: Channel 0. */
    {0xf6, 0xf0}, /* 12: Manual clear: raster first, three pending. */
    {0xf0, 0x70}, /* 13: Channel 2. */
    {0xf2, 0x60}, /* 14: Channel 1. */
    {0xf4, 0x40}, /* 15: Channel 0. */
    {0x81, 0x00}, /* 16: All cleared by the handlers. */
    {0xf4, 0x40}, /* 17: RMR bit 4 dropped the raster only. */
    {0x81, 0x20}, /* 18: Relocked, channel 1 still pending. */
    {0x81, 0x30}, /* 19: A later INT on channel 2. */
    {0xf0, 0x30}, /* 20: Channel 2. */
    {0xf2, 0x20}, /* 21: Channel 1. */
    {0x81, 0x00}  /* 22: All served. */
};

enum { DMA_IRQ_LOG_ENTRIES = sizeof(dma_irq_log) / sizeof(*dma_irq_log) };

#endif
