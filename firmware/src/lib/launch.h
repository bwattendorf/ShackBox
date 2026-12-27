/* The launch block (launch.c; docs/APP_PLATFORM.md "Launch block"): what
 * ShackBox (APP.BIN) tells a card app it starts (IN), and what the app
 * hands back when it ends (OUT), beside the hand-over (handover.h), which
 * keeps its own role (the frequency, mode and page to come back to, the
 * app's name, the UTC, and the transmit carry of 2026-12-23, #109).
 * No record can turn Transmit ON, raise a power or key the radio, on
 * either side; one can only refuse: LT_CP, the code plug channel the radio
 * is on, which a key-up in the app is held to as in ShackBox. What the
 * settings file already carries (the call, the language, the units, the
 * theme) is not in it either: an app reads them there (settings_get),
 * and saves its own page's settings there (docs/APP_PLATFORM.md).
 *
 * Where: 4 KB at board.h RAM_LAUNCH (0x209E8000), RAM no program links
 * and BOOT.BIN leaves alone (tools/stage_mem.py checks every build; the
 * console's "load" refuses it). IN is its first LAUNCH_IN_SIZE bytes,
 * written by APP.BIN just after the hand-over and only read by the app;
 * OUT is the rest, cleared by the app's kit at its start and written by
 * the app. APP.BIN takes both at its start after the app (and wipes the
 * block), so each is used once. A power-off loses it.
 * The block's last LAUNCH_KEPT_SIZE bytes are neither's: launch_kept_get.
 *
 * Each half: a 16-byte header, then records.
 *   header   u32 magic ("SBXI" IN, "SBXO" OUT), u16 version (LAUNCH_VERSION;
 *            any version >= 1 is read: the records say the rest), u16 used
 *            (the records' bytes), u32 seq (launch_seq of the hand-over it
 *            belongs to: a block left from another start is stale), u32
 *            CRC-32 of the records
 *   record   u8 tag, u8 len, len bytes. An unknown tag is skipped by its
 *            length, so an old app reads a new APP.BIN's block and a new
 *            app an old one's. A record's fixed fields are a prefix: a
 *            longer one (a newer writer) is read for the fields known, a
 *            shorter one (an older writer) leaves the rest 0.
 *   A bad magic, a version 0, a size past the half, a CRC or a seq that
 *   does not match: the whole half is ignored. A record that runs past
 *   "used" ends the reading there.
 * Numbers little-endian; text records are their bytes, no NUL.
 *
 * Pure: the caller passes the block (the host tests a buffer of their
 * own; on the radio LAUNCH_BLOCK). */
#ifndef LAUNCH_H
#define LAUNCH_H

#include <stdint.h>
#include "board.h"

#define LAUNCH_SIZE      RAM_LAUNCH_SIZE
#define LAUNCH_IN_SIZE   1024u
#define LAUNCH_KEPT_SIZE 16u
#define LAUNCH_OUT_SIZE  (LAUNCH_SIZE - LAUNCH_IN_SIZE - LAUNCH_KEPT_SIZE)
#define LAUNCH_HEAD      16u
#define LAUNCH_IN_MAGIC  0x49584253u    /* "SBXI" */
#define LAUNCH_OUT_MAGIC 0x4F584253u    /* "SBXO" */
#define LAUNCH_VERSION   1

#ifdef SIM
extern uint8_t sim_launch[LAUNCH_SIZE]; /* sim/sim_main.c: no RAM_LAUNCH on a PC */
#define LAUNCH_BLOCK sim_launch
#else
#define LAUNCH_BLOCK ((uint8_t *)RAM_LAUNCH)
#endif
#define LAUNCH_IN(b)  (b)
#define LAUNCH_OUT(b) ((b) + LAUNCH_IN_SIZE)
#define LAUNCH_KEPT(b) ((b) + LAUNCH_SIZE - LAUNCH_KEPT_SIZE)

