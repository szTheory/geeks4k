/*
 * boot-loop-localize - a bounded boot-loop localizer for the Geeks4K GX4000
 * machine.
 *
 * It runs each cartridge named after the "--" separator for a fixed number of
 * PAL frames with no input, then prints one neutral evidence line and, when
 * the diagnostic capture is compiled in, the last-N PC ring, the last-N I/O
 * ring, the machine state at the bound and the existing I/O counter report.
 * The decision shape (a fixed machine-time bound, a fixed stop order and an
 * evidence-only report that carries counts but never a path, a wall-clock time
 * or a verdict word) follows the private black-screen harness. This is a
 * diagnostic, not a test: the stop token is the observation.
 *
 * It uses only the public gx4000_* API plus the internal diagnostic header. It
 * lives under tools/ and is outside the release bundle.
 *
 * The ring, snapshot and loop accessors were added after tag v0.14.0, so every
 * reference to them sits inside #ifdef GEEKS4K_BOOT_RINGS. Building the same
 * source against v0.14.0 (the guard undefined) prints rings=unavailable and
 * loop=unavailable and falls back to the base fetch accessor.
 *
 * Build (from the checkout root, after configuring a build with BUILD_TESTING):
 *   cmake --build <build-dir> --target boot_loop_localize
 *
 * Usage:
 *   boot-loop-localize --bound-frames N [--chunk-frames N]
 *                      [--libretro-core PATH] -- CPR...
 *
 * The output never names an input path, a commercial title or a cartridge
 * digest; a private wrapper supplies the labels.
 */

#include "diagnostic.h"

#include <inttypes.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if !defined(_WIN32)
#include <dlfcn.h>

#include "third_party/libretro.h"
#endif

/* One PAL frame at the core's own rate: 64 characters x 312 lines x 4 ticks. */
enum { PAL_FRAME_TICKS = 64 * 312 * 4 };

/* The largest a 32-bank CPR container can be: 12 + 32 * (8 + 16384). The tool
 * does not include the internal cpr.h, so the bound is stated here. */
enum { CPR_MAX_BYTES = 12 + 32 * (8 + 16384) };

static void usage(void)
{
    fprintf(stderr,
            "usage: boot-loop-localize --bound-frames N [--chunk-frames N] "
            "[--libretro-core PATH] -- CPR...\n");
    exit(2);
}

/* A positive decimal with no sign, whitespace or trailing characters. The
 * frame count is also required to fit the tick argument of gx4000_advance, so
 * value * PAL_FRAME_TICKS must not exceed UINT32_MAX. */
static bool parse_frames(const char *text, uint64_t *out)
{
    if (text == NULL || *text == '\0')
        return false;
    uint64_t value = 0;
    for (const char *at = text; *at != '\0'; ++at) {
        if (*at < '0' || *at > '9')
            return false;
        const uint64_t digit = (uint64_t)(*at - '0');
        if (value > (UINT64_MAX - digit) / 10)
            return false;
        value = value * 10 + digit;
    }
    if (value == 0 || value > UINT32_MAX / (uint64_t)PAL_FRAME_TICKS)
        return false;
    *out = value;
    return true;
}

/* A bounded reader: it refuses a zero-length, oversize or unreadable file and
 * never echoes the path. */
static bool read_cartridge(const char *path, uint8_t **out, size_t *size_out)
{
    FILE *file = fopen(path, "rb");
    if (file == NULL)
        return false;
    if (fseek(file, 0, SEEK_END) != 0) {
        fclose(file);
        return false;
    }
    const long length = ftell(file);
    if (length <= 0 || (unsigned long)length > CPR_MAX_BYTES ||
        fseek(file, 0, SEEK_SET) != 0) {
        fclose(file);
        return false;
    }
    uint8_t *bytes = malloc((size_t)length);
    if (bytes == NULL) {
        fclose(file);
        return false;
    }
    if (fread(bytes, 1, (size_t)length, file) != (size_t)length) {
        free(bytes);
        fclose(file);
        return false;
    }
    fclose(file);
    *out = bytes;
    *size_out = (size_t)length;
    return true;
}

