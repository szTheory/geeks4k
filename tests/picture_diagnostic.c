/* Picture placement, border, sprite clipping, frame cadence, arming and replay
 * cases. Each expected value follows from PIC-01 to PIC-06 or HOST-02 by the
 * derivation beside it. */
#include "diagnostic.h"
#include "fixture.h"

#include <string.h>

enum {
    PERIOD_TICKS = 256,
    FORCED_TICKS = 352 * PERIOD_TICKS,
    FRAME_DEADLINE = 16 * FORCED_TICKS,
    STAGE = 0x3000,
    REPLAY_FRAMES = 8,
    TALL_LINES = 232
};

typedef struct {
    uint8_t r0, r1, r2, r3, r4, r5, r6, r7, r9;
} timing;

/* 64 characters by 312 lines, 40 by 25 characters displayed, HSYNC at
 * character 46 and 8 lines of VSYNC from line 240. */
static const timing standard = {63, 40, 46, 0x8e, 38, 0, 25, 30, 7};

/* Canvas x in [x0, x1) and y in [y0, y1). */
typedef struct {
    unsigned x0, x1, y0, y1;
} rectangle;

typedef struct {
    uint8_t r, g, b;
} colour;

static const colour red = {255, 0, 0}, blue = {0, 0, 255}, green = {0, 255, 0},
                    black = {0, 0, 0};

/* DI, mode 2, pen 0 bright red and border bright blue. Screen RAM is zero, so
 * the whole display area is pen 0. */
static void picture_start(fixture *code)
{
    const uint8_t di = 0xf3;
    append(code, &di, 1);
    out_byte(code, 0x7f, 0x82);
    out_byte(code, 0x7f, 0x00);
    out_byte(code, 0x7f, 0x4c);
    out_byte(code, 0x7f, 0x10);
    out_byte(code, 0x7f, 0x55);
}

static void picture_timing(fixture *code, const timing *t)
{
    crtc_write(code, 0, t->r0);
    crtc_write(code, 2, t->r2);
    crtc_write(code, 3, t->r3);
    crtc_write(code, 4, t->r4);
    crtc_write(code, 5, t->r5);
    crtc_write(code, 7, t->r7);
    crtc_write(code, 9, t->r9);
    crtc_write(code, 12, 0x30);
    crtc_write(code, 1, t->r1);
    crtc_write(code, 6, t->r6);
}

static fixture finish(fixture *code)
{
    const uint8_t halt = 0x76;
    append(code, &halt, 1);
    return wrap_cartridge(code, 0);
}

static fixture make_picture_cartridge(timing t)
{
    fixture code = {0};
    picture_start(&code);
    picture_timing(&code, &t);
    return finish(&code);
}

/* Pen 0 gets pen_code and the border pen 16 gets border_code, both legacy
 * gate-array ink writes: 0x40 selects the ink write and the low five bits are
 * the hardware ink code. */
static fixture make_legacy_ink_cartridge(uint8_t pen_code, uint8_t border_code)
{
    fixture code = {0};
    picture_start(&code);
    out_byte(&code, 0x7f, 0x00);               /* select pen 0 */
    out_byte(&code, 0x7f, 0x40 | pen_code);    /* ink for pen 0 */
    out_byte(&code, 0x7f, 0x10);               /* select border pen 16 */
    out_byte(&code, 0x7f, 0x40 | border_code); /* ink for border */
    picture_timing(&code, &standard);
    return finish(&code);
}

/* Unscaled sprites with every texel in pen 1 green. Each row of attributes is
 * X low, X high, Y low, Y high and the magnification byte. */
static fixture make_sprites(timing t, const uint8_t attributes[][5], unsigned count)
{
    fixture code = {0};
    picture_start(&code);
    map_asic(&code);
    store_byte(&code, 0x6422, 0x00);
    store_byte(&code, 0x6423, 0x0f);
    for (unsigned texel = 0; texel < 256 * count; ++texel)
        store_byte(&code, (uint16_t)(0x4000 + texel), 1);
    for (unsigned sprite = 0; sprite < count; ++sprite)
        for (unsigned byte = 0; byte < 5; ++byte)
            store_byte(&code, (uint16_t)(0x6000 + 8 * sprite + byte),
                       attributes[sprite][byte]);
    picture_timing(&code, &t);
    return finish(&code);
}

/* The standard picture with two sprites that each hang over a display edge.
 * Sprite 0 is at (632, 192) and sprite 1 at (-8, 100). */
static fixture make_sprite_cartridge(void)
{
    static const uint8_t attributes[2][5] = {
        {0x78, 0x02, 0xc0, 0x00, 0x05},
        {0xf8, 0x03, 0x64, 0x00, 0x05}
    };
    return make_sprites(standard, attributes, 2);
}

static bool is_colour(const gx4000_frame *frame, unsigned x, unsigned y, colour c)
{
    CHECK(x < frame->width && y < frame->height);
    const uint8_t *rgb = frame->rgb + y * frame->stride + x * 3;
    return rgb[0] == c.r && rgb[1] == c.g && rgb[2] == c.b;
}

static void expect_colour(const gx4000_frame *frame, unsigned x, unsigned y, colour c)
{
    expect_pixel(frame, x, y, c.r, c.g, c.b);
}

static bool inside(rectangle area, unsigned x, unsigned y)
{
    return x >= area.x0 && x < area.x1 && y >= area.y0 && y < area.y1;
}

/* Red in the display area and blue on the rest of the canvas. */
static void expect_rectangle(const gx4000_frame *frame, rectangle area)
{
    for (unsigned y = 0; y < frame->height; ++y)
        for (unsigned x = 0; x < frame->width; ++x)
            expect_colour(frame, x, y, inside(area, x, y) ? red : blue);
}

/* inside_colour in the display area and outside_colour on the rest of the
 * canvas. */
static void expect_rectangle_colours(const gx4000_frame *frame, rectangle area,
                                     colour inside_colour, colour outside_colour)
{
    for (unsigned y = 0; y < frame->height; ++y)
        for (unsigned x = 0; x < frame->width; ++x)
            expect_colour(frame, x, y,
                          inside(area, x, y) ? inside_colour : outside_colour);
}

