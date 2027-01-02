/* Receiving: DSP words, RF path and sub-CPU frequency together (radio.c) */
#ifndef RADIO_H
#define RADIO_H

#include <stdint.h>

/* the modes: the stock ones, then the digital voice modes (ours: src/modes
 * on the ARM, our DSP program their front end): DV is D-STAR, NXDN48 NXDN-N
 * (4800 bit/s), NXDN96 NXDN (9600 bit/s), FDV FreeDV (700D, 700E or 1600:
 * radio_fdv_mode). RTTY-R (RTTY on the upper sideband, receive only) is
 * appended, not next to RTTY, so beta.3's saved mode bytes (SETTINGS.BIN,
 * the band stack, memories) and the kit's numbers (apps/kit/kit_radio.c)
 * keep their values; radio_ui.c orders the MODE popup for display, so the
 * enum order is not the screen order. */
enum { RADIO_LSB, RADIO_USB, RADIO_CW, RADIO_CWR, RADIO_RTTY, RADIO_AM, RADIO_FM, RADIO_WFM,
       RADIO_DV, RADIO_DMR, RADIO_YSF, RADIO_P25, RADIO_M17, RADIO_NXDN48, RADIO_NXDN96,
       RADIO_RTTYR, RADIO_FDV, RADIO_MODES };

/* a digital voice mode: received through FM's front end, demodulated and
 * decoded on the ARM, our DSP program its front end */
#define RADIO_MODE_DV(m) ((m) >= RADIO_DV && (m) <= RADIO_NXDN96)
/* FreeDV: an audio modem on the upper sideband; our DSP program's SSB
 * receiver and transmitter, the modem and vocoder on the ARM (modes/fdv.c) */
#define RADIO_MODE_FDV(m) ((m) == RADIO_FDV)

/* FreeDV's own mode (FIL picks it, kept in SETTINGS.BIN); modes/fdv.h names them */
enum { RADIO_FDV_700D, RADIO_FDV_700E, RADIO_FDV_1600, RADIO_FDV_MODES };
int radio_fdv_mode(void);
const char *radio_fdv_name(int m);    /* "700D" */
void radio_set_fdv_mode(int m);
/* 1: this program has FreeDV's modem (FREEDV.BIN, apps/freedv; or APP.BIN
 * built with FREEDV=1, app/voc_cmd.c), so RADIO_FDV may be chosen
 * (radio_mode_ok); 0 (the default, APP.BIN): refused everywhere, the
 * MODE screen, CI-V, memories, a saved mode */
extern volatile int radio_fdv_here;

/* P.AMP / ATT on HF, in the order the stock P.AMP key steps through them */
enum { RADIO_PAMP1, RADIO_PAMP2, RADIO_PAMP_OFF, RADIO_ATT, RADIO_PREAMPS };
enum { RADIO_AGC_FAST, RADIO_AGC_MID, RADIO_AGC_SLOW };
/* for radio_func_ok() */
enum { RADIO_FUNC_PREAMP, RADIO_FUNC_NB, RADIO_FUNC_NR, RADIO_FUNC_NOTCH, RADIO_FUNC_AGC,
       RADIO_FUNC_FILTER, RADIO_FUNC_ATT };    /* PREAMP: V/UHF too, there P.AMP1 (on) or OFF; ATT and P.AMP2: HF's */

struct radio_state {
    volatile uint32_t hz;               /* tuned frequency as shown, 0 before the first radio_set() */
    volatile int rx;                    /* the receiver is set up */
    volatile int mode;                  /* RADIO_LSB .. RADIO_NXDN96 */
    volatile int band;                  /* the stock band record 0..28 the front end is on; -1 none */
    volatile int volume;                /* AF gain 0..255 */
    volatile int bt_volume;             /* the Bluetooth headset's AF gain 0..255 */
    volatile int rf_gain;              /* RF gain 0..255, 255 full */
    volatile int filter;                /* 0 the widest .. radio_filter_count - 1; -1 none (WFM) */
    volatile int agc;                   /* RADIO_AGC_FAST .. SLOW */
    volatile int preamp;                /* RADIO_PAMP1 .. RADIO_ATT */
    volatile int nb, nr, notch;         /* as chosen; the modes without them leave them out */
    /* squelch 0..255, as the stock firmware's SQL byte; kept here, the DSP
     * gets no word for it (radio.c, radio_sql) */
    volatile int sql;
    /* from the DSP's status words (radio_poll), once the receiver is up */
    volatile int smeter;                /* S-meter, 0..0x3FF (0x100 about S9); -1 none yet */
    volatile int stereo;                /* WFM: our DSP has the stereo pilot */
    volatile int quiet;                 /* FM: our DSP's noise squelch reading, 0..255; -1 none (fm_sql.h) */
    volatile int carrier;               /* AM: the same from our DSP's carrier reading (am_sql_quiet); -1 none */
    volatile int ovf;                   /* the ADC overloads (type 9) */
    volatile int squelch_open;          /* the audio is on (radio.c, squelch()) */
    volatile int channel_busy;          /* somebody on the channel, whatever SQL is (fm_sql.h, fm_sql_busy);
                                         * AM: am_sql_busy; the rest: the squelch open. 1 until known */
    volatile int scope_khz;             /* the band scope's span, kHz across; 0 none */
    volatile int scope_fix;             /* 0 CENTER: on the station; 1 FIX: moves by spans */
    volatile uint32_t scope_centre;     /* the window's centre, Hz */
    volatile uint32_t scope_lo, scope_hi;   /* FIX: edges set by hand (SPAN popup), Hz; 0: by spans */
    volatile int rit_on, rit;           /* RIT, and its offset in Hz: the receiver at hz + rit */
};
extern struct radio_state radio;

