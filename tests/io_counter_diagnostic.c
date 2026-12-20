#include "diagnostic.h"
#include "fixture.h"

#include <string.h>

enum { CAPTURE_LINES = 64, CAPTURE_WIDTH = 384 };

typedef struct {
    char line[CAPTURE_LINES][CAPTURE_WIDTH];
    size_t count;
} line_capture;

static void capture(void *context, const char *line)
{
    line_capture *out = context;
    CHECK(out->count < CAPTURE_LINES);
    CHECK(strlen(line) < CAPTURE_WIDTH);
    strcpy(out->line[out->count++], line);
}

static void expect_lines(const line_capture *got, const char *const *expected,
                         size_t expected_count)
{
    if (got->count != expected_count) {
        fprintf(stderr, "got %zu lines, want %zu:\n", got->count,
                expected_count);
        for (size_t i = 0; i < got->count; ++i)
            fprintf(stderr, "  got:  %s\n", got->line[i]);
        exit(EXIT_FAILURE);
    }
    for (size_t i = 0; i < expected_count; ++i) {
        if (strcmp(got->line[i], expected[i]) != 0) {
            fprintf(stderr, "line %zu:\n  got:  %s\n  want: %s\n", i,
                    got->line[i], expected[i]);
            exit(EXIT_FAILURE);
        }
    }
}

static void capture_report(gx4000 *machine, line_capture *out)
{
    memset(out, 0, sizeof(*out));
    gx4000_diagnostic_io_counter_report(machine, capture, out);
}

/* The fixture writes 0 to port 0x0000 once and then halts. 512 ticks covers
 * the DI, LD BC, LD A and OUT sequence with WAIT stretching. */
enum { SELF_CHECK_TICKS = 512 };

static fixture self_check_fixture(void)
{
    fixture code = {0};
    const uint8_t di = 0xf3;
    append(&code, &di, 1);
    out_byte(&code, 0x00, 0x00);
    const uint8_t halt = 0x76;
    append(&code, &halt, 1);
    return wrap_cartridge(&code, 0);
}

static void capture_enabled_report(line_capture *out)
{
    const fixture image = self_check_fixture();
    gx4000 *machine = gx4000_create();
    CHECK(machine != NULL);
    CHECK(gx4000_diagnostic_io_counter_enable(machine));
    CHECK(gx4000_load(machine, image.bytes, image.size) == GX4000_OK);
    CHECK(gx4000_advance(machine, SELF_CHECK_TICKS));
    capture_report(machine, out);
    gx4000_destroy(machine);
}

static void self_check(void)
{
    gx4000 *machine = gx4000_create();
    CHECK(machine != NULL);

    /* Before enablement the counter is absent, so the report is one line. */
    line_capture disabled = {0};
    capture_report(machine, &disabled);
    static const char *const disabled_expected[] = {
        "IO-COUNTER format=1 enabled=0"
    };
    expect_lines(&disabled, disabled_expected, 1);

    CHECK(gx4000_diagnostic_io_counter_enable(machine));
    const fixture image = self_check_fixture();
    CHECK(gx4000_load(machine, image.bytes, image.size) == GX4000_OK);
    CHECK(gx4000_advance(machine, SELF_CHECK_TICKS));
    line_capture first = {0};
    capture_report(machine, &first);

    /* The single OUT at port 0x0000 increments port_write[0x00] once, and the
     * same access matches three device branches independently: the upper bank
     * (port bit 13 clear), PPI register 0 (port bit 11 clear, which drives the
     * PSG with C >> 6 == 0) and CRTC select 0 (port bit 14 clear, register
     * bits 0). The first-seen fields are machine values: the OUT runs at tick
     * 36, after five released fetches, on CRTC line 0 (a 64-character line is
     * 256 ticks) with RMR2 still 0.
     *
     * The reset CRTC registers make the HSYNC condition true every 16
     * characters (R0 = R2 = 0), so the 512-tick window records 8 line starts
     * even though the guest performs no DMA setup; the first is at tick 4
     * before any fetch has been released. */
    static const char *const expected[] = {
        "IO-COUNTER format=1 enabled=1 ticks=512",
        "IO-COUNTER totals port_read=0 port_write=1 crtc_select=1 crtc_write=0 crtc_read=0 ppi_read=0 ppi_write=1 psg_drive=1 gate_array=0 upper_bank=1 asic_read=0 asic_write=0 dma_line=8 dma_active_line=0 dma_slot=0 dma_load=0",
        "IO-COUNTER port write index=00 count=1 first_tick=36 first_fetch=5 first_line=0 first_map=00",
        "IO-COUNTER crtc select index=0 count=1 first_tick=36 first_fetch=5 first_line=0 first_map=00",
        "IO-COUNTER ppi write index=0 count=1 first_tick=36 first_fetch=5 first_line=0 first_map=00",
        "IO-COUNTER psg drive index=0 count=1 first_tick=36 first_fetch=5 first_line=0 first_map=00",
        "IO-COUNTER upper bank count=1 first_tick=36 first_fetch=5 first_line=0 first_map=00",
        "IO-COUNTER dma kind=line count=8 first_tick=4 first_fetch=0 first_line=0 first_map=00",
        "IO-COUNTER end"
    };
    expect_lines(&first, expected, sizeof(expected) / sizeof(expected[0]));

    /* A second run from gx4000_create must produce identical lines. */
    line_capture second = {0};
    capture_enabled_report(&second);
    CHECK(first.count == second.count);
    for (size_t i = 0; i < first.count; ++i)
        CHECK(strcmp(first.line[i], second.line[i]) == 0);

    /* gx4000_reset preserves enablement and restarts the counts at zero. */
    CHECK(gx4000_reset(machine));
    line_capture after_reset = {0};
    capture_report(machine, &after_reset);
    static const char *const reset_expected[] = {
        "IO-COUNTER format=1 enabled=1 ticks=0",
        "IO-COUNTER totals port_read=0 port_write=0 crtc_select=0 crtc_write=0 crtc_read=0 ppi_read=0 ppi_write=0 psg_drive=0 gate_array=0 upper_bank=0 asic_read=0 asic_write=0 dma_line=0 dma_active_line=0 dma_slot=0 dma_load=0",
        "IO-COUNTER end"
    };
    expect_lines(&after_reset, reset_expected,
                 sizeof(reset_expected) / sizeof(reset_expected[0]));

    /* Disable frees the counter; destroy frees whatever remains. */
    gx4000_diagnostic_io_counter_disable(machine);
    line_capture after_disable = {0};
    capture_report(machine, &after_disable);
    expect_lines(&after_disable, disabled_expected, 1);
    gx4000_destroy(machine);
}

int main(int argc, char **argv)
{
    CHECK(argc == 2);
    if (strcmp(argv[1], "self-check") == 0)
        self_check();
    else
        CHECK(false);
    return EXIT_SUCCESS;
}