/* FNV-1a-64, the project's identity family. It is a digest for dedup, not a
 * security claim. */
static uint64_t fnv1a64(const void *data, size_t size)
{
    const uint8_t *bytes = data;
    uint64_t hash = UINT64_C(14695981039346656037);
    for (size_t i = 0; i < size; ++i) {
        hash ^= bytes[i];
        hash *= UINT64_C(1099511628211);
    }
    return hash;
}

static const char *load_token(gx4000_status status)
{
    switch (status) {
    case GX4000_OK: return "ok";
    case GX4000_NO_CARTRIDGE: return "no_cartridge";
    case GX4000_MALFORMED_CARTRIDGE: return "malformed";
    case GX4000_UNSUPPORTED_CARTRIDGE: return "unsupported";
    case GX4000_OUT_OF_MEMORY: return "oom";
    default: return "other";
    }
}

static int frame_is_black(const gx4000_frame *frame)
{
    const uint8_t *row = frame->rgb;
    for (unsigned y = 0; y < frame->height; ++y, row += frame->stride) {
        for (size_t i = 0; i < (size_t)frame->width * 3; ++i) {
            if (row[i] != 0)
                return 0;
        }
    }
    return 1;
}

typedef struct {
    uint64_t frames;          /* distinct published frame numbers observed */
    uint64_t distinct;        /* frame-digest changes observed */
    uint64_t first_frame;     /* frame number of the first publish */
    uint64_t first_tick;      /* machine tick at the first observed publish */
    int first_black;          /* -1 unknown, else the first frame's zero test */
    uint64_t nonblack_frames; /* published frames with any non-zero byte */
    int have_nonblack;
    uint64_t first_nonblack_frame;
    uint64_t last_frame;
    uint64_t last_digest;
} run_result;

/* Advance in fixed frame chunks up to the bound and sample the published frame
 * after each chunk. A publish whose frame number has not changed is the same
 * frame, so it is not counted twice. */
static void run_bounded(gx4000 *machine, uint64_t bound, uint64_t chunk,
                        run_result *out)
{
    memset(out, 0, sizeof(*out));
    out->first_black = -1;
    out->last_digest = 0;
    uint64_t done = 0;
    uint64_t last_number = 0;
    while (done < bound) {
        uint64_t step = bound - done;
        if (step > chunk)
            step = chunk;
        if (!gx4000_advance(machine, (uint32_t)(step * PAL_FRAME_TICKS)))
            break;
        done += step;

        gx4000_frame frame;
        if (!gx4000_get_frame(machine, &frame))
            continue;
        if (out->frames != 0 && frame.number == last_number)
            continue;
        last_number = frame.number;
        ++out->frames;
        out->last_frame = frame.number;

        const int black = frame_is_black(&frame);
        if (out->frames == 1) {
            out->first_frame = frame.number;
            out->first_tick = done * PAL_FRAME_TICKS;
            out->first_black = black;
        }
        if (!black) {
            ++out->nonblack_frames;
            if (!out->have_nonblack) {
                out->have_nonblack = 1;
                out->first_nonblack_frame = frame.number;
            }
        }

        const uint64_t digest =
            fnv1a64(frame.rgb, (size_t)frame.height * frame.stride);
        if (out->distinct == 0 || digest != out->last_digest) {
            ++out->distinct;
            out->last_digest = digest;
        }
    }
}

#ifdef GEEKS4K_BOOT_RINGS
static void print_line(void *context, const char *line)
{
    (void)context;
    printf("%s\n", line);
}

/* Fixed-format state lines at the bound. The first token of each is
 * BOOT-STATE index=N so a wrapper can group them. */
