/* APRS messages, acks, bulletins: ShackBox's message inbox and outbox
 * (Rust crates/aprs msg and msgbox, C glue crates/shackbox-ffi aprsmsg_if.rs).
 *
 * Nothing here transmits. The order the firmware uses, from the APRS task:
 *
 *   sbx_aprs_msg_init("W1BAW-9");                      once, and on a call change
 *   for each frame heard:  sbx_aprs_msg_rx_tnc2(tnc2, len, now_ms, &slot);
 *   about once a second:
 *     n = sbx_aprs_msg_tick(now_ms, info, sizeof info, &token);
 *     if (n > 0) {
 *         if (tx_guard allows an APRS message now && sbx_aprs_send_info(info, n) == 0)
 *             sbx_aprs_msg_sent(token, now_ms);       counts as a try
 *         else
 *             sbx_aprs_msg_refused(token, now_ms);    tried again in 15 s, not counted
 *     }
 *
 * The transmit guard (Transmit switch, power cap, SWR trip, watchdog) sits
 * between tick and send_info, in the firmware. A frame neither reported
 * sent nor refused stays due and comes back from the next tick.
 *
 * Times are a free-running millisecond clock (may wrap); call tick at least
 * once a day. Integers and pointers only (the library is hard-float,
 * Open705 soft-float). One task only, never from an interrupt.
 *
 * Retries: 30 s after the first send, then 60, 120, 240, 480 s, then every
 * 480 s; given up 480 s after the 7th send. Duplicates of a message are
 * shown once for an hour and acked again, acks at least 30 s apart.
 * Bulletins every 20 min, 12 times; announcements every 4 h, 12 times.
 * Messages go out in the reply-ack form {MM} / {MM}AA (APRS 1.1). */
#ifndef SHACKBOX_APRSMSG_H
#define SHACKBOX_APRSMSG_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SBX_APRS_MSG_INBOX  16
#define SBX_APRS_MSG_OUTBOX 8
#define SBX_APRS_MSG_BOARD  8
#define SBX_APRS_MSG_INFO_MAX 90   /* longest info field tick returns */

/* sbx_aprs_msg_rx results */
#define SBX_APRS_MSG_RX_IGNORED     0  /* not a message, bad source, our own echo */
#define SBX_APRS_MSG_RX_NOT_FOR_US  1
#define SBX_APRS_MSG_RX_NEW         2  /* slot = inbox slot; an ack is queued if numbered */
#define SBX_APRS_MSG_RX_DUPLICATE   3  /* not shown again; acked again */
#define SBX_APRS_MSG_RX_REFUSED     4  /* inbox full of unread: rej queued (numbered) */
#define SBX_APRS_MSG_RX_ACKED       5  /* slot = outbox slot */
#define SBX_APRS_MSG_RX_REJECTED    6  /* slot = outbox slot */
#define SBX_APRS_MSG_RX_STALE_ACK   7
#define SBX_APRS_MSG_RX_POST        8  /* slot = board slot (bulletin, announcement, NWS) */
#define SBX_APRS_MSG_RX_POST_REPEAT 9
#define SBX_APRS_MSG_RX_TELEMETRY   10 /* PARM/UNIT/EQNS/BITS: not for display */

/* sbx_aprs_msg_out.state */
#define SBX_APRS_MSG_OUT_QUEUED    0
#define SBX_APRS_MSG_OUT_WAITING   1
#define SBX_APRS_MSG_OUT_ACKED     2
#define SBX_APRS_MSG_OUT_REJECTED  3
#define SBX_APRS_MSG_OUT_GAVE_UP   4
#define SBX_APRS_MSG_OUT_CANCELLED 5
#define SBX_APRS_MSG_OUT_DONE      6   /* bulletin or announcement finished */

int  sbx_aprs_msg_init(const char *call);           /* empty boxes; 0 or -1 */
int  sbx_aprs_msg_set_call(const char *call);       /* keeps the boxes; 0 or -1 */
/* 0, or -1 (refused, unchanged) outside: first 30000..3600000, cap
 * first..3600000, tries 1..20, dedup >= the whole retry span and <= 24 h */
int  sbx_aprs_msg_set_timing(uint32_t retry_first_ms, uint32_t retry_cap_ms,
                             int max_tries, uint32_t dedup_ms, int reply_acks);
int  sbx_aprs_msg_set_next_number(int n);           /* 1..1295; 0 or -1 */
int  sbx_aprs_msg_last_number(void);                /* keep it on the card */

