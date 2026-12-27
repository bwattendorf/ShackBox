/* JS8 for ShackBox (shackbox-modes, crates/js8 and
 * crates/shackbox-ffi/src/js8_if.rs): receive, the frames of a message to
 * send and their tones. Ported from JS8Core (MIT; crates/js8/LICENSE-js8core).
 *
 * JS8: 79 8-FSK symbols (three 7-symbol Costas blocks, 58 data), LDPC
 * (174,87) with CRC-12, in slots: 0 Normal 15 s, 1 Fast 10 s, 2 Turbo 6 s,
 * 3 Slow 30 s, 4 Ultra 4 s. Turbo and Ultra follow JS8Core's test tool
 * only (its library dropped them): they decode our own frames but have
 * not been checked against another station.
 *
 * Receive: the receiver lives in memory the caller lends (sbx_js8_size:
 * about 0.3 to 1.6 MB for 100..3100 Hz, by submode and whether the
 * slot's audio is kept for a second and third pass). At each slot's start
 * sbx_js8_start(), push 12 kHz signed 16-bit mono audio, then after the
 * slot sbx_js8_finish() from a low-priority task and read the decodes.
 * Frames of one message (same frequency within 10 Hz) are joined; the
 * frame that ends one has complete = 1 and sbx_js8_message gives it.
 * JSC text needs the dictionary file (JS8JSC.BIN from tools/js8jsc), read
 * through sbx_js8_set_dict's callback a block at a time. Decodes our own
 * synthetic audio on a PC; NOT tried on a radio or on real off-air audio;
 * on the radio the card app JS8.BIN (firmware/src/apps/js8) feeds it.
 *
 * Transmit: frames and tones only, nothing here keys a radio; anything
 * that keys must go through the transmit switch, the power cap and the
 * watchdog. Integers and pointers only; one task. */
#ifndef SHACKBOX_JS8_H
#define SHACKBOX_JS8_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SBX_JS8_NORMAL 0
#define SBX_JS8_FAST   1
#define SBX_JS8_TURBO  2
#define SBX_JS8_SLOW   3
#define SBX_JS8_ULTRA  4

#define SBX_JS8_SYMBOLS 79
#define SBX_JS8_MAX_DECODES 24
#define SBX_JS8_TEXT 100

#define SBX_JS8_FIRST 1        /* frame types */
#define SBX_JS8_LAST  2
#define SBX_JS8_FASTDATA 4

#define SBX_JS8_FORCE_ID   1   /* sbx_js8_frames flags */
#define SBX_JS8_FORCE_DATA 2

struct sbx_js8_decode {
    char     frame[13];         /* the twelve frame characters, NUL */
    uint8_t  kind;              /* SBX_JS8_FIRST | LAST | FASTDATA */
    uint8_t  message;           /* 0 heartbeat/CQ, 1 compound, 2 directed, 3 text,
                                   4 JSC text without the dictionary, 255 unreadable */
    uint8_t  complete;          /* 1: sbx_js8_message(i) has the whole message */
    char     text[SBX_JS8_TEXT];/* this frame as text, NUL */
    int32_t  freq_dhz;          /* tone 0, audio Hz * 10 */
    int16_t  snr_db;            /* in 2500 Hz (estimate) */
    int16_t  dt_cs;             /* start vs nominal, hundredths of a second */
};

/* Read len bytes at offset of the dictionary file into buf: 0, else fail. */
typedef int (*sbx_js8_read_fn)(void *ctx, uint32_t offset, uint8_t *buf, uint32_t len);

uint32_t sbx_js8_size(int submode, int lo_hz, int hi_hz, int keep_audio);  /* 0: bad */
int      sbx_js8_init(void *mem, uint32_t len, int submode, int lo_hz, int hi_hz,
                      int keep_audio);           /* 0, -1 NULL, -2 small, -3 bad */
void     sbx_js8_done(void *mem);
int      sbx_js8_set_dict(void *mem, sbx_js8_read_fn read, void *ctx);  /* 0, -1 not one, -9 */
int      sbx_js8_start(void *mem, uint32_t utc_s);   /* slot start; 0 or -9 */
void     sbx_js8_push(void *mem, const int16_t *samples, uint32_t n);
uint32_t sbx_js8_ms(void *mem);                       /* audio taken this slot */
int      sbx_js8_finish(void *mem, int passes);      /* frames (1..3 passes), or -9 */
int      sbx_js8_decode(void *mem, int i, struct sbx_js8_decode *out);  /* 0 or -1 */
int      sbx_js8_message(void *mem, int i, char *buf, uint32_t len);   /* length or -1 */

