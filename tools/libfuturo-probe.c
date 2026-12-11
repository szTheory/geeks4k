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
        profile.profile_id == NULL || strcmp(profile.profile_id, id) != 0 ||
        profile.core_id == NULL || strcmp(profile.core_id, "synthetic") != 0 ||
        profile.effective_configuration_id == NULL ||
        strcmp(profile.effective_configuration_id, "synthetic-default") != 0 ||
        profile.build_id == NULL || profile.build_id[0] == '\0' ||
        profile.max_work_units == 0 || profile.max_work_units == UINT32_MAX)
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
    const uint8_t expected_pixels[] = {1, 2, 1, 3};
    const int valid_output =
        result.actual_units == 1 && result.overshoot_units == 0 &&
        result.cumulative_units == 1 && result.time_unit == LF_TIME_SYNTHETIC_STEP &&
        result.stop_reason == LF_STOP_BUDGET_REACHED &&
        result.video_stride_bytes == 2 && result.video_extent_bytes == 4 &&
        result.sampled_buttons == 1 && result.video_valid == 1 &&
        result.video_width == 2 && result.video_height == 2 &&
        result.video_format == LF_VIDEO_GRAY8 && result.audio_valid == 1 &&
        result.audio_produced_samples == 2 && result.audio_channels == 1 &&
        result.audio_encoding == LF_AUDIO_S16_NATIVE &&
        memcmp(pixels, expected_pixels, sizeof(pixels)) == 0 &&
        pcm[0] == 32 && pcm[1] == -32;

    const uint8_t pixel_canary[] = {0x55, 0x66, 0x77, 0x88};
    const int16_t pcm_canary[] = {123, -456};
    memcpy(pixels, pixel_canary, sizeof(pixels));
    memcpy(pcm, pcm_canary, sizeof(pcm));
    request.work_units = profile.max_work_units + 1;
    lf_run_result refused = {.struct_size = sizeof(refused)};
    const int refused_budget =
        advanced && lf_advance(control, &request, &refused) == LF_LIMIT_EXCEEDED &&
        refused.stop_reason == LF_STOP_REJECTED && refused.cumulative_units == 1 &&
        refused.actual_units == 0 && refused.video_valid == 0 &&
        refused.audio_valid == 0;
    if (lf_destroy(&control) != LF_OK || !advanced || !valid_output ||
        !refused_budget || memcmp(pixels, pixel_canary, sizeof(pixels)) != 0 ||
        memcmp(pcm, pcm_canary, sizeof(pcm)) != 0)
        return 0;

    printf("%s control: core=%s configuration=%s build=%s\n", id,
           profile.core_id, profile.effective_configuration_id, profile.build_id);
    printf("work=%u input=%u; verified pixels=1,2,1,3 pcm=32,-32 and above-budget refusal\n",
           result.actual_units, result.sampled_buttons);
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

    puts("GX4000 SDK gap: the compiled profile dispatcher needs a GX4000 entry and adapter.");
    return EXIT_SUCCESS;
}
