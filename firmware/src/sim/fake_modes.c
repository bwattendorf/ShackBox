/* The screen simulator's decoders (docs/SIMULATOR.md): shackbox-modes'
 * functions (include/open705_*.h), with canned answers. The app's tasks
 * run as on the radio (sim_rtos.c) and call these, so the pages show
 * what they would: FT8 / FT4 decodes each slot (JT65's minutes: FT8's
 * first stations), WSPR spots and MarsChat
 * messages, APRS stations around the GPS's position, CW, RTTY and NAVTEX
 * text, ACARS messages, POCSAG pages, AIS ships and dPMR calls (made up), and the mode detector the answer a script sets (sim_detect: the
 * script's "detect" line; it does not look at the audio), Olivia a made-up
 * line every few seconds while it holds the work area. Hellschreiber,
 * SSTV and transmitting give nothing.
 *
 * To change what is heard: the tables below (FT8_HEARD, WSPR_HEARD,
 * APRS_HEARD, CW_TEXT, RTTY_TEXT, NAVTEX_HEARD, ACARS_HEARD, POCSAG_HEARD, AIS_HEARD). The receive audio (sim_audio_sample)
 * is noise with the FT8 stations' tones in it, for the waterfalls. */
#include <math.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "FreeRTOS.h"
#include "gps.h"
#include "radio.h"
#include "shackbox_acars.h"
#include "shackbox_ais.h"
#include "shackbox_bpsk1200.h"
#include "shackbox_dpmr.h"
#include "shackbox_aprs.h"
#include "shackbox_g3ruh.h"
#include "shackbox_pktmon.h"
#include "shackbox_ardop.h"
#include "ardop.h"
#include "shackbox_pocsag.h"
#include "shackbox_traffic.h"
#include "shackbox_wwv.h"
#include "shackbox_aprsfreq.h"
#include "shackbox_audio.h"
#include "shackbox_cw.h"
#include "shackbox_detect.h"
#include "shackbox_ft4.h"
#include "shackbox_ft8.h"
#include "shackbox_ft8q.h"
#include "shackbox_jt65.h"
#include "shackbox_wspr.h"
#include "shackbox_psk.h"
#include "shackbox_fmhell.h"
#include "shackbox_hell.h"
#include "shackbox_hellt.h"
#include "shackbox_marschat.h"
#include "shackbox_navtex.h"
#include "shackbox_selcal.h"
#include "shackbox_dsc.h"
#include "shackbox_olivia.h"
#include "shackbox_radar.h"
#include "shackbox_rtty.h"
#include "shackbox_rxmode.h"
#include "shackbox_sstv.h"
#include "shackbox_track.h"
#include "shackbox_wsprrx.h"
#include "shackbox_voicemem.h"
#include "shackbox_dstar.h"
#include "shackbox_kmem.h"
#include "shackbox_cwassist.h"
#include "shackbox_pskreport.h"
#include "lookup_net.h"
#include "remote.h"
#include "call_rx.h"
#include "stn_text.h"
#include "shackbox_heard.h"
#include "shackbox_macro.h"
#include "shackbox_webptt.h"
#include "dig_rx.h"
#include "psk_gen.h"
#include "sim.h"

/* ---------------------------------------------- the decoders' work area */

static int rxmode;
/* the mode detector (below): the answer each six seconds of audio gives
 * while it holds the work area, as the script's "detect CODE HZ [SHIFT]"
 * set it (-1 none); what it has counted and said */
static struct { int code, hz, shift; } det_fake = { -1, 0, 0 };
static struct { int have, code, hz, shift; uint32_t n; } det;

int sbx_rxmode_claim(int mode)
{
    if (mode < SBX_RXMODE_FT8 || mode > SBX_RXMODE_OLIVIA)
        return SBX_RXMODE_BAD;
    if (rxmode && rxmode != mode)
        return SBX_RXMODE_BUSY;
    if (mode == SBX_RXMODE_DETECT && rxmode != mode)
        det.n = 0;                      /* a claim: the six seconds from empty */
    rxmode = mode;
    return 0;
}

int sbx_rxmode_release(int mode)
{
    if (mode < SBX_RXMODE_FT8 || mode > SBX_RXMODE_OLIVIA)
        return SBX_RXMODE_BAD;
    if (rxmode != mode)
        return SBX_RXMODE_BUSY;
    rxmode = SBX_RXMODE_NONE;
    return 0;
}

int sbx_rxmode_owner(void)
{
    return rxmode;
}

/* ------------------------------------------------------- the mode detector */

void sim_detect(int code, int hz, int shift)
{
    det_fake.code = code;
    det_fake.hz = hz;
    det_fake.shift = shift;
}

int sbx_detect_push(const int16_t *x, int n)
{
    if (!x || n <= 0 || rxmode != SBX_RXMODE_DETECT)
        return 0;
    det.n += (uint32_t)n;
    if (det.n < 72000)
        return 0;
    det.n -= 72000;
    det.have = det_fake.code >= 0;
    det.code = det_fake.code;
    det.hz = det_fake.hz;
    det.shift = det_fake.shift;
    return 1;
}

void sbx_detect_reset(void)
{
    det.n = 0;
    det.have = 0;
}

int sbx_detect_result(int *confidence, int *freq_hz, int *shift_hz)
{
    if (!det.have)
        return -1;
    if (confidence)
        *confidence = 70;
    if (freq_hz)
        *freq_hz = det.hz;
    if (shift_hz)
        *shift_hz = det.shift;
    return det.code;
}

/* ------------------------------------------------------------ FT8, FT4 */

/* what is heard: two sets, for even and odd slots */
static const struct { const char *text; int16_t snr; uint16_t hz; } ft8_heard[2][8] = {
    { { "CQ DL1ABC JO62", -8, 612 }, { "CQ JA1XYZ PM95", -17, 1240 },
      { "K1ABC W9XYZ EN52", -12, 1480 }, { "CQ PY2ABC GG66", -14, 1875 },
      { "CQ VK3XYZ QF22", -20, 2210 }, { "G4ABC EA7XYZ R-11", -6, 940 },
      { "CQ ZS6ABC KG33", -15, 2530 }, { "W1AW K7XYZ DN31", 2, 1710 } },
    { { "DL1ABC K1ABC FN42", -10, 612 }, { "CQ LU1XYZ GF05", -16, 1390 },
      { "CQ VE3ABC FN03", -4, 1015 }, { "W9XYZ K1ABC R-09", -11, 1480 },
      { "CQ OH2XYZ KP20", -13, 2010 }, { "CQ ZL2ABC RF70", -21, 2350 },
      { "EA7XYZ G4ABC RR73", -7, 940 }, { "CQ 5B4XYZ KM64", -18, 760 } },
};
#define FT8_N (int)(sizeof ft8_heard[0] / sizeof ft8_heard[0][0])

static uint32_t ft8_slots;              /* slots started, the set by it */
/* The made-up band: on FT8's dials other than 20 m fewer
 * of the canned decodes, a different few on each band, so the SCOUT page and
 * its map show bands that differ. 20 m (the tour's) hears them all. */
static int ft8_cut = FT8_N, ft8_rot;

static void ft8_band(void)
{
    static const struct { uint32_t hz; uint8_t n; } heard[] = {
        { 1840000, 1 }, { 3573000, 3 }, { 7074000, 6 }, { 10136000, 4 }, { 18100000, 5 },
        { 21074000, 7 }, { 24915000, 2 }, { 28074000, 4 }, { 50313000, 1 }, { 144174000, 0 },
    };

    ft8_cut = FT8_N;
    ft8_rot = 0;
    for (int i = 0; i < (int)(sizeof heard / sizeof heard[0]); i++)
        if (radio.hz == heard[i].hz) {
            ft8_cut = heard[i].n;
            ft8_rot = i + 1;
        }
}

static int ft8_spot_of(int i, struct sbx_ft8_spot *out)
{
    int set = ft8_slots & 1;

    if (i < 0 || i >= ft8_cut)
        return -1;
    i = (i + ft8_rot) % FT8_N;
    format(out->text, sizeof out->text, "%s", ft8_heard[set][i].text);
    out->pad = 0;
    out->snr_db = ft8_heard[set][i].snr;
    out->freq_dhz = ft8_heard[set][i].hz * 10;
    out->dt_ds = (int16_t)(i % 3 - 1);
    return 0;
}

int sbx_ft8_start(void)
{
    if (rxmode != SBX_RXMODE_FT8)
        return -1;
    ft8_slots++;
    ft8_band();
    return 0;
}

void sbx_ft8_push(const int16_t *samples, uint32_t n)
{
}

int sbx_ft8_finish(void)
{
    return rxmode == SBX_RXMODE_FT8 ? ft8_cut : -1;
}

int sbx_ft8_finish_while(int (*go_on)(int n))
{
    int n = sbx_ft8_finish();

    for (int i = 1; i <= n; i++)
        go_on(i);
    return n;
}

int sbx_ft8_finish_fast(void)
{
    return rxmode == SBX_RXMODE_FT8 ? ft8_cut * 2 / 3 : -1;
}

int sbx_ft8_spot(int i, struct sbx_ft8_spot *out)
{
    return ft8_spot_of(i, out);
}

int sbx_ft4_start(void)
{
    if (rxmode != SBX_RXMODE_FT4)
        return -1;
    ft8_slots++;
    ft8_band();                         /* FT4's dials: all of them, as before */
    return 0;
}

void sbx_ft4_push(const int16_t *samples, uint32_t n)
{
}

int sbx_ft4_finish(void)
{
    return rxmode == SBX_RXMODE_FT4 ? FT8_N / 2 : -1;
}

int sbx_ft4_finish_while(int (*go_on)(int n))
{
    int n = sbx_ft4_finish();

    for (int i = 1; i <= n; i++)
        go_on(i);
    return n;
}

int sbx_ft4_finish_fast(void)
{
    return sbx_ft4_finish();
}

int sbx_ft4_spot(int i, struct sbx_ft8_spot *out)
{
    return i < FT8_N / 2 ? ft8_spot_of(i, out) : -1;
}

/* JT65 (the FT8 page's third mode): FT8's first stations each minute */
int sbx_jt65_start(int submode, int fmin_hz, int fmax_hz)
{
    if (rxmode != SBX_RXMODE_JT65)
        return -1;
    ft8_slots++;
    ft8_band();
    return 0;
}

void sbx_jt65_push(const int16_t *samples, uint32_t n)
{
}

int sbx_jt65_finish(void)
{
    return rxmode == SBX_RXMODE_JT65 ? FT8_N / 3 : -1;
}

int sbx_jt65_decode(int i, struct sbx_jt65_decode *out)
{
    struct sbx_ft8_spot sp;

    if (i >= FT8_N / 3 || ft8_spot_of(i, &sp))
        return -1;
    memset(out, 0, sizeof *out);
    memcpy(out->text, sp.text, sizeof out->text - 1);
    out->freq_dhz = sp.freq_dhz;
    out->snr_db = sp.snr_db < -1 ? sp.snr_db : -1;
    return 0;
}

/* Olivia: a made-up line, a character each 64 pushes (about a third of
   a second at 12 kHz), while it holds the work area */
static const char olivia_heard[] = "CQ CQ DE K1ABC K1ABC FN42 PSE K\n";
static uint32_t olivia_pushes, olivia_read;

int sbx_olivia_rx_init(int tones, int bandwidth_hz, int centre_hz)
{
    if (rxmode != SBX_RXMODE_OLIVIA)
        return -1;
    olivia_pushes = olivia_read = 0;
    return 0;
}

void sbx_olivia_rx_push(const int16_t *x, int n)
{
    if (rxmode == SBX_RXMODE_OLIVIA)
        olivia_pushes++;
}

int sbx_olivia_rx_read(char *out, int cap)
{
    int n = 0;

    if (rxmode != SBX_RXMODE_OLIVIA)
        return 0;
    while (n < cap && olivia_read < olivia_pushes / 64) {
        out[n++] = olivia_heard[olivia_read % (sizeof olivia_heard - 1)];
        olivia_read++;
    }
    return n;
}

int sbx_olivia_rx_locked(void)
{
    return rxmode == SBX_RXMODE_OLIVIA && olivia_pushes > 64;
}

int sbx_olivia_rx_quality(void)
{
    return sbx_olivia_rx_locked() ? 72 : 33;
}

int sbx_olivia_rx_offset_dhz(void)
{
    return 0;
}

/* transmitting: never (the simulator has no transmitter) */
int sbx_olivia_tx_config(int tones, int bandwidth_hz, int rate_hz, int centre_hz, int level)
{
    return -1;
}

int sbx_olivia_tx_send(const char *text)
{
    return -1;
}

void sbx_olivia_tx_start(void)
{
}

void sbx_olivia_tx_finish(void)
{
}

void sbx_olivia_tx_stop(void)
{
}

int sbx_olivia_tx_freq(int16_t *out, int n)
{
    return 0;
}

int sbx_jt65_check(const char *text, char *out, int cap)
{
    snprintf(out, (size_t)cap, "%s", text);
    return 1;
}

int sbx_jt65_tx_start(const char *text, int submode, int offset_hz)
{
    return -1;
}

int sbx_jt65_tx_next(int16_t *out, int n)
{
    return 0;
}

void sbx_jt65_tx_abort(void)
{
}

/* transmitting: never (the simulator has no transmitter) */
int sbx_ft8_encode(const char *text, uint8_t *symbols79)
{
    return text && text[0] ? 0 : -1;     /* ft8_tx.c checks a message with it */
}

int sbx_ft8_set_message(const char *text)
{
    return 0;
}

void sbx_ft8_set_offset_hz(int hz)
{
}

int sbx_ft8_tx_pending(void)
{
    return 0;
}

void sbx_ft8_tx_start(void)
{
}

int sbx_ft8_tx_sample(int16_t mic, int16_t *out3)
{
    return 0;
}

void sbx_ft8_tx_stop(void)
{
}

/* PSK transmit (psk_tx.c): nothing to send in the simulator */
int sbx_psk_tx_config(int mode, int rate_hz, int freq_hz, int level)
{
    return 0;
}

int sbx_psk_tx_send(const char *text)
{
    return (int)strlen(text);
}

void sbx_psk_tx_start(void)
{
}

void sbx_psk_tx_finish(void)
{
}

void sbx_psk_tx_stop(void)
{
}

int sbx_psk_tx_audio(int16_t *out, int n)
{
    return 0;
}

/* SSTV send (sstv_tx.c): nothing to send in the simulator; the sizes as
   the library's (Robot 240 lines, PD90 and the rest 256, 320 wide) */
uint32_t sbx_sstv_width(int mode)
{
    return mode >= 1 && mode <= 10 ? (mode == 9 || mode == 10 ? 640 : 320) : 0;
}

uint32_t sbx_sstv_height(int mode)
{
    return mode == 6 || mode == 7 ? 240 : mode == 9 || mode == 10 ? 496 : mode >= 1 && mode <= 10 ? 256 : 0;
}

