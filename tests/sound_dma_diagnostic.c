#include "geeks4k/gx4000.h"
#include "diagnostic.h"
#include "asic.h"
#include "fixture.h"
#include "dma_irq_log.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
    DMA_MARKER = 0x9110,
    DMA_ACTIVE = 0x9111,
    DMA_INACTIVE = 0x9112,
    DMA_RESUMED = 0x9113,
    DMA_FINISHED = 0x9114,
    DMA_SELECTED_AY = 0x9115,
    DMA_LINE_TICKS = 64 * 4,
    DMA_MUTE_COMMAND = 32,
    DMA_CAPTURE_TICKS = 4 * PAL_FRAME_TICKS,
    DMA_LIST_STATUS = 0x9120,
    DMA_LIST_STATUSES = 5,
    DMA_LIST_SEGMENTS = 3,
    DMA_LIST_CAPTURE_TICKS = 20 * PAL_FRAME_TICKS,
    DMA_CHANNELS_STATUS = 0x9130,
    DMA_CHANNELS_STATUS_BYTES = 11,
    DMA_CHANNELS_MARKERS = 6,
    DMA_CHANNELS_LOADS0 = 50,
    DMA_CHANNELS_LOADS1 = 32,
    DMA_CHANNELS_LOADS2 = 36,
    DMA_CHANNELS_WAIT = 100,
    DMA_CHANNELS_PAD = 12,
    DMA_CHANNELS_CAPTURE_TICKS = 4 * PAL_FRAME_TICKS
};

/* Defined with the three-channel test below; the single-channel and list
 * models map their DMA volume register values through the same table. */
static int dma_channels_level(unsigned volume);

static fixture make_dma_cartridge(void)
{
    fixture code = {0};
    const uint8_t di = 0xf3;
    append(&code, &di, 1);
    standard_sync(&code);

    /* Channel A is a 500 Hz tone. Only DMA sets its volume. */
    out_byte(&code, 0xf7, 0x82);
    ay_write(&code, 0, 125);
    ay_write(&code, 7, 0x3e);
    ay_select(&code, 0);
    out_byte(&code, 0xf7, 0x92);

    /* Base RAM remains the source after this page is covered by ASIC RAM. */
    for (unsigned i = 0; i <= DMA_MUTE_COMMAND + 2; ++i) {
        uint16_t command = 0x4000;
        switch (i) {
        case 0: command = 0x080f; break;
        case 2: command = 0x0809; break;
        case DMA_MUTE_COMMAND: command = 0x0800; break;
        case DMA_MUTE_COMMAND + 1: command = 0x4020; break;
        case DMA_MUTE_COMMAND + 2: command = 0x080f; break;
        }
        const uint16_t address = 0x4000 + 2 * i;
        store_byte(&code, address, (uint8_t)command);
        store_byte(&code, address + 1, (uint8_t)(command >> 8));
    }
    store_byte(&code, DMA_INACTIVE, 0xff);
    store_byte(&code, DMA_FINISHED, 0xff);
    map_asic(&code);
    store_byte(&code, 0x6c00, 1); /* The ASIC ignores the odd address bit. */
    store_byte(&code, 0x6c01, 0x40);
    store_byte(&code, DMA_MARKER, 1);
    store_byte(&code, 0x6c0f, 1);
    copy_byte(&code, 0x6c0f, DMA_ACTIVE);
    ay_wait_loops(&code, 40);
    store_byte(&code, DMA_MARKER, 2);
    store_byte(&code, 0x6c0f, 0);
    copy_byte(&code, 0x6c0f, DMA_INACTIVE);
    read_matrix(&code, 0, DMA_SELECTED_AY);
    out_byte(&code, 0xf6, 0);
    ay_wait_loops(&code, 6000);
    store_byte(&code, DMA_MARKER, 3);
    store_byte(&code, 0x6c0f, 1);
    copy_byte(&code, 0x6c0f, DMA_RESUMED);
    ay_wait_loops(&code, 600);
    copy_byte(&code, 0x6c0f, DMA_FINISHED);
    const uint8_t halt = 0x76;
    append(&code, &halt, 1);
    return wrap_cartridge(&code, 0);
}

static void dma_wait_stopped(fixture *code)
{
    const uint8_t poll[] = {
        0x3a, 0x0f, 0x6c, /* LD A,(&6C0F) */
        0xe6, 1,          /* AND 1 */
        0x20, 0xf9        /* JR NZ,poll */
    };
    append(code, poll, sizeof(poll));
}

static fixture make_dma_list_cartridge(void)
{
    static const uint16_t list[] = {
        /* Segment 1, prescaler 0. */
        0x080f, 0x1000, 0x080c, 0x1001, 0x080f, 0x1005, 0x0809,
        0x2000, 0x4001, 0x080f, /* REPEAT 0; LOOP falls through. */
        0x2002, 0x080c, 0x0809, 0x4001, 0x080f,
        0x1fff, 0x0809, 0x4020,
        /* Segment 2, prescaler 255: the list continues after STOP. */
        0x1001, 0x080c, 0x1002, 0x0800, 0x4020,
        /* Segment 3, prescaler 3: a pause inside a repeated section. */
        0x2001, 0x1003, 0x080f, 0x0809, 0x4001, 0x0800, 0x4020
    };
    fixture code = {0};
    const uint8_t di = 0xf3, halt = 0x76;
    append(&code, &di, 1);
    standard_sync(&code);

    out_byte(&code, 0xf7, 0x82);
    ay_write(&code, 0, 125);
    ay_write(&code, 7, 0x3e);
    ay_select(&code, 0);
    out_byte(&code, 0xf7, 0x92);

    for (size_t i = 0; i < sizeof(list) / sizeof(*list); ++i) {
        const uint16_t address = (uint16_t)(0x4000 + 2 * i);
        store_byte(&code, address, (uint8_t)list[i]);
        store_byte(&code, address + 1, (uint8_t)(list[i] >> 8));
    }
    for (unsigned i = 0; i < DMA_LIST_STATUSES; ++i)
        store_byte(&code, (uint16_t)(DMA_LIST_STATUS + i), 0xff);
    map_asic(&code);
    store_byte(&code, 0x6c00, 0);
    store_byte(&code, 0x6c01, 0x40);

    store_byte(&code, DMA_MARKER, 1);
    store_byte(&code, 0x6c0f, 1);
    copy_byte(&code, 0x6c0f, DMA_LIST_STATUS);
    ay_wait_loops(&code, 16000); /* Lands inside the long pause. */
    copy_byte(&code, 0x6c0f, DMA_LIST_STATUS + 1);
    dma_wait_stopped(&code);
    copy_byte(&code, 0x6c0f, DMA_LIST_STATUS + 2);

    store_byte(&code, 0x6c02, 255);
    store_byte(&code, DMA_MARKER, 2);
    store_byte(&code, 0x6c0f, 1);
    dma_wait_stopped(&code);
    copy_byte(&code, 0x6c0f, DMA_LIST_STATUS + 3);

    store_byte(&code, 0x6c02, 3);
    store_byte(&code, DMA_MARKER, 3);
    store_byte(&code, 0x6c0f, 1);
    dma_wait_stopped(&code);
    copy_byte(&code, 0x6c0f, DMA_LIST_STATUS + 4);
    append(&code, &halt, 1);
    return wrap_cartridge(&code, 0);
}

static void dma_wait_idle(fixture *code, uint8_t mask)
{
    const uint8_t poll[] = {
        0x3a, 0x0f, 0x6c, /* LD A,(&6C0F) */
        0xe6, mask,       /* AND mask */
        0x20, 0xf9        /* JR NZ,poll */
    };
    append(code, poll, sizeof(poll));
}

static void store_words(fixture *code, uint16_t address, const uint16_t *words, size_t count)
{
    for (size_t i = 0; i < count; ++i) {
        store_byte(code, (uint16_t)(address + 2 * i), (uint8_t)words[i]);
        store_byte(code, (uint16_t)(address + 2 * i + 1), (uint8_t)(words[i] >> 8));
    }
}

/* Three lists, one per channel, each loading its own AY volume register. */
static const uint16_t dma_channels_list0[] = {
    0x080f, 0x4000, 0x080c, 0x1004, 0x0809, 0x0800, 0x4020
};
static const uint16_t dma_channels_list1[] = {
    0x090f, 0x1002, 0x090c, 0x2001, 0x0909, 0x090f, 0x4001, 0x0900, 0x4020
};
static const uint16_t dma_channels_list2[] = {
    0x1001, 0x0a0f, 0x4000, 0x0a0c, 0x4020
};

/* Stage 4 values, cycled per channel. */
static const uint8_t dma_channels_cycle[3][4] = {{15, 12, 9, 12}, {14, 11, 8, 11}, {13, 10, 7, 10}};
static const unsigned dma_channels_loads[3] = {DMA_CHANNELS_LOADS0, DMA_CHANNELS_LOADS1,
                                               DMA_CHANNELS_LOADS2};

static void dma_channels_address(fixture *code, unsigned channel, uint16_t address)
{
    store_byte(code, (uint16_t)(0x6c00 + 4 * channel), (uint8_t)address);
    store_byte(code, (uint16_t)(0x6c01 + 4 * channel), (uint8_t)(address >> 8));
}

static fixture make_dma_channels_cartridge(void)
{
    fixture code = {0};
    const uint8_t di = 0xf3, halt = 0x76;
    append(&code, &di, 1);
    standard_sync(&code);
    /* Keeps the line phase that the marker CHECK depends on. standard_sync
     * adds three CRTC writes to R0, R2 and R3, each 16 us (64 ticks), so 48 us.
     * These 16 NOPs add 16 us, together one 64 us line of 256 ticks. */
    append_nops(&code, 16);

    /* Every tone and noise input is held high, so each register only sets a
     * level and the PCM is the sum of the three levels. */
    out_byte(&code, 0xf7, 0x82);
    ay_write(&code, 7, 0x3f);
    ay_write(&code, 8, 0);
    ay_write(&code, 9, 0);
    ay_write(&code, 10, 0);
    ay_select(&code, 0);
    out_byte(&code, 0xf7, 0x92);

    /* Base RAM remains the source after this page is covered by ASIC RAM. */
    store_words(&code, 0x4000, dma_channels_list0, sizeof(dma_channels_list0) / sizeof(*dma_channels_list0));
    store_words(&code, 0x4040, dma_channels_list1, sizeof(dma_channels_list1) / sizeof(*dma_channels_list1));
    store_words(&code, 0x4080, dma_channels_list2, sizeof(dma_channels_list2) / sizeof(*dma_channels_list2));
    /* Stage 4 lists are straight LOADs of one register, then STOP. */
    for (unsigned c = 0; c < 3; ++c) {
        const uint16_t base = (uint16_t)(0x4100 + 0x100 * c);
        for (unsigned i = 0; i < dma_channels_loads[c]; ++i) {
            const uint16_t word = (uint16_t)(0x0800 + 0x100 * c + dma_channels_cycle[c][i % 4]);
            store_words(&code, (uint16_t)(base + 2 * i), &word, 1);
        }
        const uint16_t stop = 0x4020;
        store_words(&code, (uint16_t)(base + 2 * dma_channels_loads[c]), &stop, 1);
    }
    for (unsigned i = 0; i < DMA_CHANNELS_STATUS_BYTES; ++i)
        store_byte(&code, (uint16_t)(DMA_CHANNELS_STATUS + i), 0xff);
    map_asic(&code);

    /* Stage 1: three lists with prescalers 0, 1 and 2 play at once. */
    dma_channels_address(&code, 0, 0x4000);
    dma_channels_address(&code, 1, 0x4040);
    dma_channels_address(&code, 2, 0x4080);
    store_byte(&code, 0x6c02, 0);
    store_byte(&code, 0x6c06, 1);
    store_byte(&code, 0x6c0a, 2);
    store_byte(&code, DMA_MARKER, 1);
    store_byte(&code, 0x6c0f, 7);
    copy_byte(&code, 0x6c0f, DMA_CHANNELS_STATUS);
    dma_wait_idle(&code, 4);
    copy_byte(&code, 0x6c0f, DMA_CHANNELS_STATUS + 1);
    dma_wait_idle(&code, 1);
    copy_byte(&code, 0x6c0f, DMA_CHANNELS_STATUS + 2);
    dma_wait_idle(&code, 7);
    copy_byte(&code, 0x6c0f, DMA_CHANNELS_STATUS + 3);

    /* Stage 2: restart channel 1 alone. */
    dma_channels_address(&code, 1, 0x4040);
    store_byte(&code, 0x6c06, 0);
    store_byte(&code, DMA_MARKER, 2);
    store_byte(&code, 0x6c0f, 2);
    copy_byte(&code, 0x6c0f, DMA_CHANNELS_STATUS + 4);
    dma_wait_idle(&code, 2);
    copy_byte(&code, 0x6c0f, DMA_CHANNELS_STATUS + 5);

    /* Stage 3: restart the other two. */
    dma_channels_address(&code, 0, 0x4000);
    dma_channels_address(&code, 2, 0x4080);
    store_byte(&code, DMA_MARKER, 3);
    store_byte(&code, 0x6c0f, 5);
    copy_byte(&code, 0x6c0f, DMA_CHANNELS_STATUS + 6);
    dma_wait_idle(&code, 5);
    copy_byte(&code, 0x6c0f, DMA_CHANNELS_STATUS + 7);

    /* Stage 4: the CPU stops channel 1 while the others play, then restarts it. */
    dma_channels_address(&code, 0, 0x4100);
    dma_channels_address(&code, 1, 0x4200);
    dma_channels_address(&code, 2, 0x4300);
    store_byte(&code, DMA_MARKER, 4);
    store_byte(&code, 0x6c0f, 7);
    ay_wait_loops(&code, DMA_CHANNELS_WAIT);
    append_nops(&code, DMA_CHANNELS_PAD);
    store_byte(&code, DMA_MARKER, 5);
    store_byte(&code, 0x6c0f, 5);
    copy_byte(&code, 0x6c0f, DMA_CHANNELS_STATUS + 8);
    ay_wait_loops(&code, DMA_CHANNELS_WAIT);
    store_byte(&code, DMA_MARKER, 6);
    store_byte(&code, 0x6c0f, 7);
    copy_byte(&code, 0x6c0f, DMA_CHANNELS_STATUS + 9);
    dma_wait_idle(&code, 7);
    copy_byte(&code, 0x6c0f, DMA_CHANNELS_STATUS + 10);
    append(&code, &halt, 1);
    return wrap_cartridge(&code, 0);
}

