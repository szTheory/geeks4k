#include <libfuturo/libfuturo.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int synthetic_control(void)
{
    const char *id = "synthetic-v1";
    const lf_capability capabilities[] = {
        LF_CAP_LOGICAL_INPUT, LF_CAP_BOUNDED_EXECUTION,
        LF_CAP_SOFTWARE_VIDEO, LF_CAP_AUDIO,
    };
    lf_profile profile = {.struct_size = sizeof(profile)};
    if (lf_get_profile(id, NULL, &profile) != LF_OK ||
        profile.profile_id == NULL || strcmp(profile.profile_id, id) != 0)
        return 0;
    for (size_t i = 0; i < sizeof(capabilities) / sizeof(*capabilities); ++i) {
        uint32_t supported = 0;
        if (lf_get_capability(id, NULL, capabilities[i], &supported) != LF_OK ||
            supported != 1)
            return 0;
    }

    lf_instance *control = NULL;
    if (lf_create(id, NULL, &control) != LF_OK || control == NULL)
        return 0;
    const unsigned char content[] = {'L', 'F', 'T', '1'};
    lf_load_request load = {
        .struct_size = sizeof(load),
        .content_data = content,
        .content_size_bytes = sizeof(content)
    };
    lf_load_result loaded = {.struct_size = sizeof(loaded)};
    lf_input input = {.struct_size = sizeof(input), .buttons = 1};
    uint8_t pixels[4] = {0};
    int16_t pcm[2] = {0};
    lf_run_request request = {
        .struct_size = sizeof(request),
        .work_units = 1,
        .video_data = pixels,
        .video_capacity_bytes = sizeof(pixels),
        .video_stride_bytes = 2,
        .audio_data = pcm,
        .audio_capacity_samples = sizeof(pcm) / sizeof(*pcm)
    };
    lf_run_result result = {.struct_size = sizeof(result)};
    const int advanced = lf_load(control, &load, &loaded) == LF_OK &&
                         loaded.loaded == 1 &&
                         lf_set_input(control, &input) == LF_OK &&
                         lf_advance(control, &request, &result) == LF_OK;
    if (lf_destroy(&control) != LF_OK || !advanced ||
        result.actual_units != 1 || result.overshoot_units != 0 ||
        result.sampled_buttons != 1 || result.video_valid != 1 ||
        result.video_width != 2 || result.video_height != 2 ||
        result.video_format != LF_VIDEO_GRAY8 || result.audio_valid != 1 ||
        result.audio_produced_samples != 2 || result.audio_channels != 1 ||
        result.audio_encoding != LF_AUDIO_S16_NATIVE)
        return 0;

    printf("%s control: work=%u input=%u video=%ux%u pcm=%zu\n",
           id, result.actual_units, result.sampled_buttons, result.video_width,
           result.video_height, result.audio_produced_samples);
    return 1;
}

int main(void)
{
    if (!synthetic_control()) {
        fputs("libfuturo synthetic control failed\n", stderr);
        return EXIT_FAILURE;
    }

    const char *candidate = "gx4000-pal";
    lf_profile profile = {.struct_size = sizeof(profile)};
    lf_instance *machine = NULL;
    const lf_status get = lf_get_profile(candidate, NULL, &profile);
    const lf_status create = lf_create(candidate, NULL, &machine);
    const int refused = get == LF_INVALID_ARGUMENT &&
                        create == LF_INVALID_ARGUMENT && machine == NULL;
    if (machine != NULL)
        lf_destroy(&machine);
    printf("%s: profile query=%d, create=%d\n", candidate, (int)get, (int)create);
    if (!refused) {
        fputs("GX4000 profile recognition changed; inspect the pinned SDK contract\n", stderr);
        return EXIT_FAILURE;
    }

    puts("GX4000 source gap: the compiled profile dispatcher needs a GX4000 entry and adapter.");
    return EXIT_SUCCESS;
}
