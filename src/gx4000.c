#include "geeks4k/gx4000.h"

#include "asic.h"
#include "cpr.h"
#include "diagnostic.h"

#include <stdlib.h>
#include <string.h>

/* floooh/chips 7ef8776f637a6424ac615da64de6b968b06de791 (zlib).
 * SHA-256 6ca70ffd91b1bdbaf00f7a41e7092b326145fd1c95dcdd7bb01183370de734f3. */
#define CHIPS_IMPL
#include "third_party/z80.h"

#include "machine.h"

/* The project-owned decoder-step bound in machine.h cannot drift from the
 * vendored header. Z80_M1_T4 exists only inside the CHIPS_IMPL block above. */
_Static_assert(Z80_M1_T4 == GX4000_Z80_STEP_MAX, "decoder step domain");

/* WAIT is high on three of every four ticks and released when
 * ticks & 3 == GX4000_WAIT_PHASE. The die-derived CPC 40010 sequencer releases
 * READY on the first T-state that starts after the CRTC clock edge. The edge
 * falls mid T-state, so rounding it to that boundary is a judgement. The
 * sequencer free-runs, so interrupt acknowledge does not realign it (unlike
 * the chips am40010.h model). Use for the GX4000 is an inference from the CPC;
 * ACCC 1.11 section 4.4 reports the same 3 of 4 cadence for the ASICs. */
enum { GX4000_WAIT_PHASE = 0 };

/* The monitor places the picture by sync. A character lands 14 characters after
 * its HSYNC start and a line 33 HSYNC starts after the rising VSYNC edge; both
 * follow ACCC 1.11 sections 16.1 and 23. A VSYNC is accepted 295 periods or more
 * after the last retrace and one is forced at 352, limits chosen to agree with
 * the CPCEC and Caprice32 sources, read and not run. A period is 256 ticks,
 * whatever the CRTC line length. Asking for 3 lines of VSYNC is a choice of
 * this project, taken to mean the level is still high as the third line starts.
 * A forced retrace restarting the row count follows both emulators and is an
 * inference. None of these values was measured on hardware. The last two
 * constants only stop counters: a level counted as stuck has no new rising
 * edge, and the character position saturates when HSYNC is missing. */
enum {
    MONITOR_FIRST_CHARACTER = 14,
    MONITOR_FIRST_ROW = 33,
    MONITOR_MIN_PERIODS = 295,
    MONITOR_FORCE_PERIODS = 352,
    MONITOR_VSYNC_LINES = 3,
    MONITOR_VSYNC_STUCK = MONITOR_VSYNC_LINES + 1,
    MONITOR_LIMIT = 1024
};

/* CPC hardware-ink codes, in Gate Array order, as ASIC 0xGRB. The half level
 * is 6, not the 8 a naive 50 percent would give: the Plus/GX4000 ASIC maps
 * 0, 50 and 100 percent to 0x0, 0x6 and 0xf (CPCEC video_asic_table; CPCWiki
 * CPC Palette). Full and zero components are unchanged. */
static const uint16_t legacy_ink[32] = {
    0x666, 0x666, 0xf06, 0xff6, 0x006, 0x0f6, 0x606, 0x6f6,
    0x0f6, 0xff6, 0xff0, 0xfff, 0x0f0, 0x0ff, 0x6f0, 0x6ff,
    0x006, 0xf06, 0xf00, 0xf0f, 0x000, 0x00f, 0x600, 0x60f,
    0x066, 0xf66, 0xf60, 0xf6f, 0x060, 0x06f, 0x660, 0x66f
};

gx4000 *gx4000_create(void)
{
    return calloc(1, sizeof(gx4000));
}

void gx4000_destroy(gx4000 *machine)
{
    if (machine == NULL)
        return;
    free(machine->hw.io_counter);
    free(machine->cart);
    free(machine);
}

bool gx4000_reset(gx4000 *machine)
{
    if (machine->cart == NULL)
        return false;
    gx4000_hardware *hw = &machine->hw;
    /* The counter pointer is a field in the block below, so preserve it across
     * the memset: a reset keeps the counter enabled and restarts its counts. */
    gx4000_io_counter *io_counter = hw->io_counter;
    /* The memset zeroes mix_sum, interval_ticks, mix and mix_stale with the
     * rest. Zero mix is the correct cached value for all-zero registers
     * because level[0] is 0. */
    memset(hw, 0, sizeof(*hw));
    hw->io_counter = io_counter;
    if (io_counter != NULL)
        memset(io_counter, 0, sizeof(*io_counter));
    hw->lower_rom = true;
    hw->upper_rom = true;
    hw->upper_bank = 1;
    hw->asic.ivr = 1;
    hw->ppi.control = 0x92; /* A and B input, C output on ASIC reset */
    hw->psg.noise_lfsr = 1;
    hw->psg.envelope_step = 15;
    hw->pins = z80_init(&hw->cpu);
    /* R7 is 0, so a pulse is in progress on line 0. Counting its lines from
     * reset is a modelling choice, not a measurement. */
    hw->crtc.vsync = true;
    /* A level already high at reset is not a rising edge. */
    hw->crtc.vsync_lines = MONITOR_VSYNC_STUCK;
    return true;
}

gx4000_status gx4000_load(gx4000 *machine, const void *bytes, size_t size)
{
    cpr_cartridge *next = NULL;
    const gx4000_status status = cpr_parse(bytes, size, &next);
    if (status == GX4000_OK) {
        free(machine->cart);
        machine->cart = next;
        machine->cart_digest = cpr_digest(next);
        gx4000_reset(machine);
    }
    return status;
}

