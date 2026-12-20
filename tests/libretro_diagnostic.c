#define _POSIX_C_SOURCE 200809L
#include "geeks4k/gx4000.h"
#include "diagnostic.h"
#include "third_party/libretro.h"
#include "dma_irq_log.h"

#include <dlfcn.h>
#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#ifndef GEEKS4K_VERSION
#error "GEEKS4K_VERSION comes from the CMake build of the VERSION file"
#endif

#define CHECK(condition)                                                     \
    do {                                                                     \
        if (!(condition)) {                                                  \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #condition);   \
            exit(EXIT_FAILURE);                                              \
        }                                                                    \
    } while (0)

/* Standard sync (R2=46, R7=30, 312 lines) gives canvas = screen + (64, 39),
 * from x = 16 x (c + 50 - 46) for CRTC column c below 46 and
 * y = L - 240 + 312 - 33 for CRTC line L. */
enum {
    WIDTH = 768,
    HEIGHT = 272,
    MAX_FIXTURE = 32768,
    TIMING_RUNS = 56,
    TIMING_IDLE_RUNS = 8,
    TIMING_HOLD_FIRST = 9,
    TIMING_HOLD_LAST = 48,
    TIMING_RELEASE_FIRST = 49,
    TIMING_EXPECTED_HOLD_RUNS = TIMING_HOLD_LAST - TIMING_HOLD_FIRST + 1,
    TIMING_HOST_LINES = 312,
    TIMING_GUEST_LINES = 320,
    AY_RUNS = 32,
    AY_RUN_TICKS = 79872,
    AY_RUN_CAPACITY = 959,
    SCROLL_STAGE = 0x3000,
    SCROLL_RUNS = 76,
    SPLIT_RUNS = 14,
    PICTURE_RUNS = 8,
    STATE_RUNS = 2,
    STATE_PCM_CAPACITY = 1024,
    STATE_XRGB_INTERVALS = 8
};

static uint64_t monotonic_ns(void)
{
    struct timespec now;
    CHECK(clock_gettime(CLOCK_MONOTONIC, &now) == 0);
    return (uint64_t)now.tv_sec * UINT64_C(1000000000) + (uint64_t)now.tv_nsec;
}

typedef struct {
    unsigned (*api_version)(void);
    void (*set_environment)(retro_environment_t);
    void (*set_video_refresh)(retro_video_refresh_t);
    void (*set_audio_sample)(retro_audio_sample_t);
    void (*set_audio_sample_batch)(retro_audio_sample_batch_t);
    void (*set_input_poll)(retro_input_poll_t);
    void (*set_input_state)(retro_input_state_t);
    void (*get_system_info)(struct retro_system_info *);
    void (*get_system_av_info)(struct retro_system_av_info *);
    unsigned (*get_region)(void);
    void (*set_controller_port_device)(unsigned, unsigned);
    void (*init)(void);
    void (*deinit)(void);
    bool (*load_game)(const struct retro_game_info *);
    void (*unload_game)(void);
    void (*run)(void);
    void (*reset)(void);
    size_t (*serialize_size)(void);
    bool (*serialize)(void *, size_t);
    bool (*unserialize)(const void *, size_t);
} retro_core;

typedef struct {
    bool accept_format;
    bool descriptors_set;
    unsigned polls;
    unsigned video_calls;
    unsigned audio_batch_calls;
    size_t audio_frames;
    uint32_t buttons[2];
    uint32_t queried[2];
    uint32_t pixels[WIDTH * HEIGHT];
    unsigned changes;
    int16_t last_sample;
    bool scalar_audio;
    uint64_t video_timestamp_ns;
    const int16_t *expected_pcm;
    size_t expected_frames;
    int16_t *capture_pcm;
    size_t capture_capacity;
} frontend;

static frontend host;
static bool timing_mode;

static bool environment(unsigned command, void *data)
{
    if (command == RETRO_ENVIRONMENT_SET_PIXEL_FORMAT) {
        CHECK(*(const enum retro_pixel_format *)data == RETRO_PIXEL_FORMAT_XRGB8888);
        return host.accept_format;
    }
    if (command == RETRO_ENVIRONMENT_SET_INPUT_DESCRIPTORS) {
        const struct retro_input_descriptor *descriptors = data;
        size_t count = 0;
        while (count < 14 && descriptors[count].description != NULL)
            ++count;
        CHECK(count == 13);
        CHECK(descriptors[6].port == 0 && descriptors[6].id == RETRO_DEVICE_ID_JOYPAD_START);
        host.descriptors_set = true;
        return true;
    }
    return false;
}

static void poll(void)
{
    CHECK(++host.polls == 1);
    CHECK(host.video_calls == 0 && host.audio_frames == 0);
}

static int16_t input(unsigned port, unsigned device, unsigned index, unsigned id)
{
    CHECK(host.polls == 1 && host.video_calls == 0 && host.audio_frames == 0);
    CHECK(port < 2 && device == RETRO_DEVICE_JOYPAD && index == 0 && id < 16);
    host.queried[port] |= UINT32_C(1) << id;
    return (host.buttons[port] & (UINT32_C(1) << id)) != 0;
}

static void video(const void *data, unsigned width, unsigned height, size_t pitch)
{
    CHECK(host.polls == 1 && ++host.video_calls == 1);
    if (timing_mode)
        host.video_timestamp_ns = monotonic_ns();
    CHECK(data != NULL && width == WIDTH && height == HEIGHT);
    CHECK(pitch == WIDTH * sizeof(uint32_t));
    memcpy(host.pixels, data, sizeof(host.pixels));
}