/* the squelch's reading in @mode: FM's noise, AM's carrier; -1 none */
static inline int radio_sql_reading(int mode)
{
    return mode == RADIO_FM ? radio.quiet : mode == RADIO_AM ? radio.carrier : -1;
}

/* the S-meter field @m (radio.smeter) as stock's S value for the band the
 * receiver is on: 0 S0, 8191 S9, 16383 S9+60 dB (the radio's calibration) */
int radio_smeter_scaled(int m);
int radio_smeter_db(int m);             /* @m in dB over S9, -54 (S0) .. +60, as stock draws it */
void radio_init(void);                  /* after dsp_start(): the stock firmware's next words */
/* @hz in @mode (radio_mode_ok); -1 if the radio cannot. From the task that
 * owns RSPI3; other tasks use radio_request(). */
int radio_set(uint32_t hz, int mode);
/* after the SHARC was booted with another image: radio_set() with every
 * DSP word again; RSPI3 task */
int radio_restart(uint32_t hz, int mode);
int radio_tune(uint32_t hz);            /* radio_set() in the mode it is in */
uint32_t radio_rx_hz(uint32_t hz);      /* where the receiver is for the station @hz (RIT) */
/* where a key-up by @src (tx_guard.h TXG_SRC_*) transmits for the station
 * shown: radio.hz, or duplex's shown -/+ offset (duplex.h), with dTX on
 * top or SPLIT in its place (txfreq.h); RIT never. *@hz always set;
 * *@dup (0: not wanted) what duplex did; TXF_OK or why not. The one place
 * it is worked out: tx_poll keys there (every check made on it), XFC
 * listens there */
struct duplex_tx;
int radio_tx_freq(int src, uint32_t *hz, struct duplex_tx *dup);
#define RADIO_RIT_MAX 9990              /* +-9.99 kHz, as stock */
#define RADIO_RIT_NONE 0x7FFFFFFF       /* radio_want_rit: nothing asked */
void radio_rit(int on, int hz);         /* RIT on/off (-1: as it is), the offset; RSPI3 task */
int radio_can_tune(uint32_t hz);        /* a frequency the receiver covers */
int radio_mode_ok(int mode, uint32_t hz);
void radio_volume(int v);               /* AF gain 0..255 */
/* The headset's own AF gain 0..255, as stock's (the word 52 80 80 vv;
 * stock's default 0x33). Stock's AF knob turns it instead of the AF gain
 * while the headset alone has the audio (radio_af_is_bt). */
void radio_bt_volume(int v);
int radio_af_is_bt(void);               /* 1: the AF knob is the headset's (any task) */
/* where the receive audio goes, as the DSP was last told (word 77): 1
 * speaker, 2 headset, 3 both; -1 not told yet (any task) */
int radio_audio_route(void);
void radio_rf_gain(int v);              /* RF gain 0..255 */
/* from the task that owns RSPI3; other tasks: the radio_want_ below */
#define RADIO_FILTERS 5                 /* a mode's filters at most (SSB) */
void radio_filter(int f);               /* 0 the widest .. count-1, kept per mode */
int radio_filter_count(int mode);       /* the filters @mode has, widest first */
int radio_filter_ok(int mode, int f);   /* @f can be chosen (the wide SSB ones: our DSP) */
void radio_agc(int a);                  /* RADIO_AGC_FAST .. SLOW, kept per mode */
void radio_preamp(int p);               /* RADIO_PAMP1 .. RADIO_ATT, kept per band; V/UHF: P.AMP1 (on) or OFF */
void radio_funcs(int nb, int nr, int notch);    /* 0 off, 1 on, -1 as it is */
int radio_mode_filter(int mode);       /* the filter @mode is on, or will be (-1 none) */
/* @mode's filter (-1: as it is) and AGC (-1: as it is) kept for the next
 * time the radio goes to it, as if chosen there, without a word to the
 * DSP: the settings put back at start (app/voice_set.h). Values the mode
 * cannot take are not kept. The RSPI3 task; for the mode the radio is in,
 * radio_filter / radio_agc then send them. */