static uint64_t dma_first_slot(const gx4000 *machine, uint64_t marker_tick)
{
    /* R2=46, one character every four ticks. Each guest marker store
     * precedes its DCSR store by LD A,n + LD (nn),A, 2 + 4 = 6 us from
     * write to write. */
    const unsigned column = gx4000_diagnostic_character(machine);
    uint64_t edge = marker_tick - marker_tick % 4 + ((46 + 64 - column) % 64) * 4;
    if (edge < marker_tick + 24)
        edge += DMA_LINE_TICKS;
    return edge + 8;
}

/* The channel A tone of the DMA cartridges: period 125 after the guest's
 * period write, and a zero period toggling on every PSG event before it. The
 * phase uses the test's own event arithmetic, never the core's tone state. */
static bool dma_tone_high(uint64_t tick, uint64_t period_tick)
{
    const uint64_t events = tick / 32;
    if (tick < period_tick)
        return (events & 1) != 0;
    const uint64_t before = (period_tick - 1) / 32;
    return ((before + (events - before) / 125) & 1) != 0;
}

typedef struct {
    uint64_t period_tick;
    uint64_t loud;
    uint64_t quiet;
    uint64_t mute;
} dma_single_model;

/* Single channel: silence outside the DMA volume timeline, then the sign of
 * the 500 Hz tone at the level the DMA volume register sets. */
static int32_t dma_single_at(const void *context, uint64_t tick)
{
    const dma_single_model *model = context;
    const unsigned volume = tick < model->loud || tick >= model->mute ? 0
                          : tick < model->quiet ? 15 : 9;
    const int level = dma_channels_level(volume);
    if (level == 0)
        return 0;
    return dma_tone_high(tick, model->period_tick) ? level : -level;
}

static void dma_native_test(const char *path)
{
    enum { PCM_CAPACITY = DMA_CAPTURE_TICKS * 48 / 4000 };
    const fixture image = read_fixture(path);
    const fixture generated = make_dma_cartridge();
    CHECK(image.size == generated.size && memcmp(image.bytes, generated.bytes, image.size) == 0);
    gx4000 *machine = boot(&image);
    int16_t pcm[PCM_CAPACITY], replay[PCM_CAPACITY];
    size_t count = 0;
    unsigned marker = 0;
    uint64_t loud = 0, quiet = 0, mute = 0;
    uint64_t period_tick = 0;
    unsigned commands_before_stop = 0;

    for (uint64_t tick = 1; tick <= DMA_CAPTURE_TICKS; ++tick) {
        size_t n;
        CHECK(gx4000_advance_audio(machine, 1, pcm + count, PCM_CAPACITY - count, &n));
        count += n;
        const unsigned next_marker = gx4000_diagnostic_ram(machine, DMA_MARKER);
        if (next_marker != marker) {
            CHECK(next_marker == marker + 1 && next_marker <= 3);
            marker = next_marker;
            if (marker == 1) {
                loud = dma_first_slot(machine, tick);
                quiet = loud + 2 * DMA_LINE_TICKS;
            } else if (marker == 2) {
                CHECK(quiet < tick);
                /* The marker is seen one tick after its write, and the DCSR
                 * store follows that write by 24 ticks. */
                commands_before_stop = 1 + (unsigned)((tick + 23 - loud) / DMA_LINE_TICKS);
                CHECK(commands_before_stop <= DMA_MUTE_COMMAND);
            } else {
                mute = dma_first_slot(machine, tick) +
                       (DMA_MUTE_COMMAND - commands_before_stop) * DMA_LINE_TICKS;
            }
        }
        const uint8_t expected = loud == 0 || tick < loud || (mute != 0 && tick >= mute)
                               ? 0 : tick < quiet ? 15 : 9;
        const uint8_t actual = gx4000_diagnostic_ay_volume_a(machine);
        if (actual != expected) {
            fprintf(stderr, "DMA AY volume at tick %llu: got %u, expected %u\n",
                    (unsigned long long)tick, (unsigned)actual, (unsigned)expected);
            exit(EXIT_FAILURE);
        }
        if (period_tick == 0 && gx4000_diagnostic_ay_register(machine, 0) == 125)
            period_tick = tick;
    }
    CHECK(marker == 3 && mute < DMA_CAPTURE_TICKS);
    CHECK(period_tick != 0);
    CHECK(gx4000_diagnostic_ram(machine, DMA_ACTIVE) == 1);
    CHECK(gx4000_diagnostic_ram(machine, DMA_INACTIVE) == 0);
    CHECK(gx4000_diagnostic_ram(machine, DMA_RESUMED) == 1);
    CHECK(gx4000_diagnostic_ram(machine, DMA_FINISHED) == 0);
    CHECK(gx4000_diagnostic_ram(machine, DMA_SELECTED_AY) == 125);
    CHECK(count == PCM_CAPACITY);

    const dma_single_model model = {period_tick, loud, quiet, mute};
    bool positive = false, negative = false;
    unsigned changes = 0;
    for (size_t i = 0; i < count; ++i) {
        CHECK(pcm[i] == ay_oracle_sample(dma_single_at, &model, i));
        if (dma_single_at(&model, ay_interval_first_tick(i)) !=
            dma_single_at(&model, ay_interval_first_tick(i + 1) - 1))
            ++changes;
        positive |= pcm[i] == 510;
        negative |= pcm[i] == -510;
    }
    CHECK(positive && negative);
    CHECK(changes >= 1);

    /* Reset while channel 0 is enabled after a discarded-audio advance. */
    CHECK(gx4000_reset(machine));
    CHECK(gx4000_advance(machine, (uint32_t)loud));
    CHECK(gx4000_diagnostic_ay_volume_a(machine) == 15);
    CHECK(gx4000_reset(machine));
    size_t first, second;
    CHECK(gx4000_advance_audio(machine, DMA_CAPTURE_TICKS, replay, PCM_CAPACITY, &first));
    CHECK(first == count && memcmp(pcm, replay, count * sizeof(*pcm)) == 0);
    CHECK(gx4000_reset(machine));
    const uint32_t split = (uint32_t)loud + 1;
    CHECK(gx4000_advance_audio(machine, split, replay, PCM_CAPACITY, &first));
    CHECK(gx4000_advance_audio(machine, DMA_CAPTURE_TICKS - split, replay + first,
                               PCM_CAPACITY - first, &second));
    CHECK(first + second == count && memcmp(pcm, replay, count * sizeof(*pcm)) == 0);
    gx4000_destroy(machine);
    printf("ASIC DMA verified AY changes at ticks %llu, %llu and %llu with guest stop and resume\n",
           (unsigned long long)loud, (unsigned long long)quiet, (unsigned long long)mute);
}

typedef struct {
    uint16_t line; /* Enabled lines after the segment's first command. */
    uint8_t volume;
} dma_list_change;

/* Expected AY volume changes, written out by hand from the list. The PAUSE 1
 * row at prescaler 255 (segment 2) follows the specification formula and is
 * unmeasured on hardware. */
static const dma_list_change dma_list_first[] = {
    {0, 15}, {2, 12}, {4, 15}, {10, 9}, {13, 15},
    {15, 12}, {16, 9}, {18, 12}, {19, 9}, {21, 12}, {22, 9},
    {24, 15}, {4120, 9}
};
static const dma_list_change dma_list_second[] = {{256, 12}, {769, 0}};
static const dma_list_change dma_list_third[] = {
    {13, 15}, {14, 9}, {28, 15}, {29, 9}, {31, 0}
};

static unsigned dma_list_volume(const uint64_t anchor[DMA_LIST_SEGMENTS], uint64_t tick)
{
    static const struct {
        const dma_list_change *change;
        size_t count;
    } segment[DMA_LIST_SEGMENTS] = {
        {dma_list_first, sizeof(dma_list_first) / sizeof(*dma_list_first)},
        {dma_list_second, sizeof(dma_list_second) / sizeof(*dma_list_second)},
        {dma_list_third, sizeof(dma_list_third) / sizeof(*dma_list_third)}
    };
    unsigned volume = 0;
    for (unsigned s = 0; s < DMA_LIST_SEGMENTS; ++s)
        for (size_t i = 0; anchor[s] != 0 && i < segment[s].count; ++i)
            if (tick >= anchor[s] + (uint64_t)segment[s].change[i].line * DMA_LINE_TICKS)
                volume = segment[s].change[i].volume;
    return volume;
}

typedef struct {
    const uint64_t *anchor;
    uint64_t period_tick;
} dma_list_model;

/* List test: the DMA list's tick-resolved volume timeline, signed by the same
 * 500 Hz tone. */
static int32_t dma_list_at(const void *context, uint64_t tick)
{
    const dma_list_model *model = context;
    const int level = dma_channels_level(dma_list_volume(model->anchor, tick));
    if (level == 0)
        return 0;
    return dma_tone_high(tick, model->period_tick) ? level : -level;
}

static void dma_list_replay(gx4000 *machine, uint32_t split, const int16_t *pcm, size_t count)
{
    enum { PCM_CAPACITY = DMA_LIST_CAPTURE_TICKS * 48 / 4000 };
    int16_t replay[PCM_CAPACITY];
    size_t first, second = 0;
    CHECK(gx4000_reset(machine));
    CHECK(gx4000_advance_audio(machine, split, replay, PCM_CAPACITY, &first));
    if (split < DMA_LIST_CAPTURE_TICKS)
        CHECK(gx4000_advance_audio(machine, DMA_LIST_CAPTURE_TICKS - split, replay + first,
                                   PCM_CAPACITY - first, &second));
    CHECK(first + second == count && memcmp(pcm, replay, count * sizeof(*pcm)) == 0);
}

static void dma_list_native_test(const char *path)
{
    enum { PCM_CAPACITY = DMA_LIST_CAPTURE_TICKS * 48 / 4000 };
    const fixture image = read_fixture(path);
    const fixture generated = make_dma_list_cartridge();
    CHECK(image.size == generated.size && memcmp(image.bytes, generated.bytes, image.size) == 0);
    gx4000 *machine = boot(&image);
    int16_t pcm[PCM_CAPACITY];
    size_t count = 0;
    unsigned marker = 0;
    uint64_t anchor[DMA_LIST_SEGMENTS] = {0};
    uint64_t long_pause_seen = 0, second_marker = 0, third_marker = 0;
    uint64_t period_tick = 0;

    for (uint64_t tick = 1; tick <= DMA_LIST_CAPTURE_TICKS; ++tick) {
        size_t n;
        CHECK(gx4000_advance_audio(machine, 1, pcm + count, PCM_CAPACITY - count, &n));
        count += n;
        const unsigned next_marker = gx4000_diagnostic_ram(machine, DMA_MARKER);
        if (next_marker != marker) {
            CHECK(next_marker == marker + 1 && next_marker <= DMA_LIST_SEGMENTS);
            marker = next_marker;
            anchor[marker - 1] = dma_first_slot(machine, tick);
            if (marker == 2)
                second_marker = tick;
            else if (marker == 3)
                third_marker = tick;
        }
        if (long_pause_seen == 0 && anchor[0] != 0 &&
            gx4000_diagnostic_ram(machine, DMA_LIST_STATUS + 1) != 0xff)
            long_pause_seen = tick;
        const unsigned expected = dma_list_volume(anchor, tick);
        const unsigned actual = gx4000_diagnostic_ay_volume_a(machine);
        if (actual != expected) {
            const unsigned segment = marker != 0 ? marker - 1 : 0;
            fprintf(stderr, "DMA list AY volume at tick %llu (segment %u line %llu): "
                            "got %u, expected %u\n",
                    (unsigned long long)tick, segment + 1,
                    (unsigned long long)((tick - anchor[segment]) / DMA_LINE_TICKS),
                    actual, expected);
            exit(EXIT_FAILURE);
        }
        if (period_tick == 0 && gx4000_diagnostic_ay_register(machine, 0) == 125)
            period_tick = tick;
    }
    CHECK(marker == DMA_LIST_SEGMENTS);
    CHECK(period_tick != 0);
    CHECK(gx4000_diagnostic_ram(machine, DMA_LIST_STATUS) == 1);
    CHECK(gx4000_diagnostic_ram(machine, DMA_LIST_STATUS + 1) == 1);
    CHECK(gx4000_diagnostic_ram(machine, DMA_LIST_STATUS + 2) == 0);
    CHECK(gx4000_diagnostic_ram(machine, DMA_LIST_STATUS + 3) == 0);
    CHECK(gx4000_diagnostic_ram(machine, DMA_LIST_STATUS + 4) == 0);
    /* Status 1 was read inside the long pause. The STOP commands ran on
     * lines 4121 and 770, which the next segment markers follow. */
    CHECK(long_pause_seen > anchor[0] + 25 * DMA_LINE_TICKS &&
          long_pause_seen < anchor[0] + 4120 * DMA_LINE_TICKS);
    CHECK(second_marker > anchor[0] + 4121 * DMA_LINE_TICKS &&
          second_marker < anchor[0] + 4123 * DMA_LINE_TICKS);
    CHECK(third_marker > anchor[1] + 770 * DMA_LINE_TICKS &&
          third_marker < anchor[1] + 772 * DMA_LINE_TICKS);
    CHECK(count == PCM_CAPACITY);

    const dma_list_model model = {anchor, period_tick};
    bool positive = false, negative = false;
    unsigned changes = 0;
    for (size_t i = 0; i < count; ++i) {
        CHECK(pcm[i] == ay_oracle_sample(dma_list_at, &model, i));
        if (dma_list_at(&model, ay_interval_first_tick(i)) !=
            dma_list_at(&model, ay_interval_first_tick(i + 1) - 1))
            ++changes;
        positive |= pcm[i] > 0;
        negative |= pcm[i] < 0;
    }
    CHECK(positive && negative);
    CHECK(changes >= 1);

    /* Reset inside the long pause, then replay whole and in two advances. */
    const uint32_t inside = (uint32_t)(anchor[0] + 1000 * DMA_LINE_TICKS);
    CHECK(gx4000_reset(machine));
    CHECK(gx4000_advance(machine, inside));
    CHECK(gx4000_diagnostic_ay_volume_a(machine) == 15);
    dma_list_replay(machine, DMA_LIST_CAPTURE_TICKS, pcm, count);
    dma_list_replay(machine, inside + 1, pcm, count);

    /* Reset inside the active loop. */
    CHECK(gx4000_reset(machine));
    CHECK(gx4000_advance(machine, (uint32_t)(anchor[0] + 19 * DMA_LINE_TICKS)));
    CHECK(gx4000_diagnostic_ay_volume_a(machine) == 9);
    dma_list_replay(machine, DMA_LIST_CAPTURE_TICKS, pcm, count);
    gx4000_destroy(machine);
    printf("ASIC DMA list verified pause and repeat timing from ticks %llu, %llu and %llu\n",
           (unsigned long long)anchor[0], (unsigned long long)anchor[1],
           (unsigned long long)anchor[2]);
}