int sbx_sstv_tx_start(int mode, uint32_t rate, void (*picture)(int y, uint8_t *rgb))
{
    return 0;                           /* nothing: the mode's start sees it refused, nothing sent */
}

uint32_t sbx_sstv_tx_read_freq(int16_t *out, uint32_t n)
{
    return 0;
}

/* FT4 transmit (ft8_tx.c, the FT8 page in FT4): nothing to send in the
   simulator */
int sbx_ft4_set_message(const char *text)
{
    return text && text[0] ? 0 : -1;
}

void sbx_ft4_set_offset_hz(int hz)
{
}

void sbx_ft4_tx_start(void)
{
}

int sbx_ft4_tx_sample(int16_t mic, int16_t out[3])
{
    out[0] = out[1] = out[2] = 0;
    return 0;
}

void sbx_ft4_tx_stop(void)
{
}

/* WSPR transmit (wspr_tx.c): nothing to send in the simulator */
int sbx_wspr_set_message(const char *call, const char *grid, int dbm)
{
    return call && call[0] && grid && grid[0] && dbm >= 0 ? 0 : -1;
}

void sbx_wspr_set_offset_hz(int hz)
{
}

void sbx_wspr_tx_start(void)
{
}

int sbx_wspr_tx_sample(int16_t mic, int16_t out[3])
{
    out[0] = out[1] = out[2] = 0;
    return 0;
}

void sbx_wspr_tx_stop(void)
{
}

/* the contact's sequencer: idle */
static int q_state;

int sbx_ft8q_init(const char *call, const char *grid4)
{
    return 0;
}

void sbx_ft8q_call_cq(void)
{
    q_state = 1;
}

void sbx_ft8q_answer(const char *call, int snr_db)
{
    q_state = 2;
}

void sbx_ft8q_abort(void)
{
    q_state = 0;
}

int sbx_ft8q_hear(const char *text, int snr_db)
{
    return 0;
}

int sbx_ft8q_next_tx(uint8_t *out, uint32_t cap)
{
    return 0;
}

int sbx_ft8q_state(void)
{
    return q_state;
}

/* a finished contact the simulator can serve so the FT8 LOG path (ft8_ui.c)
 * can be driven: a made-up K1ABC / FN31, reports -06 / +02. The console
 * "ft8done" sets it (sim_main.c). */
static int q_done;

void fake_ft8q_done(void)               /* the console's trigger */
{
    q_done = 1;
    q_state = 6;
}

int sbx_ft8q_done_waiting(void)
{
    return q_done;
}

int sbx_ft8q_log_done(uint32_t date, uint32_t time, uint32_t freq_hz)
{
    (void)date;
    (void)time;
    (void)freq_hz;
    if (!q_done)
        return 1;
    q_done = 0;
    return 0;
}

int sbx_ft8q_result(char *call, uint32_t call_cap, char *grid, uint32_t grid_cap,
                    char *sent, char *rcvd)
{
    if (!q_done)
        return 0;
    snprintf(call, call_cap, "%s", "K1ABC");
    snprintf(grid, grid_cap, "%s", "FN31");
    snprintf(sent, 8, "%s", "-06");
    snprintf(rcvd, 8, "%s", "+02");
    return 1;
}

void sbx_ft8q_done_drop(void)
{
    q_done = 0;
}

/* ---------------------------------------------------------------- WSPR */

static const struct sbx_wsprrx_spot wspr_heard[] = {
    { "K1ABC", "FN42", 37, 0, 14970, 1, -18 },
    { "G4XYZ", "IO91", 23, 0, 15210, 3, -24 },
    { "VK2ABC", "QF56", 30, 0, 14530, -2, -27 },
    { "W6XYZ", "CM87", 33, 0, 15460, 0, -21 },
};

int sbx_wsprrx_start(void)
{
    return rxmode == SBX_RXMODE_WSPR ? 0 : -1;
}

void sbx_wsprrx_push(const int16_t *samples, uint32_t n)
{
}

int sbx_wsprrx_finish(void)
{
    return rxmode == SBX_RXMODE_WSPR ? (int)(sizeof wspr_heard / sizeof wspr_heard[0]) : -1;
}

int sbx_wsprrx_spot(int i, struct sbx_wsprrx_spot *out)
{
    if (i < 0 || i >= (int)(sizeof wspr_heard / sizeof wspr_heard[0]))
        return -1;
    *out = wspr_heard[i];
    return 0;
}

/* ------------------------------------------------------------- MarsChat */

/* the messages shown once a slot has been decoded (the newest first):
 * station, slots back from that slot, Hz * 10, SNR, frames, lost, flags,
 * what, text. Two sides of a chat on 1500 Hz (#1 even slots, #2 odd) and
 * a beacon (#3). */
static const struct {
    uint8_t station, back;
    int32_t freq_dhz;
    int16_t snr_db;
    uint8_t frames, lost, flags, what;
    const char *text;
} mc_heard[] = {
    { 1, 0, 14988, -23, 4, 0, 0, SBX_MARSCHAT_TEXT, "WX HERE IS SUNNY AND COLD" },
    { 2, 1, 15006, -26, 3, 0, SBX_MARSCHAT_DONE, SBX_MARSCHAT_TEXT, "GOOD COPY {P5} 73" },
    { 3, 2, 15412, -19, 1, 0, SBX_MARSCHAT_DONE, SBX_MARSCHAT_CONTROL, "PING 4242" },
    { 1, 4, 14990, -24, 5, 1, SBX_MARSCHAT_DONE, SBX_MARSCHAT_TEXT, "QTH IS NEAR LON_____ IN THE UK" },
    { 2, 7, 15004, -27, 2, 0, SBX_MARSCHAT_DONE, SBX_MARSCHAT_TEXT, "HELLO FROM MARS" },
    { 3, 8, 15410, -18, 3, 0, SBX_MARSCHAT_DONE, SBX_MARSCHAT_TEXT, "BEACON TEST 1 2 3" },
};
#define MC_N (int)(sizeof mc_heard / sizeof mc_heard[0])
static uint32_t mc_slot_s, mc_slots;

int sbx_wsprrx_mc_count(void)
{
    return 0;
}

int sbx_wsprrx_mc_frame(int i, struct sbx_wsprrx_frame *out)
{
    return -1;
}

void sbx_marschat_show_cyrillic(int on)
{
}

int sbx_marschat_heard(const uint8_t *bits, int32_t freq_dhz, int16_t snr_db, int16_t dt_ds, uint32_t slot_s)
{
    return 0;
}

void sbx_marschat_slot_end(uint32_t slot_s)
{
    mc_slot_s = slot_s;
    mc_slots++;
}

uint32_t sbx_marschat_changes(void)
{
    return mc_slots;
}

int sbx_marschat_msg(int i, struct sbx_marschat_msg *out)
{
    if (!mc_slots || i < 0 || i >= MC_N)
        return -1;
    memset(out, 0, sizeof *out);
    out->id = (uint32_t)(MC_N - i);
    out->station = mc_heard[i].station;
    out->last_s = (mc_slot_s + 86400u - 120u * mc_heard[i].back) % 86400u;
    out->first_s = out->last_s;
    out->freq_dhz = mc_heard[i].freq_dhz;
    out->snr_db = mc_heard[i].snr_db;
    out->frames = mc_heard[i].frames;
    out->lost = mc_heard[i].lost;
    out->flags = mc_heard[i].flags;
    out->what = mc_heard[i].what;
    snprintf(out->text, sizeof out->text, "%s", mc_heard[i].text);
    return 0;
}

int sbx_marschat_station(int i, struct sbx_marschat_station *out)
{
    static const uint8_t halves[3] = { 1, 2, 3 };

    if (!mc_slots || i < 0 || i >= 3)
        return -1;
    memset(out, 0, sizeof *out);
    out->label = (uint8_t)(i + 1);
    out->halves = halves[i];
    out->flags = SBX_MARSCHAT_ACTIVE | (i < 2 ? SBX_MARSCHAT_CHAT | SBX_MARSCHAT_REPORT : 0);
    out->freq_dhz = i == 2 ? 15410 : 14990 + 16 * i;
    out->rep_snr_db = (int8_t)(i ? -24 : -26);
    return 0;
}

/* ---------------------------------------------------------------- APRS */

/* the stations around the GPS's position: north and east of it, metres */
static const struct { const char *name; int32_t north_m, east_m; char table, code; const char *comment; } aprs_heard[] = {
    { "K1ABC-9", 2400, -1800, '/', '>', "mobile, 146.520 simplex" },
    { "W1AW", -3100, 5200, '/', '-', "ARRL HQ station" },
    { "N1XYZ-7", 900, 700, '/', '[', "walking" },
    { "WX1ABC", -7800, -6400, '/', '_', "weather: 3C 1012 hPa" },
    { "K1XYZ-10", 12500, 3300, '/', '&', "iGate" },
    { "N1ABC-1", -16000, -11000, '/', '#', "digipeater WIDE2-1" },
};
#define APRS_N (int)(sizeof aprs_heard / sizeof aprs_heard[0])

static sbx_aprs_frame_cb aprs_cb;
static int aprs_on, aprs_n;             /* heard so far: the first aprs_n */
static uint32_t aprs_next, aprs_frames, aprs_when[APRS_N], aprs_packets[APRS_N];

void sbx_aprs_rx_start(void)
{
    aprs_on = 1;
    if (!aprs_next)
        aprs_next = sim_ms + 2000;
}

void sbx_aprs_rx_samples(const int16_t *x, int n)
{
    char t[120];
    int i;

    if (!aprs_on || (int32_t)(sim_ms - aprs_next) < 0)
        return;
    aprs_next = sim_ms + 6000;          /* a frame every 6 s */
    i = (int)(aprs_frames % APRS_N);
    if (aprs_n <= i)
        aprs_n = i + 1;
    aprs_frames++;
    aprs_packets[i]++;
    aprs_when[i] = sim_ms / 1000;
    format(t, sizeof t, "%s>APRS,WIDE1-1:!%s", aprs_heard[i].name, aprs_heard[i].comment);
    if (aprs_cb)
        aprs_cb(t, (int)lib_strlen(t));
}

void sbx_aprs_on_frame(sbx_aprs_frame_cb cb)
{
    aprs_cb = cb;
}

/* the APRS frequency reader (shackbox_aprsfreq.h): none found (the
 * simulator's frames carry no frequency) */
int sbx_aprs_freq(const char *dst, const uint8_t *info, int n, struct sbx_aprs_freq *out)
{
    (void)dst, (void)info, (void)n, (void)out;
    return 0;
}

uint32_t sbx_aprs_seconds(void)
{
    return sim_ms / 1000;
}

uint32_t sbx_aprs_frames_ok(void)
{
    return aprs_frames;
}

/* the D-STAR callers put beside them (aprs_rx_dstar) */
static struct { char name[10]; int32_t lat, lon; char table, code; uint32_t when; } aprs_put[8];
static int aprs_put_n;

int sbx_aprs_station_place(const char *name, int32_t lat_udeg, int32_t lon_udeg, char table, char code, uint32_t age_s)
{
    int i = 0;

    while (i < aprs_put_n && lib_strcmp(aprs_put[i].name, name))
        i++;
    if (i == (int)(sizeof aprs_put / sizeof aprs_put[0]))
        return -1;
    if (i == aprs_put_n)
        aprs_put_n++;
    format(aprs_put[i].name, sizeof aprs_put[i].name, "%s", name);
    aprs_put[i].lat = lat_udeg, aprs_put[i].lon = lon_udeg;
    aprs_put[i].table = table, aprs_put[i].code = code;
    aprs_put[i].when = sim_ms / 1000 > age_s ? sim_ms / 1000 - age_s : 0;
    return 0;
}

int sbx_aprs_station_count(void)
{
    return aprs_n + aprs_put_n;
}

#define M_PER_DEG 111320.0

int sbx_aprs_station_get(int i, sbx_aprs_station *out)
{
    double lat = gps.lat_e6 / 1e6;

    if (i < 0 || i >= aprs_n + aprs_put_n)
        return -1;
    *out = (sbx_aprs_station){ 0 };
    if (i >= aprs_n) {
        i -= aprs_n;
        format(out->name, sizeof out->name, "%s", aprs_put[i].name);
        out->lat = aprs_put[i].lat / 1e6, out->lon = aprs_put[i].lon / 1e6;
        out->symbol_table = aprs_put[i].table, out->symbol_code = aprs_put[i].code;
        out->course = -1, out->speed_knots = -1, out->altitude_ft = NAN;
        out->heard = aprs_put[i].when, out->packets = 1;
        return 0;
    }
    format(out->name, sizeof out->name, "%s", aprs_heard[i].name);
    out->lat = lat + aprs_heard[i].north_m / M_PER_DEG;
    out->lon = gps.lon_e6 / 1e6 + aprs_heard[i].east_m / (M_PER_DEG * cos(lat * M_PI / 180));
    out->symbol_table = aprs_heard[i].table;
    out->symbol_code = aprs_heard[i].code;
    out->course = aprs_heard[i].code == '>' ? 45 : -1;
    out->speed_knots = aprs_heard[i].code == '>' ? 28 : -1;
    out->altitude_ft = NAN;
    out->heard = aprs_when[i];
    out->packets = aprs_packets[i];
    return 0;
}

int sbx_aprs_station_comment(int i, char *out, uint32_t cap)
{
    if (i < 0 || i >= aprs_n || !cap)
        return 0;
    return format(out, (int)cap, "%s", aprs_heard[i].comment);
}

/* the radar: a flat map about our position */
static struct { int32_t lat, lon; uint32_t m_px; uint16_t w, h; uint32_t fade, expire; int set; } radar;

int sbx_radar_set(int32_t own_lat_e6, int32_t own_lon_e6, uint32_t m_per_px,
                   uint16_t width, uint16_t height, uint32_t fade_after_s, uint32_t expire_s)
{
    if (!m_per_px || !width || !height)
        return -1;
    radar.lat = own_lat_e6, radar.lon = own_lon_e6, radar.m_px = m_per_px;
    radar.w = width, radar.h = height, radar.fade = fade_after_s, radar.expire = expire_s;
    radar.set = 1;
    return 0;
}

