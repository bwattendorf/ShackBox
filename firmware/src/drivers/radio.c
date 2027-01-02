/* Receiving: the main DSP's words, the RF path and the sub-CPU's frequency,
 * together. 30 kHz .. 30 MHz, 74.8 .. 200 MHz and 400 .. 470 MHz, in
 * LSB, USB, CW, RTTY, AM, FM and WFM (76 .. 108 MHz).
 *
 * Every value here is what the stock firmware (E1.40) sends, read in the
 * emulator (2026-12-09, trace wfm1.txt): the "FM RADIO" key of the band
 * stack, then F-INP to 88.0, 90.5, 98.1, 102.3 and 107.9 MHz. Between
 * those only three things changed: the DSP frequency word, DAC 2 channel 2
 * and the sub-CPU's frequency. Except DAC 2 channel 2, which is per radio
 * and was found on the air (wfm_tune_dac()). docs/ic705/DSP.md, "WFM
 * broadcast receiving on the radio", has the whole sequence.
 *
 * The other bands and modes: DSP.md "Every band record" and "Mode".
 *
 * The sub-CPU link belongs to the task that polls it (the gui task, for
 * the keys and the backlight), so radio_set() only leaves the frequency
 * for it; that task calls radio_sub_apply(). */
#include "adc.h"
#include "board.h"
#include "dsp.h"
#include "eeprom.h"
#include "lib.h"
#include "log.h"
#include "pins.h"
#include "filpreset.h"
#include "passband.h"
#include "../modes/dmr_rptx.h"
#include "../modes/dv_filter.h"
#include "play_tx.h"
#include "radio.h"
#include "radio_band.h"
#include "rx800.h"
#include "fpga_link.h"
#include "rf.h"
#include "scope_rx.h"
#include "sublink.h"
#include "bt.h"
#include "charger.h"
#include "call_rx.h"
#include "codec_info.h"
#include "tx_ask.h"
#include "tx_guard.h"
#include "tx_eq.h"
#include "chan_busy.h"
#include "mod_in.h"
#include "duplex.h"
#include "alc_peak.h"
#include "cw_key.h"
#include "ssb_rx.h"
#include "rx_dsp.h"
#include "../app/morse_play.h"
#include "ptt_line.h"
#include "ptt_route.h"
#include "settings.h"
#include "fm_sql.h"
#include "rx_look.h"
#include "chan_listen.h"
#include "txfreq.h"
#include "vox.h"

static void cmd(uint32_t w);            /* below, with the status words */
static void status_words(void);
static void status_frame(void);
static uint32_t rx_func_byte(void);
/* the radio task is in the middle of the line (a command, or a poll and
 * its frame): a forced off from an interrupt leaves its word due then
 * (radio_tx_force_off, fpga_link_off_due) */
static volatile int link_busy;
static int key_resend;                  /* below, with CW keying */
static void scope_window(uint32_t hz);  /* below, with the scope */
static int scope_fpga_max_khz(void);    /* below, with the scope */
static void sub_lmx_init(void);         /* below, with the sub-CPU */

static int scope_force;                 /* the next window goes out anyway */


static void words(const uint32_t *w, int n)
{
    for (int i = 0; i < n; i++)
        cmd(w[i]);
}

/* After the versions, as the stock firmware goes on [VM]: three words at
 * once, 020001A0 0.45 s later, then the saved state (the second block,
 * DSP.md "RSPI3 words after boot") 2.5 s after that. The state here is the
 * emulator's: CW at 14.104 MHz; radio_tune() then switches to WFM. */
/* The GPIO outputs the stock firmware drives while receiving and ours did
 * not (pin registers compared, stock in WFM in the emulator against ours on
 * the radio, 2026-12-10) [VM]. Names from the service manual p85 where the
 * text could be placed [SM]; what most of them do is open, and the speaker
 * amplifier's enable may be among them. With IRQs off: port 5 is shared with
 * the sub-CPU link of another task. */
static void stock_outputs(void)
{
    static const struct { uint8_t port; uint16_t high, low; } out[] = {
        { 1, 0x0030, 0 },               /* P1_4, P1_5 */
        { 4, 0x1000, 0x0200 },          /* P4_12 ESTA high; P4_9 SCTXS low. Not
                                           P4_10/11, low in stock with its BT off:
                                           BTPWS, BTRST are bt.c's (low here, they
                                           cut the module started before this) */
        { 5, 0, 0xF801 },               /* P5_0 TRAS, P5_11..15 low */
        { 7, 0x4000, 0 },               /* P7_14 DSP_PD (the C5517) high */
        { 9, 0, 0xFF00 },               /* P9_8..15 low */
        { 10, 0, 0x0034 },              /* P10_2 STBYDS, P10_4, P10_5 BATTDS low */
        { 11, 0x0007, 0 },              /* P11_0..2 high */
    };

    __asm__ volatile("cpsid i" ::: "memory");
    for (unsigned i = 0; i < sizeof out / sizeof out[0]; i++) {
        uint16_t m = out[i].high | out[i].low;

        pins_gpio(out[i].port, m);
        P(out[i].port) = (P(out[i].port) & ~m) | out[i].high;
        PM(out[i].port) &= ~m;
    }
    __asm__ volatile("cpsie i" ::: "memory");
}

/* REFV: the reference oscillator's trim [SM p77/p82/p85; stock FW
 * 0x2011B418; HW 2026-12-12]. P8_14 (function 6: PWM2G of the PWM timer)
 * goes through a low-pass to VCONT of the 64.512 MHz TCXO (X411), the
 * reference of every synthesizer. Stock: PWM timer on (STBCR3 bit 0
 * clear), PWM2's period 0x1FF, PWBTCR F7, PWBFR_2G the trim (G+0x35E:
 * 0xFF with a blank EEPROM; updated by 0x2011B458), the counter started
 * (PWCR_2 bit 3), then the pin.
 *
 * Held low as a GPIO, as we did before, the radio was some 9 ppm low
 * (4 kHz at 438.5 MHz, against a DM-32): FM voice did not mind, M17 did
 * not decode (its 9 kHz wide signal half outside the receiver's channel
 * filter). High: about 6 ppm high. With 0xFF: within about 0.4 kHz at
 * 438.5 MHz, and M17 decodes on UHF and VHF. Where stock keeps this
 * radio's own trim (an EEPROM calibration) is open; ours comes from
 * SET > Function > REF Adjust (app/refcal.c: against CHU or WWV), kept in
 * SETTINGS.BIN and set at the start (main.c), or by hand (console "tx
 * ref"). [HW, 2026-12-12: this radio's own trim in stock's EEPROM is 0x12E
 * (read in the emulator with the radio's EEPROM: stock writes it to PWBFR_2G
 * as it is, on every band); against WWV 5 MHz ours came to 0x137, and
 * 438.5 MHz then read +21 Hz on a DM-32 where stock read -27 Hz. An earlier
 * 0xD4 came from a local oscillator's harmonic taken for WWV.] */
#define STBCR3_     REG8(0xFCFE0420)    /* bit 0: the PWM timer stopped */
#define PWM_BASE    0xFCFF5000
#define PWBTCR      REG8(PWM_BASE + 0x06)
#define PWCR_2      REG8(PWM_BASE + 0xE0)
#define PWPR_2      REG8(PWM_BASE + 0xE4)
#define PWCYR_2     REG16(PWM_BASE + 0xE6)
#define PWBFR_2G    REG16(PWM_BASE + 0xEE)
#define REF_TRIM_DEFAULT 0xFF           /* of 0x1FF */

int radio_ref = REF_TRIM_DEFAULT;

void radio_ref_trim(int v)
{
    radio_ref = v < 0 ? 0 : v > 0x1FF ? 0x1FF : v;
    PWBFR_2G = (uint16_t)radio_ref;
}

static void ref_start(void)
{
    STBCR3_ &= (uint8_t)~0x01;          /* the PWM timer's clock on */
    (void)STBCR3_;
    PWCR_2 = 0;
    PWPR_2 = 0;
    PWCYR_2 = 0x1FF;
    PWBFR_2G = (uint16_t)radio_ref;
    PWBTCR = 0xF7;
    PWCR_2 |= 0x08;                     /* count */
    pins_function(8, 1u << 14, 6);      /* P8_14: PWM2G */
}

static int bt_src_sent = -1, bt_out_sent = -1;  /* bt_audio_words(), below */
static int mic_sent = -1;               /* the MIC GAIN the 58 word last had (mic_word); -1 none */

/* The audio codecs' kinds, once after each start of our SHARC program, in
 * the log (codec_info.c): it is asked with DB000025, whose answer (type 0,
 * 0x0001xxxx) comes in place of the S-meter; DB0001F1 then gives the
 * S-meter back at once, not after the debug answers' 6 s. The flash's
 * stock program does not know these words: not asked. */
static volatile uint32_t codec_word;    /* the DB000025 answer */
static volatile int codec_answer = -1;  /* 1 got, 0 none came, -1 not asked */

int radio_codec_answer(uint32_t *w)
{
    *w = codec_word;
    return codec_answer;
}

static void codec_report(void)
{
    char line[120];
    uint32_t w = 0;
    unsigned seen = radio_words_n;
    int found = 0;

    if (!dsp_from_sd)
        return;
    cmd(0xDB000025u);
    for (int i = 0; i < 20 && !found; i++) {
        status_words();
        while (seen != radio_words_n && !found) {
            w = radio_words[seen++ % RADIO_WORDS];
            found = codec_info_is_answer(w);
        }
        if (!found)
            delay_ms(3);
    }
    cmd(0xDB0001F1u);
    codec_word = w;
    codec_answer = found;
    if (!found) {
        LOGW("codec: no answer to DB000025 (codec kinds unknown)");
        return;
    }
    LOGI("codec: DB000025 answered %08lx", (unsigned long)w);
    for (int which = 0; which < 2; which++) {
        if (codec_info_text(w, which, line, sizeof line))
            LOGW("%s", line);
        else
            LOGI("%s", line);
    }
}

/* The words the stock firmware sends the SHARC after its version replies,
 * up to the receiver's first state; again after each restart; then, with
 * our SHARC program, the codec report (codec_report()).
 *
 * The two waits are stock's (0.45 s, then 0.5 s after 020001A0). Our
 * SHARC program (DSPPROG.BIN, src/dsp) does nothing with 12 and 02 words and
 * 30/31 only set the scope's span, so with it they are short: 10 ms, a
 * margin for 020001A0, which may be for the FPGA. Stock's program (the
 * flash's, when DSPPROG.BIN did not start) keeps stock's waits. */
static void dsp_words(void)
{
    const uint32_t gap1 = dsp_from_sd ? 10 : 450, gap2 = dsp_from_sd ? 10 : 500;

    static const uint32_t after_versions[] = { 0x12000000, 0x30000500, 0x3100CB33 };
    static const uint32_t state[] = {
        0x01000201, 0x01001201, 0x00400306, 0x020001A6, 0x11000258, 0x130226F8,
        0x20429C3C, 0x22020213, 0x2300FF03, 0x24078080, 0x27003700, 0x4057BDEF,
        0x4201C222, 0x43003C00, 0x44000000, 0x45800000, 0x50808036, 0x51808064,
        0x52808033, 0x572B2B00, 0x30000502, 0x01005201, 0x01845651, 0x01845650,
        0x01845E50,
    };

    words(after_versions, 3);
    delay_ms(gap1);
    cmd(0x020001A0);
    delay_ms(gap2);
    words(state, sizeof state / sizeof state[0]);
    bt_src_sent = bt_out_sent = -1;     /* a new SHARC program: tell it again */
    mic_sent = -1;
    codec_report();
}

static void tx_calibration(void);
static void rx_calibration(void);

/* Bluetooth audio (bt.c), what the SHARC was last told: the transmit
 * audio's source (word 7B: 0 the microphone, 2 the headset) and where
 * the receive audio goes (word 77: bit 0 speaker, bit 1 headset). -1:
 * not yet, or the SHARC restarted. radio_audio_out: 0 automatic (the
 * headset alone while its audio link is up, else the speaker), 1
 * speaker, 2 headset, 3 both. */
volatile int radio_audio_out;
/* ask the sub-CPU for its readings (ALCL) while transmitting; console
 * "tx readings on|off": under test whether its wake-ups upset BTHOP */
volatile int radio_sub_readings = 1;

/* The source by the PTT that started the transmission (tx_poll()): 0 the
 * microphone's, 2 the headset's, 3 the microphone's with MOD Input at USB
 * (mod_in.h: the PC's sound); -1 none (by the headset's audio link).
 * Before, the headset's link alone chose: with a headset connected the
 * microphone was not heard even in FM [HW, the user, 2026-12-12]. */
static int ptt_src = -1;

/* radio_tx_audio_source(): the source asked for, -1 none (then the
 * microphone or the headset, as above). Never anything else while
 * TX_AUDIO_ARM_ENABLED is 0. */
static volatile int tx_audio_src = -1;

int radio_tx_audio_source(int src)
{
#if TX_AUDIO_ARM_ENABLED
    if (src != RADIO_TX_AUDIO_AUTO && src != RADIO_TX_AUDIO_MIC && src != RADIO_TX_AUDIO_HEADSET
        && src != RADIO_TX_AUDIO_USB && src != RADIO_TX_AUDIO_ARM)
        return -1;
    if (src == RADIO_TX_AUDIO_ARM && tx_audio_src != RADIO_TX_AUDIO_ARM)
        play_audio_start();             /* the ring zeroed, sound from now */
    tx_audio_src = src;                 /* radio_poll() sends 7B (bt_audio_words) */
    return 0;
#else
    (void)src;
    return -1;
#endif
}

/* the hotspot's FM OUT (app/hs_fm_out.h): plain FM, let through by its lock,
 * and the sound the ARM's: the microphone can never go out on it */
static int hotspot_fm_ok(void)
{
    return radio.mode == RADIO_FM && tx_guard_hotspot_fm() && tx_audio_src == RADIO_TX_AUDIO_ARM;
}

int radio_tx_audio_feed(const int16_t *s, int n)
{
#if TX_AUDIO_ARM_ENABLED
    if (tx_audio_src != RADIO_TX_AUDIO_ARM)
        return -1;
    return play_audio_put(s, n);
#else
    (void)s;
    (void)n;
    return -1;
#endif
}

void radio_replay_audio(int on)
{
    cmd(0x65000000u | (on ? 1u : 0u));
}

void radio_src_stream(int on)
{
    cmd(on ? 0x7C010001u : 0x7C000000u);        /* the probe: slot 1 (the source), on; or off */
}

static void bt_audio_words(void)
{
    int src = tx_audio_src >= 0 ? tx_audio_src : ptt_src >= 0 ? ptt_src : bt.audio ? 2 : 0;
    int out = radio_audio_out ? radio_audio_out : bt.audio ? 2 : 1;
    int all = src | ssb_rx_isb_bits(radio.mode, dsp_from_sd);   /* ISB's transmitter, once unlocked (ssb_rx.h) */

    if (!bt.audio && out == 2)
        out = 1;                        /* no headset: not silence */
    if (all != bt_src_sent) {
        cmd(0x7B000000u | (uint32_t)all);
        bt_src_sent = all;
        LOGI("TX audio from the %s", src == 4 ? "ARM" : src == 3 ? "USB codec (PC)"
             : src ? "Bluetooth headset" : "microphone");
    }
    if (out != bt_out_sent) {
        cmd(0x77000000u | (uint32_t)out);
        bt_out_sent = out;
    }
}

/* Stock's AF knob, with a headset connected and its AF output "headset
 * only" (stock's default), turns the headset's own AF gain; with "headset
 * and speaker" the AF gain, which the headset then follows [FW 0x2002F2CC,
 * 0x200109D8; the 52 word, 0x2011A85C]. Ours: the headset alone (word 77,
 * 2) is "headset only". */
int radio_af_is_bt(void)
{
    return bt_out_sent == 2;
}

int radio_audio_route(void)
{
    return bt_out_sent;
}

void radio_init(void)
{
    /* the microphone's PTT (P5_5, MICPTT, ptt_poll()): a GPIO input, its
     * input buffer on. It is off after reset, and nothing before us need
     * have turned it on: without it PPR(5) reads 0 and the PTT does
     * nothing (an IC-705E with an HM-243, issue #14) [HW] */
    pins_gpio(5, 1u << 5);
    pins_input(5, 1u << 5);
    dsp_words();
    if (radio_fpga_ours)
        cmd(fpga_link_formats());       /* the SHARC: our FPGA's formats */
    rf_pins();
    rf_init();
    stock_outputs();
    ref_start();
    tx_calibration();
    rx_calibration();
    sub_lmx_init();                     /* the V/UHF LO, now that all of the above is up */
    /* The front end's DACs and frames once more. After a power-off the set-up
     * above, before stock_outputs(), does not hold: 144 and 430 MHz deaf
     * until a warm restart; this step alone brings them back [HW,
     * 2026-12-25]. The first stays: the drive at 0 as early as may be. */
    rf_init();
    radio.rf_gain = 255;                /* as 2300FF03 above */
    radio.bt_volume = 0x33;             /* as 52808033 above */
    radio.smeter = -1;                  /* no status word yet */
    radio.quiet = radio.carrier = -1;
}

/* ------------------------------------------------------------ the front end */

/* The band records (band_from, radio_band_of) and radio_can_tune are in
 * drivers/radio_band.c, where the host tests run them. */

/* Records 0..24 (to 74.8 MHz) take the HF path: the HF band-pass and
 * low-pass filters, RXS alone; from 25 MHz (record 17) up a local
 * oscillator mixes it to the IF first. 25..28 are VHF and UHF. Records
 * 19..24 (30..74.8 MHz) were read in the emulator once its sub-CPU
 * reported the radio's diode-matrix model code (71 4d 70): with 00 00 00
 * stock refused them (2026-12-15) [VM]. */
#define HF_TOP_BAND 24

/* HF band-pass filter: byte 1 of the 40-bit frame, record byte 17 [VM] */
static const uint8_t hf_bpf[HF_TOP_BAND + 1] = {
    0x0E, 0x46, 0x2A, 0x62, 0x62, 0x62, 0x1C, 0x1C, 0x1C, 0x1C,
    0x54, 0x54, 0x54, 0x54, 0x38, 0x38, 0x38, 0x38, 0x38,
    0x38, 0x38, 0xF0, 0xF0, 0xF0, 0xF0,
};

/* DAC 2 channel 2: the tuning voltage of a tracking band-pass filter in
 * front of the receiver, per radio. Wrong by a few tens of steps and the
 * signal is gone.
 *
 * The emulator's stock firmware, with a blank EEPROM, used 0x10 at 76.5,
 * 0x40 at 88.0, 0x6E at 98.1, 0x82 at 102.3, 0x9C at 107.9 MHz [VM]. On
 * the user's radio those are 0x1C..0x2B too high: swept by hand with two
 * stations, 2026-12-10, the quietest audio was at 0x2A for 89.5 MHz and
 * 0x56 for 102.1 MHz, each about +-0x10 wide [HW]. So the stock firmware
 * takes it from the radio's calibration in the EEPROM (not found yet); here
 * a straight line through the two points, 3.5 steps per MHz. "dsp dac 2 2
 * VALUE" tries other values on the air. */
static uint8_t clamp_dac(int v)
{
    return (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v);
}

static uint8_t wfm_tune_dac(uint32_t khz)
{
    return clamp_dac(0x2A + ((int)khz - 89500) * 35 / 10000);
}

/* ------------------------------------------------ the receiver's calibration
 *
 * Stock's calibration struct, 0x203EBD97 in its RAM, is the EEPROM's
 * 0x3FD00 (see CAL_PO below). Three parts of it belong to the receiver,
 * read once by rx_calibration(). The groups there are by frequency:
 * 0 below 25 MHz, 1 to 74.8 MHz, 2 to 400 MHz, 3 from 400 MHz (band_group).
 *
 * - 0x3FD00, CAL_SMETER: the S-meter, per group three 16-bit words,
 *   little-endian: the DSP's S-meter field at S0, S9 and S9+60 dB
 *   (radio_smeter_scaled below; DSP.md "The S-meter table"). On the user's radio
 *   052 0CA 1FF, 051 0BD 1F3, 05F 0CD 1FD, 05B 0C6 1F6; blank-EEPROM
 *   stock's defaults are in cal_sm[] [HW, VM].
 * - 0x3FE0C, CAL_RXGAIN: per group three bytes. The first two are the
 *   receiver's gain as stock gives it to its DSP in the 27 word (bits
 *   15..8): the first without a preamp (OFF or ATT), the second with one
 *   (P.AMP1 or P.AMP2; V/UHF's one preamp). The third is not known. Blank
 *   EEPROM: 4a 37 20, 38 31 26, 72 37 2d, 68 41 2d, the 27 words stock
 *   sends there (DSP.md "Preamp"); the user's radio: 48 31 20, 3a 32 26,
 *   7f 32 2d, 89 48 2d, and stock sent 27004800 on 14.1 MHz with no
 *   preamp and at 435 MHz, 27003200 on 98.1 MHz [VM, the radio's EEPROM in
 *   the emulator, 2026-12-12]. Stock's DSP multiplies the signal's
 *   amplitude by it before its S-meter's log (0x12BE36: 103.68 log10(g x
 *   amplitude x k) + 363.58) [stock DSP code]. Ours does not, so the
 *   correction is made here: see radio_smeter_scaled().
 * - 0x3FE7E, CAL_TRACK: the V/UHF tracking filters, DAC 2 channels 2 and
 *   3, at 108, 146, 200 MHz and then 400, 435, 470 MHz. The user's radio
 *   72 29, 9f 81, dd e0, 97 43, c2 66, fc 8d. Stock goes in straight
 *   lines between them: its sweep in the emulator (400..470 and 118..174
 *   MHz, every 5 or 10 MHz) matched within one step [VM]. */
#define CAL_SMETER 0x3FD00
#define CAL_RXGAIN 0x3FE0C
#define CAL_TRACK  0x3FE7E

static uint16_t cal_sm[4][3] = {        /* blank-EEPROM stock's [VM] */
    { 0x03D, 0x0FC, 0x22E }, { 0x039, 0x0F9, 0x228 },
    { 0x075, 0x0D5, 0x207 }, { 0x06F, 0x0C3, 0x1F4 },
};
static uint8_t cal_gain[4][2] = {       /* [no preamp, preamp] */
    { 0x4A, 0x37 }, { 0x38, 0x31 }, { 0x72, 0x37 }, { 0x68, 0x41 },
};
static uint8_t cal_track[6][2];         /* ch2, ch3 at at[] in vuhf_tune_dacs */
static int cal_track_ok;                /* cal_track read, no FF in it */

/* the group of band record @band (band_from[], radio_band.c): stock's by the
 * frequency, 25 MHz up in group 1 [FW] */
static int band_group(int band)
{
    return band <= 16 ? 0 : band <= 24 ? 1 : band <= 27 ? 2 : 3;
}

/* the 27 word's gain byte for @band with preamp @pre */
static uint8_t rx_gain(int band, int pre)
{
    int g = band_group(band);

    return cal_gain[g][pre <= RADIO_PAMP2];
}

/* 103.68 log10(@num / @den), rounded: what a gain of @num instead of
 * @den moves stock's S-meter field. Integers only (no FPU here): log2 in
 * 16.16 fixed point, bit by bit, then 103.68 log10(2) = 31.2108. */
static int field_shift(int num, int den)
{
    uint32_t x = (uint32_t)(((uint64_t)num << 16) / (uint32_t)den);
    int32_t l = 0;

    while (x >= 2u << 16) {
        x >>= 1;
        l += 1 << 16;
    }
    while (x < 1u << 16) {
        x <<= 1;
        l -= 1 << 16;
    }
    for (int32_t b = 1 << 15; b; b >>= 1) {
        x = (uint32_t)((uint64_t)x * x >> 16);
        if (x >= 2u << 16) {
            x >>= 1;
            l += b;
        }
    }
    int64_t n = (int64_t)l * 312108;    /* 31.2108 x 10^4 */
    int64_t d = (int64_t)10000 << 16;

    return (int)((n + (n >= 0 ? d / 2 : -d / 2)) / d);
}

/* Our DSP's S-meter field was set to read what stock's does on the user's
 * radio at 98.1 MHz WFM (dsp/status.c, SM_OFFSET), where stock's DSP had
 * the gain byte 0x32 [VM]. Stock's field moves 103.68 log10(g / 0x32)
 * from there with the byte g of the band it is on; ours stays. */
#define GAIN_REF 0x32

static int cal_shift[4][2];             /* field_shift(cal_gain, GAIN_REF) */

static void rx_calibration(void)
{
    uint8_t b[24];

    if (eeprom_read(CAL_SMETER, b, 24) == 0) {
        for (int g = 0; g < 4; g++) {
            uint16_t x[3];

            for (int i = 0; i < 3; i++)
                x[i] = (uint16_t)(b[6 * g + 2 * i] | b[6 * g + 2 * i + 1] << 8);
            /* a blank or broken row keeps the default */
            if (x[0] < x[1] && x[1] < x[2] && x[2] <= 0x3FF)
                memcpy(cal_sm[g], x, sizeof x);
        }
    }
    if (eeprom_read(CAL_RXGAIN, b, 12) == 0)
        for (int g = 0; g < 4; g++)
            if (b[3 * g] && b[3 * g] != 0xFF && b[3 * g + 1] && b[3 * g + 1] != 0xFF) {
                cal_gain[g][0] = b[3 * g];
                cal_gain[g][1] = b[3 * g + 1];
            }
    if (eeprom_read(CAL_TRACK, b, 12) == 0) {
        cal_track_ok = 1;
        for (int i = 0; i < 12; i++)
            if (b[i] == 0xFF)
                cal_track_ok = 0;
        if (cal_track_ok)
            memcpy(cal_track, b, 12);
    }
    for (int g = 0; g < 4; g++)
        for (int p = 0; p < 2; p++)
            cal_shift[g][p] = field_shift(cal_gain[g][p], GAIN_REF);
    LOGI("RX cal: S-meter %03x %03x %03x / %03x %03x %03x / %03x %03x %03x / %03x %03x %03x",
         cal_sm[0][0], cal_sm[0][1], cal_sm[0][2], cal_sm[1][0], cal_sm[1][1], cal_sm[1][2],
         cal_sm[2][0], cal_sm[2][1], cal_sm[2][2], cal_sm[3][0], cal_sm[3][1], cal_sm[3][2]);
    LOGI("RX cal: gain %02x %02x / %02x %02x / %02x %02x / %02x %02x (S-meter %d %d / %d %d / %d %d / %d %d), tracking %s",
         cal_gain[0][0], cal_gain[0][1], cal_gain[1][0], cal_gain[1][1],
         cal_gain[2][0], cal_gain[2][1], cal_gain[3][0], cal_gain[3][1],
         cal_shift[0][0], cal_shift[0][1], cal_shift[1][0], cal_shift[1][1],
         cal_shift[2][0], cal_shift[2][1], cal_shift[3][0], cal_shift[3][1],
         cal_track_ok ? "from the EEPROM" : "not in the EEPROM: defaults");
}

