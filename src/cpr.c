#include "cpr.h"

#include <stdlib.h>
#include <string.h>

static uint32_t little32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static bool digit(uint8_t byte)
{
    return byte >= '0' && byte <= '9';
}

static gx4000_status parse_banks(cpr_cartridge *cart, const uint8_t *chunk,
                                 size_t remaining)
{
    uint32_t seen = 0;
    while (remaining != 0) {
        if (remaining < 8)
            return GX4000_MALFORMED_CARTRIDGE;
        const uint32_t length = little32(chunk + 4);
        const size_t available = remaining - 8;
        if (length > available || (length & 1u) > available - length)
            return GX4000_MALFORMED_CARTRIDGE;

        if (chunk[0] == 'c' && chunk[1] == 'b' &&
            digit(chunk[2]) && digit(chunk[3])) {
            const unsigned bank = (chunk[2] - '0') * 10 + (chunk[3] - '0');
            if (bank >= CPR_BANK_COUNT)
                return GX4000_UNSUPPORTED_CARTRIDGE;
            const uint32_t bit = UINT32_C(1) << bank;
            if ((seen & bit) != 0 || length > CPR_BANK_SIZE)
                return GX4000_MALFORMED_CARTRIDGE;
            seen |= bit;
            memcpy(cart->bank[bank], chunk + 8, length);
        }

        const size_t padded = (size_t)length + (length & 1u);
        chunk += 8 + padded;
        remaining = available - padded;
    }

    return (seen & 1u) != 0 ? GX4000_OK : GX4000_MALFORMED_CARTRIDGE;
}

gx4000_status cpr_parse(const void *data, size_t size, cpr_cartridge **out)
{
    const uint8_t *bytes = data;
    if (bytes == NULL)
        return size == 0 ? GX4000_NO_CARTRIDGE : GX4000_MALFORMED_CARTRIDGE;
    if (size < 12)
        return GX4000_MALFORMED_CARTRIDGE;
    if (memcmp(bytes, "RIFF", 4) != 0)
        return GX4000_UNSUPPORTED_CARTRIDGE;
    if (little32(bytes + 4) != size - 8)
        return GX4000_MALFORMED_CARTRIDGE;
    if (memcmp(bytes + 8, "Ams!", 4) != 0 && memcmp(bytes + 8, "AMS!", 4) != 0)
        return GX4000_UNSUPPORTED_CARTRIDGE;

    cpr_cartridge *cart = calloc(1, sizeof(*cart));
    if (cart == NULL)
        return GX4000_OUT_OF_MEMORY;
    const gx4000_status status = parse_banks(cart, bytes + 12, size - 12);
    if (status == GX4000_OK)
        *out = cart;
    else
        free(cart);
    return status;
}

uint64_t cpr_digest(const cpr_cartridge *cart)
{
    uint64_t hash = UINT64_C(14695981039346656037);
    for (unsigned bank = 0; bank < CPR_BANK_COUNT; ++bank) {
        for (unsigned at = 0; at < CPR_BANK_SIZE; ++at) {
            hash ^= cart->bank[bank][at];
            hash *= UINT64_C(1099511628211);
        }
    }
    return hash;
}
