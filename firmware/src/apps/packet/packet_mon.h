/* PACKET's monitor model (packet_mon.c): the frames the decoders hand over
 * (packet_rx.c, from shackbox-modes' shackbox_pktmon.h at 1200 baud and
 * shackbox_g3ruh.h at 9600) kept in a ring for the MON view, and the
 * connected-mode links seen on the air grouped into sessions for the LINKS
 * view. Pure logic, no radio and no LVGL, so tests/test_packet_mon.c checks
 * it on the PC.
 *
 * Receive only: nothing here keys or transmits. */
#ifndef PACKET_MON_H
#define PACKET_MON_H

#include <stdint.h>

#define PKT_TEXT  120           /* a monitor line's display width (cut to fit) */
#define PKT_LINES 64            /* frames kept in the ring */
#define PKT_SESS  8             /* links tracked at once */
#define PKT_CALL  10            /* "N0CALL-15" and a NUL */
#define PKT_SESS_IDLE_MS 600000u /* a link dropped from the list after 10 min idle */

/* kind: how the frame was carried (the MON view's tag) */
enum { PKT_K_AX25 = 1, PKT_K_FX25, PKT_K_IL2P, PKT_K_9600 };

/* ftype mirrors shackbox_pktmon.h's SBX_PKTMON_FT_* (the AX.25 frame type).
 * G3RUH frames, which come as TNC2 text with no type, use PKT_FT_NONE. */
enum {
    PKT_FT_I = 0,
    PKT_FT_RR,
    PKT_FT_RNR,
    PKT_FT_REJ,
    PKT_FT_SREJ,
    PKT_FT_SABM,
    PKT_FT_SABME,
    PKT_FT_DISC,
    PKT_FT_DM,
    PKT_FT_UA,
    PKT_FT_FRMR,
    PKT_FT_UI,
    PKT_FT_XID,
    PKT_FT_TEST,
    PKT_FT_U,
    PKT_FT_NONE = 255
};

/* a link's state, from the control frames seen between two stations */
enum { PKT_S_NONE = 0, PKT_S_LINKING, PKT_S_UP, PKT_S_CLOSING, PKT_S_DOWN };

struct pkt_line {
    uint8_t kind;           /* PKT_K_* */
    uint8_t ftype;          /* PKT_FT_* */
    uint16_t corrected;     /* bytes repaired (FX.25, IL2P) */
    char text[PKT_TEXT];    /* TNC2, NUL-ended */
};

struct pkt_sess {
    uint8_t used;
    uint8_t state;          /* PKT_S_* */
    uint16_t frames;        /* frames seen on this link */
    uint32_t last_ms;       /* when last heard */
    char a[PKT_CALL];       /* the station that sent the first connect */
    char b[PKT_CALL];       /* the other end */
};

struct pkt_mon {
    struct pkt_line line[PKT_LINES];
    int n;                  /* frames kept (<= PKT_LINES) */
    int head;               /* ring index of the oldest */
    uint32_t total;         /* frames ever added */
    uint32_t seq;           /* bumped on any change (the UI redraws) */
    struct pkt_sess sess[PKT_SESS];
    char filter[PKT_CALL];  /* upper-case; "" shows every frame */
};

void pkt_mon_clear(struct pkt_mon *m);

/* Add one decoded frame. @tnc2 is "SRC>DST,path:info"; its two ends are
 * parsed for the session tracker (unless @ftype is a UI frame, which is
 * unconnected). @now_ms is the task clock. */
void pkt_mon_add(struct pkt_mon *m, uint8_t kind, uint8_t ftype, uint16_t corrected,
                 const char *tnc2, uint32_t now_ms);

/* The MON list after the filter, newest first. */
int pkt_mon_count(const struct pkt_mon *m);
const struct pkt_line *pkt_mon_get(const struct pkt_mon *m, int i);

/* "" clears it; otherwise only frames whose TNC2 text contains @f (case
 * ignored) are shown. Kept at most PKT_CALL - 1 characters. */
void pkt_mon_set_filter(struct pkt_mon *m, const char *f);

/* The LINKS list (used sessions, most-recently-heard first). */
int pkt_mon_sess_count(const struct pkt_mon *m);
const struct pkt_sess *pkt_mon_sess_get(const struct pkt_mon *m, int i);

/* Drop sessions idle longer than PKT_SESS_IDLE_MS. */
void pkt_mon_age(struct pkt_mon *m, uint32_t now_ms);

/* Parse "SRC>DST,digi:..." into @src and @dst (each @cap bytes, NUL-ended).
 * 1 if both were found, else 0 (and @src/@dst are left empty). */
int pkt_tnc2_ends(const char *tnc2, char *src, char *dst, int cap);

#endif