void radio_mode_keep(int mode, int filter, int agc);
int radio_func_ok(int func, int mode);  /* RADIO_FUNC_* there, on the band it is on */
void radio_sub_apply(void);             /* from the task that owns the sub-CPU link */
/* a retune's frequency to the sub-CPU now, not at the next tenth of a
 * second (the scans, app/scan_ui.c); 1 if it went. The same task's. Only
 * while receiving, with nothing of a transmission under way: else 0 */
int radio_lo_now(void);
/* the DSP's last S-meter word, dated (rx_look.h); 0 none yet. Any task */
struct radio_look;
int radio_look_get(struct radio_look *out);
/* UNLK (P0_4) as the pin reads, 0 or 1: the V/UHF LO's lock line. Stock
 * transmitted from 25 MHz up only with it high [VM, DSP.md]: high locked,
 * low not [inferred]. Read from 25 MHz up (below, the LO is off). */
int radio_pll_unlk(void);
void radio_sub_resend(void);            /* the frequency to FP_* again (a new FPGA) */
/* The start's order, for the console's "coldstart" (Fix 2026-12-19, V/UHF
 * dead after a start): when lcd_on() started the sub-CPU (reset, power-on
 * frames), when radio_init() asked for the V/UHF LO's init, when it was
 * asked again after a later reset (and how often), when the first
 * frequency went to the sub-CPU; ms since power-on, 0 not yet */
struct radio_start_times {
    uint32_t sub_start_ms, lmx_ms, again_ms, freq_ms, freq_hz;
    unsigned again_n;
};
extern struct radio_start_times radio_start_times;
/* the gui task, after lcd_on() (begun at @from_ms): the sub-CPU started */
void radio_note_sub_start(uint32_t from_ms);
uint32_t radio_sub_sent_hz(void);       /* the frequency last sent to it (0xFFFFFFFF none) */

/* what other tasks ask for; radio_poll() (the RSPI3 owner) does it */
extern volatile uint32_t radio_want_hz;
extern volatile int radio_want_mode;    /* -1: the mode it is in */
extern volatile unsigned radio_want_seq;
void radio_request(uint32_t hz, int mode);  /* any task; -1: keep the mode */
int radio_request_mode(int mode, int f);        /* any task: @mode where the radio is, or is about to be, and its
                                           filter (-1: as kept); 0: not there */
int radio_request_hz(uint32_t hz);      /* any task: @hz, in a mode radio_request_mode asked and not taken yet, else as
                                           it is (-1); 0: not there */
extern volatile int radio_want_volume;
extern volatile int radio_want_bt_volume;
extern volatile int radio_audio_out;
extern volatile int radio_sub_readings;    /* 0 auto, 1 speaker, 2 BT headset, 3 both */
extern volatile int radio_want_rf_gain;
extern volatile int radio_want_scope_khz;   /* the band scope's span, kHz across */
extern volatile uint32_t radio_want_scope_lo, radio_want_scope_hi;  /* FIX edges by hand */
extern volatile int radio_want_scope_fix;   /* 0 CENTER, 1 FIX; -1 nothing asked */
extern volatile int radio_want_rit_on;      /* 0/1; -1 nothing asked */
/* XFC held (radio_ui.c): 1, the receiver on the transmit frequency
 * (radio_tx_freq: duplex, dTX, SPLIT) while it is held, as stock; 0 back to the
 * receive frequency. Receive only: nothing keys. */
extern volatile int radio_want_xfc;
extern volatile int radio_want_rit;         /* the offset, Hz; RADIO_RIT_NONE nothing asked */
/* taken by radio_poll() once, then -1 again */
extern volatile int radio_want_filter, radio_want_agc, radio_want_preamp;
/* radio_request puts a radio_want_filter not taken yet here: asked before it,
 * for where the radio was. Taken as that is (one asked since goes first), but
 * dropped when the radio leaves a code plug channel, which the other is not */
extern volatile int radio_filter_before;
extern volatile int radio_want_nb, radio_want_nr, radio_want_notch;
/* ours: 1 has the DSP send the carrier's IQ for the reference calibration
 * (src/dsp/fcal.c; scope_rx.h SCOPE_TAG_FCAL_*), 0 stops it */
/* 1: the digital modes' receive channel 20 kHz wide, not 12.5 (our DSP
 * program's word 5A; AIS, apps/kit/kit_radio.h KIT_DISC_25K). Receive only:
 * nothing of the transmitter's reads it. 0 at every start. */
extern volatile int radio_link_wide;
extern volatile int radio_want_fcal;
/* ours: 1 has the DSP send the receive audio at 16 kHz for the web page
 * (src/dsp/armlink.h, the 7F word; scope_rx.h SCOPE_TAG_AUDIO), 0 stops it */