static void expect_all(const gx4000_frame *frame, colour c)
{
    for (unsigned y = 0; y < frame->height; ++y)
        for (unsigned x = 0; x < frame->width; ++x)
            expect_colour(frame, x, y, c);
}

static unsigned count_colour(const gx4000_frame *frame, colour c)
{
    unsigned count = 0;
    for (unsigned y = 0; y < frame->height; ++y)
        for (unsigned x = 0; x < frame->width; ++x)
            count += is_colour(frame, x, y, c);
    return count;
}

/* Advance 4 ticks, one CRTC character, at a time until the numbered frame is
 * published and return the tick. */
static uint64_t wait_frame(gx4000 *machine, uint64_t number, gx4000_frame *frame)
{
    while (!gx4000_get_frame(machine, frame) || frame->number < number) {
        CHECK(gx4000_diagnostic_ticks(machine) < FRAME_DEADLINE);
        CHECK(gx4000_advance(machine, 4));
    }
    CHECK(frame->number == number);
    return gx4000_diagnostic_ticks(machine);
}

/* Placement, from PIC-02, with R0=63. V = R7 * (R9 + 1) is the line VSYNC
 * starts on and F the frame height in lines. The k-th HSYNC start after VSYNC
 * is on line V + k - 1 at column R2 and begins row k - 33. A CRTC column c
 * below R2 therefore lands at x = 16 * (c + 50 - R2) on row
 * y = ((L - V + F) mod F) - 33, where L is the CRTC line. A column c at or
 * past R2 lands at x = 16 * (c - R2 - 14) on the row one higher in number.
 * Only 0 <= x < 768 and 0 <= y < 272 is kept. */

/* Frame 2, the first one drawn wholly after a retrace. */
static void expect_picture(timing t, rectangle area)
{
    const fixture image = make_picture_cartridge(t);
    gx4000 *machine = boot(&image);
    gx4000_frame frame;
    wait_frame(machine, 2, &frame);
    expect_rectangle(&frame, area);
    gx4000_destroy(machine);
}

/* COLOR-01 to COLOR-03: exact RGB bytes for legacy gate-array inks over the
 * standard picture rectangle. A threshold check would pass on the old 0x8
 * table because 0x8 is also darker than 0xf; the half component must be
 * exactly 102, not 136. */
static void legacy_ink_test(void)
{
    static const struct {
        uint8_t pen, border;
        colour inside, outside;
    } cases[] = {
        {0x16, 0x0c, {0, 102, 0}, {255, 0, 0}},        /* half green / full red */
        {0x14, 0x04, {0, 0, 0}, {0, 0, 102}},          /* black / half blue */
        {0x00, 0x0b, {102, 102, 102}, {255, 255, 255}} /* half grey / full white */
    };
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        const fixture image = make_legacy_ink_cartridge(cases[i].pen, cases[i].border);
        gx4000 *machine = boot(&image);
        gx4000_frame frame;
        wait_frame(machine, 2, &frame);
        expect_rectangle_colours(&frame, (rectangle){64, 704, 39, 239},
                                 cases[i].inside, cases[i].outside);
        gx4000_destroy(machine);
    }
}

static void size_test(void)
{
    const fixture image = make_picture_cartridge(standard);
    gx4000 *machine = boot(&image);
    gx4000_frame frame;
    /* The first VSYNC is accepted as line 242 starts. Nothing was drawn before
     * it, so frame 1 is black although the border is blue. */
    const uint64_t first = wait_frame(machine, 1, &frame);
    expect_all(&frame, black);
    CHECK(first >= 242 * PERIOD_TICKS && first < 295 * PERIOD_TICKS);
    CHECK(frame.width == 768 && frame.height == 272 && frame.stride == 2304);
    /* 312 lines of 256 ticks later. */
    CHECK(wait_frame(machine, 2, &frame) - first == 312 * PERIOD_TICKS);
    gx4000_destroy(machine);
}

static void position_test(void)
{
    /* V = 240 and F = 312, so c < 46 lands at x = 16c + 64, y = L + 39.
     * Columns 0..39 and lines 0..199: x 64..703, rows 39..238. */
    expect_picture(standard, (rectangle){64, 704, 39, 239});

    /* R6 = 29 is 232 lines, L 0..231. R7 = 30: y = L + 39. R7 = 31 (V = 248):
     * y = L + 31. R7 = 32 (V = 256): y = L + 23. */
    timing t = standard;
    t.r6 = 29;
    expect_picture(t, (rectangle){64, 704, 39, 271});
    t.r7 = 31;
    expect_picture(t, (rectangle){64, 704, 31, 263});
    t.r7 = 32;
    expect_picture(t, (rectangle){64, 704, 23, 255});

    /* Columns 0..19 and lines 0..79. */
    t = standard;
    t.r1 = 20;
    t.r6 = 10;
    expect_picture(t, (rectangle){64, 384, 39, 119});

    /* x counts from the HSYNC start, so the width in R3 bits 0-3 does not move
     * the picture: 4 characters, and 0 for a width of 16. */
    static const uint8_t widths[] = {0x84, 0x80};
    for (unsigned i = 0; i < 2; ++i) {
        t = standard;
        t.r3 = widths[i];
        expect_picture(t, (rectangle){64, 704, 39, 239});
    }
}

static void clip_test(void)
{
    timing t = standard;
    /* R2 = 40: every column 0..39 is below R2, x = 16 * (c + 10). Columns 38
     * and 39 are past the right edge. */
    t.r2 = 40;
    expect_picture(t, (rectangle){160, 768, 39, 239});
    /* R2 = 50: x = 16c. */
    t.r2 = 50;
    expect_picture(t, (rectangle){0, 640, 39, 239});
    /* R2 = 54: x = 16 * (c - 4). Columns 0..3 are past the left edge and do
     * not come back on the right. */
    t.r2 = 54;
    expect_picture(t, (rectangle){0, 576, 39, 239});
    /* R2 = 2: columns 2..39 are at or past R2, x = 16 * (c - 16), so only
     * columns 16..39 are on the canvas. Their row advanced at the HSYNC on the
     * same line: y = L + 40, not L + 39. Columns 0 and 1 land past x = 768. */
    t.r2 = 2;
    expect_picture(t, (rectangle){0, 384, 40, 240});

    /* R7 = 25 (V = 200): y = L + 79, and rows from 272 on are clipped. */
    t = standard;
    t.r7 = 25;
    expect_picture(t, (rectangle){64, 704, 79, 272});
    /* R7 = 35 (V = 280): y = L - 1, and line 0 is above the canvas. */
    t.r7 = 35;
    expect_picture(t, (rectangle){64, 704, 0, 199});
}