/* the tags; 0 is none */
enum {
    LT_SOURCE = 1,                      /* IN u8 LAUNCH_SRC_* */
    LT_TUNE,                            /* IN struct launch_tune */
    LT_ARG,                             /* IN text "key=value", one a record */
    LT_CP,                              /* IN struct launch_cp: the code plug channel the radio is on */
    LT_TUNED = 0x41,                    /* OUT struct launch_tune: a receiver at the app's end */
    LT_LOG,                             /* OUT text: one ADIF record (CALL, QSO_DATE, TIME_ON ...) */
    LT_MSG,                             /* OUT text, LAUNCH_MSG_MAX: for ShackBox's screen */
};

/* who asked for the app */
enum { LAUNCH_SRC_NONE, LAUNCH_SRC_MENU, LAUNCH_SRC_CONSOLE };

#define LAUNCH_ARGS_MAX   640           /* "k=v" texts, NUL after each */
#define LAUNCH_ARG_MAX    127           /* one "k=v" */
#define LAUNCH_KEY_MAX    15
#define LAUNCH_MSG_MAX    64
#define LAUNCH_LOG_MAX    255           /* one ADIF record */

/* a frequency for receiver @rx (0: the main one; drivers have 1 on the
 * IC-705, 2 on a dual-receive radio) */
struct launch_tune {
    uint8_t rx;
    uint32_t hz;
    uint8_t mode;                       /* radio.h RADIO_* + 1; 0 none (as it is) */
};
#define LAUNCH_TUNE_LEN 6

/* the code plug channel the radio is on (app/cp_tune.h cp_tune_carry, the
 * app's app/cp_kit.c), as tx_guard holds a key-up to it (tx_guard.h struct
 * tx_guard_cp_ch), and FM's tone and width on it: the settings file has the
 * operator's own */
struct launch_cp {
    uint32_t hz, tx_hz, id;
    uint8_t mode, rx_only, rule, cc, back;
    uint8_t around, narrow;             /* SIMPLEX by hand; FM's narrow filter */
    uint8_t tone_mode, tone_ctcss, tone_dcs_inv;        /* as in the settings */
    uint16_t tone_dcs;
};
#define LAUNCH_CP_LEN 24

struct launch_in {
    uint8_t source;                     /* LAUNCH_SRC_* */
    uint8_t has_tune;
    struct launch_tune tune;
    uint8_t has_cp;
    struct launch_cp cp;
    uint16_t args_len;                  /* bytes of args used */
    uint8_t n_args;
    char args[LAUNCH_ARGS_MAX];         /* "k=v\0k=v\0" */
    uint16_t unknown;                   /* records of tags not known here, skipped */
};

struct launch_out {
    uint8_t has_tuned;
    struct launch_tune tuned;           /* the last TUNED of the main receiver */
    char msg[LAUNCH_MSG_MAX + 1];       /* the last MSG */
    uint16_t n_log;                     /* LOG records (launch_out_log) */
    uint16_t unknown;
};

/* results */
enum { LAUNCH_OK, LAUNCH_NONE, LAUNCH_BAD_VERSION, LAUNCH_BAD_SIZE, LAUNCH_BAD_CRC, LAUNCH_STALE };
const char *launch_why(int r);

/* --------------------------------------------------- records, low level */

struct launch_w {
    uint8_t *half;
    unsigned size, used;
    int full;                           /* a record did not fit (dropped) */
};
/* a new half at @half (@size bytes): nothing in it yet (the header written
 * by launch_w_seal) */
void launch_w_begin(struct launch_w *w, uint8_t *half, unsigned size);
/* one record: 0, or -1 (nothing added) if @len > 255 or it does not fit */
int launch_w_add(struct launch_w *w, int tag, const void *data, unsigned len);
int launch_w_text(struct launch_w *w, int tag, const char *s);
/* the header: @magic, @seq, the CRC of what was added; may be called again
 * after more is added */
void launch_w_seal(struct launch_w *w, uint32_t magic, uint32_t seq);
/* the half as none (its magic wiped) */
void launch_clear(uint8_t *half);