typedef struct {
    uint16_t line;
    uint8_t offset;
    uint8_t reg;
    uint8_t value;
} dma_channels_change;

/* Expected AY changes, written out by hand from the lists and the slot rule:
 * a character offset after the HSYNC, first execution at 1 + n for n active
 * channels, then 8 after a LOAD and 1 after anything else. Unmeasured on
 * hardware except for one and three channels with one-cycle instructions. */
static const dma_channels_change dma_channels_stage1[] = {
    {0, 4, 8, 15}, {0, 12, 9, 15}, {2, 2, 8, 12}, {3, 4, 10, 15},
    {5, 3, 9, 12}, {5, 11, 10, 12}, {7, 3, 8, 9}, {7, 11, 9, 9},
    {8, 3, 8, 0}, {8, 11, 9, 15}, {10, 2, 9, 9}, {11, 2, 9, 15},
    {13, 2, 9, 0}
};

static const dma_channels_change dma_channels_stage2[] = {
    {0, 2, 9, 15}, {3, 2, 9, 12}, {5, 2, 9, 9}, {6, 2, 9, 15},
    {8, 2, 9, 9}, {9, 2, 9, 15}, {11, 2, 9, 0}
};
static const dma_channels_change dma_channels_stage3[] = {
    {0, 3, 8, 15}, {2, 2, 8, 12}, {3, 4, 10, 15}, {5, 2, 10, 12},
    {7, 2, 8, 9}, {8, 2, 8, 0}
};

static uint8_t dma_channels_seen[3][DMA_CHANNELS_CAPTURE_TICKS + 1];
static uint8_t dma_channels_want[3][DMA_CHANNELS_CAPTURE_TICKS + 1];
static uint64_t dma_channels_edge[DMA_CHANNELS_MARKERS + 1];
static uint64_t dma_channels_marker_tick[DMA_CHANNELS_MARKERS + 1];

static void dma_channels_apply(unsigned stage, const dma_channels_change *change)
{
    const uint64_t tick = dma_channels_edge[stage] +
                          (uint64_t)change->line * DMA_LINE_TICKS + 4u * change->offset;
    CHECK(change->reg >= 8 && change->reg <= 10 && tick <= DMA_CHANNELS_CAPTURE_TICKS);
    for (uint64_t t = tick; t <= DMA_CHANNELS_CAPTURE_TICKS; ++t)
        dma_channels_want[change->reg - 8][t] = change->value;
}

static void dma_channels_table(unsigned stage, const dma_channels_change *table, size_t count)
{
    for (size_t i = 0; i < count; ++i)
        dma_channels_apply(stage, &table[i]);
}

static int dma_channels_level(unsigned volume)
{
    switch (volume) {
    case 0: return 0;
    case 7: return 240;
    case 8: return 350;
    case 9: return 510;
    case 10: return 745;
    case 11: return 1088;
    case 12: return 1587;
    case 13: return 2316;
    case 14: return 3379;
    case 15: return 4930;
    default: CHECK(false); return 0;
    }
}

/* Three channels, every mixer input held high, so each tick's mix is the sum
 * of the three current levels and has no sign. */
static int32_t dma_channels_at(const void *context, uint64_t tick)
{
    (void)context;
    return dma_channels_level(dma_channels_want[0][tick]) +
           dma_channels_level(dma_channels_want[1][tick]) +
           dma_channels_level(dma_channels_want[2][tick]);
}

/* Stage 4: the CPU stops channel 1 between lines l5 and l6 while the others
 * play. The expectation uses the list contents, the observed marker edges and
 * the literal character offsets for one, two and three active LOAD channels. */
static void dma_channels_stage4(uint32_t *stop_before, uint32_t *stop_after)
{
    static const uint8_t offset[4][3] = {{0, 0, 0}, {2, 0, 0}, {3, 11, 0}, {4, 12, 20}};
    const uint64_t edge4 = dma_channels_edge[4];
    CHECK((dma_channels_edge[5] - edge4) % DMA_LINE_TICKS == 0);
    CHECK((dma_channels_edge[6] - edge4) % DMA_LINE_TICKS == 0);
    const uint32_t l5 = (uint32_t)((dma_channels_edge[5] - edge4) / DMA_LINE_TICKS);
    const uint32_t l6 = (uint32_t)((dma_channels_edge[6] - edge4) / DMA_LINE_TICKS);
    /* The oracle holds only while the disable and enable land well inside
     * lines and the stops come in the order 2, 1, 0. */
    CHECK(l5 >= 8 && l6 - l5 >= 8 && l6 - l5 <= 16);
    *stop_before = l5;
    *stop_after = l6;
    unsigned next[3] = {0, 0, 0};
    bool stopped[3] = {false, false, false};
    uint32_t stop_line[3] = {0, 0, 0};
    for (uint32_t line = 0; line < 100; ++line) {
        bool on[3];
        unsigned active = 0;
        for (unsigned c = 0; c < 3; ++c) {
            on[c] = !stopped[c] && (c != 1 || line < l5 || line >= l6);
            active += on[c];
        }
        unsigned rank = 0;
        bool stop_seen = false;
        for (unsigned c = 0; c < 3; ++c) {
            if (!on[c])
                continue;
            if (next[c] < dma_channels_loads[c]) {
                /* The all-LOAD offsets hold only if no STOP ran before it. */
                CHECK(!stop_seen);
                const dma_channels_change change = {
                    (uint16_t)line, offset[active][rank], (uint8_t)(8 + c),
                    dma_channels_cycle[c][next[c] % 4]
                };
                dma_channels_apply(4, &change);
            } else {
                stopped[c] = true;
                stop_line[c] = line;
                stop_seen = true;
            }
            ++next[c];
            ++rank;
        }
    }
    CHECK(stopped[0] && stopped[1] && stopped[2]);
    CHECK(stop_line[2] < stop_line[1] && stop_line[1] < stop_line[0]);
    CHECK(l6 < stop_line[2]);
}

static void dma_channels_replay(gx4000 *machine, uint32_t split, const int16_t *pcm, size_t count)
{
    enum { PCM_CAPACITY = DMA_CHANNELS_CAPTURE_TICKS * 48 / 4000 };
    static int16_t replay[PCM_CAPACITY];
    size_t first, second = 0;
    CHECK(gx4000_reset(machine));
    CHECK(gx4000_advance_audio(machine, split, replay, PCM_CAPACITY, &first));
    if (split < DMA_CHANNELS_CAPTURE_TICKS)
        CHECK(gx4000_advance_audio(machine, DMA_CHANNELS_CAPTURE_TICKS - split, replay + first,
                                   PCM_CAPACITY - first, &second));
    CHECK(first + second == count && memcmp(pcm, replay, count * sizeof(*pcm)) == 0);
}

static void dma_channels_native_test(const char *path)
{
    enum { PCM_CAPACITY = DMA_CHANNELS_CAPTURE_TICKS * 48 / 4000 };
    static int16_t pcm[PCM_CAPACITY];
    const fixture image = read_fixture(path);
    const fixture generated = make_dma_channels_cartridge();
    CHECK(image.size == generated.size && memcmp(image.bytes, generated.bytes, image.size) == 0);
    gx4000 *machine = boot(&image);
    size_t count = 0;
    unsigned marker = 0;

    /* Pass 1: record the machine. The stage edge is the HSYNC that follows
     * each marker, so the live CRTC column has to be read at the marker. */
    for (uint64_t tick = 1; tick <= DMA_CHANNELS_CAPTURE_TICKS; ++tick) {
        size_t n;
        CHECK(gx4000_advance_audio(machine, 1, pcm + count, PCM_CAPACITY - count, &n));
        count += n;
        for (unsigned r = 0; r < 3; ++r)
            dma_channels_seen[r][tick] = gx4000_diagnostic_ay_register(machine, 8 + r);
        const unsigned next_marker = gx4000_diagnostic_ram(machine, DMA_MARKER);
        if (next_marker != marker) {
            CHECK(next_marker == marker + 1 && next_marker <= DMA_CHANNELS_MARKERS);
            marker = next_marker;
            dma_channels_marker_tick[marker] = tick;
            dma_channels_edge[marker] = dma_first_slot(machine, tick) - 8;
        }
    }
    CHECK(marker == DMA_CHANNELS_MARKERS && count == PCM_CAPACITY);

    /* Pass 2: the literal tables and every tick. */
    dma_channels_table(1, dma_channels_stage1, sizeof(dma_channels_stage1) / sizeof(*dma_channels_stage1));
    dma_channels_table(2, dma_channels_stage2, sizeof(dma_channels_stage2) / sizeof(*dma_channels_stage2));
    dma_channels_table(3, dma_channels_stage3, sizeof(dma_channels_stage3) / sizeof(*dma_channels_stage3));
    /* The disabling and enabling writes follow their marker by 24 ticks. Keep
     * the next HSYNC clear of them, and the disable after every slot. */
    for (unsigned m = 4; m <= 6; ++m)
        CHECK(dma_channels_edge[m] >= dma_channels_marker_tick[m] + 24 + 8);
    CHECK(dma_channels_edge[5] <= dma_channels_marker_tick[5] + 24 + 160);
    uint32_t l5, l6;
    dma_channels_stage4(&l5, &l6);
    for (uint64_t tick = 1; tick <= DMA_CHANNELS_CAPTURE_TICKS; ++tick)
        for (unsigned r = 0; r < 3; ++r)
            if (dma_channels_seen[r][tick] != dma_channels_want[r][tick]) {
                unsigned stage = 0;
                for (unsigned s = 1; s <= DMA_CHANNELS_MARKERS; ++s)
                    if (dma_channels_edge[s] <= tick)
                        stage = s;
                fprintf(stderr, "DMA channels tick %llu (stage %u line %llu): register %u "
                                "got %u, expected %u\n",
                        (unsigned long long)tick, stage,
                        (unsigned long long)(stage == 0 ? 0 : (tick - dma_channels_edge[stage]) / DMA_LINE_TICKS),
                        8 + r, (unsigned)dma_channels_seen[r][tick],
                        (unsigned)dma_channels_want[r][tick]);
                exit(EXIT_FAILURE);
            }
    static const uint8_t status[DMA_CHANNELS_STATUS_BYTES] = {
        7, 3, 2, 0, 2, 0, 5, 0, 5, 7, 0
    };
    for (unsigned i = 0; i < DMA_CHANNELS_STATUS_BYTES; ++i)
        CHECK(gx4000_diagnostic_ram(machine, (uint16_t)(DMA_CHANNELS_STATUS + i)) == status[i]);

    bool varied = false;
    unsigned changes = 0;
    for (size_t i = 0; i < count; ++i) {
        CHECK(pcm[i] == ay_oracle_sample(dma_channels_at, NULL, i));
        if (dma_channels_at(NULL, ay_interval_first_tick(i)) !=
            dma_channels_at(NULL, ay_interval_first_tick(i + 1) - 1))
            ++changes;
        varied |= pcm[i] != pcm[0];
    }
    CHECK(varied);
    CHECK(changes >= 1);

    /* Reset while channels 0 and 1 are both inside a pause. */
    const uint32_t inside = (uint32_t)(dma_channels_edge[1] + 4 * DMA_LINE_TICKS + 100);
    CHECK(gx4000_reset(machine));
    CHECK(gx4000_advance(machine, inside));
    for (unsigned r = 0; r < 3; ++r)
        CHECK(gx4000_diagnostic_ay_register(machine, 8 + r) == dma_channels_want[r][inside]);
    dma_channels_replay(machine, DMA_CHANNELS_CAPTURE_TICKS, pcm, count);
    dma_channels_replay(machine, inside + 1, pcm, count);

    /* Reset in stage 4 while channel 1 is stopped. */
    const uint32_t stopped = (uint32_t)(dma_channels_edge[4] + (uint64_t)(l5 + 2) * DMA_LINE_TICKS);
    CHECK(gx4000_reset(machine));
    CHECK(gx4000_advance(machine, stopped));
    for (unsigned r = 0; r < 3; ++r)
        CHECK(gx4000_diagnostic_ay_register(machine, 8 + r) == dma_channels_want[r][stopped]);
    dma_channels_replay(machine, DMA_CHANNELS_CAPTURE_TICKS, pcm, count);
    dma_channels_replay(machine, stopped + 1, pcm, count);
    CHECK(l6 > l5 + 2);
    gx4000_destroy(machine);
    printf("ASIC DMA channels verified three lists from tick %llu, a mid-play stop at line %u "
           "and restart at line %u, %zu PCM samples\n",
           (unsigned long long)dma_channels_edge[1], l5, l6, count);
}

/* The device test uses only the public asic.h functions. One line is one
 * HSYNC followed by two character clocks, and line 0 runs the first command. */
enum { DMA_A = 0x0801, DMA_B = 0x0802, DMA_C = 0x0803, DMA_NO_LOAD = -1 };

static gx4000_asic dma_device;
static uint8_t dma_ram[65536];

typedef struct {
    uint32_t line;
    int load;
} dma_event;

#define COUNT(array) (sizeof(array) / sizeof(*(array)))

static void dma_state_enable(bool enable)
{
    gx4000_asic_write(&dma_device, 0x6c0f, enable);
}

static void dma_state_start(const uint16_t *list, size_t count, uint8_t prescaler)
{
    memset(&dma_device, 0, sizeof(dma_device));
    memset(dma_ram, 0, sizeof(dma_ram));
    for (size_t i = 0; i < count; ++i) {
        dma_ram[0x4000 + 2 * i] = (uint8_t)list[i];
        dma_ram[0x4001 + 2 * i] = (uint8_t)(list[i] >> 8);
    }
    gx4000_asic_write(&dma_device, 0x6c00, 0);
    gx4000_asic_write(&dma_device, 0x6c01, 0x40);
    gx4000_asic_write(&dma_device, 0x6c02, prescaler);
    dma_state_enable(true);
}

static bool dma_state_active(void)
{
    return (gx4000_asic_read(&dma_device, 0x6c0f) & 1) != 0;
}

static int dma_state_line(void)
{
    int result = DMA_NO_LOAD;
    gx4000_asic_dma_hsync(&dma_device);
    for (unsigned character = 0; character < 2; ++character) {
        uint16_t load;
        if (gx4000_asic_dma_clock(&dma_device, dma_ram, &load)) {
            CHECK(result == DMA_NO_LOAD);
            result = load;
        }
    }
    return result;
}

static void dma_state_check(const char *name, uint32_t line, int expected, bool active)
{
    const int load = dma_state_line();
    if (load != expected || dma_state_active() != active) {
        fprintf(stderr, "DMA state %s, line %lu: got load %d active %d, expected %d and %d\n",
                name, (unsigned long)line, load, dma_state_active(), expected, active);
        exit(EXIT_FAILURE);
    }
}

