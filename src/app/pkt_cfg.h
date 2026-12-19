/* The packet BBS's AUTO limits, settable by the operator (pkt_cfg.c;
 * Bruce, 2026-12-18): on the BBS page's SET view and the USB console's
 * "bbs set NAME VALUE", kept on the card in BBS\BBS.CFG (not in the
 * settings). Each has a hard range checked here: a value outside it is
 * refused, never clamped. A file that is missing, of another version or
 * with a bad CRC gives the defaults (today's values, pkt_auto.h).
 *
 * They make AUTO stricter or looser only inside these ranges. They do
 * not touch what holds every BBS transmission besides: TXG_SRC_BBS's
 * tx_guard rule, the 97.221 segments (tx_guard_auto_digital), Transmit
 * OFF, AUTO OFF at every start, the automatic-transmit watchdog, and the
 * 5 s / 4 frames a transmission (pkt_link.h).
 *
 * Station ID (97.119(a)) with a connection longer than 10 minutes: every
 * frame the BBS sends carries its call, and while connected the link
 * polls the caller at least every PKT_T3_MS (2 minutes) when nothing else
 * is sent, so the call goes out at least every 10 minutes all the same. */
#ifndef PKT_CFG_H
#define PKT_CFG_H

#include <stdint.h>
#include "sd_paths.h"

enum {
    PKT_CFG_CONNS,                      /* connections answered an hour */
    PKT_CFG_CONN_MIN,                   /* minutes a connection at most */
    PKT_CFG_IDLE_MIN,                   /* minutes with nothing from the caller */
    PKT_CFG_AIR_S,                      /* seconds keyed a rolling hour */
    PKT_CFG_REST_S,                     /* seconds after a connection before the next */
    PKT_CFG_PACLEN,                     /* bytes of text a frame */
    PKT_CFG_WINDOW,                     /* frames before an acknowledgement */
    PKT_CFG_N
};

#define PKT_CFG_CONNS_MAX  10
#define PKT_CFG_PACLEN_MAX 256
#define PKT_CFG_FILE       BBS_CFG_FILE    /* sd_paths.h */
#define PKT_CFG_BYTES      24           /* the file's size */
#define PKT_CFG_VERSION    1

struct pkt_cfg {
    uint16_t v[PKT_CFG_N];
};

struct pkt_cfg_item {
    const char *name;                   /* the console's word: "conns", ... */
    const char *unit;                   /* "/h", "min", ... */
    uint16_t lo, hi, def;
};
extern const struct pkt_cfg_item pkt_cfg_items[PKT_CFG_N];

void pkt_cfg_defaults(struct pkt_cfg *c);
/* @v for item @i: 0 set, or -1 (an unknown item, or @v outside its
 * range: @c unchanged) */
int pkt_cfg_set(struct pkt_cfg *c, int i, long v);
int pkt_cfg_find(const char *name);    /* the item named, -1 none */
int pkt_cfg_valid(const struct pkt_cfg *c);     /* 1: every value in range */

/* the file: PKT_CFG_BYTES into @out ("PKTC", the version, the values,
 * a CRC-16/X.25 over all before it) */
void pkt_cfg_encode(const struct pkt_cfg *c, uint8_t out[PKT_CFG_BYTES]);
/* 0 and @c, or -1 and @c the defaults: too short, another magic or
 * version, a bad CRC, or a value out of range */
int pkt_cfg_decode(const uint8_t *in, int n, struct pkt_cfg *c);

#endif