int sbx_radar_items(uint32_t now, uint16_t min_dist, struct sbx_radar_item *out, uint32_t cap)
{
    uint32_t k = 0;

    for (int i = 0; i < sbx_aprs_station_count() && k < cap && radar.set; i++) {
        sbx_aprs_station s;
        double north, east, d;
        uint32_t age;

        if (sbx_aprs_station_get(i, &s))
            continue;
        age = now - s.heard;
        if (age > radar.expire)
            continue;
        north = (s.lat - radar.lat / 1e6) * M_PER_DEG;
        east = (s.lon - radar.lon / 1e6) * M_PER_DEG * cos(radar.lat / 1e6 * M_PI / 180);
        d = sqrt(north * north + east * east);
        out[k] = (struct sbx_radar_item){ 0 };
        out[k].station = (uint16_t)i;
        out[k].x = (int16_t)(radar.w / 2 + east / radar.m_px);
        out[k].y = (int16_t)(radar.h / 2 - north / radar.m_px);
        out[k].bearing_deg = (uint16_t)((int)(atan2(east, north) * 180 / M_PI + 360) % 360);
        out[k].dist_m = (uint32_t)d;
        out[k].age_s = age;
        out[k].course_deg = s.course > 0 ? (uint16_t)s.course : 0;
        out[k].speed_dkn = s.speed_knots > 0 ? (uint16_t)(s.speed_knots * 10) : 0;
        out[k].fade = age > radar.fade ? 128 : 255;
        out[k].symbol_table = (uint8_t)s.symbol_table;
        out[k].symbol_code = (uint8_t)s.symbol_code;
        out[k].moving = s.speed_knots > 0;
        out[k].draw = 1;
        k++;
    }
    (void)min_dist;
    return (int)k;
}

int sbx_radar_rings(uint16_t min_gap_px, struct sbx_radar_ring *out, uint32_t cap)
{
    static const uint32_t steps[] = { 100, 200, 500, 1000, 2000, 5000, 10000, 20000, 50000, 100000,
                                      200000, 500000, 1000000 };
    uint32_t k = 0, step = 0, half;

    if (!radar.set)
        return 0;
    for (unsigned i = 0; i < sizeof steps / sizeof steps[0] && !step; i++)
        if (steps[i] / radar.m_px >= min_gap_px)
            step = steps[i];
    if (!step)
        return 0;
    half = (radar.w > radar.h ? radar.w : radar.h) / 2u;
    for (uint32_t m = step; k < cap && m / radar.m_px <= half; m += step, k++)
        out[k] = (struct sbx_radar_ring){ m, (uint16_t)(m / radar.m_px), 0 };
    return (int)k;
}

int sbx_radar_format_distance(uint32_t metres, char *out, uint32_t cap)
{
    if (!cap)
        return 0;
    if (metres < 1000)
        return format(out, (int)cap, "%u m", (unsigned)metres);
    if (metres < 10000)
        return format(out, (int)cap, "%u.%u km", (unsigned)(metres / 1000), (unsigned)(metres / 100 % 10));
    return format(out, (int)cap, "%u km", (unsigned)((metres + 500) / 1000));
}

/* ------------------------------------------------------------ CW, RTTY */

static char cw_text[200] = "CQ CQ CQ DE K1ABC K1ABC K1ABC PSE K   ";
static int cw_once;                     /* script "cwtext": heard once, at once */
static const char rtty_text[] = "CQ CQ CQ DE W9XYZ W9XYZ W9XYZ PSE K\r\n";

static sbx_cw_text_cb cw_cb;
static uint32_t cw_next, rtty_next;
static unsigned cw_at, rtty_at;

void sbx_cw_rx_start(int sample_rate, int pitch_hz)
{
    cw_at = 0;
    cw_next = sim_ms + 1000;
}

void sbx_cw_on_text(sbx_cw_text_cb cb)
{
    cw_cb = cb;
}

void sbx_cw_rx_samples(const short *x, int n)
{
    char t[2] = { 0, 0 };

    if (!cw_cb || (int32_t)(sim_ms - cw_next) < 0)
        return;
    if (cw_once && !cw_text[cw_at])
        return;
    cw_next = sim_ms + (cw_once ? 20 : 400);    /* about 18 wpm */
    t[0] = cw_text[cw_at++ % strlen(cw_text)];
    cw_cb(t);
}

/* the CW decoder hears @text next (once), the words a space apart */
void fake_cw_text(const char *text)
{
    snprintf(cw_text, sizeof cw_text, "%s ", text);
    cw_once = 1;
    cw_at = 0;
    cw_next = sim_ms;
}

int sbx_cw_rx_wpm(void)
{
    return 18;
}

int sbx_rtty_rx_init(int rate_hz, int baud_code, int mark_hz, int shift_hz, int reverse)
{
    rtty_at = 0;
    rtty_next = sim_ms + 1000;
    return 0;
}

void sbx_rtty_rx_set_usos(int on)
{
}

void sbx_rtty_rx_push(const int16_t *x, int n)
{
}

int sbx_rtty_rx_read(char *out, int cap)
{
    if (cap < 1 || (int32_t)(sim_ms - rtty_next) < 0)
        return 0;
    rtty_next = sim_ms + 165;           /* 45.45 baud: about 6 characters a second */
    out[0] = rtty_text[rtty_at++ % (sizeof rtty_text - 1)];
    return 1;
}

int sbx_rtty_rx_signal(void)
{
    return 1;
}

/* ------------------------------------------------------------ NAVTEX */

/* made-up messages, as a station would send them (ITU-R M.540-2's
 * format): each NNNN ends one, handed over as a finished message; the
 * second OA01 is a repeat. Text runs at 50 characters a second (a real
 * station: about 7), so that a screenshot comes soon. */
static const char *const NAVTEX_HEARD[] = {
    "ZCZC OA01\nSAMPLE COAST RADIO\nNAV WARNING 001\nAREA DELTA. BUOY 4 UNLIT.\nNNNN\n",
    "ZCZC OE12\nSAMPLE COAST RADIO\nWEATHER FORECAST FOR AREA DELTA\nWIND SW 4 TO 5, VEERING W 6 LATER.\n"
    "SEA MODERATE. RAIN THEN SHOWERS.\nVISIBILITY GOOD, OCCASIONALLY P*OR.\nNNNN\n",
    "ZCZC OA01\nSAMPLE COAST RADIO\nNAV WARNING 001\nAREA DELTA. BUOY 4 UNLIT.\nNNNN\n",
    "ZCZC SD03\nSAMPLE RESCUE CENTRE\nSEARCH AND RESCUE: VESSELS IN AREA DELTA\nKEEP A SHARP LOOKOUT.\nNNNN\n",
    "ZCZC OB07\nSAMPLE COAST RADIO\nGALE WARNING AREA ECHO\nSW 8 EXPECTED SOON.\nNNNN\n",
};
#define NAVTEX_N ((int)(sizeof NAVTEX_HEARD / sizeof NAVTEX_HEARD[0]))

static uint32_t nx_next, nx_seq;
static int nx_msg, nx_at, nx_ready, nx_on;

/* the library's lent state (navtex_if): the sim keeps none, it only takes
 * the area as the library would */
static void *nx_lent;
uint32_t sbx_navtex_work_size(void) { return 64; }
int sbx_navtex_work_init(void *mem, uint32_t len)
{
    if (!mem)
        return -1;
    if (len < 64)
        return -2;
    if (nx_lent)
        return -3;
    nx_lent = mem;
    return 0;
}
void sbx_navtex_work_done(void) { nx_lent = 0; }

int sbx_navtex_rx_init(int rate_hz, int center_hz)
{
    nx_msg = nx_at = nx_ready = 0;
    nx_next = sim_ms + 1500;            /* phasing first */
    nx_on = 1;
    return 0;
}

int sbx_navtex_rx_retune(int center_hz)
{
    return 0;
}

void sbx_navtex_rx_push(const int16_t *x, int n)
{
}

int sbx_navtex_rx_read(char *out, int cap)
{
    const char *m;
    char c;

    if (!nx_on || cap < 1 || nx_msg >= NAVTEX_N || nx_ready || (int32_t)(sim_ms - nx_next) < 0)
        return 0;
    nx_next = sim_ms + 20;
    m = NAVTEX_HEARD[nx_msg];
    c = m[nx_at++];
    if (!m[nx_at]) {                    /* its end: handed over */
        nx_ready = 1;
        nx_next = sim_ms + 1500;        /* the next after a pause */
    }
    out[0] = c;
    return 1;
}

int sbx_navtex_rx_state(void)
{
    return nx_on && (int32_t)(sim_ms - nx_next) >= -1000 ? SBX_NAVTEX_PHASED : 0;
}

int sbx_navtex_rx_afc(void)
{
    return 3;
}

void sbx_navtex_rx_counts(struct sbx_navtex_counts *out)
{
    memset(out, 0, sizeof *out);
    out->syncs = (uint32_t)nx_msg + 1;
}

/* the message just ended: its header and text, as the decoder gives them */
int sbx_navtex_msg_take(struct sbx_navtex_msg *m, char *text, int cap)
{
    const char *s, *body, *end;
    int n = 0;

    if (!nx_ready)
        return 0;
    nx_ready = 0;
    s = NAVTEX_HEARD[nx_msg];
    body = strchr(s, '\n') + 1;
    end = strstr(body, "NNNN");
    memset(m, 0, sizeof *m);
    m->station = (uint8_t)s[5];
    m->subject = (uint8_t)s[6];
    m->serial = (uint8_t)((s[7] - '0') * 10 + s[8] - '0');
    m->complete = 1;
    m->repeat = nx_msg == 2;
    for (const char *c = body; c < end && n < cap; c++) {
        text[n++] = *c;
        m->errors += *c == '*';
    }
    m->len = (uint16_t)n;
    m->seq = ++nx_seq;
    nx_msg++;
    nx_at = 0;
    return 1;
}

int sbx_navtex_shows(int station, int subject, int serial, uint32_t stations, uint32_t subjects)
{
    return 1;
}

int sbx_navtex_mandatory(int subject)
{
    return subject == 'A' || subject == 'B' || subject == 'D' || subject == 'L';
}

int sbx_navtex_subject_name(int subject, char *out, int cap)
{
    return 0;
}

/* ------------------------------------------- Hellschreiber, SSTV: quiet */

int sbx_hell_rx_init(int rate_hz, int tone_hz)
{
    return 0;
}

void sbx_hell_rx_slip(void)
{
}

void sbx_hell_rx_push(const int16_t *x, int n)
{
}

int sbx_hell_rx_read(uint8_t *out, int max_cols)
{
    return 0;
}

int sbx_hell_rx_signal(void)
{
    return 0;
}

int sbx_hell_rx_lost(void)
{
    return 0;
}

/* ARDOP (ardop.c): a library that never hears a frame and whose calls are
 * never answered (the simulator never transmits) */
static int ardop_st = -1;

int sbx_ardop_init(const char *mycall, int bandwidth_hz, int forced)
{
    (void)forced;
    ardop_st = mycall && *mycall && bandwidth_hz > 0 ? 0 : -1;
    return ardop_st;
}
void sbx_ardop_listen(int on) {}
void sbx_ardop_timeout(int seconds) {}
void sbx_ardop_leader(int ms) {}
int sbx_ardop_connect(const char *target, uint32_t now_ms) { return -1; }
void sbx_ardop_disconnect(uint32_t now_ms) {}
void sbx_ardop_abort(void) {}
int sbx_ardop_send(const uint8_t *data, int n) { return 0; }
int sbx_ardop_read(uint8_t *out, int max) { return 0; }
int sbx_ardop_tx_pending(void) { return 0; }
int sbx_ardop_state(void) { return ardop_st; }
int sbx_ardop_event(void) { return 0; }
int sbx_ardop_remote(char *out, int max)
{
    if (max > 0)
        out[0] = 0;
    return 0;
}
int sbx_ardop_bandwidth(void) { return 500; }
int sbx_ardop_speed(void) { return 0; }
int sbx_ardop_mode(void) { return 0; }
void sbx_ardop_rx_push(const int16_t *x, int n, uint32_t now_ms) {}
int sbx_ardop_rx_frames(void) { return 0; }
void sbx_ardop_rx_last(int *frame_type, int *quality, int *snr_db, int *offset_dhz)
{
    *frame_type = *quality = *snr_db = *offset_dhz = 0;
}
int sbx_ardop_tx_poll(uint32_t now_ms) { return 0; }
int sbx_ardop_tx_audio(int16_t *out, int n) { return 0; }
int sbx_ardop_tx_samples(void) { return 0; }
void sbx_ardop_tx_done(uint32_t now_ms) {}

/* Feld Hell transmit (feld_tx.c): nothing to send in the simulator */
int sbx_hell_tx_config(int tone_hz)
{
    return tone_hz >= 300 && tone_hz <= 3000 ? 0 : -1;
}

int sbx_hell_tx_send(const char *text)
{
    return (int)strlen(text);
}

int sbx_hell_tx_queued(void)
{
    return 0;
}

void sbx_hell_tx_start(void)
{
}

int sbx_hell_tx_audio(int16_t *out, int n)
{
    return 0;
}

void sbx_hell_tx_stop(void)
{
}

/* the Hell picture receiver: a made-up station sending a line of text, at
 * 17.5 columns a second of the audio pushed, so the page has a picture */
static const char hell_text[] = "CQ CQ DE W1AW W1AW HELL TEST K   ";
static uint32_t hell_pushed, hell_cols;
static int hell_auto, hell_trim, hell_on;

/* 5 x 7 letters for hell_text, rows top first, bit 4 the left */
static const uint8_t *hell_glyph(char c)
{
    static const struct { char c; uint8_t r[7]; } g[] = {
        { 'A', { 14, 17, 17, 31, 17, 17, 17 } }, { 'B', { 30, 17, 17, 30, 17, 17, 30 } },
        { 'C', { 14, 17, 16, 16, 16, 17, 14 } }, { 'D', { 30, 17, 17, 17, 17, 17, 30 } },
        { 'E', { 31, 16, 16, 30, 16, 16, 31 } }, { 'H', { 17, 17, 17, 31, 17, 17, 17 } },
        { 'K', { 17, 18, 20, 24, 20, 18, 17 } }, { 'L', { 16, 16, 16, 16, 16, 16, 31 } },
        { 'Q', { 14, 17, 17, 17, 21, 18, 13 } }, { 'S', { 15, 16, 16, 14, 1, 1, 30 } },
        { 'T', { 31, 4, 4, 4, 4, 4, 4 } },       { 'W', { 17, 17, 17, 21, 21, 27, 17 } },
        { '1', { 4, 12, 4, 4, 4, 4, 14 } },
    };
    static const uint8_t none[7];

    for (size_t i = 0; i < sizeof g / sizeof g[0]; i++)
        if (g[i].c == c)
            return g[i].r;
    return none;
}

int sbx_hellt_rx_init(int rate_hz, int tone_hz)
{
    hell_pushed = hell_cols = 0;
    hell_on = 1;
    return 0;
}

int sbx_hellt_rx_fsk(int rate_hz, int ink_hz, int blank_hz)
{
    return sbx_hellt_rx_init(rate_hz, ink_hz);
}

void sbx_hellt_rx_slip(void)
{
}

void sbx_hellt_rx_push(const int16_t *x, int n)
{
    hell_pushed += (uint32_t)n;
}