/* Run lines with exactly the listed loads. The channel stays active on every
 * line, except that STOP on the last line clears it when stops is set. */
static void dma_state_expect(const char *name, uint32_t lines, const dma_event *event,
                             size_t count, bool stops)
{
    size_t next = 0;
    for (uint32_t line = 0; line < lines; ++line) {
        int expected = DMA_NO_LOAD;
        if (next < count && event[next].line == line)
            expected = event[next++].load;
        dma_state_check(name, line, expected, !stops || line + 1 < lines);
    }
    CHECK(next == count);
}

static void dma_state_idle(const char *name, uint32_t lines)
{
    for (uint32_t line = 0; line < lines; ++line)
        dma_state_check(name, line, DMA_NO_LOAD, false);
}

static void dma_state_pause(const char *name, uint16_t pause, uint8_t prescaler,
                            uint32_t next_line)
{
    const uint16_t list[] = {pause, DMA_A, 0x4020};
    const dma_event event = {next_line, DMA_A};
    dma_state_start(list, COUNT(list), prescaler);
    dma_state_expect(name, next_line + 1, &event, 1, false);
    dma_state_check(name, next_line + 1, DMA_NO_LOAD, false);
}

/* PAUSE 6, then write 6C02h after the given line. */
static void dma_state_rewrite(const char *name, uint8_t prescaler, uint32_t after,
                              uint8_t value, uint32_t next_line)
{
    const uint16_t list[] = {0x1006, DMA_A, 0x4020};
    const dma_event event = {next_line - after - 1, DMA_A};
    dma_state_start(list, COUNT(list), prescaler);
    dma_state_expect(name, after + 1, NULL, 0, false);
    gx4000_asic_write(&dma_device, 0x6c02, value);
    dma_state_expect(name, next_line - after, &event, 1, false);
}

/* Multi-channel device cases. One observed line is one HSYNC followed by 24
 * character clocks; a hit is the character (1 is the first clock after the
 * HSYNC) at which a LOAD returned, and the status is the 6C0Fh read after the
 * line. Every expectation is a literal worked out from the slot rule: with n
 * active channels the first one runs at character 1 + n, the next 8 after a
 * LOAD and 1 after anything else. Channel c reads its list at 4000h + 100h * c
 * and every other word is STOP. */
typedef struct {
    const uint16_t *word;
    size_t count;
} dma_list;

typedef struct {
    uint16_t line;
    uint8_t character;
    uint16_t load;
} dma_hit;

typedef struct {
    uint16_t line; /* From this line on, until the next entry. */
    uint8_t status;
} dma_status;

typedef struct {
    bool used;
    uint32_t line;
    unsigned after; /* Clocks of that line before the write. */
    uint16_t address;
    uint8_t value;
} dma_hook;

static uint32_t dma_multi_line_number;
static dma_hook dma_hooks[4];

#define LIST(array) {(array), COUNT(array)}
#define NONE {NULL, 0}

static void dma_multi_start(const dma_list list[3], const uint8_t prescaler[3], uint8_t mask)
{
    memset(&dma_device, 0, sizeof(dma_device));
    memset(dma_hooks, 0, sizeof(dma_hooks));
    dma_multi_line_number = 0;
    for (size_t i = 0; i < sizeof(dma_ram); i += 2) {
        dma_ram[i] = 0x20;
        dma_ram[i + 1] = 0x40;
    }
    for (unsigned c = 0; c < 3; ++c) {
        const uint16_t base = (uint16_t)(0x4000 + 0x100 * c);
        for (size_t i = 0; i < list[c].count; ++i) {
            dma_ram[base + 2 * i] = (uint8_t)list[c].word[i];
            dma_ram[base + 2 * i + 1] = (uint8_t)(list[c].word[i] >> 8);
        }
        gx4000_asic_write(&dma_device, (uint16_t)(0x6c00 + 4 * c), 0);
        gx4000_asic_write(&dma_device, (uint16_t)(0x6c01 + 4 * c), (uint8_t)(base >> 8));
        gx4000_asic_write(&dma_device, (uint16_t)(0x6c02 + 4 * c), prescaler[c]);
    }
    gx4000_asic_write(&dma_device, 0x6c0f, mask);
}

static void dma_multi_at(unsigned slot, uint32_t line, unsigned after, uint16_t address,
                         uint8_t value)
{
    dma_hooks[slot] = (dma_hook){true, line, after, address, value};
}

static void dma_multi_hooks(uint32_t line, unsigned after)
{
    for (unsigned i = 0; i < COUNT(dma_hooks); ++i)
        if (dma_hooks[i].used && dma_hooks[i].line == line && dma_hooks[i].after == after)
            gx4000_asic_write(&dma_device, dma_hooks[i].address, dma_hooks[i].value);
}

static void dma_multi_run(const char *name, uint32_t until, const dma_hit *hit, size_t hits,
                          const dma_status *status, size_t statuses)
{
    while (dma_multi_line_number < until) {
        const uint32_t line = dma_multi_line_number++;
        dma_hit got[4] = {{0, 0, 0}}, want[4] = {{0, 0, 0}};
        size_t got_count = 0, want_count = 0;
        gx4000_asic_dma_hsync(&dma_device);
        dma_multi_hooks(line, 0);
        for (unsigned character = 1; character <= 24; ++character) {
            uint16_t load;
            if (gx4000_asic_dma_clock(&dma_device, dma_ram, &load)) {
                CHECK(got_count < COUNT(got));
                got[got_count++] = (dma_hit){(uint16_t)line, (uint8_t)character, load};
            }
            dma_multi_hooks(line, character);
        }
        for (size_t i = 0; i < hits; ++i)
            if (hit[i].line == line) {
                CHECK(want_count < COUNT(want));
                want[want_count++] = hit[i];
            }
        uint8_t expected = 0xff;
        for (size_t i = 0; i < statuses; ++i)
            if (status[i].line <= line)
                expected = status[i].status;
        const uint8_t actual = gx4000_asic_read(&dma_device, 0x6c0f);
        bool same = got_count == want_count && actual == expected;
        for (size_t i = 0; same && i < got_count; ++i)
            same = got[i].character == want[i].character && got[i].load == want[i].load;
        if (!same) {
            fprintf(stderr, "DMA channels state %s, line %lu: got status %u and %zu loads",
                    name, (unsigned long)line, actual, got_count);
            for (size_t i = 0; i < got_count; ++i)
                fprintf(stderr, " (%u, %04X)", got[i].character, got[i].load);
            fprintf(stderr, ", expected status %u and %zu loads", expected, want_count);
            for (size_t i = 0; i < want_count; ++i)
                fprintf(stderr, " (%u, %04X)", want[i].character, want[i].load);
            fputc('\n', stderr);
            exit(EXIT_FAILURE);
        }
    }
}

static void dma_multi_case(const char *name, const dma_list list[3], const uint8_t prescaler[3],
                           uint8_t mask, uint32_t lines, const dma_hit *hit, size_t hits,
                           const dma_status *status, size_t statuses)
{
    dma_multi_start(list, prescaler, mask);
    dma_multi_run(name, lines, hit, hits, status, statuses);
}

#define RUN(name, lines, hit, st) \
    dma_multi_run(name, lines, hit, COUNT(hit), st, COUNT(st))

static void dma_multi_write(uint16_t address, uint8_t value)
{
    gx4000_asic_write(&dma_device, address, value);
}

/* The Phase 13 disabled-pause and disabled-write cases on channel 1 or 2. */
static void dma_multi_disabled(const char *name, unsigned channel)
{
    static const uint8_t zero[3] = {0, 0, 0};
    const uint16_t word = (uint16_t)(0x0810 + 0x100 * channel);
    const uint16_t words[] = {0x1002, word, 0x4020};
    const dma_list none[3] = {NONE, NONE, NONE};
    dma_list list[3];
    memcpy(list, none, sizeof(list));
    list[channel] = (dma_list)LIST(words);
    uint8_t prescaler[3];
    memcpy(prescaler, zero, sizeof(prescaler));
    prescaler[channel] = 3;
    const uint8_t bit = (uint8_t)(1u << channel);
    const uint16_t prescaler_address = (uint16_t)(0x6c02 + 4 * channel);
    const dma_hit pause_hit[] = {{18, 2, word}};
    const dma_status pause_status[] = {{0, bit}, {3, 0}, {13, bit}};
    dma_multi_start(list, prescaler, bit);
    dma_multi_run(name, 3, pause_hit, COUNT(pause_hit), pause_status, COUNT(pause_status));
    dma_multi_write(0x6c0f, 0);
    dma_multi_run(name, 13, pause_hit, COUNT(pause_hit), pause_status, COUNT(pause_status));
    dma_multi_write(0x6c0f, bit);
    dma_multi_run(name, 19, pause_hit, COUNT(pause_hit), pause_status, COUNT(pause_status));

    const dma_hit write_hit[] = {{9, 2, word}};
    const dma_status write_status[] = {{0, bit}, {2, 0}, {3, bit}};
    dma_multi_start(list, prescaler, bit);
    dma_multi_run(name, 2, write_hit, COUNT(write_hit), write_status, COUNT(write_status));
    dma_multi_write(0x6c0f, 0);
    dma_multi_write(prescaler_address, 3);
    dma_multi_run(name, 3, write_hit, COUNT(write_hit), write_status, COUNT(write_status));
    dma_multi_write(0x6c0f, bit);
    dma_multi_run(name, 10, write_hit, COUNT(write_hit), write_status, COUNT(write_status));

    const dma_hit same_hit[] = {{8, 2, word}};
    const dma_status same_status[] = {{0, bit}};
    dma_multi_start(list, prescaler, bit);
    dma_multi_run(name, 2, same_hit, COUNT(same_hit), same_status, COUNT(same_status));
    dma_multi_write(0x6c0f, 0);
    dma_multi_write(prescaler_address, 3);
    dma_multi_write(0x6c0f, bit);
    dma_multi_run(name, 9, same_hit, COUNT(same_hit), same_status, COUNT(same_status));
}