static void observe_sample(int16_t left, int16_t right)
{
    CHECK(host.polls == 1 && left == right);
    if (host.expected_pcm != NULL) {
        CHECK(host.audio_frames < host.expected_frames);
        CHECK(left == host.expected_pcm[host.audio_frames]);
    }
    if (host.capture_pcm != NULL) {
        CHECK(host.audio_frames < host.capture_capacity);
        host.capture_pcm[host.audio_frames] = left;
    }
    if (left != 0 && host.last_sample != 0 && (left < 0) != (host.last_sample < 0))
        ++host.changes;
    host.last_sample = left;
    ++host.audio_frames;
}

static void sample(int16_t left, int16_t right)
{
    CHECK(host.scalar_audio && host.audio_batch_calls == 0);
    observe_sample(left, right);
}

static size_t batch(const int16_t *data, size_t frames)
{
    CHECK(!host.scalar_audio && ++host.audio_batch_calls == 1);
    CHECK(data != NULL && (frames == 958 || frames == 959));
    for (size_t i = 0; i < frames; ++i)
        observe_sample(data[2 * i], data[2 * i + 1]);
    return frames;
}

static void reset_observations(void)
{
    host.polls = 0;
    host.video_calls = 0;
    host.audio_batch_calls = 0;
    host.audio_frames = 0;
    host.queried[0] = 0;
    host.queried[1] = 0;
    host.video_timestamp_ns = 0;
}

static size_t run(const retro_core *core, unsigned intervals)
{
    size_t total = 0;
    for (unsigned i = 0; i < intervals; ++i) {
        reset_observations();
        core->run();
        CHECK(host.polls == 1 && host.video_calls == 1);
        CHECK(host.audio_frames == 958 || host.audio_frames == 959);
        CHECK(host.audio_batch_calls == (host.scalar_audio ? 0u : 1u));
        total += host.audio_frames;
    }
    return total;
}

static void expect_idle(const retro_core *core)
{
    reset_observations();
    core->run();
    CHECK(host.polls == 0 && host.video_calls == 0 && host.audio_frames == 0);
}

static size_t read_fixture(const char *path, uint8_t content[MAX_FIXTURE])
{
    FILE *file = fopen(path, "rb");
    CHECK(file != NULL);
    const size_t length = fread(content, 1, MAX_FIXTURE, file);
    CHECK(length > 0 && length < MAX_FIXTURE && feof(file) && !ferror(file));
    CHECK(fclose(file) == 0);
    return length;
}

static bool load_file(const retro_core *core, const char *path)
{
    uint8_t content[MAX_FIXTURE];
    const size_t length = read_fixture(path, content);
    const struct retro_game_info game = {.data = content, .size = length};
    const bool loaded = core->load_game(&game);
    volatile uint8_t *borrowed = content;
    for (size_t i = 0; i < length; ++i)
        borrowed[i] = 0;
    return loaded;
}

typedef bool (*diagnostic_frame_number)(uint64_t *number);

static bool symbol_frame_number(void *module, diagnostic_frame_number *observe)
{
    void *symbol = dlsym(module, "geeks4k_libretro_diagnostic_frame_number");
    _Static_assert(sizeof(*observe) == sizeof(symbol), "POSIX ABI");
    if (symbol == NULL)
        return false;
    memcpy(observe, &symbol, sizeof(symbol));
    return true;
}

/* Timing markers: the guest frame is 320 lines, so screen row 0 is canvas row
 * L - 240 + 320 - 33 = 47, and x moves by 64. */
static unsigned marker_progress(void)
{
    unsigned value = 0;
    for (unsigned bit = 0; bit < 6; ++bit) {
        if (host.pixels[47 * WIDTH + 64 + 16 * bit] == UINT32_C(0xff0000))
            value |= 1u << bit;
    }
    return value;
}

static unsigned marker_fire1(void)
{
    return host.pixels[47 * WIDTH + 160] == UINT32_C(0xff0000) ? 1u : 0u;
}

static unsigned marker_signature(void)
{
    unsigned value = 0;
    for (unsigned bit = 0; bit < 8; ++bit) {
        if (host.pixels[47 * WIDTH + 224 + 16 * bit] == UINT32_C(0xff0000))
            value |= 1u << bit;
    }
    return value;
}

static bool marker_signature_is_eight_scanlines(void)
{
    const unsigned expected = marker_signature();
    for (unsigned y = 1; y < 8; ++y) {
        unsigned row = 0;
        for (unsigned bit = 0; bit < 8; ++bit) {
            if (host.pixels[(47 + y) * WIDTH + 224 + 16 * bit] == UINT32_C(0xff0000))
                row |= 1u << bit;
        }
        if (row != expected)
            return false;
    }
    return expected == 0x6d;
}

static void wait_until(uint64_t deadline_ns)
{
    uint64_t now = monotonic_ns();
    while (now < deadline_ns) {
        const uint64_t remaining = deadline_ns - now;
        struct timespec sleep_for = {
            .tv_sec = (time_t)(remaining / UINT64_C(1000000000)),
            .tv_nsec = (long)(remaining % UINT64_C(1000000000))
        };
        while (nanosleep(&sleep_for, &sleep_for) != 0)
            CHECK(errno == EINTR);
        now = monotonic_ns();
    }
}