static uint8_t memory_read(const gx4000 *machine, uint16_t address)
{
    const gx4000_hardware *hw = &machine->hw;
    if (gx4000_asic_mapped(&hw->asic, address))
        return gx4000_asic_read(&hw->asic, address);
    const unsigned mapped_segment = (hw->asic.rmr2 >> 3) & 3;
    const unsigned lower_segment = mapped_segment == 3 ? 0 : mapped_segment;
    if (hw->lower_rom && (address >> 14) == lower_segment)
        return machine->cart->bank[hw->asic.rmr2 & 7][address & 0x3fff];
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
        hw->asic.ink[hw->pen] = legacy_ink[value & 31];
        break;
    case 2:
        if ((value & 0x20) != 0 && hw->asic.unlocked) {
            hw->asic.rmr2 = value & 31;
            break;
        }
        hw->video_mode = value & 3;
        hw->lower_rom = (value & 4) == 0;
        hw->upper_rom = (value & 8) == 0;
        if ((value & 0x10) != 0) {
            hw->asic.raster_pending = false;
            hw->irq_scanlines = 0;
        }
        break;
    }
}

static void psg_write(gx4000_psg *psg, unsigned reg, uint8_t value)
{
    psg->reg[reg] = value;
    if (reg == 13) {
        /* Shape writes restart the ramp and preserve the divider. */
        psg->envelope_step = 15;
        psg->envelope_attack = (value & 4) != 0 ? 15 : 0;
        psg->envelope_holding = false;
    }
    /* Both guest port writes and DMA list writes arrive here. */
    psg->mix_stale = true;
}

static void ppi_drive_psg(gx4000_hardware *hw)
{
    gx4000_ppi *ppi = &hw->ppi;
    gx4000_psg *psg = &hw->psg;
    const uint8_t value = (ppi->control & 0x10) != 0 ? 0xff : ppi->a;
    if (hw->io_counter != NULL) {
        const gx4000_io_counter_context context = {
            hw->ticks, (unsigned)hw->fetched, hw->crtc.line, hw->asic.rmr2
        };
        const unsigned kind = (ppi->control & 8) != 0 ? 4 : ppi->c >> 6;
        gx4000_io_counter_psg_drive(hw->io_counter, kind, &context);
        gx4000_io_counter_io_ring(hw->io_counter, GX4000_IO_RING_PSG_DRIVE,
                                  kind, value, &context);
        if (kind == 3) {
            /* Control bit 4 substitutes 0xFF, so key on the effective value. */
            gx4000_io_counter_ay(hw->io_counter, GX4000_IO_AY_SELECT,
                                 value & 15, &context);
            gx4000_io_counter_io_ring(hw->io_counter, GX4000_IO_RING_AY,
                                      value & 15, value, &context);
        } else if (kind == 2) {
            gx4000_io_counter_ay(hw->io_counter, GX4000_IO_AY_DATA,
                                 psg->selected, &context);
            gx4000_io_counter_io_ring(hw->io_counter, GX4000_IO_RING_AY,
                                      psg->selected, value, &context);
        }
    }
    if ((ppi->control & 8) != 0)
        return;
    switch (ppi->c >> 6) {
    case 2:
        psg_write(psg, psg->selected, value);
        break;
    case 3:
        psg->selected = value & 15;
        break;
    }
}

static void ppi_write(gx4000_hardware *hw, unsigned reg, uint8_t value)
{
    gx4000_ppi *ppi = &hw->ppi;
    /* Register 1 falls through to default and does nothing, but the access is
     * still counted; this is the only place the PPI write bucket moves. */
    if (hw->io_counter != NULL) {
        const gx4000_io_counter_context context = {
            hw->ticks, (unsigned)hw->fetched, hw->crtc.line, hw->asic.rmr2
        };
        gx4000_io_counter_ppi_write(hw->io_counter, reg, &context);
        gx4000_io_counter_io_ring(hw->io_counter, GX4000_IO_RING_PPI_WRITE,
                                  reg & 3, value, &context);
    }
    switch (reg) {
    case 0:
        ppi->a = value;
        break;
    case 2:
        ppi->c = value;
        break;
    case 3:
        if ((value & 0x80) != 0) {
            ppi->control = value;
        } else {
            const unsigned bit = 1u << ((value >> 1) & 7);
            if ((value & 1) != 0)
                ppi->c |= bit;
            else
                ppi->c &= (uint8_t)~bit;
        }
        break;
    default:
        return;
    }
    ppi_drive_psg(hw);
}

static uint8_t ppi_read(const gx4000_hardware *hw, unsigned reg)
{
    const gx4000_ppi *ppi = &hw->ppi;
    const gx4000_psg *psg = &hw->psg;
    if (reg == 2)
        return ppi->c;
    if (reg == 1)
        /* GX4000 port B is an input; bit 0 is the CRTC VSYNC level. The PPI
         * control direction bit does not gate it, so a title that clears it
         * still sees the retrace. */
        return hw->crtc.vsync ? 0xff : 0xfe;
    if (reg == 0) {
        if ((ppi->control & 0x10) == 0)
            return ppi->a;
        if ((ppi->control & 8) == 0 && (ppi->c >> 6) == 1) {
            if (psg->selected == 14 && (psg->reg[7] & 0x40) == 0) {
                switch (ppi->c & 15) {
                case 9: return (uint8_t)~hw->pad[0];
                case 6: return (uint8_t)~hw->pad[1];
                case 3: return hw->pause ? 0xf7 : 0xff;
                default: return 0xff;
                }
            }
            return psg->reg[psg->selected];
        }
    }
    return 0xff;
}

