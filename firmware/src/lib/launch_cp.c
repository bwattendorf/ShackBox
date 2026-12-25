/* the code plug channel of the launch block (launch.h LT_CP), to and from
 * its bytes: nothing else, so launch.c itself names nothing of transmit */
#include "launch.h"

static void put32(uint8_t *b, uint32_t v)
{
    b[0] = (uint8_t)v;
    b[1] = (uint8_t)(v >> 8);
    b[2] = (uint8_t)(v >> 16);
    b[3] = (uint8_t)(v >> 24);
}

static uint32_t get32(const uint8_t *b)
{
    return b[0] | (uint32_t)b[1] << 8 | (uint32_t)b[2] << 16 | (uint32_t)b[3] << 24;
}

void launch_cp_put(uint8_t *b, const struct launch_cp *c)
{
    put32(b, c->hz);
    put32(b + 4, c->tx_hz);
    put32(b + 8, c->id);
    b[12] = c->mode;
    b[13] = c->rx_only;
    b[14] = c->rule;
    b[15] = c->cc;
    b[16] = c->back;
    b[17] = c->around;
    b[18] = c->narrow;
    b[19] = c->tone_mode;
    b[20] = c->tone_ctcss;
    b[21] = c->tone_dcs_inv;
    b[22] = (uint8_t)c->tone_dcs;
    b[23] = (uint8_t)(c->tone_dcs >> 8);
}

/* not a prefix as the others: a part of it unknown here, or missing, could
 * be the one that refuses */
int launch_cp_get(const uint8_t *b, unsigned len, struct launch_cp *c)
{
    if (len != LAUNCH_CP_LEN)
        return 0;
    c->hz = get32(b);
    c->tx_hz = get32(b + 4);
    c->id = get32(b + 8);
    c->mode = b[12];
    c->rx_only = b[13];
    c->rule = b[14];
    c->cc = b[15];
    c->back = b[16];
    c->around = b[17];
    c->narrow = b[18];
    c->tone_mode = b[19];
    c->tone_ctcss = b[20];
    c->tone_dcs_inv = b[21];
    c->tone_dcs = (uint16_t)(b[22] | b[23] << 8);
    return 1;
}
