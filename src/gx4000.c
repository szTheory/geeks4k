#include "geeks4k/gx4000.h"

#include "cpr.h"
#include "diagnostic.h"

#include <stdlib.h>
#include <string.h>

/* floooh/chips 7ef8776f637a6424ac615da64de6b968b06de791 (zlib).
 * SHA-256 6ca70ffd91b1bdbaf00f7a41e7092b326145fd1c95dcdd7bb01183370de734f3. */
#define CHIPS_IMPL
#include "third_party/z80.h"

enum { FRAME_BYTES = GX4000_RGB_STRIDE * GX4000_VIDEO_HEIGHT };

/* CPC hardware-ink codes, in Gate Array order, as 0xRRGGBB. */
static const uint32_t legacy_ink[32] = {
    0x808080, 0x808080, 0x00ff80, 0xffff80, 0x000080, 0xff0080, 0x008080, 0xff8080,
    0xff0080, 0xffff80, 0xffff00, 0xffffff, 0xff0000, 0xff00ff, 0xff8000, 0xff80ff,
    0x000080, 0x00ff80, 0x00ff00, 0x00ffff, 0x000000, 0x0000ff, 0x008000, 0x0080ff,
    0x800080, 0x80ff80, 0x80ff00, 0x80ffff, 0x800000, 0x8000ff, 0x808000, 0x8080ff
};

typedef struct {
    uint8_t reg[18];
    unsigned select;
    unsigned column;
    unsigned line;
    unsigned start;
    unsigned front;
    uint64_t frame_number;
    bool drawing;
    uint8_t pixels[2][FRAME_BYTES];
} gx4000_crtc;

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
    uint32_t ink[17];
    gx4000_crtc crtc;
    size_t fetched;
    gx4000_fetch trace[GX4000_TRACE_LENGTH];
} gx4000_hardware;

struct gx4000 {
    cpr_cartridge *cart;
    gx4000_hardware hw;
};

gx4000 *gx4000_create(void)
{
    return calloc(1, sizeof(gx4000));
}

void gx4000_destroy(gx4000 *machine)
{
    if (machine == NULL)
        return;
    free(machine->cart);
    free(machine);
}

bool gx4000_reset(gx4000 *machine)
{
    if (machine->cart == NULL)
        return false;
    gx4000_hardware *hw = &machine->hw;
    memset(hw, 0, sizeof(*hw));
    hw->lower_rom = true;
    hw->upper_rom = true;
    hw->upper_bank = 1;
    hw->pins = z80_init(&hw->cpu);
    return true;
}

gx4000_status gx4000_load(gx4000 *machine, const void *bytes, size_t size)
{
    cpr_cartridge *next = NULL;
    const gx4000_status status = cpr_parse(bytes, size, &next);
    if (status == GX4000_OK) {
        free(machine->cart);
        machine->cart = next;
        gx4000_reset(machine);
    }
    return status;
}

static uint8_t memory_read(const gx4000 *machine, uint16_t address)
{
    const gx4000_hardware *hw = &machine->hw;
    if (hw->lower_rom && address < 0x4000)
        return machine->cart->bank[0][address];
    if (hw->upper_rom && address >= 0xc000)
        return machine->cart->bank[hw->upper_bank][address - 0xc000];
    return hw->ram[address];
}

static void gate_array_write(gx4000_hardware *hw, uint8_t value)
{
    switch (value >> 6) {
    case 0:
        hw->pen = (value & 16) != 0 ? 16 : value & 15;
        break;
    case 1:
        hw->ink[hw->pen] = legacy_ink[value & 31];
        break;
    case 2:
        hw->video_mode = value & 3;
        hw->lower_rom = (value & 4) == 0;
        hw->upper_rom = (value & 8) == 0;
        break;
    }
}

static void port_write(gx4000_hardware *hw, uint16_t port, uint8_t value)
{
    if ((port & 0xc000) == 0x4000)
        gate_array_write(hw, value);
    if ((port & 0x2000) == 0)
        hw->upper_bank = value >= 128 ? value & 31 : 1;
    if ((port & 0x4000) != 0)
        return;

    gx4000_crtc *crtc = &hw->crtc;
    switch ((port >> 8) & 3) {
    case 0:
        crtc->select = value & 31;
        break;
    case 1:
        if (crtc->select < 16)
            crtc->reg[crtc->select] = value;
        break;
    }
}

/* Extract successive pen indices from the bit planes in one video byte.
 * Output uses the Mode 2 dot rate for every legacy mode. */
static unsigned pixel_pen(unsigned mode, uint8_t byte, unsigned dot)
{
    if (mode == 2)
        return (byte >> (7 - dot)) & 1;
    if (mode == 1) {
        const unsigned pixel = dot / 2;
        return ((byte >> (7 - pixel)) & 1) | (((byte >> (3 - pixel)) & 1) << 1);
    }

    const unsigned pixel = dot / 4;
    return ((byte >> (7 - pixel)) & 1) |
           (((byte >> (3 - pixel)) & 1) << 1) |
           (((byte >> (5 - pixel)) & 1) << 2) |
           (((byte >> (1 - pixel)) & 1) << 3);
}

