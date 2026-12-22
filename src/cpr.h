#ifndef GEEKS4K_CPR_H
#define GEEKS4K_CPR_H

#include "geeks4k/gx4000.h"

enum { CPR_BANK_SIZE = 16384, CPR_BANK_COUNT = 32 };

/* Largest a 32-bank container can be: the 12-byte RIFF header plus one 8-byte
 * chunk header per bank. A valid full cartridge is exactly this size. */
enum { CPR_MAX_FILE_BYTES = 12 + CPR_BANK_COUNT * (8 + CPR_BANK_SIZE) };

typedef struct {
    uint8_t bank[CPR_BANK_COUNT][CPR_BANK_SIZE];
} cpr_cartridge;

/* On success transfers one allocated cartridge to the caller. */
gx4000_status cpr_parse(const void *data, size_t size, cpr_cartridge **out);

/* FNV-1a-64 over every parsed bank in order, used as the save-state cartridge
 * identity. The constants and byte order are fixed by the state format. */
uint64_t cpr_digest(const cpr_cartridge *cart);

#endif