extern volatile int radio_want_audio;
/* Who wants that audio: the feed runs while any of them does. Not
 * radio_want_audio directly, so one does not stop it under another. */
#define RADIO_AUDIO_WEB 1               /* the web page (wifi/web.c) */
#define RADIO_AUDIO_FT8 2               /* FT8 receive (app/ft8_rx.c) */
#define RADIO_AUDIO_CW  4               /* CW receive (app/dig_rx.c) */
#define RADIO_AUDIO_RTTY 8              /* RTTY receive (app/dig_rx.c) */
#define RADIO_AUDIO_APRS 16             /* APRS receive (app/aprs_rx.c) */
#define RADIO_AUDIO_SCOPE 32            /* MENU > RADIO > AUDIO (app/audio_ui.c) */
#define RADIO_AUDIO_REC 64              /* MENU > RADIO > RECORD, recording (app/rec.c) */
#define RADIO_AUDIO_SSTV 128            /* SSTV receive (app/sstv_rx.c) */
#define RADIO_AUDIO_HELL 256            /* Hellschreiber receive (app/hell_rx.c) */
#define RADIO_AUDIO_HOME 512            /* MENU > TOOLS > HOME, DTMF heard (app/home.c) */
#define RADIO_AUDIO_WSPR 1024           /* WSPR receive (app/wspr_rx.c) */
#define RADIO_AUDIO_AUTOID 2048         /* the scope's mode labels (app/autoid_rx.c) */
#define RADIO_AUDIO_PSK 4096            /* PSK31/PSK63 receive (app/dig_rx.c) */
#define RADIO_AUDIO_NAVTEX 8192         /* NAVTEX receive (app/dig_rx.c) */
#define RADIO_AUDIO_REPLAY 16384        /* instant replay's store, while ON (app/replay.c) */
#define RADIO_AUDIO_ACARS 32768         /* ACARS receive (apps/acars/acars_rx.c) */
#define RADIO_AUDIO_USB 65536           /* USB audio to the PC, while it streams (app/usb_audio.c) */
#define RADIO_AUDIO_VMEM 131072         /* a voice memory being recorded (app/vmem.c) */
#define RADIO_AUDIO_ARDOP 262144        /* ARDOP's demodulator, while its page is open (app/ardop.c) */
#define RADIO_AUDIO_XARA 524288         /* XARA's demodulator (XARA.BIN, apps/xara/xara.c) */
#define RADIO_AUDIO_HSFM 2097152        /* the hotspot's FM IN, while it may (app/hotspot.c) */
#define RADIO_AUDIO_RXAPP 1048576       /* a receive-only card app's decoder (CWSKIM, WEFAX, JT9.BIN: apps/rxkit/rx_feed.h) */
void radio_audio_use(int who, int on);
/* Instant replay (app/replay.h): 1 has the DSP play the ARM's sound
 * (drivers/play_tx.h) in place of the receive audio, on the speaker or
 * the headset at the AF gain; 0 the receive audio again (as at the start).
 * Never while transmitting (the DSP checks too). The 69 word
 * (src/dsp/replay.h). The radio task (radio_poll's). */
void radio_replay_audio(int on);
/* 1 while the PTT (the microphone's or a Bluetooth headset's) is held,
 * debounced, as tx_poll last read it; any task (app/startup_cw.h: the
 * start-up greeting ends at it) */
int radio_ptt_held(void);
/* Ours: 1 has the DSP stream the transmit audio's source to the ARM, 0
 * stops it (as at the start). The 7C word with slot 1 (src/dsp/main.c
 * probe_word(): src_word(), the microphone unless the headset or the
 * PC's USB sound is chosen by radio_tx_audio_source), one sample a 48 kHz
 * frame, scope_rx.h scope_probe_sample. Nothing is keyed or switched.
 * While on, the probe takes the place of the slot-0 words: the receive
 * audio's 16 kHz feed (the web page, the decoders) and the modes on the
 * ARM pause. NOT bench-checked: whether the microphone's ADC runs while
 * receiving (docs/VMEM.md). The radio task (voice memories from the
 * microphone, app/vmem.c; the PC's level while it transmits, app/usb_tx.c). */
void radio_src_stream(int on);
/* every 10 ms or so: the requests above, the DSP's status words (the
 * S-meter), the squelch */
void radio_poll(void);
void radio_sub2_send(void);           /* sub-CPU register 2, if it changed (any task) */
int radio_rx_led(void);                /* 1: the RX LED on (squelch open, or a digital call) */

