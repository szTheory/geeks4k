cmake_minimum_required(VERSION 3.20)
project(geeks4k LANGUAGES C)

file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/VERSION" GEEKS4K_VERSION LIMIT_COUNT 1)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/VERSION")
if(NOT GEEKS4K_VERSION MATCHES "^[0-9]+\\.[0-9]+\\.[0-9]+$")
    message(FATAL_ERROR "VERSION must hold one line of three dotted numbers")
endif()

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

add_library(geeks4k_machine STATIC src/gx4000.c src/cpr.c src/asic.c src/io_counter.c src/state.c)
target_include_directories(geeks4k_machine PUBLIC include)
set_target_properties(geeks4k_machine PROPERTIES
    POSITION_INDEPENDENT_CODE ON
    C_VISIBILITY_PRESET hidden)

add_library(geeks4k_libretro MODULE src/libretro.c)
target_link_libraries(geeks4k_libretro PRIVATE geeks4k_machine)
target_compile_definitions(geeks4k_libretro PRIVATE GEEKS4K_VERSION=\"${GEEKS4K_VERSION}\")
set_target_properties(geeks4k_libretro PROPERTIES PREFIX "" C_VISIBILITY_PRESET hidden)
install(TARGETS geeks4k_libretro LIBRARY DESTINATION lib RUNTIME DESTINATION lib)

include(CTest)
if(BUILD_TESTING)
    add_executable(cartridge_diagnostic tests/cartridge_diagnostic.c tests/fixture.c)
    target_link_libraries(cartridge_diagnostic PRIVATE geeks4k_machine)
    target_include_directories(cartridge_diagnostic PRIVATE src)
    if(UNIX)
        # The test-local naive DFT uses cos and sin; the C runtime's math
        # library is the only addition, and only on UNIX.
        target_link_libraries(cartridge_diagnostic PRIVATE m)
    endif()
    add_executable(sound_dma_diagnostic tests/sound_dma_diagnostic.c tests/fixture.c)
    target_link_libraries(sound_dma_diagnostic PRIVATE geeks4k_machine)
    target_include_directories(sound_dma_diagnostic PRIVATE src)
    add_executable(picture_diagnostic tests/picture_diagnostic.c tests/fixture.c)
    target_link_libraries(picture_diagnostic PRIVATE geeks4k_machine)
    target_include_directories(picture_diagnostic PRIVATE src)
    add_executable(io_counter_diagnostic tests/io_counter_diagnostic.c tests/fixture.c)
    target_link_libraries(io_counter_diagnostic PRIVATE geeks4k_machine)
    target_include_directories(io_counter_diagnostic PRIVATE src)
    add_executable(state_diagnostic tests/state_diagnostic.c tests/fixture.c)
    target_link_libraries(state_diagnostic PRIVATE geeks4k_machine)
    target_include_directories(state_diagnostic PRIVATE src)
    # The boot-loop localizer is a diagnostic tool, not a test. It lives under
    # tools/ and is outside the release bundle.
    add_executable(boot_loop_localize tools/boot-loop-localize.c)
    target_link_libraries(boot_loop_localize PRIVATE geeks4k_machine ${CMAKE_DL_LIBS})
    target_include_directories(boot_loop_localize PRIVATE src)
    target_compile_definitions(boot_loop_localize PRIVATE GEEKS4K_BOOT_RINGS=1)
    add_test(NAME gx4000_boot COMMAND cartridge_diagnostic boot)
    add_test(NAME gx4000_wait COMMAND cartridge_diagnostic wait)
    add_test(NAME gx4000_cpr_refusal COMMAND cartridge_diagnostic refusal)
    add_test(NAME gx4000_av COMMAND cartridge_diagnostic av)
    add_test(NAME gx4000_av_spectrum COMMAND cartridge_diagnostic spectrum)
    add_test(NAME gx4000_asic COMMAND cartridge_diagnostic asic)
    add_test(NAME gx4000_legacy_irq COMMAND cartridge_diagnostic legacy-irq)
    add_test(NAME gx4000_crtc_read COMMAND cartridge_diagnostic crtc-read)
    add_test(NAME gx4000_ppi_port_b COMMAND cartridge_diagnostic ppi-port-b)
    add_test(NAME gx4000_c1_fix COMMAND cartridge_diagnostic c1-fix)
    add_test(NAME gx4000_io_counter COMMAND io_counter_diagnostic self-check)
    add_test(NAME gx4000_io_counter_equivalence COMMAND io_counter_diagnostic equivalence)
    add_test(NAME gx4000_io_counter_boundaries COMMAND io_counter_diagnostic boundaries)
    add_test(NAME gx4000_state_size_pin COMMAND state_diagnostic size-pin)
    add_test(NAME gx4000_state_round_trip COMMAND state_diagnostic round-trip)
    add_test(NAME gx4000_state_hostile COMMAND state_diagnostic hostile)
    add_test(NAME gx4000_state_fresh COMMAND state_diagnostic fresh)
    add_test(NAME gx4000_state_omit COMMAND state_diagnostic omit)
    add_test(NAME gx4000_state_mid_frame COMMAND state_diagnostic mid-frame)
    add_test(NAME gx4000_state_tick_sweep COMMAND state_diagnostic tick-sweep)
    add_test(NAME gx4000_dma_state COMMAND sound_dma_diagnostic dma-state)
    add_test(NAME gx4000_dma_irq_state COMMAND sound_dma_diagnostic dma-irq-state)
    add_test(NAME gx4000_dma_irq_timing COMMAND sound_dma_diagnostic dma-irq-timing)
    add_test(NAME gx4000_rom_select COMMAND cartridge_diagnostic rom-select)
    foreach(picture_case size position clip sprites period vsync hsync arming replay
            extremes lines ticks sprite-area late-arming legacy-ink vsync-edge)
        add_test(NAME gx4000_picture_${picture_case}
            COMMAND picture_diagnostic ${picture_case})
    endforeach()
    if(UNIX)
        set(libretro_av_fixture "${CMAKE_CURRENT_BINARY_DIR}/libretro-av.cpr")
        set(libretro_asic_fixture "${CMAKE_CURRENT_BINARY_DIR}/libretro-asic.cpr")
        set(libretro_timing_fixture "${CMAKE_CURRENT_BINARY_DIR}/libretro-timing.cpr")
        set(libretro_ay_fixture "${CMAKE_CURRENT_BINARY_DIR}/libretro-ay.cpr")
        set(libretro_dma_fixture "${CMAKE_CURRENT_BINARY_DIR}/libretro-dma.cpr")
        set(libretro_split_fixture "${CMAKE_CURRENT_BINARY_DIR}/libretro-split.cpr")
        set(libretro_dma_list_fixture "${CMAKE_CURRENT_BINARY_DIR}/libretro-dma-list.cpr")
        set(libretro_dma_channels_fixture "${CMAKE_CURRENT_BINARY_DIR}/libretro-dma-channels.cpr")
        set(libretro_scroll_fixture "${CMAKE_CURRENT_BINARY_DIR}/libretro-scroll.cpr")
        set(libretro_dma_irq_fixture "${CMAKE_CURRENT_BINARY_DIR}/libretro-dma-irq.cpr")
        set(libretro_picture_fixture "${CMAKE_CURRENT_BINARY_DIR}/libretro-picture.cpr")
        set(libretro_state_fixture "${CMAKE_CURRENT_BINARY_DIR}/libretro-state.cpr")
        add_custom_command(
            OUTPUT "${libretro_av_fixture}" "${libretro_asic_fixture}" "${libretro_timing_fixture}"
                "${libretro_ay_fixture}" "${libretro_dma_fixture}" "${libretro_split_fixture}"
                "${libretro_dma_list_fixture}" "${libretro_dma_channels_fixture}"
                "${libretro_scroll_fixture}" "${libretro_dma_irq_fixture}"
                "${libretro_picture_fixture}" "${libretro_state_fixture}"
            COMMAND cartridge_diagnostic emit-av "${libretro_av_fixture}"
            COMMAND cartridge_diagnostic emit-asic "${libretro_asic_fixture}"
            COMMAND cartridge_diagnostic emit-timing "${libretro_timing_fixture}"
            COMMAND cartridge_diagnostic emit-ay "${libretro_ay_fixture}"
            COMMAND sound_dma_diagnostic emit-dma "${libretro_dma_fixture}"
            COMMAND cartridge_diagnostic emit-split "${libretro_split_fixture}"
            COMMAND sound_dma_diagnostic emit-dma-list "${libretro_dma_list_fixture}"
            COMMAND sound_dma_diagnostic emit-dma-channels "${libretro_dma_channels_fixture}"
            COMMAND cartridge_diagnostic emit-scroll "${libretro_scroll_fixture}"
            COMMAND sound_dma_diagnostic emit-dma-irq "${libretro_dma_irq_fixture}"
            COMMAND picture_diagnostic emit-picture "${libretro_picture_fixture}"
            COMMAND state_diagnostic emit-state "${libretro_state_fixture}"
            DEPENDS cartridge_diagnostic sound_dma_diagnostic picture_diagnostic
                state_diagnostic VERBATIM)
        add_custom_target(libretro_fixtures DEPENDS
            "${libretro_av_fixture}" "${libretro_asic_fixture}" "${libretro_timing_fixture}"
            "${libretro_ay_fixture}" "${libretro_dma_fixture}" "${libretro_split_fixture}"
            "${libretro_dma_list_fixture}" "${libretro_dma_channels_fixture}"
            "${libretro_scroll_fixture}" "${libretro_dma_irq_fixture}"
            "${libretro_picture_fixture}" "${libretro_state_fixture}")
        add_executable(libretro_diagnostic tests/libretro_diagnostic.c)
        target_include_directories(libretro_diagnostic PRIVATE src)
        target_compile_definitions(libretro_diagnostic PRIVATE GEEKS4K_VERSION=\"${GEEKS4K_VERSION}\")
        target_link_libraries(libretro_diagnostic PRIVATE geeks4k_machine ${CMAKE_DL_LIBS})
        add_dependencies(libretro_diagnostic libretro_fixtures geeks4k_libretro)
        add_test(NAME gx4000_ay COMMAND cartridge_diagnostic ay "${libretro_ay_fixture}")
        add_test(NAME gx4000_libretro_ay COMMAND libretro_diagnostic --ay
            "$<TARGET_FILE:geeks4k_libretro>" "${libretro_ay_fixture}")
        add_test(NAME gx4000_dma COMMAND sound_dma_diagnostic dma "${libretro_dma_fixture}")
        add_test(NAME gx4000_libretro_dma COMMAND libretro_diagnostic --dma
            "$<TARGET_FILE:geeks4k_libretro>" "${libretro_dma_fixture}")
        add_test(NAME gx4000_dma_list COMMAND sound_dma_diagnostic dma-list
            "${libretro_dma_list_fixture}")
        add_test(NAME gx4000_libretro_dma_list COMMAND libretro_diagnostic --dma-list
            "$<TARGET_FILE:geeks4k_libretro>" "${libretro_dma_list_fixture}")
        add_test(NAME gx4000_dma_channels COMMAND sound_dma_diagnostic dma-channels
            "${libretro_dma_channels_fixture}")
        add_test(NAME gx4000_libretro_dma_channels COMMAND libretro_diagnostic --dma-channels
            "$<TARGET_FILE:geeks4k_libretro>" "${libretro_dma_channels_fixture}")
        add_test(NAME gx4000_dma_irq COMMAND sound_dma_diagnostic dma-irq
            "${libretro_dma_irq_fixture}")
        add_test(NAME gx4000_libretro_dma_irq COMMAND libretro_diagnostic --dma-irq
            "$<TARGET_FILE:geeks4k_libretro>" "${libretro_dma_irq_fixture}")
        add_test(NAME gx4000_screen_split COMMAND cartridge_diagnostic split "${libretro_split_fixture}")
        add_test(NAME gx4000_libretro_screen_split COMMAND libretro_diagnostic --split
            "$<TARGET_FILE:geeks4k_libretro>" "${libretro_split_fixture}")
        add_test(NAME gx4000_scroll COMMAND cartridge_diagnostic scroll "${libretro_scroll_fixture}")
        add_test(NAME gx4000_libretro_scroll COMMAND libretro_diagnostic --scroll
            "$<TARGET_FILE:geeks4k_libretro>" "${libretro_scroll_fixture}")
        add_test(NAME gx4000_libretro_picture COMMAND libretro_diagnostic --picture
            "$<TARGET_FILE:geeks4k_libretro>" "${libretro_picture_fixture}")
        add_test(NAME gx4000_libretro_state COMMAND libretro_diagnostic --state
            "$<TARGET_FILE:geeks4k_libretro>" "${libretro_state_fixture}")
        add_test(NAME gx4000_libretro COMMAND libretro_diagnostic
            "$<TARGET_FILE:geeks4k_libretro>" "${libretro_av_fixture}" "${libretro_asic_fixture}")
        add_test(NAME gx4000_libretro_timing COMMAND libretro_diagnostic
            --timing unpaced "$<TARGET_FILE:geeks4k_libretro>" "${libretro_timing_fixture}")
        add_test(NAME gx4000_libretro_timing_replay COMMAND
            "${CMAKE_CURRENT_SOURCE_DIR}/tools/run-timing-diagnostic.sh" verify
            "$<TARGET_FILE:geeks4k_libretro>" "$<TARGET_FILE:libretro_diagnostic>"
            "${libretro_timing_fixture}")
        set_tests_properties(gx4000_libretro_timing PROPERTIES TIMEOUT 30)
        set_tests_properties(gx4000_libretro_timing_replay PROPERTIES TIMEOUT 120)
        add_test(NAME gx4000_doc_claims
            COMMAND sh "${CMAKE_CURRENT_SOURCE_DIR}/tests/doc_claims.sh")
        add_test(NAME gx4000_release_tooling
            COMMAND sh "${CMAKE_CURRENT_SOURCE_DIR}/tests/release_tooling.sh"
            "$<TARGET_FILE_DIR:geeks4k_libretro>")
        # The mutation suite took 250 s on macOS arm64 and 714-772 s in a
        # linux/amd64 container under Rosetta (Phase 33). Phase 37 grew it from
        # 124 to 128 cases: measured 278 s on macOS arm64 sanitized, 1004 s in
        # the linux/amd64 container normal, and over 1200 s in that container
        # sanitized, where the previous ceiling was hit. 2400 s covers the
        # slowest measured path with margin. Native CI runs the suite in about
        # two minutes; the container cost is a local-verification artifact, and
        # shrinking it is tracked in
        # .planning/todos/pending/2026-12-21-release-tooling-is-89-percent-of-the-suite.md.
        set_tests_properties(gx4000_release_tooling PROPERTIES TIMEOUT 2400)
        file(GENERATE OUTPUT "$<TARGET_FILE_DIR:geeks4k_libretro>/playtest-build.txt"
            CONTENT "geeks4k ${GEEKS4K_VERSION}
CMake ${CMAKE_VERSION}
Configuration $<IF:$<BOOL:$<CONFIG>>,$<CONFIG>,default>
C compiler ${CMAKE_C_COMPILER_ID} ${CMAKE_C_COMPILER_VERSION}
")
    endif()
endif()

if(CMAKE_C_COMPILER_ID MATCHES "Clang|GNU")
    target_compile_options(geeks4k_machine PRIVATE -Wall -Wextra)
    target_compile_options(geeks4k_libretro PRIVATE -Wall -Wextra)
    if(BUILD_TESTING)
        target_compile_options(cartridge_diagnostic PRIVATE -Wall -Wextra)
        target_compile_options(sound_dma_diagnostic PRIVATE -Wall -Wextra)
        target_compile_options(picture_diagnostic PRIVATE -Wall -Wextra)
        target_compile_options(io_counter_diagnostic PRIVATE -Wall -Wextra)
        target_compile_options(state_diagnostic PRIVATE -Wall -Wextra)
        target_compile_options(boot_loop_localize PRIVATE -Wall -Wextra)
    endif()
    if(TARGET libretro_diagnostic)
        target_compile_options(libretro_diagnostic PRIVATE -Wall -Wextra)
    endif()
endif()
