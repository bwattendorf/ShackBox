/* A settings file sent by the console's "put": see settings.h. Apart from
 * rtos/settings.c, which BOOT.BIN has not and whose console has put too. */
#include "lib.h"
#include "settings.h"

static uint32_t le(const uint8_t *p, int n)
{
    uint32_t v = 0;

    while (n--)
        v = v << 8 | p[n];
    return v;
}

int settings_put(uint8_t *file, uint32_t size)
{
    enum { TX = offsetof(struct settings, tx_enable) };
    uint32_t n, crc;

    /* as settings.c read_named takes it */
    if (size < SETTINGS_HEADER || memcmp(file, "IC705SET", 8) || (n = le(file + 10, 2)) + SETTINGS_HEADER != size ||
        crc32(file + SETTINGS_HEADER, n) != le(file + 16, 4))
        return 0;                       /* no settings file, or a damaged one: read as none */
    if (n <= TX || !file[SETTINGS_HEADER + TX])
        return 0;
    file[SETTINGS_HEADER + TX] = 0;
    crc = crc32(file + SETTINGS_HEADER, n);
    for (int i = 0; i < 4; i++)
        file[16 + i] = (uint8_t)(crc >> 8 * i);
    return 1;
}