/* PIC-06: a sprite stays clipped to the 640x200 display area, which is at
 * canvas (64, 39). Sprite 0 covers display x 632..647, y 192..207, leaving
 * 8x8 at canvas x 696..703, y 231..238. Sprite 1 covers display x -8..7,
 * y 100..115, leaving 8x16 at canvas x 64..71, y 139..154. */
static void sprite_test(void)
{
    const fixture image = make_sprite_cartridge();
    gx4000 *machine = boot(&image);
    gx4000_frame frame;
    wait_frame(machine, 2, &frame);

    expect_colour(&frame, 64, 139, green);
    expect_colour(&frame, 71, 154, green);
    expect_colour(&frame, 63, 139, blue);
    expect_colour(&frame, 72, 139, red);
    expect_colour(&frame, 64, 138, red);
    expect_colour(&frame, 64, 155, red);
    expect_colour(&frame, 696, 231, green);
    expect_colour(&frame, 703, 238, green);
    expect_colour(&frame, 704, 238, blue);
    expect_colour(&frame, 703, 239, blue);
    expect_colour(&frame, 695, 231, red);

    CHECK(count_colour(&frame, green) == 8 * 8 + 8 * 16);
    gx4000_destroy(machine);
}

/* PIC-06: the display area a sprite is clipped to is the one R1 and R6 give,
 * not a fixed 640x200. */
static void sprite_area_test(void)
{
    gx4000_frame frame;

    /* R1 = 20 and R6 = 10: display x 0..319 and y 0..79. A sprite at (312, 72)
     * keeps 8x8, at canvas x 376..383, y 111..118. */
    static const uint8_t corner[1][5] = {{0x38, 0x01, 0x48, 0x00, 0x05}};
    timing t = standard;
    t.r1 = 20;
    t.r6 = 10;
    fixture image = make_sprites(t, corner, 1);
    gx4000 *machine = boot(&image);
    wait_frame(machine, 2, &frame);
    expect_colour(&frame, 376, 111, green);
    expect_colour(&frame, 383, 118, green);
    expect_colour(&frame, 375, 111, red);
    expect_colour(&frame, 384, 118, blue);
    expect_colour(&frame, 383, 119, blue);
    CHECK(count_colour(&frame, green) == 8 * 8);
    gx4000_destroy(machine);

    /* R6 = 29: display y 0..231. A sprite at (100, 216) is whole, at canvas x
     * 164..179, y 255..270. One at (200, 224) keeps 8 rows, y 263..270. */
    static const uint8_t low[2][5] = {
        {0x64, 0x00, 0xd8, 0x00, 0x05},
        {0xc8, 0x00, 0xe0, 0x00, 0x05}
    };
    t = standard;
    t.r6 = 29;
    image = make_sprites(t, low, 2);
    machine = boot(&image);
    wait_frame(machine, 2, &frame);
    expect_colour(&frame, 164, 255, green);
    expect_colour(&frame, 179, 270, green);
    expect_colour(&frame, 264, 263, green);
    expect_colour(&frame, 279, 270, green);
    expect_colour(&frame, 264, 271, blue);
    CHECK(count_colour(&frame, green) == 16 * 16 + 16 * 8);
    gx4000_destroy(machine);
}

/* R12 = 2Ch gives a 32K screen, so 29 rows of 40 characters do not repeat: the
 * first 1024 characters are at &8000 and the rest at &C000, with the raster line
 * in address bits 11 to 13. */
static uint16_t overscan_address(unsigned line, unsigned column)
{
    const unsigned character = line / 8 * 40 + column;
    return (uint16_t)((character < 1024 ? 0x8000 : 0xc000) + line % 8 * 0x800 +
                      character % 1024 * 2);
}

/* Each of the 232 lines carries its number plus 1, in pen 1 green, in its first
 * and its last 8 dots. */
static fixture make_numbered_cartridge(timing t)
{
    fixture code = {0};
    picture_start(&code);
    out_byte(&code, 0x7f, 0x01);
    out_byte(&code, 0x7f, 0x52);
    for (unsigned line = 0; line < TALL_LINES; ++line) {
        store_byte(&code, overscan_address(line, 0), (uint8_t)(line + 1));
        store_byte(&code, (uint16_t)(overscan_address(line, 39) + 1),
                   (uint8_t)(line + 1));
    }
    picture_timing(&code, &t);
    crtc_write(&code, 12, 0x2c);
    return finish(&code);
}

/* Screen line L is canvas row top + L, x 64..703. */
static void expect_numbered_lines(const gx4000_frame *frame, unsigned top)
{
    for (unsigned y = 0; y < frame->height; ++y)
        for (unsigned x = 0; x < frame->width; ++x) {
            colour expected = blue;
            if (inside((rectangle){64, 704, top, top + TALL_LINES}, x, y)) {
                const unsigned dot = x < 72 ? x - 64 : x >= 696 ? x - 696 : 8;
                expected = dot < 8 && ((y - top + 1) & (0x80u >> dot)) != 0
                               ? green : red;
            }
            expect_colour(frame, x, y, expected);
        }
}

/* PIC-01: every line of a 232-line, 40-character screen is on the canvas, once,
 * across standard sync: R3 = 8Eh or 0Eh (0 is a width of 16) and R7 = 30 to 32
 * in a 312-line frame. V = 8 * R7 and y = L - V + 312 - 33. */
static void lines_test(void)
{
    static const struct {
        uint8_t r3, r7;
        unsigned top;
    } cases[] = {
        {0x8e, 30, 39}, {0x8e, 31, 31}, {0x8e, 32, 23},
        {0x0e, 30, 39}, {0x0e, 32, 23}
    };
    for (unsigned i = 0; i < sizeof(cases) / sizeof(*cases); ++i) {
        timing t = standard;
        t.r3 = cases[i].r3;
        t.r6 = 29;
        t.r7 = cases[i].r7;
        const fixture image = make_numbered_cartridge(t);
        gx4000 *machine = boot(&image);
        gx4000_frame frame;
        const uint64_t second = wait_frame(machine, 2, &frame);
        expect_numbered_lines(&frame, cases[i].top);
        CHECK(wait_frame(machine, 3, &frame) - second == 312 * PERIOD_TICKS);
        expect_numbered_lines(&frame, cases[i].top);
        gx4000_destroy(machine);
    }
}

