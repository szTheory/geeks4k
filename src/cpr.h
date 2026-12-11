#ifndef GEEKS4K_CPR_H
#define GEEKS4K_CPR_H

#include "geeks4k/gx4000.h"

enum { CPR_BANK_SIZE = 16384, CPR_BANK_COUNT = 32 };

typedef struct {
    uint8_t bank[CPR_BANK_COUNT][CPR_BANK_SIZE];
} cpr_cartridge;

/* On success transfers one allocated cartridge to the caller. */
gx4000_status cpr_parse(const void *data, size_t size, cpr_cartridge **out);

#endif