static void dma_multi_test(void)
{
    static const uint8_t zero[3] = {0, 0, 0};
    static const uint16_t stop[] = {0x4020};

    /* Three channels, every word a LOAD, then STOP. */
    {
        static const uint16_t a[] = {0x0810, 0x0811, 0x4020}, b[] = {0x0910, 0x0911, 0x4020},
                              c[] = {0x0a10, 0x0a11, 0x4020};
        static const dma_list list[3] = {LIST(a), LIST(b), LIST(c)};
        static const dma_hit hit[] = {{0, 4, 0x0810}, {0, 12, 0x0910}, {0, 20, 0x0a10},
                                      {1, 4, 0x0811}, {1, 12, 0x0911}, {1, 20, 0x0a11}};
        static const dma_status st[] = {{0, 7}, {2, 0}};
        dma_multi_case("three loads", list, zero, 7, 3, hit, COUNT(hit), st, COUNT(st));
    }

    /* A no-op takes 1 character, a LOAD 8, whichever channel runs it. */
    {
        static const uint16_t nop[] = {0x4000, 0x4020}, l1[] = {0x0910, 0x4020},
                              l0[] = {0x0810, 0x4020}, l2[] = {0x0a10, 0x4020};
        static const dma_status st[] = {{0, 7}, {1, 0}};
        static const dma_list middle[3] = {LIST(nop), LIST(l1), LIST(nop)};
        static const dma_hit middle_hit[] = {{0, 5, 0x0910}};
        dma_multi_case("no-op, LOAD, no-op", middle, zero, 7, 2, middle_hit, COUNT(middle_hit),
                       st, COUNT(st));
        static const dma_list outer[3] = {LIST(l0), LIST(nop), LIST(l2)};
        static const dma_hit outer_hit[] = {{0, 4, 0x0810}, {0, 13, 0x0a10}};
        dma_multi_case("LOAD, no-op, LOAD", outer, zero, 7, 2, outer_hit, COUNT(outer_hit),
                       st, COUNT(st));

        /* Two channels: their slots are 3 and then 4 or 11. */
        static const dma_status two_01[] = {{0, 3}, {1, 0}}, two_02[] = {{0, 5}, {1, 0}},
                                two_12[] = {{0, 6}, {1, 0}};
        static const dma_list n01[3] = {LIST(nop), LIST(l1), NONE};
        static const dma_hit n01_hit[] = {{0, 4, 0x0910}};
        dma_multi_case("channels 0 and 1, no-op then LOAD", n01, zero, 3, 2, n01_hit,
                       COUNT(n01_hit), two_01, COUNT(two_01));
        static const dma_list l02[3] = {LIST(l0), NONE, LIST(l2)};
        static const dma_hit l02_hit[] = {{0, 3, 0x0810}, {0, 11, 0x0a10}};
        dma_multi_case("channels 0 and 2, LOAD, LOAD", l02, zero, 5, 2, l02_hit,
                       COUNT(l02_hit), two_02, COUNT(two_02));
        static const dma_list n12[3] = {NONE, LIST(nop), LIST(l2)};
        static const dma_hit n12_hit[] = {{0, 4, 0x0a10}};
        dma_multi_case("channels 1 and 2, no-op then LOAD", n12, zero, 6, 2, n12_hit,
                       COUNT(n12_hit), two_12, COUNT(two_12));
        static const dma_list l01[3] = {LIST(l0), LIST(l1), NONE};
        static const dma_hit l01_hit[] = {{0, 3, 0x0810}, {0, 11, 0x0910}};
        dma_multi_case("channels 0 and 1, LOAD, LOAD", l01, zero, 3, 2, l01_hit,
                       COUNT(l01_hit), two_01, COUNT(two_01));

        /* One channel alone runs at character 2 whichever it is. */
        static const dma_list only1[3] = {NONE, LIST(l1), NONE}, only2[3] = {NONE, NONE, LIST(l2)};
        static const dma_hit only1_hit[] = {{0, 2, 0x0910}}, only2_hit[] = {{0, 2, 0x0a10}};
        static const dma_status one_1[] = {{0, 2}, {1, 0}}, one_2[] = {{0, 4}, {1, 0}};
        dma_multi_case("channel 1 alone", only1, zero, 2, 2, only1_hit, COUNT(only1_hit),
                       one_1, COUNT(one_1));
        dma_multi_case("channel 2 alone", only2, zero, 4, 2, only2_hit, COUNT(only2_hit),
                       one_2, COUNT(one_2));
    }

    /* A paused channel takes no slot and is not counted. */
    {
        static const uint16_t a[] = {0x0810, 0x0811, 0x0812, 0x4020},
                              b[] = {0x1002, 0x0910, 0x4020},
                              c[] = {0x0a10, 0x0a11, 0x0a12, 0x4020};
        static const dma_list list[3] = {LIST(a), LIST(b), LIST(c)};
        static const uint8_t slow[3] = {0, 255, 0};
        static const dma_hit hit[] = {{0, 4, 0x0810}, {0, 13, 0x0a10}, {1, 3, 0x0811},
                                      {1, 11, 0x0a11}, {2, 3, 0x0812}, {2, 11, 0x0a12}};
        static const dma_status st[] = {{0, 7}};
        dma_multi_case("paused channel 1", list, slow, 7, 3, hit, COUNT(hit), st, COUNT(st));
    }

    /* A channel whose pause ends on a line takes a slot on that line. */
    {
        static const uint16_t a[] = {0x0810, 0x0811, 0x0812, 0x4020},
                              b[] = {0x1001, 0x0910, 0x4020},
                              c[] = {0x0a10, 0x0a11, 0x0a12, 0x4020};
        static const dma_list list[3] = {LIST(a), LIST(b), LIST(c)};
        static const dma_hit hit[] = {{0, 4, 0x0810}, {0, 13, 0x0a10}, {1, 4, 0x0811},
                                      {1, 12, 0x0910}, {1, 20, 0x0a11}, {2, 4, 0x0812},
                                      {2, 13, 0x0a12}};
        static const dma_status st[] = {{0, 7}, {2, 5}};
        dma_multi_case("pause ends on a line", list, zero, 7, 3, hit, COUNT(hit), st, COUNT(st));
    }

    /* PAUSE 2 on every channel, prescalers 0, 1 and 2. */
    {
        static const uint16_t a[] = {0x1002, 0x0810, 0x4020}, b[] = {0x1002, 0x0910, 0x4020},
                              c[] = {0x1002, 0x0a10, 0x4020};
        static const dma_list list[3] = {LIST(a), LIST(b), LIST(c)};
        static const uint8_t pre[3] = {0, 1, 2};
        static const dma_hit hit[] = {{2, 2, 0x0810}, {4, 2, 0x0910}, {6, 2, 0x0a10}};
        static const dma_status st[] = {{0, 7}, {3, 6}, {5, 4}, {7, 0}};
        dma_multi_case("three prescalers", list, pre, 7, 8, hit, COUNT(hit), st, COUNT(st));
    }

    /* A prescaler write on channel 1 leaves channels 0 and 2 alone. */
    {
        static const uint16_t a[] = {0x1006, 0x0810, 0x4020}, b[] = {0x1006, 0x0910, 0x4020},
                              c[] = {0x1006, 0x0a10, 0x4020};
        static const dma_list list[3] = {LIST(a), LIST(b), LIST(c)};
        static const uint8_t pre[3] = {5, 5, 5};
        static const dma_hit hit[] = {{33, 2, 0x0910}, {36, 3, 0x0810}, {36, 11, 0x0a10}};
        static const dma_status st[] = {{0, 7}, {34, 5}, {37, 0}};
        dma_multi_start(list, pre, 7);
        dma_multi_run("prescaler write on channel 1", 3, hit, COUNT(hit), st, COUNT(st));
        dma_multi_write(0x6c06, 5);
        dma_multi_run("prescaler write on channel 1", 38, hit, COUNT(hit), st, COUNT(st));
    }

    /* STOP first on each channel in turn, the others run no-op, no-op, STOP. */
    for (unsigned c = 0; c < 3; ++c) {
        static const uint16_t run[] = {0x4000, 0x4000, 0x4020};
        const dma_list list[3] = {c == 0 ? (dma_list)LIST(stop) : (dma_list)LIST(run),
                                  c == 1 ? (dma_list)LIST(stop) : (dma_list)LIST(run),
                                  c == 2 ? (dma_list)LIST(stop) : (dma_list)LIST(run)};
        const dma_status st[] = {{0, (uint8_t)(7 & ~(1u << c))}, {2, 0}};
        dma_multi_case("STOP on one channel", list, zero, 7, 3, NULL, 0, st, COUNT(st));
    }

    /* Registers with no function change nothing, before or during play. */
    {
        static const uint16_t a[] = {0x1002, 0x0810, 0x4020}, b[] = {0x1002, 0x0910, 0x4020},
                              c[] = {0x1002, 0x0a10, 0x4020};
        static const dma_list list[3] = {LIST(a), LIST(b), LIST(c)};
        static const uint8_t pre[3] = {2, 2, 2};
        static const dma_hit hit[] = {{6, 4, 0x0810}, {6, 12, 0x0910}, {6, 20, 0x0a10}};
        static const dma_status st[] = {{0, 7}, {7, 0}};
        static const uint16_t unused[] = {0x6c03, 0x6c07, 0x6c0b, 0x6c0c, 0x6c0d, 0x6c0e};
        dma_multi_start(list, pre, 7);
        for (uint32_t line = 0; line < 8; ++line) {
            for (size_t i = 0; i < COUNT(unused); ++i)
                dma_multi_write(unused[i], 0xff);
            dma_multi_run("unused registers", line + 1, hit, COUNT(hit), st, COUNT(st));
        }
    }

    /* The mask reads back its low three bits only; 6C04h reads as unmapped. */
    memset(&dma_device, 0, sizeof(dma_device));
    dma_multi_write(0x6c0f, 0xff);
    CHECK(gx4000_asic_read(&dma_device, 0x6c0f) == 7);
    dma_multi_write(0x6c0f, 0x78);
    CHECK(gx4000_asic_read(&dma_device, 0x6c0f) == 0);
    dma_multi_write(0x6c0f, 0x05);
    CHECK(gx4000_asic_read(&dma_device, 0x6c0f) == 5);
    CHECK(gx4000_asic_read(&dma_device, 0x6c04) == 0xff);

    /* Disable channel 0 after the HSYNC and before its slot, then enable it. */
    {
        static const uint16_t a[] = {0x0810, 0x0811, 0x4020}, b[] = {0x0910, 0x0911, 0x4020},
                              c[] = {0x0a10, 0x0a11, 0x4020};
        static const dma_list list[3] = {LIST(a), LIST(b), LIST(c)};
        static const dma_hit hit[] = {{0, 4, 0x0910}, {0, 12, 0x0a10}, {1, 4, 0x0810},
                                      {1, 12, 0x0911}, {1, 20, 0x0a11}};
        static const dma_status st[] = {{0, 6}, {1, 7}};
        dma_multi_start(list, zero, 7);
        dma_multi_at(0, 0, 0, 0x6c0f, 6);
        dma_multi_run("disable before the slot", 1, hit, COUNT(hit), st, COUNT(st));
        dma_multi_write(0x6c0f, 7);
        dma_multi_run("enable again", 2, hit, COUNT(hit), st, COUNT(st));

        /* Disable channel 1 after channel 0 ran; channel 2 takes its slot. */
        static const dma_hit later[] = {{0, 4, 0x0810}, {0, 12, 0x0a10}};
        static const dma_status later_status[] = {{0, 5}};
        dma_multi_start(list, zero, 7);
        dma_multi_at(0, 0, 5, 0x6c0f, 5);
        dma_multi_run("disable the middle channel", 1, later, COUNT(later), later_status,
                      COUNT(later_status));

        /* Disable every pending channel after channel 0 ran. */
        static const dma_hit last[] = {{0, 4, 0x0810}, {1, 2, 0x0811}};
        static const dma_status last_status[] = {{0, 1}, {2, 0}};
        dma_multi_start(list, zero, 7);
        dma_multi_at(0, 0, 5, 0x6c0f, 1);
        dma_multi_run("disable the last pending channels", 3, last, COUNT(last), last_status,
                      COUNT(last_status));

        /* Disable everything after the HSYNC. */
        static const dma_hit none_hit[] = {{1, 4, 0x0810}, {1, 12, 0x0910}, {1, 20, 0x0a10}};
        static const dma_status none_status[] = {{0, 0}, {1, 7}};
        dma_multi_start(list, zero, 7);
        dma_multi_at(0, 0, 0, 0x6c0f, 0);
        dma_multi_run("disable all", 1, none_hit, COUNT(none_hit), none_status, COUNT(none_status));
        dma_multi_write(0x6c0f, 7);
        dma_multi_run("enable all", 2, none_hit, COUNT(none_hit), none_status, COUNT(none_status));

        /* Writing the same mask again, in any slot, changes nothing. */
        static const dma_hit same_hit[] = {{0, 4, 0x0810}, {0, 12, 0x0910}, {0, 20, 0x0a10},
                                           {1, 4, 0x0811}, {1, 12, 0x0911}, {1, 20, 0x0a11}};
        static const dma_status same_status[] = {{0, 7}, {2, 0}};
        dma_multi_start(list, zero, 7);
        dma_multi_at(0, 0, 0, 0x6c0f, 7);
        dma_multi_at(1, 0, 6, 0x6c0f, 7);
        dma_multi_at(2, 1, 0, 0x6c0f, 7);
        dma_multi_at(3, 1, 13, 0x6c0f, 7);
        dma_multi_run("mask rewrite", 3, same_hit, COUNT(same_hit), same_status,
                      COUNT(same_status));
    }

    /* Writing the enable bit again does not cut a pause short. */
    {
        static const uint16_t a[] = {0x1003, 0x0810, 0x4020};
        static const dma_list list[3] = {LIST(a), NONE, NONE};
        static const uint8_t pre[3] = {5, 0, 0};
        static const dma_hit hit[] = {{18, 2, 0x0810}};
        static const dma_status st[] = {{0, 1}, {19, 0}};
        dma_multi_start(list, pre, 1);
        for (uint32_t line = 0; line < 19; ++line) {
            dma_multi_run("enable on every line", line + 1, hit, COUNT(hit), st, COUNT(st));
            dma_multi_write(0x6c0f, 1);
        }
        dma_multi_run("enable on every line", 20, hit, COUNT(hit), st, COUNT(st));
    }

    /* Start, stop and restart one channel at a time. */
    {
        static const uint16_t a[] = {0x0810, 0x0811, 0x4020},
                              b[] = {0x0910, 0x4020, 0x0911, 0x4020},
                              c[] = {0x0a10, 0x4020, 0x0a11, 0x4020, 0x0a12, 0x4020};
        static const dma_list list[3] = {LIST(a), LIST(b), LIST(c)};
        static const dma_hit hit[] = {{0, 2, 0x0910}, {2, 2, 0x0911}, {4, 2, 0x0910},
                                      {6, 2, 0x0a10}, {8, 3, 0x0810}, {8, 11, 0x0a11},
                                      {9, 3, 0x0811}};
        static const dma_status st[] = {{0, 2}, {1, 0}, {2, 2}, {3, 0}, {4, 2}, {5, 0},
                                        {6, 4}, {7, 0}, {8, 5}, {9, 1}, {10, 0}};
        dma_multi_start(list, zero, 2);
        dma_multi_run("start channel 1", 2, hit, COUNT(hit), st, COUNT(st));
        dma_multi_write(0x6c0f, 2);
        dma_multi_run("restart channel 1", 4, hit, COUNT(hit), st, COUNT(st));
        dma_multi_write(0x6c04, 0);
        dma_multi_write(0x6c05, 0x41);
        dma_multi_write(0x6c0f, 2);
        dma_multi_run("restart from the start", 6, hit, COUNT(hit), st, COUNT(st));
        dma_multi_write(0x6c0f, 4);
        dma_multi_run("start channel 2", 8, hit, COUNT(hit), st, COUNT(st));
        dma_multi_write(0x6c0f, 5);
        dma_multi_run("start channels 0 and 2", 11, hit, COUNT(hit), st, COUNT(st));
    }

    dma_multi_disabled("channel 1", 1);
    dma_multi_disabled("channel 2", 2);

    /* Known limit: rewriting an address keeps pause and loop state. */
    {
        static const uint16_t b[] = {0x1003, 0x0910, 0x4020};
        static const dma_list list[3] = {NONE, LIST(b), NONE};
        static const dma_hit hit[] = {{3, 2, 0x0911}};
        static const dma_status st[] = {{0, 2}, {4, 0}};
        dma_multi_start(list, zero, 2);
        dma_ram[0x4180] = 0x11;
        dma_ram[0x4181] = 0x09;
        dma_multi_run("address rewrite in a pause", 2, hit, COUNT(hit), st, COUNT(st));
        dma_multi_write(0x6c04, 0x80);
        dma_multi_write(0x6c05, 0x41);
        dma_multi_run("address rewrite in a pause", 5, hit, COUNT(hit), st, COUNT(st));

        static const uint16_t a[] = {0x2001, 0x0810, 0x4001, 0x0811, 0x4020};
        static const dma_list loop[3] = {LIST(a), NONE, NONE};
        static const dma_hit loop_hit[] = {{1, 2, 0x0810}, {3, 2, 0x0810}, {5, 2, 0x0811}};
        static const dma_status loop_status[] = {{0, 1}, {6, 0}};
        dma_multi_start(loop, zero, 1);
        dma_ram[0x4080] = 0x01;
        dma_ram[0x4081] = 0x40;
        dma_ram[0x4082] = 0x12;
        dma_ram[0x4083] = 0x08;
        dma_multi_run("address rewrite in a loop", 2, loop_hit, COUNT(loop_hit), loop_status,
                      COUNT(loop_status));
        dma_multi_write(0x6c00, 0x80);
        dma_multi_write(0x6c01, 0x40);
        dma_multi_run("address rewrite in a loop", 7, loop_hit, COUNT(loop_hit), loop_status,
                      COUNT(loop_status));
    }

    /* Reset in the middle of a sequence. */
    {
        static const uint16_t a[] = {0x0810, 0x0811, 0x0812, 0x4020},
                              b[] = {0x0910, 0x0911, 0x0912, 0x4020},
                              c[] = {0x0a10, 0x0a11, 0x0a12, 0x4020};
        static const dma_list list[3] = {LIST(a), LIST(b), LIST(c)};
        static const dma_hit hit[] = {{0, 4, 0x0810}, {0, 12, 0x0910}, {0, 20, 0x0a10},
                                      {1, 4, 0x0811}, {1, 12, 0x0911}, {1, 20, 0x0a11}};
        static const dma_status st[] = {{0, 7}, {2, 0}};
        dma_multi_start(list, zero, 7);
        dma_multi_run("before reset", 2, hit, COUNT(hit), st, COUNT(st));
        memset(&dma_device, 0, sizeof(dma_device));
        CHECK(gx4000_asic_read(&dma_device, 0x6c0f) == 0);
        dma_multi_run("after reset", 6, hit, COUNT(hit), st, COUNT(st));
    }
}