/* The ticks between presentations, once the picture is under way. */
static void expect_interval(timing t, uint64_t ticks)
{
    const fixture image = make_picture_cartridge(t);
    gx4000 *machine = boot(&image);
    gx4000_frame frame;
    uint64_t previous = wait_frame(machine, 2, &frame);
    for (unsigned n = 3; n <= 4; ++n) {
        const uint64_t tick = wait_frame(machine, n, &frame);
        CHECK(tick - previous == ticks);
        previous = tick;
    }
    gx4000_destroy(machine);
}

/* PIC-04: the 295 and 352 limits count periods of 256 ticks whatever the guest
 * line length, and the VSYNC minimum counts 3 guest lines whatever its time. */
static void ticks_test(void)
{
    /* R0 = 127: a line is 512 ticks. (19 + 1) * 8 = 160 lines are 320 periods,
     * long enough although only 160 lines. */
    const timing wide = {127, 40, 46, 0x8e, 19, 0, 25, 10, 7};
    expect_interval(wide, 320 * PERIOD_TICKS);

    /* R0 = 31: a line is 128 ticks and 312 lines are 156 periods, too short
     * although over 295 lines. Every second VSYNC is accepted. Its 3 lines are
     * only 1.5 periods, and enough. */
    const timing narrow = {31, 40, 20, 0x3e, 38, 0, 25, 30, 7};
    expect_interval(narrow, 312 * PERIOD_TICKS);

    /* R0 = 127 with 2 lines of VSYNC: 4 periods, but too few lines. */
    timing t = wide;
    t.r3 = 0x2e;
    expect_interval(t, FORCED_TICKS);
}

/* The first y above 0 in column 384 that is red under a row that is not. */
static unsigned top_edge(const gx4000_frame *frame)
{
    for (unsigned y = 1; y < frame->height; ++y)
        if (is_colour(frame, 384, y, red) && !is_colour(frame, 384, y - 1, red))
            return y;
    CHECK(false);
    return 0;
}

static unsigned first_red_row(const gx4000_frame *frame)
{
    for (unsigned y = 0; y < frame->height; ++y)
        if (is_colour(frame, 384, y, red))
            return y;
    CHECK(false);
    return 0;
}

/* A frame holds what was drawn since the previous retrace, and forced retraces
 * are 352 lines apart. When the previous forced retrace fell on CRTC line O,
 * before column R2, row(line 0) = F - O - 33, F being the guest frame height in
 * lines; this is the PIC-02 rule that the k-th HSYNC start after the origin
 * begins row k - 33. CRTC line 0 starts 244 ticks after reset in this builder
 * (DI and five 9 us port writes, then the R0 write that makes a line 64 us
 * long), so a retrace at n * 90112 ticks (n * 352 lines) lands on line
 * (n * 352 - 1) mod F at column 3. */
static void period_test(void)
{
    gx4000_frame frame;

    /* 36 * 8 + 7 = 295 lines, the shortest accepted period. y = L + 22, so the
     * display is rows 22..221. The retrace that ends the frame comes as line
     * V + 2 starts, 295 lines after the one that began it, when 297 HSYNCs have
     * been counted: row 264 holds only the 18 characters after that last
     * HSYNC, of which 14..17 are on the canvas (x 0..63). Rows below it are
     * never reached and stay black. */
    timing t = standard;
    t.r4 = 35;
    t.r5 = 7;
    fixture image = make_picture_cartridge(t);
    gx4000 *machine = boot(&image);
    const uint64_t first = wait_frame(machine, 1, &frame);
    const uint64_t second = wait_frame(machine, 2, &frame);
    for (unsigned y = 0; y < frame.height; ++y)
        for (unsigned x = 0; x < frame.width; ++x) {
            const bool unreached = y > 264 || (y == 264 && x >= 64);
            const bool display = inside((rectangle){64, 704, 22, 222}, x, y);
            expect_colour(&frame, x, y, unreached ? black : display ? red : blue);
        }
    expect_colour(&frame, 767, 263, blue);
    expect_colour(&frame, 63, 264, blue);
    expect_colour(&frame, 64, 264, black);
    CHECK(second - first == 295 * PERIOD_TICKS);
    CHECK(wait_frame(machine, 3, &frame) - second == 295 * PERIOD_TICKS);
    gx4000_destroy(machine);

    /* 294 lines is too early to accept, so the retrace is forced. */
    t.r5 = 6;
    image = make_picture_cartridge(t);
    machine = boot(&image);
    const uint64_t accepted = wait_frame(machine, 1, &frame);
    CHECK(wait_frame(machine, 2, &frame) - accepted == FORCED_TICKS);
    gx4000_destroy(machine);

    /* 44 * 8 = 352 lines: the VSYNC is accepted on the tick a retrace would be
     * forced. Every frame keeps the VSYNC line 240 as origin, y = L + 79. */
    t.r4 = 43;
    t.r5 = 0;
    image = make_picture_cartridge(t);
    machine = boot(&image);
    uint64_t previous = wait_frame(machine, 1, &frame);
    for (unsigned n = 2; n <= 4; ++n) {
        const uint64_t tick = wait_frame(machine, n, &frame);
        CHECK(tick - previous == FORCED_TICKS);
        CHECK(first_red_row(&frame) == 79);
        previous = tick;
    }
    gx4000_destroy(machine);

    /* F = 353. The first retrace is the accepted VSYNC, not a forced one, and
     * the forced ones follow it at 352-line steps (ticks 152308, 242420,
     * 332532), all at column 0. The origins before frames 3, 4 and 5 are lines
     * 241, 240 and 239, giving rows 353 - O - 33 = 79, 80 and 81. */
    t.r5 = 1;
    image = make_picture_cartridge(t);
    machine = boot(&image);
    for (unsigned n = 3; n <= 5; ++n) {
        wait_frame(machine, n, &frame);
        CHECK(first_red_row(&frame) == 79 + (n - 3));
    }
    gx4000_destroy(machine);
}