int sbx_hellt_rx_read(uint8_t *out, int max_cols)
{
    int n = 0;

    for (; n < max_cols && hell_cols < hell_pushed * 35 / 16000; n++, hell_cols++) {
        uint32_t ch = hell_cols / 7 % (sizeof hell_text - 1), x = hell_cols % 7;
        const uint8_t *g = hell_glyph(hell_text[ch]);

        memset(out + n * 14, 0, 14);
        if (x >= 5)
            continue;
        for (int r = 0; r < 7; r++)     /* the 7 rows over slots 2..12, top first */
            if (g[r] >> (4 - x) & 1)
                for (int k = 2 + (6 - r) * 10 / 7; k < 2 + (7 - r) * 10 / 7 + ((7 - r) * 10 / 7 == (6 - r) * 10 / 7); k++)
                    out[n * 14 + 13 - k] = 230;
    }
    return n;
}

int sbx_hellt_rx_signal(void)
{
    return hell_on && hell_cols > 0;
}

int sbx_hellt_rx_lost(void)
{
    return 0;
}

void sbx_hellt_rx_auto(int on)
{
    hell_auto = on;
}

void sbx_hellt_rx_trim(int ppm)
{
    hell_trim = ppm;
}

int sbx_hellt_rx_clock(void)
{
    return hell_auto ? 40 : hell_trim;
}

int sbx_hellt_rx_locked(void)
{
    return hell_auto && hell_cols > 40;
}

void sbx_sstv_rx_set(void (*start)(int mode), void (*line)(int y, const uint8_t *rgb),
                      void (*end)(int lost))
{
}

void sbx_sstv_rx_reset(void)
{
}

void sbx_sstv_rx_push(const int16_t *x, uint32_t n)
{
}

/* the lent-memory receiver (sstv_rx.c's): an area that holds nothing */
uint32_t sbx_sstv_rxw_size(uint32_t modes)
{
    return 16;
}

int sbx_sstv_rxw_init(void *mem, uint32_t len, uint32_t modes)
{
    return !mem ? -1 : len < 16 ? -2 : 0;
}

uint32_t sbx_sstv_rxw_modes(void *mem, uint32_t mask)
{
    return mem ? mask & 3 : 0;
}

void sbx_sstv_rxw_set(void *mem, void (*start)(int mode), void (*line)(int y, const uint8_t *rgb),
                      void (*end)(int lost))
{
}

void sbx_sstv_rxw_reset(void *mem)
{
}

int sbx_sstv_rxw_busy(void *mem)
{
    return 0;
}

void sbx_sstv_rxw_push(void *mem, const int16_t *x, uint32_t n)
{
}

uint32_t sbx_sstv_rxw_signal(void *mem)
{
    return 0;
}

void sbx_sstv_rxw_done(void *mem)
{
}

uint32_t sbx_sstv_seconds(int mode)
{
    return 114;                         /* Scottie 1's, about */
}

/* ------------------------------------------------- the audio converter */

/* no conversion: the decoders above take nothing from the sound */
void sbx_audio_set_rate(uint32_t hz)
{
}

int sbx_audio_add(uint32_t out_hz, void (*callback)(const int16_t *x, int n))
{
    return 0;
}

void sbx_audio_feed(int16_t x)
{
}

/* ------------------------------------------------ the receive audio */

/* while the PSK page decodes: two stations, PSK31 at 1150 Hz and PSK63 at
 * 2700 Hz (clear of the FT8 tones below, which would read as IMD), for its
 * waterfall and (the real decoder, app/psk_dec.c) its text */
static float psk_stations(void)
{
    static struct psk_gen a, b;
    static int made;
    struct dig_rx_status st;

    dig_rx_status(&st);
    if (st.mode != DIG_PSK)
        return 0;
    if (!made) {
        made = 1;
        psk_gen_init(&a, 16000, 31.25, 1150, 2500,
                     "CQ CQ CQ de W9XYZ W9XYZ W9XYZ pse k\nW9XYZ de K1ABC: tnx for the call, "
                     "ur 599 in Boston MA. Rig IC-705 5 W, dipole. 73\n", 48);
        psk_gen_init(&b, 16000, 62.5, 2700, 1500, "CQ PSK63 de N0CALL N0CALL k\n", 96);
    }
    return (float)(psk_gen_next(&a) + psk_gen_next(&b));
}

/* one sample of the 16 kHz feed: noise, and in each FT8 slot (0.5 s to
 * 13.1 s in) the slot's stations as tones stepping by 6.25 Hz, for the
 * FT8 page's waterfall; PSK stations while that page decodes */
int16_t sim_audio_sample(uint32_t n, int utc_ms)
{
    static uint32_t rng = 1;
    static float phase[FT8_N];
    float s;
    int in_slot = utc_ms >= 0 ? utc_ms % 15000 : -1;

    rng = rng * 1103515245u + 12345u;
    s = (float)((int)(rng >> 16 & 0x7FF) - 0x400) + psk_stations();
    if (in_slot >= 500 && in_slot < 13140) {
        int set = utc_ms / 15000 & 1, sym = (in_slot - 500) / 160;

        for (int i = 0; i < FT8_N; i++) {
            float f = ft8_heard[set][i].hz + 6.25f * (float)((sym * 5 + i * 3) % 8);

            phase[i] += 2 * (float)M_PI * f / 16000;
            if (phase[i] > 2 * (float)M_PI)
                phase[i] -= 2 * (float)M_PI;
            s += (float)(1400 + ft8_heard[set][i].snr * 50) * sinf(phase[i]);
        }
    }
    (void)n;
    return (int16_t)(s > 32767 ? 32767 : s < -32768 ? -32768 : s);
}

/* ------------------------------------------------------------ ACARS */

/* made-up messages (registrations N0..., which no aircraft can have: an N
 * number never starts with 0; flights XX..), a few seconds apart: the
 * first with a position (labels H1 and 20), the fourth failing its BCS,
 * the last long enough to page through in the reader */
static const struct {
    const char *reg, *flight, *label, *text;
    char block;
    int bcs_ok, pos_at;                 /* pos_at: where "N....." starts, -1 none */
    int32_t lat, lon;
} ACARS_HEARD[] = {
    { "N0SBX1", "XX1234", "H1", "M01AXX1234POSN43312W123174,350,M42,2047,TEST", '3', 1, 13, 43312, -123174 },
    { "N0SBX2", "XX0077", "5Z", "M02AXX0077/OUT 1523 FUEL 112 SAMPLE TEXT", '4', 1, -1, 0, 0 },
    { "N0SBX3", "", "_d", "", 'A', 1, -1, 0, 0 },
    { "N0SBX4", "XX0510", "H1", "M03AXX0510WEATHER REQ SAMPLE AIRPORT", '5', 0, -1, 0, 0 },
    { "N0SBX5", "XX2001", "20", "M04AXX2001POSN51150E000200,FL370", '6', 1, 13, 51150, 200 },
    { "N0SBX6", "XX0042", "H1", "M05AXX0042SAMPLE LONG MESSAGE\r\nLINE 2 OF A MADE-UP REPORT FOR THE SIMULATOR\r\n"
      "LINE 3: WIND 270/45 TEMP -52 FUEL 18.4 ETA 1712\r\nLINE 4: NOTHING HERE IS REAL\r\nLINE 5\r\nLINE 6\r\n"
      "LINE 7\r\nLINE 8\r\nLINE 9: THE READER PAGES DOWN ON A TOUCH\r\nLINE 10: END", '7', 1, -1, 0, 0 },
};
#define ACARS_N ((int)(sizeof ACARS_HEARD / sizeof ACARS_HEARD[0]))

static uint32_t ac_next, ac_seq;
static int ac_i, ac_on;

int sbx_acars_init(int rate_hz)
{
    if (rate_hz != 12000)
        return -1;
    ac_i = 0;
    ac_on = 1;
    ac_next = sim_ms + 2000;
    return 0;
}

void sbx_acars_push(const int16_t *x, int n)
{
}

int sbx_acars_state(void)
{
    return ac_on && ac_i < ACARS_N && (int32_t)(sim_ms - ac_next) >= -400 ? SBX_ACARS_IN_BLOCK : 0;
}

void sbx_acars_flush(void)
{
}

void sbx_acars_counts(struct sbx_acars_counts *out)
{
    memset(out, 0, sizeof *out);
    for (int i = 0; i < ac_i; i++) {
        out->syncs++;
        if (ACARS_HEARD[i].bcs_ok)
            out->good++;
        else
            out->failed++;
    }
}

int sbx_acars_take(struct sbx_acars_msg *m, char *text, int cap)
{
    int n;

    if (!ac_on || ac_i >= ACARS_N || (int32_t)(sim_ms - ac_next) < 0 || cap < 1)
        return 0;
    memset(m, 0, sizeof *m);
    strcpy(m->reg, ACARS_HEARD[ac_i].reg);
    m->addr[0] = '.';
    strcpy(m->addr + 1, ACARS_HEARD[ac_i].reg);
    strcpy(m->flight, ACARS_HEARD[ac_i].flight);
    m->mode = '2';
    m->label[0] = (uint8_t)ACARS_HEARD[ac_i].label[0];
    m->label[1] = (uint8_t)ACARS_HEARD[ac_i].label[1];
    m->block_id = (uint8_t)ACARS_HEARD[ac_i].block;
    m->bcs_ok = (uint8_t)ACARS_HEARD[ac_i].bcs_ok;
    m->complete = 1;
    m->blocks = 1;
    n = (int)strlen(ACARS_HEARD[ac_i].text);
    m->text_len = (uint16_t)n;
    if (n > cap - 1)
        n = cap - 1;
    memcpy(text, ACARS_HEARD[ac_i].text, (size_t)n);
    text[n] = 0;
    if (ACARS_HEARD[ac_i].pos_at >= 0) {
        m->has_pos = 1;
        m->pos_at = (uint16_t)ACARS_HEARD[ac_i].pos_at;
        m->lat_mdeg = ACARS_HEARD[ac_i].lat;
        m->lon_mdeg = ACARS_HEARD[ac_i].lon;
    }
    m->seq = ++ac_seq;
    ac_i++;
    ac_next = sim_ms + 2500;
    return 1;
}

/* ------------------------------------------------------------ SELCAL */

/* made-up SELCAL codes (SELCAL-16 designation characters), a few seconds
 * apart, so the simulator's page shows something; nothing real */
static const char *const SELCAL_HEARD[] = { "ABCD", "JKPS", "KMGQ" };
#define SELCAL_N ((int)(sizeof SELCAL_HEARD / sizeof SELCAL_HEARD[0]))

static uint32_t sc_next, sc_seq;
static int sc_i, sc_on, sc_tones, sc_have_target;
static char sc_target[4];

int sbx_selcal_init(int tones, int rate_hz)
{
    if ((tones != 16 && tones != 32) || rate_hz < 4000 || rate_hz > 96000)
        return -1;
    sc_tones = tones;
    sc_i = 0;
    sc_on = 1;
    sc_have_target = 0;
    sc_next = sim_ms + 2000;
    return 0;
}

int sbx_selcal_set_target(const char *code)
{
    if (!code) {
        sc_have_target = 0;
        return 0;
    }
    for (int i = 0; i < 4; i++) {
        char c = code[i];

        if (c >= 'a' && c <= 'z')
            c = (char)(c - 32);
        sc_target[i] = c;
    }
    sc_have_target = 1;
    return 0;
}

void sbx_selcal_push(const int16_t *x, int n)
{
}

void sbx_selcal_flush(void)
{
}

void sbx_selcal_counts(struct sbx_selcal_counts *out)
{
    memset(out, 0, sizeof *out);
    out->codes = (uint32_t)sc_i;
    out->pulses = (uint32_t)sc_i * 2u;
    for (int i = 0; i < sc_i; i++)
        if (sc_have_target && !memcmp(SELCAL_HEARD[i], sc_target, 4))
            out->targets++;
}

int sbx_selcal_take(struct sbx_selcal_code *out)
{
    if (!sc_on || sc_i >= SELCAL_N || (int32_t)(sim_ms - sc_next) < 0)
        return 0;
    memset(out, 0, sizeof *out);
    for (int i = 0; i < 4; i++)
        out->code[i] = SELCAL_HEARD[sc_i][i];
    out->code[4] = 0;
    out->is_target = sc_have_target && !memcmp(SELCAL_HEARD[sc_i], sc_target, 4) ? 1 : 0;
    out->seq = ++sc_seq;
    sc_i++;
    sc_next = sim_ms + 2500;
    return 1;
}

/* ------------------------------------------------------------ DSC */

/* made-up marine DSC calls (ship MMSIs 316/338.., no real vessel), a few
 * seconds apart: a distress (sinking, a position and time off New
 * England), an individual routine telephony call, an all-ships safety
 * call, and a group call. The sim keeps no decoder; it hands these over. */
static const struct {
    uint8_t format, category, nature;
    uint8_t self_id[9];
    int has_address;
    uint8_t address[9];
    int position;                       /* 1 valid, 2 none-sent, 0 none */
    uint8_t quadrant, lat_deg, lat_min, lon_min;
    uint16_t lon_deg;
    int have_time;
    uint8_t hour, minute, tc1, tc2, eos;
    uint8_t msg[4];
    int msg_len;
} DSC_SIM[] = {
    { 112, 112, 105, { 3, 1, 6, 1, 2, 3, 4, 5, 6 }, 0, { 0 }, 1, 1, 41, 18, 42, 70, 1, 14, 32, 126, 255, 127,
      { 0 }, 0 },
    { 120, 100, 255, { 3, 3, 8, 6, 5, 4, 3, 2, 1 }, 1, { 3, 1, 6, 1, 2, 3, 4, 5, 6 }, 0, 0, 0, 0, 0, 0, 0, 0, 0,
      100, 126, 117, { 21, 87 }, 2 },
    { 116, 108, 255, { 3, 6, 6, 1, 1, 1, 2, 2, 2 }, 0, { 0 }, 0, 0, 0, 0, 0, 0, 0, 0, 0, 104, 126, 127, { 0 }, 0 },
    { 114, 100, 255, { 3, 3, 8, 9, 9, 0, 0, 0, 0 }, 1, { 0, 3, 1, 6, 0, 0, 0, 0, 0 }, 0, 0, 0, 0, 0, 0, 0, 0, 0,
      103, 126, 127, { 0 }, 0 },
};
#define DSC_N ((int)(sizeof DSC_SIM / sizeof DSC_SIM[0]))

static int dsc_work, dsc_on, dsc_i;
static uint32_t dsc_next, dsc_seq;

uint32_t sbx_dsc_work_size(void) { return 64; }
int sbx_dsc_work_init(void *mem, uint32_t len)
{
    if (!mem)
        return -1;
    if (len < 64)
        return -2;
    if (dsc_work)
        return -3;
    dsc_work = 1;
    return 0;
}
void sbx_dsc_work_done(void) { dsc_work = 0; dsc_on = 0; }

int sbx_dsc_rx_init(int channel, int rate_hz, int center_hz)
{
    if ((channel != SBX_DSC_MF && channel != SBX_DSC_VHF) || rate_hz <= 0 || center_hz <= 0)
        return -1;
    dsc_i = 0;
    dsc_on = 1;
    dsc_next = sim_ms + 2500;
    return 0;
}