static void dma_state_test(void)
{
    dma_state_pause("PAUSE 4095 prescaler 255", 0x1fff, 255, 1048320);
    dma_state_pause("PAUSE 1 prescaler 255", 0x1001, 255, 256); /* Unmeasured. */
    dma_state_pause("PAUSE 0 prescaler 255", 0x1000, 255, 1);
    dma_state_pause("PAUSE 1 prescaler 0", 0x1001, 0, 1);

    const uint16_t most[] = {0x2fff, DMA_A, 0x4001, DMA_B, 0x4020};
    dma_state_start(most, COUNT(most), 0);
    for (uint32_t line = 0; line <= 8194; ++line) {
        const int expected = line % 2 != 0 && line <= 8191 ? DMA_A
                           : line == 8193 ? DMA_B : DMA_NO_LOAD;
        dma_state_check("REPEAT 4095", line, expected, line < 8194);
    }

    const uint16_t once[] = {0x2001, DMA_A, 0x4001, DMA_B, 0x4020};
    const dma_event once_loads[] = {{1, DMA_A}, {3, DMA_A}, {5, DMA_B}};
    dma_state_start(once, COUNT(once), 0);
    dma_state_expect("REPEAT 1", 7, once_loads, COUNT(once_loads), true);

    const uint16_t zero[] = {0x2001, DMA_A, 0x2000, 0x4001, DMA_B, 0x4020};
    const dma_event zero_loads[] = {{1, DMA_A}, {4, DMA_A}, {7, DMA_B}};
    dma_state_start(zero, COUNT(zero), 0);
    dma_state_expect("REPEAT 0 inside a loop", 9, zero_loads, COUNT(zero_loads), true);

    const uint16_t second[] = {0x2005, DMA_A, 0x2001, DMA_B, 0x4001, DMA_C, 0x4020};
    const dma_event second_loads[] = {{1, DMA_A}, {3, DMA_B}, {5, DMA_B}, {7, DMA_C}};
    dma_state_start(second, COUNT(second), 0);
    dma_state_expect("second REPEAT", 9, second_loads, COUNT(second_loads), true);

    const uint16_t both[] = {0x2001, DMA_A, 0x4021, DMA_B, 0x4020};
    const dma_event first_run = {1, DMA_A}, second_run = {0, DMA_A}, third_run = {0, DMA_B};
    dma_state_start(both, COUNT(both), 0);
    dma_state_expect("LOOP with STOP", 3, &first_run, 1, true);
    dma_state_idle("LOOP with STOP", 4);
    dma_state_enable(true);
    dma_state_expect("LOOP with STOP again", 2, &second_run, 1, true);
    dma_state_enable(true);
    dma_state_expect("after LOOP with STOP", 2, &third_run, 1, true);

    const uint16_t int_loop[] = {0x2001, DMA_A, 0x4011, DMA_B, 0x4020};
    dma_state_start(int_loop, COUNT(int_loop), 0);
    dma_state_expect("4011h", 7, once_loads, COUNT(once_loads), true);

    const uint16_t int_stop[] = {DMA_A, 0x4030, DMA_B};
    dma_state_start(int_stop, COUNT(int_stop), 0);
    dma_state_expect("4030h", 2, &second_run, 1, true);
    dma_state_idle("4030h", 4);

    const uint16_t unlisted[] = {0x3001, 0x4002, 0x5001, 0x8f00, DMA_A, 0x4020};
    const dma_event unlisted_load = {4, DMA_A};
    dma_state_start(unlisted, COUNT(unlisted), 0);
    dma_state_expect("unlisted words", 6, &unlisted_load, 1, true);

    dma_state_rewrite("equal prescaler write", 5, 2, 5, 33);
    dma_state_rewrite("larger prescaler write", 2, 4, 6, 33);
    dma_state_rewrite("smaller prescaler write", 7, 3, 1, 14);

    const uint16_t paused[] = {0x1002, DMA_A, 0x4020};
    const dma_event sixth = {5, DMA_A}, seventh = {6, DMA_A};
    dma_state_start(paused, COUNT(paused), 3);
    dma_state_expect("disabled pause", 3, NULL, 0, false);
    dma_state_enable(false);
    dma_state_idle("disabled pause", 10);
    dma_state_enable(true);
    dma_state_expect("resumed pause", 6, &sixth, 1, false);

    dma_state_start(paused, COUNT(paused), 3);
    dma_state_expect("disabled write", 2, NULL, 0, false);
    dma_state_enable(false);
    gx4000_asic_write(&dma_device, 0x6c02, 3);
    dma_state_idle("disabled write", 1);
    dma_state_enable(true);
    dma_state_expect("after disabled write", 7, &seventh, 1, false);

    /* The same with no HSYNC between the disable and the enable. */
    dma_state_start(paused, COUNT(paused), 3);
    dma_state_expect("same-line disabled write", 2, NULL, 0, false);
    dma_state_enable(false);
    gx4000_asic_write(&dma_device, 0x6c02, 3);
    dma_state_enable(true);
    dma_state_expect("after same-line disabled write", 7, &seventh, 1, false);

    /* A write between HSYNC and the slot that runs PAUSE precedes the pause. */
    dma_state_start(paused, COUNT(paused), 255);
    gx4000_asic_dma_hsync(&dma_device);
    gx4000_asic_write(&dma_device, 0x6c02, 255);
    for (unsigned clock = 0; clock < 2; ++clock) {
        uint16_t load;
        CHECK(!gx4000_asic_dma_clock(&dma_device, dma_ram, &load));
    }
    const dma_event whole = {511, DMA_A};
    dma_state_expect("write before PAUSE", 512, &whole, 1, false);

    const dma_event before = {1, DMA_A}, after[] = {{1, DMA_A}, {3, DMA_B}};
    dma_state_start(once, COUNT(once), 0);
    dma_state_expect("disabled loop", 2, &before, 1, false);
    dma_state_enable(false);
    dma_state_idle("disabled loop", 4);
    dma_state_enable(true);
    dma_state_expect("resumed loop", 5, after, COUNT(after), true);

    dma_multi_test();

    puts("ASIC DMA channel state verified pause, repeat and control-bit boundaries");
}

/* Append tag A and the 6C0Fh byte to the log. */
static void dma_irq_record_routine(fixture *code)
{
    const uint8_t routine[] = {
        0x2a, DMA_IRQ_NEXT & 255, DMA_IRQ_NEXT >> 8, /* LD HL,(next) */
        0x77, 0x23,                                  /* LD (HL),A; INC HL */
        0x3a, 0x0f, 0x6c,                            /* LD A,(&6C0F) */
        0x77, 0x23,                                  /* LD (HL),A; INC HL */
        0x22, DMA_IRQ_NEXT & 255, DMA_IRQ_NEXT >> 8, /* LD (next),HL */
        0xc9                                         /* RET */
    };
    append(code, routine, sizeof(routine));
}

static void dma_irq_record(fixture *code, uint8_t tag, size_t record)
{
    const uint8_t load[] = {0x3e, tag}; /* LD A,tag */
    append(code, load, sizeof(load));
    patch_jump(code, append_jump(code, 0xcd), record);
}

/* A handler records its tag and counts. A DMA handler, channel 0 to 2, then
 * writes its clear byte to 6C0Fh; channel -1 writes nothing. */
static size_t dma_irq_handler(fixture *code, uint8_t tag, int channel, size_t record)
{
    const size_t start = code->size;
    const uint8_t push[] = {0xf5, 0xe5}; /* PUSH AF; PUSH HL */
    append(code, push, sizeof(push));
    dma_irq_record(code, tag, record);
    const uint8_t count[] = {0x21, DMA_IRQ_COUNT & 255, DMA_IRQ_COUNT >> 8, 0x34}; /* INC (HL) */
    append(code, count, sizeof(count));
    if (channel >= 0)
        copy_byte(code, (uint16_t)(DMA_IRQ_CLEAR + channel), 0x6c0f);
    const uint8_t leave[] = {0xe1, 0xf1, 0xfb, 0xed, 0x4d}; /* POP; POP; EI; RETI */
    append(code, leave, sizeof(leave));
    return start;
}

/* HALT until the count is reached. The compare runs under DI, so an interrupt
 * cannot slip between it and the HALT. Ends with interrupts disabled. */
static void dma_irq_wait(fixture *code, uint8_t count)
{
    const uint8_t loop[] = {
        0xf3,                                          /* DI */
        0x3a, DMA_IRQ_COUNT & 255, DMA_IRQ_COUNT >> 8, /* LD A,(count) */
        0xfe, count, 0x30, 0x04,                       /* CP count; JR NC,out */
        0xfb, 0x76, 0x18, 0xf4                         /* EI; HALT; JR back */
    };
    append(code, loop, sizeof(loop));
}

/* The IM 1 handler reads 6C0Fh after recording it. A raster entry (D7 set)
 * only returns. Otherwise it writes 70h, clearing every DMA bit (D-07). */
static void dma_irq_im1_handler(fixture *code, size_t record)
{
    const uint8_t push[] = {0xf5, 0xe5}; /* PUSH AF; PUSH HL */
    append(code, push, sizeof(push));
    dma_irq_record(code, 0xe1, record);
    const uint8_t body[] = {
        0x21, DMA_IRQ_COUNT & 255, DMA_IRQ_COUNT >> 8, 0x34, /* INC (count) */
        0x3a, 0x0f, 0x6c, 0xe6, 0x80, 0x20, 0x05,            /* D7 set: JR NZ,out */
        0x3e, 0x70, 0x32, 0x0f, 0x6c,                        /* LD (&6C0F),&70 */
        0xe1, 0xf1, 0xfb, 0xed, 0x4d                         /* out: POP; POP; EI; RETI */
    };
    append(code, body, sizeof(body));
}

/* Start a stage just after VSYNC with no raster pending, so the next PRI line
 * is 172 lines away. */
static void dma_irq_sync(fixture *code)
{
    wait_vsync_edges(code, 1);
    out_byte(code, 0x7f, 0x92);
}

/* Lists at 4000h, 4040h and 4080h raise INT and stop; 40C0h only stops. */
static void dma_irq_start(fixture *code, unsigned channel, uint16_t address)
{
    dma_channels_address(code, channel, address);
    store_byte(code, 0x6c0f, (uint8_t)(1u << channel));
}

static void dma_irq_start_all(fixture *code)
{
    for (unsigned c = 0; c < 3; ++c)
        dma_channels_address(code, c, (uint16_t)(0x4000 + 0x40 * c));
    store_byte(code, 0x6c0f, 0x07);
}

/* Raise all three with interrupts disabled, let the PRI line pass, then take
 * the four interrupts. */
static void dma_irq_coincide(fixture *code, uint8_t count)
{
    dma_irq_sync(code);
    dma_irq_start_all(code);
    wait_vsync_edges(code, 2);
    dma_irq_wait(code, count);
}

static fixture make_dma_irq_cartridge(void)
{
    static const uint8_t zeros[64] = {0};
    static const uint16_t raise[] = {0x4030}; /* INT and STOP */
    static const uint16_t stop[] = {0x4020};
    fixture code = {0};
    const uint8_t di = 0xf3, ei = 0xfb, halt = 0x76;
    append(&code, &di, 1);
    const size_t to_main = append_jump(&code, 0xc3);
    append(&code, zeros, 0x38 - code.size);
    const size_t to_im1 = append_jump(&code, 0xc3);

    const size_t record = code.size;
    dma_irq_record_routine(&code);
    patch_jump(&code, to_im1, code.size);
    dma_irq_im1_handler(&code, record);
    const size_t raster = dma_irq_handler(&code, 0xf6, -1, record);
    const size_t channel2 = dma_irq_handler(&code, 0xf0, 2, record);
    const size_t channel1 = dma_irq_handler(&code, 0xf2, 1, record);
    const size_t channel0 = dma_irq_handler(&code, 0xf4, 0, record);
    const size_t wrong = dma_irq_handler(&code, 0xee, -1, record);

    patch_jump(&code, to_main, code.size);
    const uint8_t stack[] = {0x31, 0x00, 0xbf}; /* LD SP,&BF00 */
    append(&code, stack, sizeof(stack));
    store_byte(&code, DMA_IRQ_NEXT, DMA_IRQ_LOG & 255);
    store_byte(&code, DMA_IRQ_NEXT + 1, DMA_IRQ_LOG >> 8);
    store_byte(&code, DMA_IRQ_COUNT, 0);
    for (unsigned c = 0; c < 3; ++c)
        store_byte(&code, (uint16_t)(DMA_IRQ_CLEAR + c), 0);
    /* Base RAM remains the source after this page is covered by ASIC RAM. */
    for (unsigned c = 0; c < 3; ++c)
        store_words(&code, (uint16_t)(0x4000 + 0x40 * c), raise, COUNT(raise));
    store_words(&code, 0x40c0, stop, COUNT(stop));

    for (unsigned offset = 0; offset <= 0x100; offset += 2) {
        store_byte(&code, (uint16_t)(0x9000 + offset), (uint8_t)wrong);
        store_byte(&code, (uint16_t)(0x9001 + offset), (uint8_t)(wrong >> 8));
    }
    const size_t vector[] = {channel2, channel1, channel0, raster};
    for (unsigned i = 0; i < COUNT(vector); ++i) {
        store_byte(&code, (uint16_t)(0x90a8 + 2 * i), (uint8_t)vector[i]);
        store_byte(&code, (uint16_t)(0x90a9 + 2 * i), (uint8_t)(vector[i] >> 8));
    }

    map_asic(&code);
    static const uint8_t inks[] = {0x00, 0x00, 0xf0, 0x00}; /* Black and red. */
    for (unsigned i = 0; i < COUNT(inks); ++i)
        store_byte(&code, (uint16_t)(0x6400 + i), inks[i]);
    out_byte(&code, 0x7f, 0x82);
    crtc_write(&code, 0, 63);
    crtc_write(&code, 1, 40);
    crtc_write(&code, 2, 46);
    crtc_write(&code, 3, 0x8e);
    crtc_write(&code, 4, 38);
    crtc_write(&code, 6, 25);
    crtc_write(&code, 7, 30);
    crtc_write(&code, 9, 7);
    crtc_write(&code, 12, 0x30);
    store_byte(&code, 0x6800, 100); /* PRI: no 52-line interrupt exists. */
    const uint8_t mode1[] = {0x3e, 0x90, 0xed, 0x47, 0xed, 0x56}; /* LD I,&90; IM 1 */
    append(&code, mode1, sizeof(mode1));
    for (unsigned c = 0; c < 3; ++c)
        store_byte(&code, (uint16_t)(0x6c02 + 4 * c), 0);

    /* Records 0 and 1: the reset state, then a list without INT. */
    dma_irq_sync(&code);
    dma_irq_record(&code, 0x81, record);
    dma_irq_start(&code, 0, 0x40c0);
    dma_wait_idle(&code, 1);
    append(&code, &ei, 1);
    ay_wait_loops(&code, 100);
    append(&code, &di, 1);
    dma_irq_record(&code, 0x81, record);

    /* Records 2 to 4: IM 1 with the reset IVR, raster and three DMA. */
    dma_irq_coincide(&code, 2);
    dma_irq_record(&code, 0x81, record);

    /* Records 5 to 7: IM 2 with automatic clearing, one channel at a time. */
    const uint8_t mode2[] = {0xed, 0x5e}; /* IM 2 */
    append(&code, mode2, sizeof(mode2));
    store_byte(&code, 0x6805, 0xa8);
    dma_irq_sync(&code);
    for (unsigned c = 0; c < 3; ++c) {
        dma_irq_start(&code, c, (uint16_t)(0x4000 + 0x40 * c));
        dma_irq_wait(&code, (uint8_t)(3 + c));
    }

    /* Records 8 to 11: coincidence with automatic clearing. */
    dma_irq_coincide(&code, 9);

    /* Records 12 to 16: coincidence with manual clearing. */
    store_byte(&code, 0x6805, 0xaf);
    for (unsigned c = 0; c < 3; ++c)
        store_byte(&code, (uint16_t)(DMA_IRQ_CLEAR + c), (uint8_t)(0x40 >> c));
    dma_irq_coincide(&code, 13);
    dma_irq_record(&code, 0x81, record);

    /* Record 17: RMR bit 4 drops the raster and leaves channel 0 pending. */
    dma_irq_sync(&code);
    dma_irq_start(&code, 0, 0x4000);
    wait_vsync_edges(&code, 2);
    out_byte(&code, 0x7f, 0x92);
    dma_irq_wait(&code, 14);

    /* Records 18 to 22: a pending interrupt survives a relock, and a later
     * INT still raises one. */
    dma_irq_sync(&code);
    dma_irq_start(&code, 1, 0x4040);
    ay_wait_loops(&code, 200);
    /* A zero re-syncs the unlock pointer, the key runs through cd (relock),
     * and a trailing zero holds it. */
    static const uint8_t relock[] = {
        0x00, 0xff, 0x77, 0xb3, 0x51, 0xa8, 0xd4, 0x62,
        0x39, 0x9c, 0x46, 0x2b, 0x15, 0x8a, 0xcd, 0x00
    };
    for (size_t i = 0; i < sizeof(relock); ++i)
        out_byte(&code, 0xbc, relock[i]);
    dma_irq_record(&code, 0x81, record);
    dma_irq_start(&code, 2, 0x4080);
    ay_wait_loops(&code, 200);
    dma_irq_record(&code, 0x81, record);
    dma_irq_wait(&code, 16);
    dma_irq_record(&code, 0x81, record);

    /* Paint each log entry as one character row: tag, gap, 6C0Fh byte. */
    for (unsigned i = 0; i < DMA_IRQ_LOG_ENTRIES; ++i)
        for (unsigned r = 0; r < 8; ++r) {
            const uint16_t row = (uint16_t)(0xc000 + 0x800 * r + 80 * i);
            copy_byte(&code, (uint16_t)(DMA_IRQ_LOG + 2 * i), row);
            copy_byte(&code, (uint16_t)(DMA_IRQ_LOG + 2 * i + 1), (uint16_t)(row + 2));
        }
    store_byte(&code, DMA_IRQ_DONE, DMA_IRQ_DONE_VALUE);
    append(&code, &di, 1);
    append(&code, &halt, 1);
    return wrap_cartridge(&code, 0);
}

