#include "fixture.h"

#include <string.h>

void put_little32(uint8_t *destination, uint32_t value)
{
    for (unsigned i = 0; i < 4; ++i)
        destination[i] = (uint8_t)(value >> (8 * i));
}

void append(fixture *output, const void *bytes, size_t size)
{
    CHECK(size <= sizeof(output->bytes) - output->size);
    memcpy(output->bytes + output->size, bytes, size);
    output->size += size;
}

void chunk(fixture *output, const char *name, const void *payload, size_t size)
{
    uint8_t length[4];
    put_little32(length, (uint32_t)size);
    append(output, name, 4);
    append(output, length, 4);
    append(output, payload, size);
    if ((size & 1) != 0) {
        const uint8_t pad = 0;
        append(output, &pad, 1);
    }
}

void crtc_write(fixture *code, uint8_t reg, uint8_t value)
{
    const uint8_t instructions[] = {
        0x01, 0x00, 0xbc, /* LD BC,&BC00 */
        0x3e, reg, 0xed, 0x79,    /* LD A,reg; OUT (C),A */
        0x04,                     /* INC B, to &BD00 */
        0x3e, value, 0xed, 0x79  /* LD A,value; OUT (C),A */
    };
    append(code, instructions, sizeof(instructions));
}

/* Select a CRTC register, read it through &BExx or &BFxx, store it. */
void crtc_read(fixture *code, uint8_t reg, uint8_t high_port, uint16_t destination)
{
    const uint8_t instructions[] = {
        0x01, 0x00, 0xbc,             /* LD BC,&BC00 */
        0x3e, reg, 0xed, 0x79,        /* LD A,reg; OUT (C),A */
        0x01, 0x00, high_port,        /* LD BC,&Bx00 */
        0xed, 0x78,                   /* IN A,(C) */
        0x32, (uint8_t)destination, (uint8_t)(destination >> 8) /* LD (nn),A */
    };
    append(code, instructions, sizeof(instructions));
}

/* 64 characters per line and (38 + 1) * (7 + 1) = 312 lines, with HSYNC at
 * character 46 and VSYNC at line 240. */
void standard_sync(fixture *code)
{
    crtc_write(code, 0, 63);
    crtc_write(code, 2, 46);
    crtc_write(code, 3, 0x8e);
    crtc_write(code, 4, 38);
    crtc_write(code, 7, 30);
    crtc_write(code, 9, 7);
}

void out_byte(fixture *code, uint8_t high_port, uint8_t value)
{
    const uint8_t instructions[] = {
        0x01, 0x00, high_port, 0x3e, value, 0xed, 0x79
    };
    append(code, instructions, sizeof(instructions));
}

void ay_select(fixture *code, uint8_t reg)
{
    out_byte(code, 0xf4, reg);
    out_byte(code, 0xf6, 0xc0);
    out_byte(code, 0xf6, 0);
}

void ay_write(fixture *code, uint8_t reg, uint8_t value)
{
    ay_select(code, reg);
    out_byte(code, 0xf4, value);
    out_byte(code, 0xf6, 0x80);
    out_byte(code, 0xf6, 0);
}

fixture wrap_cartridge(const fixture *code, uint8_t bank_five)
{
    fixture image = {0};
    const uint8_t bank_one = 0x51, metadata = 0xa5;
    append(&image, "RIFF\0\0\0\0Ams!", 12);
    chunk(&image, "cb05", &bank_five, 1);
    chunk(&image, "cb00", code->bytes, code->size);
    chunk(&image, "cb01", &bank_one, 1);
    chunk(&image, "JUNK", &metadata, 1);
    put_little32(image.bytes + 4, (uint32_t)(image.size - 8));
    return image;
}

void store_byte(fixture *code, uint16_t address, uint8_t value)
{
    const uint8_t instructions[] = {
        0x3e, value, 0x32, (uint8_t)address, (uint8_t)(address >> 8)
    };
    append(code, instructions, sizeof(instructions));
}

void ay_wait_loops(fixture *code, uint16_t loops)
{
    const uint8_t begin[] = {0x01, (uint8_t)loops, (uint8_t)(loops >> 8)};
    const uint8_t repeat[] = {0x0b, 0x78, 0xb1, 0x20, 0xfb};
    append(code, begin, sizeof(begin));
    append(code, repeat, sizeof(repeat));
}

void copy_byte(fixture *code, uint16_t source, uint16_t destination)
{
    const uint8_t instructions[] = {
        0x3a, (uint8_t)source, (uint8_t)(source >> 8),
        0x32, (uint8_t)destination, (uint8_t)(destination >> 8)
    };
    append(code, instructions, sizeof(instructions));
}

void read_matrix(fixture *code, uint8_t row, uint16_t destination)
{
    out_byte(code, 0xf6, 0x40 | row);
    const uint8_t instructions[] = {
        0x01, 0, 0xf4, 0xed, 0x78, /* LD BC,&F400; IN A,(C) */
        0x32, (uint8_t)destination, (uint8_t)(destination >> 8)
    };
    append(code, instructions, sizeof(instructions));
}