static void timing_run(const retro_core *core, diagnostic_frame_number observe,
                       const char *mode, const char *fixture_path)
{
    CHECK(load_file(core, fixture_path));
    struct retro_system_info info;
    struct retro_system_av_info av;
    core->get_system_info(&info);
    core->get_system_av_info(&av);
    CHECK(info.library_name != NULL && info.library_version != NULL);
    CHECK(av.timing.fps > 0.0 && av.timing.fps < 1000.0);
    const bool paced = strcmp(mode, "paced") == 0;
    uint64_t frame = 0;
    CHECK(!observe(&frame));

    printf("REPORT format=1 runner=geeks4k-libretro-diagnostic/1 mode=%s core=%s core_version=%s nominal_fps=%.6f clock=monotonic pacing=%s host_output=headless presentation=unavailable input=port1_B_release_1-8_hold_9-48_release_49-56\n",
           mode, info.library_name, info.library_version, av.timing.fps,
           paced ? "monotonic-deadline" : "none");
    puts("INITIAL frame=none progress=none fire1=none presentation=unavailable");

    const uint64_t origin = monotonic_ns();
    uint64_t frame_at_8 = 0, frame_at_48 = 0, previous_frame = 0;
    uint64_t end_at_8 = 0, end_at_48 = 0, previous_end = 0;
    unsigned previous_progress = 0, previous_fire = 0, progress_at_48 = 0;
    unsigned fire_at_48 = 0, repeated_nonzero = 0, total_video = 0;
    unsigned held_progress_increased = 0, held_fire_visible = 0;
    for (unsigned run_number = 1; run_number <= TIMING_RUNS; ++run_number) {
        host.buttons[0] = run_number >= TIMING_HOLD_FIRST && run_number <= TIMING_HOLD_LAST
                              ? UINT32_C(1) << RETRO_DEVICE_ID_JOYPAD_B
                              : 0;
        host.buttons[1] = 0;
        if (paced) {
            const uint64_t offset = (uint64_t)((long double)(run_number - 1) *
                                               1000000000.0L / av.timing.fps);
            wait_until(origin + offset);
        }
        reset_observations();
        const uint64_t start = monotonic_ns();
        core->run();
        const uint64_t end = monotonic_ns();
        CHECK(host.polls == 1 && host.video_calls == 1);
        CHECK(host.audio_frames == 958 || host.audio_frames == 959);
        ++total_video;

        uint64_t current_frame = 0;
        const bool has_frame = observe(&current_frame);
        const unsigned progress = has_frame ? marker_progress() : 0;
        const unsigned sampled_fire = has_frame ? marker_fire1() : 0;
        const unsigned signature = has_frame ? marker_signature() : 0;
        const int progress_delta = has_frame ? (int)progress - (int)previous_progress : 0;
        const int fire_delta = has_frame ? (int)sampled_fire - (int)previous_fire : 0;
        CHECK(start >= origin && start >= previous_end);
        CHECK(host.video_timestamp_ns >= start && host.video_timestamp_ns <= end);
        previous_end = end;

        uint64_t frame_delta = 0;
        if (has_frame) {
            if (run_number >= TIMING_IDLE_RUNS)
                CHECK(signature == 0x6d && marker_signature_is_eight_scanlines());
            CHECK(current_frame > 0 && current_frame >= previous_frame);
            frame_delta = current_frame - previous_frame;
            previous_frame = current_frame;
            previous_progress = progress;
            previous_fire = sampled_fire;
        } else {
            CHECK(previous_frame == 0);
        }

        if (run_number <= TIMING_IDLE_RUNS)
            CHECK(!has_frame || (progress == 0 && sampled_fire == 0));
        if (run_number == TIMING_IDLE_RUNS) {
            CHECK(has_frame && progress == 0 && sampled_fire == 0);
            frame_at_8 = current_frame;
            end_at_8 = end;
        }
        if (run_number >= TIMING_HOLD_FIRST && run_number <= TIMING_HOLD_LAST) {
            if (has_frame && frame_delta == 0)
                ++repeated_nonzero;
            CHECK(progress <= (unsigned)TIMING_EXPECTED_HOLD_RUNS);
            if (progress_delta > 0)
                ++held_progress_increased;
            if (sampled_fire == 1)
                ++held_fire_visible;
        }
        if (run_number == TIMING_HOLD_LAST) {
            const unsigned expected_frames = TIMING_EXPECTED_HOLD_RUNS *
                                             TIMING_HOST_LINES / TIMING_GUEST_LINES;
            CHECK(has_frame && current_frame - frame_at_8 == expected_frames);
            frame_at_48 = current_frame;
            end_at_48 = end;
            progress_at_48 = progress;
            fire_at_48 = sampled_fire;
            CHECK(progress > 0 && sampled_fire == 1);
        }
        if (run_number >= TIMING_RELEASE_FIRST && has_frame)
            CHECK(progress <= (unsigned)TIMING_EXPECTED_HOLD_RUNS);

        printf("TIME run=%u start_ns=%" PRIu64 " video_ns=%" PRIu64 " end_ns=%" PRIu64 "\n",
               run_number, start - origin, host.video_timestamp_ns - origin, end - origin);
        if (has_frame) {
            printf("TRACE run=%u run_delta=1 run_calls=%u video_delta=1 video_submissions=%u frame_id=%" PRIu64
                   " frame_delta=%" PRIu64 " progress=%u progress_delta=%d fire1=%u fire1_delta=%d signature=%02x presentation=unavailable\n",
                   run_number, run_number, total_video, current_frame, frame_delta,
                   progress, progress_delta, sampled_fire, fire_delta, signature);
        } else {
            printf("TRACE run=%u run_delta=1 run_calls=%u video_delta=1 video_submissions=%u frame_id=none frame_delta=none progress=none progress_delta=none fire1=none fire1_delta=none signature=none presentation=unavailable\n",
                   run_number, run_number, total_video);
        }
    }

    const unsigned expected_increments = TIMING_EXPECTED_HOLD_RUNS *
                                         TIMING_HOST_LINES / TIMING_GUEST_LINES;
    CHECK(TIMING_EXPECTED_HOLD_RUNS * TIMING_HOST_LINES % TIMING_GUEST_LINES == 0);
    CHECK(expected_increments == 39 && frame_at_48 - frame_at_8 == 39);
    /* In scan lines from reset: a run is 312 lines, so run 48 ends at line
     * 48 x 312 = 14976. A CRTC frame is 320 lines and its line 0 starts T0 lines
     * after reset, T0 being the register setup time, about 2. Guest update k is
     * made on CRTC line 240 of frame k+7 (the last of the 39 held updates is in
     * frame 46, line T0 + 14960). The marker row is CRTC line 0, so update k is
     * first drawn in frame k+8. That picture is presented at its third VSYNC
     * line, line T0 + 320 x (k+8) + 242: the latest at or before 14976 is
     * k = 38, for any T0 from 0 to 14. So the lag is 39 - 38 = 1. */
    CHECK(progress_at_48 == expected_increments - 1 && fire_at_48 == 1);
    CHECK(total_video == TIMING_RUNS && repeated_nonzero == 1);
    CHECK(held_progress_increased > 0 && held_fire_visible > 0);
    CHECK(observe(&frame) && frame >= frame_at_48);
    CHECK(marker_progress() == expected_increments && marker_fire1() == 0);
    CHECK(marker_signature() == 0x6d && marker_signature_is_eight_scanlines());
    printf("CHECKPOINT run=8 frame_id=%" PRIu64 " progress=0 fire1=0\n", frame_at_8);
    CHECK(end_at_48 > end_at_8);
    printf("INTERVAL start_run=8 end_run=48 elapsed_ns=%" PRIu64 " run_delta=%u video_delta=%u frame_delta=%u progress_delta=%u expected_counter_delta=%u fire1_start=0 fire1_end=1 render_lag_frames=%u\n",
           end_at_48 - end_at_8,
           TIMING_HOLD_LAST - TIMING_IDLE_RUNS,
           TIMING_HOLD_LAST - TIMING_IDLE_RUNS,
           expected_increments, progress_at_48, expected_increments,
           expected_increments - progress_at_48);
    printf("CHECKPOINT run=48 frame_id=%" PRIu64 " frame_delta=%u progress=%u expected_increments=%u render_lag_frames=%u fire1=%u repeated_nonzero=%u\n",
           frame_at_48, expected_increments, progress_at_48, expected_increments,
           expected_increments - progress_at_48, fire_at_48, repeated_nonzero);
    printf("FINAL run=%u frame_id=%" PRIu64 " progress=%u fire1=%u presentation=unavailable\n",
           TIMING_RUNS, frame, marker_progress(), marker_fire1());
    core->unload_game();
}