enum { DMA_IRQ_FRAME_BYTES = GX4000_RGB_STRIDE * GX4000_VIDEO_HEIGHT };

static void dma_irq_capture(const gx4000 *machine, uint8_t *log, uint8_t *pixels)
{
    for (unsigned i = 0; i < 2 * DMA_IRQ_LOG_ENTRIES; ++i)
        log[i] = gx4000_diagnostic_ram(machine, (uint16_t)(DMA_IRQ_LOG + i));
    gx4000_frame frame;
    CHECK(gx4000_get_frame(machine, &frame));
    CHECK(frame.width == 768 && frame.height == 272);
    for (unsigned y = 0; y < GX4000_VIDEO_HEIGHT; ++y)
        memcpy(pixels + y * GX4000_RGB_STRIDE, frame.rgb + y * frame.stride, GX4000_RGB_STRIDE);
}

static void dma_irq_expect_log(const uint8_t *log)
{
    bool same = true;
    for (unsigned i = 0; i < DMA_IRQ_LOG_ENTRIES; ++i)
        if (log[2 * i] != dma_irq_log[i][0] || log[2 * i + 1] != dma_irq_log[i][1]) {
            fprintf(stderr, "DMA IRQ log entry %u: got %02X %02X, expected %02X %02X\n", i,
                    log[2 * i], log[2 * i + 1], dma_irq_log[i][0], dma_irq_log[i][1]);
            same = false;
        }
    CHECK(same);
}

static unsigned dma_irq_next(const gx4000 *machine)
{
    return gx4000_diagnostic_ram(machine, DMA_IRQ_NEXT) |
           (unsigned)gx4000_diagnostic_ram(machine, DMA_IRQ_NEXT + 1) << 8;
}

static unsigned dma_irq_finish(gx4000 *machine)
{
    unsigned frames = 0;
    while (gx4000_diagnostic_ram(machine, DMA_IRQ_DONE) != DMA_IRQ_DONE_VALUE) {
        CHECK(frames < DMA_IRQ_RUNS);
        CHECK(gx4000_advance(machine, PAL_FRAME_TICKS));
        ++frames;
    }
    CHECK(gx4000_advance(machine, 2 * PAL_FRAME_TICKS));
    return frames;
}

static void dma_irq_native_test(const char *path)
{
    const fixture image = read_fixture(path);
    const fixture generated = make_dma_irq_cartridge();
    CHECK(image.size == generated.size && memcmp(image.bytes, generated.bytes, image.size) == 0);
    gx4000 *machine = boot(&image);
    const unsigned frames = dma_irq_finish(machine);
    const uint32_t ticks = (frames + 2) * PAL_FRAME_TICKS;

    static uint8_t pixels[DMA_IRQ_FRAME_BYTES], replay_pixels[DMA_IRQ_FRAME_BYTES];
    uint8_t log[2 * DMA_IRQ_LOG_ENTRIES], replay_log[2 * DMA_IRQ_LOG_ENTRIES];
    dma_irq_capture(machine, log, pixels);
    dma_irq_expect_log(log);
    CHECK(dma_irq_next(machine) == DMA_IRQ_LOG + 2 * DMA_IRQ_LOG_ENTRIES);

    gx4000_frame frame;
    CHECK(gx4000_get_frame(machine, &frame));
    for (unsigned i = 0; i < DMA_IRQ_LOG_ENTRIES; ++i)
        for (unsigned column = 0; column < 2; ++column)
            for (unsigned bit = 0; bit < 8; ++bit)
                /* Canvas = screen + (64, 39). */
                expect_pixel(&frame, 64 + 16 * column + bit, 39 + 8 * i,
                             (dma_irq_log[i][column] & (0x80 >> bit)) != 0 ? 255 : 0, 0, 0);

    /* The same ticks after reset, whole and in two advances. */
    for (unsigned split = 0; split < 2; ++split) {
        CHECK(gx4000_reset(machine));
        if (split != 0) {
            CHECK(gx4000_advance(machine, ticks / 2 + 1));
            CHECK(gx4000_advance(machine, ticks - ticks / 2 - 1));
        } else {
            CHECK(gx4000_advance(machine, ticks));
        }
        dma_irq_capture(machine, replay_log, replay_pixels);
        CHECK(memcmp(log, replay_log, sizeof(log)) == 0);
        CHECK(memcmp(pixels, replay_pixels, sizeof(pixels)) == 0);
    }
    /* Reset while channel 1 is pending with interrupts disabled: record 18 is
     * the last one written. The run from reset must log the same (D-14). */
    CHECK(gx4000_reset(machine));
    uint32_t elapsed = 0;
    while (dma_irq_next(machine) != DMA_IRQ_LOG + 2 * 19) {
        CHECK(elapsed++ < ticks);
        CHECK(gx4000_advance(machine, 1));
    }
    CHECK(gx4000_reset(machine));
    dma_irq_finish(machine);
    dma_irq_capture(machine, replay_log, replay_pixels);
    dma_irq_expect_log(replay_log);
    CHECK(memcmp(pixels, replay_pixels, sizeof(pixels)) == 0);
    gx4000_destroy(machine);
    printf("ASIC DMA interrupt log verified after %u frames\n", frames);
}

enum { DMA_IRQ_RASTERS = 0x9140, DMA_IRQ_DMAS = 0x9141 };

/* PRI is line 100 of a 312-line frame. The test ends at the handler of the list
 * INT in the first lines of the frame (tick 2152, about line 8),
 * before line 100 is reached, so only the list on channel 0 interrupts,
 * in IM 1. The INT is its third command. */
static fixture make_dma_irq_slot_cartridge(void)
{
    static const uint8_t zeros[64] = {0};
    static const uint16_t list[] = {0x0800, 0x0800, 0x4030};
    fixture code = {0};
    const uint8_t di = 0xf3, halt = 0x76;
    append(&code, &di, 1);
    const size_t to_main = append_jump(&code, 0xc3);
    append(&code, zeros, 0x38 - code.size);
    const uint8_t handler[] = {
        0xf5,                          /* PUSH AF */
        0x3e, 0x70, 0x32, 0x0f, 0x6c,  /* LD (&6C0F),&70 */
        0x3e, 1, 0x32, DMA_IRQ_COUNT & 255, DMA_IRQ_COUNT >> 8, /* LD (count),1 */
        0xf1, 0xfb, 0xed, 0x4d         /* POP AF; EI; RETI */
    };
    append(&code, handler, sizeof(handler));

    patch_jump(&code, to_main, code.size);
    const uint8_t stack[] = {0x31, 0x00, 0xbf, 0xed, 0x56}; /* LD SP,&BF00; IM 1 */
    append(&code, stack, sizeof(stack));
    store_byte(&code, DMA_IRQ_COUNT, 0);
    store_words(&code, 0x4000, list, COUNT(list));
    map_asic(&code);
    standard_sync(&code);
    store_byte(&code, 0x6800, 100);
    out_byte(&code, 0x7f, 0x92); /* Drop a raster raised before PRI was set. */
    dma_channels_address(&code, 0, 0x4000);
    store_byte(&code, 0x6c02, 0);
    /* dma_first_slot depends on this spacing. */
    store_byte(&code, DMA_MARKER, 1);
    store_byte(&code, 0x6c0f, 0x01);
    dma_irq_wait(&code, 1);
    append(&code, &halt, 1);
    return wrap_cartridge(&code, 0);
}

/* The 52-line raster interrupt and one DMA interrupt started about 40 lines
 * after a raster, in IM 1. The handler counts each by 6C0Fh D7. */
static fixture make_dma_irq_counter_cartridge(void)
{
    static const uint8_t zeros[64] = {0};
    static const uint16_t list[] = {0x4030};
    fixture code = {0};
    const uint8_t di = 0xf3, ei = 0xfb;
    append(&code, &di, 1);
    const size_t to_main = append_jump(&code, 0xc3);
    append(&code, zeros, 0x38 - code.size);
    const uint8_t handler[] = {
        0xf5, 0xe5,                   /* PUSH AF; PUSH HL */
        0x21, DMA_IRQ_RASTERS & 255, DMA_IRQ_RASTERS >> 8, /* LD HL,rasters */
        0x3a, 0x0f, 0x6c, 0xe6, 0x80, /* LD A,(&6C0F); AND &80 */
        0x20, 0x06,                   /* JR NZ,count */
        0x3e, 0x70, 0x32, 0x0f, 0x6c, /* LD (&6C0F),&70 */
        0x23,                         /* INC HL, to the DMA count */
        0x34,                         /* count: INC (HL) */
        0xe1, 0xf1, 0xfb, 0xed, 0x4d  /* POP HL; POP AF; EI; RETI */
    };
    append(&code, handler, sizeof(handler));

    patch_jump(&code, to_main, code.size);
    const uint8_t stack[] = {0x31, 0x00, 0xbf, 0xed, 0x56}; /* LD SP,&BF00; IM 1 */
    append(&code, stack, sizeof(stack));
    store_byte(&code, DMA_IRQ_RASTERS, 0);
    store_byte(&code, DMA_IRQ_DMAS, 0);
    store_words(&code, 0x4000, list, COUNT(list));
    map_asic(&code);
    crtc_write(&code, 0, 63);
    crtc_write(&code, 2, 46);
    crtc_write(&code, 3, 0x8e);
    crtc_write(&code, 4, 38);
    crtc_write(&code, 7, 30);
    crtc_write(&code, 9, 7);
    crtc_write(&code, 12, 0x30);
    crtc_write(&code, 1, 40);
    crtc_write(&code, 6, 25);
    store_byte(&code, 0x6800, 0); /* The 52-line raster interrupt. */
    dma_channels_address(&code, 0, 0x4000);
    store_byte(&code, 0x6c02, 0);
    append(&code, &ei, 1);
    wait_vsync_edges(&code, 2);
    ay_wait_loops(&code, 850); /* About 93 lines, from line 240 to line 21. */
    store_byte(&code, 0x6c0f, 0x01);
    const uint8_t idle[] = {0x76, 0x18, 0xfd}; /* HALT; JR back */
    append(&code, idle, sizeof(idle));
    return wrap_cartridge(&code, 0);
}

/* The tick of the interrupt for a list INT, from the DMA slot rule. */
static void dma_irq_slot_test(void)
{
    const fixture image = make_dma_irq_slot_cartridge();
    gx4000 *machine = boot(&image);
    while (gx4000_diagnostic_ram(machine, DMA_MARKER) != 1) {
        CHECK(gx4000_diagnostic_ticks(machine) < PAL_FRAME_TICKS);
        CHECK(gx4000_advance(machine, 1));
    }
    /* The INT is the third command, two lines after the first slot. */
    const uint64_t raised = dma_first_slot(machine, gx4000_diagnostic_ticks(machine)) +
                            2 * DMA_LINE_TICKS;
    while (gx4000_diagnostic_fetch(machine).address != 0x38) {
        CHECK(gx4000_diagnostic_ticks(machine) < raised + DMA_LINE_TICKS);
        CHECK(gx4000_advance(machine, 1));
    }
    /* The Z80 is halted when the slot raises INT on a character edge. The HALT
     * cycle containing that tick ends 4 ticks later, and the IM 1 acknowledge
     * takes 20 ticks to the handler's first opcode. Both constants are
     * assumptions of this core's model, not specification values. */
    const uint64_t taken = gx4000_diagnostic_fetch(machine).tick;
    if (taken != raised + 4 + 20) {
        fprintf(stderr, "DMA IRQ slot: handler at tick %llu, expected %llu\n",
                (unsigned long long)taken, (unsigned long long)(raised + 24));
        exit(EXIT_FAILURE);
    }
    gx4000_destroy(machine);
    printf("ASIC DMA interrupt taken at tick %llu\n", (unsigned long long)taken);
}