/* Type-3 (AMS40489) CRTC read mux. The low three bits of the selected
 * register choose one of eight sources, so every five-bit register number
 * aliases into this table: R4/R20 read R12, R0/R8 read R16, R2/R10 read
 * Status 1, R3/R11 read Status 2, R6/R14 read R14 and R7/R31 read R15.
 * ACCC 1.11 section 21.2.3 (p. 247) and Kevin Thacker's Plus notes agree.
 * R12 keeps all eight bits: bits 7-6 are display page bits on CRTC 3/4
 * (ACCC 1.11 section 20.5, p. 245). R14 is six-bit; R13, R15 and R17 are
 * eight-bit. R16/R17 are the light-pen latches and read zero because this
 * core models no light pen. Status 1 bit 6 is always 1; Status 2 bit 4 is
 * always 1 and bit 6 always 0 (ACCC 1.11 section 21.3.4); their dynamic bits
 * are not modelled in this slice. The 0xFF returned for other ports is a
 * current limitation, not hardware truth. R12 video paging, the Plus
 * floating-bus default and the BCxx/BDxx read side effect are out of scope.
 * Reference-derived, not measured on hardware. */
static uint8_t crtc_read(const gx4000_hardware *hw)
{
    const gx4000_crtc *crtc = &hw->crtc;
    switch (crtc->select & 7) {
    case 0: return 0;                    /* R16 light pen high */
    case 1: return 0;                    /* R17 light pen low */
    case 2: return 0x40;                 /* R10 Status 1: bit 6 always 1 */
    case 3: return 0x10;                 /* R11 Status 2: bit 4 always 1 */
    case 4: return crtc->reg[12];        /* R12 display start high, page bits kept */
    case 5: return crtc->reg[13];        /* R13 display start low */
    case 6: return crtc->reg[14] & 0x3f; /* R14 cursor high, bits 7-6 read 0 */
    default: return crtc->reg[15];       /* R15 cursor low */
    }
}

static uint8_t port_read(const gx4000_hardware *hw, uint16_t port)
{
    /* Decode first so the counter and the ordered ring see the returned byte.
     * Bit 11 clear hands the access to the PPI, so a CRTC read is recorded only
     * when the PPI branch does not win. */
    unsigned ppi_reg = 0;
    unsigned crtc_source = 0;
    bool is_ppi = false;
    bool is_crtc = false;
    uint8_t data;
    if ((port & 0x0800) == 0) {
        ppi_reg = (port >> 8) & 3;
        data = ppi_read(hw, ppi_reg);
        is_ppi = true;
    } else if ((port & 0x4000) == 0) {
        const unsigned r1r0 = (port >> 8) & 3;
        if (r1r0 == 2 || r1r0 == 3) { /* &BExx and &BFxx both read select */
            crtc_source = hw->crtc.select & 7;
            data = crtc_read(hw);
            is_crtc = true;
        } else {
            data = 0xff;
        }
    } else {
        data = 0xff;
    }

    gx4000_io_counter *counter = hw->io_counter;
    if (counter != NULL) {
        const gx4000_io_counter_context context = {
            hw->ticks, (unsigned)hw->fetched, hw->crtc.line, hw->asic.rmr2
        };
        gx4000_io_counter_port_read(counter, port, &context);
        gx4000_io_counter_io_ring(counter, GX4000_IO_RING_PORT_READ, port, data,
                                  &context);
        if (is_ppi) {
            gx4000_io_counter_ppi_read(counter, ppi_reg, &context);
            gx4000_io_counter_io_ring(counter, GX4000_IO_RING_PPI_READ,
                                      ppi_reg & 3, data, &context);
        } else if (is_crtc) {
            gx4000_io_counter_crtc_read(counter, crtc_source, &context);
            gx4000_io_counter_io_ring(counter, GX4000_IO_RING_CRTC_READ,
                                      crtc_source, data, &context);
        }
    }
    return data;
}

