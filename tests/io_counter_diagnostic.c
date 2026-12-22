/* mkdtemp and rmdir are POSIX. Strict C11 hides them, so opt into the host
 * interface explicitly: _DARWIN_C_SOURCE on macOS, _DEFAULT_SOURCE on glibc.
 * MSVC provides neither, so the Windows branch uses _mkdir, _rmdir and a
 * temporary name built under TEMP; see make_temp_directory below. */
#if defined(_WIN32)
#define _CRT_SECURE_NO_WARNINGS 1
#elif defined(__APPLE__)
#define _DARWIN_C_SOURCE 1
#else
#define _DEFAULT_SOURCE 1
#endif

#include "cpr.h"
#include "diagnostic.h"
#include "fixture.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#if defined(_WIN32)
#include <direct.h>
#include <process.h>
#else
#include <unistd.h>
#endif

enum { CAPTURE_LINES = 128, CAPTURE_WIDTH = 384 };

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

/* Parse " key=<digits>" out of one report line. */
static unsigned long long field(const char *line, const char *key)
{
    char pattern[32];
    snprintf(pattern, sizeof(pattern), " %s=", key);
    const char *at = strstr(line, pattern);
    CHECK(at != NULL);
    at += strlen(pattern);
    unsigned long long value = 0;
    while (*at >= '0' && *at <= '9') {
        value = value * 10 + (unsigned)(*at - '0');
        ++at;
    }
    return value;
}

static const char *find_totals(const line_capture *got)
{
    for (size_t i = 0; i < got->count; ++i)
        if (strncmp(got->line[i], "IO-COUNTER totals ", 18) == 0)
            return got->line[i];
    CHECK(false);
    return NULL;
}

/* Sum count= over every bucket line whose text starts with PREFIX. */
static unsigned long long bucket_sum(const line_capture *got,
                                     const char *prefix)
{
    const size_t length = strlen(prefix);
    unsigned long long sum = 0;
    for (size_t i = 0; i < got->count; ++i)
        if (strncmp(got->line[i], prefix, length) == 0)
            sum += field(got->line[i], "count");
    return sum;
}

/* The one bucket line matching PREFIX, or zero when absent. */
static unsigned long long bucket_count(const line_capture *got,
                                       const char *prefix)
{
    const size_t length = strlen(prefix);
    for (size_t i = 0; i < got->count; ++i)
        if (strncmp(got->line[i], prefix, length) == 0)
            return field(got->line[i], "count");
    return 0;
}

/* Every equality in the research reconciliation contract, plus the subset
 * relations that a device predicate must not violate. */
static void check_reconciliation(const line_capture *got)
{
    const char *totals = find_totals(got);
    CHECK(field(totals, "port_read") ==
          bucket_sum(got, "IO-COUNTER port read "));
    CHECK(field(totals, "port_write") ==
          bucket_sum(got, "IO-COUNTER port write "));
    CHECK(field(totals, "crtc_select") ==
          bucket_sum(got, "IO-COUNTER crtc select "));
    CHECK(field(totals, "crtc_write") ==
          bucket_sum(got, "IO-COUNTER crtc write "));
    CHECK(field(totals, "crtc_read") ==
          bucket_sum(got, "IO-COUNTER crtc read "));
    CHECK(field(totals, "ppi_read") ==
          bucket_sum(got, "IO-COUNTER ppi read "));
    CHECK(field(totals, "ppi_write") ==
          bucket_sum(got, "IO-COUNTER ppi write "));
    CHECK(field(totals, "psg_drive") ==
          bucket_sum(got, "IO-COUNTER psg drive "));
    CHECK(field(totals, "gate_array") ==
          bucket_sum(got, "IO-COUNTER gate array "));
    CHECK(field(totals, "upper_bank") ==
          bucket_sum(got, "IO-COUNTER upper bank "));
    CHECK(field(totals, "asic_read") ==
          bucket_sum(got, "IO-COUNTER asic page read "));
    CHECK(field(totals, "asic_write") ==
          bucket_sum(got, "IO-COUNTER asic page write "));

    const unsigned long long port_write = field(totals, "port_write");
    const unsigned long long port_read = field(totals, "port_read");
    CHECK(field(totals, "crtc_select") + field(totals, "crtc_write") <=
          port_write);
    CHECK(field(totals, "ppi_write") <= port_write);
    CHECK(field(totals, "gate_array") <= port_write);
    CHECK(field(totals, "upper_bank") <= port_write);
    CHECK(field(totals, "ppi_read") + field(totals, "crtc_read") <=
          port_read);
    CHECK(field(totals, "dma_slot") >= field(totals, "dma_load"));
    CHECK(field(totals, "dma_active_line") <= field(totals, "dma_line"));
}