void sbx_dsc_rx_push(const int16_t *x, int n) { (void)x; (void)n; }

int sbx_dsc_rx_poll(struct sbx_dsc_call *out)
{
    int k;

    if (!dsc_on || dsc_i >= DSC_N || (int32_t)(sim_ms - dsc_next) < 0)
        return 0;
    memset(out, 0, sizeof *out);
    out->format = DSC_SIM[dsc_i].format;
    out->category = DSC_SIM[dsc_i].category;
    out->nature = DSC_SIM[dsc_i].nature;
    out->has_self_id = 1;
    memcpy(out->self_id, DSC_SIM[dsc_i].self_id, 9);
    if (DSC_SIM[dsc_i].has_address) {
        out->has_address = 1;
        memcpy(out->address, DSC_SIM[dsc_i].address, 9);
    }
    out->position = (uint8_t)DSC_SIM[dsc_i].position;
    out->quadrant = DSC_SIM[dsc_i].quadrant;
    out->lat_deg = DSC_SIM[dsc_i].lat_deg;
    out->lat_min = DSC_SIM[dsc_i].lat_min;
    out->lon_deg = DSC_SIM[dsc_i].lon_deg;
    out->lon_min = DSC_SIM[dsc_i].lon_min;
    out->have_time = (uint8_t)DSC_SIM[dsc_i].have_time;
    out->hour = DSC_SIM[dsc_i].hour;
    out->minute = DSC_SIM[dsc_i].minute;
    out->telecommand1 = DSC_SIM[dsc_i].tc1;
    out->telecommand2 = DSC_SIM[dsc_i].tc2;
    out->eos = DSC_SIM[dsc_i].eos;
    out->ecc_ok = 1;
    for (k = 0; k < DSC_SIM[dsc_i].msg_len && k < SBX_DSC_MESSAGE_MAX; k++)
        out->message[k] = DSC_SIM[dsc_i].msg[k];
    out->message_len = (uint8_t)k;
    out->seq = ++dsc_seq;
    dsc_i++;
    dsc_next = sim_ms + 3000;
    return 1;
}

int sbx_dsc_rx_state(void)
{
    return dsc_on && dsc_i < DSC_N && (int32_t)(sim_ms - dsc_next) >= -600 ? 1 : 0;
}
int sbx_dsc_rx_afc(void) { return dsc_on ? 3 : 0; }
int sbx_dsc_rx_syncs(void) { return dsc_i; }
int sbx_dsc_rx_calls(void) { return dsc_i; }

/* ------------------------------------------------------------ POCSAG */

/* made-up pages (addresses no network gave out; calls N0CALL and K1ABC),
 * a few seconds apart: alphanumeric at 1200, a numeric one at 512, a
 * tone-only one, one with a codeword not put right, one at 2400, a long
 * one for the reader */
static const struct {
    uint32_t ric;
    int function, kind, baud, bad, fixed;
    const char *text;
} POCSAG_HEARD[] = {
    { 1234565, 3, 2, 1200, 0, 0, "N0CALL: SAMPLE PAGE FOR THE SIMULATOR" },
    { 208, 0, 1, 512, 0, 2, "555 0100" },
    { 1234565, 1, 0, 1200, 0, 0, "" },
    { 99001, 3, 2, 1200, 1, 3, "K1ABC DE N0CALL: NET AT 2000 UTC (MADE UP)" },
    { 1234565, 3, 2, 2400, 0, 0, "WX: SAMPLE FORECAST TEXT, NOTHING HERE IS REAL" },
    { 99001, 3, 2, 1200, 0, 0, "A LONGER MADE-UP PAGE: LINE ONE OF THE SIMULATOR'S TEXT\nLINE TWO, TO SEE THE READER "
      "WRAP AND BREAK LINES; THE ADDRESSES AND CALLS ARE NOT REAL ONES" },
};
#define POCSAG_N ((int)(sizeof POCSAG_HEARD / sizeof POCSAG_HEARD[0]))

static uint32_t pg_next, pg_batches;
static int pg_i, pg_on, pg_baud;

int sbx_pocsag_init(int rate_hz, int baud)
{
    if (rate_hz < 8000 || (baud != 0 && baud != 512 && baud != 1200 && baud != 2400))
        return -1;
    pg_i = 0;
    pg_on = 1;
    pg_baud = baud;
    pg_next = sim_ms + 2500;
    return 0;
}

void sbx_pocsag_push(const int16_t *x, int n)
{
}

void sbx_pocsag_flush(void)
{
}

int sbx_pocsag_read(struct sbx_pocsag_msg *m)
{
    int n;

    while (pg_on && pg_i < POCSAG_N && pg_baud && POCSAG_HEARD[pg_i].baud != pg_baud)
        pg_i++;                         /* not the bit rate listened for: not heard */
    if (!pg_on || pg_i >= POCSAG_N || (int32_t)(sim_ms - pg_next) < 0)
        return 0;
    memset(m, 0, sizeof *m);
    m->ric = POCSAG_HEARD[pg_i].ric;
    m->function = POCSAG_HEARD[pg_i].function;
    m->kind = POCSAG_HEARD[pg_i].kind;
    m->baud = POCSAG_HEARD[pg_i].baud;
    m->bad_codewords = POCSAG_HEARD[pg_i].bad;
    m->fixed_bits = POCSAG_HEARD[pg_i].fixed;
    n = (int)strlen(POCSAG_HEARD[pg_i].text);
    if (n > SBX_POCSAG_TEXT - 1)
        n = SBX_POCSAG_TEXT - 1;
    memcpy(m->text, POCSAG_HEARD[pg_i].text, (size_t)n);
    m->len = n;
    pg_batches += 3;
    pg_i++;
    pg_next = sim_ms + 2500;
    return 1;
}

void sbx_pocsag_counts(struct sbx_pocsag_counts *out)
{
    memset(out, 0, sizeof *out);
    out->batches = pg_batches;
    out->codewords = pg_batches * 16;
    out->messages = (uint32_t)pg_i;
    out->bad_codewords = pg_i > 3 ? 1 : 0;
}

/* ------------------------------------------------------------ AIS */

/* made-up ships (MMSIs with country digits no country has, 100 and 101;
 * names and calls made up), placed by offsets in metres east and north of
 * the GPS's position, a few seconds apart: class A position reports and
 * their voyage data, a class B yacht, one with no position yet */
static const struct {
    uint32_t mmsi;
    int type, part, status, east, north, sog, cog, ship_type;
    const char *name, *call;
} AIS_HEARD[] = {
    { 100000001, 1, 0, 0, 3200, 4100, 123, 2345, 0, "", "" },
    { 100000001, 5, 0, 0, 0, 0, 0, 0, 70, "SAMPLE CARGO", "N0CALL" },
    { 101000002, 18, 0, 15, -2100, -1500, 55, 900, 0, "", "" },
    { 101000002, 24, 0, 15, 0, 0, 0, 0, 0, "SIM YACHT", "" },
    { 100000003, 1, 0, 5, -900, 2600, 0, 3600, 0, "", "" },
    { 100000004, 3, 0, 7, 5200, -3300, 41, 1800, 0, "", "" },
    { 100000004, 5, 0, 0, 0, 0, 0, 0, 30, "MADE UP FISHER", "K1ABC" },
    { 100000005, 5, 0, 0, 0, 0, 0, 0, 60, "NO POSITION YET", "" },
};
#define AIS_N ((int)(sizeof AIS_HEARD / sizeof AIS_HEARD[0]))

static uint32_t ais_next, ais_frames;
static int ais_i, ais_on;

int sbx_ais_init(int rate_hz)
{
    if (rate_hz < 24000)
        return -1;
    ais_i = 0;
    ais_on = 1;
    ais_next = sim_ms + 1500;
    return 0;
}

void sbx_ais_reset(void)
{
}

void sbx_ais_push(const int16_t *x, int n)
{
}

int sbx_ais_waiting(void)
{
    return ais_on && ais_i < AIS_N && (int32_t)(sim_ms - ais_next) >= 0;
}

int sbx_ais_read(struct sbx_ais_msg *m, char *nmea, int cap, int channel, int seq)
{
    int32_t lat0 = (int32_t)((int64_t)gps.lat_e6 * 6 / 10), lon0 = (int32_t)((int64_t)gps.lon_e6 * 6 / 10);

    if (!sbx_ais_waiting())
        return 0;
    memset(m, 0, sizeof *m);
    m->type = AIS_HEARD[ais_i].type;
    m->mmsi = AIS_HEARD[ais_i].mmsi;
    m->part = AIS_HEARD[ais_i].part;
    m->status = AIS_HEARD[ais_i].status;
    m->sog = AIS_HEARD[ais_i].sog;
    m->cog = AIS_HEARD[ais_i].cog;
    m->heading = 511;
    m->ship_type = AIS_HEARD[ais_i].ship_type;
    if (m->type == 1 || m->type == 3 || m->type == 18) {
        m->has_pos = 1;                 /* metres to 1/10000 minute: 1852 m a minute (east: at about 50 degrees) */
        m->lat = lat0 + AIS_HEARD[ais_i].north * 10000 / 1852;
        m->lon = lon0 + AIS_HEARD[ais_i].east * 10000 / 1190;
    }
    snprintf(m->name, sizeof m->name, "%s", AIS_HEARD[ais_i].name);
    snprintf(m->callsign, sizeof m->callsign, "%s", AIS_HEARD[ais_i].call);
    if (nmea && cap > 0)                /* not a real sentence: the simulator's mark */
        snprintf(nmea, (size_t)cap, "!AIVDM,1,1,%d,%c,SIMULATOR-%09lu,0*00\r\n", seq, channel == 'B' ? 'B' : 'A',
                 (unsigned long)m->mmsi);
    ais_frames++;
    ais_i++;
    ais_next = sim_ms + 1500;
    return 1;
}

void sbx_ais_counts(struct sbx_ais_counts *out)
{
    memset(out, 0, sizeof *out);
    out->frames = ais_frames;
}

/* ------------------------------------------------------------ dPMR */

/* made-up calls (IDs made up), from the decoder's start: a voice call
 * with an END, a data call, and an emergency voice call left open, its
 * frames every 80 ms */
static const struct {
    uint32_t at_ms, end_ms, calling, called;
    int mode, cc, emergency;
} DPMR_HEARD[] = {
    { 1500, 4500, 1234567, 7654321, 0, 12, 0 },
    { 6000, 7000, 1000001, 2000002, 2, 12, 0 },
    { 8500, 60000, 4242, 7654321, 0, 12, 1 },
};
#define DPMR_N ((int)(sizeof DPMR_HEARD / sizeof DPMR_HEARD[0]))

static uint32_t dp_t0, dp_next, dp_frames, dp_headers;
static int dp_i, dp_on, dp_in;          /* the call, in it (its header sent) */

int sbx_dpmr_init(void)
{
    dp_t0 = sim_ms;
    dp_i = dp_in = 0;
    dp_on = 1;
    return 0;
}

void sbx_dpmr_set_invert(int on)
{
}

void sbx_dpmr_push(const int16_t *x, int n)
{
}

int sbx_dpmr_read(struct sbx_dpmr_event *e)
{
    uint32_t t = sim_ms - dp_t0;

    if (!dp_on || dp_i >= DPMR_N || t < DPMR_HEARD[dp_i].at_ms)
        return 0;
    memset(e, 0, sizeof *e);
    e->cc = DPMR_HEARD[dp_i].cc;
    e->mode = DPMR_HEARD[dp_i].mode;
    e->emergency = DPMR_HEARD[dp_i].emergency;
    e->crc_ok = 1;
    if (!dp_in) {
        e->kind = SBX_DPMR_HEADER;
        e->calling = DPMR_HEARD[dp_i].calling;
        e->called = DPMR_HEARD[dp_i].called;
        e->copies_ok = 2;
        dp_in = 1;
        dp_next = t;
        dp_headers++;
        return 1;
    }
    if (t >= DPMR_HEARD[dp_i].end_ms) {
        e->kind = SBX_DPMR_END;
        dp_in = 0;
        dp_i++;
        return 1;
    }
    if (t < dp_next)
        return 0;
    e->kind = SBX_DPMR_FRAME;           /* TCH all zero: silence to the vocoder */
    e->frame = (int32_t)(dp_frames & 3);
    dp_next = t + 80;
    dp_frames++;
    return 1;
}

void sbx_dpmr_counts(struct sbx_dpmr_counts *out)
{
    memset(out, 0, sizeof *out);
    out->headers = dp_headers;
    out->frames = dp_frames;
}

int sbx_dpmr_cc_for_freq(uint32_t hz, int raster_6k25)
{
    return hz ? (int)((hz / (raster_6k25 ? 6250u : 12500u)) % 64) : -1;    /* the simulator's stand-in */
}

/* ---- the GPS track logger (shackbox_track.h): every fix 25 m on, or
 * 300 s on, kept (with min_dist 0 every later one); a short GPX or CSV
 * line, the shapes the library's are */
static int trk_min = -1, trk_any;
static uint32_t trk_t;
static int32_t trk_lat, trk_lon;

void sbx_track_init(int min_dist_m, int max_gap_s, int turn_deg, int segment_gap_s)
{
    (void)max_gap_s, (void)turn_deg, (void)segment_gap_s;
    trk_min = min_dist_m;
    trk_any = 0;
}

static int trk_put(uint8_t *out, int cap, const char *t)
{
    int n = (int)strlen(t);

    if (!out || n > cap)
        return -1;
    memcpy(out, t, (size_t)n);
    return n;
}

int sbx_track_begin(int gpx, const char *name, uint8_t *out, int cap)
{
    (void)name;
    return trk_put(out, cap, gpx ? "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<gpx version=\"1.1\" creator=\"ShackBox\">\n"
                                   "<trk><name>ShackBox track</name>\n<trkseg>\n"
                                 : "time_utc,lat,lon,alt_m,speed_kmh,course_deg\n");
}

int sbx_track_offer(uint32_t t, int32_t lat_e7, int32_t lon_e7, int has_alt, int32_t alt_dm, uint32_t speed_cms,
                    int course_cdeg, int gpx, uint8_t *out, int cap)
{
    char line[160];
    int32_t dl = lat_e7 - trk_lat, dn = lon_e7 - trk_lon;

    (void)has_alt, (void)alt_dm, (void)speed_cms, (void)course_cdeg;
    if (trk_any && t <= trk_t)
        return 0;
    if (trk_any && trk_min != 0 && labs(dl) < 2250 && labs(dn) < 3200 && t - trk_t < 300)
        return 0;
    trk_any = 1;
    trk_t = t;
    trk_lat = lat_e7;
    trk_lon = lon_e7;
    if (gpx)
        snprintf(line, sizeof line, "<trkpt lat=\"%d.%07d\" lon=\"%s%d.%07d\"><time>%u</time></trkpt>\n",
                 (int)(lat_e7 / 10000000), (int)labs(lat_e7 % 10000000), lon_e7 < 0 ? "-" : "",
                 (int)labs(lon_e7 / 10000000), (int)labs(lon_e7 % 10000000), (unsigned)t);
    else
        snprintf(line, sizeof line, "%u,%d,%d,,,\n", (unsigned)t, (int)lat_e7, (int)lon_e7);
    return trk_put(out, cap, line);
}

