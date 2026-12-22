#include "asic.h"

/* CRTC select protocol. The hardware ASIC unlock key is
 * ff 77 b3 51 a8 d4 62 39 9c 46 2b 15 8a cd ee, and a zero write re-syncs the
 * pointer, so a CRTC register-0 select between key attempts does not poison a
 * later unlock (MAME amstrad_plus_seqcheck). Matching through cd while unlocked
 * relocks; completing the whole key unlocks. */
void gx4000_asic_crtc_select(gx4000_asic *asic, uint8_t value)
{
    static const uint8_t key[] = {
        0xff, 0x77, 0xb3, 0x51, 0xa8, 0xd4,
        0x62, 0x39, 0x9c, 0x46, 0x2b, 0x15, 0x8a, 0xcd, 0xee
    };
    /* The key has no zero, so re-syncing on every zero is the hardware's
     * "nonzero followed by zero" reset. */
    if (value == 0)
        asic->lock_progress = 0;
    if (asic->lock_progress < (unsigned)sizeof(key) &&
        value == key[asic->lock_progress]) {
        ++asic->lock_progress;
        if (asic->lock_progress == 14 && asic->unlocked)
            asic->unlocked = false; /* Matched through cd: relock. */
        if (asic->lock_progress >= (unsigned)sizeof(key))
            asic->unlocked = true; /* Whole key matched: unlock. */
    } else if (asic->lock_progress == 14) {
        /* The byte after cd may be any value; it completes the unlock. */
        ++asic->lock_progress;
        asic->unlocked = true;
    }
}

bool gx4000_asic_mapped(const gx4000_asic *asic, uint16_t address)
{
    return (asic->rmr2 & 0x18) == 0x18 && address >= 0x4000 && address < 0x8000;
}

uint8_t gx4000_asic_read(const gx4000_asic *asic, uint16_t address)
{
    if (address >= 0x4000 && address < 0x5000)
        return asic->tiles[address - 0x4000];
    if (address >= 0x6000 && address < 0x6080) {
        const gx4000_sprite *sprite = &asic->sprite[(address - 0x6000) / 8];
        switch (address & 7) {
        case 0: return (uint8_t)sprite->x;
        case 1: return (uint8_t)(sprite->x >> 8);
        case 2: return (uint8_t)sprite->y;
        case 3: return (uint8_t)(sprite->y >> 8);
        }
    }
    if (address >= 0x6400 && address < 0x6440) {
        const uint16_t color = asic->ink[(address - 0x6400) / 2];
        return (uint8_t)(color >> ((address & 1) * 8));
    }
    if (address == 0x6c0f)
        return (asic->raster_acknowledged ? 0x80 : 0) | asic->dma_irq |
               (asic->dma_enabled & 7);
    return 0xff;
}

void gx4000_asic_write(gx4000_asic *asic, uint16_t address, uint8_t value)
{
    if (address >= 0x4000 && address < 0x5000) {
        asic->tiles[address - 0x4000] = value & 15;
    } else if (address >= 0x6000 && address < 0x6080) {
        gx4000_sprite *sprite = &asic->sprite[(address - 0x6000) / 8];
        switch (address & 7) {
        case 0: sprite->x = (sprite->x & 0x300) | value; break;
        case 1: sprite->x = (sprite->x & 0xff) | ((value & 3) << 8); break;
        case 2: sprite->y = (sprite->y & 0x100) | value; break;
        case 3: sprite->y = (sprite->y & 0xff) | ((value & 1) << 8); break;
        case 4: sprite->magnification = value & 15; break;
        }
    } else if (address >= 0x6400 && address < 0x6440) {
        uint16_t *color = &asic->ink[(address - 0x6400) / 2];
        if ((address & 1) != 0)
            *color = (*color & 0xff) | ((value & 15) << 8);
        else
            *color = (*color & 0xf00) | value;
    } else if (address == 0x6800) {
        asic->pri = value;
    } else if (address == 0x6801) {
        asic->split_line = value;
    } else if (address == 0x6802) {
        asic->split_address = ((value & 63) << 8) | (asic->split_address & 0xff);
    } else if (address == 0x6803) {
        asic->split_address = (asic->split_address & 0x3f00) | value;
    } else if (address == 0x6804) {
        asic->sscr = value;
    } else if (address == 0x6805) {
        asic->ivr = value;
    } else if (address >= 0x6c00 && address < 0x6c0c) {
        /* Each channel has an address and a prescaler; the fourth byte of
         * each group does nothing. */
        const unsigned number = (address >> 2) & 3;
        gx4000_dma_channel *channel = &asic->dma[number];
        switch (address & 3) {
        case 0: channel->address = (channel->address & 0xff00) | (value & 0xfe); break;
        case 1: channel->address = (channel->address & 0xff) | ((uint16_t)value << 8); break;
        case 2:
            channel->prescaler = value;
            /* A write while disabled has no unit to end. */
            channel->prescaler_written = (asic->dma_enabled >> number & 1) != 0;
            break;
        }
    } else if (address == 0x6c0f) {
        /* A 1 in bits 6 to 4 clears that channel's pending interrupt. In
         * bits 2 to 0 only a channel turned off changes: it leaves this
         * line's slots, keeps its pending interrupt (this project's choice),
         * and the others keep their place in the count. A bit that stays set
         * restarts nothing. */
        const uint8_t turned_off = asic->dma_enabled & (uint8_t)~value & 7;
        asic->dma_enabled = value & 7;
        asic->dma_irq &= (uint8_t)~(value & 0x70); /* Write 1 to clear. */
        asic->dma_pending &= asic->dma_enabled;
        if (asic->dma_pending == 0)
            asic->dma_delay = 0;
        for (unsigned number = 0; number < GX4000_DMA_CHANNELS; ++number)
            if ((turned_off >> number & 1) != 0)
                asic->dma[number].prescaler_written = false;
    }
}

