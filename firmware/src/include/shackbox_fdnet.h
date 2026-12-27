/* Field Day networked logging for ShackBox (shackbox-modes, crates/fdnet
 * and crates/shackbox-ffi/src/fdnet_if.rs).
 *
 * Every station in the tent keeps the same log, dupe list and score. Each
 * station is a node (1..255, set by the operators). Logging a contact or
 * striking one out gives a message to broadcast (UDP over Wi-Fi); every
 * few seconds broadcast sbx_fdnet_status; pass every message heard to
 * sbx_fdnet_receive, which may answer through the send callback. Messages
 * may be lost, repeated or reordered: missing entries are asked for again
 * from the STATUS messages. ARRL Field Day rules: a station once per band
 * per mode (phone, CW, digital); phone 1 point, CW and digital 2 (power
 * multiplier and bonuses: contest crate). Up to 1024 entries (about 42 kB)
 * and 16 nodes. Tested on the PC only (simulated lossy networks of up to
 * four nodes); no Wi-Fi code here. The log can live in the caller's memory
 * instead of this library's static: see sbx_fdnet_work_* at the end.
 * Integers and pointers only; one task. */
#ifndef SHACKBOX_FDNET_H
#define SHACKBOX_FDNET_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SBX_FDNET_MSG_MAX 88
#define SBX_FDNET_CW      0
#define SBX_FDNET_PHONE   1
#define SBX_FDNET_DIGITAL 2

struct sbx_fdnet_tally {
    uint32_t contacts, dupes, voided, points;   /* points before multiplier */
    uint32_t cw, phone, digital;                /* counting contacts */
    uint32_t entries, refused;                  /* held; lost to a full log */
};

struct sbx_fdnet_entry {
    int32_t node;
    uint32_t seq;
    int32_t kind;          /* 0 contact, 1 void */
    int32_t state;         /* contact: 1 counts, 0 dupe, -1 struck out */
    uint32_t time, khz;
    int32_t mode;
    char call[13], class_[5], section[5];
    int32_t void_node;     /* void: the entry struck out */
    uint32_t void_seq;
};

typedef void (*sbx_fdnet_send_fn)(void *ctx, const uint8_t *msg, int len);

int  sbx_fdnet_init(int node);   /* 0, or -2 */
/* Message length, or -1 full, -2 invalid, -4 out too small. */
int  sbx_fdnet_log(uint32_t time, uint32_t khz, int mode, const char *call, const char *class_,
                const char *section, uint8_t *out, int cap);
int  sbx_fdnet_void(int node, uint32_t seq, uint8_t *out, int cap);
int  sbx_fdnet_status(uint8_t *out, int cap);
void sbx_fdnet_receive(const uint8_t *msg, int len, sbx_fdnet_send_fn send, void *ctx);
int  sbx_fdnet_is_dupe(uint32_t khz, int mode, const char *call);   /* 1, 0, -2 */
void sbx_fdnet_tally(struct sbx_fdnet_tally *out);
int  sbx_fdnet_entry(int i, struct sbx_fdnet_entry *out);   /* 1 filled, 0 none */
/* After a restart: this node's entries are numbered on, never from 1 again
 * (the others hold those numbers and would drop the new ones). The number
 * goes above the highest of this node's own entries that a STATUS or ENTRY
 * from the others shows, or that the caller gives: keep sbx_fdnet_last_own()
 * on the card after each contact, and after sbx_fdnet_init give it to
 * sbx_fdnet_resume (never lowers the number). A contact logged before the
 * older entries come back counts at once and reaches the others once they
 * hold the older ones (so restore only a number the others hold, or whose
 * entries the card restores too). */
void     sbx_fdnet_resume(uint32_t last);
uint32_t sbx_fdnet_last_own(void);   /* highest own number in use, 0 none */

/* The Field Day web page's JSON feed (docs/cloud/fd-web.md; the page is
 * web/fieldday.html): the score board from this node's log (score with
 * the power multiplier and bonuses, each station, contacts by band and
 * mode, bonus claims) and the dupe sheet a page at a time: the calls from
 * entry `from` on (0 first, then the feed's worked.next until it has
 * none). Writes `out` (not NUL-terminated) and returns the length; 0 if
 * cap is too small for the board and an empty call list (the board is at
 * most SBX_FDNET_FEED_HEAD_MAX bytes; HEAD_MAX + CALL_MAX always carries
 * at least one call); -2 transmitters not 1..99 or class letter not
 * 'A'..'F'; -4 in or out NULL. Bonus claims: kind and count as
 * sbx_fd_bonus (shackbox_contest.h), the last of a kind counts, unknown
 * kinds left out. Heard: when a message from each node last arrived (keep
 * them from sbx_fdnet_sender on each message received), the last of a node
 * counts, at most 16 nodes. Arrays may be NULL (n ignored); strings NULL
 * or "" are left out, as is text that is not letters, digits and '/'.
 * About n^2 comparisons for n entries (as sbx_fdnet_tally), twice. */