static void expect_totals(const line_capture *got, unsigned long long port_read,
                          unsigned long long port_write,
                          unsigned long long crtc_select,
                          unsigned long long crtc_write,
                          unsigned long long crtc_read,
                          unsigned long long ppi_read,
                          unsigned long long ppi_write,
                          unsigned long long psg_drive,
                          unsigned long long gate_array,
                          unsigned long long upper_bank,
                          unsigned long long asic_read,
                          unsigned long long asic_write)
{
    const char *totals = find_totals(got);
    CHECK(field(totals, "port_read") == port_read);
    CHECK(field(totals, "port_write") == port_write);
    CHECK(field(totals, "crtc_select") == crtc_select);
    CHECK(field(totals, "crtc_write") == crtc_write);
    CHECK(field(totals, "crtc_read") == crtc_read);
    CHECK(field(totals, "ppi_read") == ppi_read);
    CHECK(field(totals, "ppi_write") == ppi_write);
    CHECK(field(totals, "psg_drive") == psg_drive);
    CHECK(field(totals, "gate_array") == gate_array);
    CHECK(field(totals, "upper_bank") == upper_bank);
    CHECK(field(totals, "asic_read") == asic_read);
    CHECK(field(totals, "asic_write") == asic_write);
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

/* Emit a read of &BExx/&BFxx without re-selecting a register. This is the
 * same shape as the static helper in tests/cartridge_diagnostic.c. */
static void read_port(fixture *code, uint8_t high_port, uint16_t destination)
{
    const uint8_t instructions[] = {
        0x01, 0x00, high_port,        /* LD BC,&Bx00 */
        0xed, 0x78,                   /* IN A,(C) */
        0x32, (uint8_t)destination, (uint8_t)(destination >> 8) /* LD (nn),A */
    };
    append(code, instructions, sizeof(instructions));
}

/* Every scratch and report destination sits at 0x9200+n: RAM, outside the
 * 0x4000-0x7FFF ASIC window, so the only ASIC write is store_byte(0x6804). */
enum { FIXTURE_A_DEST = 0x9200 };

/* Fixture A: the research sequence plus a control-bit-4 kind-3 write and the
 * high-byte-key write, which prove the effective AY select value and the
 * port >> 8 key respectively. */
static fixture fixture_a(void)
{
    fixture code = {0};
    const uint8_t di = 0xf3;
    append(&code, &di, 1);
    out_byte(&code, 0x00, 0x00); /* upper bank + PPI 0 + CRTC select 0 */
    out_byte(&code, 0x7f, 0xb8); /* gate array only */
    out_byte(&code, 0xdf, 0x00); /* upper bank only */
    out_byte(&code, 0xf4, 0x55); /* PPI reg 0 */
    out_byte(&code, 0xf5, 0x00); /* PPI reg 1: ignored, no PSG drive */
    out_byte(&code, 0xf7, 0x82); /* control: A output, drive enabled */
    out_byte(&code, 0xf4, 0x08); /* AY select 8 */
    out_byte(&code, 0xf6, 0xc0); /* C >> 6 == 3: AY select */
    out_byte(&code, 0xf4, 0x0f); /* AY data 15 */
    out_byte(&code, 0xf6, 0x80); /* C >> 6 == 2: AY data write */
    out_byte(&code, 0xf6, 0x00); /* C >> 6 == 0: inactive */
    out_byte(&code, 0xf7, 0x88); /* control: drive disabled */
    out_byte(&code, 0xf4, 0x00); /* PPI reg 0 while disabled */
    out_byte(&code, 0xf7, 0x92); /* control: drive enabled again */
    /* Kind 3 with control bit 4 set: the effective value is 0xFF, so this
     * records ay_select[15], not ay_select[ppi->a & 15]. */
    out_byte(&code, 0xf6, 0xc0);
    out_byte(&code, 0xbc, 0x03); /* CRTC select 3 */
    out_byte(&code, 0xbd, 0x8e); /* R3 = 0x8E */
    out_byte(&code, 0xbc, 0x08); /* CRTC select 8 */
    out_byte(&code, 0xbd, 0xaa); /* R8 = 0xAA */
    out_byte(&code, 0xbe, 0x00); /* no device */
    read_port(&code, 0xf4, FIXTURE_A_DEST + 0); /* PPI read reg 0 */
    read_port(&code, 0xf5, FIXTURE_A_DEST + 1); /* PPI read reg 1 */
    read_port(&code, 0xbe, FIXTURE_A_DEST + 2); /* CRTC read, select & 7 */
    read_port(&code, 0xbf, FIXTURE_A_DEST + 3); /* CRTC read, select & 7 */
    read_port(&code, 0xbc, FIXTURE_A_DEST + 4); /* port read, no device */
    map_asic(&code);                            /* 18 port writes */
    copy_byte(&code, 0x4000, FIXTURE_A_DEST + 5); /* ASIC page 0 read */
    copy_byte(&code, 0x6000, FIXTURE_A_DEST + 6); /* page 2, register 0 */
    store_byte(&code, 0x6804, 0x00);              /* page 2 write, register 513 */
    copy_byte(&code, 0x7000, FIXTURE_A_DEST + 7); /* page 3 read */
    copy_byte(&code, 0x7ffe, FIXTURE_A_DEST + 8); /* page 3, no register */
    /* High-byte key: LD BC,&F4FF; LD A,0; OUT (C),A. It must land in
     * port_write[0xF4] and, at this point (port C = 0xC0, control bit 4
     * set), also record kind 3 with ay_select[15]. */
    const uint8_t high_key[] = {0x01, 0xff, 0xf4, 0x3e, 0x00, 0xed, 0x79};
    append(&code, high_key, sizeof(high_key));
    const uint8_t halt = 0x76;
    append(&code, &halt, 1);
    return wrap_cartridge(&code, 0);
}

/* Advance one tick at a time until the halt opcode has been released, so the
 * report's tick field is deterministic rather than a guessed window. */
static void run_until_halt(gx4000 *machine)
{
    for (unsigned i = 0; i < 100000; ++i) {
        if (gx4000_diagnostic_fetch(machine).opcode == 0x76)
            return;
        CHECK(gx4000_advance(machine, 1));
    }
    CHECK(false);
}

static void fixture_a_check(void)
{
    const fixture image = fixture_a();
    gx4000 *machine = gx4000_create();
    CHECK(machine != NULL);
    CHECK(gx4000_diagnostic_io_counter_enable(machine));
    CHECK(gx4000_load(machine, image.bytes, image.size) == GX4000_OK);
    run_until_halt(machine);
    line_capture got = {0};
    capture_report(machine, &got);

    /* Fixture A derivation (see the guest sequence above):
     * - 20 fixture OUTs + 18 map_asic writes + the 0xF4FF write = 39 writes.
     * - 5 reads: 0xF4, 0xF5, 0xBE, 0xBF, 0xBC.
     * - port_write[0xF4] = 5 (four fixture writes plus 0xF4FF), proving the
     *   high-byte key; no other bucket absorbs the 0xF4FF write.
     * - gate_array[2] = 2 (both 0x7F writes carry 0xB8); upper_bank = 2
     *   (0x0000 and 0xDF00).
     * - ppi_write = 14: [0]=6, [1]=1, [2]=4, [3]=3. ppi_read = 2: [0]=[1]=1.
     * - crtc_select = 20 (1 x 0x0000 + 19 x 0xBC); crtc_write = 2 ([3] and
     *   [8]); crtc_read = 2, both source 0 (select 8 & 7).
     * - psg_drive = 13: kind 0 = 6, kind 2 = 1, kind 3 = 4, kind 4 = 2. The
     *   register-1 write returns before ppi_drive_psg, so it is not recorded.
     * - ay_select[8] = 1, ay_select[15] = 3, ay_data[15] = 1.
     * - asic_read = 4: page 0 = 1, page 2 = 1, page 3 = 2, register 0 = 1;
     *   asic_write = 1: page 2 = 1, register 513 (0x6804) = 1.
     * - r3[0x8E] = 1 and r8[0xAA] = 1; R10/R11 stay empty.
     * The expected lines below pin the first-seen values from this run. */
    static const char *const expected[] = {
        "IO-COUNTER format=1 enabled=1 ticks=1785",
        "IO-COUNTER totals port_read=5 port_write=39 crtc_select=20 crtc_write=2 crtc_read=2 ppi_read=2 ppi_write=14 psg_drive=13 gate_array=2 upper_bank=2 asic_read=4 asic_write=1 dma_line=31 dma_active_line=0 dma_slot=0 dma_load=0",
        "IO-COUNTER port read index=BC count=1 first_tick=928 first_fetch=16 first_line=0 first_map=00",
        "IO-COUNTER port read index=BE count=1 first_tick=840 first_fetch=16 first_line=0 first_map=00",
        "IO-COUNTER port read index=BF count=1 first_tick=884 first_fetch=16 first_line=0 first_map=00",
        "IO-COUNTER port read index=F4 count=1 first_tick=752 first_fetch=16 first_line=0 first_map=00",
        "IO-COUNTER port read index=F5 count=1 first_tick=796 first_fetch=16 first_line=0 first_map=00",
        "IO-COUNTER port write index=00 count=1 first_tick=36 first_fetch=5 first_line=0 first_map=00",
        "IO-COUNTER port write index=7F count=2 first_tick=72 first_fetch=9 first_line=0 first_map=00",
        "IO-COUNTER port write index=BC count=19 first_tick=576 first_fetch=16 first_line=0 first_map=00",
        "IO-COUNTER port write index=BD count=2 first_tick=612 first_fetch=16 first_line=0 first_map=00",
        "IO-COUNTER port write index=BE count=1 first_tick=720 first_fetch=16 first_line=0 first_map=00",
        "IO-COUNTER port write index=DF count=1 first_tick=108 first_fetch=13 first_line=0 first_map=00",
        "IO-COUNTER port write index=F4 count=5 first_tick=144 first_fetch=16 first_line=0 first_map=00",
        "IO-COUNTER port write index=F5 count=1 first_tick=180 first_fetch=16 first_line=0 first_map=00",
        "IO-COUNTER port write index=F6 count=4 first_tick=288 first_fetch=16 first_line=0 first_map=00",
        "IO-COUNTER port write index=F7 count=3 first_tick=216 first_fetch=16 first_line=0 first_map=00",
        "IO-COUNTER crtc select index=0 count=2 first_tick=36 first_fetch=5 first_line=0 first_map=00",
        "IO-COUNTER crtc select index=2 count=1 first_tick=1264 first_fetch=16 first_line=0 first_map=00",
        "IO-COUNTER crtc select index=3 count=1 first_tick=576 first_fetch=16 first_line=0 first_map=00",
        "IO-COUNTER crtc select index=6 count=1 first_tick=1372 first_fetch=16 first_line=0 first_map=00",
        "IO-COUNTER crtc select index=8 count=2 first_tick=648 first_fetch=16 first_line=0 first_map=00",
        "IO-COUNTER crtc select index=10 count=1 first_tick=1480 first_fetch=16 first_line=0 first_map=00",
        "IO-COUNTER crtc select index=11 count=1 first_tick=1408 first_fetch=16 first_line=0 first_map=00",
        "IO-COUNTER crtc select index=13 count=1 first_tick=1516 first_fetch=16 first_line=0 first_map=00",
        "IO-COUNTER crtc select index=14 count=1 first_tick=1552 first_fetch=16 first_line=0 first_map=00",
        "IO-COUNTER crtc select index=17 count=1 first_tick=1156 first_fetch=16 first_line=0 first_map=00",
        "IO-COUNTER crtc select index=19 count=1 first_tick=1120 first_fetch=16 first_line=0 first_map=00",
        "IO-COUNTER crtc select index=20 count=1 first_tick=1228 first_fetch=16 first_line=0 first_map=00",
        "IO-COUNTER crtc select index=21 count=1 first_tick=1444 first_fetch=16 first_line=0 first_map=00",
        "IO-COUNTER crtc select index=23 count=1 first_tick=1084 first_fetch=16 first_line=0 first_map=00",
        "IO-COUNTER crtc select index=25 count=1 first_tick=1300 first_fetch=16 first_line=0 first_map=00",
        "IO-COUNTER crtc select index=28 count=1 first_tick=1336 first_fetch=16 first_line=0 first_map=00",
        "IO-COUNTER crtc select index=31 count=2 first_tick=976 first_fetch=16 first_line=0 first_map=00",
        "IO-COUNTER crtc write index=3 count=1 first_tick=612 first_fetch=16 first_line=0 first_map=00",
        "IO-COUNTER crtc write index=8 count=1 first_tick=684 first_fetch=16 first_line=0 first_map=00",
        "IO-COUNTER crtc read index=0 count=2 first_tick=840 first_fetch=16 first_line=0 first_map=00",
        "IO-COUNTER ppi read index=0 count=1 first_tick=752 first_fetch=16 first_line=0 first_map=00",
        "IO-COUNTER ppi read index=1 count=1 first_tick=796 first_fetch=16 first_line=0 first_map=00",
        "IO-COUNTER ppi write index=0 count=6 first_tick=36 first_fetch=5 first_line=0 first_map=00",
        "IO-COUNTER ppi write index=1 count=1 first_tick=180 first_fetch=16 first_line=0 first_map=00",
        "IO-COUNTER ppi write index=2 count=4 first_tick=288 first_fetch=16 first_line=0 first_map=00",
        "IO-COUNTER ppi write index=3 count=3 first_tick=216 first_fetch=16 first_line=0 first_map=00",
        "IO-COUNTER psg drive index=0 count=6 first_tick=36 first_fetch=5 first_line=0 first_map=00",
        "IO-COUNTER psg drive index=2 count=1 first_tick=360 first_fetch=16 first_line=0 first_map=00",
        "IO-COUNTER psg drive index=3 count=4 first_tick=288 first_fetch=16 first_line=0 first_map=00",
        "IO-COUNTER psg drive index=4 count=2 first_tick=432 first_fetch=16 first_line=0 first_map=00",
        "IO-COUNTER gate array index=2 count=2 first_tick=72 first_fetch=9 first_line=0 first_map=00",
        "IO-COUNTER upper bank count=2 first_tick=36 first_fetch=5 first_line=0 first_map=00",
        "IO-COUNTER asic page read index=0 count=1 first_tick=1608 first_fetch=16 first_line=0 first_map=18",
        "IO-COUNTER asic page read index=2 count=1 first_tick=1640 first_fetch=16 first_line=0 first_map=18",
        "IO-COUNTER asic page read index=3 count=2 first_tick=1696 first_fetch=16 first_line=0 first_map=18",
        "IO-COUNTER asic page write index=2 count=1 first_tick=1680 first_fetch=16 first_line=0 first_map=18",
        "IO-COUNTER asic register read address=6000 count=1 first_tick=1640 first_fetch=16 first_line=0 first_map=18",
        "IO-COUNTER asic register write address=6804 count=1 first_tick=1680 first_fetch=16 first_line=0 first_map=18",
        "IO-COUNTER value r3 value=142 count=1 first_tick=612 first_fetch=16 first_line=0 first_map=00",
        "IO-COUNTER value r8 value=170 count=1 first_tick=684 first_fetch=16 first_line=0 first_map=00",
        "IO-COUNTER ay select index=8 count=1 first_tick=288 first_fetch=16 first_line=0 first_map=00",
        "IO-COUNTER ay select index=15 count=3 first_tick=324 first_fetch=16 first_line=0 first_map=00",
        "IO-COUNTER ay data index=15 count=1 first_tick=360 first_fetch=16 first_line=0 first_map=00",
        "IO-COUNTER dma kind=line count=31 first_tick=4 first_fetch=0 first_line=0 first_map=00",
        "IO-COUNTER end"
    };
    expect_lines(&got, expected, sizeof(expected) / sizeof(expected[0]));

    check_reconciliation(&got);
    expect_totals(&got, 5, 39, 20, 2, 2, 2, 14, 13, 2, 2, 4, 1);

    /* Exact bucket checks beyond the line pin, so a formatter change cannot
     * hide a count change. */
    CHECK(bucket_count(&got, "IO-COUNTER port write index=F4 ") == 5);
    CHECK(bucket_count(&got, "IO-COUNTER port write index=00 ") == 1);
    CHECK(bucket_count(&got, "IO-COUNTER port write index=BE ") == 1);
    CHECK(bucket_count(&got, "IO-COUNTER ppi write index=0 ") == 6);
    CHECK(bucket_count(&got, "IO-COUNTER ppi write index=1 ") == 1);
    CHECK(bucket_count(&got, "IO-COUNTER ppi write index=2 ") == 4);
    CHECK(bucket_count(&got, "IO-COUNTER ppi write index=3 ") == 3);
    CHECK(bucket_count(&got, "IO-COUNTER psg drive index=0 ") == 6);
    CHECK(bucket_count(&got, "IO-COUNTER psg drive index=2 ") == 1);
    CHECK(bucket_count(&got, "IO-COUNTER psg drive index=3 ") == 4);
    CHECK(bucket_count(&got, "IO-COUNTER psg drive index=4 ") == 2);
    CHECK(bucket_count(&got, "IO-COUNTER ay select index=8 ") == 1);
    CHECK(bucket_count(&got, "IO-COUNTER ay select index=15 ") == 3);
    CHECK(bucket_count(&got, "IO-COUNTER ay data index=15 ") == 1);
    CHECK(bucket_count(&got, "IO-COUNTER gate array index=2 ") == 2);
    CHECK(bucket_count(&got, "IO-COUNTER upper bank ") == 2);
    CHECK(bucket_count(&got, "IO-COUNTER asic page read index=0 ") == 1);
    CHECK(bucket_count(&got, "IO-COUNTER asic page read index=2 ") == 1);
    CHECK(bucket_count(&got, "IO-COUNTER asic page read index=3 ") == 2);
    CHECK(bucket_count(&got, "IO-COUNTER asic register read address=6000 ") == 1);
    CHECK(bucket_count(&got, "IO-COUNTER asic page write index=2 ") == 1);
    CHECK(bucket_count(&got, "IO-COUNTER asic register write address=6804 ") == 1);
    CHECK(bucket_count(&got, "IO-COUNTER value r3 value=142 ") == 1);
    CHECK(bucket_count(&got, "IO-COUNTER value r8 value=170 ") == 1);

    /* Mask independence: 0x0000 matches three branches and is counted in
     * each (upper bank, PPI register 0 and CRTC select 0, all pinned above).
     * 0xBE00 matches none: it increments port_write[0xBE] only, and the exact
     * device totals (gate 2, upper bank 2, PPI write 14, CRTC select 20)
     * would differ had it entered any device bucket. */

    /* Report twice without advancing: byte-identical. */
    line_capture again = {0};
    capture_report(machine, &again);
    CHECK(got.count == again.count);
    for (size_t i = 0; i < got.count; ++i)
        CHECK(strcmp(got.line[i], again.line[i]) == 0);

    /* A machine reset preserves the counter pointer and zeroes every count. */
    CHECK(gx4000_reset(machine));
    line_capture after_reset = {0};
    capture_report(machine, &after_reset);
    CHECK(strcmp(after_reset.line[0], "IO-COUNTER format=1 enabled=1 ticks=0") == 0);
    expect_totals(&after_reset, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0);

    /* The counts resume, and the rerun is byte-identical to the first run. */
    run_until_halt(machine);
    line_capture rerun = {0};
    capture_report(machine, &rerun);
    CHECK(got.count == rerun.count);
    for (size_t i = 0; i < got.count; ++i)
        CHECK(strcmp(got.line[i], rerun.line[i]) == 0);

    /* The diagnostic reset zeroes the counts but keeps the counter enabled. */
    gx4000_diagnostic_io_counter_reset(machine);
    line_capture diag_reset = {0};
    capture_report(machine, &diag_reset);
    CHECK(strcmp(diag_reset.line[0],
                 "IO-COUNTER format=1 enabled=1 ticks=1785") == 0);
    expect_totals(&diag_reset, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0);
    gx4000_destroy(machine);
}

/* Fixture B: a DMA list in RAM, a whole-frame measurement window and a ready
 * marker in RAM outside the ASIC window. STOP_ONLY gives the one-command
 * mutation (STOP instead of LOAD then STOP). */
enum { FIXTURE_B_MARKER = 0x9100 };

static fixture fixture_b(bool stop_only)
{
    fixture code = {0};
    const uint8_t di = 0xf3;
    append(&code, &di, 1);
    standard_sync(&code);
    /* The ASIC DMA reads hw->ram directly, so the list must be written before
     * map_asic maps 0x4000-0x7FFF to the ASIC. Two words are one command
     * pair: a LOAD then a CONTROL with the STOP bit. */
    if (stop_only) {
        store_byte(&code, 0x4000, 0x20); /* CONTROL low: STOP */
        store_byte(&code, 0x4001, 0x40); /* CONTROL high */
    } else {
        store_byte(&code, 0x4000, 0x0f); /* LOAD low  -> 0x080f */
        store_byte(&code, 0x4001, 0x08); /* LOAD high: AY reg 8 = 15 */
        store_byte(&code, 0x4002, 0x20); /* CONTROL low: STOP */
        store_byte(&code, 0x4003, 0x40); /* CONTROL high */
    }
    map_asic(&code);
    store_byte(&code, 0x6c00, 0x00); /* channel 0 address = 0x4000 */
    store_byte(&code, 0x6c01, 0x40);
    store_byte(&code, FIXTURE_B_MARKER, 0x5a); /* ready marker (RAM) */
    store_byte(&code, 0x6c0f, 0x01);           /* enable channel 0 */
    const uint8_t halt = 0x76;
    append(&code, &halt, 1);
    return wrap_cartridge(&code, 0);
}

/* The window is exactly 312 x 64 CRTC clocks, so every full-frame window has
 * 312 HSYNC starts. The two-command list is scheduled on one HSYNC and runs on
 * the next dma_delay == 1 call, giving two slots and one LOAD; the one-command
 * mutation gives one slot and no LOAD. */
static void fixture_b_check(bool stop_only, unsigned expected_slots,
                            unsigned expected_loads, unsigned expected_active)
{
    const fixture image = fixture_b(stop_only);
    gx4000 *machine = gx4000_create();
    CHECK(machine != NULL);
    CHECK(gx4000_diagnostic_io_counter_enable(machine));
    CHECK(gx4000_load(machine, image.bytes, image.size) == GX4000_OK);
    for (unsigned i = 0; i < 100000; ++i) {
        if (gx4000_diagnostic_ram(machine, FIXTURE_B_MARKER) == 0x5a)
            break;
        CHECK(gx4000_advance(machine, 4));
    }
    CHECK(gx4000_diagnostic_ram(machine, FIXTURE_B_MARKER) == 0x5a);

    /* Discard the setup writes so only the whole-frame DMA window is counted. */
    gx4000_diagnostic_io_counter_reset(machine);
    CHECK(gx4000_advance(machine, PAL_FRAME_TICKS));
    line_capture got = {0};
    capture_report(machine, &got);
    const char *totals = find_totals(&got);
    CHECK(field(totals, "dma_line") == 312);
    CHECK(field(totals, "dma_active_line") == expected_active);
    CHECK(field(totals, "dma_slot") == expected_slots);
    CHECK(field(totals, "dma_load") == expected_loads);
    gx4000_destroy(machine);
}

/* Fixture C: execute from the ASIC tile page. Every M1 fetch there is an
 * ASIC read by address, so the counter must exclude it and the port totals
 * must stay unchanged. */
static fixture fixture_c(void)
{
    fixture code = {0};
    const uint8_t di = 0xf3;
    append(&code, &di, 1);
    map_asic(&code);
    /* Tile bytes must be written after map_asic so they land in ASIC tiles;
     * tile writes keep four bits, and 0x00 is NOP. */
    for (unsigned i = 0; i < 16; ++i)
        store_byte(&code, (uint16_t)(0x4000 + i), 0x00);
    const size_t jump = append_jump(&code, 0xc3); /* JP 0x4000 */
    patch_jump(&code, jump, 0x4000);
    return wrap_cartridge(&code, 0);
}

static void fixture_c_check(void)
{
    const fixture image = fixture_c();
    gx4000 *machine = gx4000_create();
    CHECK(machine != NULL);
    CHECK(gx4000_diagnostic_io_counter_enable(machine));
    CHECK(gx4000_load(machine, image.bytes, image.size) == GX4000_OK);
    for (unsigned i = 0; i < 100000; ++i) {
        const gx4000_fetch fetch = gx4000_diagnostic_fetch(machine);
        if (fetch.address >= 0x4000 && fetch.address < 0x5000)
            break;
        CHECK(gx4000_advance(machine, 1));
    }
    const gx4000_fetch first_tile = gx4000_diagnostic_fetch(machine);
    CHECK(first_tile.address >= 0x4000 && first_tile.address < 0x5000);

    /* Discard the setup accesses; only the M1 stream from the tiles remains. */
    gx4000_diagnostic_io_counter_reset(machine);
    CHECK(gx4000_advance(machine, 1024));
    line_capture got = {0};
    capture_report(machine, &got);
    const char *totals = find_totals(&got);
    CHECK(field(totals, "asic_read") == 0);
    CHECK(field(totals, "asic_write") == 0);
    CHECK(field(totals, "port_read") == 0);
    CHECK(field(totals, "port_write") == 0);
    CHECK(bucket_count(&got, "IO-COUNTER asic page read index=0 ") == 0);

    const gx4000_fetch last = gx4000_diagnostic_fetch(machine);
    CHECK(last.address >= 0x4000 && last.address < 0x5000);
    gx4000_destroy(machine);
}

/* Fixture E: read a port whose high byte's low two bits are 2/3 but whose bit
 * 11 is clear. The decode performs a PPI register read, so the counter must
 * record ppi_read and never crtc_read. The old predicate counted both, which
 * broke the reconciliation invariant; this fixture proves the fix. */
static fixture fixture_e(void)
{
    fixture code = {0};
    const uint8_t di = 0xf3;
    append(&code, &di, 1);
    read_port(&code, 0x02, FIXTURE_A_DEST + 0); /* LD BC,&0200; IN A,(C) */
    const uint8_t halt = 0x76;
    append(&code, &halt, 1);
    return wrap_cartridge(&code, 0);
}

static void fixture_e_check(void)
{
    const fixture image = fixture_e();
    gx4000 *machine = gx4000_create();
    CHECK(machine != NULL);
    CHECK(gx4000_diagnostic_io_counter_enable(machine));
    CHECK(gx4000_load(machine, image.bytes, image.size) == GX4000_OK);
    run_until_halt(machine);
    line_capture got = {0};
    capture_report(machine, &got);
    const char *totals = find_totals(&got);
    /* One IN A,(C) on port 0x0200: bit 11 is clear, so this is PPI register 2
     * and the CRTC decode never runs. */
    CHECK(field(totals, "port_read") == 1);
    CHECK(field(totals, "ppi_read") == 1);
    CHECK(field(totals, "crtc_read") == 0);
    CHECK(bucket_count(&got, "IO-COUNTER ppi read index=2 ") == 1);
    CHECK(bucket_count(&got, "IO-COUNTER crtc read index=0 ") == 0);
    check_reconciliation(&got);
    gx4000_destroy(machine);
}

/* Fixture D: Fixture A plus Fixture B's DMA list and channel setup, with one
 * final halt. The DMA list must be written to RAM before map_asic; nothing is
 * appended after Fixture A's halt. */
static fixture equivalence_fixture(void)
{
    fixture code = {0};
    const uint8_t di = 0xf3;
    append(&code, &di, 1);
    standard_sync(&code);
    /* R1 and R6 must both be nonzero for the core to arm the CRTC and publish
     * a frame; without them gx4000_get_frame never returns one and the frame
     * half of the equivalence comparison cannot run. */
    crtc_write(&code, 1, 40);
    crtc_write(&code, 6, 25);
    store_byte(&code, 0x4000, 0x0f);
    store_byte(&code, 0x4001, 0x08);
    store_byte(&code, 0x4002, 0x20);
    store_byte(&code, 0x4003, 0x40);
    out_byte(&code, 0x00, 0x00);
    out_byte(&code, 0x7f, 0xb8);
    out_byte(&code, 0xdf, 0x00);
    out_byte(&code, 0xf4, 0x55);
    out_byte(&code, 0xf5, 0x00);
    out_byte(&code, 0xf7, 0x82);
    out_byte(&code, 0xf4, 0x08);
    out_byte(&code, 0xf6, 0xc0);
    out_byte(&code, 0xf4, 0x0f);
    out_byte(&code, 0xf6, 0x80);
    out_byte(&code, 0xf6, 0x00);
    out_byte(&code, 0xf7, 0x88);
    out_byte(&code, 0xf4, 0x00);
    out_byte(&code, 0xf7, 0x92);
    out_byte(&code, 0xf6, 0xc0);
    out_byte(&code, 0xbc, 0x03);
    out_byte(&code, 0xbd, 0x8e);
    out_byte(&code, 0xbc, 0x08);
    out_byte(&code, 0xbd, 0xaa);
    out_byte(&code, 0xbe, 0x00);
    read_port(&code, 0xf4, FIXTURE_A_DEST + 0);
    read_port(&code, 0xf5, FIXTURE_A_DEST + 1);
    read_port(&code, 0xbe, FIXTURE_A_DEST + 2);
    read_port(&code, 0xbf, FIXTURE_A_DEST + 3);
    read_port(&code, 0xbc, FIXTURE_A_DEST + 4);
    map_asic(&code);
    copy_byte(&code, 0x4000, FIXTURE_A_DEST + 5);
    copy_byte(&code, 0x6000, FIXTURE_A_DEST + 6);
    store_byte(&code, 0x6804, 0x00);
    copy_byte(&code, 0x7000, FIXTURE_A_DEST + 7);
    copy_byte(&code, 0x7ffe, FIXTURE_A_DEST + 8);
    const uint8_t high_key[] = {0x01, 0xff, 0xf4, 0x3e, 0x00, 0xed, 0x79};
    append(&code, high_key, sizeof(high_key));
    /* Fixture B's channel setup, then the single final halt. */
    store_byte(&code, 0x6c00, 0x00);
    store_byte(&code, 0x6c01, 0x40);
    store_byte(&code, 0x6c0f, 0x01);
    const uint8_t halt = 0x76;
    append(&code, &halt, 1);
    return wrap_cartridge(&code, 0);
}

typedef struct {
    uint64_t ticks;
    size_t fetches;
    gx4000_fetch trace[GX4000_TRACE_LENGTH];
    uint8_t ram[65536];
    bool has_frame;
    uint64_t frame_number;
    uint8_t *frame;
} machine_snapshot;

/* Copy the observable machine state. The frame pointer is borrowed until the
 * next machine call, so copy it here before anything else advances. */
static void snapshot(gx4000 *machine, machine_snapshot *out)
{
    out->ticks = gx4000_diagnostic_ticks(machine);
    out->fetches = gx4000_diagnostic_fetches(machine, out->trace);
    for (unsigned i = 0; i < 65536; ++i)
        out->ram[i] = gx4000_diagnostic_ram(machine, (uint16_t)i);
    gx4000_frame frame;
    out->has_frame = gx4000_get_frame(machine, &frame);
    out->frame_number = out->has_frame ? frame.number : 0;
    out->frame = NULL;
    if (out->has_frame) {
        const size_t bytes = (size_t)GX4000_RGB_STRIDE * GX4000_VIDEO_HEIGHT;
        out->frame = malloc(bytes);
        CHECK(out->frame != NULL);
        memcpy(out->frame, frame.rgb, bytes);
    }
}

/* Trace-on/off equivalence: ticks, the 16-entry fetch trace, all 65,536 RAM
 * bytes and the frame number plus all 626,688 frame bytes must match. */
static void equivalence(void)
{
    const fixture image = equivalence_fixture();
    machine_snapshot off = {0};
    machine_snapshot on = {0};

    gx4000 *a = gx4000_create();
    CHECK(a != NULL);
    CHECK(gx4000_load(a, image.bytes, image.size) == GX4000_OK);
    CHECK(gx4000_advance(a, 4u * PAL_FRAME_TICKS));
    snapshot(a, &off);
    gx4000_destroy(a);

    gx4000 *b = gx4000_create();
    CHECK(b != NULL);
    CHECK(gx4000_diagnostic_io_counter_enable(b));
    CHECK(gx4000_load(b, image.bytes, image.size) == GX4000_OK);
    CHECK(gx4000_advance(b, 4u * PAL_FRAME_TICKS));
    snapshot(b, &on);
    gx4000_destroy(b);

    CHECK(off.ticks == on.ticks);
    CHECK(off.ticks == (uint64_t)4 * PAL_FRAME_TICKS);
    CHECK(off.fetches == on.fetches);
    CHECK(memcmp(off.trace, on.trace,
                 off.fetches * sizeof(off.trace[0])) == 0);
    CHECK(memcmp(off.ram, on.ram, sizeof(off.ram)) == 0);
    CHECK(off.has_frame && on.has_frame);
    CHECK(off.frame_number == on.frame_number);
    CHECK(memcmp(off.frame, on.frame,
                 (size_t)GX4000_RGB_STRIDE * GX4000_VIDEO_HEIGHT) == 0);
    free(off.frame);
    free(on.frame);
}

/* Non-gating CPU-time measurement: four frames with the counter off and on. */
static double measure_cpu_seconds(bool enabled, const fixture *image)
{
    const clock_t start = clock();
    gx4000 *machine = gx4000_create();
    CHECK(machine != NULL);
    if (enabled)
        CHECK(gx4000_diagnostic_io_counter_enable(machine));
    CHECK(gx4000_load(machine, image->bytes, image->size) == GX4000_OK);
    CHECK(gx4000_advance(machine, 4u * PAL_FRAME_TICKS));
    gx4000_destroy(machine);
    return (double)(clock() - start) / CLOCKS_PER_SEC;
}

static void overhead(void)
{
    const fixture image = equivalence_fixture();
    (void)measure_cpu_seconds(false, &image); /* warm both paths once */
    (void)measure_cpu_seconds(true, &image);
    const double off = measure_cpu_seconds(false, &image);
    const double on = measure_cpu_seconds(true, &image);
    const double ratio = off > 0.0 ? on / off : 0.0;
    printf("IO-COUNTER overhead format=1 size=%zu ratio=%.3f\n",
           sizeof(gx4000_io_counter), ratio);
}

/* The wrapper and this binary share the same 1-10000 frame bound, so the
 * product frames * PAL_FRAME_TICKS cannot overflow. */
enum { RUN_MIN_FRAMES = 1, RUN_MAX_FRAMES = 10000 };

static bool parse_frames(const char *text, uint32_t *out)
{
    if (text == NULL || *text == '\0')
        return false;
    uint32_t value = 0;
    for (const char *at = text; *at != '\0'; ++at) {
        if (*at < '0' || *at > '9')
            return false;
        value = value * 10 + (uint32_t)(*at - '0');
        if (value > RUN_MAX_FRAMES)
            return false;
    }
    if (value < RUN_MIN_FRAMES)
        return false;
    *out = value;
    return true;
}

/* Read a whole CPR for the run mode. read_fixture caps at FIXTURE_CAPACITY
 * (32768) and CHECKs the size, while a retail CPR can use all 32 x 16 KiB
 * banks. This reader refuses a zero-size file or one beyond
 * CPR_MAX_FILE_BYTES (12 + 32 * (8 + 16384) = 524556 bytes, the largest a
 * 32-bank container can be), then reads it in full. */
static bool read_cpr_file(const char *path, uint8_t **out, size_t *size_out)
{
    FILE *file = fopen(path, "rb");
    if (file == NULL)
        return false;
    if (fseek(file, 0, SEEK_END) != 0) {
        fclose(file);
        return false;
    }
    const long length = ftell(file);
    if (length <= 0 || (unsigned long)length > CPR_MAX_FILE_BYTES ||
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

static void print_line(void *context, const char *line)
{
    (void)context;
    printf("%s\n", line);
}

/* run <cpr-path> <frames>: advance a real cartridge for a fixed count and print
 * only the deterministic report. */
static void run_mode(const char *path, const char *frames_text)
{
    uint32_t frames = 0;
    if (!parse_frames(frames_text, &frames)) {
        fprintf(stderr, "io_counter_diagnostic: invalid frame count\n");
        exit(EXIT_FAILURE);
    }
    uint8_t *bytes = NULL;
    size_t size = 0;
    if (!read_cpr_file(path, &bytes, &size)) {
        fprintf(stderr, "io_counter_diagnostic: cannot read the cartridge\n");
        exit(EXIT_FAILURE);
    }
    gx4000 *machine = gx4000_create();
    CHECK(machine != NULL);
    /* Enable before load so the load reset preserves the counter. */
    CHECK(gx4000_diagnostic_io_counter_enable(machine));
    const gx4000_status status = gx4000_load(machine, bytes, size);
    free(bytes);
    if (status != GX4000_OK) {
        gx4000_destroy(machine);
        fprintf(stderr, "io_counter_diagnostic: cartridge load failed\n");
        exit(EXIT_FAILURE);
    }
    CHECK(gx4000_advance(machine, frames * (uint32_t)PAL_FRAME_TICKS));
    gx4000_diagnostic_io_counter_report(machine, print_line, NULL);
    gx4000_destroy(machine);
}

/* A RIFF/Ams! container with BANKS chunks, each an 8-byte header plus PAYLOAD
 * bytes. The file is 12 + banks * (8 + payload) bytes; bank names run cb00
 * through cbNN. THREE_BANK_FILE_SIZE is larger than FIXTURE_CAPACITY, which is
 * the boundary under test. */
enum { THREE_BANK_FILE_SIZE = 49152, THREE_BANK_PAYLOAD = 16372 };

static void write_cpr_banks(const char *path, unsigned banks, size_t payload)
{
    const size_t size = 12 + (size_t)banks * (8 + payload);
    uint8_t *bytes = calloc(1, size);
    CHECK(bytes != NULL);
    memcpy(bytes, "RIFF", 4);
    put_little32(bytes + 4, (uint32_t)(size - 8));
    memcpy(bytes + 8, "Ams!", 4);
    size_t at = 12;
    for (unsigned bank = 0; bank < banks; ++bank) {
        bytes[at] = 'c';
        bytes[at + 1] = 'b';
        bytes[at + 2] = (uint8_t)('0' + bank / 10);
        bytes[at + 3] = (uint8_t)('0' + bank % 10);
        put_little32(bytes + at + 4, (uint32_t)payload);
        at += 8 + payload;
    }
    CHECK(at == size);
    FILE *file = fopen(path, "wb");
    CHECK(file != NULL);
    CHECK(fwrite(bytes, 1, size, file) == size);
    CHECK(fclose(file) == 0);
    free(bytes);
}

static void write_filled_file(const char *path, size_t size)
{
    FILE *file = fopen(path, "wb");
    CHECK(file != NULL);
    uint8_t block[4096] = {0};
    size_t remaining = size;
    while (remaining > 0) {
        const size_t chunk = remaining < sizeof(block) ? remaining : sizeof(block);
        CHECK(fwrite(block, 1, chunk, file) == chunk);
        remaining -= chunk;
    }
    CHECK(fclose(file) == 0);
}

/* A temporary directory both POSIX and MSVC can create. The POSIX form takes
 * a template ending in XXXXXX and calls mkdtemp; the Windows form builds a
 * unique name under TEMP and creates it with _mkdir. Returns the path, or
 * NULL on failure. */
static char *make_temp_directory(char *path, size_t capacity)
{
#if defined(_WIN32)
    const char *temp = getenv("TEMP");
    if (temp == NULL || temp[0] == '\0')
        temp = getenv("TMP");
    if (temp == NULL || temp[0] == '\0')
        return NULL;
    for (unsigned attempt = 0; attempt < 1000; ++attempt) {
        const unsigned value = (unsigned)_getpid() * 2654435761u + attempt;
        (void)snprintf(path, capacity, "%s\\geeks4k-io-counter-%08x", temp,
                       value);
        if (_mkdir(path) == 0)
            return path;
        if (errno != EEXIST)
            return NULL;
    }
    return NULL;
#else
    if (snprintf(path, capacity, "/tmp/geeks4k-io-counter.XXXXXX") >=
        (int)capacity)
        return NULL;
    return mkdtemp(path);
#endif
}

static int remove_temp_directory(const char *path)
{
#if defined(_WIN32)
    return _rmdir(path);
#else
    return rmdir(path);
#endif
}

/* Call the shared validator and size-aware reader directly, so the run-mode
 * boundaries are exercised even though a 10000-frame run is too slow to pin. */
static void boundaries(void)
{
    uint32_t frames = 0;
    CHECK(parse_frames("1", &frames) && frames == 1);
    CHECK(parse_frames("10000", &frames) && frames == 10000);
    CHECK(!parse_frames("abc", &frames));
    CHECK(!parse_frames("0", &frames));
    CHECK(!parse_frames("10001", &frames));
    CHECK(!parse_frames("", &frames));

    char directory[512];
    CHECK(make_temp_directory(directory, sizeof(directory)) != NULL);
    char small[512];
    char full[512];
    char large[512];
    char empty[512];
    snprintf(small, sizeof(small), "%s/three-bank.cpr", directory);
    snprintf(full, sizeof(full), "%s/full.cpr", directory);
    snprintf(large, sizeof(large), "%s/oversize.cpr", directory);
    snprintf(empty, sizeof(empty), "%s/empty.cpr", directory);
    write_cpr_banks(small, 3, THREE_BANK_PAYLOAD);
    write_cpr_banks(full, CPR_BANK_COUNT, CPR_BANK_SIZE);
    write_filled_file(large, CPR_MAX_FILE_BYTES + 1);
    write_filled_file(empty, 0);

    uint8_t *bytes = NULL;
    size_t size = 0;
    CHECK(read_cpr_file(small, &bytes, &size));
    CHECK(size == THREE_BANK_FILE_SIZE);
    free(bytes);
    bytes = NULL;
    /* A valid full 32-bank container is exactly CPR_MAX_FILE_BYTES and is
     * accepted; one byte more is refused. */
    CHECK(read_cpr_file(full, &bytes, &size));
    CHECK(size == CPR_MAX_FILE_BYTES);
    free(bytes);
    bytes = NULL;
    CHECK(!read_cpr_file(large, &bytes, &size));
    CHECK(!read_cpr_file(empty, &bytes, &size));

    remove(small);
    remove(full);
    remove(large);
    remove(empty);
    remove_temp_directory(directory);
}

/* Fixture that guarantees both rings wrap: 70 guest OUTs fill the I/O ring,
 * then 100 NOPs and a HALT fill the PC ring with a linear (non-repeating)
 * fetch run. The OUTs only touch the gate/PPI/CRTC/upper-bank ports, none of
 * which changes the instruction stream at 0x0000. */
static fixture ring_wrap_fixture(void)
{
    fixture code = {0};
    const uint8_t di = 0xf3;
    append(&code, &di, 1);
    for (unsigned i = 0; i < 70; ++i)
        out_byte(&code, (uint8_t)(i & 0x3f), (uint8_t)i);
    append_nops(&code, 100);
    const uint8_t halt = 0x76;
    append(&code, &halt, 1);
    return wrap_cartridge(&code, 0);
}

/* JR -2 spins on one opcode address, so the PC ring repeats with period 1. */
static fixture ring_spin_fixture(void)
{
    fixture code = {0};
    const uint8_t spin[] = {0x18, 0xfe}; /* JR -2 */
    append(&code, spin, sizeof(spin));
    return wrap_cartridge(&code, 0);
}

static void ring_capture_report(gx4000 *machine, line_capture *out)
{
    memset(out, 0, sizeof(*out));
    gx4000_diagnostic_io_counter_ring_report(machine, capture, out);
}

static size_t ring_lines(const line_capture *got, const char *prefix)
{
    const size_t length = strlen(prefix);
    size_t count = 0;
    for (size_t i = 0; i < got->count; ++i)
        if (strncmp(got->line[i], prefix, length) == 0)
            ++count;
    return count;
}

/* Independent copy of the kind vocabulary, so a name change in the recorder
 * cannot silently pass the test. */
static const char *const ring_kind_names[] = {
    "port_read", "port_write", "ppi_read", "ppi_write", "crtc_select",
    "crtc_write", "crtc_read", "psg_drive", "gate_array", "upper_bank",
    "asic_read", "asic_write", "dma", "ay"
};

static bool ring_kind_valid(const char *line)
{
    const char *at = strstr(line, " kind=");
    if (at == NULL)
        return false;
    at += strlen(" kind=");
    for (size_t i = 0; i < sizeof(ring_kind_names) / sizeof(ring_kind_names[0]); ++i) {
        const size_t length = strlen(ring_kind_names[i]);
        if (strncmp(at, ring_kind_names[i], length) == 0 && at[length] == ' ')
            return true;
    }
    return false;
}

static void ring_case(void)
{
    /* Wrap fixture: both rings fill and report oldest to newest. */
    const fixture wrap = ring_wrap_fixture();
    gx4000 *machine = gx4000_create();
    CHECK(machine != NULL);
    CHECK(gx4000_diagnostic_io_counter_enable(machine));
    CHECK(gx4000_load(machine, wrap.bytes, wrap.size) == GX4000_OK);
    run_until_halt(machine);

    line_capture got = {0};
    ring_capture_report(machine, &got);
    CHECK(ring_lines(&got, "IO-COUNTER pc-ring ") == GX4000_DIAGNOSTIC_PC_RING);
    CHECK(ring_lines(&got, "IO-COUNTER io-ring ") == GX4000_DIAGNOSTIC_IO_RING);

    unsigned expected = 1;
    for (size_t i = 0; i < got.count; ++i) {
        if (strncmp(got.line[i], "IO-COUNTER pc-ring ", 19) == 0) {
            CHECK(field(got.line[i], "seq") == expected);
            ++expected;
        }
    }
    CHECK(expected == GX4000_DIAGNOSTIC_PC_RING + 1);
    expected = 1;
    for (size_t i = 0; i < got.count; ++i) {
        if (strncmp(got.line[i], "IO-COUNTER io-ring ", 19) == 0) {
            CHECK(field(got.line[i], "seq") == expected);
            CHECK(strstr(got.line[i], " value=") != NULL);
            CHECK(ring_kind_valid(got.line[i]));
            ++expected;
        }
    }
    CHECK(expected == GX4000_DIAGNOSTIC_IO_RING + 1);

    /* The ordered ring pins kind, key and value, not only sequence. The last
     * mixed OUT (port 0x0500, value 0x45) decodes to upper bank, PPI and CRTC;
     * the machine executes the PPI write before the CRTC write, so the four
     * entries ending at the last crtc_write must read port_write, upper_bank,
     * ppi_write, crtc_write. DMA line entries recorded after the program halts
     * follow them and are not part of this window. */
    const char *tail[4] = {NULL, NULL, NULL, NULL};
    size_t tail_count = 0;
    size_t ring_lines_seen = 0;
    size_t last_crtc_write = 0;
    for (size_t i = 0; i < got.count; ++i) {
        if (strncmp(got.line[i], "IO-COUNTER io-ring ", 19) != 0)
            continue;
        ++ring_lines_seen;
        if (strstr(got.line[i], " kind=crtc_write ") != NULL)
            last_crtc_write = ring_lines_seen;
    }
    CHECK(last_crtc_write >= 4);
    ring_lines_seen = 0;
    {
        const size_t first = last_crtc_write - 4;
        size_t out = 0;
        for (size_t i = 0; i < got.count && out < 4; ++i) {
            if (strncmp(got.line[i], "IO-COUNTER io-ring ", 19) != 0)
                continue;
            if (ring_lines_seen >= first)
                tail[out++] = got.line[i];
            ++ring_lines_seen;
        }
        tail_count = out;
    }
    CHECK(tail_count == 4);
    static const struct {
        const char *kind;
        unsigned key;
        unsigned value;
    } expected_tail[] = {
        {"port_write", 0x0500, 0x45},
        {"upper_bank", 0x0000, 0x45},
        {"ppi_write", 0x0001, 0x45},
        {"crtc_write", 0x0004, 0x45}
    };
    for (size_t i = 0; i < 4; ++i) {
        unsigned seq = 0, key = 0, value = 0;
        char kind[24] = {0};
        CHECK(sscanf(tail[i],
                     "IO-COUNTER io-ring seq=%u kind=%23[^ ] key=%x value=%x",
                     &seq, kind, &key, &value) == 4);
        CHECK(strcmp(kind, expected_tail[i].kind) == 0);
        CHECK(key == expected_tail[i].key);
        CHECK(value == expected_tail[i].value);
    }

    /* The newest pc-ring entry is the most recently released fetch. */
    const char *last_pc = NULL;
    for (size_t i = 0; i < got.count; ++i)
        if (strncmp(got.line[i], "IO-COUNTER pc-ring ", 19) == 0)
            last_pc = got.line[i];
    CHECK(last_pc != NULL);
    unsigned seq = 0, address = 0, opcode = 0;
    unsigned long long tick = 0;
    CHECK(sscanf(last_pc,
                 "IO-COUNTER pc-ring seq=%u address=%x opcode=%x tick=%llu",
                 &seq, &address, &opcode, &tick) == 4);
    const gx4000_fetch released = gx4000_diagnostic_fetch(machine);
    CHECK(address == released.address);
    CHECK(opcode == released.opcode);

    /* The linear NOP tail does not repeat, so the loop signature is 0. */
    CHECK(gx4000_diagnostic_loop_period(machine) == 0);

    /* Two captures without advancing are byte-identical. */
    line_capture again = {0};
    ring_capture_report(machine, &again);
    CHECK(got.count == again.count);
    for (size_t i = 0; i < got.count; ++i)
        CHECK(strcmp(got.line[i], again.line[i]) == 0);

    /* A machine reset preserves the counter and zeroes the rings. */
    CHECK(gx4000_reset(machine));
    line_capture after_reset = {0};
    ring_capture_report(machine, &after_reset);
    CHECK(after_reset.count == 0);
    gx4000_destroy(machine);

    /* Spin fixture: the PC ring repeats with period 1. */
    const fixture spin = ring_spin_fixture();
    gx4000 *spinner = gx4000_create();
    CHECK(spinner != NULL);
    CHECK(gx4000_diagnostic_io_counter_enable(spinner));
    CHECK(gx4000_load(spinner, spin.bytes, spin.size) == GX4000_OK);
    CHECK(gx4000_advance(spinner, 4096));
    CHECK(gx4000_diagnostic_loop_period(spinner) == 1);
    gx4000_destroy(spinner);

    /* The snapshot agrees with the accessors on fixture A. */
    const fixture image = fixture_a();
    gx4000 *snapshot_machine = gx4000_create();
    CHECK(snapshot_machine != NULL);
    CHECK(gx4000_diagnostic_io_counter_enable(snapshot_machine));
    CHECK(gx4000_load(snapshot_machine, image.bytes, image.size) == GX4000_OK);
    run_until_halt(snapshot_machine);
    const gx4000_diagnostic_state state =
        gx4000_diagnostic_snapshot(snapshot_machine);
    CHECK(state.tick == gx4000_diagnostic_ticks(snapshot_machine));
    CHECK(state.asic_unlocked ==
          gx4000_diagnostic_asic_unlocked(snapshot_machine));
    /* Fixture A writes CRTC R3 = 0x8E and R8 = 0xAA; a zeroed or misread
     * snapshot would fail here. */
    CHECK(state.crtc_reg[3] == 0x8E);
    CHECK(state.crtc_reg[8] == 0xAA);
    gx4000_destroy(snapshot_machine);
}

static void self_check(void)
{
    /* The allocation cap is exercised by a test that runs, not only by the
     * unregistered overhead mode. */
    CHECK(sizeof(gx4000_io_counter) <= 262144);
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

    fixture_a_check();
    /* The PC/I/O rings, loop signature, determinism and reset clearing. */
    ring_case();

    /* Fixture B: exact DMA counts and a list-length mutation. */
    fixture_b_check(false, 2, 1, 2);
    fixture_b_check(true, 1, 0, 1);
    /* Fixture C: M1 fetches from ASIC tiles never enter the ASIC buckets. */
    fixture_c_check();
    /* Fixture E: a PPI-wins read must not also count as a CRTC read. */
    fixture_e_check();
}

int main(int argc, char **argv)
{
    if (argc == 2 && strcmp(argv[1], "self-check") == 0)
        self_check();
    else if (argc == 2 && strcmp(argv[1], "equivalence") == 0)
        equivalence();
    else if (argc == 2 && strcmp(argv[1], "overhead") == 0)
        overhead();
    else if (argc == 2 && strcmp(argv[1], "boundaries") == 0)
        boundaries();
    else if (argc == 4 && strcmp(argv[1], "run") == 0)
        run_mode(argv[2], argv[3]);
    else
        CHECK(false);
    return EXIT_SUCCESS;
}