static void print_state(int index, const gx4000_diagnostic_state *state)
{
    printf("BOOT-STATE index=%d tick=%" PRIu64 " frame=%" PRIu64
           " line=%u column=%u crtc_select=%u vsync=%d armed=%d\n",
           index, state->tick, state->frame_number, state->line, state->column,
           state->crtc_select, state->vsync ? 1 : 0, state->armed ? 1 : 0);

    char line[1024];
    int used = snprintf(line, sizeof(line), "BOOT-STATE index=%d crtc", index);
    for (unsigned i = 0; i < 18; ++i)
        used += snprintf(line + used, sizeof(line) - (size_t)used, " r%u=%02X",
                         i, (unsigned)state->crtc_reg[i]);
    printf("%s\n", line);

    printf("BOOT-STATE index=%d ppi a=%02X c=%02X control=%02X\n", index,
           (unsigned)state->ppi_a, (unsigned)state->ppi_c,
           (unsigned)state->ppi_control);

    used = snprintf(line, sizeof(line), "BOOT-STATE index=%d ink", index);
    for (unsigned i = 0; i < 32; ++i)
        used += snprintf(line + used, sizeof(line) - (size_t)used, " %03X",
                         (unsigned)state->ink[i]);
    printf("%s\n", line);

    printf("BOOT-STATE index=%d asic unlocked=%d rmr2=%02X ivr=%02X pri=%02X"
           " split_line=%02X split_address=%04X\n",
           index, state->asic_unlocked ? 1 : 0, (unsigned)state->asic_rmr2,
           (unsigned)state->asic_ivr, (unsigned)state->asic_pri,
           (unsigned)state->asic_split_line,
           (unsigned)state->asic_split_address);
}
#endif

#if !defined(_WIN32)
/* The libretro-surface probe measures the path RetroArch calls: retro_run()
 * and the core's own video_refresh delivery. It is separate from the guest
 * frame count, because submit_video() calls the frontend callback even when
 * gx4000_get_frame() returns false. It never prints the core or cart path. */
typedef struct {
    uint64_t calls;
    uint64_t distinct;
} surface_result;

static uint64_t surface_calls;
static uint64_t surface_distinct;
static uint64_t surface_last_hash;
static bool surface_have_hash;

static void surface_video_refresh(const void *data, unsigned width,
                                  unsigned height, size_t pitch)
{
    (void)width;
    ++surface_calls;
    if (data == NULL)
        return;
    const uint64_t hash = fnv1a64(data, pitch * height);
    if (!surface_have_hash || hash != surface_last_hash) {
        ++surface_distinct;
        surface_last_hash = hash;
        surface_have_hash = true;
    }
}

static bool surface_environment(unsigned command, void *data)
{
    if (command == RETRO_ENVIRONMENT_SET_PIXEL_FORMAT)
        return data != NULL &&
               *(const enum retro_pixel_format *)data ==
                   RETRO_PIXEL_FORMAT_XRGB8888;
    if (command == RETRO_ENVIRONMENT_SET_INPUT_DESCRIPTORS)
        return true;
    return false;
}

static void surface_audio_sample(int16_t left, int16_t right)
{
    (void)left;
    (void)right;
}

static size_t surface_audio_batch(const int16_t *data, size_t frames)
{
    (void)data;
    return frames;
}

static void surface_input_poll(void)
{
}

static int16_t surface_input_state(unsigned port, unsigned device,
                                   unsigned index, unsigned id)
{
    (void)port;
    (void)device;
    (void)index;
    (void)id;
    return 0;
}

