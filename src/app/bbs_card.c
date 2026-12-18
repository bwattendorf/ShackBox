/* The BBS's message files on the card: see bbs_card.h */
#include "bbs_card.h"
#include "errors.h"
#include "lib.h"
#include "fat.h"
#include "pkt_cfg.h"
#include "sd_paths.h"

#define DATE 0x5B87                     /* 2025-12-07: no clock (as memory.c, mpad.c) */

struct scan {
    uint16_t num[BBS_SCAN];             /* the highest numbers seen */
    int n;
};

/* fat_dir's: a message file's number kept, the highest BBS_SCAN of them */
static void each(const char *name, uint32_t size, int is_dir, void *ctx)
{
    struct scan *s = ctx;
    int v = is_dir ? -1 : bbs_msg_number(name), low = 0;

    if (v < 0)
        return;
    for (int i = 0; i < s->n; i++)
        if (s->num[i] == v)
            return;                     /* in both folders: once */
    if (s->n < BBS_SCAN) {
        s->num[s->n++] = (uint16_t)v;
        return;
    }
    for (int i = 1; i < s->n; i++)
        if (s->num[i] < s->num[low])
            low = i;
    if (s->num[low] < v)
        s->num[low] = (uint16_t)v;
}

int bbs_card_load(uint32_t ic705, uint8_t *buf, sbx_bbs_msg *tmp,
                  void (*put)(const sbx_bbs_msg *m, void *ctx), void *ctx, int *bad)
{
    struct scan s;
    uint32_t dir, cluster, size;
    int r, read = 0, skipped = 0;

    if (bad)
        *bad = 0;
    if (!ic705)
        return E_NOCARD;
    s.n = 0;
    if ((r = sdp_each(SDP_BBS, each, &s)))  /* \SHACKBOX\BBS, then \IC-705\BBS */
        return r == E_NOFILE ? 0 : r;   /* no folder yet: no mail */
    for (int i = 1; i < s.n; i++)       /* lowest first */
        for (int j = i; j > 0 && s.num[j - 1] > s.num[j]; j--) {
            uint16_t t = s.num[j];

            s.num[j] = s.num[j - 1];
            s.num[j - 1] = t;
        }
    for (int i = 0; i < s.n; i++) {
        char name[BBS_NAME_LEN];

        bbs_msg_name(s.num[i], name);
        if (sdp_find(SDP_BBS, name, &dir, &cluster, &size) || !size || size > BBS_FILE_MAX ||
            fat_load(cluster, size, buf, BBS_FILE_MAX) ||
            bbs_msg_parse((const char *)buf, (int)size, tmp)) {
            skipped++;
            continue;
        }
        tmp->number = s.num[i];
        put(tmp, ctx);
        read++;
    }
    if (bad)
        *bad = skipped;
    return read;
}

int bbs_card_write(uint32_t ic705, const sbx_bbs_msg *m, uint8_t *buf)
{
    char name[BBS_NAME_LEN];
    uint32_t dir, cluster, size;
    int n, r;

    if (!ic705)
        return E_NOCARD;
    if (bbs_msg_name(m->number, name))
        return E_UNUSABLE;
    n = bbs_msg_format((char *)buf, BBS_FILE_MAX, m);
    if (n < 0)
        return E_TOOBIG;
    if (sdp_find(SDP_BBS, name, &dir, &cluster, &size) &&    /* where it is, else where new ones go */
        (r = sdp_write_dir(SDP_BBS, DATE, 0, &dir)))
        return r;
    return fat_done(fat_write(dir, name, buf, (uint32_t)n, DATE, 0));
}

int bbs_card_delete(uint32_t ic705, uint16_t number)
{
    char name[BBS_NAME_LEN];
    uint32_t dir, cluster, size;
    int r;

    if (!ic705)
        return E_NOCARD;
    if (bbs_msg_name(number, name))
        return 0;
    for (int k = 0; k < 2; k++) {       /* the new folder's, then an old one left */
        if (sdp_find(SDP_BBS, name, &dir, &cluster, &size))
            return 0;                   /* none (left): done */
        r = fat_done(fat_delete(dir, name));
        if (r)
            return r == E_NOFILE ? 0 : r;
    }
    return 0;
}

int bbs_card_cfg_read(uint32_t ic705, uint8_t *buf, uint32_t room)
{
    uint32_t dir, cluster, size;
    int r;

    if (!ic705)
        return E_NOCARD;
    if ((r = sdp_find(SDP_BBS, PKT_CFG_FILE, &dir, &cluster, &size)))
        return r;
    if (!size || size > 512)
        return E_TOOBIG;
    if ((r = fat_load(cluster, size, buf, room)))
        return r;
    return (int)size;
}

int bbs_card_cfg_write(uint32_t ic705, const uint8_t *data, int n, uint8_t *buf)
{
    uint32_t dir, cluster, size;
    int r;

    if (!ic705)
        return E_NOCARD;
    if (n <= 0 || n > BBS_FILE_MAX)
        return E_TOOBIG;
    memcpy(buf, data, (unsigned)n);
    if (sdp_find(SDP_BBS, PKT_CFG_FILE, &dir, &cluster, &size) &&
        (r = sdp_write_dir(SDP_BBS, DATE, 0, &dir)))
        return r;
    return fat_done(fat_write(dir, PKT_CFG_FILE, buf, (uint32_t)n, DATE, 0));
}