static void pulse_test(void);
static void reset_pulse_test(void);

static void vsync_test(void)
{
    gx4000_frame frame;

    /* 3 lines of VSYNC are enough: one frame per 312-line guest frame. */
    timing t = standard;
    t.r3 = 0x3e;
    fixture image = make_picture_cartridge(t);
    gx4000 *machine = boot(&image);
    const uint64_t first = wait_frame(machine, 1, &frame);
    const uint64_t second = wait_frame(machine, 2, &frame);
    expect_rectangle(&frame, (rectangle){64, 704, 39, 239});
    CHECK(second - first == 312 * PERIOD_TICKS);
    gx4000_destroy(machine);

    /* 2 lines are not, and R7 = 127 gives no VSYNC at all, so every frame is
     * forced. F = 312: the origins before frames 2, 3 and 4 are lines
     * (n * 352 - 1) mod 312 = 39, 79 and 119, giving rows 312 - O - 33 = 240,
     * 200 and 160, each 40 (352 - 312) less than the last. The rows above hold
     * the tail of the area drawn from the previous guest frame, row 0
     * included, so the edge is searched for. */
    static const unsigned edges[] = {240, 200, 160};
    timing missing[2] = {standard, standard};
    missing[0].r3 = 0x2e;
    missing[1].r7 = 127;
    for (unsigned i = 0; i < 2; ++i) {
        image = make_picture_cartridge(missing[i]);
        machine = boot(&image);
        for (unsigned n = 1; n <= 4; ++n) {
            CHECK(wait_frame(machine, n, &frame) == n * (uint64_t)FORCED_TICKS);
            if (n > 1)
                CHECK(top_edge(&frame) == edges[n - 2]);
        }
        gx4000_destroy(machine);
    }
    pulse_test();
    reset_pulse_test();
}

/* Store PPI port B bit 0, the CRTC VSYNC level. */
static void store_vsync(fixture *code, uint16_t address)
{
    const uint8_t instructions[] = {
        0x01, 0x00, 0xf5, /* LD BC,&F500 */
        0xed, 0x78, 0xe6, 1, 0x32, (uint8_t)address, (uint8_t)(address >> 8)
    };
    append(code, instructions, sizeof(instructions));
}

/* A line is 64 us and one wait loop about 7 us, so each read sits at least half
 * a line from the edge it tests. Stage 1 is stored after the five reads. */
static fixture make_pulse_cartridge(void)
{
    fixture code = {0};
    picture_start(&code);
    picture_timing(&code, &standard);
    wait_vsync_edges(&code, 2);
    /* Line 1 of an 8-line pulse: neither R7 nor R9 ends it. */
    ay_wait_loops(&code, 12);
    crtc_write(&code, 7, 127);
    crtc_write(&code, 9, 31);
    store_vsync(&code, STAGE + 1);
    crtc_write(&code, 9, 7);
    /* Line 3: a width of 2 is already passed, so the 4-bit count wraps and
     * the pulse lasts 16 + 2 lines. Read on lines 12 and 22. */
    ay_wait_loops(&code, 9);
    crtc_write(&code, 3, 0x2e);
    ay_wait_loops(&code, 76);
    store_vsync(&code, STAGE + 2);
    ay_wait_loops(&code, 91);
    store_vsync(&code, STAGE + 3);
    crtc_write(&code, 3, 0x8e);
    crtc_write(&code, 7, 30);
    /* Line 2: a width of 5 is still ahead. Read on lines 3 and 6. */
    wait_vsync_edges(&code, 1);
    ay_wait_loops(&code, 20);
    crtc_write(&code, 3, 0x5e);
    ay_wait_loops(&code, 13);
    store_vsync(&code, STAGE + 4);
    ay_wait_loops(&code, 23);
    store_vsync(&code, STAGE + 5);
    store_byte(&code, STAGE, 1);
    return finish(&code);
}

/* The guest moves R7 away one line into each VSYNC and restores it about 7 ms
 * later, as split-screen code does. Interrupts are taken in IM 1 and only
 * acknowledged. */
static fixture make_moved_vsync_cartridge(timing t, uint8_t moved)
{
    fixture code = {0};
    const uint8_t stack_and_mode[] = {0x31, 0x00, 0xc0, 0xed, 0x56}; /* SP=&C000; IM 1 */
    const uint8_t handler[] = {0xfb, 0xed, 0x4d};                    /* EI; RETI */
    const uint8_t enable = 0xfb, zeros[0x38] = {0};
    append(&code, stack_and_mode, sizeof(stack_and_mode));
    const size_t entry = append_jump(&code, 0xc3);
    append(&code, zeros, 0x38 - code.size);
    append(&code, handler, sizeof(handler));
    patch_jump(&code, entry, code.size);
    picture_start(&code);
    picture_timing(&code, &t);
    append(&code, &enable, 1);
    const size_t top = code.size;
    wait_vsync_edges(&code, 1);
    ay_wait_loops(&code, 10);
    crtc_write(&code, 7, moved);
    ay_wait_loops(&code, 1000);
    crtc_write(&code, 7, t.r7);
    const size_t operand = append_jump(&code, 0xc3);
    patch_jump(&code, operand, top);
    return wrap_cartridge(&code, 0);
}

/* R7 = 31 names line 248, inside a 16-line pulse from line 240, so no second
 * pulse starts there. The interrupt counter is reset two HSYNCs into the one
 * pulse, after line 241, and raises every 52 lines from there: 293, 345 - 312 =
 * 33, 85, 137, 189 and 241, where 52 counted lines pass the 32 that the reset
 * needs to raise. Frame 2 is published as line 242 starts. */