/* Above 108 MHz two tracking filters, DAC 2 channels 2 and 3: a straight
 * line through the radio's two CAL_TRACK points either side of @khz (the
 * end ones carried on past the ends), rounded. Without them, the
 * emulator's blank-EEPROM values: 118.5 MHz a5 36, 145.0 b8 74, 433.0
 * b6 88 [VM], a line through the VHF two, the UHF one as it is. */
static void vuhf_tune_dacs(uint32_t khz, uint8_t *ch2, uint8_t *ch3)
{
    static const int at[6] = { 108000, 146000, 200000, 400000, 435000, 470000 };

    if (cal_track_ok) {
        int p = khz >= 400000 ? 3 : 0;          /* the band's first point */
        int i = p + ((int)khz >= at[p + 1]);    /* the segment: p..p+1 or p+1..p+2 */
        int span = at[i + 1] - at[i], d = (int)khz - at[i];
        uint8_t *v = ch2;

        for (int c = 0; c < 2; c++, v = ch3) {
            int y0 = cal_track[i][c], y1 = cal_track[i + 1][c];
            int n = (y1 - y0) * d;

            *v = clamp_dac(y0 + (n + (n >= 0 ? span / 2 : -span / 2)) / span);
        }
        return;
    }
    if (khz >= 400000) {
        *ch2 = 0xB6;
        *ch3 = 0x88;
        return;
    }
    *ch2 = clamp_dac(0xA5 + ((int)khz - 118500) * 19 / 26500);
    *ch3 = clamp_dac(0x36 + ((int)khz - 118500) * 62 / 26500);
}

/* P.AMP / ATT on HF, kept per band record (stock keeps it per band; its
 * records had it off below 11 MHz and P.AMP1 from there) [VM]. 0 in
 * hf_pre[] means "not chosen yet": the default. */
static uint8_t hf_pre[HF_TOP_BAND + 1];

/* V/UHF's preamplifier, on or off (on the default): byte 0 of the 24-bit
 * frame, bit 4 on VHF (records 25..27), bit 3 on UHF (28), as F4JGF read
 * stock 1.40 (their fork of Open705, fabb0fd, MIT). Receive only: transmit
 * sends a 24-bit frame of its own (tx_on). [not yet tried on a radio] */
static uint8_t vuhf_off[2];             /* [UHF] */

static uint8_t vuhf_f24(int band)
{
    uint8_t b = band == 25 ? 0x90 : band == 28 ? 0x28 : 0x50;

    return vuhf_off[band == 28] ? (uint8_t)(b & ~(band == 28 ? 0x08 : 0x10)) : b;
}

static int preamp_of(int band)
{
    if (band < 0 || band > HF_TOP_BAND)
        return band > HF_TOP_BAND && vuhf_off[band == 28] ? RADIO_PAMP_OFF : RADIO_PAMP1;
    if (!hf_pre[band])
        return band >= 9 ? RADIO_PAMP1 : RADIO_PAMP_OFF;
    return hf_pre[band] - 1;
}

/* The 40-bit frame's first three bytes on HF for @band with @pre (DSP.md
 * "Port 6 serial outputs", 14.1 MHz) [VM]:
 *   P.AMP1  c0 54 4c    byte 0 bits 7 and 6
 *   P.AMP2  a0 54 4c    byte 0 bits 7 and 5
 *   OFF     00 55 4c    byte 1 bit 0: the preamp bypassed
 *   ATT     10 55 0c    byte 0 bit 4 the attenuator in, byte 2 bit 6 clear
 * Byte 1's other bits are the band-pass filter, byte 2 is 54 below 1.6 MHz.
 * Bytes 2..4 from 25 MHz up, per record (stock, P.AMP1/2) [VM]:
 *   17, 18 (25..30)   4c a1 51        21, 22 (40..50)   62 21 41
 *   19, 20 (30..40)   4c 21 51        23 (50..60)       62 91 41
 *                                     24 (60..74.8)     61 91 41 */
static void hf_frame(int band, int pre, uint8_t *f40)
{
    static const uint8_t b0[RADIO_PREAMPS] = { 0xC0, 0xA0, 0x00, 0x10 };
    uint8_t b2 = band == 0 ? 0x54 : band <= 20 ? 0x4C : band <= 23 ? 0x62 : 0x61;

    f40[0] = b0[pre];
    f40[1] = (uint8_t)(hf_bpf[band] | (pre >= RADIO_PAMP_OFF));
    f40[2] = (uint8_t)(b2 & (pre == RADIO_ATT ? ~0x40 : 0xFF));
    f40[3] = band <= 16 ? 0x48 : band <= 18 ? 0xA1 : band <= 22 ? 0x21 : 0x91;
    f40[4] = band <= 16 ? 0x32 : band <= 20 ? 0x51 : 0x41;
}

/* The DSP hears only "preamp in" or "out" (also for ATT): the 27 word with
 * the radio's gain byte for that (rx_gain; blank-EEPROM stock 27003700 and
 * 27004A00, 27004100 on 430 MHz, DSP.md "preamp") [VM]. Our DSP does not
 * use it; radio_smeter_scaled() makes the S-meter's correction instead. */
static uint32_t preamp_word(int band, int pre)
{
    return 0x27000000 | (uint32_t)rx_gain(band, pre) << 8;
}

/* The PA unit's latching relays, on the 24-bit frame (three 74HC4094 on
 * PASTB, service manual p92). Read at the pins in the emulator, stock
 * 705E140, every HF band record and the V/UHF bands (2026-12-10) [VM]:
 *
 * - Six HF low-pass filters, each a relay with a set and a reset coil:
 *   LPF 0..3 set 0x80, 0x20, 0x08, 0x02 of byte 2 and reset the bit below
 *   it (0x40, 0x10, 0x04, 0x01); LPF 4, 5 the same with 0x80 / 0x20 of
 *   byte 1, LPF 6 (30..74.8 MHz) 0x08 of byte 1. Which LPF each band
 *   record uses is hf_lpf[] below.
 * - One relay between the HF and the V/UHF path: byte 0 bit 2 to HF,
 *   bit 1 to V/UHF.
 *
 * A coil only gets a pulse, ORed onto the frame's resting value: between
 * two HF filters, reset the old one 4.5 ms, both 7 ms, set the new one
 * 4.5 ms; V/UHF to HF, bit 2 for 7 ms, with the set coil 11 ms, bit 2
 * again 14 ms; HF to V/UHF, bit 1 with the old filter's reset coil 13 ms.
 * Then the resting value again. rf_init()'s power-on "02 55 55" resets
 * every filter and puts the path on V/UHF, so without these pulses no HF
 * filter is ever in: the HF antenna is cut off and only leakage is heard
 * (the "very low HF and AM sensitivity" of the first HF version). */
static const uint8_t hf_lpf[HF_TOP_BAND + 1] = {
    0, 0, 1, 1, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5,
    5, 6, 6, 6, 6, 6,
};

static int lpf_in = -1;                 /* the HF filter set; -1: none, path on V/UHF */

static void relay_frame(const uint8_t *rest, uint32_t coils, int ms)
{
    uint8_t f[3];

    for (int i = 0; i < 3; i++)
        f[i] = (uint8_t)(rest[i] | coils >> (8 * i));
    rf_frame(RF_FRAME24, f);
    if (ms)
        delay_ms(ms);
}

/* the coil bits (byte 0 in bits 7..0, byte 1 in 15..8, byte 2 in 23..16)
 * of LPF @n's set coil; its reset coil is the next bit down */
static uint32_t lpf_set_coil(int n)
{
    return n < 4 ? 0x800000u >> (2 * n) : 0x8000u >> (2 * (n - 4));
}

static void switch_relays(int lpf, const uint8_t *rest)
{
    if (lpf == lpf_in)
        return;
    if (lpf >= 0 && lpf_in >= 0) {              /* HF to HF */
        uint32_t off = lpf_set_coil(lpf_in) >> 1, on = lpf_set_coil(lpf);

        relay_frame(rest, off, 5);
        relay_frame(rest, off | on, 7);
        relay_frame(rest, on, 5);
    } else if (lpf >= 0) {                      /* V/UHF to HF */
        relay_frame(rest, 0x04, 7);
        relay_frame(rest, 0x04 | lpf_set_coil(lpf), 11);
        relay_frame(rest, 0x04, 14);
    } else {                                    /* HF to V/UHF */
        relay_frame(rest, 0x02 | lpf_set_coil(lpf_in) >> 1, 14);
    }
    relay_frame(rest, 0, 0);
    lpf_in = lpf;
}

#define TX_DRIVE 0x00                   /* DAC 1 channel 0: the least drive */

/* the receive set-up front_end() last sent, for transmit to go back to */
static uint8_t rx_f40[5], rx_f24[3], rx_dac2[2];

/* The 40- and 24-bit frames, the DACs and RXS/VRXS/URXS for @band, at @hz */
static void front_end(int band, uint32_t hz)
{
    uint8_t f40[5], f24[3] = { 0x40, 0, 0 };
    uint8_t ch2 = 0xFF, ch3 = 0xFF, ch4 = 0xFF;
    int pre = preamp_of(band);

    if (band <= HF_TOP_BAND) {                  /* HF path: fixed band-pass filters */
        hf_frame(band, pre, f40);
        /* DAC 2 channel 4 from 25 MHz up: a3 on 28.5; on 50.1 bd, 55 c4,
         * 70.2 b6 (65 kept 55's); ff from 30 to 50 MHz [VM] */
        if (band >= 17 && band <= 18)
            ch4 = 0xA3;
        else if (band >= 23)
            ch4 = hz < 54000000 ? 0xBD : hz < 68000000 ? 0xC4 : 0xB6;
        rf_rx_path(0, 0);
    } else {                                    /* VHF (25..27) and UHF (28) */
        f40[0] = 0x10;
        f40[1] = 0xF1;
        f40[2] = 0x21;
        f40[3] = band == 28 ? 0x12 : 0x14;
        f40[4] = band == 28 ? 0x7A : 0x4A;
        f24[0] = vuhf_f24(band);
        if (band == 25)
            ch2 = wfm_tune_dac(hz / 1000);
        else
            vuhf_tune_dacs(hz / 1000, &ch2, &ch3);
        rf_rx_path(band != 28, band == 28);
    }
    radio.preamp = pre;
    if (band != radio.band) {
        /* channel 0: the transmit drive level (DSP.md "RF power"). Stock
         * holds 0x93 there (RF POWER 50 %; its lowest power point seen was
         * 0x3F); ours 0, the least there is, until transmit is tried
         * without a dummy load. Channel 1 (0x61 in stock's transmit) is
         * left 0, channel 2 as stock. */
        static const uint8_t dac1[8] = { TX_DRIVE, 0x00, 0x44, 0, 0, 0, 0, 0 };

        rf_frame(RF_FRAME40, f40);
        rf_frame(RF_FRAME24, f24);
        switch_relays(band <= HF_TOP_BAND ? hf_lpf[band] : -1, f24);
        for (int c = 0; c < 8; c++)
            rf_dac(RF_DAC1, c, dac1[c]);
        for (int c = 0; c < 8; c++)
            if (c < 2 || c > 4)
                rf_dac(RF_DAC2, c, 0);
        rf_dac(RF_DAC2, 4, ch4);
        cmd(preamp_word(band, pre));
    }
    rf_dac(RF_DAC2, 2, ch2);                    /* tracking: every frequency */
    rf_dac(RF_DAC2, 3, ch3);
    memcpy(rx_f40, f40, sizeof rx_f40);
    memcpy(rx_f24, f24, sizeof rx_f24);
    rx_dac2[0] = ch2;
    rx_dac2[1] = ch3;
}

/* ------------------------------------------------------------ the modes */

/* The words the stock firmware sends for each mode, from its MODE screen at
 * 14.1036 MHz, and for each filter and AGC (DSP.md "Mode", "Filter
 * passband", "AGC"; WFM from "WFM broadcast receiving") [VM].
 *   - The 02 word's low nibble says the demodulator group, with bit 2 set
 *     below 25 MHz: SSB 4, AM 5, CW/FM/RTTY 6. From 25 MHz up (where the
 *     local oscillator mixes) without it: USB 020001A0 on 28.5 and 50.1,
 *     020001A4 on 7.1, FM 020001A2 on 144 MHz [VM, 2026-12-15].
 *   - 00 40 dd 06: dd is the demodulator (SSB 01, CW/AM/FM 03, RTTY 09)
 *     with NB 0x40, NR 0x20, auto notch 0x10. WFM sends none.
 *   - 20 / 21: the filter's passband, FIL1..3 (SSB: two wider before
 *     them). 22: the mode code twice and
 *     the TX bandwidth; FM's FIL2 and FIL3 are FM-N, code 0B.
 *   - 23 carries the RF gain in byte 2 and the AGC in the low byte: the
 *     time constant's index - 1 (0.1, 0.2, 0.3, 0.5, 0.8, 1.2, 1.6, 2.0,
 *     2.5, 3.0, 4.0, 5.0, 6.0, 7.0 s). FAST / MID / SLOW per mode: SSB
 *     0.3/2.0/6.0 s and AM 3.0/5.0/7.0 s measured; CW and RTTY 0.1/0.5/1.2 s
 *     from the MID measured and Icom's defaults [inferred]; FM only FAST.
 *   - The digital voice modes: FM's words, FIL1 (15 kHz: the DSP filters
 *     the channel itself), with our own mode codes in 22 (src/dsp/rx.h:
 *     0x20 D-STAR .. 0x26 NXDN 9600), which stock's DSP program does not
 *     have. Ours reads the code and runs that mode's receiver [HW: DMR]. */
static const struct {
    uint8_t group;                      /* the 02 word's low bits, HF */
    uint8_t dem;                        /* the 00 word's demodulator bits; 0 none */
    uint8_t agc[3];                     /* 23's low byte: FAST, MID, SLOW */
    uint32_t bfo;                       /* 11 */
    uint32_t filter[RADIO_FILTERS];     /* 20 / 21: widest first; 0 none */
    uint32_t code, code_narrow;         /* 22; FIL2 and FIL3 when they differ */
    uint32_t w42;                       /* 42; 0 none */
} modes[RADIO_MODES] = {
    [RADIO_LSB]  = { 4, 0x01, { 0x02, 0x07, 0x0C }, 0x11000000,
                     { 0x20C280C8, 0x20C280A0, 0x20C28078, 0x20C2986C, 0x20C2B060 }, 0x22010113, 0, 0x4201C222 },
    [RADIO_USB]  = { 4, 0x01, { 0x02, 0x07, 0x0C }, 0x11000000,
                     { 0x208280C8, 0x208280A0, 0x20828078, 0x2082986C, 0x2082B060 }, 0x22000013, 0, 0x4201C222 },
    [RADIO_CW]   = { 6, 0x03, { 0x00, 0x03, 0x05 }, 0x11000258,
                     { 0x2042983C, 0x2103C20A, 0x2103C205 }, 0x22020213, 0, 0x4201C222 },
    [RADIO_RTTY] = { 6, 0x09, { 0x00, 0x03, 0x05 }, 0x1100084D,
                     { 0x2042D088, 0x210DD20A, 0x210DD205 }, 0x22040413, 0, 0x4221C222 },
    /* RTTY-R: RTTY's words, our DSP program's mode code 0x05 (RX_RTTYR,
       dsp/rx.h), so the SHARC's ssb.c hears the upper sideband (mark 2125);
       receive only (tx_guard_emission has no case for it: TXG_NO_MODE) */
    [RADIO_RTTYR] = { 6, 0x09, { 0x00, 0x03, 0x05 }, 0x1100084D,
                      { 0x2042D088, 0x210DD20A, 0x210DD205 }, 0x22050513, 0, 0x4221C222 },
    [RADIO_AM]   = { 5, 0x03, { 0x09, 0x0B, 0x0D }, 0x11000000,
                     { 0x200118B4, 0x20019078, 0x2002083C }, 0x220A0A13, 0, 0x4201C222 },
    [RADIO_FM]   = { 6, 0x03, { 0x00, 0x00, 0x00 }, 0x11000000,
                     { 0x21000027, 0x2100001D, 0x21000017 }, 0x220C0C13, 0x220B0B13, 0x4201C222 },
    [RADIO_WFM]  = { 2, 0, { 0x00, 0x00, 0x00 }, 0x11000000, { 0 }, 0x22000F13, 0, 0 },
#define DV_MODE(code) { 6, 0x03, { 0x00, 0x00, 0x00 }, 0x11000000, \
                        { 0x21000027, 0, 0 }, 0x22000013 | (code) << 16 | (code) << 8, 0, 0x4201C222 }
    [RADIO_DV]     = DV_MODE(0x20),
    [RADIO_DMR]    = DV_MODE(0x21),
    [RADIO_YSF]    = DV_MODE(0x22),
    [RADIO_P25]    = DV_MODE(0x23),
    [RADIO_M17]    = DV_MODE(0x24),
    [RADIO_NXDN48] = DV_MODE(0x25),
    [RADIO_NXDN96] = DV_MODE(0x26),
#undef DV_MODE
    /* FreeDV: USB's words (FIL2, 300..2700 Hz), our mode code 0x27 */
    [RADIO_FDV]  = { 4, 0x01, { 0x02, 0x07, 0x0C }, 0x11000000,
                     { 0x2082986C }, 0x22272713, 0, 0x4201C222 },
};

/* the digital voice modes: with our DSP program (from the card), whose
 * armlink.c is their front end; stock's would fall back to WFM there */
static int dv_ready(int mode)
{
    return dsp_from_sd;
}

/* BOOT.BIN links radio.c without rtos/settings.c (as remote/dsp_cmd.c):
 * there FreeDV's mode reads 700D and is not kept */
void settings_get(struct settings *s) __attribute__((weak));
void settings_set(const struct settings *s) __attribute__((weak));

volatile int radio_fdv_here;

const char *radio_fdv_name(int m)
{
    static const char *const names[RADIO_FDV_MODES] = { "700D", "700E", "1600" };

    return m >= 0 && m < RADIO_FDV_MODES ? names[m] : "?";
}

int radio_fdv_mode(void)
{
    struct settings s;

    if (!settings_get)
        return RADIO_FDV_700D;
    settings_get(&s);
    return s.fdv_mode < RADIO_FDV_MODES ? s.fdv_mode : RADIO_FDV_700D;
}

/* modes/fdv.c opens that modem when it next runs */
void radio_set_fdv_mode(int m)
{
    struct settings s;

    if (m < 0 || m >= RADIO_FDV_MODES || !settings_get || !settings_set)
        return;
    settings_get(&s);
    s.fdv_mode = (uint8_t)m;
    settings_set(&s);
}

int radio_mode_ok(int mode, uint32_t hz)
{
    if (mode < 0 || mode >= RADIO_MODES || !radio_can_tune(hz))
        return 0;
    if (mode == RADIO_CWR)
        return 0;                       /* its mode code is not known yet */
    if (RADIO_MODE_FDV(mode))
        return radio_fdv_here && dv_ready(mode);    /* only where the modem is */
    if (RADIO_MODE_DV(mode))
        return dv_ready(mode);
    /* every mode anywhere the radio tunes (WFM too, which stock keeps to the
     * broadcast band): the dial keeps the mode across the bands */
    return 1;
}

/* Each mode keeps its filter and its AGC, as the stock firmware does; 0 is
 * "not chosen yet": stock's FIL2, the one before the last (FM: the widest)
 * and MID */
static uint8_t mode_filter[RADIO_MODES], mode_agc[RADIO_MODES];

/* the filters @mode has: stock's three (DV: one), and in SSB two wider
 * before them, 5.0 and 4.0 kHz for eSSB (issue #31), stock's 0x20 word with
 * a higher top edge (src/dsp/main.c receiver_word: 0xC8 x 25 Hz = 5 kHz) */
int radio_filter_count(int mode)
{
    int n = 0;

    if (mode < 0 || mode >= RADIO_MODES)
        return 0;
    while (n < RADIO_FILTERS && modes[mode].filter[n])
        n++;
    return n;
}

/* the wide SSB filters need our DSP program (its receiver takes any width);
 * stock's has never been seen with more than 3.6 kHz */
int radio_filter_ok(int mode, int f)
{
    if (f < 0 || f >= radio_filter_count(mode))
        return 0;
    return dsp_from_sd || radio_filter_count(mode) - f <= 3;
}

static int filter_of(int mode)
{
    int n = radio_filter_count(mode), f;

    if (!n)
        return -1;                      /* WFM: no choice */
    if (RADIO_MODE_DV(mode) || RADIO_MODE_FDV(mode))
        return 0;                       /* the one only (FreeDV: 300..2700 Hz; its FIL picks 700D/700E/1600) */
    f = mode_filter[mode] - 1;
    if (!mode_filter[mode] || !radio_filter_ok(mode, f))
        f = mode == RADIO_FM ? 0 : n - 2;
    return f;
}

void radio_mode_keep(int mode, int filter, int agc)
{
    if (mode < 0 || mode >= RADIO_MODES)
        return;
    if (filter >= 0 && radio_filter_ok(mode, filter))
        mode_filter[mode] = (uint8_t)(filter + 1);
    if (agc >= RADIO_AGC_FAST && agc <= RADIO_AGC_SLOW && mode != RADIO_FM && mode != RADIO_WFM &&
        !RADIO_MODE_DV(mode))
        mode_agc[mode] = (uint8_t)(agc + 1);
}

int radio_mode_filter(int mode)
{
    return mode >= 0 && mode < RADIO_MODES ? filter_of(mode) : -1;
}

static int agc_of(int mode)
{
    if (mode == RADIO_FM || mode == RADIO_WFM || RADIO_MODE_DV(mode))
        return RADIO_AGC_FAST;
    return mode_agc[mode] ? mode_agc[mode] - 1 : RADIO_AGC_MID;
}

int radio_func_ok(int func, int mode)
{
    if (func == RADIO_FUNC_PREAMP)
        return radio.band >= 0;
    if (func == RADIO_FUNC_ATT)
        return radio.band >= 0 && radio.band <= HF_TOP_BAND;
    if (RADIO_MODE_DV(mode))
        return 0;                       /* none of the rest: the DSP's receiver does it all */
    switch (func) {
    case RADIO_FUNC_NB:     return mode != RADIO_FM && mode != RADIO_WFM;
    case RADIO_FUNC_NR:     return mode != RADIO_WFM && !RADIO_MODE_FDV(mode);  /* NR would smear the modem */
    case RADIO_FUNC_NOTCH:  return mode == RADIO_LSB || mode == RADIO_USB || mode == RADIO_AM ||
                                   mode == RADIO_FM;
    case RADIO_FUNC_AGC:    return mode != RADIO_FM && mode != RADIO_WFM;
    case RADIO_FUNC_FILTER: return mode != RADIO_WFM && !ssb_rx_active(mode, dsp_from_sd);
    default:                return 0;
    }
}

/* the 01 word: bit 11 the audio on (the squelch open), bit 0 set in WFM
 * as the stock firmware keeps it, clear in the other modes (DSP.md, "Mute
 * while switching": 0184xx51 around a change, 0184xx50 after) [VM].
 * Bit 14: the stock firmware sends it both ways on HF (01841E50 after a
 * band change, 01845E50 after transmitting); here without it the USB
 * audio went silent (-96.7 dBFS at 680 kHz AM) [HW, 2026-12-10], so set. */
static uint32_t audio_word(int open)
{
    return (open ? 0x01845E50u : 0x01845650u) | (radio.mode == RADIO_WFM);
}

/* the mute pulse the stock firmware sends after a preamp or filter change */
static void mute_pulse(void)
{
    cmd(audio_word(radio.squelch_open) | 1);
    cmd(audio_word(radio.squelch_open));
}

/* 00 40 dd 06 for @mode with NB, NR and the auto notch where the mode has them */
static uint32_t func_word(int mode)
{
    uint32_t dd = modes[mode].dem;

    if (radio.nb && radio_func_ok(RADIO_FUNC_NB, mode))
        dd |= 0x40;
    if (radio.nr && radio_func_ok(RADIO_FUNC_NR, mode))
        dd |= 0x20;
    if (radio.notch && radio_func_ok(RADIO_FUNC_NOTCH, mode))
        dd |= 0x10;
    return fpga_link_word00(0, 0x00400006 | dd << 8);
}

/* SET > Tone Control/TBW's SSB RX HPF / LPF, Hz (0 OFF; passband.h) */
volatile int radio_ssb_hpf, radio_ssb_lpf;
volatile int radio_pbt[RADIO_MODES];
volatile int radio_rx_soft;
volatile uint8_t radio_fil_preset[FILP_MODES][3];
_Static_assert(FILP_MODES == RADIO_AM + 1, "presets for LSB .. AM");
volatile int radio_want_passband;
uint32_t radio_passband;
/* SSB's TX bandwidth (passband.h PASSBAND_TBW_...), in the 22 word's low
 * byte; MID, the 300..2700 Hz our SHARC program always sent, until a UI
 * sets it (none does yet) */
volatile int radio_ssb_tbw = PASSBAND_TBW_MID;

int radio_pbt_ok(int mode)
{
    if (ssb_rx_active(mode, dsp_from_sd))
        return 0;                       /* DSB, ISB: fixed passbands (ssb_rx.h) */
    return mode == RADIO_LSB || mode == RADIO_USB || mode == RADIO_CW || mode == RADIO_CWR ||
           mode == RADIO_RTTY || mode == RADIO_RTTYR;
}

int radio_shape_of(int mode)
{
    int soft = radio_rx_soft;

    if (mode == RADIO_LSB || mode == RADIO_USB)
        return soft & PASSBAND_SOFT_SSB ? PASSBAND_SOFT : PASSBAND_SHARP;
    if (mode == RADIO_CW || mode == RADIO_CWR)
        return soft & PASSBAND_SOFT_CW ? PASSBAND_SOFT : PASSBAND_SHARP;
    return PASSBAND_SHARP;
}

/* with our SHARC program, the filter's shape (70); the filter's 20/21
 * word (the slot's preset or stock's; in SSB with the HPF / LPF; moved by PBT), then 22 (FM-N for FM's
 * FIL2 and FIL3; in SSB with the TBW) */
uint32_t radio_filter_word(int mode, int f)
{
    int p, n = radio_filter_count(mode), s = radio_filter_slot(mode, f);
    uint32_t w;

    if (f < 0 || f >= n)
        return 0;
    if (s >= 0 && mode < FILP_MODES && (p = radio_fil_preset[mode][s]) && filp_slot_ok(mode, p) &&
        (w = filp_word(mode, p - 1, &modes[mode].filter[n - 3])))
        return w;
    return modes[mode].filter[f];
}