/* Queue; return the outbox slot, -1 bad input, -2 outbox full */
int  sbx_aprs_msg_send(const char *to, const char *text, uint32_t now_ms);
int  sbx_aprs_msg_bulletin(char line, const char *group, const char *text, uint32_t now_ms);
int  sbx_aprs_msg_announce(char letter, const char *text, uint32_t now_ms);
int  sbx_aprs_msg_cancel(int slot);                 /* stop retries; 0 or -1 */
int  sbx_aprs_msg_out_delete(int slot);

/* A packet heard; slot may be NULL. Returns SBX_APRS_MSG_RX_* */
int  sbx_aprs_msg_rx(const char *src, const uint8_t *info, int len, uint32_t now_ms, int *slot);
int  sbx_aprs_msg_rx_tnc2(const char *tnc2, int len, uint32_t now_ms, int *slot);

/* The next info field due: its length (not NUL-terminated), 0 none, -1 cap too small */
int  sbx_aprs_msg_tick(uint32_t now_ms, uint8_t *out, int cap, uint32_t *token);
int  sbx_aprs_msg_sent(uint32_t token, uint32_t now_ms);      /* 1, or 0 stale */
int  sbx_aprs_msg_refused(uint32_t token, uint32_t now_ms);   /* 1, or 0 stale */
int  sbx_aprs_msg_acks_pending(void);

typedef struct {
    char    to[10];       /* or "BLN3", "BLNQ" */
    char    text[68];
    char    id[6];        /* message number, "" for bulletins */
    uint8_t state;        /* SBX_APRS_MSG_OUT_* */
    uint8_t tries;
    uint8_t kind;         /* 0 message, 1 bulletin, 2 announcement */
} sbx_aprs_msg_out;
int  sbx_aprs_msg_out_get(int slot, sbx_aprs_msg_out *o);   /* 0 or -1 */

typedef struct {
    char     from[10];
    char     text[68];
    char     id[6];       /* "" when unnumbered */
    uint8_t  unread;
    uint8_t  group;       /* to ALL, QST or CQ */
    uint32_t at_ms;
} sbx_aprs_msg_in;
int  sbx_aprs_msg_in_count(void);
int  sbx_aprs_msg_unread(void);
int  sbx_aprs_msg_in_newest(int n);                 /* slot of the n-th newest, or -1 */
int  sbx_aprs_msg_in_get(int slot, sbx_aprs_msg_in *o);
int  sbx_aprs_msg_in_read(int slot);
int  sbx_aprs_msg_in_delete(int slot);

typedef struct {
    char     from[10];
    char     tag[10];     /* "BLN3", "BLN4WX", "BLNQ", "NWS-WARN" */
    char     text[68];
    uint8_t  kind;        /* 0 bulletin, 1 group bulletin, 2 announcement, 3 NWS */
    uint8_t  unread;
    uint32_t at_ms;
} sbx_aprs_msg_post;
int  sbx_aprs_msg_post_get(int slot, sbx_aprs_msg_post *o); /* slot 0..BOARD-1 */
int  sbx_aprs_msg_post_read(int slot);
int  sbx_aprs_msg_post_delete(int slot);

/* Conversation threads: direct messages (to or from one station) grouped
 * by correspondent. Bulletins, announcements and ALL/QST/CQ group
 * messages are never in a thread. Correspondents come newest-activity
 * first (0 = most recent); a thread's items come oldest first. */
typedef struct {
    char     text[68];
    char     id[6];       /* message number, "" when unnumbered */
    uint8_t  outgoing;    /* 1 ours, 0 theirs */
    uint8_t  unread;      /* incoming only */
    uint8_t  state;       /* outgoing: SBX_APRS_MSG_OUT_*; incoming: 0xFF */
    uint8_t  tries;       /* outgoing: sends so far; incoming: 0 */
    uint16_t slot;        /* inbox slot (incoming) or outbox slot (outgoing) */
    uint32_t at_ms;       /* arrival time (incoming); 0 outgoing */
} sbx_aprs_msg_thread;
int  sbx_aprs_msg_thread_count(void);
int  sbx_aprs_msg_thread_call(int n, char *buf, int cap); /* n-th correspondent, 0 or -1 */
int  sbx_aprs_msg_thread_len(const char *who);            /* messages, or -1 */
int  sbx_aprs_msg_thread_unread(const char *who);         /* unread incoming, or -1 */
int  sbx_aprs_msg_thread_get(const char *who, int i, sbx_aprs_msg_thread *o);
int  sbx_aprs_msg_thread_mark_read(const char *who);      /* count changed, or -1 */

#ifdef __cplusplus
}
#endif
#endif
