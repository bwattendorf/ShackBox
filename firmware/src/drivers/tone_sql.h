/* FM's tone squelch on the ARM side: what the SHARC's tone squelch
 * (src/dsp/tonesq.h, the 5C word) is told and what its reading means, and
 * the squelch's timing. Pure logic, no hardware (tests/test_tone.c).
 *
 * Modes, as stock's TONE setting: OFF; TONE (CTCSS sent, no decoder: the
 * repeater's access tone); TSQL (CTCSS sent and the audio opened only on
 * it); DTCS (DCS sent and the audio opened only on it). One CTCSS tone
 * serves both TONE and TSQL (stock keeps a repeater tone and a T-SQL tone
 * apart: ours has one, for now).
 *
 * Transmit: the word only sets what the SHARC adds to an FM transmission
 * tx_guard has already let start (FM and FM-N, the microphone's sound
 * only; the data apps on the ARM's sound, APRS, packet and the rest, send
 * no tone): it keys nothing.
 *
 * Saved in settings bytes 888..892 (docs/SETTINGS_MAP.md; 952..956 on
 * the ctcss branch, moved at the integration 2026-12-23), each read
 * safely: anything not a saved value is the default (OFF, 88.5 Hz, 023,
 * normal). */
#ifndef TONE_SQL_H
#define TONE_SQL_H

#include <stdint.h>

enum { TONE_OFF, TONE_TONE, TONE_TSQL, TONE_DTCS, TONE_MODES };

#define TONE_CTCSS_N 50
#define TONE_DCS_N 104
#define TONE_CTCSS_DEFAULT 8            /* 88.5 Hz, stock's */
#define TONE_DCS_DEFAULT 023            /* DCS 023, stock's */

/* the saved bytes (settings.h 888..892) */
#define TONE_SAVED_TONE 0xC1            /* 888 exactly: TONE */
#define TONE_SAVED_TSQL 0xC2            /*              TSQL */
#define TONE_SAVED_DTCS 0xC3            /*              DTCS; anything else OFF */
#define TONE_SAVED_INV 0x5A             /* 892 exactly: DCS reversed (R, inverted) */

/* the open timing (stock-like: no audio on a burst of noise that looked
 * like the tone, no chop on a short fade) */
#define TONE_OPEN_MS 150                /* the tone matched this long: open */
#define TONE_CLOSE_MS 200               /* lost this long: closed */

struct tone_cfg {
    int mode;                           /* TONE_* */
    int ctcss;                          /* index in tone_ctcss_dhz */
    int dcs;                            /* the code, its octal digits' value (023 is DCS 023) */
    int dcs_inv;                        /* 1: reversed (R) */
};

extern const uint16_t tone_ctcss_dhz[TONE_CTCSS_N];    /* tenths of a hertz */
extern const uint16_t tone_dcs_codes[TONE_DCS_N];      /* the 104 standard codes */

/* settings bytes to a cfg, each checked (anything else the default) */
void tone_cfg_load(struct tone_cfg *c, uint8_t mode, uint8_t ctcss1, uint16_t dcs, uint8_t inv);
/* and back: what the bytes hold for @c */
void tone_cfg_store(const struct tone_cfg *c, uint8_t *mode, uint8_t *ctcss1, uint16_t *dcs, uint8_t *inv);

int tone_dcs_index(int code);           /* in tone_dcs_codes, -1 none */

/* the 5C word for @c (TONE_* mode and @burst, the 1750 Hz tone while
 * held); the deviation left at the SHARC's per-mode default */
uint32_t tone_word(const struct tone_cfg *c, int burst);

/* what an FM transmission carries besides its sound, for tx_guard's code
 * plug channels (tx_guard_cp_sends), never 0: @c's CTCSS tone or DCS code
 * as sent (TONE and TSQL send the same), none in a data mode (@digital:
 * the SHARC adds no tone), and @narrow FM-N. The 1750 Hz burst, the
 * operator's own press, is not in it */
uint32_t tone_tx_id(const struct tone_cfg *c, int narrow, int digital);

/* the squelch: whether @c's own tone is what the reading (the S-meter
 * word's bits 14..0) says is there, and whether the reading says to shut
 * at once (a CTCSS reverse burst, DCS's turn-off code) */
int tone_matches(const struct tone_cfg *c, int reading);
int tone_shut_now(const struct tone_cfg *c, int reading);

struct tone_gate {
    int open;
    int matching;                       /* the last reading matched */
    uint32_t since;                     /* when it began to match or stopped */
};
void tone_gate_reset(struct tone_gate *g);
/* a reading at @now_ms; 1 open. Opens after TONE_OPEN_MS of matches,
 * closes TONE_CLOSE_MS after the last one or at once on a shut. Open
 * always when @c's mode decodes nothing (OFF, TONE). */
int tone_gate(struct tone_gate *g, const struct tone_cfg *c, int reading, uint32_t now_ms);

/* Tone scan (#120): which CTCSS tone a repeater or station sends, by
 * listening; receive only, it never transmits or keys. While scanning,
 * the 5C word also has the CTCSS decoder on (tone_word_scan: bit 21 added,
 * what is transmitted unchanged), except in DTCS, whose DCS decoder's
 * reading would hide the tone (tone_scan_ok 0: refused). A tone is found
 * once the same one has been read TONE_SCAN_MS; the last found is kept
 * through a fade and replaced by another held as long. CTCSS only (no DCS
 * scan). radio.c runs it (radio_tone_scan), the console starts it and
 * can set the tone found ("tone scan"). */
#define TONE_SCAN_MS 300
struct tone_scan {
    int cand;                           /* the tone being read now, -1 none */
    uint32_t since;                     /* since when */
    int found;                          /* the last tone found, -1 none */
};
int tone_scan_ok(const struct tone_cfg *c);
uint32_t tone_word_scan(uint32_t w);
void tone_scan_reset(struct tone_scan *s);
/* a reading at @now_ms; the tone found (its index), or -1 none yet */
int tone_scan_step(struct tone_scan *s, int reading, uint32_t now_ms);

/* "OFF", "TONE", "TSQL", "DTCS" */
const char *tone_mode_name(int mode);

/* the main screen's tag: "" (OFF), "T 88.5", "TSQL 88.5", "DTCS 023N";
 * and its short form for when DUP/SPLIT or RIT shares the row: "TSQL",
 * "DTCS" (TONE's "T 88.5" fits as it is) */
void tone_tag(const struct tone_cfg *c, char *buf, int n);
void tone_tag_short(const struct tone_cfg *c, char *buf, int n);

#endif