/* the stock FIL1..3 slot (0..2) of @mode's filter @f, whose preset it
 * keeps (radio_fil_preset, settings.h fil_preset) and CI-V names it by;
 * -1 for SSB's two wide ones before them, and for none */
int radio_filter_slot(int mode, int f)
{
    int n = radio_filter_count(mode);

    if (f < 0 || f >= n)
        return -1;
    return n < 3 ? f : f - (n - 3) >= 0 ? f - (n - 3) : -1;
}

static void filter_words(int mode, int f)
{
    uint32_t w = radio_filter_word(mode, f);
    uint32_t code = f && modes[mode].code_narrow ? modes[mode].code_narrow : modes[mode].code;  /* FM only */

    if (mode == RADIO_LSB || mode == RADIO_USB) {
        w = passband_word(w, radio_ssb_hpf, radio_ssb_lpf);
        int tbw = radio_ssb_tbw;

        if (!dsp_from_sd && passband_tbw_wide_hz(tbw))
            tbw = PASSBAND_TBW_WIDE;    /* stock's program does not know them */
        /* a wide one: the guard counts the wider signal before the SHARC
           hears of it. Narrower again only while nothing transmits: the
           SHARC keeps a transmission's width to its end (tx.c) */
        tx_guard_set_ssb_wide(passband_tbw_wide_hz(tbw));
        code = passband_tbw_word(code, tbw);
        int tx_lo, tx_hi;

        passband_tbw_edges(code, &tx_lo, &tx_hi);
        tx_guard_set_ssb_edges(tx_lo, tx_hi);   /* 60 m's 2.8 kHz (tx_guard.h) */
    }
    if (radio_pbt_ok(mode))
        w = passband_shift_word(w, radio_pbt[mode]);
    if (ssb_rx_active(mode, dsp_from_sd)) {
        /* DSB or ISB chosen (QUICK MENU): their passband and our SHARC
           program's mode code for them in place of the sideband's
           (ssb_rx.h; DSB transmits DSB, ISB is locked: tx_guard) */
        w = ssb_rx_passband_word(mode, dsp_from_sd);
        code = ssb_rx_code_word(mode, dsp_from_sd, code);
    }
    if (dsp_from_sd)
        cmd(passband_shape_word(radio_shape_of(mode)));
    cmd(w);
    radio_passband = w;
    cmd(code);
}

int radio_rx_side(int *carrier, int *lower, int *bfo)
{
    int mode = radio.mode;

    if (!radio.rx || mode < 0 || mode >= RADIO_MODES)
        return 0;
    *carrier = mode == RADIO_AM || mode == RADIO_FM;
    *lower = mode == RADIO_LSB || mode == RADIO_RTTY;
    /* the 11 word's low half: the carrier's offset, Hz (CW 600, RTTY's mark 2125) */
    *bfo = (int)(modes[mode].bfo & 0xFFFF);
    return 1;
}

int radio_rx_passband(int *lo, int *hi)
{
    int a, b, carrier, lower, bfo;

    if (!radio_rx_side(&carrier, &lower, &bfo) || !passband_edges(radio_passband, &a, &b))
        return 0;
    passband_rf(a, b, lower, bfo, lo, hi);
    return *lo < *hi;
}

static void mode_words(int mode, int band)
{
    int group = modes[mode].group, f = filter_of(mode);

    if (band >= 17 && mode != RADIO_WFM)
        group &= 3;                     /* from 25 MHz up: no HF bit */
    cmd(0x01845E51);                    /* muted while the DSP changes */
    cmd(0x020001A0 | (uint32_t)group);
    if (modes[mode].dem)
        cmd(func_word(mode));
    /* CW: our DSP at CW PITCH (stock's 600 Hz in the table; upstream's
     * keyer, 9bd89ef) */
    cmd(mode == RADIO_CW && dsp_from_sd ? 0x11000000 | (uint32_t)radio_key.pitch : modes[mode].bfo);
    key_resend = 1;                     /* the keyer's words again (radio_key_poll) */
    if (f >= 0) {
        filter_words(mode, f);
    } else {
        cmd(modes[mode].code);
        radio_passband = 0;
    }
    if (modes[mode].w42)
        cmd(modes[mode].w42);
    if (RADIO_MODE_DV(mode))
        cmd(0x73020602);                /* the rates of the modes on the ARM (src/modes/modes.h LINK_WORD) */
    if (RADIO_MODE_FDV(mode))
        cmd(0x73060606);                /* FreeDV's: all 8 kHz (modes.h LINK_FDV_WORD) */
}

static volatile uint32_t sub_hz, sub_sent = 0xFFFFFFFF;
static volatile uint32_t sub_sent_at;   /* ticks() when sub_sent went out */
static volatile int lo_settled;         /* LO_LOCK_MS since then (ticks() wraps); radio_sub_apply's only */
static volatile int sub_tx, sub_tx_sent;   /* transmit, to the sub-CPU: asked, done */

/* The V/UHF LO (the sub-CPU's LMX2571, used from 25 MHz up) set up again
 * once the radio is: sublink_radio_init() says why. From radio_init(),
 * after the stock GPIO and REFV, before the first radio_set(). The wait is
 * for REFV's low-pass (P8_14 to the TCXO's VCONT, SM p77), whose parts are
 * not known: a margin, in a start that takes seconds. The sub-CPU forgets
 * the frequency with it: sent again by the next radio_sub_apply(). */
#define LMX_SETTLE_MS 100

int radio_pll_unlk(void)
{
    return PPR(0) >> 4 & 1;
}

/* How long the LO has after a new frequency before UNLK counts: the
 * LMX2571 locks in well under a millisecond, the sub-CPU takes the
 * frequency over its link first; a wide margin. */
#define LO_LOCK_MS 200

int radio_lo_bad(void)
{
    uint32_t hz = radio_rx_hz(radio.hz);

    if (!radio.rx || hz < 25000000u)    /* the LO is off below 25 MHz */
        return 0;
    if (sub_hz != sub_sent)             /* not sent yet: its lock not known */
        return 0;
    /* settled: radio_sub_apply's to say (one writer, #107: written here
       from any task it raced a new frequency's lo_settled = 0, and UNLK
       of a LO still locking read as bad: a needless drop below 470 MHz) */
    if (!lo_settled)
        return 0;
    return radio_pll_unlk();
}

/* The sub-CPU's resets (sublink_stats) when the LO's init was last asked;
 * LMX_NOT_YET before radio_init(). lcd_on()'s sublink_start() resets the
 * sub-CPU, which undoes the init; in ShackBox it runs in the gui task once
 * the start screen is read (splash.h), which can be after radio_init() in
 * the dsp task: then radio_sub_apply() (the gui task, after lcd_on) asks
 * again (Fix 2026-12-19: V/UHF dead after a start, HF fine). */
#define LMX_NOT_YET 0xFFFFFFFFu
static volatile uint32_t lmx_resets = LMX_NOT_YET;

struct radio_start_times radio_start_times;

static uint32_t start_ms(void)          /* since power-on (ticks(): wraps after 716 s) */
{
    return ticks() / TICKS_PER_MS;
}

static void sub_lmx_init(void)
{
    delay_ms(LMX_SETTLE_MS);
    lmx_resets = sublink_stats()->resets;
    sublink_radio_init();
    sub_sent = 0xFFFFFFFF;
    radio_start_times.lmx_ms = start_ms();
    LOGI("V/UHF LO init asked (radio_init), the sub-CPU reset %u times so far",
         (unsigned)lmx_resets);
}

/* the sub-CPU reset after the LO's init: the init and the frequency again
 * (the gui task, the link's owner, right after the reset's frames) */
static void sub_lmx_again(void)
{
    lmx_resets = sublink_stats()->resets;
    sublink_radio_init();
    sub_sent = 0xFFFFFFFF;
    radio_start_times.again_ms = start_ms();
    radio_start_times.again_n++;
    LOGW("the sub-CPU was reset after the V/UHF LO's init: init asked again, the frequency sent again");
}

void radio_note_sub_start(uint32_t from_ms)
{
    radio_start_times.sub_start_ms = from_ms;
    LOGI("sub-CPU started (lcd_on, its reset %u) at %lu ms; V/UHF LO init %s", sublink_stats()->resets,
         (unsigned long)from_ms, lmx_resets == LMX_NOT_YET ? "not asked yet: in order" : "asked before it");
}

uint32_t radio_sub_sent_hz(void)
{
    return sub_sent;
}

/* Sub-CPU register 2: TEMP_PWS always, TDS (the TX LED, bit 1) while
 * transmitting, RDS (the RX LED, bit 0) while something is received
 * (radio_rx_led), and the Bluetooth module's BTHOP / BT_TEST as bt.c wants them
 * (radio_sub2_bt); sent when that changes or the sub-CPU restarted (its
 * outputs back to their defaults). From radio_poll(), and from the
 * Bluetooth task, which switches its module on while the DSP still
 * starts, before radio_poll() runs. Under the link's lock, so the value
 * looked at is the value sent. */
int radio_rx_led(void)
{
    if (sub_tx_sent || !radio.rx)
        return 0;
    return RADIO_MODE_DV(radio.mode) ? call_rx_active() : radio.squelch_open;
}

void radio_sub2_send(void)
{
    static int sent = -1;
    static unsigned blocks;
    uint8_t r2;

    sublink_lock();
    r2 = (uint8_t)(0x04 | (sub_tx_sent ? 0x02 : 0) | radio_rx_led() | radio_sub2_bt);
    if (sublink_stats()->blocks != blocks) {
        blocks = sublink_stats()->blocks;
        sent = -1;
    }
    if (r2 != sent) {
        sublink_write(2, &r2, 1);
        sent = r2;
        radio_sub2_sent = r2;
    }
    sublink_unlock();
}

struct radio_state radio = { .band = -1, .mode = RADIO_WFM };

/* the frequency the receiver is on for the station @hz: with RIT on, @hz
 * plus the offset (the display keeps @hz, as stock) */
uint32_t radio_rx_hz(uint32_t hz)
{
    return radio.rit_on ? (uint32_t)((int32_t)hz + radio.rit) : hz;
}

/* the station @shown (as shown) in @mode, the radio tuned to @hz: the
 * front end when the band record changes, the DSP's words when the mode
 * changes, then the frequency; -1 if the radio cannot. @hz is where the
 * receiver is (radio_set: radio_rx_hz), or, with XFC held, where the
 * transmitter would go (xfc_poll). A key-up's retune is tx_retune's (the
 * DSP's word and the LO only) */
static uint32_t hw_hz;                  /* where set_at, tx_retune or rx_retune last put the radio (XFC's) */

static int set_at(uint32_t shown, uint32_t hz, int mode)
{
    struct radio_route route;
    int band;

    /* the band record and the sub-CPU's frequency (radio_band.c): with
     * the 800 MHz option, above 470 MHz the UHF front end (record 28) and
     * the harmonic sub-CPU frequency, so the LO's second harmonic mixes
     * @hz down to the IF (drivers/rx800.h). The front end cannot track up
     * there, so reception is weak and UNTESTED (docs/RX800.md). */
    if (!radio_mode_ok(mode, hz) || radio_band_route(shown, hz, &route) < 0)
        return -1;
    band = route.band;
#ifdef SBX_RX800
    /* the scope's span first, before the receiver goes there: never wider
     * than what keeps its window and products clear of cellular */
    if (radio.scope_khz > rx800_scope_max_khz(hz, scope_fpga_max_khz()))
        radio_scope_span(rx800_scope_max_khz(hz, scope_fpga_max_khz()));
#endif
    front_end(band, hz);
    if (mode != radio.mode || band != radio.band || !radio.rx)
        mode_words(mode, band);
    else if (mode == RADIO_FM && radio.filter != filter_of(mode)) {
        cmd(0x01845E51);                        /* its width changed in FM (radio_mode_keep: a code plug channel */
        filter_words(mode, filter_of(mode));    /* left): the DSP's too */
    }
    radio.band = band;
    radio.mode = mode;
    radio.filter = filter_of(mode);
    radio.agc = agc_of(mode);
    cmd(0x13000000 | (hz / 100 & 0xFFFFFF));    /* in 100 Hz; the rest: the sub-CPU */
    scope_window(hz);                           /* 12, after 13 as stock */
    radio_rf_gain(radio.rf_gain);               /* 23, with the mode's AGC */
    cmd(audio_word(1));
    radio.squelch_open = 1;                     /* squelch() closes it again if it must */
    radio.channel_busy = 1;                     /* not known yet */
    radio.rx = 1;
    radio.hz = shown;
    tx_guard_set_dial(shown);                   /* on a code plug channel, or off it: where the radio is (tx_guard.h) */
    sub_hz = route.sub_hz;
    hw_hz = hz;
    radio_band_tuned(shown, hz);
    if (radio.scope_khz > radio_scope_max_khz())     /* stock's FPGA: the scope */
        radio_scope_span(radio_scope_max_khz());     /* to what it has */
    return 0;
}

/* @hz (as shown) in @mode, the receiver where RIT puts it (radio_rx_hz);
 * -1 if the radio cannot */
int radio_set(uint32_t shown, int mode)
{
    return set_at(shown, radio_rx_hz(shown), mode);
}

/* THE transmit frequency of a key-up by @src (tx_guard.h TXG_SRC_*), the
 * one place it is worked out: the base is the frequency shown, or
 * duplex's shown -/+ the repeater offset (duplex.h duplex_plan: the
 * operator's FM/DV voice with DUP- or DUP+ in force); dTX goes on top of
 * the base, SPLIT replaces it (txfreq.h txfreq_plan; stock: split and
 * duplex are not used together, so with SPLIT in force for @src the plan
 * reads simplex). RIT never (it moves only the receiver). *@hz always
 * set; *@dup (may be 0) what duplex did, for tx_poll's refusals; TXF_OK,
 * or why not (txfreq.h). */
int radio_tx_freq(int src, uint32_t *hz, struct duplex_tx *dup)
{
    struct duplex_tx own;
    struct duplex_tx *d = dup ? dup : &own;

    duplex_plan(src, radio.mode, radio.hz, radio_rx_hz(radio.hz), d);
    if (txfreq_split() && txfreq_src_ok(src)) {
        d->tx_hz = radio.hz;            /* SPLIT replaces the base: no offset */
        d->dir = DUP_SIMPLEX;
        d->offset = 0;
        d->from_auto = 0;
        d->ok = 1;
    }
    return txfreq_plan(src, radio.mode, radio.hz, d->tx_hz, radio.rit, hz);
}

/* RIT (DSP.md: stock sends nothing of its own for it, only the receive
 * frequency moves) [VM]: @on 0/1 (-1 as it is), @hz the offset, kept to
 * +-9.99 kHz. The receiver goes there at once. */
void radio_rit(int on, int hz)
{
    int was_on = radio.rit_on, was = radio.rit;

    if (hz > RADIO_RIT_MAX)
        hz = RADIO_RIT_MAX;
    if (hz < -RADIO_RIT_MAX)
        hz = -RADIO_RIT_MAX;
    if (on >= 0)
        radio.rit_on = !!on;
    radio.rit = hz;
    if (radio.rx && radio_set(radio.hz, radio.mode) < 0) {
        radio.rit_on = was_on;          /* past what the receiver covers */
        radio.rit = was;
    }
}

int radio_tune(uint32_t hz)
{
    return radio_set(hz, radio.mode);
}

/* a filter (0 the widest) in the mode the radio is in; each mode keeps its own */
static int filter_can(int mode, int f)
{
    return radio.rx && radio_filter_ok(mode, f) && radio_func_ok(RADIO_FUNC_FILTER, mode);
}

/* the DSP's; what the mode keeps is not touched */
static void filter_now(int mode, int f)
{
    cmd(0x01845E51);                    /* muted while the DSP changes */
    filter_words(mode, f);
    cmd(audio_word(radio.squelch_open));
    radio.filter = f;
}

void radio_filter(int f)
{
    int mode = radio.mode;

    if (!filter_can(mode, f))
        return;
    mode_filter[mode] = (uint8_t)(f + 1);
    filter_now(mode, f);
}

/* radio_poll()'s: the filter asked, once the request @done it came with is
 * carried out. Taken and kept in one step: a page may leave a code plug
 * channel at any moment, and the width it puts back for the VFO is not to
 * be the channel's again (radio_mode_keep) */
static void filter_take(unsigned done)
{
    uint32_t irq = pins_irq_off();
    int mode = radio.mode, f = -1;

    if (radio_want_seq == done) {
        f = radio_want_filter >= 0 ? radio_want_filter : radio_filter_before;
        radio_want_filter = radio_filter_before = -1;
        if (f >= 0 && filter_can(mode, f))
            mode_filter[mode] = (uint8_t)(f + 1);
        else
            f = -1;
    }
    pins_irq_restore(irq);
    if (f >= 0)
        filter_now(mode, f);
}

/* AGC FAST / MID / SLOW in the mode the radio is in; FM and WFM: FAST only */
void radio_agc(int a)
{
    int mode = radio.mode;

    if (!radio.rx || a < 0 || a > 2 || !radio_func_ok(RADIO_FUNC_AGC, mode))
        return;
    mode_agc[mode] = (uint8_t)(a + 1);
    radio.agc = a;
    radio_rf_gain(radio.rf_gain);       /* 23: the RF gain and the AGC */
}

/* P.AMP1, P.AMP2, OFF or ATT on the HF band record the radio is on: the
 * 40-bit frame, 27, the mute pulse, as the stock P.AMP key (DSP.md
 * "Preamp") [VM]. On V/UHF P.AMP1 (on) or OFF: the 24-bit frame alone */
void radio_preamp(int p)
{
    int band = radio.band;
    uint8_t f40[5];

    if (!radio.rx || p < 0 || p >= RADIO_PREAMPS || !radio_func_ok(RADIO_FUNC_PREAMP, radio.mode))
        return;
    if (band > HF_TOP_BAND) {
        if (p != RADIO_PAMP1 && p != RADIO_PAMP_OFF)
            return;
        vuhf_off[band == 28] = p == RADIO_PAMP_OFF;
        rx_f24[0] = vuhf_f24(band);     /* and after a transmission (tx_off) */
        rf_frame(RF_FRAME24, rx_f24);
        mute_pulse();
        radio.preamp = p;
        return;
    }
    hf_pre[band] = (uint8_t)(p + 1);
    hf_frame(band, p, f40);
    rf_frame(RF_FRAME40, f40);
    memcpy(rx_f40, f40, sizeof rx_f40); /* the same after a transmission (tx_off) */
    if (preamp_word(band, p) != preamp_word(band, radio.preamp))
        cmd(preamp_word(band, p));
    mute_pulse();
    radio.preamp = p;
}

/* After the SHARC was booted again (another image): its words as after
 * the first boot, then the receiver at @hz in @mode as it was set up (the
 * front end kept what it had: only the DSP forgot). The scope and the
 * volume go again too. */
int radio_restart(uint32_t hz, int mode)
{
    dsp_words();
    if (radio_fpga_ours)
        cmd(fpga_link_formats());       /* the SHARC: our FPGA's formats */
    scope_force = 1;
    radio.rx = 0;                       /* radio_set: every mode word again */
    radio.smeter = -1;
    radio.quiet = radio.carrier = -1;
    if (radio_set(hz, mode) < 0)
        return -1;
    radio_volume(radio.volume);
    radio_bt_volume(radio.bt_volume);
    if (radio.scope_khz)
        radio_scope_span(radio.scope_khz);
    return 0;
}

/* NB, NR, auto notch: 0 off, 1 on, -1 as it is. They stay set across
 * modes; the 00 word carries them only in the modes that have them. NR
 * on also sends its level as stock does (DSP.md "NB and NR levels") [VM]:
 * SET > Voice Modes' NR LVL (rx_dsp.h), stock's default 4, 46 00 00 04,
 * until the settings are read. */
void radio_funcs(int nb, int nr, int notch)
{
    int nr_was = radio.nr;

    if (nb >= 0)
        radio.nb = !!nb;
    if (nr >= 0)
        radio.nr = !!nr;
    if (notch >= 0)
        radio.notch = !!notch;
    if (!radio.rx || !modes[radio.mode].dem)
        return;
    cmd(func_word(radio.mode));
    if (radio.nr && !nr_was)
        cmd(rx_dsp_nr ? rx_dsp_nr : rx_dsp_nr_word(4));
}

/* AF gain 0..255: the low byte of 50 80 80 xx [VM] */
void radio_volume(int v)
{
    if (v < 0)
        v = 0;
    if (v > 255)
        v = 255;
    radio.volume = v;
    cmd(0x50808000 | (uint32_t)v);
}

/* The headset's AF gain 0..255: the low byte of 52 80 80 xx. Stock keeps
 * it beside the AF gain in its settings (0x6D0 after the AF gain's 0x6CF)
 * and sends it there [FW 0x20060A5C, 0x2011A880; VM: 52808033 at the
 * start, the AF output setting switched]. */
void radio_bt_volume(int v)
{
    if (v < 0)
        v = 0;
    if (v > 255)
        v = 255;
    radio.bt_volume = v;
    cmd(0x52808000 | (uint32_t)v);
}

/* RF gain 0..255: the third byte of 23 00 RR AA, the low byte the AGC, 00
 * (AGC-F) in WFM [VM: turning RF GAIN down sent 2300FD00 .. 2300F000 in FM;
 * 245 showed as 96%] */
void radio_rf_gain(int v)
{
    if (v < 0)
        v = 0;
    if (v > 255)
        v = 255;
    radio.rf_gain = v;
    cmd(0x23000000 | (uint32_t)v << 8 | modes[radio.mode].agc[agc_of(radio.mode)]);
}

/* The squelch level, as the stock firmware's SQL byte (DSP.md, "FM
 * squelch"). The DSP gets no word for it; squelch() below opens and closes
 * the audio from the S-meter and, in FM, our SHARC's noise reading. */
void radio_sql(int v)
{
    radio.sql = v < 0 ? 0 : v > 255 ? 255 : v;
}

/* ------------------------------------------------------------ status words */

/* The DSP's status words (DSP.md, "Status words"): the ARM sends 80000000
 * and reads with FFFFFFFF; the top nibble is the type. Types 1, 2, 8 and F
 * end the frame, any other is followed by one more word. 00000000 means
 * nothing more. The stock firmware polls every 2.4 ms whether P7_6 asks or
 * not [VM]; on the radio the SHARC answered plain polls with type-1 words
 * (1C600000), about 100 a second polled every 10 ms [HW, 2026-12-10].
 *
 * The stock firmware's RSPI3 state machine [FW 0x20118E68, 0x2011913C,
 * 0x2011EEA8] is copied below, step by step: read_frame(), status_words()
 * and cmd(). Every word to the DSP goes through cmd(). What the radio did
 * with simpler rules [HW, 2026-12-10]: words clocked out with P7_6 low came
 * shifted by bytes, and reading on while P7_6 stayed high stopped the
 * SHARC (status words and audio) until it was started again.
 *
 * Type 1 and 9: bits 25..16 the S-meter (0x100 is S9 on the stock screen,
 * at 14.1 MHz [VM]); type 9 also says the ADC overloads. */
/* On by default; "fm status off" stops the polls (and so the S-meter and
 * the squelch) [HW, 2026-12-10: 10 000 words, the squelch closed and
 * opened, no stop]. */
volatile int radio_status_on = 1;

uint32_t radio_words[RADIO_WORDS];      /* the last words that came, for "fm" */
unsigned radio_words_n;

/* FM's tone squelch reading's age (squelch()) */
static uint32_t tone_at;                /* ticks() at the last reading (file_word) */
#define TONE_STALE_MS 250               /* a reading older than this counts as none: shut */

static uint8_t meter_new;               /* an S-meter word came (file_word), not judged by squelch() yet */

static void file_word(uint32_t w)
{
    unsigned type = w >> 28;

    radio_words[radio_words_n++ % RADIO_WORDS] = w;
    if (type == 2 && (w >> 24 & 0xF) == 0xC && dsp_from_sd) {
        radio_tone_reading = (int)(w & 0x7FFF);       /* ours: the tone squelch, 2C 00 rr rr (dsp/tonesq.h) */
        tone_at = ticks();
    } else if (type == 1 && (w >> 26 & 3) == 1 && dsp_from_sd) {
        radio_tx.comp_db10 = (int)(w >> 16 & 0x3FF);  /* ours: COMP's meter (dsp/status.c) */
    } else if (type == 1 && (w >> 26 & 3) == 2 && dsp_from_sd) {
        radio_tx.key_hold = (int)(w >> 16 & 1);       /* ours: BK-IN, the keyer busy */
    } else if (VOX_LVL_IS(w) && dsp_from_sd) {
        vox_levels((int)(w >> 8 & 0xFF), (int)(w & 0xFF));    /* ours: VOX's levels (dsp/voxlvl.h, #118) */
    } else if (type == 1 || type == 9) {
        radio.smeter = (int)(w >> 16 & 0x3FF);
        meter_new = 1;
        radio.ovf = type == 9;
        radio.stereo = type == 1 && dsp_from_sd && (w & 0x8000) != 0;  /* ours: WFM's pilot */
        /* ours: FM's noise squelch reading (dsp/armlink.h, #116) */
        radio.quiet = type == 1 && dsp_from_sd && (w & 0x4000) ? (int)(w & 0xFF) : -1;
        /* ours: AM's carrier reading (#288), on FM's scale */
        radio.carrier = type == 1 && dsp_from_sd && (w & 0x6000) == 0x2000 ? am_sql_quiet((int)(w & 0xFF)) : -1;
    }
}

/* Counters for "fm": polls sent, polls the SHARC did not answer, commands
 * that had to wait for P7_6 (frames after which P7_6 stayed high: dsp_stale) */
struct radio_link_stats radio_link;

/* One frame, as the stock state machine reads it [FW 0x2011913C, state 6]:
 * a word, then another only while the frame goes on and P7_6 is high.
 * dsp_read() keeps the pause after a frame's last word (dsp.c). */
static void read_frame(void)
{
    for (int n = 0; n < 8; n++) {
        uint32_t w = dsp_read();

        if (w)
            file_word(w);
        if (dsp_frame_ends(w) || !dsp_has_data())
            break;
    }
}

/* A poll [FW 0x20118E68, states 3 to 5]: with P7_6 already high the frame
 * is read at once; else 80000000, and the frame if P7_6 rises within the
 * wait (stock: 5344 ticks, on P7_6's pin interrupt). */
static void status_words(void)
{
    link_busy++;
    status_frame();
    link_busy--;
}

static uint32_t asked_at;               /* ticks() at the last poll sent: a word read later is no older (rx_look.h) */