static void boot_test(const retro_core *core, const char *path)
{
    const uint8_t unrelated[] = "RIFF\x04\0\0\0WAVE";
    const uint8_t truncated[] = "RIFF\x08\0\0\0Ams!";
    const struct retro_game_info unsupported = {.data = unrelated, .size = 12};
    const struct retro_game_info malformed = {.data = truncated, .size = 12};

    CHECK(!core->load_game(NULL));
    CHECK(!core->load_game(&unsupported));
    CHECK(!core->load_game(&malformed));
    expect_idle(core);
    host.accept_format = false;
    CHECK(!load_file(core, path));
    expect_idle(core);
    host.accept_format = true;

    CHECK(load_file(core, path));
    CHECK(host.descriptors_set);
    CHECK(run(core, 1) == 958);
    CHECK(host.pixels[39 * WIDTH + 64] == 0 && host.pixels[39 * WIDTH + 65] == 0);
    CHECK(run(core, 3) + 958 == (size_t)(4ULL * 79872 * 48000 / 4000000));
    CHECK(host.pixels[39 * WIDTH + 64] == UINT32_C(0xff0000) && host.pixels[39 * WIDTH + 65] == 0);
    CHECK(host.changes >= 69 && host.changes <= 80);
    CHECK(!core->load_game(&malformed));
    run(core, 1);
    CHECK(host.pixels[39 * WIDTH + 64] == UINT32_C(0xff0000));
    host.accept_format = false;
    CHECK(!load_file(core, path));
    run(core, 1);
    CHECK(host.pixels[39 * WIDTH + 64] == UINT32_C(0xff0000));
    host.accept_format = true;

    core->reset();
    CHECK(run(core, 1) == 958 && host.pixels[39 * WIDTH + 64] == 0);
    run(core, 2);
    CHECK(host.pixels[39 * WIDTH + 64] == UINT32_C(0xff0000));
    core->unload_game();
    expect_idle(core);
    core->unload_game();

    host.scalar_audio = true;
    core->set_audio_sample_batch(NULL);
    CHECK(load_file(core, path));
    CHECK(run(core, 1) == 958);
    core->unload_game();
    host.scalar_audio = false;
    core->set_audio_sample_batch(batch);
}

