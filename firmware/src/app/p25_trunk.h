/* P25 Phase 1 trunk following for the scanner (p25_trunk.c), RECEIVE ONLY.
 *
 * Parks on a control channel and reads its trunking messages (TSBKs)
 * through the P25 trunk follower in shackbox-modes (sbx_p25t_*,
 * include/shackbox_p25t.h, crate p25trunk): when a group voice grant
 * names a talkgroup the operator wants (allowed, not denied; unlisted
 * only when asked), the follower turns the grant's channel number into a
 * frequency with the control channel's identifier-update (IDEN_UP)
 * blocks, this module tunes the radio there for the call, and returns to
 * the control channel when the call ends or times out. One receiver, so
 * while on a call no other grants are seen.
 *
 * Nothing here keys or transmits, and no transmit setting is touched: it
 * only says where to tune (p25_trunk_tune, a radio_request wrapper).
 * Encrypted calls (the grant's protected bit, or a voice algorithm ID
 * the voice decoder reports as other than clear) are shown and skipped,
 * never decoded. EVERY tune goes through radio_can_tune: a frequency the
 * receiver cannot reach (outside the 800 MHz option's 851.0-861.494 MHz
 * window, and always the US cellular blocks 824-849 / 869-894 MHz,
 * 47 CFR 15.121) is skipped and counted, never tuned. The follower is
 * also given the radio's receive ranges (p25_trunk_rx_range), so it
 * refuses an out-of-range grant itself; radio_can_tune is the final gate.
 *
 * The config comes from the operator's own card file (TRUNK.CSV, read a
 * piece at a time with p25t_rd_*): control-channel frequencies and a
 * talkgroup allow/deny list, plus an optional NAC and timers. No
 * frequencies or talkgroups are shipped. A line:
 *
 *   # a comment; a header line (first field CC/TG/NAC/SET/UNLISTED) is
 *   # parsed, anything else is skipped and counted
 *   CC,851.012500            a control channel (MHz, or Hz without a '.')
 *   TG,1001                  follow talkgroup 1001 (priority 0)
 *   TG,1001,5                ... with priority 5 (higher wins when two
 *                                calls are granted at once)
 *   TG,1002,DENY             never follow talkgroup 1002 (also LOCKOUT/NO)
 *   NAC,293                  only this NAC (hex, 000..FFF; 0x293 too)
 *   UNLISTED,ON              follow talkgroups not in the list as well
 *   SET,HANG_MS,2000         timers (HANG_MS, VOICE_MS, CC_LOST_MS,
 *                            DWELL_MS), each within a range
 *   NAME,1001,Fire Dispatch  a talk group's name (the P25 TRUNK card app
 *                            shows it; the engine skips the line)
 *
 * A bad line is skipped and counted (the first few kept with their line
 * and reason). A control channel in a blocked band or outside the
 * receive ranges is refused by can_tune and counted, never added.
 *
 * This module is the trunk-follow engine. Wiring it into the SCAN page
 * (the UI, a TRUNK.CSV on the card through sd_paths, the radio task's
 * discriminator feed and poll) is left for the radio build; see
 * firmware/docs/SCANNER.md. */
#ifndef P25_TRUNK_H
#define P25_TRUNK_H

#include <stdint.h>

#define P25T_MAX_CC 8                   /* control channels kept */
#define P25T_MAX_TG 64                  /* talkgroups kept */
#define P25T_MAX_RX 6                   /* receive ranges kept */
#define P25T_LINE 120                   /* a file line's bytes kept; longer: skipped */
#define P25T_FIRST 3                    /* bad lines' reasons kept */

/* timer ranges (ms), checked when a SET line sets one */
#define P25T_HANG_MIN 200
#define P25T_HANG_MAX 10000
#define P25T_VOICE_MIN 300
#define P25T_VOICE_MAX 10000
#define P25T_CCLOST_MIN 1000
#define P25T_CCLOST_MAX 20000
#define P25T_DWELL_MIN 300
#define P25T_DWELL_MAX 10000

/* a talkgroup in the list */
struct p25t_tg {
    uint16_t tg;
    uint8_t priority;                   /* higher wins; ignored when deny */
    uint8_t deny;                       /* never follow */
};

/* why a line was skipped */
enum { P25T_W_OK, P25T_W_KEY, P25T_W_FREQ, P25T_W_RANGE, P25T_W_CELL, P25T_W_TG,
       P25T_W_FULL, P25T_W_NAC, P25T_W_SET, P25T_W_LONG, P25T_W_N };

struct p25t_bad {
    int line, why;
};