static void status_frame(void)
{
    if (!dsp_has_data()) {
        radio_link.polls++;
        asked_at = ticks();
        dsp_word(fpga_link_out(0x80000000u));
        if (!dsp_wait_data(300)) {
            radio_link.silent++;
            return;
        }
    }
    read_frame();
}

/* A command word [FW 0x20118E68, state 1]. The stock firmware sends one
 * only while P7_6 is low; with it high it drops the word (its queue sends
 * it again). Here: read the frame that is waiting, give P7_6 up to 2 ms to
 * fall, then send; 960 ticks (about 30 us) before the next transfer. */
static void cmd(uint32_t w)
{
    link_busy++;
    if (dsp_has_data()) {
        radio_link.waited++;
        read_frame();
        dsp_wait_idle(2000);
    }
    dsp_word(fpga_link_out(w));
    dsp_pause_us(30);
    if (fpga_link_off_due()) {          /* a forced off came in the middle (radio_tx_force_off) */
        uint32_t o = fpga_link_force_off(0x00000002 | rx_func_byte() << 8);

        if (o) {
            dsp_word(fpga_link_out(o));
            dsp_pause_us(30);
        }
    }
    link_busy--;
}

/* @m, our DSP's S-meter field, as stock's S value: through the radio's
 * 3-point table of the group the receiver is on (CAL_SMETER) to 0 at S0,
 * 8191 at S9, 16383 at S9+60 dB, the slope kept past the ends, capped at
 * 17293 [FW 0x200B46D4, 0x200B48F0; DSP.md "The S-meter squelch"]. The
 * band's gain byte first moves @m where stock's DSP would have it. */
int radio_smeter_scaled(int m)
{
    static const int y[3] = { 0, 8191, 16383 };
    int band = radio.band, pre = radio.preamp;
    int g = band < 0 ? 0 : band_group(band);
    const uint16_t *x = cal_sm[g];
    int i, s;

    if (band >= 0)
        m += cal_shift[g][pre <= RADIO_PAMP2];
    i = m < x[1] ? 0 : 1;
    s = y[i] + (m - x[i]) * (y[i + 1] - y[i]) / (x[i + 1] - x[i]);
    return s > 17293 ? 17293 : s;
}

/* The DSP's S-meter field (radio.smeter, 0..0x3FF) in dB over S9, as the
 * stock screen draws it: through the radio's calibration for the band
 * (radio_smeter_scaled: 0 S0, 8191 S9, 16383 S9+60 dB), then 54 dB from S0
 * to S9 and 60 dB above, straight lines [FW; DSP.md "The S-meter
 * table"]. With blank-EEPROM stock's HF table that gives what injected
 * words showed in the emulator at 14.1 MHz: 0x080 about S3.5, 0x0C0 about
 * S6, 0x100 S9, 0x140 +13 dB, 0x200 +50 [VM]. Full scale at +60. */
int radio_smeter_db(int m)
{
    int s = radio_smeter_scaled(m);

    if (s <= 0)
        return -54;
    if (s < 8191)
        return s * 54 / 8191 - 54;
    s = (s - 8191) * 60 / 8192;
    return s > 60 ? 60 : s;
}

/* The squelch, as the stock firmware does it in WFM [FW 0x200B46D4,
 * 0x200B48F0; DSP.md "The S-meter squelch"]. WFM has no noise squelch, so:
 *   - SQL below 127 (50%): always open;
 *   - from 127: open while S > S_T, S_T = (SQL - 127) * 16383 / 128, and
 *     S_T + 364 to open again once closed. S is radio_smeter_scaled().
 * So 50% opens on any signal, about 75% needs S9, 100% about S9+60 dB.
 * In FM with our SHARC program, the noise squelch too (fm_sql.h, #116):
 * SQL 1..126 the noise test alone, from 127 the noise test at its
 * tightest and the S-meter's; SQL 0 open. In AM the same with its carrier
 * test (#288). With stock's program (no reading) as WFM.
 * Closed: bit 11 of the 01 word clear (audio_word); our SHARC fades the
 * audio over 5 ms (dsp/sqramp.h).
 * In FM, TSQL / DTCS too (tone_sql.h): the audio only on the asked tone
 * or code, after the noise and S-meter tests. */
static struct fm_sql fm_sq;             /* FM's noise squelch (fm_sql.h) */
static struct fm_sql fm_ch;             /* the same test for channel_busy, at its own level */
struct tone_cfg radio_tone = { TONE_OFF, TONE_CTCSS_DEFAULT, TONE_DCS_DEFAULT, 0 };
volatile int radio_tone_burst, radio_tone_reading, radio_tone_open = 1;
volatile int radio_tone_scan, radio_tone_found = -1;    /* tone scan (#120) */
static struct tone_gate tone_g;
static struct tone_scan tone_sc;
static int tone_shut;                   /* the last squelch() was closed by the tone alone */
static int air_heard;                   /* FM: a carrier, whatever tone it has: Busy Lockout's (radio_poll) */
static int air_open = 1;                /* ... open before the tone's gate: a signal (chan_busy.h) */
static uint32_t air_reads;              /* ... those it judged, counted: none, or none lately, is "cannot tell" */

/* milliseconds that do not jump when ticks() wraps (every 716 s): the
 * gate's clock; called at least every few seconds */
static uint32_t tone_ms(void)
{
    static uint32_t ms, at;
    uint32_t d = (ticks() - at) / TICKS_PER_MS;

    ms += d;
    at += d * TICKS_PER_MS;
    return ms;
}

static struct radio_look look_now;      /* the last reading, dated (look_read) */
static struct chan_own own_tx;          /* channel_busy after our own transmission */

static int own_wait(void)
{
    static uint32_t seen;
    int reading = look_now.n != seen;

    seen = look_now.n;
    return chan_own_step(&own_tx, 0, reading, look_now.there_ms);
}

static void squelch(void)
{
    int open = 1, quiet = -1, carrier = 1;
    int s_over = 1;                     /* the S-meter over SQL's level, or not asked */
    static uint32_t sq_at;              /* ticks() at the last call */
    static uint32_t sq_hz;
    static int sq_mode = -1;
    uint32_t dt = (ticks() - sq_at) / TICKS_PER_MS;

    sq_at = ticks();
    if (radio.hz != sq_hz || radio.mode != sq_mode) {
        fm_sql_reset(&fm_sq);           /* a new channel: its first reading decides */
        fm_sql_reset(&fm_ch);
        sq_hz = radio.hz;
        sq_mode = radio.mode;
    }
    if (radio.mode == RADIO_FM) {
        int q = radio.quiet;

        if (dsp_from_sd && q < 0 && radio.smeter < 0)
            q = 0;                      /* ours, no word yet: as an empty channel */
        open = fm_sql_step(&fm_sq, radio.sql, q, dt > 1000 ? 1000 : dt);
        quiet = radio.quiet;            /* no word yet: not known, so busy */
        carrier = fm_sql_step(&fm_ch, FM_BUSY_SQL, quiet, dt > 1000 ? 1000 : dt);
    } else if (radio.mode == RADIO_AM) {
        quiet = radio.carrier;
        open = am_sql_step(&fm_sq, radio.sql, quiet, dt > 1000 ? 1000 : dt);
        carrier = am_sql_step(&fm_ch, FM_BUSY_SQL, quiet, dt > 1000 ? 1000 : dt);
    }

    /* Not in the digital voice modes: there the audio is the vocoders'
     * (voc_cmd.c), silence without a call. DMR direct sends in one
     * timeslot of two, so the S-meter rose and fell with them and the
     * squelch came and went in the middle of an over [HW, the user,
     * 2026-12-12: "sometimes sound, sometimes none"]. */
    if (radio.sql >= 127 && radio.mode < RADIO_DV) {
        int t = (radio.sql - 127) * 16383 >> 7;

        s_over = radio.smeter >= 0 && radio_smeter_scaled(radio.smeter) > t;
        /* the S-meter's own hysteresis: while only the tone keeps it
         * shut, the S-meter's part was open */
        if (!radio.squelch_open && !tone_shut)
            t += 364;
        open = open && radio.smeter >= 0 && radio_smeter_scaled(radio.smeter) > t;
    }
    /* FM's TSQL / DTCS (tone_sql.h), here where the noise squelch and
     * the S-meter's have decided: the audio only on the asked tone or
     * code, our DSP's reading timed here (150 ms to open, 200 ms to
     * shut); open in every other mode and with OFF / TONE */
    uint32_t now_ms = tone_ms();        /* each call, so it never misses a wrap */

    if (radio.mode == RADIO_FM) {
        /* the reading comes in its own word (2C, file_word) every few
         * polls, only from our DSP: none for TONE_STALE_MS, or stock's
         * program (never one), counts as no tone, so TSQL / DTCS stay
         * shut and OFF / TONE open as before */
        uint32_t age = ticks() - tone_at;
        int r = age < TONE_STALE_MS * TICKS_PER_MS ? radio_tone_reading : 0;

        if (!r)                         /* held stale: ticks() wrapping never makes an old one new */
            tone_at = ticks() - TONE_STALE_MS * TICKS_PER_MS;
        radio_tone_open = tone_gate(&tone_g, &radio_tone, r, now_ms);
        /* tone scan (#120): which CTCSS tone is heard, from the same
           reading; receive only, the gate above is not changed by it */
        static int scan_was;

        if (radio_tone_scan != scan_was) {
            scan_was = radio_tone_scan;
            tone_scan_reset(&tone_sc);
        }
        if (radio_tone_scan)
            radio_tone_found = tone_scan_step(&tone_sc, r, now_ms);
    } else {
        tone_gate_reset(&tone_g);
        radio_tone_open = 1;
        radio_tone_scan = 0;            /* tone scan: FM only */
    }
    air_heard = open && carrier;        /* SQL 0 is open on an empty channel: the carrier's own test with it */
    tone_shut = open && !radio_tone_open;
    air_open = open;
    if (meter_new) {
        meter_new = 0;
        air_reads++;
    }
    open = open && radio_tone_open;
    /* Sent on a change, and again every second: a lost 01 word left our
       SHARC's squelch open with the ARM's closed, full FM noise on the
       USB audio until the next PTT [HW, 2026-12-11]. */
    static uint32_t sent_at;

    if (open != radio.squelch_open || ticks() - sent_at > 1000 * TICKS_PER_MS) {
        cmd(audio_word(open));
        radio.squelch_open = open;
        sent_at = ticks();
    }
    /* after our own transmission: what radio.quiet and the S-meter say is
       still from before it. 1 stays (tx_on) until a reading of the receiver
       back on the channel has come, and that one decides alone (#308) */
    if (own_wait()) {
        fm_sql_reset(&fm_ch);
        return;
    }
    radio.channel_busy = radio.mode == RADIO_AM ? am_sql_busy(s_over, quiet, carrier)
                                                : fm_sql_busy(quiet, carrier, radio.sql, open);
}

/* The readings dated, for the scans (rx_look.h): a turn before the DSP is
 * asked, then its new word, if one came. Written here in the radio task,
 * read in the gui task (above it) and the console's: whole, interrupts off. */
static struct rx_look rx_look;

static void look_turn(void)
{
    struct rx_look_at a = { .now = ticks(), .hz = hw_hz, .mode = radio.mode, .band = radio.band };

    a.sent = sub_sent == sub_hz;        /* the gui task writes sub_sent last */
    a.sent_at = sub_sent_at;
    rx_look_turn(&rx_look, &a);
}

static void look_read(void)
{
    static uint32_t reads;
    struct radio_look l;
    uint32_t irq;

    if (air_reads == reads)
        return;
    reads = air_reads;
    l.n = look_now.n + 1;
    l.hz = radio.hz;
    l.mode = radio.mode;
    l.there_ms = rx_look_there(&rx_look, asked_at);
    l.sent_ms = rx_look.sent_ms;
    l.jump = rx_look.jump;
    l.locked = hw_hz < 25000000u || !radio_pll_unlk();  /* as radio_lo_bad() reads it */
    l.quiet = radio_sql_reading(radio.mode);
    l.smeter = radio.smeter;
    irq = pins_irq_off();
    look_now = l;
    pins_irq_restore(irq);
}

int radio_look_get(struct radio_look *out)
{
    uint32_t irq = pins_irq_off();

    *out = look_now;
    pins_irq_restore(irq);
    return out->n != 0;
}

/* The band scope's sweep, @khz across, centred on the station (DSP.md,
 * "Band scope"; FW 0x2011FC24). Two words configure it:
 *   30  bits 23..20 a tag (counts 0..15 round, as stock; the sweeps come back with it, so
 *       scope_rx.c drops those made before), bits 17..8 the span in kHz,
 *       bit 2 set in the first of two words, as stock sends them;
 *   31  bits 8..0 f = 1536 / span (the SHARC's decimation: 1.536 MHz
 *       wide), bits 15..9 18 + ceil(10 log2 f), bit 16 f == 1.
 * Stock in WFM: 30103204 3100881E 30203200, +-25 kHz [VM]. */
static int ceil_10log2(int f)
{
    /* 2^(k/10), k = 0..9, times 1024 */
    static const uint16_t step[10] = { 1024, 1098, 1177, 1261, 1352, 1449, 1553, 1664, 1783, 1911 };
    int n = 0, k = 0;
    uint32_t r;

    while ((f >> (n + 1)) != 0)
        n++;                            /* 2^n <= f < 2^(n+1) */
    r = ((uint32_t)f << 10) >> n;       /* f / 2^n, 1024 .. 2047 */
    while (k < 10 && step[k] < r)
        k++;
    return 10 * n + k;
}

/* The scope's window (DSP.md "Band scope", the 12 word) [FW, VM]:
 * 12 xxxxxx is the window's centre minus the tuned frequency, in Hz,
 * signed 24-bit; 0 in CENTER mode. Stock in FIX mode, window 118.0 ..
 * 119.0 MHz, sent 12F9A466 at 118.916666 and 12D9DA60 at 121.0 MHz, after
 * each 13 word; the 30/31 words stay the span's.
 *
 * FIX here: the window's edges on multiples of the span, so it stays put
 * while the station is in it and moves a whole span when it leaves. */
uint32_t radio_scope_centre(uint32_t hz)
{
    uint32_t span = (uint32_t)radio.scope_khz * 1000, c = hz;

#ifdef SBX_RX800
    /* above 470 MHz (the 800 MHz option): always centred on the receiver,
     * whose span radio_scope_max_khz keeps clear of cellular; FIX edges
     * by hand never move it there */
    if (rx800_above(hz))
        return hz;
#endif
    if (radio.scope_fix && radio.scope_hi > radio.scope_lo)
        c = radio.scope_lo + (radio.scope_hi - radio.scope_lo) / 2;  /* edges by hand */
    else if (radio.scope_fix && span)
        c = hz / span * span + span / 2;
    /* Our FPGA's scope sees what the ADC sees, 0 .. 32.256 MHz: a window
     * reaching past either end is pushed back in whole, the station off its
     * centre (CENTER too; the screen marks it, ui/scope.c). */
    if (radio_fpga_ours && span)
        c = fpga_link_scope_clamp(c, hz, span);
    return c;
}

/* Open705's FPGA's scope: its own words (drivers/fpga_link.h) */
static void scope_ours_rate(int khz)
{
    uint32_t w[2];

    fpga_link_scope_rate(khz, w);
    cmd(w[0]);
    cmd(w[1]);
}

static void scope_ours_centre(uint32_t centre, uint32_t tuned, int force)
{
    static uint32_t sent = 0xFFFFFFFFu;
    uint32_t w = fpga_link_scope_centre(centre, tuned);

    if (w == sent && !force)
        return;
    cmd(w);
    sent = w;
}

/* The window: stock's 12 word (its centre less the tuned frequency); with
 * our FPGA also its centre as the ADC sees it (scope_ours_centre) */
static void scope_window(uint32_t hz)
{
    static int32_t sent = -1;           /* none yet: 12000000 at boot was 0 */
    int32_t off = (int32_t)(radio_scope_centre(hz) - hz);

    radio.scope_centre = radio_scope_centre(hz);
    if (radio_fpga_ours)
        scope_ours_centre(radio.scope_centre, hz, scope_force);
    scope_force = 0;
    if (off == sent)
        return;
    cmd(0x12000000u | ((uint32_t)off & 0xFFFFFF));
    sent = off;
}

/* CENTER (0) or FIX (1) */
void radio_scope_fix(int fix)
{
    radio.scope_fix = !!fix;
    if (radio.rx)
        scope_window(radio_rx_hz(radio.hz));
}

/* The widest span, kHz: stock's FPGA 1000 (the 30 word's field is 10
 * bits: a wider span spilt into the tag, and the SHARC's sweeps stopped
 * until it restarted, seen with 4096). Ours the whole 0 .. 32.256 MHz the
 * ADC sees (radio_scope_centre). */
static int scope_fpga_max_khz(void)
{
    return radio_fpga_ours ? fpga_link_scope_max_khz() : 1000;
}

int radio_scope_max_khz(void)
{
    int khz = scope_fpga_max_khz();

#ifdef SBX_RX800
    /* above 470 MHz (the 800 MHz option): no wider than keeps the window
     * and its products clear of cellular (rx800.h) */
    if (radio.rx)
        khz = rx800_scope_max_khz(radio_rx_hz(radio.hz), khz);
#endif
    return khz;
}

void radio_scope_span(int khz)
{
    static int tag;
    int f, k10;

    if (khz < 1)
        return;
    if (khz > radio_scope_max_khz())
        khz = radio_scope_max_khz();
    radio.scope_lo = radio.scope_hi = 0;        /* a span: FIX by spans again */
    k10 = khz > 1000 ? 1000 : khz;      /* the 30 and 31 words: stock's at most */
    f = k10 < 3 ? 511 : 1536 / k10;
    if (f < 1)
        f = 1;
    tag = (tag + 1) & 15;
    cmd(0x30000004u | (uint32_t)tag << 20 | (uint32_t)k10 << 8);
    cmd(0x31000000u | (uint32_t)(f == 1) << 16 | (uint32_t)(18 + ceil_10log2(f)) << 9 | (uint32_t)f);
    if (radio_fpga_ours)
        scope_ours_rate(khz);
    tag = (tag + 1) & 15;
    cmd(0x30000000u | (uint32_t)tag << 20 | (uint32_t)k10 << 8);
    scope_expect_tag(tag);
    radio.scope_khz = khz;
    if (radio.rx)
        scope_window(radio_rx_hz(radio.hz));         /* FIX: the window is the span's */
}

/* From the task that owns the sub-CPU link: the frequency into its
 * registers 6..10, BCD, 10 digits of Hz [VM: "fc 06 01 07 90 fe" for
 * 107.9 MHz]. It works out the front unit's oscillator from it.
 * Transmitting: register 11 bit 0. Stock writes "fc 0b 01 1f fe" when it
 * goes to transmit and "fc 0b 00 10 fe" back (register 12: the readings
 * it asks for; ours stays 3F, all), and the sub then sends the front
 * unit's oscillator again (USART1, FP_STB) [VM, 433 MHz, 2026-12-11]. */
volatile int radio_sub_cmd = -1, radio_sub_reg = -1, radio_sub_val;

/* The sub-CPU sends the frequency on FP_* only when it changes, and so
 * does radio_sub_apply(). An FPGA just configured (our own on trial,
 * fpga/rtl/fp_freq.sv) has not heard it yet: so 1 Hz up once, then the
 * frequency again, and it gets two words, the last the right one. */
static volatile int sub_resend;

void radio_sub_resend(void)
{
    sub_resend = 1;
}

void radio_sub_apply(void)
{
    uint32_t hz = sub_hz;
    uint8_t bcd[5];
    uint32_t v = hz;

    if (lmx_resets != LMX_NOT_YET && sublink_stats()->resets != lmx_resets)
        sub_lmx_again();                /* reset since the init (lcd_on after radio_init) */
    if (radio_sub_cmd >= 0) {           /* by hand (console "tx subcmd") */
        sublink_command((uint8_t)radio_sub_cmd);
        radio_sub_cmd = -1;
    }
    if (radio_sub_reg >= 0) {           /* by hand (console "tx sub") */
        uint8_t v = (uint8_t)radio_sub_val;

        sublink_write((unsigned)radio_sub_reg, &v, 1);
        radio_sub_reg = -1;
    }
    {   /* Register 11 bit 2: "report EXTSPK" once (docs/ic705/SUBCPU.md).
         * It reports the [SP] jack's plug only when it changes and after its
         * own start, not ours: after our APP restarts, block byte 0x35
         * stayed 0 with headphones in [HW, 2026-12-18]. So ask once; bit 0,
         * the transmit state, as it is. */
        static int extspk_asked;

        if (!extspk_asked && sublink_stats()->received > 0) {     /* it is up */
            uint8_t v = (uint8_t)((sub_tx_sent ? 1 : 0) | 4);

            sublink_write(11, &v, 1);
            extspk_asked = 1;
        }
    }
    if (sub_tx != sub_tx_sent) {        /* transmit: registers 11, 12 (below) */
        static const uint8_t on[2] = { 0x01, 0x1F }, off[2] = { 0x00, 0x3F };
        int tx = sub_tx;

        sublink_write(11, tx ? on : off, 2);
        sub_tx_sent = tx;
    }
    radio_sub2_send();
    /* Register 12's bits are requests, each answered once: the sub-CPU
     * measures, puts the reading in its block and clears the bit (its
     * program at 0x08003c58: bit 0 -> ALCL, the ALC level, block 0x27/0x28).
     * Stock asks again and again; while transmitting so do we, about ten
     * times a second. */
    if (sub_tx_sent && radio_sub_readings) {
        static uint32_t asked;
        static const uint8_t all = 0x1F;

        if (ticks() - asked >= 100u * TICKS_PER_MS) {
            asked = ticks();
            sublink_write(12, &all, 1);
        }
    } else if (sublink_stats()->received > 0) {
        /* in receive (and with "tx readings off"): the PA's temperature and
           supply twice a second, so tx_guard knows them before a key-up and
           sees the PA cool (tx_guard.h tx_guard_temp_feed). A link that
           does not acknowledge costs up to 0.1 s a frame: every 2 s then */
        static uint32_t asked;
        static int dead;
        static const uint8_t both = SUBLINK_ASK_VDL_THML;

        if (ticks() - asked >= (dead ? 2000u : 500u) * TICKS_PER_MS) {
            unsigned acked = sublink_stats()->acked;

            asked = ticks();
            sublink_write(12, &both, 1);
            dead = sublink_stats()->acked == acked;
        }
    }
    if (sub_resend) {                   /* 1 Hz up now, back on the next call */
        sub_resend = 0;
        v = ++hz;
    }
    if (hz == sub_sent) {
        if (!lo_settled && ticks() - sub_sent_at >= LO_LOCK_MS * TICKS_PER_MS)
            lo_settled = 1;             /* radio_lo_bad() may read UNLK from now */
        return;
    }
    for (int i = 4; i >= 0; i--) {
        bcd[i] = (uint8_t)(v % 10 | (v / 10 % 10) << 4);
        v /= 100;
    }
    lo_settled = 0;                     /* before the sub-CPU retunes */
    sublink_write(6, bcd, 5);
    sub_sent_at = ticks();
    sub_sent = hz;
    if (!radio_start_times.freq_ms) {
        radio_start_times.freq_ms = start_ms();
        radio_start_times.freq_hz = hz;
        LOGI("first frequency to the sub-CPU: %lu Hz", (unsigned long)hz);
    }
}

int radio_lo_now(void)
{
    if (!radio.rx || radio_tx.on || sub_tx || sub_tx_sent || radio_sub_cmd >= 0 || radio_sub_reg >= 0 ||
        sub_resend || sub_hz == sub_sent)
        return 0;
    radio_sub_apply();
    return sub_hz == sub_sent;
}

/* A key-up whose transmit frequency (radio_tx_freq: duplex, dTX, SPLIT,
 * or the shown one with RIT on) is not where the receiver is: the
 * frequency words moved to @hz, before anything is keyed (tx_poll calls
 * this, then tx_on): the
 * DSP's 13 word and the sub-CPU's LO, as radio_set sends them; not the
 * front end, the display or the band memory, and never in another band
 * record (refused: its filters would be the receiver's) but for a
 * cross-band split (txfreq_cross): then the front end and all, by set_at,
 * so every later step works on the transmit band's record. The gui task
 * sends the LO's frequency (radio_sub_apply), so this waits until it
 * has, DUP_SEND_MS at most, then LO_LOCK_MS more, the margin UNLK is
 * trusted after everywhere else (radio_lo_bad: the sub-CPU takes the
 * frequency over its link first, the LMX2571 locks in well under a
 * millisecond), beating tx_guard every 50 ms, and reads its UNLK. Below
 * 25 MHz the LO is not used (no UNLK to read): no settling wait there, so
 * an HF key-up with RIT or dTX on is not held back.
 * Transmitting on 146.340 is then what transmitting simplex on 146.340
 * is; the sub-CPU's transmit (sub_tx, tx_on) comes after, on the same
 * link, so behind the frequency. 1: ready to key. 0: not (not sent
 * in time, unlocked, another band record): nothing is keyed, the caller
 * refuses and tunes back (rx_retune). */
#define DUP_SEND_MS   200
volatile int radio_tx_away;
static int rx_mode_back = -1;           /* the receiver's mode while the other band sends in another (txfreq_tx_mode) */

static int tx_retune(uint32_t hz)
{
    struct radio_route route;
    uint32_t t0;

    radio_tx_away = 1;                  /* until rx_retune */
    if (radio_band_route(hz, hz, &route) < 0)
        return 0;
    if (route.band != radio.band) {
        int was = radio.mode, m = txfreq_tx_mode(was, radio.hz, hz);

        /* cross-band split, 2 m and 70 cm only, set by the operator: the
           whole radio to the other band, as radio_set tunes it; its audio
           stays shut (tx_on's word). Receive only, as XFC held */
        if (!txfreq_split() || !txfreq_cross(radio.hz, hz) || set_at(radio.hz, hz, m) < 0)
            return 0;
        if (m != was)
            rx_mode_back = was;         /* rx_retune puts it back */
        cmd(audio_word(0));
        radio.squelch_open = 0;
        radio.channel_busy = 1;         /* not heard now: not known */
    }
    cmd(0x13000000 | (hz / 100 & 0xFFFFFF));    /* in 100 Hz, as radio_set */
    sub_hz = route.sub_hz;
    hw_hz = hz;                         /* XFC held: tuned back to its frequency after the key-up */
    for (t0 = ticks(); sub_sent != route.sub_hz && ticks() - t0 < DUP_SEND_MS * TICKS_PER_MS;)
        ;                               /* the gui task's turn (it runs above us), as tx_on's wait */
    tx_guard_beat();
    if (sub_sent != route.sub_hz)
        return 0;
    if (hz < 25000000u)
        return 1;                       /* the LO from 25 MHz up */
    for (int ms = 0; ms < LO_LOCK_MS; ms += 50) {
        delay_ms(50);
        tx_guard_beat();
    }
    return !radio_pll_unlk();
}