static void test_controls(const retro_core *core, const char *path)
{
    static const unsigned marker_port[] = {0, 0, 1, 1, 0};
    static const unsigned marker_id[] = {
        RETRO_DEVICE_ID_JOYPAD_B, RETRO_DEVICE_ID_JOYPAD_A,
        RETRO_DEVICE_ID_JOYPAD_B, RETRO_DEVICE_ID_JOYPAD_A,
        RETRO_DEVICE_ID_JOYPAD_START
    };
    const uint32_t green = UINT32_C(0x00ff00);
    const uint32_t red = UINT32_C(0xff0000);
    CHECK(load_file(core, path));
    run(core, 3);
    CHECK(host.pixels[51 * WIDTH + 88] == green);
    CHECK(host.pixels[51 * WIDTH + 104] != green);
    host.buttons[0] = UINT32_C(1) << RETRO_DEVICE_ID_JOYPAD_LEFT;
    run(core, 2);
    CHECK(host.pixels[51 * WIDTH + 88] == UINT32_C(0x0000ff));
    CHECK(host.pixels[51 * WIDTH + 104] == green);
    for (size_t which = 0; which < sizeof(marker_port) / sizeof(*marker_port); ++which) {
        host.buttons[0] = host.buttons[1] = 0;
        host.buttons[marker_port[which]] = UINT32_C(1) << marker_id[which];
        run(core, 2);
        for (size_t marker = 0; marker < sizeof(marker_port) / sizeof(*marker_port); ++marker)
            CHECK(host.pixels[55 * WIDTH + 144 + 16 * marker] == (which == marker ? green : red));
    }
    core->set_controller_port_device(0, RETRO_DEVICE_NONE);
    run(core, 2);
    CHECK(host.queried[0] == 0 && host.queried[1] != 0);
    CHECK(host.pixels[55 * WIDTH + 208] == red);
    core->deinit();
    expect_idle(core);
    core->init();
    CHECK(load_file(core, path));
    CHECK(run(core, 1) == 958);
    core->deinit();
}

static void test_audio(const retro_core *core, const char *path, unsigned runs)
{
    uint8_t content[MAX_FIXTURE];
    const size_t length = read_fixture(path, content);
    gx4000 *native = gx4000_create();
    CHECK(native != NULL);
    CHECK(gx4000_load(native, content, length) == GX4000_OK);
    const struct retro_game_info game = {.data = content, .size = length};
    CHECK(core->load_game(&game));

    int16_t pcm[AY_RUN_CAPACITY];
    for (unsigned route = 0; route < 2; ++route) {
        host.scalar_audio = route != 0;
        core->set_audio_sample_batch(host.scalar_audio ? NULL : batch);
        CHECK(gx4000_reset(native));
        core->reset();
        for (unsigned frame = 0; frame < runs; ++frame) {
            CHECK(gx4000_advance_audio(native, AY_RUN_TICKS, pcm,
                                       AY_RUN_CAPACITY, &host.expected_frames));
            host.expected_pcm = pcm;
            CHECK(run(core, 1) == host.expected_frames);
        }
        host.expected_pcm = NULL;
    }
    core->unload_game();
    gx4000_destroy(native);
}

/* The captured video and PCM of one post-save run. Buffers are heap-allocated:
 * two XRGB frames alone are 1.7 MiB, past a Windows stack. */
typedef struct {
    uint32_t *video; /* [STATE_RUNS][WIDTH * HEIGHT] */
    int16_t *pcm;    /* [STATE_RUNS][STATE_PCM_CAPACITY] */
    size_t pcm_count[STATE_RUNS];
} state_capture;

static void state_capture_init(state_capture *capture)
{
    capture->video = malloc((size_t)STATE_RUNS * WIDTH * HEIGHT * sizeof(uint32_t));
    capture->pcm = malloc((size_t)STATE_RUNS * STATE_PCM_CAPACITY * sizeof(int16_t));
    CHECK(capture->video != NULL && capture->pcm != NULL);
}

static void state_capture_free(state_capture *capture)
{
    free(capture->video);
    free(capture->pcm);
}

static void state_capture_run(const retro_core *core, state_capture *capture)
{
    for (unsigned interval = 0; interval < STATE_RUNS; ++interval) {
        host.capture_pcm = capture->pcm + (size_t)interval * STATE_PCM_CAPACITY;
        host.capture_capacity = STATE_PCM_CAPACITY;
        reset_observations();
        core->run();
        CHECK(host.polls == 1 && host.video_calls == 1);
        CHECK(host.audio_frames == 958 || host.audio_frames == 959);
        capture->pcm_count[interval] = host.audio_frames;
        memcpy(capture->video + (size_t)interval * WIDTH * HEIGHT, host.pixels,
               sizeof(host.pixels));
    }
    host.capture_pcm = NULL;
    host.capture_capacity = 0;
}

static void expect_same_state_run(const state_capture *expected,
                                  const state_capture *actual)
{
    CHECK(memcmp(expected->video, actual->video,
                 (size_t)STATE_RUNS * WIDTH * HEIGHT * sizeof(uint32_t)) == 0);
    for (unsigned interval = 0; interval < STATE_RUNS; ++interval) {
        CHECK(expected->pcm_count[interval] == actual->pcm_count[interval]);
        CHECK(memcmp(expected->pcm + (size_t)interval * STATE_PCM_CAPACITY,
                     actual->pcm + (size_t)interval * STATE_PCM_CAPACITY,
                     expected->pcm_count[interval] * sizeof(int16_t)) == 0);
    }
}

static bool any_pixel_set(void)
{
    for (size_t i = 0; i < (size_t)WIDTH * HEIGHT; ++i)
        if (host.pixels[i] != 0)
            return true;
    return false;
}

/* The libretro callback contract: a constant size, the refusals, a byte-exact
 * round trip across save and restore, restore idempotence, and a cleared
 * presentation cache after a tick-0 restore. The fixture's VSYNC position is
 * past the 312-line frame, so its first published frame is the monitor's
 * forced retrace beyond one 79,872-tick interval. */