int sbx_track_end(int gpx, uint8_t *out, int cap)
{
    return gpx ? trk_put(out, cap, "</trkseg>\n</trk>\n</gpx>\n") : 0;
}

void sbx_track_counts(uint32_t *offered, uint32_t *kept)
{
    if (offered)
        *offered = 0;
    if (kept)
        *kept = 0;
}

/* ---- voice memories (shackbox_voicemem.h): no clip is ever made in the
 * simulator (it has no card); the page shows its eight empty memories */
int sbx_vm_rec_begin(const char *name, int mode, int rate, uint32_t max_samples)
{
    (void)name, (void)mode, (void)rate, (void)max_samples;
    return 0;
}

int sbx_vm_rec_push(const int16_t *pcm, int n, uint8_t *out, int cap, int *taken)
{
    (void)pcm, (void)n, (void)out, (void)cap, (void)taken;
    return -1;
}

int sbx_vm_rec_full(void)
{
    return 0;
}

int sbx_vm_rec_finish(uint8_t *tail, uint8_t header[SBX_VM_HEADER])
{
    (void)tail, (void)header;
    return -1;
}

int sbx_vm_play_begin(const uint8_t header[SBX_VM_HEADER])
{
    (void)header;
    return -1;
}

int sbx_vm_play_push(const uint8_t *data, int n, int *taken, int16_t *pcm, int cap)
{
    (void)data, (void)n, (void)taken, (void)pcm, (void)cap;
    return -1;
}

uint32_t sbx_vm_play_samples(void)
{
    return 0;
}

int sbx_vm_play_rate(void)
{
    return 8000;
}

int sbx_vm_play_finish(void)
{
    return -7;
}

int sbx_vm_slot_file(int slot, char name[13])
{
    (void)slot;
    name[0] = 0;                        /* no file: the simulator has no card */
    return 0;
}

int sbx_vm_slot_set(int slot, const uint8_t header[SBX_VM_HEADER])
{
    (void)slot, (void)header;
    return 0;
}

int sbx_vm_slot_first_free(void)
{
    return 0;
}

uint32_t sbx_vm_slot_ms(int slot)
{
    (void)slot;
    return 0;
}

/* ---- D-STAR DR routes (shackbox_dstar.h): the simulator's stand-in
 * builds the three fields the plain way (8 characters, spaces) and a
 * header of zeros; the library's own rules are host-tested there */
static void dstar_field(char out[9], const char *a, int module)
{
    int n = 0;

    while (a && a[n] && n < 8)
        n++;
    memset(out, ' ', 8);
    memcpy(out, a ? a : "", (size_t)n);
    if (module)
        out[7] = (char)module;
    out[8] = 0;
}

int sbx_dstar_route(int kind, const char *rpt, int module, const char *arg, int arg_module,
                    char ur[9], char rpt1[9], char rpt2[9])
{
    char t[9];

    if (kind == SBX_DSTAR_SIMPLEX) {
        dstar_field(ur, "CQCQCQ", 0);
        dstar_field(rpt1, "DIRECT", 0);
        dstar_field(rpt2, "DIRECT", 0);
        return 1;
    }
    if (!rpt || !rpt[0] || !module)
        return 0;
    dstar_field(rpt1, rpt, module);
    dstar_field(rpt2, rpt, 'G');
    switch (kind) {
    case SBX_DSTAR_LOCAL:
        dstar_field(ur, "CQCQCQ", 0);
        return 1;
    case SBX_DSTAR_GATEWAY:
        if (!arg || !arg[0] || !arg_module)
            return 0;
        snprintf(t, sizeof t, "/%.6s", arg);
        dstar_field(ur, t, arg_module);
        return 1;
    case SBX_DSTAR_CALLSIGN:
        if (!arg || !arg[0])
            return 0;
        dstar_field(ur, arg, 0);
        return 1;
    case SBX_DSTAR_LINK:
        if (!arg || !arg[0] || !arg_module)
            return 0;
        dstar_field(ur, arg, 'L');
        ur[6] = (char)arg_module;
        return 1;
    case SBX_DSTAR_COMMAND:
        if (!arg_module)
            return 0;
        dstar_field(ur, "", arg_module);
        return 1;
    }
    return 0;
}

int sbx_dstar_header(const char *my, const char *suffix, const char *ur, const char *rpt1,
                     const char *rpt2, uint8_t out[41])
{
    (void)my, (void)suffix, (void)ur, (void)rpt1, (void)rpt2;
    memset(out, 0, 41);
    return 1;
}

/* ---- the CW keyer's memories (shackbox_kmem.h): eight texts kept here,
 * the fields filled in by name; no cut numbers */
static char km[8][65];

void sbx_kmem_defaults(void)
{
    static const char *const d[8] = { "CQ TEST {MYCALL} TEST", "{CALL} {RST} {NR}", "TU {MYCALL}", "AGN?",
                                      "QRZ?", "{MYCALL}", "NR?", "73" };

    for (int i = 0; i < 8; i++)
        snprintf(km[i], sizeof km[i], "%s", d[i]);
}

int sbx_kmem_set(int i, const char *text)
{
    if (i < 0 || i >= 8 || !text || strlen(text) > 64)
        return -5;
    snprintf(km[i], sizeof km[i], "%s", text);
    return 0;
}

int sbx_kmem_get(int i, char *out, int cap)
{
    int n;

    if (i < 0 || i >= 8 || !out || cap <= 0)
        return -5;
    n = snprintf(out, (size_t)cap, "%s", km[i]);
    return n < cap ? n : -5;
}

int sbx_kmem_expand(int i, const struct sbx_kmem_ctx *c, int cut, char *out, int cap)
{
    static char nr[12];
    const char *p;
    int n = 0;

    (void)cut;
    if (i < 0 || i >= 8 || !c || !out || cap <= 0)
        return -5;
    snprintf(nr, sizeof nr, "%03lu", (unsigned long)c->serial);
    for (p = km[i]; *p; ) {
        const char *v = 0;
        int k = 1;

        if (*p == '{') {
            static const char *const names[] = { "MYCALL", "CALL", "RST", "NR", "EXCH", "NAME", "CLASS", "SECT", "GRID" };
            const char *vals[] = { c->mycall, c->call, c->rst, nr, c->exch, c->name, c->class_, c->section, c->grid };
            const char *e = strchr(p, '}');
            int f;

            if (!e)
                return -2;
            for (f = 0; f < 9; f++)
                if ((size_t)(e - p - 1) == strlen(names[f]) && !memcmp(p + 1, names[f], strlen(names[f])))
                    break;
            if (f == 9)
                return -1;
            v = vals[f];
            if (!v || !v[0])
                return -3;
            k = (int)(e - p + 1);
        }
        if (v) {
            int m = (int)strlen(v);

            if (n + m >= cap)
                return -5;
            memcpy(out + n, v, (size_t)m);
            n += m;
        } else {
            if (n + 1 >= cap)
                return -5;
            out[n++] = *p;
        }
        p += k;
    }
    out[n] = 0;
    return n;
}

/* ---- the web page's PTT gate (shackbox_webptt.h): the simulator has no
 * web page, so the gate is never keyed: no key from a password, every
 * login and command refused, never a PTT */
void sbx_webptt_init(const uint8_t *key32_or_null, uint32_t heartbeat_ms, uint32_t max_key_ms, uint32_t lockout_ms)
{
    (void)key32_or_null, (void)heartbeat_ms, (void)max_key_ms, (void)lockout_ms;
}

int sbx_webptt_key_from_password(const uint8_t *salt16, const char *password, uint8_t *key32_out)
{
    (void)salt16, (void)password, (void)key32_out;
    return -1;
}

int sbx_webptt_challenge(uint32_t now_ms, const uint8_t *random16, uint8_t *challenge16_out)
{
    (void)now_ms, (void)random16, (void)challenge16_out;
    return -1;
}

int sbx_webptt_login(uint32_t now_ms, const uint8_t *response32)
{
    (void)now_ms, (void)response32;
    return -1;
}

int sbx_webptt_command(uint32_t now_ms, uint32_t counter, int op, const uint8_t *mac16)
{
    (void)now_ms, (void)counter, (void)op, (void)mac16;
    return -1;
}

int sbx_webptt_ptt(uint32_t now_ms)
{
    (void)now_ms;
    return 0;
}

int sbx_webptt_logged_in(void)
{
    return 0;
}

/* ---- the web page's microphone (shackbox_webmic.h): the simulator has
 * no web page and the gate above is never keyed, so no packet ever has a
 * session: every push is refused (-4), nothing plays, the state is idle */
void sbx_webmic_init(uint32_t gain_q8, uint32_t prefill_ms, uint32_t gap_ms, uint32_t max_over_ms)
{
    (void)gain_q8, (void)prefill_ms, (void)gap_ms, (void)max_over_ms;
}

int sbx_webmic_push(uint32_t now_ms, const uint8_t *pkt, uint32_t len)
{
    (void)now_ms, (void)pkt, (void)len;
    return -4;
}

int sbx_webmic_pull(uint32_t now_ms, int16_t *out, uint32_t n)
{
    (void)now_ms, (void)out, (void)n;
    return 0;
}

int sbx_webmic_state(void)
{
    return 0;
}

int sbx_webmic_level(uint32_t *peak, uint32_t *clipped)
{
    if (peak)
        *peak = 0;
    if (clipped)
        *clipped = 0;
    return 0;
}

void sbx_webmic_counters(uint32_t *underruns, uint32_t *refused)
{
    if (underruns)
        *underruns = 0;
    if (refused)
        *refused = 0;
}

/* ---- the CW coach's contact helper (shackbox_cwassist.h, crates/cwassist):
 * its two scripts, the fields filled in, a ticket a change */
static struct {
    char me[16], rst[4], call[12];
    int kind, step, on;
    uint32_t ticket;
} qh;

int sbx_cwa_qso_station(const char *mycall, const char *rst, const char *name, uint32_t serial, int cut)
{
    (void)name, (void)serial, (void)cut;
    qh.ticket++;
    snprintf(qh.me, sizeof qh.me, "%s", mycall);
    snprintf(qh.rst, sizeof qh.rst, "%s", rst);
    return qh.me[0] ? 0 : -6;
}

int sbx_cwa_qso_start(int kind)
{
    qh.kind = kind, qh.step = 0, qh.on = 1, qh.ticket++;
    return 0;
}

int sbx_cwa_qso_call(const char *call)
{
    qh.ticket++;
    snprintf(qh.call, sizeof qh.call, "%s", call);
    return strlen(call) < 3 ? -5 : 0;
}

void sbx_cwa_qso_again(void)
{
    qh.step = 0, qh.call[0] = 0, qh.ticket++;
}

void sbx_cwa_qso_back(void)
{
    qh.step -= qh.step > 0, qh.ticket++;
}

void sbx_cwa_qso_skip(void)
{
    qh.step += qh.step < 3, qh.ticket++;
}

int sbx_cwa_qso_step(void)
{
    return qh.step;
}

int sbx_cwa_qso_prepare(char *out, int cap, uint32_t *ticket)
{
    if (!qh.on)
        return -1;
    if (qh.step >= 3)
        return -2;
    *ticket = qh.ticket;
    if (!qh.me[0] || (!qh.call[0] && !(qh.kind == 0 && !qh.step)))
        return -4;
    if (qh.step == 1)
        return snprintf(out, (size_t)cap, "%s DE %s %s UR %s %s BK", qh.call, qh.me, qh.kind ? "R TNX" : "TNX CALL",
                        qh.rst, qh.rst);
    if (qh.kind)
        return snprintf(out, (size_t)cap, qh.step ? "TU 73 %s DE %s <SK>" : "%s DE %s %s K", qh.call, qh.me, qh.me);
    return qh.step ? snprintf(out, (size_t)cap, "%s DE %s TU 73 <SK>", qh.call, qh.me)
                   : snprintf(out, (size_t)cap, "CQ CQ DE %s %s K", qh.me, qh.me);
}

int sbx_cwa_qso_confirm(uint32_t ticket, char *out, int cap)
{
    uint32_t t;
    int n;

    if (ticket != qh.ticket)
        return -3;
    n = sbx_cwa_qso_prepare(out, cap, &t);
    if (n >= 0)
        qh.step++, qh.ticket++;
    return n;
}

/* ---- the CW keyer (shackbox_cw.h): the keyer memories' SEND goes to
 * drivers/cw_key.c; the simulator has no transmitter, so the keyer takes
 * the text and keys nothing */
void sbx_cw_set_speed(int wpm, int char_wpm, int weight)
{
    (void)wpm, (void)char_wpm, (void)weight;
}

int sbx_cw_send(const char *text)
{
    return text ? (int)strlen(text) : -1;
}

void sbx_cw_abort(void)
{
}

int sbx_cw_tick(void)
{
    return 0;
}

int sbx_cw_ptt(void)
{
    return 0;
}

/* ---- the APRS beacon (aprs_tx.c): the simulator has no transmitter, so
 * the frame is taken and nothing is sent */
int sbx_aprs_set_call(const char *call)
{
    return call && call[0] ? 0 : -1;
}

int sbx_aprs_set_path(const char *path)
{
    return path ? 0 : -1;
}

void sbx_aprs_set_deviation(int hz)
{
    (void)hz;
}

void sbx_aprs_set_txdelay(int flags)
{
    (void)flags;
}

int sbx_aprs_send_position(int32_t lat_udeg, int32_t lon_udeg, char table, char code, const char *comment)
{
    (void)lat_udeg, (void)lon_udeg, (void)table, (void)code, (void)comment;
    return 0;
}

void sbx_aprs_tx_start(void)
{
}

int sbx_aprs_tx_sample(int16_t mic, int16_t out[3])
{
    (void)mic;
    out[0] = out[1] = out[2] = 0;
    return 0;
}

void sbx_aprs_tx_stop(void)
{
}

int sbx_aprs_tx_pending(void)
{
    return 0;                           /* no frame ever waits */
}

/* ---- SmartBeaconing (shackbox_smartbeacon.h, crates/aprs/src/
 * smartbeacon.rs): the real HamHUD rule, so the APRS page's SmartBeacon
 * decides here as it would on the radio (the Rust library is not linked
 * into the simulator). Mirrors smartbeacon.rs line for line. */
static struct {
    float fast_speed, fast_rate, slow_speed, slow_rate;
    float min_turn_time, min_turn_angle, turn_slope;
    uint32_t last_time;
    float last_heading;
    int have_last;
} fk_sb = {
    90.0f, 60.0f, 5.0f, 1800.0f, 15.0f, 28.0f, 255.0f,     /* Params::CAR */
    0, 0.0f, 0,
};