#define SBX_FDNET_FEED_HEAD_MAX 8192
#define SBX_FDNET_FEED_CALL_MAX 611
struct sbx_fdnet_bonus { int32_t kind; uint32_t count; };
struct sbx_fdnet_heard { int32_t node; uint32_t utc; };
struct sbx_fdnet_feed_in {
    uint32_t utc;                 /* now, seconds since 1970 */
    const char *call;             /* this station's call */
    int32_t transmitters;         /* 1..99 */
    int32_t class_letter;         /* 'A'..'F' */
    const char *section;          /* ARRL/RAC section or DX */
    uint32_t max_mw;              /* highest output power used */
    int32_t natural;              /* 1: neither mains nor a generator */
    const struct sbx_fdnet_bonus *bonus;
    int32_t n_bonus;
    const struct sbx_fdnet_heard *heard;
    int32_t n_heard;
};
int sbx_fdnet_feed_json(const struct sbx_fdnet_feed_in *in, uint32_t from, uint8_t *out, int cap);
/* The log for download (GET /fieldday/log.json?from=N, see
 * docs/FIELDDAY_ENDPOINTS.md; the page builds the Cabrillo and ADIF files):
 * club, claimed total (first page only), entries held, and each live
 * contact (struck-out ones left out, dupes marked 0) from entry `from` on
 * (0 first, then the answer's next until it has none), never half a
 * contact. Same `in` as the feed (heard not used), same answers: the
 * length, 0 if cap is too small for the head and one contact
 * (SBX_FDNET_LOG_HEAD_MAX + SBX_FDNET_LOG_QSO_MAX + 20 always is), -2, -4.
 * The first page costs about n^2 / 2 comparisons (the total), each page
 * about n per contact (the dupe check). */
#define SBX_FDNET_LOG_HEAD_MAX 320
#define SBX_FDNET_LOG_QSO_MAX 75
int sbx_fdnet_log_json(const struct sbx_fdnet_feed_in *in, uint32_t from, uint8_t *out, int cap);
/* The sender node of a good message (1..255), -1 if it is not one. */
int sbx_fdnet_sender(const uint8_t *msg, int len);

/* The log in memory the caller gives (from its heap while the Field Day
 * page is open, say) instead of this library's static (about 42 kB): a
 * program that uses only these links none of the static state. Each *_in
 * is the function of the same name on the area's log (same limits).
 *   size: bytes init needs (about 42 kB on the ARM).
 *   init: make a log in mem (len bytes, any alignment) as the static one
 *     starts: empty, node 1 (then sbx_fdnet_init_in sets the node);
 *     0, -1 mem is NULL, -2 len under size().
 *   done: mark the area unused before freeing it (the log in it is gone).
 * With a work not made by init (or after done): the int functions return
 * SBX_FDNET_BAD_WORK, except sbx_fdnet_entry_in, which returns 0 (no
 * entry, so a loop over the entries ends); sbx_fdnet_last_own_in returns
 * 0; the void ones do nothing. */
#define SBX_FDNET_BAD_WORK (-9)
uint32_t sbx_fdnet_work_size(void);
int  sbx_fdnet_work_init(void *mem, uint32_t len);
void sbx_fdnet_work_done(void *work);
int  sbx_fdnet_init_in(void *work, int node);
int  sbx_fdnet_log_in(void *work, uint32_t time, uint32_t khz, int mode, const char *call, const char *class_,
                   const char *section, uint8_t *out, int cap);
int  sbx_fdnet_void_in(void *work, int node, uint32_t seq, uint8_t *out, int cap);
int  sbx_fdnet_status_in(void *work, uint8_t *out, int cap);
void sbx_fdnet_receive_in(void *work, const uint8_t *msg, int len, sbx_fdnet_send_fn send, void *ctx);
int  sbx_fdnet_is_dupe_in(void *work, uint32_t khz, int mode, const char *call);
void sbx_fdnet_tally_in(void *work, struct sbx_fdnet_tally *out);
int  sbx_fdnet_entry_in(void *work, int i, struct sbx_fdnet_entry *out);
void     sbx_fdnet_resume_in(void *work, uint32_t last);
uint32_t sbx_fdnet_last_own_in(void *work);   /* 0 for a bad work */
int  sbx_fdnet_feed_json_in(void *work, const struct sbx_fdnet_feed_in *in, uint32_t from, uint8_t *out, int cap);
int  sbx_fdnet_log_json_in(void *work, const struct sbx_fdnet_feed_in *in, uint32_t from, uint8_t *out, int cap);

#ifdef __cplusplus
}
#endif

#endif
