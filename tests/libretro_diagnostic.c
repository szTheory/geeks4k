#include "third_party/libretro.h"

#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(condition)                                                     \
    do {                                                                     \
        if (!(condition)) {                                                  \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #condition);   \
            exit(EXIT_FAILURE);                                              \
        }                                                                    \
    } while (0)

enum { WIDTH = 640, HEIGHT = 200, MAX_FIXTURE = 2048 };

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
} frontend;

static frontend host;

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
    CHECK(data != NULL && width == WIDTH && height == HEIGHT);
    CHECK(pitch == WIDTH * sizeof(uint32_t));
    memcpy(host.pixels, data, sizeof(host.pixels));
}

static void observe_sample(int16_t left, int16_t right)
{
    CHECK(host.polls == 1 && left == right);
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

static bool load_file(const retro_core *core, const char *path)
{
    FILE *file = fopen(path, "rb");
    CHECK(file != NULL);
    uint8_t content[MAX_FIXTURE];
    const size_t length = fread(content, 1, sizeof(content), file);
    CHECK(length > 0 && length < sizeof(content) && feof(file) && !ferror(file));
    CHECK(fclose(file) == 0);
    const struct retro_game_info game = {.data = content, .size = length};
    const bool loaded = core->load_game(&game);
    volatile uint8_t *borrowed = content;
    for (size_t i = 0; i < length; ++i)
        borrowed[i] = 0;
    return loaded;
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
    CHECK(host.pixels[0] == 0 && host.pixels[1] == 0);
    CHECK(run(core, 3) + 958 == (size_t)(4ULL * 79872 * 48000 / 4000000));
    CHECK(host.pixels[0] == UINT32_C(0xff0000) && host.pixels[1] == 0);
    CHECK(host.changes >= 69 && host.changes <= 80);
    CHECK(!core->load_game(&malformed));
    run(core, 1);
    CHECK(host.pixels[0] == UINT32_C(0xff0000));
    host.accept_format = false;
    CHECK(!load_file(core, path));
    run(core, 1);
    CHECK(host.pixels[0] == UINT32_C(0xff0000));
    host.accept_format = true;

    core->reset();
    CHECK(run(core, 1) == 958 && host.pixels[0] == 0);
    run(core, 2);
    CHECK(host.pixels[0] == UINT32_C(0xff0000));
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
    CHECK(host.pixels[12 * WIDTH + 24] == green);
    CHECK(host.pixels[12 * WIDTH + 40] != green);
    host.buttons[0] = UINT32_C(1) << RETRO_DEVICE_ID_JOYPAD_LEFT;
    run(core, 2);
    CHECK(host.pixels[12 * WIDTH + 24] == UINT32_C(0x0000ff));
    CHECK(host.pixels[12 * WIDTH + 40] == green);
    for (size_t which = 0; which < sizeof(marker_port) / sizeof(*marker_port); ++which) {
        host.buttons[0] = host.buttons[1] = 0;
        host.buttons[marker_port[which]] = UINT32_C(1) << marker_id[which];
        run(core, 2);
        for (size_t marker = 0; marker < sizeof(marker_port) / sizeof(*marker_port); ++marker)
            CHECK(host.pixels[16 * WIDTH + 80 + 16 * marker] == (which == marker ? green : red));
    }
    core->set_controller_port_device(0, RETRO_DEVICE_NONE);
    run(core, 2);
    CHECK(host.queried[0] == 0 && host.queried[1] != 0);
    CHECK(host.pixels[16 * WIDTH + 144] == red);
    core->deinit();
    expect_idle(core);
    core->init();
    CHECK(load_file(core, path));
    CHECK(run(core, 1) == 958);
    core->deinit();
}

int main(int argc, char **argv)
{
    CHECK(argc == 4);
    void *module = dlopen(argv[1], RTLD_LOCAL | RTLD_NOW);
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
#undef BIND

    static const char *const other_symbols[] = {
        "retro_load_game_special", "retro_serialize", "retro_unserialize",
        "retro_cheat_reset", "retro_cheat_set", "retro_get_memory_data", "retro_get_memory_size"
    };
    for (size_t i = 0; i < sizeof(other_symbols) / sizeof(*other_symbols); ++i)
        CHECK(dlsym(module, other_symbols[i]) != NULL);

    CHECK(core.api_version() == RETRO_API_VERSION);
    CHECK(core.get_region() == RETRO_REGION_PAL);
    CHECK(core.serialize_size() == 0);
    struct retro_system_info info;
    core.get_system_info(&info);
    CHECK(!info.need_fullpath && strcmp(info.valid_extensions, "cpr") == 0);
    struct retro_system_av_info av;
    core.get_system_av_info(&av);
    CHECK(av.geometry.base_width == WIDTH && av.geometry.base_height == HEIGHT);
    CHECK(av.timing.fps == 4000000.0 / 79872 && av.timing.sample_rate == 48000.0);
    host.accept_format = true;
    core.set_environment(environment);
    core.set_video_refresh(video);
    core.set_audio_sample(sample);
    core.set_audio_sample_batch(batch);
    core.set_input_poll(poll);
    core.set_input_state(input);
    core.init();
    boot_test(&core, argv[2]);
    test_controls(&core, argv[3]);
    CHECK(dlclose(module) == 0);
    puts("libretro ABI, authored CPR, stereo PCM, both fire buttons and guest Pause verified");
    return EXIT_SUCCESS;
}