/* Frames to send (13 bytes each: 12 characters and a NUL) and their types;
 * read NULL: no dictionary (only Normal sends text then). Count, or -1:
 * also when any read failed, so that no frame is made from a part of it. */
int      sbx_js8_frames(const char *mycall, const char *grid, const char *to,
                        const char *text, int submode, int flags,
                        sbx_js8_read_fn read, void *ctx,
                        char *frames, uint8_t *types, int max);
int      sbx_js8_tones(int submode, const char *frame, int kind,
                       uint8_t out[SBX_JS8_SYMBOLS]);  /* 0..7; 0 or -1 */
int      sbx_js8_slot_seconds(int submode);
int      sbx_js8_start_ms(int submode);
int      sbx_js8_symbol_samples(int submode);

/* Store-and-forward inbox and one-hop relay (crates/js8 inbox.rs). The
 * notes live in memory the caller lends (sbx_js8_inbox_bytes), like the
 * receiver, and serialise to one card file (sbx_js8_inbox_save/_load).
 * sbx_js8_inbox_handle reads a completed message (sbx_js8_message's joined
 * text): it stores a MSG / MSG TO: note, reports a QUERY MSGS, or hands
 * back the text of a `>` relay. Nothing here keys a radio: a relay or a
 * delivery (sbx_js8_inbox_deliver) is text the operator's own send takes.
 * Relaying is a firmware switch, off by default; delivery and relay still
 * go through the transmit path that already exists. */
#define SBX_JS8_INBOX_CALL  17   /* a callsign field, with its NUL */
#define SBX_JS8_INBOX_BODY  97   /* a note's body, with its NUL */
#define SBX_JS8_INBOX_IGNORE 0   /* sbx_js8_inbox_handle's kinds */
#define SBX_JS8_INBOX_STORED 1
#define SBX_JS8_INBOX_QUERY  2
#define SBX_JS8_INBOX_RELAY  3

struct sbx_js8_note {
    char     to[SBX_JS8_INBOX_CALL];    /* the station it is for, NUL */
    char     from[SBX_JS8_INBOX_CALL];  /* who left it, NUL */
    char     body[SBX_JS8_INBOX_BODY];  /* the note, NUL */
    uint32_t utc_s;                     /* when stored (0 if the clock was unknown) */
    uint8_t  flags;                     /* bit 0: delivered */
};

struct sbx_js8_action {
    int32_t  kind;                      /* SBX_JS8_INBOX_IGNORE .. RELAY */
    int32_t  index;                     /* the stored note (STORED), else -1 */
    char     call[SBX_JS8_INBOX_CALL];  /* the station that asked (QUERY), NUL */
    char     text[SBX_JS8_INBOX_BODY];  /* the text to relay (RELAY), NUL */
};

uint32_t sbx_js8_inbox_bytes(void);                 /* lend this many for the inbox */
int      sbx_js8_inbox_init(void *mem, uint32_t len);   /* 0, -1 NULL, -2 small */
void     sbx_js8_inbox_done(void *mem);
/* read a completed message as mycall at utc now_s; the kind (also in *out) */
int      sbx_js8_inbox_handle(void *mem, const char *my_call, const char *text,
                              uint32_t now_s, struct sbx_js8_action *out);
int      sbx_js8_inbox_count(void *mem);                /* notes held, or -9 */
int      sbx_js8_inbox_get(void *mem, int i, struct sbx_js8_note *out);  /* 0, -1, -9 */
/* the text to deliver note i ("<to> MSG <body>"): its length, or -1 / -9 */
int      sbx_js8_inbox_deliver(void *mem, int i, char *buf, uint32_t len);
void     sbx_js8_inbox_mark(void *mem, int i);          /* note i delivered */
void     sbx_js8_inbox_remove(void *mem, int i);
void     sbx_js8_inbox_clear(void *mem);
uint32_t sbx_js8_inbox_save_len(void *mem);             /* bytes save needs now */
uint32_t sbx_js8_inbox_save(void *mem, uint8_t *buf, uint32_t len);  /* length, or 0 */
int      sbx_js8_inbox_load(void *mem, const uint8_t *buf, uint32_t len);  /* 1 sound, else 0 */

#ifdef __cplusplus
}
#endif
#endif
