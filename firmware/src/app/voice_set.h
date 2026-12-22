/* SET > Voice Modes: the receive settings of the voice modes kept in the
 * settings file (rtos/settings.h bytes 616..631; 450..465 on cloud/settings-voice;
 * docs/SETTINGS_VOICE.md, docs/SETTINGS_MAP.md).
 *
 * Each mode's AGC and filter, and NB / NR / auto notch, were kept only
 * while the radio was on (drivers/radio.c's tables): after a restart each
 * mode came back on its default. Here they are saved as they are left
 * (from the main screen, the FILTER popup, CI-V, or SET > Voice Modes)
 * and put back at the next start.
 *
 * The logic here has no LVGL and no radio in it (host test
 * tests/test_voice_set.c); main.c's radio task does the radio's side
 * (voice_set_track, voice_set_take, the start), voice_ui.c the page.
 * Nothing here touches transmit: no setting of this file is read by
 * tx_guard or the transmit path. */
#ifndef VOICE_SET_H
#define VOICE_SET_H

#include "settings.h"

#define VOICE_AGC_MODES    6            /* RADIO_LSB .. RADIO_AM: vs_agc[] */
#define VOICE_FILTER_MODES 8            /* RADIO_LSB .. RADIO_WFM: vs_filter[] */
#define VOICE_FILTERS_MAX  8            /* an index kept must be below this */

enum { VOICE_FUNC_NB = 1, VOICE_FUNC_NR = 2, VOICE_FUNC_NOTCH = 4, VOICE_FUNC_ALL = 7 };
#define VOICE_START_OFF 1               /* vs_funcs_start: OFF at every start */

/* the radio's state the radio task hands voice_set_track */
struct voice_now {
    int mode;                           /* RADIO_* */
    int filter;                         /* its filter, -1 none (WFM) */
    int agc;                            /* RADIO_AGC_*, used only if agc_ok */
    int agc_ok;                         /* the mode has an AGC to choose (radio_func_ok) */
    int nb, nr, notch;                  /* 0 off, else on */
};

/* @mode's filter kept: its index, -1 none kept (or out of range) */
int voice_set_filter(const struct settings *s, int mode);
/* @mode's AGC kept: RADIO_AGC_*, -1 none kept (or out of range) */
int voice_set_agc(const struct settings *s, int mode);
/* NB / NR / notch to switch on at start: VOICE_FUNC_* bits; 0 when SET >
 * Voice Modes says OFF at start */
int voice_set_start_funcs(const struct settings *s);

/* the radio's state @n into @s's voice bytes; 1 if any changed (then
 * settings_set). The radio task, each turn, when no filter or AGC change
 * is waiting (radio_want_filter, radio_want_agc). */
int voice_set_track(struct settings *s, const struct voice_now *n);

/* What the page asks of the radio task, one at a time: the page writes
 * voice_set_req (VOICE_REQ(kind, mode, value)), the radio task takes it
 * (voice_set_take: into the settings) and sets the radio to it. -1 none.
 * The page never writes these settings itself, so the radio task's
 * tracking cannot put an older value over a change. */
enum { VOICE_REQ_AGC = 1, VOICE_REQ_FILTER, VOICE_REQ_START, VOICE_REQ_WFM_MONO, VOICE_REQ_TBW,
       VOICE_REQ_DEEMPH, VOICE_REQ_NB_LEVEL, VOICE_REQ_NB_WIDTH, VOICE_REQ_NB_DEPTH,
       VOICE_REQ_NR_LEVEL, VOICE_REQ_MONITOR };
#define VOICE_REQ(kind, mode, value) ((kind) << 16 | ((mode) & 0xFF) << 8 | ((value) & 0xFF))
extern volatile int voice_set_req;
/* @req into @s; 1 if it was a request this file knows (then settings_set
 * and the radio set as voice_set_filter / _agc say), 0 not (nothing
 * changed). *@mode: the mode it was for (-1 none). */
int voice_set_take(struct settings *s, int req, int *mode);

/* the page's steps: the next AGC after @a (FAST -> MID -> SLOW -> FAST);
 * the next filter after @f of @count, skipping those @ok says no to
 * (ok(mode, f) == 0), -1 if none can be chosen */
