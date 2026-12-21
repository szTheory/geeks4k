#ifndef GEEKS4K_TESTS_FIXTURE_H
#define GEEKS4K_TESTS_FIXTURE_H

/* Test-only cartridge building and machine helpers. */

#include "geeks4k/gx4000.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#define CHECK(condition)                                                     \
    do {                                                                     \
        if (!(condition)) {                                                  \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #condition);   \
            exit(EXIT_FAILURE);                                              \
        }                                                                    \
    } while (0)

enum {
    FIXTURE_CAPACITY = 32768,
    PAL_FRAME_TICKS = 64 * 312 * 4
};

typedef struct {
    uint8_t bytes[FIXTURE_CAPACITY];
    size_t size;
} fixture;

void put_little32(uint8_t *destination, uint32_t value);
void append(fixture *output, const void *bytes, size_t size);
void chunk(fixture *output, const char *name, const void *payload, size_t size);
void crtc_write(fixture *code, uint8_t reg, uint8_t value);
void crtc_read(fixture *code, uint8_t reg, uint8_t high_port,
               uint16_t destination);
void standard_sync(fixture *code);
void out_byte(fixture *code, uint8_t high_port, uint8_t value);
void ay_select(fixture *code, uint8_t reg);
void ay_write(fixture *code, uint8_t reg, uint8_t value);
fixture wrap_cartridge(const fixture *code, uint8_t bank_five);
void store_byte(fixture *code, uint16_t address, uint8_t value);
void ay_wait_loops(fixture *code, uint16_t loops);
void copy_byte(fixture *code, uint16_t source, uint16_t destination);
void read_matrix(fixture *code, uint8_t row, uint16_t destination);
void map_asic(fixture *code);
void wait_vsync_edges(fixture *code, unsigned count);
void append_nops(fixture *code, unsigned count);
size_t append_jump(fixture *code, uint8_t opcode);
void patch_jump(fixture *code, size_t operand, size_t destination);
gx4000 *boot(const fixture *image);
uint64_t ay_sample_tick(size_t index);

/* A test-owned per-tick model of the mixed PSG output, in PCM units. */
typedef int32_t (*ay_model)(const void *context, uint64_t tick);
uint64_t ay_interval_first_tick(size_t sample);
int32_t ay_round_mean(int64_t sum, uint32_t count);
int16_t ay_oracle_sample(ay_model model, const void *context, size_t sample);
fixture read_fixture(const char *path);
void expect_pixel(const gx4000_frame *frame, unsigned x, unsigned y,
                  uint8_t r, uint8_t g, uint8_t b);
void emit(const fixture *image, const char *path);

#endif
