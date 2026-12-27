/* The hand-over between ShackBox and an app: see handover.h */
#include "app_image.h"
#include "handover.h"
#include "lib.h"

int handover_put(struct handover *h, uint32_t hz, int mode, int page, const char *app, uint32_t utc)
{
    struct handover t;
    unsigned n = strlen(app);

    if (!app_image_name_ok(app) || n > HANDOVER_APP_MAX || mode < 0 || mode > 255 || page < 0 ||
        page > 255)
        return -1;
    memset(&t, 0, sizeof t);
    t.magic = HANDOVER_MAGIC;
    t.version = HANDOVER_VERSION;
    t.size = sizeof t;
    t.hz = hz;
    t.mode = (uint8_t)mode;
    t.page = (uint8_t)page;
    memcpy(t.app, app, n);
    t.utc = utc;
    t.crc = crc32(&t, (uint32_t)((const uint8_t *)&t.crc - (const uint8_t *)&t));
    memcpy(h, &t, sizeof t);
    return 0;
}

int handover_peek(const struct handover *h, struct handover *out)
{
    struct handover t;
    int ok;

    memcpy(&t, h, sizeof t);
    ok = t.magic == HANDOVER_MAGIC && t.version == HANDOVER_VERSION && t.size == sizeof t &&
         t.crc == crc32(&t, (uint32_t)((const uint8_t *)&t.crc - (const uint8_t *)&t)) &&
         t.app[HANDOVER_APP_MAX] == 0 && app_image_name_ok(t.app);
    if (ok)
        memcpy(out, &t, sizeof t);
    return ok;
}

int handover_take(struct handover *h, struct handover *out)
{
    int ok = handover_peek(h, out);

    memset(h, 0, sizeof *h);
    return ok;
}

/* the CRC of @t made again over everything before it */
static void reseal(struct handover *t)
{
    t->crc = crc32(t, (uint32_t)((const uint8_t *)&t->crc - (const uint8_t *)t));
}

int handover_set_tx(struct handover *h, int tx)
{
    struct handover t;

    if (!handover_peek(h, &t))
        return -1;
    t.tx = (uint8_t)(tx & (HANDOVER_TX_ON | HANDOVER_TX_FPGA | HANDOVER_TX_CP));
    reseal(&t);
    memcpy(h, &t, sizeof t);
    return 0;
}

int handover_set_page(struct handover *h, int page)
{
    struct handover t;
    int was;

    if (page < 0 || page > 255 || !handover_peek(h, &t))
        return -1;
    was = t.page;
    t.page = (uint8_t)page;
    reseal(&t);
    memcpy(h, &t, sizeof t);
    return was;
}

int handover_set_seq(struct handover *h, uint32_t seq)
{
    struct handover t;

    if (!(seq & 0xFFFFFF) || !handover_peek(h, &t))
        return -1;
    t.seq[0] = (uint8_t)seq;
    t.seq[1] = (uint8_t)(seq >> 8);
    t.seq[2] = (uint8_t)(seq >> 16);
    reseal(&t);
    memcpy(h, &t, sizeof t);
    return 0;
}

uint32_t handover_seq(const struct handover *h)
{
    return h->seq[0] | (uint32_t)h->seq[1] << 8 | (uint32_t)h->seq[2] << 16;
}

int handover_tx_take(struct handover *h)
{
    struct handover t;
    int tx;

    if (!handover_peek(h, &t))
        return 0;
    tx = t.tx & (HANDOVER_TX_ON | HANDOVER_TX_FPGA | HANDOVER_TX_CP);
    t.tx = 0;
    reseal(&t);
    memcpy(h, &t, sizeof t);
    return tx;
}