static void moved_vsync_irq_test(void)
{
    timing t = standard;
    t.r3 = 0x0e;
    const fixture image = make_moved_vsync_cartridge(t, 31);
    gx4000 *machine = boot(&image);
    gx4000_frame frame;
    wait_frame(machine, 2, &frame);
    static const unsigned lines[] = {293, 33, 85, 137, 189, 241};
    uint64_t asserted = gx4000_diagnostic_irq(machine).asserted;
    for (unsigned i = 0; i < 12;) {
        CHECK(gx4000_diagnostic_ticks(machine) < FRAME_DEADLINE);
        CHECK(gx4000_advance(machine, PERIOD_TICKS));
        const gx4000_raster_irq irq = gx4000_diagnostic_irq(machine);
        if (irq.asserted != asserted) {
            asserted = irq.asserted;
            CHECK(irq.line == lines[i++ % 6]);
        }
    }
    gx4000_destroy(machine);
}

/* Reference-derived rising-edge guard. A pulse that ends and restarts on one
 * line keeps the level high, so the 52-line raster divider is not resynchronised.
 * 0.14.0 baseline (measured on the 0.14.0 source): same-line moved=32/r3=0x0E
 * raised its first line at 309 instead of 293; width-8 moved=31/r3=0x8E at 301
 * instead of 293. The width-8 genuine restart (moved=32) is unchanged at 309 and
 * is a control that the guard does not suppress a real 0->1 edge. ACCC 1.11
 * section 27.2 could be read as re-arming on the internal restart; no reference
 * implements that, and the 26-line processing window makes it unlikely for a
 * same-line restart (width <= 16). Not measured on hardware. */
static void moved_vsync_edge_case(timing t, uint8_t moved, const unsigned *lines)
{
    const fixture image = make_moved_vsync_cartridge(t, moved);
    gx4000 *machine = boot(&image);
    gx4000_frame frame;
    uint64_t previous = wait_frame(machine, 2, &frame);
    for (unsigned n = 3; n <= 5; ++n) {
        const uint64_t tick = wait_frame(machine, n, &frame);
        CHECK(tick - previous == 312 * PERIOD_TICKS);
        expect_rectangle(&frame, (rectangle){64, 704, 39, 239});
        previous = tick;
    }
    uint64_t asserted = gx4000_diagnostic_irq(machine).asserted;
    for (unsigned i = 0; i < 12;) {
        CHECK(gx4000_diagnostic_ticks(machine) < FRAME_DEADLINE);
        CHECK(gx4000_advance(machine, PERIOD_TICKS));
        const gx4000_raster_irq irq = gx4000_diagnostic_irq(machine);
        if (irq.asserted != asserted) {
            asserted = irq.asserted;
            CHECK(irq.line == lines[i++ % 6]);
        }
    }
    gx4000_destroy(machine);
}

/* The two same-line cases are the failing cases on the 0.14.0 source; the
 * genuine restart is the control that passes on both base and fixed. */
static void vsync_edge_test(void)
{
    static const unsigned unshifted[] = {293, 33, 85, 137, 189, 241};
    static const unsigned genuine[] = {309, 49, 101, 153, 205, 241};
    timing t = standard;
    t.r3 = 0x0e;
    moved_vsync_edge_case(t, 31, unshifted);  /* control, same as moved_vsync_irq_test */
    moved_vsync_edge_case(t, 32, unshifted);  /* same-line end-and-restart */
    timing w = standard;
    w.r3 = 0x8e;
    moved_vsync_edge_case(w, 31, unshifted);  /* width-8 same-line */
    moved_vsync_edge_case(w, 32, genuine);    /* genuine restart: unchanged */
}

/* A VSYNC pulse, once started, is counted to its width. */
static void pulse_test(void)
{
    fixture image = make_pulse_cartridge();
    gx4000 *machine = boot(&image);
    gx4000_frame frame;
    while (gx4000_diagnostic_ram(machine, STAGE) != 1) {
        CHECK(gx4000_diagnostic_ticks(machine) < FRAME_DEADLINE);
        CHECK(gx4000_advance(machine, 4));
    }
    static const uint8_t levels[] = {1, 1, 0, 1, 0};
    for (unsigned i = 0; i < 5; ++i)
        CHECK(gx4000_diagnostic_ram(machine, (uint16_t)(STAGE + 1 + i)) == levels[i]);
    gx4000_destroy(machine);

    /* The picture stays where R7 = 30 puts it, one per 312 lines. */
    image = make_moved_vsync_cartridge(standard, 127);
    machine = boot(&image);
    uint64_t previous = wait_frame(machine, 2, &frame);
    for (unsigned n = 3; n <= 6; ++n) {
        const uint64_t tick = wait_frame(machine, n, &frame);
        CHECK(tick - previous == 312 * PERIOD_TICKS);
        expect_rectangle(&frame, (rectangle){64, 704, 39, 239});
        previous = tick;
    }
    gx4000_destroy(machine);

    /* F = 37 * 8 + 10 = 306 and V = 38 * 8 = 304, so the frame ends two lines
     * into the pulse and line 0 is its third. y = L + 2 - 33. */
    timing t = standard;
    t.r4 = 36;
    t.r5 = 10;
    t.r7 = 38;
    image = make_picture_cartridge(t);
    machine = boot(&image);
    previous = wait_frame(machine, 1, &frame);
    for (unsigned n = 2; n <= 3; ++n) {
        const uint64_t tick = wait_frame(machine, n, &frame);
        CHECK(tick - previous == 306 * PERIOD_TICKS);
        expect_rectangle(&frame, (rectangle){64, 704, 0, 169});
        previous = tick;
    }
    gx4000_destroy(machine);

    moved_vsync_irq_test();
}

/* Poll until the VSYNC level drops, then store stage 1. */
static fixture make_reset_pulse_cartridge(void)
{
    fixture code = {0};
    picture_start(&code);
    picture_timing(&code, &standard);
    const uint8_t wait_low[] = {0x01, 0x00, 0xf5, /* LD BC,&F500 */
                                0xed, 0x78, 0xe6, 1, 0x20, 0xfa};
    append(&code, wait_low, sizeof(wait_low));
    store_byte(&code, STAGE, 1);
    return finish(&code);
}

/* The pulse under way at reset counts line starts from reset; that initial
 * phase is a modelling choice. R0 = 0 makes every character a line, and line
 * starts run every 4 ticks up to tick 244, where the 64 us line set by R0
 * begins (see period_test): 61 of them, a count of 13 modulo 16. The width of
 * 8 written next is matched 11 line starts later, at tick 244 + 11 * 256 =
 * 3060. The guest stores the stage within half a line of that. */