/* after a key-up tx_retune moved (or one refused after it): the frequency
 * words back to the receiver's, @rx_hz (radio_rx_hz, RIT included);
 * the gui task sends the LO's. After a cross-band split (the radio
 * is in the other band), or if that route is gone (it cannot be: the
 * receiver was there): the whole receiver tuned again. */
static void rx_retune(uint32_t rx_hz)
{
    struct radio_route route;
    int m = rx_mode_back >= 0 ? rx_mode_back : radio.mode;

    rx_mode_back = -1;
    if (radio_band_route(radio.hz, rx_hz, &route) < 0 || route.band != radio.band || m != radio.mode) {
        radio_set(radio.hz, m);
        radio_tx_away = 0;
        return;
    }
    cmd(0x13000000 | (rx_hz / 100 & 0xFFFFFF));
    sub_hz = route.sub_hz;
    hw_hz = rx_hz;
    radio_tx_away = 0;
}

/* Requests from other tasks (console, dials); the task that owns RSPI3
 * carries them out in radio_poll() */
volatile uint32_t radio_want_hz;
volatile int radio_want_mode = -1;
volatile unsigned radio_want_seq;
static volatile unsigned want_done;     /* the last radio_poll() took */
static volatile unsigned named_seq;     /* the last with a mode asked by name alone (radio_request_mode), or its frequency since */
static volatile unsigned hz_seq;        /* the one that named radio_want_hz */
volatile int radio_want_volume = -1;
volatile int radio_want_bt_volume = -1;
volatile int radio_want_rf_gain = -1;
volatile int radio_want_scope_khz = -1;
volatile uint32_t radio_want_scope_lo, radio_want_scope_hi;
volatile int radio_want_scope_fix = -1;
volatile int radio_want_rit_on = -1;
volatile int radio_want_xfc;
volatile int radio_want_rit = RADIO_RIT_NONE;
volatile int radio_want_filter = -1, radio_filter_before = -1;
volatile int radio_want_agc = -1;
volatile int radio_want_preamp = -1;
volatile int radio_want_nb = -1, radio_want_nr = -1, radio_want_notch = -1;
volatile int radio_link_wide;
static int link_wide_sent;              /* the DSP has it so: 0 at its start */
volatile int radio_want_fcal = -1;
volatile int radio_want_audio = -1;
static int audio_users;                 /* RADIO_AUDIO_*, from several tasks */

void radio_audio_use(int who, int on)
{
    int was = on ? __atomic_fetch_or(&audio_users, who, __ATOMIC_SEQ_CST)
                 : __atomic_fetch_and(&audio_users, ~who, __ATOMIC_SEQ_CST);
    int now = on ? was | who : was & ~who;

    if (!was != !now)
        radio_want_audio = now != 0;
}

/* ------------------------------------------------------------ transmit */

/* Transmit, as the stock firmware does it on the microphone's PTT, read in
 * the emulator (stock E1.40, FM, 14.1, 145.0 and 433.0 MHz, 2026-12-11;
 * docs/ic705/DSP.md "Transmit") [VM]. In order, with stock's spacing:
 *
 *   on   02 word + bit 12; 35 ms; TRAS (P5_0) high; 4 ms; RXS, VRXS, URXS
 *        (P3_13..15) low; 00 word RX off; 45800000; the sub-CPU's register
 *        11 bit 0 (radio_sub_apply); the 40-bit frame for
 *        transmit (and on V/UHF the 24-bit frame's 40, the tracking DACs
 *        FF); 58000080 (FM); SCTXS (P4_9, to the sub-CPU) high; 2 ms;
 *        00 word + TX (bit 23); on HF a 10 ms pulse on the 24-bit frame's
 *        byte 1 bit 1 (a latching relay's set coil), 00 word + bits 10
 *        and 4 within it; DAC 1 channel 1 (61 HF, 6C VHF, 6A UHF).
 *   off  TRAS low; the sub's register 11 0; 00 word TX without bits 10 and 4; 02 word; 5 ms; SCTXS
 *        low; 00 word RX off; 45800000; 58000000; the 40-bit frame for
 *        receive with the preamp bypassed; on HF the relay's reset coil
 *        (byte 1 bit 0) 11 ms; RXS and its kin back; the receive words
 *        again (radio_set's), DAC 1 channel 1 0.
 *
 * The 40-bit frame for transmit: on HF byte 0 0 (no preamp), byte 1 bit 0
 * (bypassed), byte 2 bit 7 set and bit 6 clear; from 25 MHz up also byte 4
 * bit 7 set and bit 6 clear (28.5 MHz: c0 38 4c a1 51 -> 00 39 8c a1 91,
 * stock in the emulator with UNLK high, 2026-12-15; without it 28 MHz gave
 * no RF on stock's FPGA); on V/UHF byte 4 bits 7 and 2 set, 6 and 1 clear
 * (4A -> 8C, 7A -> BC).
 *
 * On 145 and 433 MHz the emulator's stock firmware stopped after the
 * 40-bit frame: no SCTXS, no TX word; it waits there for something the
 * emulator does not give (open). Here the HF order is used for V/UHF too.
 *
 * The drive (DAC 1 channel 0) comes from radio_tx_power (percent) and the
 * radio's power table (below), or is radio_tx_drive when that is set by
 * hand. A transmission ends by itself after the seconds asked for. The
 * meters, read every poll while transmitting [SM]: FORL (AN2), REFL (AN3)
 * and IDL (AN1, the drain current: zeroing AN1 in the emulator zeroes
 * stock's ID meter, about 4.7 mA a count [VM]). AN7 is the battery.
 *
 * Where it stands (real radio, 438.5 MHz FM, stock's SHARC loaded, 5 W
 * dummy load, 2026-12-11): with the PA's bias from the calibration (below)
 * and drive 0x3F, FORL 174, REFL 111, IDL 113; stock at RF POWER 10 % (its
 * drive 0x47 there) showed ID 0.6 A and SWR under 1.2 on the same load, so the
 * PA works as stock's, and REFL's scale is not FORL's (the meters'
 * calibration is open). Without the bias the PA drew nothing. Our own
 * SHARC program (src/dsp/tx.c) gives the same: 1.15 W, ID 0.62 A at
 * 10 % in FM [HW]; in FM, AM, SSB and CW from the microphone, or a test
 * signal; the digital modes send nothing yet. */
int radio_tx_drive = -1;
int radio_tx_power = 10;
int radio_tx_level = 0x64;
volatile int radio_mic_gain = 50;
volatile int radio_comp_on, radio_comp_level = 5;
static int comp_sent = -1;              /* the 6A word last sent (comp_word); -1 none */

/* Our DSP's 6A word: COMP on (bit 8) and its level, CESSB (bit 9, once
 * benched: tx_eq.h) (dsp/tx.c) */
static int comp_now(void)
{
    int level = radio_comp_level < 0 ? 0 : radio_comp_level > 10 ? 10 : radio_comp_level;

    return tx_cessb_bit(tx_cessb_on) | (radio_comp_on ? 0x100 : 0) | level;
}

static void comp_word(void)
{
    comp_sent = comp_now();
    cmd(0x6A000000 | (uint32_t)comp_sent);
}

/* TX EQ's 5E words (tx_eq.h), for the transmission about to start: the DSP
 * takes them there (dsp/txeq.h), so none are sent during one */
static void eq_words(void)
{
    int n = tx_eq_n;

    for (int i = 0; i < n && i < TX_EQ_WORDS; i++)
        cmd(tx_eq_word[i]);
}


/* ---------------------------------------------------------- CW keying */

/* The KEY jack (service manual p18): tip = dot (and a straight key), ring
 * = dash, sleeve = common. Each side is a resistor ladder into the ARM's
 * ADC, shared with the external 4-key keypad: released 1023, the keypad's
 * levels 412..880, the paddle closed about 110 [HW, 2026-12-17]. Under
 * KEY_PRESSED is pressed.
 *
 * Our DSP times the elements (dsp/keyer.c): radio_key_poll() reads the
 * jack every 2 ms (the radio task's loop, app/main.c) and sends the paddle
 * when it changes (69 00 00 0p), and the settings when they change (68 0k
 * vvvv, below). Only in CW and with our DSP: elsewhere the keyer is off
 * (68 09 0000) and the jack is not looked at.
 *
 * BK-IN: the paddle pressed starts a transmission (tx_poll, as the PTT
 * does); the DSP holds the first element until the transmitter is up, and
 * says in its status words (subtype 2, radio_tx.key_hold) when it has
 * been idle for the BK-IN delay: then the transmission ends. With BK-IN
 * off the paddle only makes the side tone (practice; a test of the keyer
 * with nothing on the air), and keys the carrier while the PTT holds the
 * transmitter. */
#define KEY_PRESSED 300
#define KEY_WORDS 10

struct radio_keyer radio_key = { 0, 0, 0, 30, 4, 50, 0, 75, 20, 600 };
volatile int radio_key_paddle;
static int key_sent[KEY_WORDS], key_resend = 1;
static int paddle_sent = -1;
static int key_tx_want;                 /* BK-IN: a transmission asked for (tx_poll) */
static unsigned key_refusals;           /* refusals seen: none asked again till let go */
static int key_refused;                 /* ShackBox: tx_guard refused it (tx_poll): the same */

static int is_cw(int mode)
{
    return mode == RADIO_CW || mode == RADIO_CWR;
}

/* The 68 words that changed (all after a mode change: key_resend). k:
 * 0 KEY SPEED, 1 the key type, 2 Iambic B, 3 the dash ratio x 10, 4 the
 * rise time ms, 5 the side tone %, 6 the pitch Hz, 7 BK-IN, 8 its delay
 * x 10, 9 on (last, the others set first) */
static void key_words(int on)
{
    const struct radio_keyer *k = &radio_key;
    int v[KEY_WORDS] = { k->wpm, k->type, !k->iambic_a, k->ratio10, k->rise_ms, k->side, k->pitch,
                         k->bkin, k->delay10, on };

    for (int i = 0; i < KEY_WORDS; i++)
        if (key_resend || v[i] != key_sent[i]) {
            cmd(0x68000000 | (uint32_t)i << 16 | (uint32_t)(v[i] & 0xFFFF));
            if (i == 6 && radio.mode == RADIO_CW && !key_resend)
                cmd(0x11000000 | (uint32_t)(v[i] & 0xFFFF));      /* CW PITCH turned: the BFO too */
            key_sent[i] = v[i];
        }
    key_resend = 0;
}

/* Headphones in the [SP] jack: the sub-CPU's EXTSPK, bit 0 of its byte
 * 0x35, 1 with a plug in [HW, 2026-12-18]. Our DSP plays stereo on them
 * and the sum on the speaker without them: the 66 word (src/dsp/main.c),
 * with WFM's mono request in bit 1. Sent on a change, and after a mode
 * change with the keyer's words (key_resend). */
int radio_wfm_mono;
static int phones_sent = -1;

int radio_phones(void)
{
    return sublink_regs()[0x35] & 1;
}

static void phones_word(void)
{
    int v = radio_phones() | (radio_wfm_mono ? 2 : 0);

    if (key_resend || v != phones_sent) {
        phones_sent = v;
        cmd(0x66000000u | (uint32_t)v);
    }
}

/* The SHARC's receive options (rx_dsp.h): each when it changes, all again
 * after a mode change (key_resend, as the keyer's words); only to our own
 * DSP program (radio_key_poll's callers). Receive only: rx_dsp_words()
 * makes nothing but 5D, 24 and 46 words (the NB's and NR's settings, on
 * or off staying in the 00 word, func_word; WFM's de-emphasis, RTTY's
 * TPF and the transmit monitor). The monitor's word goes only while
 * receiving, like the others: it sets the SHARC up for the next
 * transmission and never keys anything. */
static struct rx_dsp rx_dsp_sent = { -1, 0, 0, 0, 0 };

/* FM's tone squelch, the 5C word (tone_sql.h): on a change (the burst's
 * too, at once) and after a mode change (key_resend). It sets up the next
 * FM transmission's sub-audible tone and the receive decoder; it keys
 * nothing. The burst only in FM, for the milliseconds asked
 * (radio_tone_burst, at most TONE_BURST_MAX_MS), then off by itself. */
static uint32_t tone_sent;

static void tone_send(void)
{
    static uint32_t burst_end;
    static int burst_was;
    int b = radio_tone_burst;
    uint32_t now = tone_ms();

    if (b > TONE_BURST_MAX_MS)
        b = TONE_BURST_MAX_MS;
    if (b > 0 && !burst_was) {
        burst_end = now + (uint32_t)b;
        burst_was = 1;
    }
    if (burst_was && (b <= 0 || (int32_t)(now - burst_end) >= 0)) {
        radio_tone_burst = b = 0;
        burst_was = 0;
    }
    int burst_on = b > 0;
    uint32_t w = tone_word(&radio_tone, burst_on && radio.mode == RADIO_FM);

    if (radio_tone_scan && radio.mode == RADIO_FM && tone_scan_ok(&radio_tone))
        w = tone_word_scan(w);          /* tone scan: the CTCSS decoder on as well (receive only) */

    if (key_resend || w != tone_sent) {
        tone_sent = w;
        cmd(w);
    }
}

static void rx_dsp_send(void)
{
    struct rx_dsp want = { rx_dsp_deemph50, rx_dsp_nb, rx_dsp_nr, rx_dsp_tpf, rx_dsp_mon };
    uint32_t w[RX_DSP_MAX_WORDS];
    int n = rx_dsp_words(&want, &rx_dsp_sent, key_resend, w);

    for (int i = 0; i < n; i++)
        cmd(w[i]);
}

void radio_key_poll(void)
{
    int on = dsp_from_sd && radio.rx && is_cw(radio.mode) && !radio_hold, p = 0, raw = 0;

    if (!dsp_from_sd || !radio.rx || radio_hold) {
        morse_play_paddle(0, 0);        /* (the trainer: no paddle either) */
        return;                         /* no DSP of ours to tell */
    }
    phones_word();                      /* before key_words() clears key_resend */
    tone_send();                        /* the same */
    rx_dsp_send();                      /* the same */
    key_words(on);
    if (on || morse_play_practice()) {
        int dot = adc_read(4) < KEY_PRESSED, dash = adc_read(5) < KEY_PRESSED;

        raw = dot | dash << 1;          /* as wired: the trainer reverses by its own setting */
        tx_guard_key(raw);              /* one held (or shorted) since the start keys nothing till let go */
        if (radio_key.reverse && radio_key.type != 2) {
            int t = dot;

            dot = dash, dash = t;
        }
        p = on ? dot | dash << 1 : 0;
    }
    /* MENU > CW > MORSE practising (app/morse_play.h): the paddle is
     * the trainer's alone and the DSP's keyer gets 0, so it makes no side
     * tone or key envelope of its own and nothing below asks for a
     * transmission (BK-IN needs p). NEVER TRANSMITS. */
    p = morse_play_paddle(raw, p);
    if (p != paddle_sent) {
        cmd(0x69000000 | (uint32_t)p);
        paddle_sent = p;
    }
    radio_key_paddle = p;
    if (!p) {
        key_refusals = radio_tx_refusals;
        key_refused = 0;
    }
    if (on && radio_key.bkin && p && !radio_tx.on && key_refusals == radio_tx_refusals && !key_refused)
        key_tx_want = 1;
}

/* The 58 word: MIC GAIN in byte 0, 0..100 % as 0..255 (stock's rounding:
 * 30 % 4D, 50 % 80), radio_tx_level in byte 2. Stock sends it in FM, and
 * 58000000 after; ours (dsp_from_sd) takes its MIC GAIN in every mode, and
 * while receiving too. */
static void mic_word(void)
{
    int pct = radio_mic_gain < 0 ? 0 : radio_mic_gain > 100 ? 100 : radio_mic_gain;

    mic_sent = pct;
    cmd(0x58000000 | (uint32_t)radio_tx_level << 16 | (uint32_t)((pct * 255 + 50) / 100));
}
/* The PA's bias while transmitting [SM p76: PA-A unit, BIAS IC916]: DAC 2
 * channel 0 FIDV (the final, Q945) and channel 1 DIDV (the driver, Q931),
 * from IC131 D/A on the MCK/MDAT chain (DAC 2 is IC131: its channels 2,
 * 3, 4 are VUT1V, VUT2V, TRAFV). Stock's 0x2011B4AC writes them from
 * G+0x362/0x363 (G = 0x203E1B30) [FW]. With 0 there the final draws
 * nothing; on the user's radio at 433 MHz, drive 0, it began to draw at
 * FIDV 0xB0 and drew IDL +33 at 0xC0; DIDV alone did not move IDL (the
 * driver's current is not in it) [HW, 2026-12-11].
 *
 * Their values are the radio's own calibration (service manual 5-3, "FINAL
 * IDV", "DRIVER IDV"), in the EEPROM at 0x3FE24 (the IC705 chip's 0x1FF24):
 * five FIDV, then five DIDV, for HF, 50 MHz, 70 MHz, VHF and UHF. On the
 * user's radio "be be 00 be be ee ea 00 ee ea": the manual's DRIVER IDV
 * values (50 MHz and UHF EA, VHF EE) and 70 MHz skipped (00: not on this
 * model) [HW]. A band with no group, or 00 there, gets no bias: no PA.
 * radio_tx_fidv/didv, when 0..FF, are used instead (console "tx bias"). */
#define CAL_BIAS 0x3FE24
static uint8_t cal_fidv[5], cal_didv[5];

/* The power table, also the radio's calibration (service manual 5-4, "HF
 * Power MIN" ... "TUNE"): at 0x3FD5E, eight drive values (DAC 1 channel 0)
 * for each of the five groups above, for MIN, 1, 5, 10, 25, 50, 100 % and
 * TUNE. Stock's RAM holds it at 0x203EBDF5 [VM]; the place in the EEPROM
 * is where that RAM's neighbours (the bias, 0x3FE24) put it. On the
 * user's radio: HF 24 24 3a 4c 6e 92 c8 c8, 50 MHz 23 23 39 4b 6b 91 c7
 * c7, 70 MHz 00 00 1e 3f 66 93 d7 d7 (stock's default: not adjusted on
 * this model), VHF 1a 1a 2b 37 53 72 9f d7, UHF 23 23 38 47 66 89 bb d7
 * [HW]: 1 % equals MIN and TUNE 100 % on HF, as the manual's procedure
 * sets them. */
#define CAL_POWER 0x3FD5E
static uint8_t cal_power[5][8];

/* The Po meter's calibration, just before the power table: for each group
 * seven FORL readings (16 bits, little-endian) at 0, 0.1, 0.5, 1, 2.5, 5
 * and 10 W, the powers the manual's MIN ... 100 % steps are set to; the
 * first is written 0 by stock's adjustment code (0x20006924) [FW]. On the
 * user's radio UHF reads 0 24 117 196 360 547 818, and drive 0x47 (stock's
 * 10 %) gave FORL 213 [HW]. 70 MHz holds stock's default (not adjusted).
 * The struct these belong to is stock's 0x203EBD97 = the EEPROM's 0x3FD00
 * (its first 24 bytes: the S-meter's calibration, DSP.md). */
#define CAL_PO 0x3FD18
static uint16_t cal_po[5][7];

/* The SWR meter's calibration (the manual's "SWR2" adjustment, made with
 * a 2:1 dummy load): for each group four 16-bit words, little-endian,
 * stock's 0x203EBE3C (struct + 0xA5): FORL and REFL on 50 ohms, then FORL
 * and REFL on the 2:1 load [FW 0x200B5B94, 0x200B59BC]. On the user's
 * radio UHF holds 818 400 703 795 [HW]. */
#define CAL_SWR 0x3FDA5
static uint16_t cal_swr[5][4];

/* The ALC meter's calibration: per group two 16-bit words at 0x3FD87 +
 * 4 g, the sub-CPU's ALC reading (ALCL) at the bottom of the scale and at
 * its middle [FW 0x200B5AA4]; a third word per group (0x3FD9B + 2 g) only
 * stock's self-test reads. UHF: 141 and 936 [HW]. */
#define CAL_ALC 0x3FD87
static uint16_t cal_alc[5][2];

/* The supply voltage's thresholds, 0.1 V each (TX_SAFETY.md 1.2): two and
 * two, the full power's and 5 W's, then 5 W's lower one and none's
 * [FW 0x200625A8]. tx_guard_supply_cal checks them; not read: 5 W at most */
#define CAL_VD_HI 0x3FE33
#define CAL_VD_LO 0x3FE8D
_Static_assert((int)TXG_PWR_BATTERY == (int)CHARGER_ON_BATTERY && (int)TXG_PWR_USB == (int)CHARGER_ON_USB &&
               (int)TXG_PWR_DC == (int)CHARGER_ON_DC, "tx_guard's power sources are the charger's");
int radio_tx_fidv = -1, radio_tx_didv = -1;

static void tx_calibration(void)
{
    uint8_t b[10];

    if (eeprom_read(CAL_POWER, &cal_power[0][0], sizeof cal_power))
        memset(cal_power, 0, sizeof cal_power);     /* drive 0 */
    {
        uint8_t po[70];

        if (eeprom_read(CAL_PO, po, sizeof po) == 0)
            for (int i = 0; i < 35; i++)
                cal_po[i / 7][i % 7] = (uint16_t)(po[2 * i] | po[2 * i + 1] << 8);
    }
    {
        uint8_t w[40];

        if (eeprom_read(CAL_SWR, w, sizeof w) == 0)
            for (int i = 0; i < 20; i++)
                cal_swr[i / 4][i % 4] = (uint16_t)(w[2 * i] | w[2 * i + 1] << 8);
        if (eeprom_read(CAL_ALC, w, 20) == 0)
            for (int i = 0; i < 10; i++)
                cal_alc[i / 2][i % 2] = (uint16_t)(w[2 * i] | w[2 * i + 1] << 8);
    }
    {
        uint8_t v[4];
        int bad = eeprom_read(CAL_VD_HI, v, 2) || eeprom_read(CAL_VD_LO, v + 2, 2);

        if (!tx_guard_supply_cal(bad ? 0 : v))
            LOGW("supply thresholds: %s; 5 W at most", bad ? "the EEPROM did not answer" : "not plausible");
    }
    if (eeprom_read(CAL_BIAS, b, sizeof b)) {
        LOGW("PA bias: the EEPROM did not answer; no bias, no PA");
        return;
    }
    memcpy(cal_fidv, b, 5);
    memcpy(cal_didv, b + 5, 5);
    LOGI("PA bias (HF 50 70 VHF UHF): final %02x %02x %02x %02x %02x, driver %02x %02x %02x %02x %02x",
         b[0], b[1], b[2], b[3], b[4], b[5], b[6], b[7], b[8], b[9]);
}

/* the calibration group of @band: 0 HF, 1 50 MHz, 2 70 MHz, 3 VHF, 4 UHF;
 * -1 for the bands between them */
static int bias_group(int band)
{
    if (band <= 18)
        return 0;
    if (band == 23 || band == 24)
        return band - 22;
    if (band == 26 || band == 27)
        return 3;
    return band == 28 ? 4 : -1;
}

/* The drive for @band at @pct percent: the power table's points, MIN for
 * 0 %, straight lines between them; radio_tx_drive instead when set; never
 * above the ceiling (tx_guard.h, TX_GUARD_POWER_MAX_PCT). The antenna
 * sweep's own keying (tx_guard_sweep_keyed: its sources, inside an open
 * sweep) has its own ceiling instead, 5 % (tx_guard_sweep_drive); nothing
 * else ever gets it. */
static uint8_t tx_drive_of(int band, int pct)
{
    int g = bias_group(band);

    if (tx_guard_sweep_keyed())
        return tx_guard_sweep_drive(g < 0 ? 0 : cal_power[g]);
    return tx_guard_drive_target(g < 0 ? 0 : cal_power[g], pct, radio_tx_drive);
}

static int alc_sent = -1;               /* the 6F word's last level; -1 none */

static void alc_word(void)
{
    alc_sent = alc_peak(radio.band, radio_tx_power);
    cmd(0x6F000000 | (uint32_t)alc_sent);
}

/* Po in mW from a FORL reading on @band: the Po table's points, straight
 * lines between them; -1 with no table */
int radio_tx_po_mw(int band, int forl)
{
    static const int mw[7] = { 0, 100, 500, 1000, 2500, 5000, 10000 };
    int g = bias_group(band), i;
    const uint16_t *t;

    if (g < 0 || cal_po[g][6] == 0)
        return -1;
    t = cal_po[g];
    if (forl <= 0)
        return 0;
    for (i = 0; i < 5 && forl > t[i + 1]; i++)
        ;
    if (t[i + 1] == t[i])
        return mw[i];
    return mw[i] + (mw[i + 1] - mw[i]) * (forl - t[i]) / (t[i + 1] - t[i]);
}

/* The reflection coefficient |G| x 1023 from FORL and REFL, as stock's
 * SWR meter works it out [FW 0x200B59BC]: REFL less what a 50-ohm load
 * gives at this FORL (the detector's directivity), as a share of FORL,
 * scaled so the 2:1 calibration point comes out at 1/3 (341). Stock's
 * steps, integer for integer: K = 85 p2 / (p3 - p1 p2 / p0), then
 * (REFL - FORL p1 / p0) K / 4, against 64 FORL. 0 below FORL 20 or under
 * the 50-ohm line; -1 with no calibration. */
static int gamma_of(int band, int forl, int refl)
{
    int g = bias_group(band);
    const uint16_t *p;
    int t, k, d;

    if (g < 0 || !cal_swr[g][0] || !cal_swr[g][2])
        return -1;
    p = cal_swr[g];
    if (p[3] <= p[1] * p[2] / p[0])
        return -1;
    k = 85 * p[2] / (p[3] - p[1] * p[2] / p[0]);
    if (forl <= 20)
        return 0;
    t = forl * p[1] / p[0];
    if (refl <= t)
        return 0;
    d = (refl - t) * k;
    if (d >= 0x40000)
        return 1023;
    d >>= 2;
    if (d > forl * 64)
        return 1023;
    return d * 1023 / (forl * 64);
}

/* the same, a REFL at the end of its scale counted as a total reflection */
int radio_tx_gamma(int band, int forl, int refl)
{
    return tx_guard_gamma_refl(gamma_of(band, forl, refl), refl);
}

/* SWR x 10 from |G| x 1023; 999 for a total reflection */
int radio_tx_swr_x10(int gamma)
{
    if (gamma < 0)
        return -1;
    if (gamma >= 1000)
        return 999;
    return (10 * (1023 + gamma) + (1023 - gamma) / 2) / (1023 - gamma);
}