static void test_state(const retro_core *core, const char *path)
{
    CHECK(load_file(core, path));
    CHECK(core->serialize_size() == (size_t)GX4000_STATE_SIZE);
    CHECK(core->serialize_size() == (size_t)GX4000_STATE_SIZE);
    run(core, 3);

    uint8_t *saved = malloc(GX4000_STATE_SIZE);
    uint8_t *exact = malloc(GX4000_STATE_SIZE);
    uint8_t *larger = malloc((size_t)GX4000_STATE_SIZE + 1);
    uint8_t *corrupt = malloc(GX4000_STATE_SIZE);
    uint8_t *tick_zero = malloc(GX4000_STATE_SIZE);
    CHECK(saved != NULL && exact != NULL && larger != NULL && corrupt != NULL &&
          tick_zero != NULL);

    /* NULL, short and zero-length saves are refused. */
    CHECK(!core->serialize(NULL, GX4000_STATE_SIZE));
    CHECK(!core->serialize(saved, GX4000_STATE_SIZE - 1));
    CHECK(!core->serialize(saved, 0));

    /* An exact save is repeatable; a larger buffer is accepted, writes exactly
     * the constant and leaves the extra byte untouched. */
    CHECK(core->serialize(saved, GX4000_STATE_SIZE));
    CHECK(core->serialize(exact, GX4000_STATE_SIZE));
    CHECK(memcmp(saved, exact, GX4000_STATE_SIZE) == 0);
    memset(larger, 0, (size_t)GX4000_STATE_SIZE + 1);
    larger[GX4000_STATE_SIZE] = 0xA5;
    CHECK(core->serialize(larger, (size_t)GX4000_STATE_SIZE + 1));
    CHECK(memcmp(larger, saved, GX4000_STATE_SIZE) == 0);
    CHECK(larger[GX4000_STATE_SIZE] == 0xA5);

    /* Save, restore, rerun and a second restore produce byte-identical video
     * and PCM. */
    state_capture *expected = malloc(sizeof(*expected));
    state_capture *actual = malloc(sizeof(*actual));
    CHECK(expected != NULL && actual != NULL);
    state_capture_init(expected);
    state_capture_init(actual);
    state_capture_run(core, expected);

    CHECK(core->unserialize(saved, GX4000_STATE_SIZE));
    state_capture_run(core, actual);
    expect_same_state_run(expected, actual);

    CHECK(core->unserialize(saved, GX4000_STATE_SIZE));
    state_capture_run(core, actual);
    expect_same_state_run(expected, actual);

    /* NULL, wrong-size and corrupted states are refused. */
    CHECK(!core->unserialize(NULL, GX4000_STATE_SIZE));
    CHECK(!core->unserialize(saved, GX4000_STATE_SIZE - 1));
    CHECK(!core->unserialize(saved, (size_t)GX4000_STATE_SIZE + 1));
    memcpy(corrupt, saved, GX4000_STATE_SIZE);
    corrupt[28] ^= 0xff;
    CHECK(!core->unserialize(corrupt, GX4000_STATE_SIZE));

    /* With no cartridge loaded both calls fail and the size stays constant. */
    core->unload_game();
    CHECK(!core->serialize(saved, GX4000_STATE_SIZE));
    CHECK(!core->unserialize(saved, GX4000_STATE_SIZE));
    CHECK(core->serialize_size() == (size_t)GX4000_STATE_SIZE);

    /* A tick-0 restore must clear the presentation cache: run until a frame is
     * visible, restore the state saved before the first retrace, run one
     * interval, and the submitted buffer is all zero. */
    CHECK(load_file(core, path));
    CHECK(core->serialize(tick_zero, GX4000_STATE_SIZE));
    bool populated = false;
    for (unsigned interval = 0; interval < STATE_XRGB_INTERVALS && !populated;
         ++interval) {
        run(core, 1);
        populated = any_pixel_set();
    }
    CHECK(populated);
    CHECK(core->unserialize(tick_zero, GX4000_STATE_SIZE));
    run(core, 1);
    CHECK(!any_pixel_set());

    core->unload_game();
    state_capture_free(expected);
    state_capture_free(actual);
    free(expected);
    free(actual);
    free(saved);
    free(exact);
    free(larger);
    free(corrupt);
    free(tick_zero);
}

/* Compare each host frame with the native frame for the same ticks. */
static void test_screen_split(const retro_core *core, const char *path, unsigned runs)
{
    uint8_t content[MAX_FIXTURE];
    const size_t size = read_fixture(path, content);
    gx4000 *native = gx4000_create();
    CHECK(native != NULL && gx4000_load(native, content, size) == GX4000_OK);
    CHECK(load_file(core, path));
    for (unsigned interval = 1; interval <= runs; ++interval) {
        run(core, 1);
        CHECK(gx4000_advance(native, 64u * 312 * 4));
        gx4000_frame frame;
        if (!gx4000_get_frame(native, &frame)) {
            CHECK(interval < 3 && host.pixels[0] == 0);
            continue;
        }
        for (unsigned y = 0; y < HEIGHT; ++y) {
            const uint8_t *pixel = frame.rgb + y * frame.stride;
            for (unsigned x = 0; x < WIDTH; ++x, pixel += 3) {
                const uint32_t expected = (uint32_t)pixel[0] << 16 |
                                          (uint32_t)pixel[1] << 8 | pixel[2];
                CHECK(host.pixels[y * WIDTH + x] == expected);
            }
        }
    }
    core->unload_game();
    gx4000_destroy(native);
}

/* The stage only labels a failure. Stage 0 is the frame after reset. */
static void expect_host_pixel(unsigned stage, unsigned x, unsigned y, uint32_t rgb)
{
    const uint32_t got = host.pixels[y * WIDTH + x];
    if (got != rgb) {
        fprintf(stderr, "stage %u: pixel (%u,%u) got %06" PRIx32 ", expected %06" PRIx32 "\n",
                stage, x, y, got, rgb);
        exit(EXIT_FAILURE);
    }
}