/* Transmit (radio.c, "transmit"): radio_want_tx = seconds (at most 30) to
 * transmit, 0 to stop; radio_poll() carries it out. radio_want_dsp_flash
 * = 1 boots the SHARC from its flash (stock's program, which makes the
 * transmit signal; ours does not yet). radio_tx_power: RF POWER, percent,
 * through the radio's power table to the drive (DAC 1 channel 0);
 * radio_tx_drive, when 0..FF, the drive by hand instead (-1: from the
 * power). */
extern volatile int radio_want_tx, radio_want_dsp_flash;
/* Ask for a transmission of @seconds (0: stop) for @src (tx_guard.h
 * TXG_SRC_*: who asks, for its limits; the console TXG_SRC_ASKED, FT8
 * TXG_SRC_FT8 ...). Both are written together, so radio_poll() takes
 * them as one. Every keying request should come this way: a bare write
 * of radio_want_tx is taken as TXG_SRC_AUTO, the strictest automatic
 * source. Any task. */
void radio_tx_ask(int seconds, int src);
/* the hotspot's (TXG_SRC_HOTSPOT, app/hotspot.c only): made for @hz (as
 * shown) in @mode (RADIO_*), and refused if the radio is anywhere else at
 * the moment of keying (tx_ask.h). 0: another's request waits, not put */
int radio_tx_ask_at(int seconds, int src, uint32_t hz, int mode);
/* radio_hold = 1: radio_poll() stops using the DSP link (once a
 * transmission is over) and sets radio_held, so that the remote task may
 * reconfigure the FPGA ("fpga", remote/dsp_cmd.c); 0: it goes on. */
extern volatile int radio_hold, radio_held;
/* A digital mode's transmission ends with its protocol's terminator, made
 * after the PTT is let go (modes/, the voc task: app/voc_cmd.c).
 * radio_tx_hold: set by the mode's task while it transmits. When the
 * transmission is to end (the PTT let go, its time up) and it is set,
 * radio.c sets radio_tx_end and keeps the transmitter on until the task
 * clears radio_tx_hold (all sent), TX_TAIL_MAX_MS at most. */
extern volatile int radio_tx_hold, radio_tx_end;
/* 1: the next transmission (in any mode, USB for FT8) through the digital
 * modes' modulator: the ARM's frequency, FM'd onto the carrier (the SHARC's
 * 74 word; app/ft8_tx.c). Read when the transmitter is keyed. */
extern volatile int radio_tx_digital;

/* The transmit audio's source for our SHARC program's modulators (its 7B
 * word, src/dsp/main.c; src/dsp/TX_AUDIO.md). Groundwork, NOT bench-
 * tested: no UI calls these, and both refuse (return -1, change nothing)
 * unless TX_AUDIO_ARM_ENABLED is 1 at compile time. Neither keys the
 * transmitter: PTT and its locks are as before.
 *
 * radio_tx_audio_source(src): RADIO_TX_AUDIO_AUTO (-1) gives the choice
 * back (the microphone, or the headset by its PTT or audio link);
 * otherwise the source for every transmission from now on. radio_poll()
 * sends it. RADIO_TX_AUDIO_ARM also starts the sound ring
 * (play_audio_start()). Returns 0, or -1 refused.
 *
 * radio_tx_audio_feed(s, n): 48 kHz 16-bit samples for source 4, about
 * 20 ms ahead of the SHARC (play_audio_put()); full scale is a full-scale
 * tone on air at the SHARC's fixed data level, |z| = 0.03 in SSB, the
 * limiter's ceiling. Keep them coming: after 1 ms without one the SHARC
 * fades the sound out (5 ms) and treats the next as a new start (fade
 * in). Returns the samples taken, or -1 refused (not enabled, or source
 * 4 not selected). */
#ifndef TX_AUDIO_ARM_ENABLED
#define TX_AUDIO_ARM_ENABLED 1          /* on since the release candidate (Bruce, 2026-12-25); the checks: src/dsp/TX_AUDIO.md */
#endif
#define RADIO_TX_AUDIO_AUTO    -1
#define RADIO_TX_AUDIO_MIC     0        /* the microphone */
#define RADIO_TX_AUDIO_HEADSET 2        /* the USB codec's ADC slot 0: the Bluetooth headset */
#define RADIO_TX_AUDIO_USB     3        /* its slot 1: the PC's USB sound card [inferred] */
#define RADIO_TX_AUDIO_ARM     4        /* the ARM's sound on DCR_PLAY (radio_tx_audio_feed) */
int radio_tx_audio_source(int src);
int radio_tx_audio_feed(const int16_t *s, int n);

extern int radio_tx_drive, radio_tx_power;
extern int radio_tx_level;              /* byte 2 of the FM "58" word (stock 0x64) */
/* MIC GAIN, percent (stock's default 50): byte 0 of the "58" word, 0..255,
 * sent at the start of each transmission and when it changes meanwhile
 * [VM, 2026-12-12: 30 % 4D, 50 % 80, 76 % C2]. The headset's microphone
 * too: stock has no gain of its own for it. */