/* The ALC meter, 0..100 % of its scale, from the sub-CPU's ALCL reading:
 * stock puts the calibration's two points at 0 and half the scale
 * [FW 0x200B5AA4, the interpolation at 0x20126FBC]; -1 with no reading or
 * calibration. Stock raises both points by a fifth in one case it tests
 * (a setting not yet known); not done here. */
int radio_tx_alc_pct(int band, int alcl)
{
    int g = bias_group(band);
    const uint16_t *a;
    int pct;

    if (g < 0 || alcl < 0 || cal_alc[g][1] <= cal_alc[g][0])
        return -1;
    a = cal_alc[g];
    if (alcl <= a[0])
        return 0;
    pct = (alcl - a[0]) * 50 / (a[1] - a[0]);
    return pct > 100 ? 100 : pct;
}

/* the drain current in mA from an IDL reading: stock showed ID 0.6 A
 * where IDL read 121 (UHF, its 10 %, 2026-12-11) [HW]; no offset known */
int radio_tx_id_ma(int idl)
{
    return idl * 600 / 121;
}

/* the supply in mV: AN7 reads BTVIN, the battery through a divider to
 * 0.359 of it (service manual), on a 3.3 V, 10-bit scale. Read about once
 * a second while receiving, at each meter reading while transmitting. */
volatile int radio_vd_mv = -1;

static void read_vd(void)
{
    radio_vd_mv = radio_vd_of(adc_read(7));
}

/* the PA's bias for @band: *f final, *d driver */
static void tx_bias_of(int band, uint8_t *f, uint8_t *d)
{
    int g = bias_group(band);

    /* by hand (console "tx bias", expert mode) held near the radio's own */
    *f = tx_guard_bias(g < 0 ? 0 : cal_fidv[g], radio_tx_fidv);
    *d = tx_guard_bias(g < 0 ? 0 : cal_didv[g], radio_tx_didv);
}
volatile int radio_want_tx = -1;        /* seconds to transmit, 0 stop; -1 nothing asked */
static volatile int want_src = TXG_SRC_AUTO;    /* who asked (radio_tx_ask); bare writes: the strictest */
volatile int radio_tx_hold, radio_tx_end;       /* radio.h: a digital mode's terminator */
volatile int radio_tx_digital;          /* radio.h */
static int tx_forced;                   /* the 74 word sent for this transmission */
/* DMR through a repeater is the main program's (modes/dmr_rptx.c); a card
 * app has none of it: then it is not there, and tx_guard refuses the PTT */
extern __typeof__(dmr_rptx_locked) dmr_rptx_locked __attribute__((weak));
extern __typeof__(dmr_rptx_press) dmr_rptx_press __attribute__((weak));
extern __typeof__(dmr_rptx_release) dmr_rptx_release __attribute__((weak));
extern __typeof__(dmr_rptx_active) dmr_rptx_active __attribute__((weak));
extern __typeof__(dmr_rptx_poll) dmr_rptx_poll __attribute__((weak));
extern __typeof__(dmr_rptx_why) dmr_rptx_why __attribute__((weak));
extern __typeof__(dmr_rptx_kind) dmr_rptx_kind __attribute__((weak));
extern struct dv_filter dv_filter __attribute__((weak));
static int tx_gated;                    /* DMR through a repeater: 74 00 02 00 sent (dsp/tx.h) */
static int tx_digital;                  /* radio_tx_digital as it was at key-up */
static int tx_cut;                      /* a safeguard (tx_guard.h) ends it now, no tail */
static volatile int tx_ever;            /* keyed at least once since the start */
static int tx_open;                     /* keyed by PTT: no end of its own */
static int tx_cw;                       /* keyed CW (cw_key.h): the keyer ends it */
static uint32_t tx_ms;                  /* ms, counted by tx_poll (for the keyer) */
static uint32_t tot_at, tot_frac;       /* the time-out timer's last poll (ticks), and the rest */
static int tx_moved;                    /* keyed elsewhere than the receiver (tx_retune): back at unkey */
static char dup_refused[48];            /* duplex's refusal, for the screen (radio_tx_refused) */
#define TX_TAIL_MAX_MS 800              /* its time at most (P25: up to two LDUs, 360 ms, and a TDU) */
volatile int radio_want_dsp_flash;      /* 1: boot the SHARC from its flash (stock's program) */
volatile int radio_hold, radio_held;    /* radio.h: the DSP link left alone */
struct radio_tx_state radio_tx;

#define P5_TRAS   (1u << 0)
#define P4_SCTXS  (1u << 9)
#define P3_RXS_ALL 0xE000u

static void pin_set(int port, uint16_t bits, int level)
{
    REG32(0xFCFE3100 + 4 * port) = (uint32_t)bits << 16 | (level ? bits : 0);
}

static uint32_t rx_func_byte(void)
{
    return modes[radio.mode].dem;       /* bits 15..8 of the 00 word */
}

static uint32_t group_of(int mode, int band)
{
    uint32_t group = modes[mode].group;

    if (band >= 17 && mode != RADIO_WFM)
        group &= 3;                     /* as mode_words() */
    return group;
}

/* DAC 1 channel 1 while transmitting: 61 on HF and 70 MHz, 76 on 50 MHz
 * (stock, 50.1 / 70.2 MHz) [VM], 6C VHF, 6A UHF */
static uint8_t tx_bias(int band)
{
    return band == 23 ? 0x76 : band <= HF_TOP_BAND ? 0x61 : band == 28 ? 0x6A : 0x6C;
}

/* Off NOW, from anywhere (an interrupt, an abort, the way to BOOT.BIN,
 * switching off): no delays, no RTOS, no log. The PA's bias and the
 * drive first, as tx_off(), then TRAS (P5_0, T/R) and SCTXS (P4_9, the
 * sub-CPU's transmit line). @irq: from an interrupt that may have come
 * in the middle of a DAC word (rf_busy): then TRAS and SCTXS only, which
 * take the transmit path away, and the radio task's tx_off() finishes
 * (it sees TXG_FAULT). Nothing if this program never keyed. Then the 00
 * word with transmit clear, to the FPGA and the SHARC (fpga_link.h:
 * before 2026-12-20 it was left to tx_off, and they stayed keyed till
 * then): sent at once unless @irq came while the radio task was in the
 * middle of the line (link_busy), when its cmd() sends it after the word
 * it is on; nothing when the line already says "not transmitting" (a
 * normal off before, or a second forced off). One word, interrupts off
 * while it goes (dsp_word); a SHARC that holds P7_6 high drops it, the
 * FPGA still takes it. The other DSP and sub-CPU words are left to the
 * radio task (tx_off) or the next program's start. */
void radio_tx_force_off(int irq)
{
    uint32_t w;

    if (!tx_ever)
        return;
    if (!irq || !rf_busy()) {
        rf_dac(RF_DAC2, 0, 0);          /* the PA's bias */
        rf_dac(RF_DAC2, 1, 0);
        rf_dac(RF_DAC1, 0, 0);          /* the drive */
    }
    pin_set(5, P5_TRAS, 0);
    pin_set(4, P4_SCTXS, 0);
    w = fpga_link_force_off(0x00000002 | rx_func_byte() << 8);
    if (w && (!irq || !link_busy))
        dsp_word(fpga_link_out(w));
}

/* The watchdog's interrupt, every TX_GUARD_FAST_MS (tx_guard.h
 * tx_guard_swr_fast): SWR from FORL and REFL read here, the transmitter
 * off at once over 5:1, whatever the tasks are doing. Only while keyed:
 * tx_poll read every ADC input before it keyed (radio_tx.an_rx), so
 * adc_read() has them set up and does no set-up (no delay) here; it
 * masks interrupts for each conversion, so no task's reading is cut in
 * two. */
void radio_tx_swr_fast(void)
{
    int f, r;

    if (!tx_guard_keyed_now())
        return;
    f = (int)adc_read(2);               /* FORL */
    r = (int)adc_read(3);               /* REFL */
    if (tx_guard_swr_fast_at(gamma_of(radio.band, f, r), f, tx_guard_refl_full(r)))
        radio_tx_force_off(1);
}

static int cp_refuses_now(int src, uint32_t hz);    /* a code plug, below */

static void tx_on(void)
{
    int band = radio.band, fm = radio.mode == RADIO_FM;
    uint32_t dd = rx_func_byte() << 8;
    uint8_t f40[5];

    fpga_link_key_up();                 /* a forced off before is over */
    tx_ever = 1;

    memcpy(f40, rx_f40, sizeof f40);
    if (band <= HF_TOP_BAND) {
        f40[0] = 0;
        f40[1] |= 1;
        f40[2] = (uint8_t)((f40[2] & ~0x40) | 0x80);
        if (band >= 17)                 /* 25..74.8 MHz: the mixing path to TX */
            f40[4] = (uint8_t)((f40[4] & ~0x40) | 0x80);
    } else {
        f40[4] = (uint8_t)((f40[4] & ~0x42) | 0x84);
    }
    radio_tx.p3 = P(3) & P3_RXS_ALL;
    if (tx_guard_leaving()) {           /* the program began to end since the look before keyed(1) */
        tx_cut = 1;                     /* no line touched; tx_poll ends it, even if the program goes on after all */
        return;
    }
    cmd(audio_word(0));                 /* the receive audio gated */
    radio.squelch_open = 0;
    radio.channel_busy = 1;             /* until squelch() has heard the channel again */
    cmd(0x020011A0 | group_of(radio.mode, band));
    delay_ms(35);
    pin_set(5, P5_TRAS, 1);
    delay_ms(4);
    pin_set(3, P3_RXS_ALL, 0);
    cmd(fpga_link_word00(0, 0x00000002 | dd));
    cmd(0x45800000);
    sub_tx = 1;                         /* the sub-CPU: transmit (radio_sub_apply) */
    rf_frame(RF_FRAME40, f40);
    if (band > HF_TOP_BAND) {
        static const uint8_t f24[3] = { 0x40, 0, 0 };

        rf_frame(RF_FRAME24, f24);
        rf_dac(RF_DAC2, 2, 0xFF);
        rf_dac(RF_DAC2, 3, 0xFF);
    }
    if (fm || dsp_from_sd)
        mic_word();
    if (dsp_from_sd) {
        alc_word();                     /* SSB's and AM's peak (the ALC) */
        comp_word();                    /* and COMP */
        if (radio.mode == RADIO_LSB || radio.mode == RADIO_USB)
            eq_words();                 /* and the equaliser */
    }
    {   /* the drive from the MIN point up, TX_GUARD_SLEW_UP steps a poll (tx_poll) */
        int g = bias_group(band);
        uint8_t to = tx_drive_of(band, radio_tx_power), min = g < 0 ? 0 : cal_power[g][0];

        radio_tx.drive = min < to ? min : to;
    }
    rf_dac(RF_DAC1, 0, radio_tx.drive);
    for (uint32_t t0 = ticks(); sub_tx_sent != 1 && ticks() - t0 < 100 * TICKS_PER_MS;)
        ;                               /* the gui task's turn (it runs above us) */
    if (sub_tx_sent != 1)
        LOGW("TX: the sub-CPU was not told");
    tx_guard_beat();                    /* the wait above was the long part */
    if (dmr_rptx_kind && dmr_rptx_kind() != DMR_RPTX_DIRECT) {   /* DMR through a repeater: no carrier but in our bursts */
        cmd(0x74000200);
        tx_gated = 1;
    }
    if (radio_tx_digital && !RADIO_MODE_DV(radio.mode)) {
        /* the digital modes' modulator in this mode: their rates (LINK_WORD), then
           M17's modulator (dsp/tx.h, 74 00 00 mm), the ARM's frequency on the carrier */
        cmd(0x73020602);
        cmd(0x74000024);
        tx_forced = 1;
    }
    pin_set(4, P4_SCTXS, 1);
    delay_ms(2);
    {   /* TX Delay: both transmit lines active, nothing sent yet (the SHARC's
           transmit bit and the PA's bias come after it); then every latch
           again, as before the bias */
        int wait = tx_guard_delay_ms(radio_tx.hz);

        if (wait > 0) {
            delay_ms(wait < TX_GUARD_DELAY_MAX_MS ? wait : TX_GUARD_DELAY_MAX_MS);
            tx_guard_beat();
            if (tx_guard_latched() != TXG_OK || !tx_guard_enabled() || tx_guard_leaving() ||
                cp_refuses_now(tx_guard_keyed_src(), radio_tx.hz) != TXG_OK)
                return;                 /* nothing sent (tx_poll ends it) */
        }
    }
    cmd(fpga_link_word00(1, 0x00000002 | dd));
    if (band <= HF_TOP_BAND) {
        relay_frame(rx_f24, 0x0200, 5);
        cmd(fpga_link_word00(1, 0x00000412 | dd));
        delay_ms(5);
        relay_frame(rx_f24, 0, 0);
    } else {
        delay_ms(5);
        cmd(fpga_link_word00(1, 0x00000412 | dd));
    }
    delay_ms(5);
    tx_guard_beat();
    if (tx_guard_latched() != TXG_OK || !tx_guard_enabled() || tx_guard_leaving() ||
        cp_refuses_now(tx_guard_keyed_src(), radio_tx.hz) != TXG_OK)
        return;                         /* forced, switched off, the program ending or a code plug channel picked meanwhile: no bias (tx_poll ends it) */
    rf_dac(RF_DAC1, 1, tx_bias(band));
    tx_bias_of(band, &radio_tx.fidv, &radio_tx.didv);
    rf_dac(RF_DAC2, 0, radio_tx.fidv);  /* the PA's bias, last */
    rf_dac(RF_DAC2, 1, radio_tx.didv);
}

static void tx_off(void)
{
    int band = radio.band, fm = radio.mode == RADIO_FM;
    uint32_t dd = rx_func_byte() << 8;
    uint8_t f40[5];

    rf_dac(RF_DAC2, 0, 0);              /* the PA's bias off first */
    rf_dac(RF_DAC2, 1, 0);
    pin_set(5, P5_TRAS, 0);
    if (tx_forced) {                    /* the mode's own modulator again */
        cmd(0x74000000);
        tx_forced = 0;
    }
    sub_tx = 0;
    delay_ms(2);
    cmd(fpga_link_word00(1, 0x00000002 | dd));
    cmd(0x020001A0 | group_of(radio.mode, band));
    delay_ms(5);
    pin_set(4, P4_SCTXS, 0);
    delay_ms(2);
    cmd(fpga_link_word00(0, 0x00000006 | dd));
    cmd(0x45800000);
    if (fm && !dsp_from_sd)
        cmd(0x58000000);                /* stock's; ours keeps its MIC GAIN (mic_word) */
    memcpy(f40, rx_f40, sizeof f40);
    if (band <= HF_TOP_BAND) {
        f40[0] = 0;
        f40[1] |= 1;                    /* the preamp still bypassed */
    }
    rf_frame(RF_FRAME40, f40);
    if (band <= HF_TOP_BAND)
        relay_frame(rx_f24, 0x0100, 11);
    rf_frame(RF_FRAME24, rx_f24);
    pin_set(3, P3_RXS_ALL, 0);
    pin_set(3, (uint16_t)radio_tx.p3, 1);
    cmd(audio_word(0) | 1);
    cmd(func_word(radio.mode));
    rf_frame(RF_FRAME40, rx_f40);
    rf_dac(RF_DAC1, 1, 0);
    rf_dac(RF_DAC2, 2, rx_dac2[0]);
    rf_dac(RF_DAC2, 3, rx_dac2[1]);
    if (tx_gated) {                     /* last: until the DSP's transmit bit is off, no carrier */
        cmd(0x74000000);
        tx_gated = 0;
    }
    cmd(audio_word(0));
}

#define TX_DEAD_FORL 8                  /* 1 % into 50 ohms reads 25 and more on 2 m */
static int tx_dead_told;                /* this transmission's power looked at */

/* the meters while transmitting: the last and the highest */
static void tx_meters(void)
{
    static const int ch[3] = { 2, 3, 1 };      /* FORL, REFL, IDL */

    for (int i = 0; i < 3; i++) {
        int v = (int)adc_read(ch[i]);

        radio_tx.now[i] = v;
        if (v > radio_tx.max[i])
            radio_tx.max[i] = v;
    }
    for (int i = 0; i < 8; i++)
        radio_tx.an_tx[i] = (uint16_t)adc_read(i);
    read_vd();
    {   /* the sub-CPU's ALCL, 7 + 7 bits (radio_sub_apply asks for it) */
        const uint8_t *r = sublink_regs();
        int v = (r[0x27] & 0x7F) << 7 | (r[0x28] & 0x7F);

        radio_tx.alcl = v;
        if (v > radio_tx.alcl_max)
            radio_tx.alcl_max = v;
        if (v < radio_tx.alcl_min)
            radio_tx.alcl_min = v;
    }
}

/* The microphone's PTT: P5_5 (MICPTT), high while pressed [SM p85, VM;
 * low at rest on the user's radio, HW]. Taken as pressed or released
 * once it reads the same for PTT_DEBOUNCE_MS; a transmission by PTT lasts
 * while it is held, the time-out timer's minutes at most (tx_guard.h). */
#define P5_MICPTT       (1u << 5)
#define PTT_DEBOUNCE_MS 20

static int ptt_down;                    /* the PTT held, debounced (ptt_poll) */

int radio_ptt_held(void)
{
    return ptt_down;
}

static struct ptt_line ptt_line = PTT_LINE_INIT;        /* ptt_line.h: held since the start is no press */

static int ptt_poll(uint32_t now)
{
    int v = (PPR(5) & P5_MICPTT) != 0 || bt_ptt() || mod_in_pc_held();  /* or a Bluetooth headset's, or the PC's (mod_in.h) */
    int edge = ptt_line_poll(&ptt_line, v, now, PTT_DEBOUNCE_MS * TICKS_PER_MS);

    if (edge >= 0)
        ptt_down = edge;
    return edge;                        /* an edge: 1 pressed, 0 released */
}

/* What the mode would send that is not set (app/menu_ui.c, SET > My
 * Station: "MY CALL", "DMR ID" ...), 0 if nothing; 0 as a pointer: no
 * check (BOOT.BIN). A transmission asked for then is not started. */
const char *(*radio_tx_check)(int mode, int src);
uint32_t (*radio_tx_dv)(int mode, int src, int look);

/* what a key-up by @src would send now, for tx_guard, when the code plug
 * channel the radio is on says (tx_guard.h tx_guard_cp_sends): in FM the
 * tone or DCS code and the width, here; in a DV mode what the app says; the
 * hotspot's is its network's, never a channel's. @look: the screen's TX
 * mark asks (the GUI task), not the radio task */
static uint32_t cp_id_now(int src, int digital, int look)
{
    if (radio.mode == RADIO_FM)
        return tone_tx_id(&radio_tone, radio.filter != 0, digital);
    return src != TXG_SRC_HOTSPOT && RADIO_MODE_DV(radio.mode) && radio_tx_dv ? radio_tx_dv(radio.mode, src, look) : 0;
}

static void cp_sends_now(int src)
{
    struct tx_guard_cp_ch c;

    if (tx_guard_cp_on(&c))
        tx_guard_cp_sends(cp_id_now(src, radio_tx_digital, 0));
}

/* the transmission by @src on @hz: refused by the code plug channel now,
 * whatever it was at the key-up (a pick, a setting changed since) */
static int cp_refuses_now(int src, uint32_t hz)
{
    cp_sends_now(src);
    return tx_guard_cp_why(hz, radio.mode, radio_tx_digital);
}

volatile int radio_cp_hand;             /* the operator changed something of the channel */
void (*volatile radio_cp_leave)(void);
uint32_t (*volatile radio_dmr_cc)(int *cc);
int (*volatile radio_tx_cc)(void);

/* a change by hand to be taken now: not while a request or a filter waits
 * for radio_poll(), which may be the very change (asked in the middle of a
 * turn), or the channel would be held to what was sent before it. One step:
 * another change with its filter may come at any moment. Each turn takes
 * all that was asked before it, so the change waits for the next at most */
static int hand_take(void)
{
    uint32_t irq = pins_irq_off();
    int now = radio_cp_hand && radio_want_seq == want_done && radio_want_filter < 0 && radio_filter_before < 0;

    if (now)
        radio_cp_hand = 0;
    pins_irq_restore(irq);
    return now;
}

/* a code plug channel, while nothing is keyed: left (the radio is on
 * another frequency) or a pick not carried out, so the operator's own
 * settings are put back before the next key-up is asked; or changed by hand (tx_guard.h) */
static void cp_poll(void)
{
    if ((tx_guard_cp_away() || tx_guard_cp_failed()) && radio_cp_leave) {
        radio_cp_leave();               /* it tells tx_guard once they are (tx_guard_cp_left) */
    }
    if (hand_take()) {
        tx_guard_cp_hand(radio.mode, cp_id_now(TXG_SRC_MIC, 0, 0), radio_tx_cc ? radio_tx_cc() : -1);
    }
}

static int air_carrier = TXG_AIR_UNKNOWN;       /* air_step()'s last */

/* what the receiver knows of the frequency, for the channel's transmit
 * rule (chan_busy.h) */
static void air_step(void)
{
    static struct chan_busy b;
    struct tx_guard_cp_ch c;
    struct chan_in i = {
        .on = !radio_tx.on && radio.rx, .hz = hw_hz, .mode = radio.mode, .sql = radio.sql, .fm_open = air_open,
        .s = radio.smeter < 0 ? -1 : radio_smeter_scaled(radio.smeter) > (radio.sql - CHAN_SQL_MID) * 16383 >> 7,
        .reads = air_reads, .call = call_rx_active(), .cc = -1, .own = -1, .decodes = radio_dmr_cc != 0, .ms = tone_ms(),
    };
    int carrier, cc;

    if (radio_tx.on)
        meter_new = 0;                  /* one from the transmission says nothing of the receiver */
    if (tx_guard_cp_on(&c))
        i.own = c.cc;
    if (radio_dmr_cc)
        i.bursts = radio_dmr_cc(&i.cc);
    chan_busy_step(&b, &i, &carrier, &cc);
    tx_guard_set_air(carrier, cc);
    air_carrier = carrier;
}

void (*volatile radio_net_ptt)(int edge);
void (*volatile radio_net_poll)(void);
volatile const char *radio_tx_refused;  /* the last thing missing */
volatile unsigned radio_tx_refusals;    /* times a transmission was refused */
volatile int radio_tx_refused_band;     /* 1: refused for the frequency, radio_tx_refused says why */
volatile int radio_tx_hotspot_why;      /* radio.h */

/* Where this radio has a transmit path: radio_tx_path_at (radio_band.c;
 * none from 200 to 400 MHz, none from 470 MHz up). */
#define TX_BATTERY_MIN_PCT 2            /* 3.4 V a cell: at it and under, no transmitting */

static int battery_empty(void)
{
    int pct = charger_percent();

    return pct >= 0 && pct <= TX_BATTERY_MIN_PCT && charger_power() != CHARGER_ON_DC;
}

int radio_tx_possible(void)
{
    struct duplex_tx dtx;
    uint32_t tx_hz;
    int tx_mode;

    /* what tx_poll asks of the operator's PTT, only looked at. The PTT is
       Network Terminal's while that has it: it keys nothing here */
    if (!radio.rx || radio_net_ptt || battery_empty() || radio_tx_freq(TXG_SRC_MIC, &tx_hz, &dtx) != TXF_OK ||
        !radio_tx_path_at(tx_hz) || (dtx.dir != DUP_SIMPLEX && (!dtx.ok || radio_band_of(tx_hz) != radio.band)) ||
        (radio_tx_check && radio_tx_check(radio.mode, TXG_SRC_MIC)))
        return 0;
    tx_mode = txfreq_tx_mode(radio.mode, radio.hz, tx_hz);
    return tx_guard_ptt_why(tx_hz, tx_mode, radio_tx_digital, cp_id_now(TXG_SRC_MIC, radio_tx_digital, 1)) == TXG_OK;
}

/* The PA's protection, ours (stock's ARM does its own; we found no
 * circuit that does it for us): every poll while transmitting (10 ms),
 * from the meters tx_meters just read.
 *
 * - The reflected power: over TXG_PROTECT_REFL_MW the drive steps down an
 *   eighth a poll (over TXG_PROTECT_HARD_MW it is halved: from 10 W into an
 *   open or a short down to about 1 W in a few polls, not 10 to 20),
 *   and back up a step a poll (tx_guard_climb) once under
 *   TXG_PROTECT_BACK_MW, to what RF POWER asks. A high SWR alone never ends
 *   a transmission: an antenna tuner needs a carrier into the mismatch
 *   to tune, and gets it, folded back to about 1 W; tuned, the power
 *   comes back by itself.
 * - The PA's current (IDL): over TXG_PROTECT_FOLD_MA the drive steps down the
 *   same way; over PROTECT_TRIP_MA for PROTECT_POLLS polls running the
 *   transmission ends (radio_tx_tripped says so).
 * The limits are ours, not stock's (not known yet). Without the SWR or
 * Po calibration in the EEPROM, |G| over SWR 2.5 folds back instead. */
/* the fold back's limits and its steps: tx_guard.h TXG_PROTECT_*, tx_guard_protect */
#define PROTECT_TRIP_MA  3200
#define PROTECT_POLLS    3

volatile const char *radio_tx_tripped;  /* "PA 3.5 A": the last stop */
volatile int radio_tx_fold;             /* RADIO_FOLD_*: the power held under RF POWER's, and why */
volatile int radio_tx_fold_swr;         /* ... the SWR x 10 then (-1 none) */
volatile int radio_tx_fold_ma;          /* ... and the PA's current */
volatile int radio_tx_swr = -1;         /* the SWR x 10 at the last poll, -1 none (too little power, no calibration) */
volatile unsigned radio_tx_trips;       /* stops, for the screen's note */
static char tripped[24];

/* 1: stop now (radio_tx_tripped says why). *@drive: the drive the
 * protection allows from the one now; it does not set it: tx_poll() sets
 * the lower of this and tx_guard_slew()'s (tx_guard.h), so neither can
 * raise the drive over what the other allows */