#define LOAD_SYMBOL(name)                                                     \
    do {                                                                      \
        *(void **)(&name) = dlsym(library, #name);                            \
        if ((name) == NULL) {                                                 \
            dlclose(library);                                                 \
            return false;                                                     \
        }                                                                     \
    } while (0)

/* Load the core, deliver the same callback path RetroArch uses, run it exactly
 * bound times and report surface deliveries. Returns false on a load failure;
 * the caller refuses the title rather than inventing a surface fact. */
static bool run_surface(const char *core_path, const char *cart_path,
                        const uint8_t *bytes, size_t size, uint64_t bound,
                        surface_result *out)
{
    surface_calls = 0;
    surface_distinct = 0;
    surface_last_hash = 0;
    surface_have_hash = false;

    void *library = dlopen(core_path, RTLD_NOW | RTLD_LOCAL);
    if (library == NULL)
        return false;

    void (*retro_set_environment)(retro_environment_t);
    void (*retro_set_video_refresh)(retro_video_refresh_t);
    void (*retro_set_audio_sample)(retro_audio_sample_t);
    void (*retro_set_audio_sample_batch)(retro_audio_sample_batch_t);
    void (*retro_set_input_poll)(retro_input_poll_t);
    void (*retro_set_input_state)(retro_input_state_t);
    void (*retro_init)(void);
    bool (*retro_load_game)(const struct retro_game_info *);
    void (*retro_run)(void);
    void (*retro_deinit)(void);
    LOAD_SYMBOL(retro_set_environment);
    LOAD_SYMBOL(retro_set_video_refresh);
    LOAD_SYMBOL(retro_set_audio_sample);
    LOAD_SYMBOL(retro_set_audio_sample_batch);
    LOAD_SYMBOL(retro_set_input_poll);
    LOAD_SYMBOL(retro_set_input_state);
    LOAD_SYMBOL(retro_init);
    LOAD_SYMBOL(retro_load_game);
    LOAD_SYMBOL(retro_run);
    LOAD_SYMBOL(retro_deinit);

    retro_set_environment(surface_environment);
    retro_set_video_refresh(surface_video_refresh);
    retro_set_audio_sample(surface_audio_sample);
    retro_set_audio_sample_batch(surface_audio_batch);
    retro_set_input_poll(surface_input_poll);
    retro_set_input_state(surface_input_state);
    retro_init();

    const struct retro_game_info game = {cart_path, bytes, size, NULL};
    if (!retro_load_game(&game)) {
        retro_deinit();
        dlclose(library);
        return false;
    }

    for (uint64_t f = 0; f < bound; ++f)
        retro_run();

    retro_deinit();
    dlclose(library);
    out->calls = surface_calls;
    out->distinct = surface_distinct;
    return true;
}
#endif

int main(int argc, char **argv)
{
    uint64_t bound = 0;
    uint64_t chunk = 1;
    const char *core_path = NULL;
    bool have_bound = false;
    int first = -1;
    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--") == 0) {
            first = i + 1;
            break;
        }
        if (strcmp(argv[i], "--bound-frames") == 0 && i + 1 < argc) {
            if (!parse_frames(argv[++i], &bound))
                usage();
            have_bound = true;
        } else if (strcmp(argv[i], "--chunk-frames") == 0 && i + 1 < argc) {
            if (!parse_frames(argv[++i], &chunk))
                usage();
        } else if (strcmp(argv[i], "--libretro-core") == 0 && i + 1 < argc) {
            core_path = argv[++i];
        } else {
            usage();
        }
    }
    if (!have_bound || first < 0 || first >= argc)
        usage();

    for (int i = first; i < argc; ++i) {
        const int index = i - first + 1;
        uint8_t *bytes = NULL;
        size_t size = 0;
        if (!read_cartridge(argv[i], &bytes, &size)) {
            fprintf(stderr,
                    "boot-loop-localize: cannot read cartridge %d\n", index);
            return 2;
        }

        gx4000 *machine = gx4000_create();
        if (machine == NULL) {
            free(bytes);
            return 2;
        }
#ifdef GEEKS4K_BOOT_RINGS
        /* Enable before load so the load reset preserves the counter. */
        if (!gx4000_diagnostic_io_counter_enable(machine)) {
            gx4000_destroy(machine);
            free(bytes);
            return 2;
        }
#endif
        const gx4000_status status = gx4000_load(machine, bytes, size);
        /* bytes stays alive for the optional surface probe below. */

        run_result result;
        memset(&result, 0, sizeof(result));
        result.first_black = -1;
        if (status == GX4000_OK)
            run_bounded(machine, bound, chunk, &result);

        const char *stop;
        if (status != GX4000_OK)
            stop = "load_refusal";
        else if (result.frames == 0)
            stop = "no_frame";
        else if (result.first_black == 1 && result.nonblack_frames == 0)
            stop = "black";
        else if (result.distinct <= 1)
            stop = "static";
        else
            stop = "none";

        char first_frame[24], first_tick[24], first_black[8];
        char first_nonblack[24];
        if (result.frames == 0) {
            snprintf(first_frame, sizeof(first_frame), "none");
            snprintf(first_tick, sizeof(first_tick), "none");
            snprintf(first_black, sizeof(first_black), "none");
        } else {
            snprintf(first_frame, sizeof(first_frame), "%" PRIu64,
                     result.first_frame);
            snprintf(first_tick, sizeof(first_tick), "%" PRIu64,
                     result.first_tick);
            snprintf(first_black, sizeof(first_black), "%d", result.first_black);
        }
        if (result.have_nonblack)
            snprintf(first_nonblack, sizeof(first_nonblack), "%" PRIu64,
                     result.first_nonblack_frame);
        else
            snprintf(first_nonblack, sizeof(first_nonblack), "none");

        char loop[32];
#ifdef GEEKS4K_BOOT_RINGS
        const unsigned period = gx4000_diagnostic_loop_period(machine);
        if (period != 0)
            snprintf(loop, sizeof(loop), "period-%u", period);
        else
            snprintf(loop, sizeof(loop), "none");
        const char *rings = "ok";
#else
        snprintf(loop, sizeof(loop), "unavailable");
        const char *rings = "unavailable";
#endif

        printf("BOOT-LOCALIZE index=%d bound_frames=%u format=1"
               " chunk_frames=%u load=%s frames=%llu distinct=%llu"
               " first_frame=%s first_tick=%s first_black=%s"
               " nonblack_frames=%llu first_nonblack=%s last_frame=%llu"
               " stop=%s loop=%s rings=%s evidence=none\n",
               index, (unsigned)bound, (unsigned)chunk, load_token(status),
               (unsigned long long)result.frames,
               (unsigned long long)result.distinct, first_frame, first_tick,
               first_black, (unsigned long long)result.nonblack_frames,
               first_nonblack, (unsigned long long)result.last_frame, stop, loop,
               rings);

#ifdef GEEKS4K_BOOT_RINGS
        gx4000_diagnostic_io_counter_ring_report(machine, print_line, NULL);
        const gx4000_diagnostic_state state = gx4000_diagnostic_snapshot(machine);
        print_state(index, &state);
        gx4000_diagnostic_io_counter_report(machine, print_line, NULL);
#else
        gx4000_fetch fetches[GX4000_TRACE_LENGTH];
        const size_t count = gx4000_diagnostic_fetches(machine, fetches);
        for (size_t f = 0; f < count; ++f)
            printf("BOOT-TRACE index=%d seq=%u address=%04X opcode=%02X"
                   " tick=%" PRIu64 "\n",
                   index, (unsigned)(f + 1), (unsigned)fetches[f].address,
                   (unsigned)fetches[f].opcode, fetches[f].tick);
#endif

        if (core_path != NULL) {
#if defined(_WIN32)
            printf("BOOT-SURFACE index=%d unavailable=1\n", index);
#else
            surface_result surface;
            if (!run_surface(core_path, argv[i], bytes, size, bound,
                             &surface)) {
                fprintf(stderr,
                        "boot-loop-localize: cannot probe the libretro core "
                        "for cartridge %d\n",
                        index);
                gx4000_destroy(machine);
                free(bytes);
                return 2;
            }
            printf("BOOT-SURFACE index=%d calls=%llu distinct=%llu"
                   " guest_frames=%llu\n",
                   index, (unsigned long long)surface.calls,
                   (unsigned long long)surface.distinct,
                   (unsigned long long)result.frames);
#endif
        }

        gx4000_destroy(machine);
        free(bytes);
    }
    return 0;
}
