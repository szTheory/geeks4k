#include "geeks4k/gx4000.h"

/* RetroArch v1.21.0 baee906ef35b99283f9a1a060a2ce5ac86159b63 (MIT).
 * SHA-256 194b45d8d4d20b5e4ea478e6d731d09326c1d299df8d83e1df3a721b3ae6ab32. */
#include "third_party/libretro.h"

#include <string.h>

#ifndef GEEKS4K_VERSION
#error "GEEKS4K_VERSION comes from the CMake build of the VERSION file"
#endif

enum {
    PAL_FRAME_TICKS = 64 * 312 * 4,
    AUDIO_CAPACITY = (1ULL * PAL_FRAME_TICKS * GX4000_AUDIO_RATE + GX4000_TICK_RATE - 1) /
                     GX4000_TICK_RATE
};

static retro_environment_t environment;
static retro_log_printf_t log_message;
static retro_video_refresh_t video_refresh;
static retro_audio_sample_t audio_sample;
static retro_audio_sample_batch_t audio_batch;
static retro_input_poll_t input_poll;
static retro_input_state_t input_state;
static bool pad_enabled[2] = {true, true};
static gx4000 *machine;
static uint32_t xrgb[GX4000_VIDEO_WIDTH * GX4000_VIDEO_HEIGHT];

#if defined(__GNUC__) || defined(__clang__)
#define GX4000_DIAGNOSTIC_EXPORT __attribute__((visibility("default")))
#else
#define GX4000_DIAGNOSTIC_EXPORT
#endif

GX4000_DIAGNOSTIC_EXPORT bool geeks4k_libretro_diagnostic_frame_number(uint64_t *number)
{
    gx4000_frame frame;
    if (machine == NULL || number == NULL || !gx4000_get_frame(machine, &frame))
        return false;
    *number = frame.number;
    return true;
}

static const struct {
    unsigned id;
    uint8_t switch_bit;
} pad_switches[] = {
    {RETRO_DEVICE_ID_JOYPAD_UP, GX4000_PAD_UP},
    {RETRO_DEVICE_ID_JOYPAD_DOWN, GX4000_PAD_DOWN},
    {RETRO_DEVICE_ID_JOYPAD_LEFT, GX4000_PAD_LEFT},
    {RETRO_DEVICE_ID_JOYPAD_RIGHT, GX4000_PAD_RIGHT},
    {RETRO_DEVICE_ID_JOYPAD_B, GX4000_PAD_FIRE_1},
    {RETRO_DEVICE_ID_JOYPAD_A, GX4000_PAD_FIRE_2}
};

static const struct retro_input_descriptor pad_descriptors[] = {
    {0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_UP, "Up"},
    {0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_DOWN, "Down"},
    {0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_LEFT, "Left"},
    {0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_RIGHT, "Right"},
    {0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_B, "Fire 1"},
    {0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_A, "Fire 2"},
    {0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_START, "Console Pause"},
    {1, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_UP, "Up"},
    {1, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_DOWN, "Down"},
    {1, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_LEFT, "Left"},
    {1, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_RIGHT, "Right"},
    {1, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_B, "Fire 1"},
    {1, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_A, "Fire 2"},
    {0, 0, 0, 0, NULL}
};

void retro_set_environment(retro_environment_t cb)
{
    environment = cb;
}

void retro_set_video_refresh(retro_video_refresh_t cb)
{
    video_refresh = cb;
}

void retro_set_audio_sample(retro_audio_sample_t cb)
{
    audio_sample = cb;
}

void retro_set_audio_sample_batch(retro_audio_sample_batch_t cb)
{
    audio_batch = cb;
}

void retro_set_input_poll(retro_input_poll_t cb)
{
    input_poll = cb;
}

void retro_set_input_state(retro_input_state_t cb)
{
    input_state = cb;
}

void retro_init(void)
{
    struct retro_log_callback callback = {0};
    if (environment != NULL && environment(RETRO_ENVIRONMENT_GET_LOG_INTERFACE, &callback))
        log_message = callback.log;
    else
        log_message = NULL;
}

void retro_deinit(void)
{
    retro_unload_game();
    log_message = NULL;
    pad_enabled[0] = true;
    pad_enabled[1] = true;
}

unsigned retro_api_version(void)
{
    return RETRO_API_VERSION;
}

void retro_get_system_info(struct retro_system_info *info)
{
    *info = (struct retro_system_info){
        .library_name = "geeks4k",
        .library_version = GEEKS4K_VERSION,
        .valid_extensions = "cpr",
        .need_fullpath = false,
        .block_extract = false
    };
}

void retro_get_system_av_info(struct retro_system_av_info *info)
{
    *info = (struct retro_system_av_info){
        .geometry = {
            GX4000_VIDEO_WIDTH, GX4000_VIDEO_HEIGHT, GX4000_VIDEO_WIDTH,
            GX4000_VIDEO_HEIGHT, 177.0f / 136.0f
        },
        .timing = {(double)GX4000_TICK_RATE / PAL_FRAME_TICKS, GX4000_AUDIO_RATE}
    };
}

void retro_set_controller_port_device(unsigned port, unsigned device)
{
    if (port < sizeof(pad_enabled) / sizeof(*pad_enabled))
        pad_enabled[port] = (device & RETRO_DEVICE_MASK) == RETRO_DEVICE_JOYPAD;
}