/* the config read from the card */
struct p25t_conf {
    uint32_t cc[P25T_MAX_CC];
    int n_cc;
    struct p25t_tg tg[P25T_MAX_TG];
    int n_tg;
    uint16_t nac;                       /* 0 any */
    uint8_t unlisted;                   /* follow talkgroups not in the list */
    uint32_t hang_ms, voice_ms, cc_lost_ms, dwell_ms;   /* 0: the follower's default */
    int rows;                           /* lines that named something (good or bad) */
    int bad;                            /* of them skipped */
    int n_first;
    struct p25t_bad first[P25T_FIRST];
};

/* @c emptied */
void p25t_conf_clear(struct p25t_conf *c);
/* a mode keyword's value a scanner trunk file takes; the parsers below
 * are also used by the file reader */
int p25t_parse_hz(const char *s, uint32_t *hz);     /* MHz or Hz: 1, or 0 */
int p25t_parse_nac(const char *s, uint16_t *nac);   /* 000..FFF hex: 1, or 0 */
const char *p25t_why_name(int why);                 /* "frequency", "talkgroup" ... */

/* the streaming reader of TRUNK.CSV, fed as the bytes come off the card */
struct p25t_rd {
    struct p25t_conf *c;
    int (*can_tune)(uint32_t hz);       /* 1 for a frequency the receiver covers */
    int line;                           /* the line now, from 1 */
    int len, over;                      /* its bytes kept; it was longer than P25T_LINE */
    int bom;                            /* bytes of a UTF-8 BOM matched (only at the start) */
    char buf[P25T_LINE + 1];
};

/* @c emptied, then ready for the file; @can_tune refuses a control
 * channel the receiver cannot reach (0 accepts all) */
void p25t_rd_init(struct p25t_rd *rd, struct p25t_conf *c, int (*can_tune)(uint32_t hz));
void p25t_rd_feed(struct p25t_rd *rd, const char *p, int n);
void p25t_rd_end(struct p25t_rd *rd);               /* the last line without a line end */

/* ---- the follower driver ---- */

struct p25_trunk {
    int (*can_tune)(uint32_t hz);       /* radio_can_tune (the final gate) */
    void (*tune)(uint32_t hz, int mode);/* radio_request wrapper; 0: only record */
    int tune_mode;                      /* the receive mode passed to tune(), set by
                                         * setup: RADIO_P25 in the scanner, the kit's
                                         * 12.5 kHz discriminator path in the card app.
                                         * The engine names no mode of its own, so it
                                         * stays portable (docs/APP_PLATFORM.md) */
    uint8_t running;
    uint32_t tuned;                     /* tunes acted on */
    uint32_t refused;                   /* tunes radio_can_tune refused */
    uint32_t voice_tunes, control_tunes;
    uint32_t last_tune_hz;              /* the last tune acted on */
    int last_tune_kind;                 /* 0 none, 1 control, 2 voice */
};

/* set up the follower from @c; @can_tune is radio_can_tune, @tune a
 * radio_request wrapper (0 in tests to only record), @tune_mode the
 * receive mode @tune is called with (RADIO_P25 for the scanner, the kit's
 * 12.5 kHz discriminator path, KIT_DISC_12K5, for the card app). Calls
 * sbx_p25t_init, installs the control channels, talkgroups, NAC and
 * timers. The radio's receive ranges are given to the follower with
 * p25_trunk_rx_range before this (or none: the follower then only refuses
 * the blocked bands). */
void p25_trunk_setup(struct p25_trunk *t, const struct p25t_conf *c,
                     int (*can_tune)(uint32_t hz), void (*tune)(uint32_t hz, int mode), int tune_mode);
/* clear the follower's receive ranges (call before adding) */
void p25_trunk_rx_range_clear(void);
/* add one receive range the radio's tuner reaches (Hz, inclusive) */
int p25_trunk_rx_range(uint32_t lo_hz, uint32_t hi_hz);
void p25_trunk_start(struct p25_trunk *t, uint32_t now_ms);
void p25_trunk_stop(struct p25_trunk *t);
/* feed discriminator samples (24 kHz, 5 units a Hz) from the tuned
 * frequency; returns frames decoded */
int p25_trunk_feed(struct p25_trunk *t, const int16_t *disc, int n, uint32_t now_ms);
/* the voice decoder's algorithm ID and key ID (anything but clear leaves
 * the call); call while following a voice channel */
void p25_trunk_voice_algid(struct p25_trunk *t, int algid, int kid, uint32_t now_ms);
/* run the timers and act on a tuning request: 1 if the radio was tuned
 * (last_tune_* set), 0 if nothing to do or the request was refused by
 * radio_can_tune (refused counted). Call every 10..50 ms. */
int p25_trunk_poll(struct p25_trunk *t, uint32_t now_ms);

#endif