static void reset_pulse_test(void)
{
    const fixture image = make_reset_pulse_cartridge();
    gx4000 *machine = boot(&image);
    while (gx4000_diagnostic_ram(machine, STAGE) != 1) {
        CHECK(gx4000_diagnostic_ticks(machine) < FRAME_DEADLINE);
        CHECK(gx4000_advance(machine, 4));
    }
    const uint64_t end = 244 + 11 * PERIOD_TICKS;
    CHECK(gx4000_diagnostic_ticks(machine) >= end);
    CHECK(gx4000_diagnostic_ticks(machine) < end + PERIOD_TICKS / 2);
    gx4000_destroy(machine);
}

/* R2 = 100 is past R0 = 63, so there is no HSYNC once the registers are set.
 * No row is ever reached and every frame is black. */
static void hsync_test(void)
{
    timing t = standard;
    t.r2 = 100;
    const fixture image = make_picture_cartridge(t);
    gx4000 *machine = boot(&image);
    gx4000_frame frame;
    for (unsigned n = 1; n <= 4; ++n) {
        wait_frame(machine, n, &frame);
        expect_all(&frame, black);
    }
    gx4000_destroy(machine);
}

static void enter_stage(fixture *code, uint8_t stage)
{
    store_byte(code, STAGE, stage);
    wait_vsync_edges(code, 4);
}

/* Standard sync throughout, with R1 = 0 until stage 2. */
static fixture make_arming_cartridge(void)
{
    fixture code = {0};
    timing t = standard;
    t.r1 = 0;
    picture_start(&code);
    picture_timing(&code, &t);
    wait_vsync_edges(&code, 2);
    enter_stage(&code, 1);
    crtc_write(&code, 1, 40);
    enter_stage(&code, 2);
    crtc_write(&code, 1, 0);
    enter_stage(&code, 3);
    crtc_write(&code, 1, 40);
    crtc_write(&code, 6, 0);
    enter_stage(&code, 4);
    crtc_write(&code, 6, 25);
    crtc_write(&code, 2, 100);
    enter_stage(&code, 5);
    return finish(&code);
}

/* Wait for the guest to reach the stage, then two frames more, so that the
 * published picture was drawn wholly with its registers. */
static void reach_stage(gx4000 *machine, uint8_t stage)
{
    while (gx4000_diagnostic_ram(machine, STAGE) != stage) {
        CHECK(gx4000_diagnostic_ticks(machine) < FRAME_DEADLINE);
        CHECK(gx4000_advance(machine, 4));
    }
    CHECK(gx4000_advance(machine, 2 * PAL_FRAME_TICKS));
}

/* PIC-05. */
static void arming_test(void)
{
    const fixture image = make_arming_cartridge();
    gx4000 *machine = boot(&image);
    gx4000_frame frame;

    reach_stage(machine, 1);
    CHECK(!gx4000_get_frame(machine, &frame));

    reach_stage(machine, 2);
    CHECK(gx4000_get_frame(machine, &frame));
    expect_rectangle(&frame, (rectangle){64, 704, 39, 239});
    uint64_t number = frame.number;

    /* R1 = 0, then R6 = 0: frames go on, showing border. */
    for (uint8_t stage = 3; stage <= 4; ++stage) {
        reach_stage(machine, stage);
        CHECK(gx4000_get_frame(machine, &frame));
        expect_all(&frame, blue);
        CHECK(frame.number > number);
        number = frame.number;
    }

    /* Without HSYNC nothing is drawn, and the last picture does not remain. */
    reach_stage(machine, 5);
    CHECK(gx4000_get_frame(machine, &frame));
    expect_all(&frame, black);
    CHECK(frame.number > number);

    CHECK(gx4000_reset(machine));
    CHECK(!gx4000_get_frame(machine, &frame));
    CHECK(gx4000_advance(machine, 3 * PAL_FRAME_TICKS));
    CHECK(!gx4000_get_frame(machine, &frame));
    gx4000_destroy(machine);
}

/* R1 is non-zero for the few microseconds between two writes, far from
 * VSYNC. */
static fixture make_brief_arming_cartridge(void)
{
    fixture code = {0};
    timing t = standard;
    t.r1 = 0;
    picture_start(&code);
    picture_timing(&code, &t);
    wait_vsync_edges(&code, 2);
    ay_wait_loops(&code, 2000); /* About 14 ms, into the next picture. */
    crtc_write(&code, 1, 40);
    crtc_write(&code, 1, 0);
    enter_stage(&code, 1);
    return finish(&code);
}

/* Unarmed with standard sync, so border is drawn, then with neither sync for
 * longer than 352 periods, then armed. */
static fixture make_dark_arming_cartridge(void)
{
    fixture code = {0};
    timing t = standard;
    t.r1 = 0;
    picture_start(&code);
    picture_timing(&code, &t);
    wait_vsync_edges(&code, 4);
    crtc_write(&code, 2, 100);
    crtc_write(&code, 7, 127);
    ay_wait_loops(&code, 8000); /* About 56 ms. */
    crtc_write(&code, 1, 40);
    return finish(&code);
}

/* (7 + 1) * 8 = 64 lines with VSYNC at line 32. Stage 1 is stored just after a
 * VSYNC edge, and R1 is made non-zero at once. */
static fixture make_short_arming_cartridge(void)
{
    fixture code = {0};
    const timing t = {63, 0, 46, 0x8e, 7, 0, 8, 4, 7};
    picture_start(&code);
    picture_timing(&code, &t);
    wait_vsync_edges(&code, 4);
    store_byte(&code, STAGE, 1);
    crtc_write(&code, 1, 40);
    return finish(&code);
}

