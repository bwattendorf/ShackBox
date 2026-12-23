/* The packet BBS's automatic control (pkt_auto.c), apart from the tasks
 * so the host tests check it (Bruce, 2026-12-18; FCC 47 CFR 97.221).
 *
 * The BBS answers a station's connect by itself only while ALL of these
 * hold, checked again all through the connection (a connection under way
 * is ended, with a goodbye and DISC, when one stops holding):
 *   - AUTO is ON: the BBS page's switch, OFF at every start (never saved),
 *     turned ON only by a touch on the panel;
 *   - SET > Function > Transmit is ON;
 *   - the dial is inside tx_guard's 97.221 segments (tx_guard_auto_digital:
 *     6 m and up, FM, the band plans' keep-outs out);
 *   - its own limits, below; and the transmitter's: tx_guard's TXG_SRC_BBS
 *     rule (a key-down of PKT ask seconds, tries without a reply, key-ups an
 *     hour, the gap) and the automatic-transmit watchdog (no touch on the
 *     panel for SET > Function > Auto TX minutes, 1..60, 10 by default,
 *     saved: refused until one).
 * Its own limits: PKT_AUTO_PER_HOUR connections answered in an hour (from
 * the first), PKT_AUTO_REST_S between the end of one and the next,
 * PKT_AUTO_CONN_S for one connection, PKT_AUTO_IDLE_S without a frame
 * from the caller, PKT_AUTO_AIR_S keyed an hour (all of the BBS's
 * automatic transmissions, a rolling hour by the minute). A frame is at
 * most PKT_PACLEN bytes of text, PKT_WINDOW frames a transmission.
 *
 * Station identification (97.119(a): the call sign at the end of each
 * communication and at least every 10 minutes): every AX.25 frame the BBS
 * sends carries its call (My Call with the BBS's SSID) in the source
 * address, in ASCII (97.119(b)(3): the digital code of the emission), and
 * a connection lasts at most PKT_AUTO_CONN_S (10 minutes) and ends with a
 * DISC from that call, so no extra ID frame is needed (PKT_ID_S checks it).
 *
 * A connection the operator starts by hand (attended: the operator at the
 * radio is the control operator) is not held by these: only by tx_guard
 * (the band plan, Transmit ON, the BBS source's rule, the watchdog). */
#ifndef PKT_AUTO_H
#define PKT_AUTO_H

#include <stdint.h>
#include "pkt_cfg.h"

#define PKT_AUTO_PER_HOUR 4             /* connections answered an hour */
#define PKT_AUTO_REST_S   60            /* after one, before the next is answered */
#define PKT_AUTO_CONN_S   600           /* one connection at most */
#define PKT_AUTO_IDLE_S   120           /* nothing from the caller: goodbye */
#define PKT_AUTO_AIR_S    60            /* keyed seconds an hour */
#define PKT_PACLEN        128           /* bytes of text in a frame */
#define PKT_WINDOW        2             /* frames sent before an acknowledgement */
#define PKT_ID_S          600           /* the longest between IDs (97.119(a)) */

/* The defaults above; the operator may set each inside its range
 * (pkt_cfg.h: BBS\BBS.CFG, the SET view, "bbs set"). The struct's cfg
 * holds what is in force. */

/* why not; PKT_AUTO_BAND + a TXG_AUTO_* for the segments */
enum {
    PKT_AUTO_YES,
    PKT_AUTO_IS_OFF,                    /* AUTO OFF */
    PKT_AUTO_TX_OFF,                    /* Transmit OFF */
    PKT_AUTO_REST,                      /* resting after a connection */
    PKT_AUTO_HOUR_CONNS,                /* the connections for the hour used */
    PKT_AUTO_HOUR_AIR,                  /* the keyed seconds for the hour used */
    PKT_AUTO_TOO_LONG,                  /* the connection's time is up */
    PKT_AUTO_IDLE,                      /* the caller quiet too long */
    PKT_AUTO_BAND                       /* + TXG_AUTO_*: the dial */
};

struct pkt_auto {
    uint8_t on;
    uint8_t n_conn;
    struct pkt_cfg cfg;                 /* the limits in force (pkt_cfg_defaults at init) */
    uint32_t conn_at[PKT_CFG_CONNS_MAX];    /* uptime s of the hour's answered connections */
    uint32_t rest_until;                /* uptime s; 0 none */
    uint32_t start_s, heard_s;          /* the connection: began, its last frame heard */
    uint32_t air_min[60];               /* keyed ms in each minute of the last hour */
    uint32_t air_stamp[60];             /* the minute (uptime s / 60) + 1 each holds; 0 none */
};

void pkt_auto_init(struct pkt_auto *a);     /* every start: AUTO OFF, the default limits */
/* the limits from now on (the counts stay): 0, or -1 a value out of its
 * range, nothing changed */
int pkt_auto_config(struct pkt_auto *a, const struct pkt_cfg *c);
void pkt_auto_set(struct pkt_auto *a, int on);
int pkt_auto_on(const struct pkt_auto *a);
/* A connect heard at @now_s (uptime s), the dial @hz in @mode,
 * @tx_on SET > Function > Transmit: PKT_AUTO_YES to answer, or why not */
int pkt_auto_may_answer(struct pkt_auto *a, uint32_t now_s, uint32_t hz, int mode, int tx_on);
void pkt_auto_connected(struct pkt_auto *a, uint32_t now_s);   /* answered: counted */
void pkt_auto_heard(struct pkt_auto *a, uint32_t now_s);       /* a frame from the caller */
/* during the connection: PKT_AUTO_YES to go on, or why it ends now */
int pkt_auto_check(struct pkt_auto *a, uint32_t now_s, uint32_t hz, int mode, int tx_on);
void pkt_auto_ended(struct pkt_auto *a, uint32_t now_s);       /* the rest starts */
/* keyed time: @ms keyed ending at @now_s; and what the last hour holds */
void pkt_auto_air(struct pkt_auto *a, uint32_t now_s, uint32_t ms);
uint32_t pkt_auto_air_ms(const struct pkt_auto *a, uint32_t now_s);
int pkt_auto_may_key(const struct pkt_auto *a, uint32_t now_s);   /* 1: the hour's air left */
const char *pkt_auto_text(int why);     /* "AUTO is OFF", ...; "?" unknown */

#endif
