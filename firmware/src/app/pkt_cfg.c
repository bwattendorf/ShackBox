/* The packet BBS's AUTO limits: see pkt_cfg.h */
#include "lib.h"
#include "pkt_auto.h"
#include "pkt_cfg.h"

const struct pkt_cfg_item pkt_cfg_items[PKT_CFG_N] = {
    [PKT_CFG_CONNS]    = { "conns",  "/h",    1, PKT_CFG_CONNS_MAX,  PKT_AUTO_PER_HOUR },
    [PKT_CFG_CONN_MIN] = { "conn",   "min",   1, 30,                 PKT_AUTO_CONN_S / 60 },
    [PKT_CFG_IDLE_MIN] = { "idle",   "min",   1, 10,                 PKT_AUTO_IDLE_S / 60 },
    [PKT_CFG_AIR_S]    = { "keyed",  "s/h",  10, 300,                PKT_AUTO_AIR_S },
    [PKT_CFG_REST_S]   = { "rest",   "s",    10, 600,                PKT_AUTO_REST_S },
    [PKT_CFG_PACLEN]   = { "frame",  "bytes", 32, PKT_CFG_PACLEN_MAX, PKT_PACLEN },
    [PKT_CFG_WINDOW]   = { "window", "",      1, 7,                  PKT_WINDOW },
};

void pkt_cfg_defaults(struct pkt_cfg *c)
{
    for (int i = 0; i < PKT_CFG_N; i++)
        c->v[i] = pkt_cfg_items[i].def;
}

int pkt_cfg_set(struct pkt_cfg *c, int i, long v)
{
    if (i < 0 || i >= PKT_CFG_N || v < pkt_cfg_items[i].lo || v > pkt_cfg_items[i].hi)
        return -1;                      /* refused, never clamped */
    c->v[i] = (uint16_t)v;
    return 0;
}

static int lower(int c)
{
    return c >= 'A' && c <= 'Z' ? c + 32 : c;
}

int pkt_cfg_find(const char *name)
{
    for (int i = 0; name && i < PKT_CFG_N; i++) {
        const char *n = pkt_cfg_items[i].name;
        int k = 0;

        while (n[k] && lower((unsigned char)name[k]) == n[k])
            k++;
        if (!n[k] && !name[k])
            return i;
    }
    return -1;
}

int pkt_cfg_valid(const struct pkt_cfg *c)
{
    for (int i = 0; i < PKT_CFG_N; i++)
        if (c->v[i] < pkt_cfg_items[i].lo || c->v[i] > pkt_cfg_items[i].hi)
            return 0;
    return 1;
}

static uint16_t crc_x25(const uint8_t *b, int n)
{
    uint16_t crc = 0xFFFF;

    for (int i = 0; i < n; i++) {
        crc ^= b[i];
        for (int k = 0; k < 8; k++)
            crc = crc & 1 ? (uint16_t)(crc >> 1 ^ 0x8408) : (uint16_t)(crc >> 1);
    }
    return (uint16_t)~crc;
}

void pkt_cfg_encode(const struct pkt_cfg *c, uint8_t out[PKT_CFG_BYTES])
{
    uint16_t crc;

    memset(out, 0, PKT_CFG_BYTES);
    out[0] = 'P', out[1] = 'K', out[2] = 'T', out[3] = 'C';
    out[4] = PKT_CFG_VERSION;
    out[5] = PKT_CFG_N;
    for (int i = 0; i < PKT_CFG_N; i++) {
        out[6 + 2 * i] = (uint8_t)c->v[i];
        out[7 + 2 * i] = (uint8_t)(c->v[i] >> 8);
    }
    crc = crc_x25(out, PKT_CFG_BYTES - 2);
    out[PKT_CFG_BYTES - 2] = (uint8_t)crc;
    out[PKT_CFG_BYTES - 1] = (uint8_t)(crc >> 8);
}

int pkt_cfg_decode(const uint8_t *in, int n, struct pkt_cfg *c)
{
    struct pkt_cfg t;

    pkt_cfg_defaults(c);
    if (!in || n != PKT_CFG_BYTES || in[0] != 'P' || in[1] != 'K' || in[2] != 'T' || in[3] != 'C' ||
        in[4] != PKT_CFG_VERSION || in[5] != PKT_CFG_N ||
        crc_x25(in, PKT_CFG_BYTES - 2) != (uint16_t)(in[PKT_CFG_BYTES - 2] | in[PKT_CFG_BYTES - 1] << 8))
        return -1;
    for (int i = 0; i < PKT_CFG_N; i++)
        t.v[i] = (uint16_t)(in[6 + 2 * i] | in[7 + 2 * i] << 8);
    if (!pkt_cfg_valid(&t))
        return -1;
    *c = t;
    return 0;
}