void map_asic(fixture *code)
{
    const uint8_t unlock[] = {
        0xff, 0x00, 0xff, 0x77, 0xb3, 0x51, 0xa8, 0xd4, 0x62,
        0x39, 0x9c, 0x46, 0x2b, 0x15, 0x8a, 0xcd, 0xee
    };
    for (size_t i = 0; i < sizeof(unlock); ++i)
        out_byte(code, 0xbc, unlock[i]);
    out_byte(code, 0x7f, 0xb8);
}

void wait_vsync_edges(fixture *code, unsigned count)
{
    const uint8_t port[] = {0x01, 0x00, 0xf5}; /* LD BC,&F500 */
    const uint8_t edge[] = {
        0xed, 0x78, 0xe6, 1, 0x20, 0xfa, /* Wait while VSYNC is high. */
        0xed, 0x78, 0xe6, 1, 0x28, 0xfa  /* Wait until VSYNC is high. */
    };
    append(code, port, sizeof(port));
    for (unsigned i = 0; i < count; ++i)
        append(code, edge, sizeof(edge));
}

void append_nops(fixture *code, unsigned count)
{
    const uint8_t nop = 0x00;
    for (unsigned i = 0; i < count; ++i)
        append(code, &nop, 1);
}

size_t append_jump(fixture *code, uint8_t opcode)
{
    const uint8_t jump[] = {opcode, 0, 0};
    append(code, jump, sizeof(jump));
    return code->size - 2;
}

void patch_jump(fixture *code, size_t operand, size_t destination)
{
    CHECK(destination <= UINT16_MAX && operand + 1 < code->size);
    code->bytes[operand] = (uint8_t)destination;
    code->bytes[operand + 1] = (uint8_t)(destination >> 8);
}

gx4000 *boot(const fixture *image)
{
    gx4000 *machine = gx4000_create();
    CHECK(machine != NULL);
    CHECK(gx4000_load(machine, image->bytes, image->size) == GX4000_OK);
    return machine;
}

uint64_t ay_sample_tick(size_t index)
{
    return ((uint64_t)(index + 1) * GX4000_TICK_RATE + GX4000_AUDIO_RATE - 1) /
           GX4000_AUDIO_RATE;
}

uint64_t ay_interval_first_tick(size_t sample)
{
    return sample == 0 ? 1 : ay_sample_tick(sample - 1) + 1;
}

/* Nearest integer to sum / count, ties to the larger magnitude, from an
 * unsigned quotient and remainder (deliberately not the core's formula). */
int32_t ay_round_mean(int64_t sum, uint32_t count)
{
    const uint64_t magnitude = sum < 0 ? (uint64_t)(-sum) : (uint64_t)sum;
    uint32_t mean = (uint32_t)(magnitude / count);
    const uint32_t remainder = (uint32_t)(magnitude % count);
    if (2u * remainder >= count)
        ++mean;
    return sum < 0 ? -(int32_t)mean : (int32_t)mean;
}

/* Interval rule: sample k covers the ticks after the previous sample's last
 * tick up to and including its own last tick, the first sample starting at
 * tick 1; tick t counts the mix as it stands once tick t's CPU, CRTC, DMA and
 * PSG clocks have run, which is the state the point-sampled output read at the
 * end of tick t; a change that takes effect in the first tick of the next
 * interval therefore lands in the next interval. */
int16_t ay_oracle_sample(ay_model model, const void *context, size_t sample)
{
    const uint64_t first = ay_interval_first_tick(sample);
    const uint64_t last = ay_sample_tick(sample);
    int64_t sum = 0;
    for (uint64_t tick = first; tick <= last; ++tick)
        sum += model(context, tick);
    return (int16_t)ay_round_mean(sum, (uint32_t)(last - first + 1));
}

fixture read_fixture(const char *path)
{
    fixture image = {0};
    FILE *file = fopen(path, "rb");
    CHECK(file != NULL);
    image.size = fread(image.bytes, 1, sizeof(image.bytes), file);
    CHECK(image.size > 0 && image.size < sizeof(image.bytes) && feof(file));
    CHECK(!ferror(file));
    CHECK(fclose(file) == 0);
    return image;
}

void expect_pixel(const gx4000_frame *frame, unsigned x, unsigned y,
                  uint8_t r, uint8_t g, uint8_t b)
{
    CHECK(x < frame->width && y < frame->height);
    const uint8_t *rgb = frame->rgb + y * frame->stride + x * 3;
    if (rgb[0] != r || rgb[1] != g || rgb[2] != b) {
        fprintf(stderr, "pixel (%u,%u) got %02x%02x%02x, expected %02x%02x%02x\n",
                x, y, (unsigned)rgb[0], (unsigned)rgb[1], (unsigned)rgb[2],
                (unsigned)r, (unsigned)g, (unsigned)b);
        exit(EXIT_FAILURE);
    }
}

void emit(const fixture *image, const char *path)
{
    FILE *file = fopen(path, "wb");
    CHECK(file != NULL);
    const size_t written = fwrite(image->bytes, 1, image->size, file);
    const int closed = fclose(file);
    CHECK(written == image->size && closed == 0);
}