/* A DMA acknowledge leaves the 52-line counter alone (D-11). */
static void dma_irq_counter_test(void)
{
    const fixture image = make_dma_irq_counter_cartridge();
    gx4000 *machine = boot(&image);
    while (gx4000_diagnostic_ram(machine, DMA_IRQ_DMAS) != 1) {
        CHECK(gx4000_diagnostic_ticks(machine) < 8 * PAL_FRAME_TICKS);
        CHECK(gx4000_advance(machine, 1));
    }
    const gx4000_raster_irq before = gx4000_diagnostic_irq(machine);
    const uint64_t since = gx4000_diagnostic_ticks(machine) - before.asserted;
    /* The counter was at least 32, where a raster acknowledge would change
     * it, and the next raster is still to come. */
    CHECK(before.line == 293);
    CHECK(since >= 32 * 256 && since < 52 * 256);
    CHECK(gx4000_diagnostic_ram(machine, DMA_IRQ_RASTERS) != 0);
    while (gx4000_diagnostic_irq(machine).asserted == before.asserted) {
        CHECK(gx4000_diagnostic_ticks(machine) < before.asserted + 100 * 256);
        CHECK(gx4000_advance(machine, 1));
    }
    const gx4000_raster_irq after = gx4000_diagnostic_irq(machine);
    if (after.line != 33 || after.asserted - before.asserted != 52 * 256) {
        fprintf(stderr, "DMA IRQ counter: next raster on line %u after %llu ticks, "
                        "expected line 33 after %u\n",
                after.line, (unsigned long long)(after.asserted - before.asserted), 52u * 256);
        exit(EXIT_FAILURE);
    }
    gx4000_destroy(machine);
    printf("ASIC DMA acknowledge %llu ticks after a raster kept the next one on line 33\n",
           (unsigned long long)since);
}

/* Interrupt device cases. One line is one HSYNC and 24 character clocks. A
 * memset device has IVR 00h, so every acknowledge case writes 6805h first. */
static void dma_irq_line(void)
{
    gx4000_asic_dma_hsync(&dma_device);
    for (unsigned character = 0; character < 24; ++character) {
        uint16_t load;
        gx4000_asic_dma_clock(&dma_device, dma_ram, &load);
    }
}

static void dma_irq_status(const char *name, uint8_t expected)
{
    const uint8_t actual = gx4000_asic_read(&dma_device, 0x6c0f);
    if (actual != expected) {
        fprintf(stderr, "DMA IRQ state %s: got status %02X, expected %02X\n", name, actual,
                expected);
        exit(EXIT_FAILURE);
    }
}

static void dma_irq_ack(const char *name, uint8_t vector, bool raster, uint8_t status)
{
    bool got_raster = !raster;
    const uint8_t got = gx4000_asic_acknowledge(&dma_device, &got_raster);
    if (got != vector || got_raster != raster) {
        fprintf(stderr, "DMA IRQ state %s: got vector %02X raster %d, expected %02X and %d\n",
                name, got, got_raster, vector, raster);
        exit(EXIT_FAILURE);
    }
    dma_irq_status(name, status);
}

/* INT and STOP on every channel of the 6C0Fh pending mask, then the IVR. */
static void dma_irq_pending(uint8_t pending, uint8_t ivr)
{
    static const uint16_t raise[] = {0x4030};
    static const dma_list list[3] = {LIST(raise), LIST(raise), LIST(raise)};
    static const uint8_t prescaler[3] = {0, 0, 0};
    const uint8_t mask = (uint8_t)((pending >> 6 & 1) | (pending >> 4 & 2) | (pending >> 2 & 4));
    dma_multi_start(list, prescaler, mask);
    gx4000_asic_write(&dma_device, 0x6805, ivr);
    dma_irq_line();
}

static void dma_irq_state_test(void)
{
    static const uint8_t zero[3] = {0, 0, 0};

    memset(&dma_device, 0, sizeof(dma_device));
    dma_irq_status("after reset", 0x00);

    /* STOP, INT and both on channel 0. */
    {
        static const uint16_t stop[] = {0x4020}, raise[] = {0x4010}, both[] = {0x4030};
        dma_state_start(stop, COUNT(stop), 0);
        dma_irq_line();
        dma_irq_status("STOP without INT", 0x00);
        dma_state_start(raise, COUNT(raise), 0);
        dma_irq_line();
        dma_irq_status("INT alone", 0x41);
        dma_state_start(both, COUNT(both), 0);
        dma_irq_line();
        dma_irq_status("INT with STOP", 0x40);
    }

    /* 4011h sets the interrupt and takes the loop. */
    {
        static const uint16_t loop[] = {0x2001, 0x4011, 0x4020};
        dma_state_start(loop, COUNT(loop), 0);
        dma_irq_line();
        dma_irq_status("before INT with LOOP", 0x01);
        dma_irq_line();
        dma_irq_status("INT with LOOP", 0x41);
        gx4000_asic_write(&dma_device, 0x6c0f, 0x41);
        dma_irq_status("cleared inside the loop", 0x01);
        dma_irq_line();
        dma_irq_status("loop taken", 0x41);
        gx4000_asic_write(&dma_device, 0x6c0f, 0x41);
        dma_irq_line();
        dma_irq_status("loop finished", 0x00);
    }

    static const uint8_t single[3] = {0x40, 0x20, 0x10};
    for (unsigned c = 0; c < 3; ++c) {
        dma_irq_pending(single[c], 0x00);
        dma_irq_status("INT on one channel", single[c]);
    }

    /* A second INT before service leaves one pending interrupt. */
    {
        static const uint16_t twice[] = {0x4010, 0x4010, 0x4020};
        dma_state_start(twice, COUNT(twice), 0);
        dma_irq_line();
        dma_irq_status("first INT", 0x41);
        dma_irq_line();
        dma_irq_status("second INT", 0x41);
        dma_irq_line();
        dma_irq_status("STOP keeps pending", 0x40);
        gx4000_asic_write(&dma_device, 0x6c0f, 0x40);
        dma_irq_status("one write clears both INTs", 0x00);
    }

    /* Writing 0 and the enables leaves pending alone. */
    dma_irq_pending(0x40, 0x00);
    gx4000_asic_write(&dma_device, 0x6c0f, 0x00);
    dma_irq_status("write 0", 0x40);
    gx4000_asic_write(&dma_device, 0x6c0f, 0x07);
    dma_irq_status("write the enables", 0x47);

    /* Disabling a channel that is still running keeps its interrupt. */
    {
        static const uint16_t raise[] = {0x4010};
        static const dma_list list[3] = {LIST(raise), LIST(raise), LIST(raise)};
        dma_multi_start(list, zero, 7);
        dma_irq_line();
        dma_irq_status("three INTs while enabled", 0x77);
        gx4000_asic_write(&dma_device, 0x6c0f, 0x00);
        dma_irq_status("disabled channels stay pending", 0x70);
    }

    /* Write 1 clears that bit only, and again changes nothing. */
    dma_irq_pending(0x70, 0x00);
    dma_irq_status("three INTs", 0x70);
    gx4000_asic_write(&dma_device, 0x6c0f, 0x20);
    dma_irq_status("clear channel 1", 0x50);
    gx4000_asic_write(&dma_device, 0x6c0f, 0x20);
    dma_irq_status("clear channel 1 again", 0x50);
    gx4000_asic_write(&dma_device, 0x6c0f, 0x70);
    dma_irq_status("clear all", 0x00);

    /* A clear on the line where channel 1 raises, before its slot. The write
     * keeps channel 1 enabled. */
    {
        static const uint16_t first[] = {0x4030}, later[] = {0x4000, 0x4030};
        static const dma_list list[3] = {LIST(first), LIST(later), NONE};
        dma_multi_start(list, zero, 3);
        dma_irq_line();
        dma_irq_status("channel 0 before the clear", 0x42);
        gx4000_asic_dma_hsync(&dma_device);
        gx4000_asic_write(&dma_device, 0x6c0f, 0x42);
        dma_irq_status("cleared before the slot", 0x02);
        for (unsigned character = 0; character < 24; ++character) {
            uint16_t load;
            gx4000_asic_dma_clock(&dma_device, dma_ram, &load);
        }
        dma_irq_status("channel 1 raised after the clear", 0x20);
    }

    /* IVR bit 0 set: acknowledge clears nothing. */
    dma_irq_pending(0x70, 0xaf);
    dma_irq_ack("held channel 2", 0xa8, false, 0x70);
    dma_irq_ack("held channel 2 again", 0xa8, false, 0x70);
    gx4000_asic_write(&dma_device, 0x6c0f, 0x10);
    dma_irq_ack("held channel 1", 0xaa, false, 0x60);
    gx4000_asic_write(&dma_device, 0x6c0f, 0x20);
    dma_irq_ack("held channel 0", 0xac, false, 0x40);
    gx4000_asic_write(&dma_device, 0x6c0f, 0x40);
    dma_irq_status("held all cleared", 0x00);

    /* IVR bit 0 clear: acknowledge drops the served source. */
    dma_irq_pending(0x70, 0xa8);
    dma_irq_ack("auto channel 2", 0xa8, false, 0x60);
    dma_irq_ack("auto channel 1", 0xaa, false, 0x40);
    dma_irq_ack("auto channel 0", 0xac, false, 0x00);

    /* Every pending subset, served channel 2, then 1, then 0. */
    {
        static const struct {
            uint8_t pending, count, vector[3], status[3];
        } subset[] = {
            {0x10, 1, {0xa8}, {0x00}},
            {0x20, 1, {0xaa}, {0x00}},
            {0x30, 2, {0xa8, 0xaa}, {0x20, 0x00}},
            {0x40, 1, {0xac}, {0x00}},
            {0x50, 2, {0xa8, 0xac}, {0x40, 0x00}},
            {0x60, 2, {0xaa, 0xac}, {0x40, 0x00}},
            {0x70, 3, {0xa8, 0xaa, 0xac}, {0x60, 0x40, 0x00}}
        };
        for (size_t i = 0; i < COUNT(subset); ++i) {
            dma_irq_pending(subset[i].pending, 0xa8);
            dma_irq_status("pending subset", subset[i].pending);
            for (unsigned n = 0; n < subset[i].count; ++n)
                dma_irq_ack("subset order", subset[i].vector[n], false, subset[i].status[n]);
        }
    }

    /* Raster is served before all three channels. */
    dma_irq_pending(0x70, 0xa8);
    dma_device.raster_pending = true;
    dma_irq_ack("raster first", 0xae, true, 0xf0);
    dma_irq_ack("then channel 2", 0xa8, false, 0x60);

    /* D7 is history until the next acknowledge. */
    {
        static const uint16_t raise[] = {0x4030};
        dma_state_start(raise, COUNT(raise), 0);
        gx4000_asic_write(&dma_device, 0x6805, 0xa8);
        dma_device.raster_pending = true;
        dma_irq_ack("raster", 0xae, true, 0x81);
        dma_irq_line();
        dma_irq_status("channel 0 after raster", 0xc0);
        dma_irq_ack("channel 0 after raster", 0xac, false, 0x00);
    }

    /* Order follows the source, not the line the INT ran on. */
    {
        static const uint16_t first[] = {0x4030}, later[] = {0x4000, 0x4030};
        static const dma_list list[3] = {LIST(first), NONE, LIST(later)};
        dma_multi_start(list, zero, 5);
        gx4000_asic_write(&dma_device, 0x6805, 0xa8);
        dma_irq_line();
        dma_irq_status("channel 0 on line 0", 0x44);
        dma_irq_line();
        dma_irq_status("channel 2 on line 1", 0x50);
        dma_irq_ack("later channel 2 first", 0xa8, false, 0x40);
    }

    dma_irq_pending(0x40, 0xf9);
    dma_irq_ack("IVR F9h", 0xfc, false, 0x40);
    dma_irq_pending(0x40, 0x01);
    dma_irq_ack("IVR 01h", 0x04, false, 0x40);

    memset(&dma_device, 0, sizeof(dma_device));
    gx4000_asic_write(&dma_device, 0x6805, 0xa8);
    dma_irq_ack("nothing pending", 0xae, true, 0x80);

    puts("ASIC DMA interrupt state verified pending, clearing, priority and vectors");
}

int main(int argc, char **argv)
{
    if (argc == 3 && strcmp(argv[1], "emit-dma-irq") == 0) {
        const fixture image = make_dma_irq_cartridge();
        emit(&image, argv[2]);
        return EXIT_SUCCESS;
    }
    if (argc == 3 && strcmp(argv[1], "dma-irq") == 0) {
        dma_irq_native_test(argv[2]);
        return EXIT_SUCCESS;
    }
    if (argc == 3 && strcmp(argv[1], "emit-dma") == 0) {
        const fixture image = make_dma_cartridge();
        emit(&image, argv[2]);
        return EXIT_SUCCESS;
    }
    if (argc == 3 && strcmp(argv[1], "dma") == 0) {
        dma_native_test(argv[2]);
        return EXIT_SUCCESS;
    }
    if (argc == 3 && strcmp(argv[1], "emit-dma-list") == 0) {
        const fixture image = make_dma_list_cartridge();
        emit(&image, argv[2]);
        return EXIT_SUCCESS;
    }
    if (argc == 3 && strcmp(argv[1], "dma-list") == 0) {
        dma_list_native_test(argv[2]);
        return EXIT_SUCCESS;
    }
    if (argc == 3 && strcmp(argv[1], "emit-dma-channels") == 0) {
        const fixture image = make_dma_channels_cartridge();
        emit(&image, argv[2]);
        return EXIT_SUCCESS;
    }
    if (argc == 3 && strcmp(argv[1], "dma-channels") == 0) {
        dma_channels_native_test(argv[2]);
        return EXIT_SUCCESS;
    }
    if (argc == 2 && strcmp(argv[1], "dma-irq-state") == 0) {
        dma_irq_state_test();
        return EXIT_SUCCESS;
    }
    if (argc == 2 && strcmp(argv[1], "dma-irq-timing") == 0) {
        dma_irq_slot_test();
        dma_irq_counter_test();
        return EXIT_SUCCESS;
    }
    CHECK(argc == 2 && strcmp(argv[1], "dma-state") == 0);
    dma_state_test();
    return EXIT_SUCCESS;
}