/* Literal host pixels first, so a wrong core fails on a named pixel. Each entry
 * is checked on the third run that shows its stage, a frame drawn wholly with
 * that stage. Then every pixel is compared with the native frames. */
static void test_scroll(const retro_core *core, const char *path)
{
    enum { R = 0xff0000, K = 0x000000, B = 0x0000ff, G = 0x00ff00 };
    static const struct {
        uint8_t stage;
        uint16_t x, y;
        uint32_t rgb;
    } literals[] = {
        {1, 32, 0, R}, {1, 0, 24, R}, {1, 639, 24, R}, {1, 8, 100, G},
        {2, 0, 24, B}, {2, 5, 24, R}, {2, 20, 24, R}, {2, 634, 24, K}, {2, 639, 24, R},
        {3, 14, 24, B}, {3, 15, 24, R},
        {4, 15, 24, B}, {4, 30, 24, R}, {4, 8, 100, B}, {4, 16, 100, G},
        {5, 15, 24, B}, {5, 16, 24, K}, {5, 32, 0, R},
        {6, 48, 5, R}, {6, 0, 199, R},
        {7, 54, 7, R},
        {8, 40, 0, R}, {8, 69, 40, R}, {8, 85, 45, R},
        {9, 96, 11, R}, /* Inference: see the native test. */
        {10, 592, 64, R}, {10, 597, 64, K}, {10, 597, 65, R}, {10, 0, 65, B},
        /* 16-line characters: inference, see the native test. */
        {11, 96, 4, R}, {11, 112, 4, K}, {11, 160, 10, R}, {11, 288, 11, R},
        {11, 112, 12, R}, {11, 96, 12, K},
        {12, 0, 0, B}, {12, 40, 0, R}
    };
    const size_t count = sizeof(literals) / sizeof(*literals);
    uint8_t content[MAX_FIXTURE];
    const size_t size = read_fixture(path, content);
    gx4000 *native = gx4000_create();
    CHECK(native != NULL && gx4000_load(native, content, size) == GX4000_OK);
    CHECK(load_file(core, path));
    unsigned previous = 0, seen = 0;
    bool checked[sizeof(literals) / sizeof(*literals)] = {false};
    for (unsigned interval = 1; interval <= SCROLL_RUNS; ++interval) {
        run(core, 1);
        CHECK(gx4000_advance(native, 64u * 312 * 4));
        const unsigned stage = gx4000_diagnostic_ram(native, SCROLL_STAGE);
        seen = stage == previous ? seen + 1 : 1;
        previous = stage;
        if (seen != 3)
            continue;
        for (size_t i = 0; i < count; ++i) {
            if (literals[i].stage == stage) {
                /* The table is in screen coordinates; canvas = screen + (64, 39). */
                expect_host_pixel(stage, literals[i].x + 64, literals[i].y + 39, literals[i].rgb);
                checked[i] = true;
            }
        }
    }
    for (size_t i = 0; i < count; ++i) {
        if (!checked[i]) {
            fprintf(stderr, "stage %u was not checked\n", (unsigned)literals[i].stage);
            exit(EXIT_FAILURE);
        }
    }
    core->reset(); /* The last stage left the register set. */
    run(core, 3);
    expect_host_pixel(0, 96, 39, R);
    expect_host_pixel(0, 64, 63, R);
    expect_host_pixel(0, 79, 63, R);
    expect_host_pixel(0, 72, 139, G);
    core->unload_game();
    gx4000_destroy(native);
    test_screen_split(core, path, SCROLL_RUNS);
}

/* Literal host pixels of the interrupt log, then every pixel against native. */
static void test_dma_irq(const retro_core *core, const char *path)
{
    uint8_t content[MAX_FIXTURE];
    const size_t size = read_fixture(path, content);
    gx4000 *native = gx4000_create();
    CHECK(native != NULL && gx4000_load(native, content, size) == GX4000_OK);
    CHECK(load_file(core, path));
    for (unsigned interval = 1; interval <= DMA_IRQ_RUNS; ++interval) {
        run(core, 1);
        CHECK(gx4000_advance(native, 64u * 312 * 4));
    }
    CHECK(gx4000_diagnostic_ram(native, DMA_IRQ_DONE) == DMA_IRQ_DONE_VALUE);
    for (unsigned i = 0; i < DMA_IRQ_LOG_ENTRIES; ++i)
        for (unsigned column = 0; column < 2; ++column)
            for (unsigned bit = 0; bit < 8; ++bit)
                expect_host_pixel(i, 64 + 16 * column + bit, 39 + 8 * i,
                                  (dma_irq_log[i][column] & (0x80 >> bit)) != 0 ? 0xff0000 : 0);
    core->unload_game();
    gx4000_destroy(native);
    test_screen_split(core, path, DMA_IRQ_RUNS);
}