extern volatile int radio_mic_gain;
/* COMP, SSB's speech compressor (our DSP's): on, and its level 0..10 */
extern volatile int radio_comp_on, radio_comp_level;
/* The CW keyer (radio.c key words, our DSP's dsp/keyer.c): its settings,
 * sent when they change; wpm KEY SPEED, pitch CW PITCH (also the
 * receiver's BFO in CW) */
struct radio_keyer {
    int type;                           /* 0 ELEC-KEY, 1 BUG-KEY, 2 STRAIGHT */
    int reverse;                        /* the paddle reversed */
    int iambic_a;                       /* 1 Iambic A, 0 B */
    int ratio10;                        /* the dash, dots x 10 (28..45) */
    int rise_ms;                        /* 2..8 */
    int side;                           /* the side tone's level, 0..100 % */
    int bkin;                           /* BK-IN: the paddle starts the transmitter */
    int delay10;                        /* BK-IN's delay, dots x 10 (20..130) */
    int wpm, pitch;
};
extern struct radio_keyer radio_key;
extern volatile int radio_key_paddle;   /* the paddle now: bit 0 dot, bit 1 dash */
/* WFM in mono only, though the station is stereo (our DSP; the 66 word) */
extern int radio_wfm_mono;
/* FM's tone squelch (drivers/tone_sql.h, our DSP's dsp/tonesq.c, the 5C
 * word): what is sent and decoded (any task sets it; the radio task sends
 * it on a change), the 1750 Hz burst while held (sent at once; only an FM
 * transmission tx_guard allowed carries it), and the SHARC's last
 * reading (bits 14..0 of its own status word, 2C 00 rr rr, our DSP's
 * only; dsp/armlink.h). With TSQL or DTCS the FM audio
 * opens only on the tone (squelch()). Nothing here keys the radio. */
#include "tone_sql.h"
extern struct tone_cfg radio_tone;
extern volatile int radio_tone_burst;  /* ms of the 1750 Hz burst asked (0 none); radio.c clears it */
#define TONE_BURST_MAX_MS 3000
extern volatile int radio_tone_reading;
extern volatile int radio_tone_open;    /* the tone squelch's gate now (1 with OFF/TONE) */
/* tone scan (#120, tone_sql.h): 1 while scanning (the console starts and
 * stops it; leaving FM stops it); the CTCSS tone found (its index), -1
 * none yet. Receive only: nothing here keys the radio. */
extern volatile int radio_tone_scan, radio_tone_found;
/* headphones in the [SP] jack (the sub-CPU's EXTSPK): the speaker is off */
int radio_phones(void);
/* the radio task, every 2 ms: the KEY jack read, to the DSP; BK-IN */
void radio_key_poll(void);
/* the PA's bias, DAC 2 ch 0, 1: -1 the radio's calibration (radio.c),
 * 0..FF this instead */
extern int radio_tx_fidv, radio_tx_didv;
/* the meters: Po in mW from FORL on a band (-1: no calibration), the
 * drain current in mA from IDL */
int radio_tx_po_mw(int band, int forl);
int radio_tx_id_ma(int idl);
/* |reflection| x 1023 from FORL and REFL (-1: no calibration), SWR x 10
 * from it (999: total), the ALC meter in % of its scale (-1: unknown) */
int radio_tx_gamma(int band, int forl, int refl);
int radio_tx_swr_x10(int gamma);
int radio_tx_alc_pct(int band, int alcl);
/* the supply, mV (-1 until read): AN7 */
extern volatile int radio_vd_mv;
/* ... from AN7's count: 3300 mV over 1023, through a divider of 0.359 */
static inline int radio_vd_of(unsigned an7)
{
    return (int)an7 * 8986 / 1000;     /* 9189 until 2027-01-02: 2.3 % too much */
}
/* by hand, for the console: a sub-CPU command (fb XX) and a register
 * write (fc REG VAL), sent by radio_sub_apply(); -1 when done */
extern volatile int radio_sub_cmd, radio_sub_reg, radio_sub_val;
struct radio_tx_state {
    volatile int on;                    /* transmitting */
    uint32_t t0, until, ms;             /* ticks: started, ends; ms: the last one's length */
    volatile int band;                  /* the band (radio.band) and frequency it was on */
    volatile uint32_t hz;
    uint32_t p3;                        /* RXS, VRXS, URXS as they were */
    uint8_t fidv, didv;                 /* the PA's bias used */
    uint8_t drive;                      /* the drive used (lowered by the protection) */
    uint32_t ms_on;                     /* polls since it started (the protection's) */
    volatile int now[3], max[3], idle[3];   /* FORL, REFL, IDL: now, highest, before */
    volatile int alcl, alcl_max, alcl_min;  /* the sub-CPU's ALC reading: last, highest, lowest */
    volatile int comp_db10;             /* COMP's meter from our DSP, dB x 10; -1 none */
    volatile int key_hold;              /* BK-IN: 1 the keyer still sending, 0 done; -1 not heard */
    uint16_t an_rx[8], an_tx[8];        /* every ADC input before, during (last) */
    uint8_t sub_rx[24], sub_tx[24];     /* the sub-CPU's readings (its block from 0x20) before, at the end */
};
extern struct radio_tx_state radio_tx;
/* 1: the radio is on its way to another transmit frequency, there, or on its
 * way back: from before the key-up (radio_tx.on still 0) until the receiver
 * is itself again. An app that tunes, or looks at the mode, waits. */
