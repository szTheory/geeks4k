#include "diagnostic.h"
#include "fixture.h"

#include <string.h>
#include <time.h>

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

    /* Fixture B: exact DMA counts and a list-length mutation. */
    fixture_b_check(false, 2, 1, 2);
    fixture_b_check(true, 1, 0, 1);
    /* Fixture C: M1 fetches from ASIC tiles never enter the ASIC buckets. */
    fixture_c_check();
}

int main(int argc, char **argv)
{
    CHECK(argc == 2);
    if (strcmp(argv[1], "self-check") == 0)
        self_check();
    else if (strcmp(argv[1], "equivalence") == 0)
        equivalence();
    else if (strcmp(argv[1], "overhead") == 0)
        overhead();
    else
        CHECK(false);
    return EXIT_SUCCESS;
}