static float fk_sb_interval(float speed)
{
    float v;

    if (speed <= fk_sb.slow_speed)
        v = fk_sb.slow_rate;
    else if (speed >= fk_sb.fast_speed)
        v = fk_sb.fast_rate;
    else
        v = fk_sb.fast_rate * fk_sb.fast_speed / speed;
    return v < fk_sb.slow_rate ? v : fk_sb.slow_rate;
}

int sbx_sb_set_params(int fast_speed, int fast_rate_s, int slow_speed, int slow_rate_s,
                      int min_turn_time_s, int min_turn_angle, int turn_slope)
{
    if (slow_speed <= 0 || fast_speed <= slow_speed || fast_rate_s <= 0 ||
        fast_rate_s > slow_rate_s || min_turn_time_s < 0 ||
        min_turn_angle < 1 || min_turn_angle > 180 || turn_slope < 0)
        return -1;
    fk_sb.fast_speed = (float)fast_speed;
    fk_sb.fast_rate = (float)fast_rate_s;
    fk_sb.slow_speed = (float)slow_speed;
    fk_sb.slow_rate = (float)slow_rate_s;
    fk_sb.min_turn_time = (float)min_turn_time_s;
    fk_sb.min_turn_angle = (float)min_turn_angle;
    fk_sb.turn_slope = (float)turn_slope;
    return 0;
}

int sbx_sb_update(uint32_t now_s, int speed_kmh_x10, int heading_deg)
{
    float speed = (speed_kmh_x10 > 0 ? (float)speed_kmh_x10 : 0.0f) / 10.0f;
    float heading = (float)(((heading_deg % 360) + 360) % 360);
    float since = (float)(now_s - fk_sb.last_time);     /* wrapping u32 */
    int send;

    if (!fk_sb.have_last || since >= fk_sb_interval(speed)) {
        send = 1;
    } else if (speed >= fk_sb.slow_speed && since >= fk_sb.min_turn_time) {
        float d = fmodf(fabsf(heading - fk_sb.last_heading), 360.0f);

        if (d > 180.0f)
            d = 360.0f - d;
        send = d > fk_sb.min_turn_angle + fk_sb.turn_slope / (speed > 1.0f ? speed : 1.0f);
    } else {
        send = 0;
    }
    if (send) {
        fk_sb.last_time = now_s;
        fk_sb.last_heading = heading;
        fk_sb.have_last = 1;
    }
    return send;
}

void sbx_sb_reset(void)
{
    fk_sb.have_last = 0;
}

/* ---- the APRS digipeater (shackbox_digi.h, app/aprs_digi.c): the
 * simulator hears nothing, so nothing is ever repeated */
int sbx_digi_enable(const char *call, int mode, int max_n)
{
    (void)mode, (void)max_n;
    return call && call[0] ? 0 : -1;
}
void sbx_digi_disable(void) {}
void sbx_digi_set_frequency(uint32_t hz) { (void)hz; }
void sbx_digi_allow_clear(void) {}
int sbx_digi_allow_add(uint32_t low_hz, uint32_t high_hz) { (void)low_hz, (void)high_hz; return 0; }
int sbx_digi_allow_hf_automatic(void) { return 0; }
int sbx_digi_pending(void) { return 0; }

/* ---- the AX.25 connected-mode link (shackbox_ax25.h, app/pkt_link.c):
 * the simulator hears nothing, so the link stays down and sends nothing */
int sbx_ax25_set_call(const char *call)
{
    return call && call[0] ? 0 : -1;
}

int sbx_ax25_set_params(int window, int paclen, int n2, int t1_ms, int t3_ms)
{
    (void)window, (void)paclen, (void)n2, (void)t1_ms, (void)t3_ms;
    return 0;
}

int sbx_ax25_set_extended(int on)
{
    (void)on;
    return 0;
}

void sbx_ax25_listen(int on)
{
    (void)on;
}

int sbx_ax25_connect(const char *peer, const char *path)
{
    (void)peer, (void)path;
    return -1;
}

void sbx_ax25_disconnect(void)
{
}

int sbx_ax25_send(const uint8_t *data, int len)
{
    (void)data;
    return len;
}

int sbx_ax25_read(uint8_t *out, int max)
{
    (void)out, (void)max;
    return 0;
}

int sbx_ax25_state(void)
{
    return 0;
}

int sbx_ax25_idle(void)
{
    return 1;
}

int sbx_ax25_peer(char *out, int max)
{
    if (out && max > 0)
        out[0] = 0;
    return 0;
}

int sbx_ax25_poll_event(void)
{
    return 0;
}

void sbx_ax25_tick(int dt_ms)
{
    (void)dt_ms;
}

int sbx_ax25_has_tx(void)
{
    return 0;
}

/* ---- FSK Hell's modulator (shackbox_fmhell.h sbx_fmhell_tx_*): the
 * simulator has no transmitter, so the line is taken and nothing is sent */
int sbx_fmhell_tx_config(int shift_hz, int centre_hz)
{
    (void)shift_hz, (void)centre_hz;
    return 0;
}

int sbx_fmhell_tx_polarity(int ink_low)
{
    (void)ink_low;
    return 0;
}

int sbx_fmhell_tx_send(const char *text)
{
    return text ? (int)strlen(text) : 0;
}

void sbx_fmhell_tx_start(void)
{
}

int sbx_fmhell_tx_sample(int16_t mic, int16_t *out3)
{
    (void)mic, (void)out3;
    return 0;
}

void sbx_fmhell_tx_stop(void)
{
}

/* ---- RTTY's transmitter (shackbox_rtty.h sbx_rtty_tx_*): the simulator
 * has no transmitter, so the line is taken and nothing is sent */
int sbx_rtty_tx_config(int baud_code, int mark_hz, int shift_hz, int reverse)
{
    (void)baud_code, (void)mark_hz, (void)shift_hz, (void)reverse;
    return 0;
}

int sbx_rtty_tx_send(const char *text)
{
    return text ? (int)strlen(text) : 0;
}

void sbx_rtty_tx_start(void)
{
}

int sbx_rtty_tx_sample(int16_t mic, int16_t *out3)
{
    (void)mic, (void)out3;
    return 0;
}

void sbx_rtty_tx_stop(void)
{
}

/* ---- PSKReporter (shackbox_pskreport.h): the simulator has no network,
 * so no work is ever made (no memory borrowed) and the reporter is never
 * on: every call refused as a bad work, no datagram */
uint32_t sbx_psk_rep_work_size(int queue, int seen)
{
    (void)queue, (void)seen;
    return 0;
}

int sbx_psk_rep_work_init(void *mem, uint32_t len, int queue, int seen, uint32_t random_seed)
{
    (void)mem, (void)len, (void)queue, (void)seen, (void)random_seed;
    return -1;
}

void sbx_psk_rep_work_done(void *work)
{
    (void)work;
}

int sbx_psk_rep_set_station_in(void *work, const char *call, const char *grid, const char *antenna_or_null,
                               const char *software)
{
    (void)work, (void)call, (void)grid, (void)antenna_or_null, (void)software;
    return SBX_PSK_REP_BAD_WORK;
}

void sbx_psk_rep_enable_in(void *work, int on, uint32_t mono_s)
{
    (void)work, (void)on, (void)mono_s;
}

int sbx_psk_rep_enabled_in(void *work)
{
    (void)work;
    return 0;
}

void sbx_psk_rep_force_templates_in(void *work)
{
    (void)work;
}

int sbx_psk_rep_add_in(void *work, uint32_t mono_s, const char *call, const char *grid_or_null, uint32_t freq_hz,
                       int mode, int snr_db, uint32_t start_unix)
{
    (void)work, (void)mono_s, (void)call, (void)grid_or_null, (void)freq_hz, (void)mode, (void)snr_db,
        (void)start_unix;
    return SBX_PSK_REP_BAD_WORK;
}

int sbx_psk_rep_poll_in(void *work, uint32_t mono_s, uint32_t unix_s, uint8_t *out, uint32_t cap)
{
    (void)work, (void)mono_s, (void)unix_s, (void)out, (void)cap;
    return SBX_PSK_REP_BAD_WORK;
}

int sbx_psk_rep_due_in_in(void *work, uint32_t mono_s)
{
    (void)work, (void)mono_s;
    return -1;
}

int sbx_psk_rep_stats_in(void *work, sbx_psk_rep_stats_t *out)
{
    (void)work;
    *out = (sbx_psk_rep_stats_t){ 0 };
    return SBX_PSK_REP_BAD_WORK;
}

/* ---- "who heard my call" (shackbox_heard.h): the simulator builds no
 * real query and has no network (fake_hw.c's tcp_stream), so heard_run.c
 * gets no answer; the CLOCK map's spots are fed in made up (sim_main.c "heard").
 * Only the few calls heard_run.c makes are stood in for. */
uint32_t sbx_heard_max_call(void)
{
    return 12;
}

const char *sbx_heard_wspr_host(void)
{
    return "db1.wspr.live";
}

const char *sbx_heard_psk_host(void)
{
    return "retrieve.pskreporter.info";
}

uint32_t sbx_heard_psk_min_interval_s(void)
{
    return 300;
}

uint32_t sbx_heard_wspr_min_interval_s(void)
{
    return 60;
}

int32_t sbx_heard_wspr_query(const uint8_t *call, uint32_t call_len, uint32_t hours, uint32_t limit, uint8_t *out,
                             uint32_t out_cap)
{
    (void)call, (void)call_len, (void)hours, (void)limit;
    if (!out || out_cap < 2)
        return -4;                      /* SBX_HEARD_TOO_SMALL */
    out[0] = '?';
    out[1] = 0;
    return 1;
}

int32_t sbx_heard_psk_query(const uint8_t *call, uint32_t call_len, uint32_t seconds_back, uint32_t limit,
                            const uint8_t *appcontact, uint32_t appcontact_len, uint8_t *out, uint32_t out_cap)
{
    (void)call, (void)call_len, (void)seconds_back, (void)limit, (void)appcontact, (void)appcontact_len;
    if (!out || out_cap < 2)
        return -4;
    out[0] = '?';
    out[1] = 0;
    return 1;
}

int32_t sbx_heard_parse_wspr(const uint8_t *body, uint32_t body_len, int32_t own_lat_e6, int32_t own_lon_e6,
                             int64_t now_utc, uint32_t max_age_s, sbx_heard_spot *out, uint32_t out_cap)
{
    (void)body, (void)body_len, (void)own_lat_e6, (void)own_lon_e6, (void)now_utc, (void)max_age_s, (void)out, (void)out_cap;
    return 0;
}

int32_t sbx_heard_parse_psk(const uint8_t *body, uint32_t body_len, int32_t own_lat_e6, int32_t own_lon_e6,
                            int64_t now_utc, uint32_t max_age_s, sbx_heard_spot *out, uint32_t out_cap)
{
    return sbx_heard_parse_wspr(body, body_len, own_lat_e6, own_lon_e6, now_utc, max_age_s, out, out_cap);
}

/* ---- LOOK UP online (app/lookup_net.c, not in the simulator: sim.mk):
 * as with SET > Function > Call Lookup OFF, the default */
int lookup_net_ask(const char *call)
{
    (void)call;
    return 0;
}

int lookup_net_said(const char *call)
{
    (void)call;
    return STN_WHY_OFF;
}

int lookup_net_busy(void)
{
    return 0;
}

static int fake_logins;
int lookup_net_put(int svc, int pass, const char *value)
{
    (void)value;
    fake_logins |= 1 << (2 * svc + pass);
    return 0;
}
void lookup_net_look(void)
{
}
int lookup_net_logins(int *have)
{
    *have = fake_logins;
    return LOOKUP_PUT_OK;
}
void lookup_net_report(void)
{
    say("lookup: not in the simulator\n");
}

/* ---- text macros (shackbox_macro.h): the simulator lends nothing, so
 * the pages show no macro keys and KEYER's MACRO says there is no room */
uint32_t sbx_macro_work_size(void)
{
    return 0;
}

int sbx_macro_work_init(void *mem, uint32_t len)
{
    (void)mem, (void)len;
    return -1;
}

void sbx_macro_work_done(void *work)
{
    (void)work;
}

int sbx_macro_get_in(void *work, int mode, int slot, char *label, int label_cap, char *text, int text_cap)
{
    (void)work, (void)mode, (void)slot, (void)label_cap, (void)text_cap;
    if (label && label_cap > 0)
        label[0] = 0;
    if (text && text_cap > 0)
        text[0] = 0;
    return SBX_MACRO_E_WORK;
}

int sbx_macro_expand_in(void *work, int mode, int slot, const struct sbx_macro_ctx *ctx, char *out, int cap, int *at)
{
    (void)work, (void)mode, (void)slot, (void)ctx;
    if (out && cap > 0)
        out[0] = 0;
    if (at)
        *at = -1;
    return SBX_MACRO_E_WORK;
}

/* -------------------------------------- 1200 bit/s BPSK satellite telemetry
 * (CUBESAT.BIN). Made-up frames from a made-up call (N0CALL-11); no real
 * satellite. The carrier locks after a couple of seconds and a few frames
 * come in, with a slowly moving offset (fake Doppler). Receive only. */
static int bp_on, bp_i;
static uint32_t bp_next, bp_syms, bp_frames, bp_start;
static const char *const BPSK_HEARD[] = {
    "N0CALL-11>CQ:1200 BPSK TEST FRAME",
    "N0CALL-11>BEACON:BAT 7.42V TEMP +21C MODE SAFE",
    "N0CALL-11>TLM:SEQ 00123 SOL 102 RSSI -98",
    "N0CALL-11>CQ:73 DE N0CALL-11",
};
#define BPSK_N ((int)(sizeof BPSK_HEARD / sizeof BPSK_HEARD[0]))

int sbx_bpsk1200_init(int rate_hz, int centre_hz, int scrambled)
{
    (void)centre_hz;
    (void)scrambled;
    if (rate_hz != 8000 && rate_hz != 12000 && rate_hz != 16000 && rate_hz != 24000 && rate_hz != 48000)
        return -1;
    bp_on = 1;
    bp_i = 0;
    bp_start = sim_ms;
    bp_next = sim_ms + 2500;
    bp_syms = bp_frames = 0;
    return 0;
}

void sbx_bpsk1200_set_loop_bw(int hz)
{
    (void)hz;
}

void sbx_bpsk1200_reset(void)
{
    bp_i = 0;
    bp_next = sim_ms + 2500;
}

void sbx_bpsk1200_push(const int16_t *x, int n)
{
    (void)x;
    if (n > 0)
        bp_syms += (uint32_t)(n / 13);  /* about 1200 symbols a second at 16 kHz */
}

static int bp_due(void)
{
    return bp_on && bp_i < BPSK_N && (int32_t)(sim_ms - bp_next) >= 0;
}

int sbx_bpsk1200_waiting(void)
{
    return bp_due() ? 1 : 0;
}

int sbx_bpsk1200_locked(void)
{
    return bp_on && (int32_t)(sim_ms - (bp_start + 1500)) >= 0 ? 1 : 0;
}