/* PIC-03 to PIC-05 around the first presentation. */
static void late_arming_test(void)
{
    gx4000_frame frame;

    /* R1 = 40 alone does not arm. R6 has 7 bits, so 80h is zero rows. */
    static const uint8_t no_rows[] = {0x00, 0x80};
    for (unsigned i = 0; i < 2; ++i) {
        timing t = standard;
        t.r6 = no_rows[i];
        const fixture image = make_picture_cartridge(t);
        gx4000 *machine = boot(&image);
        CHECK(gx4000_advance(machine, 4 * FORCED_TICKS));
        CHECK(!gx4000_get_frame(machine, &frame));
        gx4000_destroy(machine);
    }

    /* Having had both non-zero is enough, however briefly. */
    fixture image = make_brief_arming_cartridge();
    gx4000 *machine = boot(&image);
    reach_stage(machine, 1);
    CHECK(gx4000_get_frame(machine, &frame));
    expect_all(&frame, blue);
    const uint64_t number = frame.number;
    CHECK(gx4000_advance(machine, PAL_FRAME_TICKS));
    CHECK(gx4000_get_frame(machine, &frame) && frame.number > number);
    gx4000_destroy(machine);

    /* The first frame holds only what was reached since the last retrace,
     * presented or not: here nothing. */
    image = make_dark_arming_cartridge();
    machine = boot(&image);
    wait_frame(machine, 1, &frame);
    expect_all(&frame, black);
    gx4000_destroy(machine);

    /* The 295 periods run from a presentation, and there has been none: the
     * VSYNC under way when R1 arrives is accepted although one passed 64 lines
     * before. */
    image = make_short_arming_cartridge();
    machine = boot(&image);
    while (gx4000_diagnostic_ram(machine, STAGE) != 1) {
        CHECK(gx4000_diagnostic_ticks(machine) < FRAME_DEADLINE);
        CHECK(gx4000_advance(machine, 4));
    }
    CHECK(!gx4000_get_frame(machine, &frame));
    const uint64_t armed = gx4000_diagnostic_ticks(machine);
    CHECK(wait_frame(machine, 1, &frame) - armed < 64 * PERIOD_TICKS);
    gx4000_destroy(machine);
}

typedef struct {
    uint64_t number, tick;
    unsigned width, height;
    uint8_t rgb[GX4000_RGB_STRIDE * GX4000_VIDEO_HEIGHT];
} recorded_frame;

static void expect_record(const gx4000_frame *frame, uint64_t tick,
                          const recorded_frame *record)
{
    CHECK(frame->number == record->number && tick == record->tick);
    CHECK(frame->width == record->width && frame->height == record->height);
    for (unsigned y = 0; y < frame->height; ++y)
        CHECK(memcmp(frame->rgb + y * frame->stride,
                     record->rgb + y * frame->width * 3, frame->width * 3) == 0);
}

/* HOST-02: the same cartridge gives the same frames on the same ticks, on a
 * second machine and after a reset. */
static void replay_test(void)
{
    const fixture image = make_sprite_cartridge();
    gx4000 *machine = boot(&image);
    gx4000 *other = boot(&image);
    recorded_frame *records = calloc(REPLAY_FRAMES, sizeof(*records));
    CHECK(records != NULL);
    gx4000_frame frame;

    for (unsigned n = 1; n <= REPLAY_FRAMES; ++n) {
        recorded_frame *record = &records[n - 1];
        record->tick = wait_frame(machine, n, &frame);
        if (n == 1) {
            expect_all(&frame, black);
            CHECK(frame.width == 768 && frame.height == 272);
        }
        CHECK(frame.width <= GX4000_VIDEO_WIDTH && frame.height <= GX4000_VIDEO_HEIGHT);
        record->number = frame.number;
        record->width = frame.width;
        record->height = frame.height;
        for (unsigned y = 0; y < frame.height; ++y)
            memcpy(record->rgb + y * frame.width * 3, frame.rgb + y * frame.stride,
                   frame.width * 3);
        const uint64_t tick = wait_frame(other, n, &frame);
        expect_record(&frame, tick, record);
    }
    CHECK(gx4000_reset(machine));
    for (unsigned n = 1; n <= REPLAY_FRAMES; ++n) {
        const uint64_t tick = wait_frame(machine, n, &frame);
        expect_record(&frame, tick, &records[n - 1]);
    }
    free(records);
    gx4000_destroy(other);
    gx4000_destroy(machine);
}

/* Register values at both ends. Neither gives a VSYNC edge in the first three
 * forced periods: the first frame is 128 * 32 + 31 lines of 256 characters, and
 * the second is one line that holds VSYNC high throughout. */
static void extremes_test(void)
{
    static const timing extremes[] = {
        {255, 255, 0, 0xff, 127, 31, 127, 0, 31},
        {0, 40, 0, 0, 0, 0, 25, 0, 0}
    };
    for (unsigned i = 0; i < 2; ++i) {
        const fixture image = make_picture_cartridge(extremes[i]);
        gx4000 *machine = boot(&image);
        gx4000_frame frame;
        for (unsigned n = 1; n <= 3; ++n)
            CHECK(wait_frame(machine, n, &frame) == n * (uint64_t)FORCED_TICKS);
        gx4000_destroy(machine);
    }
}

int main(int argc, char **argv)
{
    if (argc == 3 && strcmp(argv[1], "emit-picture") == 0) {
        const fixture image = make_sprite_cartridge();
        emit(&image, argv[2]);
        return EXIT_SUCCESS;
    }
    CHECK(argc == 2);
    if (strcmp(argv[1], "size") == 0)
        size_test();
    else if (strcmp(argv[1], "position") == 0)
        position_test();
    else if (strcmp(argv[1], "clip") == 0)
        clip_test();
    else if (strcmp(argv[1], "sprites") == 0)
        sprite_test();
    else if (strcmp(argv[1], "period") == 0)
        period_test();
    else if (strcmp(argv[1], "vsync") == 0)
        vsync_test();
    else if (strcmp(argv[1], "hsync") == 0)
        hsync_test();
    else if (strcmp(argv[1], "arming") == 0)
        arming_test();
    else if (strcmp(argv[1], "replay") == 0)
        replay_test();
    else if (strcmp(argv[1], "extremes") == 0)
        extremes_test();
    else if (strcmp(argv[1], "lines") == 0)
        lines_test();
    else if (strcmp(argv[1], "ticks") == 0)
        ticks_test();
    else if (strcmp(argv[1], "sprite-area") == 0)
        sprite_area_test();
    else if (strcmp(argv[1], "late-arming") == 0)
        late_arming_test();
    else if (strcmp(argv[1], "legacy-ink") == 0)
        legacy_ink_test();
    else if (strcmp(argv[1], "vsync-edge") == 0)
        vsync_edge_test();
    else
        CHECK(false);
    return EXIT_SUCCESS;
}