static int tx_protect(uint8_t *drive)
{
    static int ma_over, folding;
    static struct tx_guard_protect prot;
    int band = radio.band, g = radio_tx_gamma(band, radio_tx.now[0], radio_tx.now[1]);
    int ma = radio_tx_id_ma(radio_tx.now[2]), po = radio_tx_po_mw(band, radio_tx.now[0]);
    int target = tx_drive_of(band, radio_tx_power), d = radio_tx.drive, refl = -1;

    *drive = radio_tx.drive;
    if (radio_tx.ms_on == 0) {          /* a new transmission */
        ma_over = folding = 0;
        memset(&prot, 0, sizeof prot);
    }
    radio_tx.ms_on++;
    ma_over = ma >= PROTECT_TRIP_MA ? ma_over + 1 : 0;
    if (ma_over >= PROTECT_POLLS) {
        format(tripped, sizeof tripped, "PA %d.%d A", ma / 1000, ma % 1000 / 100);
        radio_tx_tripped = tripped;
        radio_tx_trips++;
        LOGW("TX stopped: %s (FORL %d REFL %d IDL %d, drive %02x)", tripped, radio_tx.now[0],
             radio_tx.now[1], radio_tx.now[2], d);
        return 1;
    }
    if (g >= 0 && po >= 0)              /* the reflected power, mW: Po |G|^2 */
        refl = (int)((int64_t)po * g * g / (1023 * 1023));
    d = tx_guard_protect(&prot, radio_tx.drive, (uint8_t)target, g, refl, ma, radio_tx.now[0]);
    if (prot.why != TXG_PROTECT_OK)     /* why, for the screen */
        radio_tx_fold = prot.why == TXG_PROTECT_SWR ? RADIO_FOLD_SWR : RADIO_FOLD_CURRENT;
    radio_tx_fold_swr = radio_tx_swr_x10(g);
    radio_tx_fold_ma = ma;
    radio_tx_swr = radio_tx.now[0] > 20 ? radio_tx_fold_swr : -1;
    if (d != radio_tx.drive) {
        if (d < radio_tx.drive && !folding)
            LOGW("TX: folding back (SWR %d/10, Po %d mW, %d mA)", radio_tx_swr_x10(g), po, ma);
        folding = d < target;
    }
    *drive = (uint8_t)d;
    if (d >= target)
        radio_tx_fold = RADIO_FOLD_NONE;        /* all of RF POWER's again */
    return 0;
}

/* interrupts off and back, for a pair of words written or read as one */
static uint32_t irqs_off(void)
{
    uint32_t cpsr;

    __asm__ volatile("mrs %0, cpsr" : "=r"(cpsr));
    __asm__ volatile("cpsid i" ::: "memory");
    return cpsr;
}

static void irqs_back(uint32_t cpsr)
{
    if (!(cpsr & 0x80))
        __asm__ volatile("cpsie i" ::: "memory");
}

void radio_tx_ask(int seconds, int src)
{
    uint32_t c = irqs_off();

    want_src = src;
    radio_want_tx = seconds;
    irqs_back(c);
}

static uint32_t want_at_hz;             /* radio_tx_ask_at's place; 0 none given */
static int want_at_mode;

int radio_tx_ask_at(int seconds, int src, uint32_t hz, int mode)
{
    uint32_t c = irqs_off();
    int put = tx_ask_may_put(radio_want_tx, want_src, src);

    if (put) {
        radio_want_tx = tx_ask_put(seconds, tx_guard_keyed_src() == src);
        want_src = radio_want_tx < 0 ? TXG_SRC_AUTO : src;
        want_at_hz = hz;
        want_at_mode = mode;
        if (seconds > 0)
            radio_tx_hotspot_why = TXG_OK;
    }
    irqs_back(c);
    return put;
}

/* the request and who made it, taken (radio_want_tx back to -1). One of
 * the hotspot's that is not for here and now is dropped as if never made
 * (tx_ask.h); everyone else's as they are */
static int take_ask(int *src)
{
    uint32_t c = irqs_off(), at_hz = want_at_hz;
    int want = radio_want_tx, at_mode = want_at_mode;

    *src = want_src;
    if (want >= 0) {
        radio_want_tx = -1;
        want_src = TXG_SRC_AUTO;
        want_at_hz = 0;
    }
    irqs_back(c);
    if (want >= 0 && *src == TXG_SRC_HOTSPOT) {
        int left = tx_ask_hotspot(want, at_hz, at_mode, radio.hz, radio.mode, radio_tx.on,
                                  tx_guard_keyed_src() == TXG_SRC_HOTSPOT, radio_tx_end);

        if (left < 0 && want > 0)
            LOGW("TX refused: the hotspot asked for %lu.%06lu MHz, mode %d; the radio is on %lu.%06lu MHz, mode %d%s",
                 (unsigned long)(at_hz / 1000000), (unsigned long)(at_hz % 1000000), at_mode,
                 (unsigned long)(radio.hz / 1000000), (unsigned long)(radio.hz % 1000000), radio.mode,
                 radio_tx.on ? ", transmitting" : "");
        want = left;
    }
    return want;
}

/* does the DSP's program know the gated carrier (src/dsp/status.c
 * DB000078)? One from before it would keep the carrier on through the
 * other timeslot. Asked at each press, as codec_report() asks */
static int dsp_can_gate(void)
{
    unsigned seen = radio_words_n;
    int ok = 0;

    if (!dsp_from_sd)
        return 0;
    cmd(0xDB000078u);
    for (int i = 0; i < 20 && !ok; i++) {
        status_words();
        while (seen != radio_words_n && !ok)
            ok = (radio_words[seen++ % RADIO_WORDS] & 0xFFFFFF01u) == 0x40475401u;
        if (!ok)
            delay_ms(3);
    }
    cmd(0xDB0001F1u);
    return ok;
}

static void rpt_refused(const char *why)
{
    radio_tx_refused = why;
    radio_tx_refused_band = 1;
    radio_tx_refusals++;
    LOGW("TX: %s", why);
}

/* The PTT in DMR on a repeater channel (modes/dmr_rptx.h): it does not key
 * at once. The repeater is listened for, woken, its slots read; then this
 * answers 1 and tx_poll keys as for a PTT. *@ptt: the edge, -1 once taken.
 * Locked: nothing here, and tx_guard refuses it (TXG_DMR_RPT) */
static int rpt_step(int *ptt, int want, uint32_t now)
{
    static int mine;                    /* this key-up is ours */
    uint32_t epoch, t = scope_clock(&epoch);
    int act, was;

    if (!dmr_rptx_locked)
        return 0;                       /* a card app */
    if (*ptt == 1 && want < 0 && !radio_tx.on && radio.rx && radio.mode == RADIO_DMR && !dmr_rptx_locked()) {
        struct duplex_tx dtx;
        uint32_t hz;
        int cc = radio_tx_cc ? radio_tx_cc() : -1;

        if (radio_tx_freq(TXG_SRC_MIC, &hz, &dtx) == TXF_OK &&
            (hz > radio.hz ? hz - radio.hz : radio.hz - hz) >= TX_GUARD_DMR_SHIFT) {
            mine = 0;
            if (!tx_guard_enabled())
                return 0;               /* Transmit OFF: tx_guard says so, as ever */
            *ptt = -1;
            if (dv_filter.dmr_ts != 1 && dv_filter.dmr_ts != 2)
                rpt_refused("DMR repeater: choose TS 1 or 2 (SET > DV Modes)");
            else if (cc < 0 || cc > 15)
                rpt_refused("DMR repeater: no color code");
            else if (!dsp_can_gate())
                rpt_refused("DMR repeater: DSPPROG.BIN is older");
            else
                dmr_rptx_press((uint8_t)cc, (uint8_t)(dv_filter.dmr_ts - 1), scope_clock(&epoch));
            return 0;
        }
    }
    if (*ptt == 0)
        dmr_rptx_release();
    was = dmr_rptx_active();
    if (!was) {
        mine = mine && radio_tx.on;
        return 0;
    }
    if ((radio_tx.on && !mine) || radio.mode != RADIO_DMR || (want > 0 && !mine) || !tx_guard_enabled()) {
        dmr_rptx_release();             /* another's key-up, or the radio went elsewhere */
        return 0;
    }
    act = dmr_rptx_poll(t, epoch, air_carrier == TXG_AIR_BUSY || (air_carrier == TXG_AIR_UNKNOWN && radio.smeter >= 0
                                  && radio_smeter_scaled(radio.smeter) > 8191 * 5 / 9), radio_tx.on, radio_tx_hold);
    if (!dmr_rptx_active() && dmr_rptx_why())
        rpt_refused(dmr_rptx_why());
    if (act == DMR_RPTX_UNKEY && radio_tx.on) {
        radio_tx.until = now;
        tx_open = 0;
    }
    if (act == DMR_RPTX_KEY && !radio_tx.on) {
        mine = 1;
        return 1;
    }
    return 0;
}

/* the PA's temperature and the power source in the log, when what they
 * allow changes */
static void tx_readings_log(void)
{
    static int down = -1, stop, late, dc, none, high;
    struct tx_guard_thermal t;
    struct tx_guard_supply s;

    tx_guard_thermal(&t);
    tx_guard_supply(&s);
    if (down >= 0 && t.down == down && t.stop == stop && t.late == late && s.dc == dc && s.none == none && s.high == high)
        return;
    if (down >= 0 && (t.stop > stop || t.late > late || s.none > none || t.down > down))   /* not the start's "none yet" */
        LOGW("TX: PA temperature %d counts (sensor %d%s), %s", t.counts, t.real,
             t.forced >= 0 ? ", tested by \"tx temp\"" : "", tx_guard_thermal_text());
    else
        LOGI("TX: PA temperature %d counts, %s", t.counts, tx_guard_thermal_text());
    LOGI("TX: %s, supply %d mV (VDL %d)%s: at most %d%% RF POWER, %s", s.dc ? "external DC" : "as on the battery",
         s.vdl_mv, s.vdl, s.none ? ", TOO LOW" : s.wait ? ", not read yet" : s.high >= TX_GUARD_HIGH_N ? ", TOO HIGH" : s.high ? ", a reading too high: MIN" : "", tx_guard_ceiling(), tx_guard_ceiling_text());
    down = t.down, stop = t.stop, late = t.late, dc = s.dc, none = s.none, high = s.high;
}

/* radio_poll()'s part: 1 while transmitting (the rest waits) */
static int tx_poll(void)
{
    int asked_src;
    int want = take_ask(&asked_src);
    int asked = want >= 0;              /* a request taken this poll (radio_tx_ask or a bare write) */
    uint32_t now = ticks();
    int ptt = ptt_poll(now);
    uint8_t protect_drive;
    static int by_ptt, by_key;          /* by_key: BK-IN, the paddle (upstream's) */
    static int by_vox;                  /* VOX (#118, drivers/vox.h): the mic's level */
    static int tx_talk;                 /* the PTT pressed while a picture goes out */
    static int vox_lvl_sent;            /* the SHARC's levels asked for (VOX_LVL_ON_WORD) */
    uint32_t step_ms = 0;               /* since the last poll */
    uint32_t thml, vdl;                 /* the sub-CPU's: the PA's temperature, its supply */
    int vox_st;
    int cw_want = 0;
    int rpt_key;                        /* DMR through a repeater: key now */

    if (ptt_line_known(&ptt_line))      /* told only once it is known: the first tells tx_guard what is held since the start */
        tx_guard_ptt(ptt_down);
    tx_guard_beat();                    /* the transmit owner is alive (tx_guard_watch) */
    {   /* the automatic-transmit watchdog's clock: ms since the last poll */
        static uint32_t clk_at, clk_frac;
        static int clk_started;
        uint32_t d;

        if (!clk_started) {
            clk_at = now;
            clk_started = 1;
        }
        d = now - clk_at + clk_frac;
        clk_at = now;
        clk_frac = d % TICKS_PER_MS;
        tx_guard_clock(d / TICKS_PER_MS);
        tx_ms += d / TICKS_PER_MS;
        step_ms = d / TICKS_PER_MS;
    }
    /* the PA's temperature and the power source, before anything is asked
       of tx_guard: how old each is counts too (tx_guard.h) */
    thml = sublink_thml(), vdl = sublink_vdl();     /* each before its age (sublink.h) */
    tx_guard_temp_feed(step_ms, thml, sublink_thml_age());
    tx_guard_supply_feed(step_ms, vdl, sublink_vdl_age(), charger.ok ? charger_power() : -1, charger.polls,
                         (ticks() - charger.at) / TICKS_PER_MS);
    tx_readings_log();
    /* VOX (#118, drivers/vox.h): ON only by the operator, OFF at every
       start; Transmit OFF or a mode it may not key in turns it OFF; the
       SHARC's levels asked for while it is ON; then its answer for this
       poll (keyed: whether a VOX transmission goes on) */
    if (vox_on() && !tx_guard_enabled())
        vox_off(tx_guard_why_text(TXG_TX_OFF));
    if (vox_on() && !tx_guard_vox_mode(radio.mode, radio_tx_digital))
        vox_off(tx_guard_why_text(TXG_VOX_MODE));
    if (dsp_from_sd && vox_on() != vox_lvl_sent) {
        vox_lvl_sent = vox_on();
        cmd(vox_lvl_sent ? VOX_LVL_ON_WORD : VOX_LVL_OFF_WORD);
    }
    vox_st = vox_poll(step_ms, by_vox && radio_tx.on);

    /* Network Terminal mode has the PTT: its edges go to the network and
       never key the transmitter (ptt_route.h, docs/NET_TERMINAL.md) */
    {
        void (*net_ptt)(int) = radio_net_ptt;
        void (*net_poll)(void) = radio_net_poll;

        if (net_poll)
            net_poll();
        if (ptt_route(ptt, net_ptt != 0, by_ptt) == PTTR_NET) {
            net_ptt(ptt);
            ptt = -1;                   /* taken: nothing below sees it */
        }
    }
    rpt_key = rpt_step(&ptt, want, now);
    tx_guard_dmr_slot(rpt_key);         /* this poll's key-up alone */
    if ((ptt == 1 || rpt_key) && want < 0 && !radio_tx.on) {
        want = 1;                       /* kept going while held (tx_open) */
        by_ptt = 1;
        ptt_src = (PPR(5) & P5_MICPTT) || mod_in_pc_held() ? mod_in_ptt_src(radio.mode) : 2; /* whose PTT: whose audio (MOD Input: mod_in.h) */
        bt_audio_words();
        LOGI("PTT pressed");
    } else if (key_tx_want && want < 0 && !radio_tx.on && !by_ptt) {
        want = 1;                       /* BK-IN: the paddle (radio_key_poll); kept by tx_open */
        by_key = 1;
        key_tx_want = 0;
    } else if (vox_st == VOX_KEY && want < 0 && !radio_tx.on && !by_ptt && !by_key) {
        want = 1;                       /* VOX: speech at the mic; kept by tx_open, let go by vox_poll */
        by_vox = 1;
        ptt_src = 0;                    /* the hand mic's audio, the one VOX hears */
        bt_audio_words();
        LOGI("VOX: speech at the mic");
    } else if (ptt == 0 && by_ptt) {
        want = 0;
        by_ptt = 0;
        ptt_src = -1;
        LOGI("PTT released");
    }
    /* pressed while a D-STAR picture goes out: voice with it until let go
       (app/dv_send.h). It keys nothing: the picture's transmission is the
       one on, under its own source, and ends with it */
    if (ptt == 1 && radio_tx.on && tx_guard_keyed_src() == TXG_SRC_DVPIC) {
        tx_guard_talk(1);
        tx_talk = tx_guard_talking();   /* not under PTT Lock */
        if (tx_talk) {
            ptt_src = (PPR(5) & P5_MICPTT) ? 0 : 2;     /* whose PTT: whose audio */
            bt_audio_words();
        }
        LOGI("PTT pressed: %s", tx_talk ? "voice with the picture" : "PTT Lock is on, the picture alone");
    } else if (tx_talk && (!ptt_down || !radio_tx.on)) {
        tx_talk = 0;
        ptt_src = -1;
        LOGI("PTT released: the picture alone");
    }
    tx_guard_talk(tx_talk);

    /* CW's request comes with its text (cw_key_send): taken with it,
       keyed or refused, so a refused one never goes out later. Every
       request taken takes its text too: one taken while a PTT or the
       paddle (BK-IN) still held the transmitter was dropped here without
       its text, cw_key.c's ready stayed 1 and every later SEND was refused
       ("a message still going out") until a restart [HW, int16, 2026-12-19] */
    if (asked) {
        cw_want = cw_key_take(asked_src);
        if (cw_want && (by_ptt || by_key)) {
            LOGW("TX refused: the CW text dropped (%s holds the transmitter)", by_ptt ? "the PTT" : "the BK-IN paddle");
            cw_key_stop();
            cw_want = 0;
            want = -1;                  /* not the PTT's or the paddle's to key */
        }
    }

    if (radio_want_dsp_flash && !radio_tx.on) {
        radio_want_dsp_flash = 0;
        if (dsp_reload(0) == DSP_OK)
            radio_restart(radio.hz, radio.mode);
    }
    /* Busy Lockout's channel state, before tx_guard is asked (tx_guard.h):
       the receiver's (for a repeater, its output; XFC held, the TX
       frequency): FM, the squelch open, or a carrier another tone than
       ours keeps silent (TSQL, DTCS: they are on the channel all the same,
       #308); DV, a call coming in on the air (not one of a network's, shown
       while the hotspot is about to relay it). Keyed, it is not asked. */
    tx_guard_set_busy(!radio_tx.on && radio.rx &&
                      (RADIO_MODE_DV(radio.mode) ? call_rx_on_air()
                       : radio.squelch_open || (radio.mode == RADIO_FM && air_heard)));
    air_step();                         /* and what a code plug channel's transmit rule asks */
    if (want >= 0) {
        int why = TXG_OK;
        /* for the source that would key (tx_guard_may_key's below): D-STAR's
           route is the operator's, not the hotspot's (hs_air.h hs_air_own_header) */
        const char *missing = want > 0 && radio_tx_check ?
            radio_tx_check(radio.mode, by_key ? TXG_SRC_KEY : by_vox ? TXG_SRC_VOX : !by_ptt ? asked_src : ptt_src == 2 ? TXG_SRC_BT : TXG_SRC_MIC) : 0;
        /* where it would transmit, worked out in ONE place (radio_tx_freq):
           the frequency shown, or duplex's shown -/+ the repeater offset
           (duplex.h, the operator's FM/DV voice), then dTX or SPLIT on that
           (txfreq.h); RIT never (it moves only the receiver). Every check
           below is made on tx_hz, the TRANSMIT frequency, never the
           receiver's; dtx says what duplex did (for its refusals) */
        struct duplex_tx dtx;
        uint32_t tx_hz;
        int txf = radio_tx_freq(by_key ? TXG_SRC_KEY : by_vox ? TXG_SRC_VOX : !by_ptt ? asked_src : ptt_src == 2 ? TXG_SRC_BT : TXG_SRC_MIC,
                                &tx_hz, &dtx);
        int tx_mode = txfreq_tx_mode(radio.mode, radio.hz, tx_hz);  /* the receiver's, but over an inverting satellite */

        /* every keying path comes here. Both sets of checks hold, each
           can only refuse: the transmit path and SET > DV My Station
           (upstream's), then the band plan and the latches (tx_guard.h) */
        if (want > 0 && !radio_tx.on && !tx_guard_enabled()) {
            /* SET > Function > Transmit OFF: tx_guard says so first, for
               every source, whatever else would refuse (its note is the
               screen's "transmit is off") */
            why = tx_guard_may_key(by_key ? TXG_SRC_KEY : by_vox ? TXG_SRC_VOX : !by_ptt ? asked_src : ptt_src == 2 ? TXG_SRC_BT : TXG_SRC_MIC,
                                   tx_hz, tx_mode, radio_tx_digital);
            LOGW("TX refused: %s (%s %d)", tx_guard_why_text(why),
                 by_key ? "BK-IN paddle" : by_vox ? "VOX" : !by_ptt ? "asked by source" : ptt_src == 2 ? "BT PTT" : "mic PTT", !by_ptt ? asked_src : 0);
        } else if (want > 0 && !radio_tx.on && battery_empty()) {
            /* upstream's (9bd89ef): the battery nearly empty and no DC: the
             * PA's supply is the battery (USB only charges it), and gives no
             * power [HW, 2026-12-18: 6.4 V, 0.02 W out at 10 %]. After
             * Transmit OFF, which tx_guard says first */
            radio_tx_refused = "TX: BATTERY EMPTY";
            radio_tx_refused_band = 1;
            radio_tx_refusals++;
            why = TXG_BATTERY;
            LOGW("TX refused: the battery at %d mV, no DC", charger.vbat_mv);
        } else if (want > 0 && !radio_tx.on && txf != TXF_OK) {
            /* dTX or SPLIT on, its frequency not to be had (txfreq.h) */
            radio_tx_refused = txfreq_why_text(txf);
            radio_tx_refused_band = 1;
            radio_tx_refusals++;
            why = TXG_TX_FREQ;
            LOGW("TX refused: %s", txfreq_why_text(txf));
        } else if (want > 0 && !radio_tx.on && !radio_tx_path_at(tx_hz)) {
            radio_tx_refused = "200-400 MHz: receive only";
            radio_tx_refused_band = 1;
            radio_tx_refusals++;
            why = TXG_OUT_OF_BAND;
            LOGW("TX refused: no transmit path at %lu.%06lu MHz", (unsigned long)(tx_hz / 1000000),
                 (unsigned long)(tx_hz % 1000000));
        } else if (want > 0 && !radio_tx.on && dtx.dir != DUP_SIMPLEX &&
                   (!dtx.ok || radio_band_of(tx_hz) != radio.band ||
                    tx_guard_freq(tx_hz, radio.mode, radio_tx_digital) != TXG_OK)) {
            /* duplex: the repeater's input (dTX on top, if on) outside the
               band plan in force (147.990 DUP+ -> 148.590), or not in this
               band record: said as duplex's, so the operator sees why an
               in-band frequency is refused (tx_guard_may_key below would
               refuse it too) */
            format(dup_refused, sizeof dup_refused, "%s: TX %lu.%03lu MHz out of band", duplex_name(dtx.dir),
                   (unsigned long)(tx_hz / 1000000), (unsigned long)(tx_hz / 1000 % 1000));
            radio_tx_refused = dup_refused;
            radio_tx_refused_band = 1;
            radio_tx_refusals++;
            why = TXG_OUT_OF_BAND;
            LOGW("TX refused: %s %lu kHz: TX %lu.%06lu MHz outside the band plan (RX %lu.%06lu MHz)",
                 duplex_name(dtx.dir), (unsigned long)(dtx.offset / 1000),
                 (unsigned long)(tx_hz / 1000000), (unsigned long)(tx_hz % 1000000),
                 (unsigned long)(radio.hz / 1000000), (unsigned long)(radio.hz % 1000000));
        } else if (missing && !radio_tx.on) {  /* who we are not set: no transmission */
            radio_tx_refused = missing;
            radio_tx_refused_band = 0;
            radio_tx_refusals++;
            why = TXG_LOCKED;
            LOGW("TX refused: no %s (SET > DV My Station)", missing);
        } else if (want > 0 && !radio_tx.on && asked_src == TXG_SRC_CW && !by_ptt &&
                   (!cw_want || (radio.mode != RADIO_CW && radio.mode != RADIO_CWR))) {
            why = TXG_LOCKED;           /* keyed CW: its text, in CW or CW-R only (cw_key_send) */
            LOGW("TX refused: CW %s", !cw_want ? "asked for without its text" : "outside CW and CW-R");
        } else if (want > 0 && !radio_tx.on && asked_src == TXG_SRC_SWEEP_ID && !by_ptt &&
                   (!cw_want || (radio.mode != RADIO_CW && radio.mode != RADIO_CWR))) {
            why = TXG_LOCKED;           /* the antenna sweep's ID: its text, in CW or CW-R only (cw_key_send_id) */
            LOGW("TX refused: the sweep ID %s", !cw_want ? "asked for without its text" : "outside CW and CW-R");
        } else if (want > 0 && !radio_tx.on && asked_src == TXG_SRC_SWEEP && !by_ptt &&
                   radio.mode != RADIO_CW && radio.mode != RADIO_CWR) {
            why = TXG_NO_MODE;          /* the antenna sweep's steps: a steady carrier, CW or CW-R only */
        } else if (want > 0 && !radio_tx.on && asked_src == TXG_SRC_TUNE && !by_ptt &&
                   radio.mode != RADIO_CW && radio.mode != RADIO_CWR) {
            why = TXG_NO_MODE;          /* a tuner's carrier (app/tuner_run.c): the same */
        } else if (want > 0 && !radio_tx.on && asked_src == TXG_SRC_HOTSPOT && !by_ptt && !by_key &&
                   !RADIO_MODE_DV(radio.mode) && !hotspot_fm_ok()) {
            why = TXG_NO_MODE;          /* the hotspot: its network's frames in a DV mode, or decoded in FM; never the mic (app/hs_air.h) */
            LOGW("TX refused: the hotspot outside a DV mode");
        } else if (want > 0 && !radio_tx.on && radio.rx) {
            cp_sends_now(by_key ? TXG_SRC_KEY : by_vox ? TXG_SRC_VOX : !by_ptt ? asked_src : ptt_src == 2 ? TXG_SRC_BT : TXG_SRC_MIC);
            why = tx_guard_may_key(by_key ? TXG_SRC_KEY : by_vox ? TXG_SRC_VOX : !by_ptt ? asked_src : ptt_src == 2 ? TXG_SRC_BT : TXG_SRC_MIC,
                                   tx_hz, tx_mode, radio_tx_digital);
            if (why != TXG_OK)
                LOGW("TX refused: %s (%lu.%06lu MHz, mode %d, %s %d)", tx_guard_why_text(why),
                     (unsigned long)(tx_hz / 1000000), (unsigned long)(tx_hz % 1000000), radio.mode,
                     by_key ? "BK-IN paddle" : by_vox ? "VOX" : !by_ptt ? "asked by source" : ptt_src == 2 ? "BT PTT" : "mic PTT", !by_ptt ? asked_src : 0);
        }
        /* the transmit frequency is not where the receiver is (duplex, dTX,
           SPLIT, or RIT on): the DSP's word and the LO there first, locked,
           before anything is keyed (tx_retune); not in time, unlocked or
           another band record: nothing keyed, refused, the receiver back.
           Tuned back once the transmitter is off (below, after tx_off) */
        if (want > 0 && !radio_tx.on && radio.rx && why == TXG_OK && tx_hz != radio_rx_hz(radio.hz) &&
            !tx_retune(tx_hz)) {
            rx_retune(radio_rx_hz(radio.hz));
            radio_tx_refused = dtx.dir != DUP_SIMPLEX ? "DUP: TX frequency not set (LO)" : "TX: could not tune to the TX frequency";
            radio_tx_refused_band = 1;
            radio_tx_refusals++;
            why = TXG_TX_FREQ;
            LOGW("TX refused: %s, the LO not on %lu.%06lu MHz in time (UNLK %d); back on %lu.%06lu MHz",
                 duplex_name(dtx.dir), (unsigned long)(tx_hz / 1000000), (unsigned long)(tx_hz % 1000000),
                 radio_pll_unlk(), (unsigned long)(radio_rx_hz(radio.hz) / 1000000),
                 (unsigned long)(radio_rx_hz(radio.hz) % 1000000));
        }
        /* an online update began while the LO was tuned above (upd_run.c looks
           for a key-up only once, just after it says so) */
        if (want > 0 && !radio_tx.on && why == TXG_OK && tx_guard_card_working()) {
            if (radio.rx && tx_hz != radio_rx_hz(radio.hz))
                rx_retune(radio_rx_hz(radio.hz));
            why = TXG_CARD_WORK;
            radio_tx_refused = tx_guard_why_text(why);
            radio_tx_refused_band = 1;
            radio_tx_refusals++;
            LOGW("TX refused: %s", tx_guard_why_text(why));
        }
        if (asked && asked_src == TXG_SRC_HOTSPOT && want > 0 && !radio_tx.on && !by_ptt && !by_key && !by_vox)
            radio_tx_hotspot_why = missing && why == TXG_LOCKED ? TXG_OK : why;     /* for its page (hs_air.h); who we are: hs_air's own words */
        if (by_vox && want > 0 && !radio_tx.on && why != TXG_OK)
            vox_off(tx_guard_why_text(why));    /* VOX refused (the TX frequency's refusals too): OFF, the operator turns it on again */
        if (want > 0 && !radio_tx.on && radio.rx && why == TXG_OK) {
            if (!by_ptt && !by_key && !by_vox && want > tx_guard_ask_max(asked_src))
                want = tx_guard_ask_max(asked_src);     /* 30 s; WSPR its 120 */
            tx_digital = radio_tx_digital;
            tx_cut = 0;
            tx_open = by_ptt || by_key || by_vox;   /* until let go (BK-IN: the keyer idle; VOX:
                                                       the delay); the TOT ends it */
            for (int i = 0; i < 3; i++)
                radio_tx.max[i] = 0;
            radio_tx.alcl_max = 0, radio_tx.alcl_min = 0x3FFF;
            radio_tx.comp_db10 = -1;
            radio_tx.key_hold = -1;
            for (int i = 0; i < 3; i++)
                radio_tx.idle[i] = (int)adc_read(i == 2 ? 1 : 2 + i);
            for (int i = 0; i < 8; i++)
                radio_tx.an_rx[i] = (uint16_t)adc_read(i);
            memcpy(radio_tx.sub_rx, sublink_regs() + 0x20, sizeof radio_tx.sub_rx);
            if (dtx.dir != DUP_SIMPLEX)
                LOGI("TX: %s %lu kHz%s, RX %lu.%06lu MHz", duplex_name(dtx.dir), (unsigned long)(dtx.offset / 1000),
                     dtx.from_auto ? " (Auto Repeater)" : "",
                     (unsigned long)(dtx.rx_hz / 1000000), (unsigned long)(dtx.rx_hz % 1000000));
            tx_moved = tx_hz != radio_rx_hz(radio.hz);  /* tx_retune moved it: back at unkey */
            tx_guard_keyed(1);
            /* the drive of who keyed: the hotspot has its own ceiling */
            LOGI("TX on: %lu.%06lu MHz, mode %d, drive %02x, %d s", (unsigned long)(tx_hz / 1000000),
                 (unsigned long)(tx_hz % 1000000), radio.mode, tx_drive_of(radio.band, radio_tx_power), want);
            tot_at = now;                /* this poll's time, as the time-out block below takes it:
                                           a later ticks() made now - tot_at wrap, a time-out at once */
            tot_frac = 0;
            if (cw_want)
                cmd(CW_KEY_GATE_ON);    /* the SHARC's CW keyed by our words, before the transmit bit */
            /* whose sound goes out, before the carrier and whoever keyed: a poll later is
               after the transmission, and until then the live microphone was on the air */
            bt_audio_words();
            radio_tx.hz = tx_hz;            /* where it transmits: tx_on's last check, and the band plan held to it below */
            tx_on();
            if (cw_want) {              /* the keyer from now (tx_on took its time) */
                cw_key_start(tx_ms + (ticks() - now) / TICKS_PER_MS);
                tx_cw = 1;
                cw_want = 0;
            }
            radio_tx.band = radio.band;     /* for its meters afterwards (the SWR page) */
            radio_tx.ms_on = 0;         /* tx_protect: a new one */
            radio_tx.on = 1;
            tx_dead_told = 0;
            radio_tx.t0 = now;
            radio_tx.until = now + (uint32_t)want * 1000u * TICKS_PER_MS;
        } else if (want == 0 && radio_tx.on) {
            radio_tx.until = now;
            tx_open = 0;
        }
    }
    if (by_key && !radio_tx.on)
        key_refused = 1;                /* BK-IN refused (tx_guard or upstream's checks): not again till let go */
    if (by_ptt && !radio_tx.on) {
        /* the PTT's key-up refused (or its transmission over while held):
           not the PTT's any more, so a request taken later while it is
           still held is judged as its own source (its limits, not the
           mic's) and not held open by the PTT; tx_guard_ptt keeps the TOT
           latch till it is let go */
        by_ptt = 0;
        ptt_src = -1;
    }
    if (cw_want)
        cw_key_stop();                  /* not keyed: its text dropped */
    if (!radio_tx.on) {
        static uint32_t vd_at;

        by_key = 0;                     /* refused, or over */
        by_vox = 0;
        if (now - vd_at >= 1000u * TICKS_PER_MS) {
            vd_at = now;
            read_vd();
        }
        return 0;
    }
    {   /* the time-out timer: ms since the last poll (ticks() wraps in 12 min) */
        uint32_t d = now - tot_at + tot_frac;

        if (tx_guard_talking())         /* the picture waits, more or less: the seconds asked for it too */
            radio_tx.until += now - tot_at;
        tot_at = now;
        tot_frac = d % TICKS_PER_MS;
        if (tx_guard_elapse(d / TICKS_PER_MS) == TXG_TIME_OUT && !tx_cut) {
            LOGW("TX cut: time-out timer, %d min; let go of the PTT to transmit again", tx_guard_tot_min());
            tx_cut = 1;
        }
    }
    if (tx_open && !tx_cut)             /* by PTT: on while held */
        radio_tx.until = now + 1000u * TICKS_PER_MS;
    if (!tx_guard_enabled() && !tx_cut) {  /* SET > Function > Transmit turned OFF meanwhile */
        LOGW("TX cut: %s", tx_guard_why_text(TXG_TX_OFF));
        tx_cut = 1;
    }
    if (tx_guard_keyed_src() == TXG_SRC_HOTSPOT && !RADIO_MODE_DV(radio.mode) && !hotspot_fm_ok() && !tx_cut) {
        LOGW("TX cut: the hotspot's FM without its own sound");
        tx_cut = 1;
    }
    if (tx_guard_leaving() && !tx_cut) {   /* the program ends (tx_leave.h): it waits for this */
        LOGW("TX cut: the radio restarts or switches off");
        tx_cut = 1;
    }
    if (tx_guard_rx_only_mode(radio.mode) && !tx_cut) {    /* ISB chosen meanwhile */
        LOGW("TX cut: %s", tx_guard_why_text(TXG_RX_ONLY));
        tx_cut = 1;
    }
    if (tx_guard_rx_page() && !tx_cut) {   /* a receive-only page opened meanwhile */
        LOGW("TX cut: %s", tx_guard_why_text(TXG_RX_PAGE));
        tx_cut = 1;
    }
    if (!tx_cut) {                      /* a code plug channel refuses it meanwhile */
        int w = cp_refuses_now(tx_guard_keyed_src(), radio_tx.hz);

        if (w != TXG_OK) {
            LOGW("TX cut: %s", tx_guard_why_text(w));
            tx_cut = 1;
        }
    }
    if (RADIO_MODE_FDV(radio.mode) && tx_guard_fdv_locked() && !tx_cut) {  /* FreeDV locked meanwhile */
        LOGW("TX cut: FreeDV %s", tx_guard_why_text(TXG_LOCKED));
        tx_cut = 1;
    }
    if (tx_guard_latched() == TXG_FAULT && !tx_cut) {
        LOGW("TX cut: forced off by the watchdog (no radio task heartbeat); latched: \"tx clear\"");
        tx_cut = 1;
    }
    if (tx_guard_latched() == TXG_HIGH_SWR && !tx_cut) {
        /* the interrupt's trip (radio_tx_swr_fast): TRAS and SCTXS are
           already off; the rest of the stop here */
        LOGW("TX cut: SWR above 5:1 (the interrupt's check); latched: let go of PTT, then \"tx clear\"");
        tx_cut = 1;
    }
    if (!tx_cut) {                      /* the PA too hot, how hot not known, or its supply too low or too high */
        int w = tx_guard_latched();

        if (w == TXG_HOT || w == TXG_TEMP_SENSOR || w == TXG_TEMP_STALE || w == TXG_SUPPLY || w == TXG_SUPPLY_HIGH || w == TXG_SUPPLY_WAIT) {
            struct tx_guard_thermal t;

            tx_guard_thermal(&t);
            LOGW("TX cut: %s (%d counts, %lu ms old; VDL %d)", tx_guard_why_text(w), t.counts,
                 (unsigned long)t.age_ms, (int)(sublink_vdl() & 0x3FF));
            tx_cut = 1;
        }
    }
    tx_meters();
    /* DV is a steady carrier: none a second in is a fault seen once on the
       radio (bias up, nothing sent, the next one fine); what is known of it */
    if (RADIO_MODE_DV(radio.mode) && !tx_dead_told && now - radio_tx.t0 > 1000 * TICKS_PER_MS) {
        tx_dead_told = 1;
        if (radio_tx.max[0] < TX_DEAD_FORL)
            LOGW("TX: no power out: FORL max %d, IDL %d, drive %02x, sub-CPU told %d, LO %lu Hz UNLK %d, FPGA word off due %d",
                 radio_tx.max[0], radio_tx.now[2], radio_tx.drive, sub_tx_sent, (unsigned long)sub_sent,
                 radio_pll_unlk(), fpga_link_off_due());
    }
    {   /* SWR from this pass's FORL and REFL: fold back, or off (tx_guard.h) */
        int f = radio_tx.now[0], r = radio_tx.now[1], g = radio_tx_gamma(radio.band, f, r);

        switch (tx_guard_swr(g, f)) {
        case TXG_SWR_TRIP:
            LOGW("TX cut: SWR above 5:1 (|G| %d/1023, FORL %d REFL %d); latched: let go of PTT, then \"tx clear\"",
                 g, f, r);
            tx_cut = 1;
            break;
        case TXG_SWR_FOLD:
            LOGW("TX power folded back to MIN: %s (|G| %d/1023, FORL %d REFL %d)",
                 g < 0 ? "no SWR calibration on this band" : "SWR above 3:1", g, f, r);
            break;
        }
    }
    {   /* still inside the band plan (the frequency waits while transmitting,
           so this is the belt to those braces) */
        int why = tx_guard_freq_src(tx_guard_keyed_src(), radio_tx.hz, radio.mode, tx_digital);  /* where it transmits */

        if (why == TXG_OK)              /* the US plan's segments too, as at the key-up (#283) */
            why = tx_guard_keyed_seg(radio_tx.hz, radio.mode, tx_digital);
        if (why != TXG_OK && !tx_cut) {
            LOGW("TX cut: %s", tx_guard_why_text(why));
            tx_cut = 1;
        }
    }
    /* the PA's protection (upstream's): the drive it would allow, and a
       stop on the PA's current */
    if (tx_protect(&protect_drive) && !tx_cut)
        tx_cut = 1;
    if (tx_cw && !tx_cut) {
        /* keyed CW (cw_key.h): the keyer's runs to the SHARC, the lead
           ahead; on while it holds; a key stuck down cuts it */
        uint32_t cw_w[CW_KEY_WORDS];
        int n, st = cw_key_poll(tx_ms, cw_w, &n);

        for (int i = 0; i < n; i++)
            cmd(cw_w[i]);
        if (st == CW_KEY_STUCK) {
            LOGW("TX cut: CW key stuck down");
            tx_cut = 1;
        } else {
            radio_tx.until = st == CW_KEY_HOLD ? now + 1000u * TICKS_PER_MS : now;
        }
    }
    if (tx_cut) {                       /* a guard stopped it: no tail */
        radio_tx.until = now;
        radio_tx_hold = 0;
    }
    if (!tx_cut) {
        /* the drive toward its target, a few steps a poll (tx_guard_slew),
           and never above what the PA's protection allows: the lower of
           the two wins */
        uint8_t d = tx_guard_slew(radio_tx.drive, tx_drive_of(radio.band, radio_tx_power));

        if (protect_drive < d)
            d = protect_drive;
        if (d != radio_tx.drive) {
            rf_dac(RF_DAC1, 0, d);
            radio_tx.drive = d;
        }
    }
    if (radio_mic_gain != mic_sent && (radio.mode == RADIO_FM || dsp_from_sd))
        mic_word();                     /* MIC GAIN turned while transmitting */
    if (dsp_from_sd && alc_peak(radio.band, radio_tx_power) != alc_sent)
        alc_word();                     /* RF POWER (or Max TX Power) turned meanwhile */
    if (dsp_from_sd && comp_now() != comp_sent)
        comp_word();                    /* COMP switched or turned meanwhile */
    if (radio_status_on)
        status_words();                 /* what the DSP says meanwhile (radio_words) */
    if (radio_tx_end && !radio_tx_hold)
        radio_tx.until = now;           /* the terminator sent */
    /* BK-IN (upstream's): off once the keyer has been idle for the delay;
     * and if our DSP says nothing (BK-IN switched off meanwhile), after 2 s */
    if (by_key && (radio_tx.key_hold == 0 || !is_cw(radio.mode) ||
                   (radio_tx.key_hold < 0 && now - radio_tx.t0 > 2000u * TICKS_PER_MS)))
        radio_tx.until = now;
    if (by_vox && vox_st == VOX_UNKEY)
        radio_tx.until = now;           /* VOX: quiet for its delay, or VOX OFF (vox_poll) */
    if ((int32_t)(now - radio_tx.until) < 0 && !tx_cut)
        return 1;
    if (radio_tx_hold && !radio_tx_end && !tx_cut) {    /* a digital mode: its terminator first */
        radio_tx_end = 1;
        radio_tx.until = now + TX_TAIL_MAX_MS * TICKS_PER_MS;
        return 1;
    }
    radio_tx_end = 0;
    if (by_key && tx_cut)
        key_refused = 1;                /* BK-IN cut (the time-out timer, Transmit OFF, a latch):
                                           not keyed again till the paddle is let go, as the PTT
                                           (tx_guard_ptt clears the TOT latch: only the mic and
                                           BT PTT feed it) */
    if (by_vox && tx_cut)               /* VOX cut (the time-out timer, Transmit OFF, a latch): OFF, so
                                           it never keys again by itself (tx_guard_ptt clears the TOT
                                           latch at once with no PTT held) */
        vox_off(tx_guard_elapse(0) == TXG_TIME_OUT ? tx_guard_why_text(TXG_TIME_OUT)
                : !tx_guard_enabled() ? tx_guard_why_text(TXG_TX_OFF) : "a safeguard cut it (the log)");
    tx_cut = 0;
    tx_open = 0;
    memcpy(radio_tx.sub_tx, sublink_regs() + 0x20, sizeof radio_tx.sub_tx);
    tx_off();
    radio_tx.on = 0;
    tx_guard_keyed(0);
    if (tx_moved) {                     /* retuned for the transmitter: after it is off, the receiver back (RIT included) */
        tx_moved = 0;
        rx_retune(radio_rx_hz(radio.hz));
    }
    if (tx_cw) {                        /* after the transmit bit is off: CW steady again */
        cmd(CW_KEY_GATE_OFF);
        cw_key_stop();
        tx_cw = 0;
    }
    radio_tx_fold = RADIO_FOLD_NONE;
    radio_tx_swr = -1;
    radio_tx.ms = (now - radio_tx.t0) / TICKS_PER_MS;
    LOGI("TX off after %lu ms: FORL %d max %d, REFL %d max %d, IDL %d max %d (idle %d %d %d)",
         (unsigned long)radio_tx.ms, radio_tx.now[0], radio_tx.max[0], radio_tx.now[1], radio_tx.max[1],
         radio_tx.now[2], radio_tx.max[2], radio_tx.idle[0], radio_tx.idle[1], radio_tx.idle[2]);
    return 0;
}

