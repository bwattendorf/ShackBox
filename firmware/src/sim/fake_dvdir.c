/* A stand-in for shackbox-modes' network directory reader
 * (shackbox_dvdir.h: sbx_dvdir_*), for the simulator, which links no Rust
 * library (sim.mk takes every .c file in sim/). It reads the documented
 * DVDIR.BIN layout (shackbox-modes docs/DVDIR_FORMAT.md: a 16-byte header,
 * 132-byte entries, a CRC-32 trailer) and checks the header, the length
 * and the CRC; it does not check each entry's kind or text as the library
 * does. The filter is the library's rule (kinds, a name substring with
 * case ignored, supported only), capped at SBX_DVDIR_MAX_MATCH. Nearest
 * and favourites are not stood in for (not used by the simulator's pages).
 * It is not the library: the real answers come from the radio's build. */
#include <stdint.h>
#include <string.h>
#include "shackbox_dvdir.h"

#define HEAD 16
#define REC  132

static const uint8_t *dir;
static uint32_t count;
static int match[SBX_DVDIR_MAX_MATCH], match_n;

static uint32_t get32(const uint8_t *b)
{
    return (uint32_t)b[0] | (uint32_t)b[1] << 8 | (uint32_t)b[2] << 16 | (uint32_t)b[3] << 24;
}

static uint32_t dv_crc32(const uint8_t *b, uint32_t n)
{
    uint32_t c = 0xFFFFFFFFu;

    while (n--) {
        c ^= *b++;
        for (int k = 0; k < 8; k++)
            c = c & 1 ? c >> 1 ^ 0xEDB88320u : c >> 1;
    }
    return ~c;
}

int sbx_dvdir_open(const char *data, int n)
{
    const uint8_t *d = (const uint8_t *)data;
    uint32_t c;

    dir = 0;
    count = 0;
    match_n = 0;
    if (!d || n < HEAD + 4 || memcmp(d, "SBDV", 4) || d[4] != 1)
        return -1;
    c = get32(d + 12);
    if (c > (uint32_t)(n - HEAD - 4) / REC || dv_crc32(d, HEAD + c * REC) != get32(d + HEAD + c * REC))
        return -1;
    dir = d;
    count = c;
    return (int)c;
}

void sbx_dvdir_close(void)
{
    dir = 0;
    count = 0;
    match_n = 0;
}

int sbx_dvdir_count(void)
{
    return (int)count;
}

uint32_t sbx_dvdir_built_unix(void)
{
    return dir ? get32(dir + 8) : 0;
}

static void text(char *out, int size, const uint8_t *b, int n)
{
    int i = 0;

    for (; i < n && i < size - 1 && b[i]; i++)
        out[i] = (char)b[i];
    out[i] = 0;
}

int sbx_dvdir_get(int i, struct sbx_dv_entry *out)
{
    const uint8_t *r;

    if (!dir || i < 0 || (uint32_t)i >= count)
        return -1;
    r = dir + HEAD + (uint32_t)i * REC;
    memset(out, 0, sizeof *out);
    out->kind = r[0];
    out->supported = r[1] != 0;
    out->number = get32(r + 4);
    out->port = r[8] | r[9] << 8;
    out->module = r[0] == SBX_DV_REPEATER ? r[10] : 0;
    out->lat_e7 = (int32_t)get32(r + 12);
    out->lon_e7 = (int32_t)get32(r + 16);
    out->has_pos = out->lat_e7 != INT32_MIN && out->lon_e7 != INT32_MIN;
    text(out->name, sizeof out->name, r + 20, 24);
    text(out->host, sizeof out->host, r + 44, 64);
    text(out->loc, sizeof out->loc, r + 108, 24);
    return 0;
}

static int lower(int c)
{
    return c >= 'A' && c <= 'Z' ? c + 32 : c;
}

static int has(const char *hay, const char *q, int qn)
{
    int hn = (int)strlen(hay);

    if (qn <= 0)
        return 1;
    for (int i = 0; i + qn <= hn; i++) {
        int k = 0;

        while (k < qn && lower((unsigned char)hay[i + k]) == lower((unsigned char)q[k]))
            k++;
        if (k == qn)
            return 1;
    }
    return 0;
}

int sbx_dvdir_filter(uint32_t kind_mask, const char *name, int name_n, const char *country, int country_n,
                     int supported_only)
{
    struct sbx_dv_entry e;

    match_n = 0;
    for (uint32_t i = 0; i < count && match_n < SBX_DVDIR_MAX_MATCH; i++) {
        if (sbx_dvdir_get((int)i, &e))
            break;
        if ((kind_mask && !(kind_mask & SBX_DV_BIT(e.kind))) || (supported_only && !e.supported) ||
            (name && !has(e.name, name, name_n)) || (country && !has(e.loc, country, country_n)))
            continue;
        match[match_n++] = (int)i;
    }
    return match_n;
}

int sbx_dvdir_filtered_index(int j)
{
    return j >= 0 && j < match_n ? match[j] : -1;
}

int sbx_dvdir_filtered_get(int j, struct sbx_dv_entry *out)
{
    return sbx_dvdir_get(sbx_dvdir_filtered_index(j), out);
}