int sbx_bpsk1200_offset_dhz(void)
{
    return 2210 - (int)((sim_ms - bp_start) / 100 % 240);        /* +221.0 Hz drifting down */
}

void sbx_bpsk1200_counts(struct sbx_bpsk1200_counts *out)
{
    out->symbols = bp_syms;
    out->frames = bp_frames;
    out->dropped = 0;
    out->locks = sbx_bpsk1200_locked() ? 1u : 0u;
}

int sbx_bpsk1200_read_frame(uint8_t *out, int cap)
{
    int n;

    if (!bp_due() || cap < 1)
        return 0;
    n = (int)strlen(BPSK_HEARD[bp_i]);
    if (n > cap)
        n = cap;
    memcpy(out, BPSK_HEARD[bp_i], (size_t)n);
    bp_i++;
    bp_frames++;
    bp_next = sim_ms + 1800;
    return n;
}

int sbx_bpsk1200_read_tnc2(char *out, int cap)
{
    int n;

    if (!bp_due() || cap < 2)
        return 0;
    n = (int)strlen(BPSK_HEARD[bp_i]);
    if (n > cap - 1)
        n = cap - 1;
    memcpy(out, BPSK_HEARD[bp_i], (size_t)n);
    out[n] = 0;
    bp_i++;
    bp_frames++;
    bp_next = sim_ms + 1800;
    return n;

/* shackbox_pktmon.h and shackbox_g3ruh.h (apps/packet): a few canned frames
 * so the PACKET monitor's MON and LINKS views show something. Made-up calls
 * (K1ABC, N0XYZ, W1ABC). No real demodulation here. */
}

static const struct {
    uint8_t kind, ftype;
    uint16_t corrected;
    const char *tnc2;
} pktmon_canned[] = {
    { SBX_PKTMON_AX25, SBX_PKTMON_FT_UI, 0, "W1ABC-9>APRS,WIDE1-1:>ShackBox packet test" },
    { SBX_PKTMON_AX25, SBX_PKTMON_FT_SABM, 0, "K1ABC>N0XYZ:" },
    { SBX_PKTMON_AX25, SBX_PKTMON_FT_UA, 0, "N0XYZ>K1ABC:" },
    { SBX_PKTMON_FX25, SBX_PKTMON_FT_I, 3, "K1ABC>N0XYZ:connected-mode data" },
    { SBX_PKTMON_IL2P, SBX_PKTMON_FT_UI, 1, "W1ABC>CQ:IL2P hello" },
};
#define PKTMON_CANNED (int)(sizeof pktmon_canned / sizeof pktmon_canned[0])
static int pktmon_served;
static struct sbx_pktmon_counts pktmon_c;

void sbx_pktmon_init(void)
{
    pktmon_served = 0;
    memset(&pktmon_c, 0, sizeof pktmon_c);
}

void sbx_pktmon_clear(void)
{
    pktmon_served = PKTMON_CANNED;
    memset(&pktmon_c, 0, sizeof pktmon_c);
}

void sbx_pktmon_push(const int16_t *x, int n)
{
    (void)x, (void)n;                   /* the canned frames are read, not demodulated */
}

int sbx_pktmon_read(char *out, int cap, struct sbx_pktmon_frame *info)
{
    int i = pktmon_served;
    int len;

    if (!out || cap <= 0 || i >= PKTMON_CANNED) {
        if (info)
            memset(info, 0, sizeof *info);
        return 0;
    }
    pktmon_served++;
    for (len = 0; len < cap - 1 && pktmon_canned[i].tnc2[len]; len++)
        out[len] = pktmon_canned[i].tnc2[len];
    out[len] = 0;
    switch (pktmon_canned[i].kind) {
    case SBX_PKTMON_FX25: pktmon_c.fx25++; break;
    case SBX_PKTMON_IL2P: pktmon_c.il2p++; break;
    default: pktmon_c.ax25++; break;
    }
    pktmon_c.corrected += pktmon_canned[i].corrected;
    if (info) {
        info->kind = pktmon_canned[i].kind;
        info->ftype = pktmon_canned[i].ftype;
        info->corrected = pktmon_canned[i].corrected;
        info->len = (uint16_t)len;
    }
    return len;
}

int sbx_pktmon_available(void)
{
    return PKTMON_CANNED - pktmon_served;
}

void sbx_pktmon_counts(struct sbx_pktmon_counts *c)
{
    if (c)
        *c = pktmon_c;
}

int sbx_g3ruh_init(int rate_hz)
{
    (void)rate_hz;
    return 0;
}

void sbx_g3ruh_reset(void) {}
void sbx_g3ruh_push(const int16_t *x, int n) { (void)x, (void)n; }
int sbx_g3ruh_waiting(void) { return 0; }
int sbx_g3ruh_read_frame(uint8_t *out, int cap) { (void)out, (void)cap; return 0; }
int sbx_g3ruh_read_tnc2(char *out, int cap)
{
    if (out && cap > 0)
        out[0] = 0;
    return 0;                           /* no 9600 in the simulator */
}

void sbx_g3ruh_status(struct sbx_g3ruh_status *out)
{
    if (out)
        memset(out, 0, sizeof *out);
}

/* ---- traffic (shackbox_traffic.h): a stand-in for MESSAGES.BIN's screen.
 * The real ICS-213 and radiogram rules are the library's; this keeps the
 * fields, builds a recognisable layout, and checks only a few required
 * fields, so the simulator can edit, build, view and check. Nothing here
 * is on the air. */
#define TR_ICS_N 18
#define TR_RG_N 17
#define TR_FLD 1024
static char tr_ics[TR_ICS_N][TR_FLD];
static char tr_rg[TR_RG_N][TR_FLD];

static int tr_set(char f[][TR_FLD], int n, uint8_t field, const char *v)
{
    if (field >= n)
        return SBX_TR_BAD_FIELD;
    if (!v)
        v = "";
    if ((int)strlen(v) >= TR_FLD)
        return SBX_TR_TEXT;
    for (const char *p = v; *p; p++)
        if ((unsigned char)*p < 0x20 && *p != '\n' && *p != '\r')
            return SBX_TR_TEXT;
    strcpy(f[field], v);
    return SBX_TR_OK;
}

static int tr_get(char f[][TR_FLD], int n, uint8_t field, char *b, uint32_t cap)
{
    int len;

    if (field >= n)
        return SBX_TR_BAD_FIELD;
    len = (int)strlen(f[field]);
    if ((uint32_t)len + 1 > cap)
        return SBX_TR_VALUE;
    strcpy(b, f[field]);
    return len;
}

void sbx_ics213_clear(void)
{
    memset(tr_ics, 0, sizeof tr_ics);
}

int sbx_ics213_set(uint8_t field, const char *value)
{
    return tr_set(tr_ics, TR_ICS_N, field, value);
}

int sbx_ics213_get(uint8_t field, char *buf, uint32_t cap)
{
    return tr_get(tr_ics, TR_ICS_N, field, buf, cap);
}

int sbx_ics213_wrap(uint8_t field, uint8_t width)
{
    (void)width;
    return field < TR_ICS_N ? SBX_TR_OK : SBX_TR_BAD_FIELD;
}

int sbx_ics213_build(uint8_t body_width, int crlf, char *buf, uint32_t cap, struct sbx_traffic_error *err)
{
    static const int need[] = { SBX_ICS_FROM_NAME, SBX_ICS_SUBJECT, SBX_ICS_DATE, SBX_ICS_TIME, SBX_ICS_MESSAGE };
    int n;

    (void)body_width;
    (void)crlf;
    if (err)
        memset(err, 0, sizeof *err);
    for (unsigned i = 0; i < sizeof need / sizeof need[0]; i++)
        if (!tr_ics[need[i]][0]) {
            if (err) {
                err->field = (uint8_t)(need[i] + 1);
                err->kind = 1;
            }
            return -1;
        }
    n = snprintf(buf, cap, "ICS-213 GENERAL MESSAGE\nTO NAME: %s\nFROM NAME: %s\nSUBJECT: %s\n"
                 "DATE: %s\nTIME: %s\nMESSAGE:\n%s\nEND MESSAGE\nEND ICS-213\n",
                 tr_ics[SBX_ICS_TO_NAME], tr_ics[SBX_ICS_FROM_NAME], tr_ics[SBX_ICS_SUBJECT],
                 tr_ics[SBX_ICS_DATE], tr_ics[SBX_ICS_TIME], tr_ics[SBX_ICS_MESSAGE]);
    return n < 0 || (uint32_t)n >= cap ? -3 : n;
}

int sbx_ics213_view(uint8_t width, int crlf, char *buf, uint32_t cap, struct sbx_traffic_error *err)
{
    (void)width;
    return sbx_ics213_build(80, crlf, buf, cap, err);
}

int sbx_ics213_parse(const uint8_t *data, uint32_t len, struct sbx_traffic_error *err)
{
    (void)data;
    (void)len;
    if (err)
        memset(err, 0, sizeof *err);
    return 0;                           /* the simulator has no card to load from */
}

void sbx_rgram_clear(void)
{
    memset(tr_rg, 0, sizeof tr_rg);
}

int sbx_rgram_set(uint8_t field, const char *value)
{
    return tr_set(tr_rg, TR_RG_N, field, value);
}

int sbx_rgram_get(uint8_t field, char *buf, uint32_t cap)
{
    return tr_get(tr_rg, TR_RG_N, field, buf, cap);
}

uint32_t sbx_rgram_count(const uint8_t *text, uint32_t len, uint8_t *arl)
{
    uint32_t groups = 0;
    int in = 0;

    if (arl)
        *arl = 0;
    for (uint32_t i = 0; i < len && text; i++) {
        int sp = text[i] == ' ' || text[i] == '\n' || text[i] == '\r' || text[i] == '\t';

        if (!sp && !in)
            groups++;
        in = !sp;
    }
    return groups;
}

void sbx_rgram_set_check(void)
{
    uint32_t g = sbx_rgram_count((const uint8_t *)tr_rg[SBX_RG_TEXT], (uint32_t)strlen(tr_rg[SBX_RG_TEXT]), 0);

    snprintf(tr_rg[SBX_RG_CHECK], TR_FLD, "%u", g);
}

uint16_t sbx_rgram_warnings(void)
{
    uint32_t g = sbx_rgram_count((const uint8_t *)tr_rg[SBX_RG_TEXT], (uint32_t)strlen(tr_rg[SBX_RG_TEXT]), 0);
    char ck[16];

    snprintf(ck, sizeof ck, "%u", g);
    return tr_rg[SBX_RG_CHECK][0] && strcmp(ck, tr_rg[SBX_RG_CHECK]) ? SBX_RG_W_CHECK_MISMATCH : 0;
}

int sbx_rgram_build(uint8_t groups_per_line, int crlf, int nr, char *buf, uint32_t cap, struct sbx_traffic_error *err)
{
    int n;

    (void)crlf;
    if (err)
        memset(err, 0, sizeof *err);
    if (groups_per_line != 5 && groups_per_line != 10)
        return -2;
    if (!tr_rg[SBX_RG_STATION][0]) {
        if (err) {
            err->field = SBX_RG_F_STATION;
            err->kind = 1;
        }
        return -1;
    }
    if (!tr_rg[SBX_RG_TEXT][0]) {
        if (err) {
            err->field = SBX_RG_F_TEXT;
            err->kind = 1;
        }
        return -1;
    }
    n = snprintf(buf, cap, "%sNR %s %s %s %s %s %s %s %s\n%s\nBT\n%s\nBT\n%s\nAR\n",
                 nr ? "" : "", tr_rg[SBX_RG_NUMBER][0] ? tr_rg[SBX_RG_NUMBER] : "1",
                 tr_rg[SBX_RG_PRECEDENCE][0] ? tr_rg[SBX_RG_PRECEDENCE] : "R",
                 tr_rg[SBX_RG_HANDLING], tr_rg[SBX_RG_STATION], tr_rg[SBX_RG_CHECK],
                 tr_rg[SBX_RG_PLACE], tr_rg[SBX_RG_TIME], tr_rg[SBX_RG_DATE],
                 tr_rg[SBX_RG_ADDRESS], tr_rg[SBX_RG_TEXT], tr_rg[SBX_RG_SIGNATURE]);
    return n < 0 || (uint32_t)n >= cap ? -3 : n;
}

int sbx_rgram_view(uint8_t width, char *buf, uint32_t cap, struct sbx_traffic_error *err)
{
    (void)width;
    return sbx_rgram_build(5, 0, 1, buf, cap, err);
}

int sbx_rgram_parse(const uint8_t *data, uint32_t len, struct sbx_traffic_error *err)
{
    (void)data;
    (void)len;
    if (err)
        memset(err, 0, sizeof *err);
    return 0;                           /* the simulator has no card to load from */
}
/* --- WWV/WWVH 100 Hz time code (apps/wwv): a canned decode, so the page
 * shows a real-looking UTC time and a live clock. 2026 day 359 (25 Dec)
 * 20:08 UTC on, DST in effect, UT1 +0.2 s, as the host test's. --- */
static int wv_on, wv_frames, wv_agree;
static uint32_t wv_next;

int sbx_wwv_rx_start(int rate_hz)
{
    if (rate_hz <= 0 || rate_hz % 100)
        return -1;
    wv_on = 1;
    wv_frames = 0;
    wv_agree = 0;
    wv_next = sim_ms + 3000;            /* the first frame after a few seconds */
    return 0;
}

void sbx_wwv_rx_stop(void)
{
    wv_on = 0;
}

void sbx_wwv_rx_push(const int16_t *x, int n)
{
    (void)x;
    (void)n;
}

int sbx_wwv_rx_state(void)
{
    if (!wv_on)
        return 0;
    return SBX_WWV_SIGNAL | (sim_ms + 1500 >= wv_next ? SBX_WWV_LOCKED : 0) | (wv_frames ? SBX_WWV_SYNCED : 0);
}

int sbx_wwv_frames(void)
{
    return wv_frames;
}

int sbx_wwv_take(struct sbx_wwv_time *out)
{
    if (!wv_on || sim_ms < wv_next)
        return 0;
    wv_next = sim_ms + 3000;            /* the next (demo pace; a real frame is a minute) */
    wv_frames++;
    if (wv_agree < 3)
        wv_agree++;
    if (out) {
        memset(out, 0, sizeof *out);
        out->year = 2026;
        out->day_of_year = 359;
        out->month = 12;
        out->day = 25;
        out->hour = 20;
        out->minute = (uint8_t)((8 + wv_frames) % 60);
        out->dst2 = 1;
        out->ut1_positive = 1;
        out->ut1_dsec = 2;
        out->confidence = 100;
        out->agree = (uint16_t)wv_agree;
        out->since_ref_ms = 59000;
        out->seq = (uint32_t)wv_frames;
    }
    return 1;
}

/* ---- the call page's receive side (drivers/call_rx.c, not in the
 * simulator: no receiver runs there) */
void call_rx_left(void)
{
}