uint8_t gx4000_asic_acknowledge(gx4000_asic *asic, bool *raster)
{
    const uint8_t base = asic->ivr & 0xf8;
    *raster = asic->raster_pending || asic->dma_irq == 0;
    asic->raster_acknowledged = *raster;
    if (*raster) {
        asic->raster_pending = false;
        return base | 6;
    }
    /* Channel 2, then 1, then 0: the lowest pending bit, 10h, 20h or 40h,
     * whose vector low bits are 0, 2 and 4. */
    const uint8_t source = asic->dma_irq & (uint8_t)-asic->dma_irq;
    /* IVR bit 0 clear drops only the source served, which is an inference. A
     * raster vector fault reported for Plus hardware is not modelled. */
    if ((asic->ivr & 1) == 0)
        asic->dma_irq &= (uint8_t)~source;
    return base | (source >> 4 & 6);
}

void gx4000_asic_dma_hsync(gx4000_asic *asic)
{
    uint8_t pending = 0;
    unsigned active = 0;
    for (unsigned number = 0; number < GX4000_DMA_CHANNELS; ++number) {
        gx4000_dma_channel *channel = &asic->dma[number];
        const bool written = channel->prescaler_written;
        channel->prescaler_written = false;
        if ((asic->dma_enabled >> number & 1) == 0)
            continue; /* Pause state is frozen. */

        if (channel->pause != 0) {
            /* A prescaler write ends the unit in progress. */
            if (written || channel->prescaler_count >= channel->prescaler) {
                channel->prescaler_count = 0;
                --channel->pause;
            } else {
                ++channel->prescaler_count;
            }
            if (channel->pause != 0)
                continue; /* A paused channel takes no slot. */
        }
        pending |= (uint8_t)(1u << number);
        ++active;
    }

    /* One dead character, then one fetch per active channel. Each channel
     * executes in its own slot, in channel order, after its fetch. Collapse
     * the transfer to one event for the no-contention case. */
    asic->dma_pending = pending;
    asic->dma_delay = active == 0 ? 0 : 1 + active;
}

bool gx4000_asic_dma_clock(gx4000_asic *asic, const uint8_t *ram, uint16_t *load)
{
    if (asic->dma_delay == 0 || --asic->dma_delay != 0)
        return false;

    /* The delay is nonzero only while a channel is pending. */
    unsigned number = 0;
    while ((asic->dma_pending >> number & 1) == 0)
        ++number;
    asic->dma_pending &= (uint8_t)~(1u << number);

    gx4000_dma_channel *channel = &asic->dma[number];
    const uint16_t address = channel->address;
    const uint16_t command = ram[address] | ((uint16_t)ram[address + 1] << 8);
    channel->address += 2;
    bool loaded = false;
    switch (command >> 12) {
    case 0: /* LOAD */
        *load = command;
        loaded = true;
        break;
    case 1: /* PAUSE; a count of zero is a no-op. */
        channel->pause = command & 0x0fff;
        channel->prescaler_count = 0;
        channel->prescaler_written = false; /* Earlier writes precede it. */
        break;
    case 2: /* REPEAT; a count of zero keeps the current loop. */
        if ((command & 0x0fff) != 0) {
            channel->loops = command & 0x0fff;
            channel->loop_address = channel->address;
        }
        break;
    case 4: /* Control bits combine. */
        /* The INT pin follows on the next CPU tick, which is unmeasured. */
        if ((command & 0x0010) != 0)
            asic->dma_irq |= (uint8_t)(0x40 >> number);
        if ((command & 0x0001) != 0 && channel->loops != 0) {
            --channel->loops;
            channel->address = channel->loop_address;
        }
        if ((command & 0x0020) != 0)
            asic->dma_enabled &= (uint8_t)~(1u << number);
        break;
    }
    /* A LOAD takes eight characters before the next channel runs. */
    if (asic->dma_pending != 0)
        asic->dma_delay = loaded ? 8 : 1;
    return loaded;
}

void gx4000_asic_overlay(const gx4000_asic *asic, unsigned x, unsigned y,
                         uint8_t pens[16])
{
    /* Draw from lowest to highest priority. Position subtraction wraps in the
     * ASIC coordinate fields, so clipped negative positions remain in range. */
    for (int number = GX4000_SPRITE_COUNT - 1; number >= 0; --number) {
        const gx4000_sprite *sprite = &asic->sprite[number];
        const unsigned x_scale = sprite->magnification >> 2;
        const unsigned y_scale = sprite->magnification & 3;
        if (x_scale == 0 || y_scale == 0)
            continue;

        const unsigned dy = (y - sprite->y) & 511;
        const unsigned row = dy >> (y_scale - 1);
        if (row >= GX4000_SPRITE_SIZE)
            continue;
        const uint8_t *tile_row = asic->tiles + (unsigned)number * 256 + row * 16;
        for (unsigned dot = 0; dot < 16; ++dot) {
            const unsigned dx = (x + dot - sprite->x) & 1023;
            const unsigned column = dx >> (x_scale - 1);
            if (column < GX4000_SPRITE_SIZE && tile_row[column] != 0)
                pens[dot] = 16 + tile_row[column];
        }
    }
}