/* a frequency and a mode together (a band key changes both): the values,
 * then the count, which radio_poll() watches */
void radio_request(uint32_t hz, int mode)
{
    uint32_t irq = pins_irq_off();      /* one step: two tasks' requests never mixed, nor one read half made */

    if (radio_want_filter >= 0) {       /* asked before: for where the radio was, not for where it goes */
        radio_filter_before = radio_want_filter;
        radio_want_filter = -1;
    }
    radio_want_hz = hz;
    radio_want_mode = mode;
    __asm__ volatile("dmb" ::: "memory");
    radio_want_seq++;
    hz_seq = radio_want_seq;
    pins_irq_restore(irq);
}

/* the mode alone: read and asked in one step, so a frequency the radio
 * leaves meanwhile (a receive-only code plug channel's) is not asked again;
 * and with it the filter @f (-1: none), so another task's request between
 * the two does not get it */
int radio_request_mode(int mode, int f)
{
    uint32_t irq = pins_irq_off(), hz = radio_want_hz ? radio_want_hz : radio.hz;
    unsigned from = hz_seq;
    int ok = hz && radio_mode_ok(mode, hz);

    if (ok) {
        radio_request(hz, mode);
        named_seq = radio_want_seq;
        hz_seq = from;                  /* still that one's frequency: not possible there, not asked again */
        if (f >= 0) {
            radio_want_filter = f;      /* radio_poll(): after the mode */
            radio_cp_hand = 1;          /* on a code plug channel: its own until the next pick */
        }
    }
    pins_irq_restore(irq);
    return ok;
}

/* the frequency alone, one step too: a mode asked by name just before that
 * radio_poll() has not taken yet goes with it. Nobody else's (a code plug
 * pick's, on its way), and none once the radio is in it: what was chosen
 * since stays */
int radio_request_hz(uint32_t hz)
{
    uint32_t irq = pins_irq_off();
    int named = radio_want_seq != want_done && named_seq == radio_want_seq;
    int ok = radio_can_tune(hz) && radio_mode_ok(named ? radio_want_mode : radio.mode, hz);

    if (ok) {
        radio_request(hz, named ? radio_want_mode : -1);
        if (named)
            named_seq = radio_want_seq;
    }
    pins_irq_restore(irq);
    return ok;
}

#ifdef SBX_RX800
/* The 800 MHz option's watch, every poll: the receiver above 470 MHz where
 * it may no longer be (the option turned OFF, the LO read unlocked after
 * its lock time: an unlocked VCO can sit anywhere, cellular too) goes
 * back to the last frequency below 470 MHz (radio_band_watch). @done: the
 * last request radio_poll() took */
static void rx800_watch(unsigned done)
{
    uint32_t back, irq;

    if (!radio.rx)
        return;
    back = radio_band_watch(radio.hz, radio_rx_hz(radio.hz));
    if (!back)
        return;
    LOGW("800 MHz RX: %lu Hz no longer allowed (%s): back to %lu Hz", (unsigned long)radio.hz,
         rx800_enabled() ? "LO unlocked" : "option off", (unsigned long)back);
    if (radio_set(back, radio.mode) < 0) {
        radio.rit_on = 0;               /* RIT past the edge: the frequency itself */
        if (radio_set(back, radio.mode) < 0 && radio_set(back, RADIO_FM) < 0)
            radio_set(RADIO_BAND_FALLBACK_HZ, RADIO_FM);
    }
    irq = pins_irq_off();               /* as radio_poll(): a request asked meanwhile is the next, not written over */
    if (radio_want_seq == done) {
        radio_want_hz = radio.hz;       /* what was asked is not possible */
        radio_want_mode = radio.mode;
    }
    pins_irq_restore(irq);
}
#endif

/* XFC (radio_want_xfc), every poll while receiving: held, the receiver
 * where a key-up would transmit (radio_tx_freq for the operator's PTT:
 * dTX, SPLIT; followed as SPLIT's frequency or the offset moves, and put
 * back after a key-up or a retune); let go, back to the receive
 * frequency (RIT included). The display keeps the station shown.
 * Receive only: it keys nothing. */
static void xfc_poll(void)
{
    static int on;
    uint32_t t;

    if (!radio.rx || radio_tx.on)       /* keyed: set_at would move the transmitter */
        return;
    if (radio_want_xfc) {
        if (radio_tx_freq(TXG_SRC_MIC, &t, 0) == TXF_OK && t != hw_hz && set_at(radio.hz, t, radio.mode) == 0)
            on = 1;
    } else if (on) {
        on = 0;
        if (hw_hz != radio_rx_hz(radio.hz))
            radio_set(radio.hz, radio.mode);
    }
}

/* radio_poll()'s: the request @done could not be carried out */
static void request_refused(unsigned done)
{
    uint32_t irq = pins_irq_off();      /* no task's request between the look and the values */

    if (radio_want_seq == done) {
        radio_want_hz = radio.hz;       /* not possible: back to what it is */
        radio_want_mode = radio.mode;
    } else if ((int)(done - hz_seq) >= 0) {
        radio_want_hz = radio.hz;       /* a mode asked meanwhile, for where this one went: for where it is */
    }                                   /* else one asked meanwhile: that one next */
    pins_irq_restore(irq);
}

void radio_poll(void)
{
    static unsigned done;
    int v = radio_want_volume, rf = radio_want_rf_gain, span = radio_want_scope_khz;

    if (radio_hold && !radio_tx.on) {   /* an FPGA on trial: the link is not ours */
        radio_held = 1;
        return;
    }
    radio_held = 0;
    if (tx_poll())
        return;                         /* transmitting: the rest after */

    if (radio_want_seq != done) {
        struct tx_guard_cp_ch c;
        uint32_t hz, req = pins_irq_off();      /* one request's values, all of them */
        int mode;

        done = want_done = radio_want_seq;
        __asm__ volatile("dmb" ::: "memory");
        hz = radio_want_hz;
        mode = radio_want_mode;
        pins_irq_restore(req);
        if (mode < 0) {                 /* none asked: as it is, or leaving a code plug channel the VFO's own */
            mode = tx_guard_cp_back_mode(hz, radio.mode);
            if (!radio_mode_ok(mode, hz))
                mode = radio.mode;
        } else if ((tx_guard_cp_on(&c) && hz == c.hz && mode != c.mode) || tx_guard_cp_named(hz, mode, done)) {
            radio_cp_hand = 1;          /* another mode chosen on the channel */
        }
        if ((hz != radio.hz || mode != radio.mode) && radio_set(hz, mode) < 0)
            request_refused(done);
        tx_guard_cp_tuned(done, radio.mode);    /* a code plug pick carried out, or not (tx_guard.h) */
    }
    if (tx_guard_cp_away() || tx_guard_cp_failed())     /* off the channel, however: the operator's own settings now */
        cp_poll();
#ifdef SBX_RX800
    rx800_watch(done);
#endif
    if (v >= 0 && v != radio.volume)
        radio_volume(v);
    if ((v = radio_want_bt_volume) >= 0 && v != radio.bt_volume)
        radio_bt_volume(v);
    if (dsp_from_sd && radio_mic_gain != mic_sent)
        mic_word();                     /* ours: MIC GAIN while receiving too (loopback) */
    bt_audio_words();
    if (rf >= 0 && rf != radio.rf_gain)
        radio_rf_gain(rf);
    if (radio_want_scope_hi) {          /* FIX edges by hand: the span between */
        uint32_t lo = radio_want_scope_lo, hi = radio_want_scope_hi;

        radio_want_scope_hi = 0;
        if (hi > lo && hi - lo >= 1000) {
            radio.scope_fix = 1;
            radio_scope_span((int)((hi - lo) / 1000));
            radio.scope_lo = lo;
            radio.scope_hi = hi;
            if (radio.rx)
                scope_window(radio_rx_hz(radio.hz));
        }
    }
    if (span > 0) {                     /* once: a span held to the most */
        radio_want_scope_khz = -1;      /* (radio_scope_max_khz) is not asked */
        if (span != radio.scope_khz)    /* for again and again */
            radio_scope_span(span);
    }
    if ((v = radio_want_scope_fix) >= 0) {
        radio_want_scope_fix = -1;
        radio_scope_fix(v);
    }
    if (radio_want_rit_on >= 0 || radio_want_rit != RADIO_RIT_NONE) {
        int on = radio_want_rit_on, hz = radio_want_rit;

        radio_want_rit_on = -1;
        radio_want_rit = RADIO_RIT_NONE;
        radio_rit(on, hz != RADIO_RIT_NONE ? hz : radio.rit);
    }
    xfc_poll();
    /* SSB RX HPF / LPF, PBT or the shape changed: the passband again */
    if (radio_want_passband) {
        int mode = radio.mode, f = filter_of(mode);

        radio_want_passband = 0;
        if (radio.rx && (radio_pbt_ok(mode) || mode == RADIO_AM || mode == RADIO_LSB ||
                         mode == RADIO_USB) && f >= 0) {
            cmd(0x01845E51);            /* muted while the DSP changes, as radio_filter() */
            filter_words(mode, f);
            cmd(audio_word(radio.squelch_open));
        }
    }
    /* filter, AGC, P.AMP, NB/NR/notch: taken once, then -1 again */
    filter_take(done);
    if ((v = radio_want_agc) >= 0) {
        radio_want_agc = -1;
        radio_agc(v);
    }
    if ((v = radio_want_preamp) >= 0) {
        radio_want_preamp = -1;
        radio_preamp(v);
    }
    if (radio_want_nb >= 0 || radio_want_nr >= 0 || radio_want_notch >= 0) {
        int nb = radio_want_nb, nr = radio_want_nr, notch = radio_want_notch;

        radio_want_nb = radio_want_nr = radio_want_notch = -1;
        radio_funcs(nb, nr, notch);
    }
    if ((v = radio_link_wide != 0) != link_wide_sent && dsp_from_sd) {     /* ours: the digital modes' channel (src/dsp/armlink.h) */
        link_wide_sent = v;
        cmd(0x5A000000u | (uint32_t)v);
    }
    if ((v = radio_want_fcal) >= 0) {   /* ours: the calibration's IQ (src/dsp/fcal.c) */
        radio_want_fcal = -1;
        cmd(0x72000000u | (uint32_t)(v & 1));
    }
    if ((v = radio_want_audio) >= 0) {  /* ours: the web page's audio, 48 kHz / 3 */
        radio_want_audio = -1;
        cmd(0x7F000000u | (v ? 3u : 0u));
    }
    if (!radio.rx || radio_tx.on) {
        rx_look.known = 0;              /* the readings dated anew when it receives again */
        chan_own_step(&own_tx, 1, 0, -1);
    }
    if (radio.rx && radio_status_on) {
        look_turn();
        status_words();
        squelch();
        look_read();
    }
    cp_poll();                          /* last: the filter asked with a change is set */
}
