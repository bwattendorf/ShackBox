/* Call alert (call_alert.c): is a digital voice call heard for me, and is
 * the operator told of it now? Pure: no OS, no screen, no radio; host tested
 * (tests/test_call_alert.c). call_alert_ui.c shows and sounds what it says.
 *
 * What tells that a call is for me, by what each mode sends and our
 * decoders give (docs/CALL_ALERT.md):
 *   D-STAR  the header's UR is my call, alone or with a module letter
 *   DMR     a unit to unit voice call (FLCO 3) to my DMR ID; the standard's
 *           presence check before one (UU_V_Req, ETSI TS 102 361-2 7.1.2.2)
 *   P25     a unit to unit voice call (LCO 0x03) to my P25 ID
 *   NXDN    an individual VCALL to my NXDN ID
 *   YSF     the header's destination is my call (most radios send ALL)
 *   M17     the LSF's destination is my call
 * A group call, a call to all and a mode whose own ID is not set: never.
 *
 * Nothing here transmits, and nothing here answers a call. */
#ifndef CALL_ALERT_H
#define CALL_ALERT_H

#include <stdint.h>

/* settings.h call_alert: 0 (every older file, a reset) and any value that is
 * not one of these two is ON, sound and all */
#define CA_SAVED_OFF   0xA0
#define CA_SAVED_QUIET 0xA1             /* shown and listed, no beep */
enum ca_set { CA_SET_ON, CA_SET_QUIET, CA_SET_OFF };
enum ca_set ca_set_of(int saved);
uint8_t ca_set_next(int saved);         /* a touch on the row: ON, NO BEEP, OFF, ON */

#define CA_N        6                   /* the missed calls kept, newest first */
#define CA_CALL_MAX 10                  /* a caller's sign, characters */
#define CA_QUIET_MS (3u * 60000u)       /* a caller alerts again only this long after */
#define CA_BEEP_GAP_MS  10000u          /* any two beeps at least this far apart */
#define CA_BEEPS        5               /* and no more than this many ... */
#define CA_BEEPS_IN_MS  600000u         /* ... in this time, whoever calls */

struct ca_own {
    char call[2][16];                   /* the DV call, SET > My Station's; "" not set */
    uint32_t dmr, p25, nxdn;            /* 0 not set */
};

struct ca_call {
    uint8_t mode;                       /* CALL_DSTAR .. (call_rx.h) */
    uint8_t flags;                      /* CALL_GROUP .. */
    uint8_t have_ids;
    uint8_t net;                        /* it came over the hotspot's network */
    uint32_t src, dst;
    const char *from, *to;              /* the call signs sent; "" none (or not yet) */
    uint32_t id;                        /* the transmission's: the same for all that is heard of it */
};

/* 1: @c is addressed to @me, and not sent by me */
int ca_for_me(const struct ca_call *c, const struct ca_own *me);

struct ca_entry {
    uint32_t src;                       /* the caller's ID; 0: @from */
    uint32_t hz;
    uint32_t at_s;                      /* uptime when it called last, seconds */
    uint32_t last_ms, told_ms, id;      /* heard last, told last (the caller's clock), its transmission */
    int16_t minute;                     /* the local minute of the day then, -1 not known */
    uint8_t mode, flags;
    uint8_t times;                      /* transmissions, at most 255 */
    uint8_t seen;                       /* the operator has seen it */
    uint8_t talking;                    /* he transmitted after it: its next overs are no news */
    char from[CA_CALL_MAX + 1];
};

struct ca_state {
    struct ca_entry e[CA_N];
    int n;
    uint32_t beep_ms[CA_BEEPS];         /* the last beeps, a ring */
    uint32_t beeps;
    uint32_t seq;                       /* moves on with the list */
};

#define CA_TELL 1                       /* show it (it is s->e[0]) */
#define CA_BEEP 2                       /* and beep */

/* A call heard now: CA_TELL, CA_BEEP, or 0: not for me, heard already, or
 * its caller was told of a short time ago (it is counted in the list then).
 * Call it as often as wanted while a call goes on. @quiet: never CA_BEEP */
int ca_heard(struct ca_state *s, const struct ca_call *c, const struct ca_own *me, int quiet, uint32_t now_ms);

/* I transmitted, now: who called in the last minute is being answered */
void ca_i_sent(struct ca_state *s, uint32_t now_ms);
int ca_unseen(const struct ca_state *s);
void ca_seen(struct ca_state *s, int i);        /* entry @i; -1 all */
void ca_clear(struct ca_state *s);              /* the list alone: the beeps' count stays */

#endif