extern volatile int radio_tx_away;
/* the transmitter off at once, from anywhere (watchdog, abort, restart,
 * power-off); @irq 1 from an interrupt (radio.c) */
void radio_tx_force_off(int irq);
/* the watchdog's interrupt, every TX_GUARD_FAST_MS: the SWR trip outside
 * the tasks (tx_guard.h tx_guard_swr_fast) */
void radio_tx_swr_fast(void);
/* read the DSP's status words (S-meter, squelch); 0 by default, see radio.c */
extern volatile int radio_status_on;
/* the last status words, for the console: radio_words_n counts them all */
#define RADIO_WORDS 8
extern uint32_t radio_words[RADIO_WORDS];
extern unsigned radio_words_n;
/* the audio chips as our SHARC program found them (codec_info.h): 1 and its
 * answer in *@w, 0 it gave none, -1 not asked (not our program) */
int radio_codec_answer(uint32_t *w);
/* how the status link went, for the console */
struct radio_link_stats {
    unsigned polls;                     /* 80000000 sent */
    unsigned silent;                    /* ... and P7_6 did not rise */
    unsigned waited;                    /* a command found P7_6 high */
};
extern struct radio_link_stats radio_link;
/* the squelch level 0..255, from any task; radio_poll() applies it */
void radio_sql(int v);
/* the band scope's span, kHz across (from the task that owns RSPI3) */
void radio_scope_span(int khz);
void radio_scope_fix(int fix);          /* CENTER (0) or FIX (1); the RSPI3 task */
/* the window's centre for a station at @hz, with the span and mode now */
uint32_t radio_scope_centre(uint32_t hz);
#include "fpga_link.h"                  /* radio_fpga_ours: Open705's FPGA runs */
int radio_scope_max_khz(void);           /* the widest span now */
/* the app: what @mode would send that is not set ("MY CALL"), 0 nothing,
 * for tx_guard source @src (the one that would key); a transmission is
 * refused then, and counted for the screen's note */
extern const char *(*radio_tx_check)(int mode, int src);
/* the app: what a key-up by tx_guard source @src in DV mode @mode would
 * send now (app/cp_tune.h cp_tune_sends), 0 not known; a code plug
 * channel's key-up is held to it (tx_guard.h tx_guard_cp_sends). Not set
 * (the apps): never as such a channel says. @look: 0 the radio task's,
 * 1 the screen's TX mark, from the GUI task, maybe in the middle of it */
extern uint32_t (*radio_tx_dv)(int mode, int src, int look);
/* On a code plug channel (tx_guard.h "A code plug channel"):
 *   radio_cp_hand   set to 1 by whoever changes, for the operator, what a
 *                   key-up sends (the tone, the FM filter, a DV code or
 *                   destination, D-STAR's route), once it is set: the
 *                   channel's from then on, until the next pick. Nothing
 *                   on the VFO. The radio task takes it once not keyed, and
 *                   no request or filter waits (it may be the change)
 *   radio_cp_leave  the radio task calls it when the radio has left the
 *                   channel, or a pick was not carried out: the operator's
 *                   own settings back (app/cp_tune.c; app/cp_kit.c)
 *   radio_dmr_cc    the DMR color codes decoded so far, counted, and the
 *                   last (modes/dv_filter.h dvf_dmr_codes); not set: DMR
 *                   is not decoded, so its color code never known free
 *   radio_tx_cc     the app: the color code a DMR key-up would send now
 *                   (app/cp_tune.h cp_tune_sends_cc); not set: not known */
extern volatile int radio_cp_hand;
extern void (*volatile radio_cp_leave)(void);
extern uint32_t (*volatile radio_dmr_cc)(int *cc);
extern int (*volatile radio_tx_cc)(void);
/* Network Terminal mode (app/nt.h, docs/NET_TERMINAL.md), the radio task:
 * while radio_net_ptt is set, each PTT edge (1 pressed, 0 let go; the
 * microphone's or a Bluetooth headset's) goes to it and NOT to the
 * transmitter: no key-up, no tx_guard_may_key (drivers/ptt_route.h).
 * radio_net_poll, when set, is called at each tx_poll. */