int voice_set_next_agc(int a);
int voice_set_next_filter(int mode, int f, int count, int (*ok)(int mode, int f));

/* The second pass (rtos/settings.h bytes 760..763; docs/SETTINGS_VOICE.md):
 * WFM stereo or mono on the phones, and SSB's TX bandwidth (TBW). */
#define VOICE_WFM_MONO 1                /* vs_wfm_mono: exactly this, mono */
/* 1: WFM in mono (radio_wfm_mono); 0 stereo, the default and any other byte */
int voice_set_wfm_mono(const struct settings *s);
/* SSB's TBW kept: PASSBAND_TBW_WIDE .. _NAR (drivers/passband.h); MID, what
 * was always sent, when none is kept or the byte is out of range. It shapes
 * only the SSB transmit audio's passband (the 22 word's low byte, read by
 * the SHARC's tx.c): never turns transmit on, keys or changes the power. */
int voice_set_tbw(const struct settings *s);
/* the page's step: WIDE -> MID -> NAR -> WIDE (another value: MID's next) */
int voice_set_next_tbw(int tbw);

/* The SHARC's receive options (rtos/settings.h bytes 864..867;
 * docs/SHARC_RX.md). WFM's de-emphasis: AUTO (0, the default: by the
 * radio's region), 75 us or 50 us. Receive only. */
enum { VOICE_DEEMPH_AUTO, VOICE_DEEMPH_75, VOICE_DEEMPH_50 };
/* the choice kept: VOICE_DEEMPH_*; AUTO for 0 and any byte out of range */
int voice_set_deemph(const struct settings *s);
/* 1: 50 us, 0: 75 us. AUTO: 75 us when @region_us (the transmit plan is
 * the US one, the Americas' 75 us), 50 us for every other region */
int voice_set_deemph50(const struct settings *s, int region_us);
/* the page's step: AUTO -> 75 -> 50 -> AUTO */
int voice_set_next_deemph(int d);

/* The noise blanker's settings as stock shows them (bytes 865..867, its
 * 24 word: drivers/rx_dsp.h): LEVEL 0..100 % (default 50), WIDTH 0..100
 * (default 50), DEPTH 1..10 (default 8). Old files and bytes out of range
 * read the defaults. NB on or off stays NB/NR/notch as left. */
#define VOICE_NB_LEVEL_DEF 50
#define VOICE_NB_WIDTH_DEF 50
#define VOICE_NB_DEPTH_DEF 8
int voice_set_nb_level(const struct settings *s);
int voice_set_nb_width(const struct settings *s);
int voice_set_nb_depth(const struct settings *s);
/* the page's steps: LEVEL and WIDTH 10 up (100 -> 0; others to the next
 * ten), DEPTH 1 up (10 -> 1) */
int voice_set_next_nb_pct(int v);
int voice_set_next_nb_depth(int d);

/* The noise reduction's level as stock shows it (byte 868, its 46 word):
 * 0..15, default 4; old files and bytes out of range read 4. NR on or
 * off stays NB/NR/notch as left. The page's step: 1 up, 15 -> 0 */
#define VOICE_NR_LEVEL_DEF 4
int voice_set_nr_level(const struct settings *s);
int voice_set_next_nr_level(int l);

/* The transmit monitor (byte 869; MULTI > MONITOR its level): 1 ON, 0 OFF;
 * only a byte of exactly 1 is ON (old files: OFF). Its level as MULTI
 * shows it, 0..100 % (stock's 50 until MULTI's values are saved) */
int voice_set_monitor(const struct settings *s);
int voice_set_monitor_level(const struct settings *s);

/* SET > DV Modes > dPMR (dpmr_ui.c): its channel kept, 1..VOICE_DPMR_CHANS
 * (dpmr_rx.h DPMR446_CHANS), 0 none; and the page's voice, polarity and
 * channel (0, the frequency found, is not kept) into @s */
#define VOICE_DPMR_CHANS 16
int voice_set_dpmr_chan(const struct settings *s);
void voice_set_dpmr(struct settings *s, int voice_on, int invert, int chan);

#endif