static void port_write(gx4000_hardware *hw, uint16_t port, uint8_t value)
{
    gx4000_io_counter *counter = hw->io_counter;
    if (counter != NULL) {
        const gx4000_io_counter_context context = {
            hw->ticks, (unsigned)hw->fetched, hw->crtc.line, hw->asic.rmr2
        };
        gx4000_io_counter_port_write(counter, port, &context);
        gx4000_io_counter_io_ring(counter, GX4000_IO_RING_PORT_WRITE, port,
                                  value, &context);
        if ((port & 0xc000) == 0x4000) {
            gx4000_io_counter_gate_array(counter, value, &context);
            gx4000_io_counter_io_ring(counter, GX4000_IO_RING_GATE_ARRAY,
                                      value >> 6, value, &context);
        }
        if ((port & 0x2000) == 0) {
            gx4000_io_counter_upper_bank(counter, &context);
            gx4000_io_counter_io_ring(counter, GX4000_IO_RING_UPPER_BANK, 0,
                                      value, &context);
        }
    }
    if ((port & 0xc000) == 0x4000)
        gate_array_write(hw, value);
    if ((port & 0x2000) == 0)
        hw->upper_bank = value >= 128 ? value & 31 : 1;
    if ((port & 0x0800) == 0)
        ppi_write(hw, (port >> 8) & 3, value);
    /* The CRTC side is recorded after ppi_write: the machine executes the PPI
     * write first, and a port that decodes to both devices (bits 11 and 14
     * clear) must not show the CRTC entry before the PPI entry in the ordered
     * ring. */
    if (counter != NULL && (port & 0x4000) == 0) {
        const gx4000_io_counter_context context = {
            hw->ticks, (unsigned)hw->fetched, hw->crtc.line, hw->asic.rmr2
        };
        const unsigned r1r0 = (port >> 8) & 3;
        if (r1r0 == 0) {
            gx4000_io_counter_crtc_select(counter, value, &context);
            gx4000_io_counter_io_ring(counter, GX4000_IO_RING_CRTC_SELECT,
                                      value & 31, value, &context);
        } else if (r1r0 == 1) {
            gx4000_io_counter_crtc_write(counter, hw->crtc.select, value,
                                         &context);
            gx4000_io_counter_io_ring(counter, GX4000_IO_RING_CRTC_WRITE,
                                      hw->crtc.select & 31, value, &context);
        }
    }
    if ((port & 0x4000) != 0)
        return;

    gx4000_crtc *crtc = &hw->crtc;
    switch ((port >> 8) & 3) {
    case 0:
        gx4000_asic_crtc_select(&hw->asic, value);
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

/* Soft scroll (6804h). The Arnold V specification 1.4 has bits 0-3 move the
 * screen right, bits 4-6 add to the scan line address and bit 7 extend the
 * border. The five points below go further than it does. None was measured on
 * hardware; the emulators named were read as source, not run.
 * 1. Write timing is an inference, the specification being silent. Bits 4-6
 *    act from the next character drawn, as CPCEC, MAME, Caprice32 and Arnold
 *    have it. Bits 0-3 are latched once per scan line, as CPCEC and MAME do
 *    and Caprice32 does not. Bit 7 is sampled at column 0 of each line, so a
 *    write during a line shows from the next one; CPCEC samples it at the end
 *    of the line instead.
 * 2. Vertical carry: with R9 = 7, a sum past raster 7 reads the next character
 *    row. CPCEC, MAME, Caprice32 and Arnold agree. With R9 other than 7 they
 *    differ, and carrying above R9 while keeping the low three raster bits is
 *    an inference. At most one row is carried, even where the sum spans two
 *    or more short characters.
 * 3. Left edge with bit 7 clear: border ink is an inference. The specification
 *    says the shifted-in data is random; CPCEC and MAME draw border ink and
 *    Caprice32 differs.
 * 4. Split: comparing the unscrolled line is documented in Kevin Thacker's
 *    Plus hardware notes, and the specification has scrolling act on the whole
 *    screen. How the vertical carry meets the split address is unresolved.
 *    With the split on raster 7 - v to 6, v being bits 4-6, CPCEC draws the
 *    lower area one character row behind MAME and Caprice32, followed here.
 * 5. Relock: the latched register keeps acting after the guest relocks the
 *    ASIC. A partial MAME reading supports this, the specification question is
 *    open and it is unmeasured.
 * Bit 7 covering sprites follows the specification's priority order, border
 * above sprites; MAME draws sprites over it. */
static void draw_character(gx4000_hardware *hw, unsigned character_height)
{
    gx4000_crtc *crtc = &hw->crtc;
    const unsigned column = crtc->column;
    const unsigned line = crtc->line;
    const unsigned row = line / character_height;
    const bool visible = column < crtc->reg[1] && row < (crtc->reg[6] & 127);
    unsigned ma = crtc->start + (row - crtc->start_row) * crtc->reg[1] + column;
    /* The vertical offset raises only the fetch address. The window, the row
     * count and the split compare stay on the CRTC's own line. */
    const unsigned raster = line % character_height + ((hw->asic.sscr >> 4) & 7);
    if (raster >= character_height)
        ma += crtc->reg[1];
    const uint16_t address = screen_address(ma, raster);
    uint8_t pens[16];
    if (column == 0) {
        crtc->hscroll = hw->asic.sscr & 15;
        memset(crtc->carry, 16, sizeof(crtc->carry));
    }
    if (visible) {
        uint8_t fetched[16];
        for (unsigned dot = 0; dot < 16; ++dot)
            fetched[dot] = pixel_pen(hw->video_mode, hw->ram[address + dot / 8], dot % 8);
        /* Shift the playfield right before the sprites are drawn over it. */
        const unsigned shift = crtc->hscroll;
        memcpy(pens, crtc->carry + 16 - shift, shift);
        memcpy(pens + shift, fetched, 16 - shift);
        memcpy(crtc->carry, fetched, sizeof(fetched));
        gx4000_asic_overlay(&hw->asic, column * 16, line, pens);
    } else {
        memset(pens, 16, sizeof(pens));
    }
    /* Bit 7 widens the border over the first character, sprites included. */
    if (column == 0 && (hw->asic.sscr & 0x80) != 0)
        memset(pens, 16, sizeof(pens));
    /* The work above follows the CRTC; only the write depends on the beam. */
    if (!crtc->retraced || crtc->beam_character < MONITOR_FIRST_CHARACTER ||
        crtc->beam_character - MONITOR_FIRST_CHARACTER >= GX4000_VIDEO_WIDTH / 16 ||
        crtc->beam_row < MONITOR_FIRST_ROW ||
        crtc->beam_row - MONITOR_FIRST_ROW >= GX4000_VIDEO_HEIGHT)
        return;
    uint8_t *dst = crtc->pixels[crtc->front ^ 1u] +
                   (crtc->beam_row - MONITOR_FIRST_ROW) * GX4000_RGB_STRIDE +
                   (crtc->beam_character - MONITOR_FIRST_CHARACTER) * 16 * 3;
    for (unsigned dot = 0; dot < 16; ++dot) {
        const uint16_t rgb = hw->asic.ink[pens[dot]];
        *dst++ = (uint8_t)(((rgb >> 4) & 15) * 17);
        *dst++ = (uint8_t)((rgb >> 8) * 17);
        *dst++ = (uint8_t)((rgb & 15) * 17);
    }
}

static void raise_raster_irq(gx4000_hardware *hw)
{
    const gx4000_crtc *crtc = &hw->crtc;
    if (!hw->asic.raster_pending) {
        hw->asic.raster_pending = true;
        hw->raster_irq = (gx4000_raster_irq){
            crtc->frame_start, hw->ticks, 0, crtc->line, crtc->column
        };
    }
}

static void clock_irq_divider(gx4000_hardware *hw)
{
    ++hw->irq_scanlines;
    bool due = hw->irq_scanlines == 52;
    if (hw->irq_vsync_delay != 0 && --hw->irq_vsync_delay == 0) {
        due |= hw->irq_scanlines >= 32;
        hw->irq_scanlines = 0;
    } else if (due) {
        hw->irq_scanlines = 0;
    }
    if (due && hw->asic.pri == 0)
        raise_raster_irq(hw);
}

/* Start a new picture with the beam on the given row, publishing the last one. */
static void retrace(gx4000_hardware *hw, unsigned row)
{
    gx4000_crtc *crtc = &hw->crtc;
    crtc->retraced = true;
    crtc->beam_row = row;
    crtc->retrace_tick = hw->ticks;
    if (crtc->armed) {
        crtc->front ^= 1;
        ++crtc->frame_number;
    }
    memset(crtc->pixels[crtc->front ^ 1u], 0, GX4000_FRAME_BYTES);
}

/* Called as each CRTC line starts. The VSYNC pulse follows ACCC 1.11 sections
 * 14.2, 16.3 and 16.4.4 for CRTC types 3 and 4: it starts as line R7 * (R9 + 1)
 * starts; R7 and R9 writes and the CRTC frame wrap then leave it alone; it ends
 * when a 4-bit count of its lines matches R3 bits 4-7, read live, so 0 means 16
 * and a width already passed wraps the count. This is documented CRTC
 * behaviour, not measured on hardware by this project. Returns true only on a
 * 0 -> 1 edge, which is what the raster interrupt counter resynchronises to: a
 * pulse that ends and restarts on the same line still restarts its state, but
 * it no longer re-arms the 52-line divider. The rising-edge-only resync is
 * reference-derived (MAME and CPCEC restart the pulse but resync the gate array
 * only on a level edge), not measured on hardware. ACCC 1.11 section 27.2 could
 * be read as re-arming on the internal restart, but no reference implements
 * that and the 26-line processing window makes it unlikely for a same-line
 * width of at most 16. On the 0.14.0 source the same-line moved=32/r3=0x0E case
 * raised its first raster interrupt at 309 instead of 293, and the width-8
 * moved=31/r3=0x8E case at 301 instead of 293. */
static bool clock_vsync_pulse(gx4000_crtc *crtc, unsigned character_height)
{
    const bool was_high = crtc->vsync;
    if (crtc->vsync) {
        crtc->vsync_count = (crtc->vsync_count + 1) & 15;
        if (crtc->vsync_count == crtc->reg[3] >> 4)
            crtc->vsync = false;
    }
    if (!crtc->vsync && crtc->line == (crtc->reg[7] & 127) * character_height) {
        crtc->vsync = true;
        crtc->vsync_count = 0;
        return !was_high;
    }
    return false;
}

/* Called as each CRTC line starts. */
static void clock_vsync_line(gx4000_hardware *hw)
{
    gx4000_crtc *crtc = &hw->crtc;
    if (!crtc->vsync) {
        crtc->vsync_lines = 0;
        return;
    }
    if (crtc->vsync_lines == 0)
        crtc->vsync_rows = 0;
    if (crtc->vsync_lines >= MONITOR_VSYNC_STUCK)
        return;
    /* With no picture published yet there is no interval to measure. */
    if (++crtc->vsync_lines == MONITOR_VSYNC_LINES &&
        (crtc->frame_number == 0 ||
         hw->ticks - crtc->retrace_tick >= MONITOR_MIN_PERIODS * 256))
        retrace(hw, crtc->vsync_rows);
}

static void clock_crtc(gx4000_hardware *hw)
{
    gx4000_crtc *crtc = &hw->crtc;
    const unsigned character_height = (crtc->reg[9] & 31) + 1;
    const unsigned frame_height = ((crtc->reg[4] & 127) + 1) * character_height +
                                  (crtc->reg[5] & 31);
    if (crtc->reg[1] != 0 && (crtc->reg[6] & 127) != 0)
        crtc->armed = true;
    draw_character(hw, character_height);
    if (crtc->beam_character < MONITOR_LIMIT)
        ++crtc->beam_character;
    ++crtc->column;
    if (crtc->column == crtc->reg[1] && hw->asic.unlocked && hw->asic.split_line != 0) {
        const unsigned row = crtc->line / character_height;
        const unsigned raster = crtc->line % character_height;
        const unsigned compare_line = ((row & 31) << 3) | (raster & 7);
        if (compare_line == hw->asic.split_line) {
            /* Latch SSA at the end of displayed characters. It takes effect
             * on the next line without resetting the CRTC raster counter. */
            crtc->next_split_address = hw->asic.split_address;
            crtc->split_pending = true;
        }
    }
    if (crtc->column > crtc->reg[0]) {
        crtc->column = 0;
        if (++crtc->line >= frame_height) {
            crtc->line = 0;
            crtc->frame_start = hw->ticks;
            crtc->start = ((crtc->reg[12] & 63) << 8) | crtc->reg[13];
            crtc->start_row = 0;
            crtc->split_pending = false;
        } else if (crtc->split_pending) {
            crtc->start = crtc->next_split_address;
            crtc->start_row = crtc->line / character_height;
            crtc->split_pending = false;
        }
        if (clock_vsync_pulse(crtc, character_height))
            hw->irq_vsync_delay = 2;
        clock_vsync_line(hw);
    }
    /* Forced after acceptance, so a VSYNC on the same tick wins. */
    if (hw->ticks - crtc->retrace_tick >= MONITOR_FORCE_PERIODS * 256)
        retrace(hw, 0);
    if (crtc->hsync_remaining != 0 && --crtc->hsync_remaining == 0)
        clock_irq_divider(hw);
    /* The clock runs a channel exactly when dma_delay is 1 before the call;
     * most calls only decrement the delay. */
    const bool dma_slot = hw->asic.dma_delay == 1;
    uint16_t load;
    const bool dma_loaded = gx4000_asic_dma_clock(&hw->asic, hw->ram, &load);
    if (dma_loaded)
        psg_write(&hw->psg, load >> 8, (uint8_t)load);
    if (hw->io_counter != NULL) {
        const gx4000_io_counter_context context = {
            hw->ticks, (unsigned)hw->fetched, hw->crtc.line, hw->asic.rmr2
        };
        if (dma_slot) {
            gx4000_io_counter_dma(hw->io_counter, GX4000_DMA_SLOT, &context);
            gx4000_io_counter_io_ring(hw->io_counter, GX4000_IO_RING_DMA,
                                      GX4000_DMA_SLOT, 0, &context);
        }
        if (dma_loaded) {
            gx4000_io_counter_dma(hw->io_counter, GX4000_DMA_LOAD, &context);
            gx4000_io_counter_io_ring(hw->io_counter, GX4000_IO_RING_DMA,
                                      GX4000_DMA_LOAD, (uint8_t)load, &context);
        }
    }
    if (crtc->hsync_remaining == 0 && crtc->column == crtc->reg[2]) {
        const unsigned width = crtc->reg[3] & 15;
        crtc->hsync_remaining = width == 0 ? 16 : width;
        crtc->beam_character = 0;
        ++crtc->beam_row;
        ++crtc->vsync_rows;
        gx4000_asic_dma_hsync(&hw->asic);
        if (hw->io_counter != NULL) {
            const gx4000_io_counter_context context = {
                hw->ticks, (unsigned)hw->fetched, hw->crtc.line, hw->asic.rmr2
            };
            gx4000_io_counter_dma(hw->io_counter, GX4000_DMA_LINE, &context);
            gx4000_io_counter_io_ring(hw->io_counter, GX4000_IO_RING_DMA,
                                      GX4000_DMA_LINE, 0, &context);
            if (hw->asic.dma_pending != 0) {
                gx4000_io_counter_dma(hw->io_counter, GX4000_DMA_ACTIVE_LINE,
                                      &context);
                gx4000_io_counter_io_ring(hw->io_counter, GX4000_IO_RING_DMA,
                                          GX4000_DMA_ACTIVE_LINE, 0, &context);
            }
        }
        if (hw->asic.pri != 0 && crtc->line == hw->asic.pri)
            raise_raster_irq(hw);
    }
}

static void clock_cpu(gx4000 *machine)
{
    gx4000_hardware *hw = &machine->hw;
    /* Both bits persist in hw->pins, so clear them before driving them. */
    uint64_t pins = hw->pins & ~(Z80_INT | Z80_WAIT);
    const bool wait = (hw->ticks & 3) != GX4000_WAIT_PHASE;
    if (wait)
        pins |= Z80_WAIT;
    if (hw->asic.raster_pending || hw->asic.dma_irq != 0)
        pins |= Z80_INT;
    if (hw->fetch_pending && (pins & Z80_WAIT) == 0) {
        hw->fetch_pending = false;
        hw->released = hw->pending;
        hw->released.tick = hw->ticks;
        if (hw->fetched < GX4000_TRACE_LENGTH)
            hw->trace[hw->fetched++] = hw->released;
        /* The diagnostic ring is separate from the saved-state trace. */
        if (hw->io_counter != NULL) {
            const gx4000_io_counter_context context = {
                hw->ticks, (unsigned)hw->fetched, hw->crtc.line, hw->asic.rmr2
            };
            gx4000_io_counter_fetch_ring(hw->io_counter, &hw->released,
                                         &context);
        }
    }
    pins = z80_tick(&hw->cpu, pins);
    /* Reads and writes take effect on the tick that requests them, which can be
     * before WAIT releases. Where hardware places the access within a stretched
     * cycle is unverified and can move a mid-line change by one character. */
    const uint16_t address = Z80_GET_ADDR(pins);

    if ((pins & (Z80_MREQ | Z80_RD)) == (Z80_MREQ | Z80_RD)) {
        const uint8_t data = memory_read(machine, address);
        Z80_SET_DATA(pins, data);
        /* An M1 fetch also returns ASIC data; only a real data read counts. */
        if (hw->io_counter != NULL && (pins & Z80_M1) == 0 &&
            gx4000_asic_mapped(&hw->asic, address)) {
            const gx4000_io_counter_context context = {
                hw->ticks, (unsigned)hw->fetched, hw->crtc.line, hw->asic.rmr2
            };
            gx4000_io_counter_asic_read(hw->io_counter, address, &context);
            gx4000_io_counter_io_ring(hw->io_counter, GX4000_IO_RING_ASIC_READ,
                                      address, data, &context);
        }
        if ((pins & Z80_M1) != 0) {
            hw->pending = (gx4000_fetch){0, address, data};
            hw->fetch_pending = true;
        }
    } else if ((pins & (Z80_MREQ | Z80_WR)) == (Z80_MREQ | Z80_WR)) {
        const uint8_t data = Z80_GET_DATA(pins);
        if (gx4000_asic_mapped(&hw->asic, address)) {
            if (hw->io_counter != NULL) {
                const gx4000_io_counter_context context = {
                    hw->ticks, (unsigned)hw->fetched, hw->crtc.line,
                    hw->asic.rmr2
                };
                gx4000_io_counter_asic_write(hw->io_counter, address,
                                             &context);
                gx4000_io_counter_io_ring(hw->io_counter,
                                          GX4000_IO_RING_ASIC_WRITE, address,
                                          data, &context);
            }
            gx4000_asic_write(&hw->asic, address, data);
        } else {
            hw->ram[address] = data;
        }
    } else if ((pins & (Z80_IORQ | Z80_M1)) == (Z80_IORQ | Z80_M1)) {
        bool raster;
        const uint8_t vector = gx4000_asic_acknowledge(&hw->asic, &raster);
        Z80_SET_DATA(pins, vector);
        /* A DMA acknowledge leaves the raster line counter alone. */
        if (raster) {
            hw->irq_scanlines &= 31;
            hw->raster_irq.acknowledged = hw->ticks;
        }
    } else if ((pins & (Z80_IORQ | Z80_WR)) == (Z80_IORQ | Z80_WR)) {
        port_write(hw, address, Z80_GET_DATA(pins));
    } else if ((pins & (Z80_IORQ | Z80_RD)) == (Z80_IORQ | Z80_RD)) {
        const uint8_t data = port_read(hw, address);
        Z80_SET_DATA(pins, data);
    } else if ((pins & Z80_IORQ) != 0) {
        Z80_SET_DATA(pins, 0xff);
    }

    hw->pins = pins;
}

static void clock_psg_envelope(gx4000_psg *psg)
{
    const uint32_t period = psg->reg[11] | ((uint32_t)psg->reg[12] << 8);
    /* The AY takes two PSG events per period unit. Zero steps every event. */
    if (psg->envelope_holding || ++psg->envelope_counter < 2 * period)
        return;
    psg->envelope_counter = 0;
    if (psg->envelope_step != 0) {
        --psg->envelope_step;
        return;
    }

    const uint8_t shape = psg->reg[13];
    if ((shape & 8) == 0) {
        /* Without Continue, both attack directions end at zero. */
        psg->envelope_attack = 0;
        psg->envelope_holding = true;
        return;
    }
    if ((shape & 2) != 0)
        psg->envelope_attack ^= 15;
    psg->envelope_holding = (shape & 1) != 0;
    if (!psg->envelope_holding)
        psg->envelope_step = 15;
}

static void clock_psg(gx4000_psg *psg)
{
    for (unsigned channel = 0; channel < 3; ++channel) {
        const unsigned period = psg->reg[channel * 2] |
                                ((psg->reg[channel * 2 + 1] & 15) << 8);
        if (++psg->tone_counter[channel] >= (period == 0 ? 1 : period)) {
            psg->tone_counter[channel] = 0;
            psg->tone_high[channel] = !psg->tone_high[channel];
        }
    }

    const unsigned noise_period = psg->reg[6] & 31;
    if (++psg->noise_counter >= noise_period) {
        psg->noise_counter = 0;
        psg->noise_prescale = !psg->noise_prescale;
        if (!psg->noise_prescale) {
            const uint32_t noise = psg->noise_lfsr;
            const uint32_t feedback = (noise ^ (noise >> 3)) & 1;
            psg->noise_lfsr = (noise >> 1) | (feedback << 16);
        }
    }
    clock_psg_envelope(psg);
    psg->mix_stale = true;
}

static int16_t psg_sample(const gx4000_psg *psg)
{
    static const int16_t level[16] = {
        0, 24, 36, 53, 77, 112, 164, 240,
        350, 510, 745, 1088, 1587, 2316, 3379, 4930
    };
    const unsigned envelope = psg->envelope_step ^ psg->envelope_attack;
    const bool noise_high = (psg->noise_lfsr & 1) != 0;
    int mix = 0;
    for (unsigned channel = 0; channel < 3; ++channel) {
        const unsigned volume = psg->reg[8 + channel];
        const int amplitude = level[(volume & 16) != 0 ? envelope : volume & 15];
        /* Each disabled mixer input is held high. Keep the signed PCM range. */
        const bool tone = psg->tone_high[channel] || (psg->reg[7] & (1u << channel)) != 0;
        const bool noise = noise_high || (psg->reg[7] & (8u << channel)) != 0;
        mix += tone && noise ? amplitude : -amplitude;
    }
    return (int16_t)mix;
}

/* Round half away from zero. The divisor is the actual tick count of the
 * interval and is never a constant; ties go away from zero. The unsigned
 * magnitude keeps the most negative sum from overflowing on negation. */
static int16_t psg_average(int32_t sum, uint32_t ticks)
{
    const uint32_t magnitude = (uint32_t)(sum < 0 ? -(int64_t)sum : sum);
    const int32_t mean = (int32_t)((2u * magnitude + ticks) / (2u * ticks));
    return (int16_t)(sum < 0 ? -mean : mean);
}

static void advance(gx4000 *machine, uint32_t ticks, int16_t *pcm)
{
    gx4000_hardware *hw = &machine->hw;
    for (uint32_t i = 0; i < ticks; ++i) {
        clock_cpu(machine);
        ++hw->ticks;
        if ((hw->ticks & 3) == 0)
            clock_crtc(hw);
        /* Check the 1 MHz PSG dividers every eight input clocks. */
        if ((hw->ticks & 31) == 0)
            clock_psg(&hw->psg);
        /* Interval rule: sample k covers the ticks after the previous sample's
         * last tick up to and including its own last tick, the first sample
         * starting at tick 1; tick t counts the mix as it stands once tick t's
         * CPU, CRTC, DMA and PSG clocks have run, which is the state the
         * point-sampled output read at the end of tick t; a change that takes
         * effect in the first tick of the next interval therefore lands in the
         * next interval. */
        if (hw->psg.mix_stale) {
            hw->psg.mix = psg_sample(&hw->psg);
            hw->psg.mix_stale = false;
        }
        hw->psg.mix_sum += hw->psg.mix;
        ++hw->psg.interval_ticks;
        hw->psg.sample_phase += GX4000_AUDIO_RATE;
        if (hw->psg.sample_phase >= GX4000_TICK_RATE) {
            const int16_t sample =
                psg_average(hw->psg.mix_sum, hw->psg.interval_ticks);
            hw->psg.sample_phase -= GX4000_TICK_RATE;
            hw->psg.mix_sum = 0;
            hw->psg.interval_ticks = 0;
            if (pcm != NULL)
                *pcm++ = sample;
        }
    }
}

bool gx4000_advance(gx4000 *machine, uint32_t ticks)
{
    if (machine->cart == NULL)
        return false;
    advance(machine, ticks, NULL);
    return true;
}

void gx4000_set_pad(gx4000 *machine, uint8_t buttons)
{
    machine->hw.pad[0] = buttons & 0x3f;
}

void gx4000_set_input(gx4000 *machine, uint8_t pad1, uint8_t pad2, bool pause)
{
    gx4000_set_pad(machine, pad1);
    machine->hw.pad[1] = pad2 & 0x3f;
    machine->hw.pause = pause;
}

bool gx4000_advance_audio(gx4000 *machine, uint32_t ticks, int16_t *pcm,
                          size_t capacity, size_t *written)
{
    const uint64_t needed = (machine->hw.psg.sample_phase +
                            (uint64_t)ticks * GX4000_AUDIO_RATE) / GX4000_TICK_RATE;
    if (machine->cart == NULL || written == NULL ||
        needed > capacity || (needed != 0 && pcm == NULL))
        return false;
    advance(machine, ticks, pcm);
    *written = (size_t)needed;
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

bool gx4000_diagnostic_io_counter_enable(gx4000 *machine)
{
    gx4000_io_counter *counter = machine->hw.io_counter;
    if (counter == NULL) {
        counter = calloc(1, sizeof(*counter));
        if (counter == NULL)
            return false;
        machine->hw.io_counter = counter;
    } else {
        memset(counter, 0, sizeof(*counter));
    }
    return true;
}

void gx4000_diagnostic_io_counter_disable(gx4000 *machine)
{
    free(machine->hw.io_counter);
    machine->hw.io_counter = NULL;
}

void gx4000_diagnostic_io_counter_reset(gx4000 *machine)
{
    if (machine->hw.io_counter != NULL)
        memset(machine->hw.io_counter, 0, sizeof(*machine->hw.io_counter));
}

void gx4000_diagnostic_io_counter_report(const gx4000 *machine,
                                         gx4000_io_counter_emit emit,
                                         void *context)
{
    if (machine->hw.io_counter == NULL) {
        emit(context, "IO-COUNTER format=1 enabled=0");
        return;
    }
    gx4000_io_counter_report(machine->hw.io_counter, machine->hw.ticks, emit,
                             context);
}

void gx4000_diagnostic_io_counter_ring_report(const gx4000 *machine,
                                              gx4000_io_counter_emit emit,
                                              void *context)
{
    if (machine->hw.io_counter == NULL)
        return;
    gx4000_io_counter_ring_report(machine->hw.io_counter, emit, context);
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

gx4000_fetch gx4000_diagnostic_fetch(const gx4000 *machine)
{
    return machine->hw.released;
}

gx4000_raster_irq gx4000_diagnostic_irq(const gx4000 *machine)
{
    return machine->hw.raster_irq;
}

unsigned gx4000_diagnostic_character(const gx4000 *machine)
{
    return machine->hw.crtc.column;
}

bool gx4000_diagnostic_asic_unlocked(const gx4000 *machine)
{
    return machine->hw.asic.unlocked;
}

uint8_t gx4000_diagnostic_ay_volume_a(const gx4000 *machine)
{
    return machine->hw.psg.reg[8];
}

uint8_t gx4000_diagnostic_ay_register(const gx4000 *machine, unsigned reg)
{
    return reg < 16 ? machine->hw.psg.reg[reg] : 0;
}

void gx4000_diagnostic_interval(const gx4000 *machine, int32_t *sum, uint32_t *ticks)
{
    *sum = machine->hw.psg.mix_sum;
    *ticks = machine->hw.psg.interval_ticks;
}

gx4000_diagnostic_state gx4000_diagnostic_snapshot(const gx4000 *machine)
{
    const gx4000_hardware *hw = &machine->hw;
    gx4000_diagnostic_state state = {0};
    state.tick = hw->ticks;
    state.frame_number = hw->crtc.frame_number;
    state.line = hw->crtc.line;
    state.column = hw->crtc.column;
    state.crtc_select = hw->crtc.select;
    state.vsync = hw->crtc.vsync;
    state.armed = hw->crtc.armed;
    memcpy(state.crtc_reg, hw->crtc.reg, sizeof(state.crtc_reg));
    state.ppi_a = hw->ppi.a;
    state.ppi_c = hw->ppi.c;
    state.ppi_control = hw->ppi.control;
    memcpy(state.ink, hw->asic.ink, sizeof(state.ink));
    state.asic_unlocked = hw->asic.unlocked;
    state.asic_rmr2 = hw->asic.rmr2;
    state.asic_ivr = hw->asic.ivr;
    state.asic_pri = hw->asic.pri;
    state.asic_split_line = hw->asic.split_line;
    state.asic_split_address = hw->asic.split_address;
    return state;
}

unsigned gx4000_diagnostic_loop_period(const gx4000 *machine)
{
    const gx4000_io_counter *counter = machine->hw.io_counter;
    if (counter == NULL)
        return 0;
    const gx4000_pc_ring *ring = &counter->pc_ring;
    static const unsigned periods[] = {1, 2, 4, 8, 16};
    for (size_t k = 0; k < sizeof(periods) / sizeof(periods[0]); ++k) {
        const unsigned period = periods[k];
        if (ring->count < 2 * period)
            continue;
        bool match = true;
        for (unsigned i = 1; i <= period && match; ++i) {
            const unsigned newer = (ring->next + GX4000_DIAGNOSTIC_PC_RING - i) %
                                   GX4000_DIAGNOSTIC_PC_RING;
            const unsigned older =
                (ring->next + GX4000_DIAGNOSTIC_PC_RING - i - period) %
                GX4000_DIAGNOSTIC_PC_RING;
            if (ring->entry[newer].address != ring->entry[older].address)
                match = false;
        }
        if (match)
            return period;
    }
    return 0;
}