extern void (*volatile radio_net_ptt)(int edge);
extern void (*volatile radio_net_poll)(void);
extern volatile const char *radio_tx_refused;
extern volatile int radio_tx_refused_band;  /* 1: radio_tx_refused is the whole reason */
extern volatile unsigned radio_tx_refusals;
/* why the hotspot's last ask to transmit (radio_tx_ask_at) was not keyed:
 * TXG_*, 0 not refused, not looked at yet, or not known */
extern volatile int radio_tx_hotspot_why;
/* 1 if the operator's PTT would key now (the screen's TX mark; any task,
 * nothing is asked of the transmitter): a transmit path at the transmit
 * frequency, the battery not empty (or DC), who we are set (radio_tx_check),
 * the PTT not Network Terminal's, and tx_guard's yes: Transmit ON, the
 * region, the band plan, the mode, the code plug channel, PTT Lock, the
 * latches, Busy Lockout (tx_guard_ptt_why) */
int radio_tx_possible(void);
/* a transmission the PA's protection ended (too much current; a high SWR
 * only folds the power back): why ("PA 3.5 A"), and a count for the
 * screen's note (radio.c tx_protect) */
extern volatile const char *radio_tx_tripped;
extern volatile unsigned radio_tx_trips;
/* while the protection holds the power under RF POWER's: why, and the
 * SWR x 10 (-1 none) and the PA's current (mA) at the last poll */
enum { RADIO_FOLD_NONE, RADIO_FOLD_SWR, RADIO_FOLD_CURRENT };
extern volatile int radio_tx_fold, radio_tx_fold_swr, radio_tx_fold_ma;
/* the SWR x 10 while transmitting, -1 when there is none to give */
extern volatile int radio_tx_swr;

/* SET > Tone Control/TBW: SSB's RX HPF and LPF, Hz, 0 OFF (passband.h);
 * any task sets them, then radio_want_passband = 1 and radio_poll() sends
 * the passband again. radio_passband: the 20/21 word last sent (0 none),
 * for reading back what the DSP has. */
extern volatile int radio_ssb_hpf, radio_ssb_lpf;
/* PBT: each mode's passband shift, Hz (passband.h passband_shift_word; 0
 * none; not kept over a restart), used in SSB, CW and RTTY. The filter
 * shape (passband.h PASSBAND_SOFT_SSB, _CW bits: SOFT), sent to our SHARC
 * program only (word 70; stock's has none). Set either, then
 * radio_want_passband = 1. */
extern volatile int radio_pbt[RADIO_MODES];
extern volatile int radio_rx_soft;
/* the shift and shape @mode takes: 0 / PASSBAND_SHARP where it has none */
int radio_pbt_ok(int mode);
int radio_shape_of(int mode);
/* The FILTER popup's presets: each FIL1..3's width in LSB .. AM
 * (filpreset.h FILP_MODES), the preset's index + 1, 0 the stock filter
 * (settings.h fil_preset). Set, then radio_want_filter to the filter.
 * Indexed by stock slot (radio_filter_slot): SSB's two wide filters
 * before them have none. */
extern volatile uint8_t radio_fil_preset[6][3];
/* @mode's filter @f's word (20 / 21) before the HPF / LPF and PBT: the
 * preset it is set to, or stock's; 0 none */
uint32_t radio_filter_word(int mode, int f);
/* @mode's filter @f (0 the widest .. radio_filter_count - 1) as stock's
 * FIL1..3 slot, 0..2: the one its preset is kept in and CI-V names it
 * by; -1 for SSB's two wide ones (5.0k, 4.0k), and for none */
int radio_filter_slot(int mode, int f);
extern volatile int radio_want_passband;
extern uint32_t radio_passband;
/* the passband radio_passband gives, in radio frequency: Hz from the
 * station's displayed frequency, *@lo < *@hi (passband_rf), for the
 * scope; 0 when there is none (not receiving, WFM) */
int radio_rx_passband(int *lo, int *hi);
/* how the receiver turns RF into audio now, as radio_rx_passband has it
 * (passband_rf): *@carrier AM / FM (the audio demodulated, not an
 * offset), *@lower the lower side (LSB, RTTY), *@bfo the carrier's offset
 * from the display, Hz (CW 600, RTTY 2125). 1; 0 when not receiving */
int radio_rx_side(int *carrier, int *lower, int *bfo);
/* SSB's TX bandwidth, passband.h's PASSBAND_TBW_WIDE / MID / NAR (default
 * MID), sent in the 22 word with the mode; set it, then
 * radio_want_passband = 1 to send it now (in USB / LSB). Our SHARC
 * program takes it at the next transmission's start (src/dsp/tx.c). */
extern volatile int radio_ssb_tbw;

/* the reference oscillator's trim, 0..0x1FF (radio.c, REFV) */
extern int radio_ref;
void radio_ref_trim(int v);

#endif
