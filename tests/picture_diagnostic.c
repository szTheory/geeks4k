/* Picture placement, border, sprite clipping and frame cadence cases. Each
 * expected value follows from PIC-02 to PIC-06 by the derivation beside it. */
#include "diagnostic.h"
#include "fixture.h"

#include <string.h>

enum {
    PERIOD_TICKS = 256,
    FRAME_DEADLINE = 16 * 352 * PERIOD_TICKS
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

/* The standard picture with two sprites that each hang over a display edge.
 * Sprite 0 is at (632, 192) and sprite 1 at (-8, 100), both unscaled, with
 * every texel in pen 1 green. */
static fixture make_sprite_cartridge(void)
{
    fixture code = {0};
    picture_start(&code);
    map_asic(&code);
    store_byte(&code, 0x6422, 0x00);
    store_byte(&code, 0x6423, 0x0f);
    for (unsigned texel = 0; texel < 512; ++texel)
        store_byte(&code, (uint16_t)(0x4000 + texel), 1);
    static const uint8_t attributes[2][5] = {
        {0x78, 0x02, 0xc0, 0x00, 0x05},
        {0xf8, 0x03, 0x64, 0x00, 0x05}
    };
    for (unsigned sprite = 0; sprite < 2; ++sprite)
        for (unsigned byte = 0; byte < 5; ++byte)
            store_byte(&code, (uint16_t)(0x6000 + 8 * sprite + byte),
                       attributes[sprite][byte]);
    picture_timing(&code, &standard);
    return finish(&code);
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

static void expect_all(const gx4000_frame *frame, colour c)
{
    for (unsigned y = 0; y < frame->height; ++y)
        for (unsigned x = 0; x < frame->width; ++x)
            expect_colour(frame, x, y, c);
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

    unsigned count = 0;
    for (unsigned y = 0; y < frame.height; ++y)
        for (unsigned x = 0; x < frame.width; ++x)
            count += is_colour(&frame, x, y, green);
    CHECK(count == 8 * 8 + 8 * 16);
    gx4000_destroy(machine);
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
    else
        CHECK(false);
    return EXIT_SUCCESS;
}