static uint16_t screen_address(unsigned ma, unsigned raster)
{
    return (uint16_t)(((ma & 0x3000) << 2) | ((raster & 7) << 11) |
                      ((ma & 0x03ff) << 1));
}

static void draw_character(gx4000_hardware *hw, unsigned character_height)
{
    gx4000_crtc *crtc = &hw->crtc;
    const unsigned column = crtc->column;
    const unsigned line = crtc->line;
    uint8_t *dst = crtc->pixels[crtc->front ^ 1u] +
                   line * GX4000_RGB_STRIDE + column * 16 * 3;
    const unsigned row = line / character_height;
    const bool visible = column < crtc->reg[1] && row < (crtc->reg[6] & 127);
    const unsigned ma = crtc->start + row * crtc->reg[1] + column;
    const uint16_t address = screen_address(ma, line % character_height);
    for (unsigned dot = 0; dot < 16; ++dot) {
        unsigned pen = 16;
        if (visible)
            pen = pixel_pen(hw->video_mode, hw->ram[address + dot / 8], dot % 8);
        const uint32_t rgb = hw->ink[pen];
        *dst++ = (uint8_t)(rgb >> 16);
        *dst++ = (uint8_t)(rgb >> 8);
        *dst++ = (uint8_t)rgb;
    }
}

static void clock_crtc(gx4000_hardware *hw)
{
    gx4000_crtc *crtc = &hw->crtc;
    const unsigned character_height = (crtc->reg[9] & 31) + 1;
    const unsigned frame_height = ((crtc->reg[4] & 127) + 1) * character_height +
                                  (crtc->reg[5] & 31);
    if (crtc->drawing && crtc->column < GX4000_VIDEO_WIDTH / 16 &&
        crtc->line < GX4000_VIDEO_HEIGHT)
        draw_character(hw, character_height);
    if (++crtc->column <= crtc->reg[0])
        return;

    crtc->column = 0;
    if (++crtc->line < frame_height)
        return;

    crtc->line = 0;
    if (crtc->drawing) {
        crtc->front ^= 1;
        ++crtc->frame_number;
    }
    crtc->drawing = crtc->reg[1] != 0 && (crtc->reg[6] & 127) != 0;
    crtc->start = ((crtc->reg[12] & 63) << 8) | crtc->reg[13];
    if (crtc->drawing)
        memset(crtc->pixels[crtc->front ^ 1u], 0, FRAME_BYTES);
}

static void clock_cpu(gx4000 *machine)
{
    gx4000_hardware *hw = &machine->hw;
    uint64_t pins = z80_tick(&hw->cpu, hw->pins);
    const uint16_t address = Z80_GET_ADDR(pins);

    if ((pins & (Z80_MREQ | Z80_RD)) == (Z80_MREQ | Z80_RD)) {
        const uint8_t data = memory_read(machine, address);
        Z80_SET_DATA(pins, data);
        if ((pins & Z80_M1) != 0 && hw->fetched < GX4000_TRACE_LENGTH)
            hw->trace[hw->fetched++] = (gx4000_fetch){hw->ticks, address, data};
    } else if ((pins & (Z80_MREQ | Z80_WR)) == (Z80_MREQ | Z80_WR)) {
        hw->ram[address] = Z80_GET_DATA(pins);
    } else if ((pins & (Z80_IORQ | Z80_WR)) == (Z80_IORQ | Z80_WR)) {
        port_write(hw, address, Z80_GET_DATA(pins));
    } else if ((pins & Z80_IORQ) != 0) {
        Z80_SET_DATA(pins, 0xff);
    }

    hw->pins = pins;
}

bool gx4000_advance(gx4000 *machine, uint32_t ticks)
{
    if (machine->cart == NULL)
        return false;

    gx4000_hardware *hw = &machine->hw;
    for (uint32_t i = 0; i < ticks; ++i) {
        clock_cpu(machine);
        ++hw->ticks;
        if ((hw->ticks & 3) == 0)
            clock_crtc(hw);
    }
    return true;
}

bool gx4000_get_frame(const gx4000 *machine, gx4000_frame *out)
{
    const gx4000_crtc *crtc = &machine->hw.crtc;
    if (crtc->frame_number == 0)
        return false;
    *out = (gx4000_frame){
        crtc->pixels[crtc->front], GX4000_VIDEO_WIDTH, GX4000_VIDEO_HEIGHT,
        GX4000_RGB_STRIDE, crtc->frame_number
    };
    return true;
}

uint8_t gx4000_diagnostic_ram(const gx4000 *machine, uint16_t address)
{
    return machine->hw.ram[address];
}

uint64_t gx4000_diagnostic_ticks(const gx4000 *machine)
{
    return machine->hw.ticks;
}

size_t gx4000_diagnostic_fetches(const gx4000 *machine, gx4000_fetch *out)
{
    const gx4000_hardware *hw = &machine->hw;
    memcpy(out, hw->trace, hw->fetched * sizeof(*out));
    return hw->fetched;
}