struct launch_r {
    const uint8_t *rec;
    unsigned used, at;
};
/* @half (@size bytes) checked: LAUNCH_OK and @r at its first record, else why not */
int launch_r_open(struct launch_r *r, const uint8_t *half, unsigned size, uint32_t magic, uint32_t seq);
/* the next record: 1 and its tag, data and length; 0 at the end (or one cut short) */
int launch_r_next(struct launch_r *r, int *tag, const uint8_t **data, unsigned *len);

/* ---------------------------------------------------------------- IN */

/* @in with nothing set */
void launch_in_init(struct launch_in *in);
/* "key=value" into @in's args: 0, or -1 (not added) if not one (a key of
 * 1..LAUNCH_KEY_MAX of A-Z a-z 0-9 _ -, '=', a printable value, the
 * whole at most LAUNCH_ARG_MAX) or no room */
int launch_in_add_arg(struct launch_in *in, const char *kv);
/* the value of @key in @in's args ("" for "key="), 0 if not there; case of the key ignored */
const char *launch_in_arg(const struct launch_in *in, const char *key);
/* @in into IN half @half for the hand-over @seq: 0, or -1 if it did not
 * all fit (what fitted is written, sealed) */
int launch_in_put(uint8_t *half, uint32_t seq, const struct launch_in *in);
/* IN half @half into *@in (always initialised first): LAUNCH_OK, or why
 * it was ignored (*@in left as launch_in_init's) */
int launch_in_get(const uint8_t *half, uint32_t seq, struct launch_in *in);

/* --------------------------------------------------------------- OUT */

/* the app's kit: OUT half @half for the hand-over @seq, empty and sealed */
void launch_out_begin(struct launch_w *w, uint8_t *half, uint32_t seq);
/* one record, the half sealed again at once (so an app that ends at any
 * moment leaves a whole block): 0, or -1 (nothing added) if it does not
 * fit, is too long, or the tag is not an app's (LT_TUNED, LT_LOG, LT_MSG);
 * text only printable ASCII */
int launch_out_add(struct launch_w *w, uint32_t seq, int tag, const void *data, unsigned len);
int launch_out_text(struct launch_w *w, uint32_t seq, int tag, const char *s);
int launch_out_tuned(struct launch_w *w, uint32_t seq, const struct launch_tune *t);
/* OUT half @half into *@o: LAUNCH_OK, or why it was ignored (*@o empty) */
int launch_out_get(const uint8_t *half, uint32_t seq, struct launch_out *o);
/* the @i'th LOG record's text into @out (@size bytes, NUL-ended, cut to
 * fit): its length, -1 if none */
int launch_out_log(const uint8_t *half, uint32_t seq, int i, char *out, int size);

/* 1 if @s (@n bytes) is an ADIF record ShackBox takes into a log file: one
 * line of printable ASCII, whole <NAME:LEN>data fields ending in <EOR>,
 * a CALL of 3..15 of A-Z 0-9 /, a QSO_DATE of 8 digits */
int launch_adif_ok(const char *s, unsigned n);

/* A number that every program keeps up, whoever starts it, until the power
 * goes: @kept is LAUNCH_KEPT of the block. How often the Wi-Fi module's
 * storage was written to for its root certificates (wifi/wifi_roots.c). 0
 * when none was put there. */
uint32_t launch_kept_get(const uint8_t *kept);
void launch_kept_put(uint8_t *kept, uint32_t n);

/* tune record <-> bytes (LAUNCH_TUNE_LEN) */
void launch_tune_put(uint8_t *b, const struct launch_tune *t);
void launch_tune_get(const uint8_t *b, unsigned len, struct launch_tune *t);
/* and the channel's (LAUNCH_CP_LEN; one of another length is not taken: 0) */
void launch_cp_put(uint8_t *b, const struct launch_cp *c);
int launch_cp_get(const uint8_t *b, unsigned len, struct launch_cp *c);

#endif