static void report_load_error(gx4000_status status)
{
    static const char *const details[] = {
        [GX4000_NO_CARTRIDGE] = "no cartridge bytes",
        [GX4000_MALFORMED_CARTRIDGE] = "malformed CPR",
        [GX4000_UNSUPPORTED_CARTRIDGE] = "unsupported cartridge format or bank",
        [GX4000_OUT_OF_MEMORY] = "out of memory"
    };
    if (log_message != NULL)
        log_message(RETRO_LOG_ERROR, "geeks4k: %s\n", details[status]);
}

bool retro_load_game(const struct retro_game_info *game)
{
    if (game == NULL || game->data == NULL || game->size == 0) {
        report_load_error(GX4000_NO_CARTRIDGE);
        return false;
    }
    enum retro_pixel_format format = RETRO_PIXEL_FORMAT_XRGB8888;
    if (environment == NULL || !environment(RETRO_ENVIRONMENT_SET_PIXEL_FORMAT, &format)) {
        if (log_message != NULL)
            log_message(RETRO_LOG_ERROR, "geeks4k: XRGB8888 is unavailable\n");
        return false;
    }

    gx4000 *target = machine;
    if (target == NULL)
        target = gx4000_create();
    if (target == NULL) {
        report_load_error(GX4000_OUT_OF_MEMORY);
        return false;
    }
    const gx4000_status status = gx4000_load(target, game->data, game->size);
    if (status != GX4000_OK) {
        if (machine == NULL)
            gx4000_destroy(target);
        report_load_error(status);
        return false;
    }

    machine = target;
    memset(xrgb, 0, sizeof(xrgb));
    environment(RETRO_ENVIRONMENT_SET_INPUT_DESCRIPTORS, (void *)pad_descriptors);
    return true;
}

void retro_unload_game(void)
{
    gx4000_destroy(machine);
    machine = NULL;
}

void retro_reset(void)
{
    if (machine != NULL) {
        gx4000_reset(machine);
        memset(xrgb, 0, sizeof(xrgb));
    }
}

static bool pressed(unsigned port, unsigned id)
{
    return input_state != NULL && pad_enabled[port] &&
           input_state(port, RETRO_DEVICE_JOYPAD, 0, id) != 0;
}

static uint8_t pad_state(unsigned port)
{
    uint8_t value = 0;
    for (size_t i = 0; i < sizeof(pad_switches) / sizeof(*pad_switches); ++i) {
        if (pressed(port, pad_switches[i].id))
            value |= pad_switches[i].switch_bit;
    }
    return value;
}

static void submit_video(void)
{
    if (video_refresh == NULL)
        return;
    gx4000_frame frame;
    if (gx4000_get_frame(machine, &frame)) {
        for (unsigned y = 0; y < frame.height; ++y) {
            const uint8_t *row = frame.rgb + y * frame.stride;
            for (unsigned x = 0; x < frame.width; ++x) {
                const uint8_t *pixel = row + x * 3;
                xrgb[y * GX4000_VIDEO_WIDTH + x] =
                    ((uint32_t)pixel[0] << 16) | ((uint32_t)pixel[1] << 8) | pixel[2];
            }
        }
    }
    video_refresh(xrgb, GX4000_VIDEO_WIDTH, GX4000_VIDEO_HEIGHT,
                  GX4000_VIDEO_WIDTH * sizeof(*xrgb));
}

static void submit_audio(const int16_t *mono, size_t frames)
{
    if (audio_batch != NULL) {
        int16_t stereo[AUDIO_CAPACITY * 2];
        for (size_t i = 0; i < frames; ++i) {
            stereo[2 * i] = mono[i];
            stereo[2 * i + 1] = mono[i];
        }
        audio_batch(stereo, frames);
    } else if (audio_sample != NULL) {
        for (size_t i = 0; i < frames; ++i)
            audio_sample(mono[i], mono[i]);
    }
}

void retro_run(void)
{
    if (machine == NULL)
        return;
    if (input_poll != NULL)
        input_poll();
    gx4000_set_input(machine, pad_state(0), pad_state(1), pressed(0, RETRO_DEVICE_ID_JOYPAD_START));

    int16_t mono[AUDIO_CAPACITY];
    size_t frames = 0;
    if (gx4000_advance_audio(machine, PAL_FRAME_TICKS, mono, AUDIO_CAPACITY, &frames)) {
        submit_video();
        submit_audio(mono, frames);
    }
}

unsigned retro_get_region(void)
{
    return RETRO_REGION_PAL;
}

bool retro_load_game_special(unsigned type, const struct retro_game_info *info, size_t count)
{
    (void)type;
    (void)info;
    (void)count;
    return false;
}

size_t retro_serialize_size(void)
{
    return GX4000_STATE_SIZE;
}

bool retro_serialize(void *data, size_t size)
{
    if (machine == NULL || data == NULL || size < (size_t)GX4000_STATE_SIZE)
        return false;
    return gx4000_save_state(machine, data, size) == GX4000_OK;
}

bool retro_unserialize(const void *data, size_t size)
{
    if (machine == NULL || data == NULL || size != (size_t)GX4000_STATE_SIZE)
        return false;
    if (gx4000_load_state(machine, data, size) != GX4000_OK)
        return false;
    memset(xrgb, 0, sizeof(xrgb));
    return true;
}

void retro_cheat_reset(void)
{
}

void retro_cheat_set(unsigned index, bool enabled, const char *code)
{
    (void)index;
    (void)enabled;
    (void)code;
}

void *retro_get_memory_data(unsigned id)
{
    (void)id;
    return NULL;
}

size_t retro_get_memory_size(unsigned id)
{
    (void)id;
    return 0;
}
