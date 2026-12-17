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
 * vector, 81h main code. */
static const uint8_t dma_irq_log[][2] = {
    {0x81, 0x00}, /* Before any list ran. */
    {0xf4, 0x00}  /* Channel 0: auto-cleared, STOP already applied. */
};

enum { DMA_IRQ_LOG_ENTRIES = sizeof(dma_irq_log) / sizeof(*dma_irq_log) };

#endif
