/* MarsChat receive for ShackBox (shackbox-modes, crates/marschat and
 * crates/shackbox-ffi/src/marschat_if.rs). MarsChat (M0NKA's mcHF) is a
 * slow text chat sent as an ordinary WSPR transmission with other contents
 * in its 50 bits; the WSPR receiver (shackbox_wsprrx.h) hands its frames
 * over: after sbx_wsprrx_finish, give each sbx_wsprrx_mc_frame to
 * sbx_marschat_heard with the slot's start, then call sbx_marschat_slot_end.
 * Messages are put together across slots, per station (a station is a
 * frequency and a half of the slots: frames carry no callsign).
 * Receive, and beacon frames to send (below). Not tested on a radio or
 * against an mcHF. One task; the
 * caller keeps the screen's reads apart from the decoder's writes.
 * Integers and pointers only. */
#ifndef SHACKBOX_MARSCHAT_H
#define SHACKBOX_MARSCHAT_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SBX_MARSCHAT_MESSAGES 16
#define SBX_MARSCHAT_STATIONS 8

/* sbx_marschat_msg.what */
#define SBX_MARSCHAT_TEXT      0
#define SBX_MARSCHAT_ENCRYPTED 1        /* not readable (and not allowed on amateur bands) */
#define SBX_MARSCHAT_CONTROL   2        /* a control frame, described ("PING 123") */
/* sbx_marschat_msg.flags */
#define SBX_MARSCHAT_DONE      1        /* its last fragment heard */
#define SBX_MARSCHAT_CYRILLIC  2        /* the sender asked for Cyrillic letters */
#define SBX_MARSCHAT_CUT       4        /* longer than the text kept */
/* sbx_marschat_station.flags */
#define SBX_MARSCHAT_ACTIVE    1        /* heard in the last 20 minutes */
#define SBX_MARSCHAT_CHAT      2        /* sends chat frames, not only beacons */
#define SBX_MARSCHAT_REPORT    4        /* rep_* hold its last signal report */
#define SBX_MARSCHAT_ACKED     8        /* acked holds a sequence number */

struct sbx_marschat_msg {
    uint32_t id;            /* counts up from 1 */
    uint32_t first_s;       /* its first and newest frames' slots, UTC s of the day */
    uint32_t last_s;
    int32_t  freq_dhz;      /* audio Hz * 10 of the lowest tone */
    int16_t  snr_db;        /* newest frame, in 2500 Hz */
    uint8_t  station;       /* the station's label */
    uint8_t  what;          /* SBX_MARSCHAT_TEXT ... */
    uint8_t  frames;        /* frames heard (repeats not counted) */
    uint8_t  lost;          /* frames lost inside it: each shown as "_____" */
    uint8_t  flags;         /* SBX_MARSCHAT_DONE ... */
    uint8_t  pad;
    char     text[100];     /* UTF-8, NUL-terminated. Punctuation and the
                               phrase table are not decoded yet: "{38}", "{P2}" */
};

struct sbx_marschat_station {
    uint8_t  label;         /* 1..255, in the order first heard */
    uint8_t  halves;        /* the slots it sends in: 1 even, 2 odd, 3 both */
    uint8_t  flags;         /* SBX_MARSCHAT_ACTIVE ... */
    uint8_t  acked;         /* the other side's frame it last acknowledged */
    int32_t  freq_dhz;
    uint32_t first_s;
    uint32_t last_s;
    uint32_t frames;        /* repeats included */
    int16_t  snr_db;
    int16_t  dt_ds;
    int8_t   rep_snr_db;    /* its last report of the other side: SNR, */
    uint8_t  rep_dt_qs;     /* time offset in quarter seconds, */
    int8_t   rep_drift;     /* drift (as sent less 32; unit unclear) */
    uint8_t  pad;
};

void     sbx_marschat_reset(void);
void     sbx_marschat_show_cyrillic(int on);    /* 1 (default) Cyrillic letters, 0 the Latin ones sent */
/* @bits: 7 bytes, the first bit sent the top of bits[0]: 1 MarsChat,
 * 2 a later version (dropped), 0 not MarsChat */
int      sbx_marschat_classify(const uint8_t *bits);
/* a frame heard in the slot starting @slot_s (UTC s of the day): the
 * station's label, or 0 not a version 1 frame (nothing kept) */
int      sbx_marschat_heard(const uint8_t *bits, int32_t freq_dhz, int16_t snr_db, int16_t dt_ds, uint32_t slot_s);
void     sbx_marschat_slot_end(uint32_t slot_s);
uint32_t sbx_marschat_changes(void);           /* goes up when anything shown changes */
int      sbx_marschat_count(void);
int      sbx_marschat_msg(int i, struct sbx_marschat_msg *out);          /* newest first: 0, or -1 */
int      sbx_marschat_station(int i, struct sbx_marschat_station *out);  /* place 0..7: 0, or -1 empty */

/* ---- beacon transmit: text (A-Z, 0-9, space; up to 40) to frames, one a
 * two-minute WSPR slot, each as WSPR's 162 channel symbols for the WSPR
 * transmitter (shackbox_wspr.h sbx_wspr_set_symbols, then its dv_mode
 * transmit side). Never encrypted. Frames carry no callsign: the station
 * keys its call in CW after them. Symbols only: nothing here keys; the
 * firmware's transmit check decides whether they go out. Not tried
 * against mcHF or on the air. */
int      sbx_marschat_beacon_start(const char *text, int seq);  /* frames, or -1 (none held) */
int      sbx_marschat_beacon_next(uint8_t out[162]);            /* 1 with the next frame's symbols, 0 done */
int      sbx_marschat_beacon_next_seq(void);                    /* where the next beacon starts; -1 none */

#ifdef __cplusplus
}
#endif
#endif