int main(int argc, char **argv)
{
    const bool is_timing = argc == 5 && strcmp(argv[1], "--timing") == 0;
    const bool is_ay = argc == 4 && strcmp(argv[1], "--ay") == 0;
    const bool is_dma = argc == 4 && strcmp(argv[1], "--dma") == 0;
    const bool is_dma_list = argc == 4 && strcmp(argv[1], "--dma-list") == 0;
    const bool is_dma_channels = argc == 4 && strcmp(argv[1], "--dma-channels") == 0;
    const bool is_split = argc == 4 && strcmp(argv[1], "--split") == 0;
    const bool is_picture = argc == 4 && strcmp(argv[1], "--picture") == 0;
    const bool is_scroll = argc == 4 && strcmp(argv[1], "--scroll") == 0;
    const bool is_dma_irq = argc == 4 && strcmp(argv[1], "--dma-irq") == 0;
    const bool is_state = argc == 4 && strcmp(argv[1], "--state") == 0;
    CHECK(is_timing || argc == 4);
    const char *mode = is_timing ? argv[2] : NULL;
    CHECK(!is_timing || strcmp(mode, "paced") == 0 || strcmp(mode, "unpaced") == 0);
    const char *core_path = is_timing ? argv[3] : argv[1];
    if (is_ay || is_dma || is_dma_list || is_dma_channels || is_split || is_scroll ||
        is_dma_irq || is_picture || is_state)
        core_path = argv[2];
    void *module = dlopen(core_path, RTLD_LOCAL | RTLD_NOW);
    if (module == NULL) {
        fprintf(stderr, "cannot load libretro core: %s\n", dlerror());
        return EXIT_FAILURE;
    }
    retro_core core;
#define BIND(member)                                                        \
    do {                                                                    \
        void *symbol = dlsym(module, "retro_" #member);                       \
        _Static_assert(sizeof(core.member) == sizeof(symbol), "POSIX ABI"); \
        CHECK(symbol != NULL);                                              \
        memcpy(&core.member, &symbol, sizeof(symbol));                      \
    } while (0)
    BIND(api_version);
    BIND(set_environment);
    BIND(set_video_refresh);
    BIND(set_audio_sample);
    BIND(set_audio_sample_batch);
    BIND(set_input_poll);
    BIND(set_input_state);
    BIND(get_system_info);
    BIND(get_system_av_info);
    BIND(get_region);
    BIND(set_controller_port_device);
    BIND(init);
    BIND(deinit);
    BIND(load_game);
    BIND(unload_game);
    BIND(run);
    BIND(reset);
    BIND(serialize_size);
    BIND(serialize);
    BIND(unserialize);
#undef BIND

    static const char *const other_symbols[] = {
        "retro_load_game_special", "retro_cheat_reset", "retro_cheat_set",
        "retro_get_memory_data", "retro_get_memory_size"
    };
    for (size_t i = 0; i < sizeof(other_symbols) / sizeof(*other_symbols); ++i)
        CHECK(dlsym(module, other_symbols[i]) != NULL);

    CHECK(core.api_version() == RETRO_API_VERSION);
    CHECK(core.get_region() == RETRO_REGION_PAL);
    CHECK(core.serialize_size() == (size_t)GX4000_STATE_SIZE);
    struct retro_system_info info;
    core.get_system_info(&info);
    CHECK(info.library_version != NULL && strcmp(info.library_version, GEEKS4K_VERSION) == 0);
    CHECK(info.library_name != NULL && strcmp(info.library_name, "geeks4k") == 0);
    CHECK(!info.need_fullpath && strcmp(info.valid_extensions, "cpr") == 0);
    struct retro_system_av_info av;
    core.get_system_av_info(&av);
    CHECK(av.geometry.base_width == WIDTH && av.geometry.base_height == HEIGHT);
    CHECK(av.geometry.max_width == WIDTH && av.geometry.max_height == HEIGHT);
    CHECK(av.geometry.aspect_ratio == 177.0f / 136.0f);
    CHECK(av.timing.fps == 4000000.0 / 79872 && av.timing.sample_rate == 48000.0);
    host.accept_format = true;
    core.set_environment(environment);
    core.set_video_refresh(video);
    core.set_audio_sample(sample);
    core.set_audio_sample_batch(batch);
    core.set_input_poll(poll);
    core.set_input_state(input);
    core.init();
    if (is_timing) {
        diagnostic_frame_number observe = NULL;
        CHECK(symbol_frame_number(module, &observe));
        timing_mode = true;
        timing_run(&core, observe, mode, argv[4]);
        core.deinit();
        puts("timing diagnostic verified input witness, independent progress, completed frames and monotonic cadence");
    } else if (is_split) {
        test_screen_split(&core, argv[3], SPLIT_RUNS);
        core.deinit();
        puts("authored ASIC screen split frames match native output through libretro");
    } else if (is_picture) {
        test_screen_split(&core, argv[3], PICTURE_RUNS);
        core.deinit();
        puts("authored picture frames match native output through libretro");
    } else if (is_dma_irq) {
        test_dma_irq(&core, argv[3]);
        core.deinit();
        puts("authored ASIC DMA interrupt log verified through libretro");
    } else if (is_state) {
        test_state(&core, argv[3]);
        core.deinit();
        puts("libretro save and restore callbacks round-trip video, PCM and xrgb");
    } else if (is_scroll) {
        test_scroll(&core, argv[3]);
        core.deinit();
        puts("authored ASIC soft scroll pixels and frames verified through libretro");
    } else if (is_ay || is_dma || is_dma_list || is_dma_channels) {
        test_audio(&core, argv[3], is_dma || is_dma_channels ? 4 : is_dma_list ? 20 : AY_RUNS);
        core.deinit();
        printf("authored %s PCM matches native output through both libretro callback paths\n",
               is_dma ? "ASIC DMA" : is_dma_list ? "ASIC DMA list"
               : is_dma_channels ? "ASIC DMA channels" : "AY");
    } else {
        boot_test(&core, argv[2]);
        test_controls(&core, argv[3]);
        puts("libretro ABI, authored CPR, stereo PCM, both fire buttons and guest Pause verified");
    }
    CHECK(dlclose(module) == 0);
    return EXIT_SUCCESS;
}
