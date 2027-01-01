/* D-STAR (DV, GMSK 4800 bit/s) on the ARM: the receiver that was the
 * SHARC's (dsp/dv/rx_dstar.c, as OpenDMR's dstar_radio.c) and a
 * transmitter.
 *
 * Receiving: the discriminator at 24 kHz into dstar_demod.c (5 samples a
 * bit), dstar_core.c the radio header and the voice frames (AMBE + slow
 * data), each AMBE frame to the vocoder (modes.h dv_voice, codec 2:
 * D-STAR's AMBE 3600x2400). The calls, as dstar_radio.c follows them:
 *   - a call starts with a radio header whose P_FCS is right, or late,
 *     with voice frames: at the data sync's frame when that sync was
 *     right, or at once when the frame after an exact data sync needed at
 *     most one correction;
 *   - every voice frame of a call is played;
 *   - it is over with the end pattern, when the syncs are lost, or with
 *     no frame for CALL_TIMEOUT.
 *
 * Transmitting, as OpenDMR's dstar_radio.c: TX_LEAD bits of bit sync
 * (1010...), the frame sync, the radio header (MY TX_MY1, YOUR CQCQCQ,
 * DIRECT both repeaters), then a voice frame every 20 ms: the transmit
 * audio at 8 kHz through vocoder/ambe_enc.c's D-STAR encoder, the slow
 * data with the header resent and the data sync every 21st frame. A frame
 * not encoded when its bits are due: D-STAR's silence (underruns). The
 * bits through txmod.c's GMSK (BT 0.5, +-1200 Hz), at 24 kHz. The end
 * (tx_stop(), as dstar_radio.c): the audio no longer encoded, the frames
 * queued sent, then the end pattern. */
#include <string.h>
#include "modes.h"
#include "dstar.h"
#include "dstar_core.h"
#include "dstar_demod.h"
#include "dv_call.h"
#include "txmod.h"
#include "ambe.h"
#include "../app/dv_set.h"
#include "settings.h"
#include "dv_area.h"
#include "../app/dr.h"
#include "shackbox_dstar.h"
#include "dv_feed.h"

#define RATE LINK_RATE
#define CALL_TIMEOUT (300 * (RATE / 1000))     /* samples: 15 frames (dstar_radio.c's) */

#if RATE != 5 * 4800
#error "dstar_demod.c takes 5 samples a bit"
#endif

struct dstar_stats dstar_stats;
void (*dstar_tap)(int what, const uint8_t *p, int n);
int (*dstar_tx_ur)(char ur[9]);
int (*dstar_tx_pos)(const struct settings *s, char *out);
int (*dstar_tx_data)(const uint8_t silence[9], uint8_t *f);

/* ---- receiving ---- */

static dstar_demod *const demod = &dv_area.dstar.demod;   /* dv_area.h */
static dstar_rx drx;
static int active;              /* a call is played */
static int header_seen;         /* this transmission's header received */
static uint32_t now;            /* samples since the start */
static uint32_t last_frame;     /* now at the call's last frame */
static char sent[6][DSTAR_MSG_LEN + 1]; /* the fields sent, DV_T_SRC .. DV_T_MSG */
/* SET > DV Set's digital squelch (app/dv_set.h): 1 the call's voice
 * frames are played; with CSQL 0 until a header says the call is for us */
static int open_sql;
static int flags_seen;          /* this call's BK, EMR counted */
/* [ShackBox] positions in the slow data (dprs.h): the receiver, the gaps
 * it was told of, the ring (dstar.h) */
static dprs_rx dprs;
static uint32_t gaps_seen;
static struct dprs_pos pos_ring[DSTAR_POS_N];
static volatile uint32_t pos_seq;

static int same_pos(const struct dprs_pos *a, const struct dprs_pos *b)
{
    return a->lat_e6 == b->lat_e6 && a->lon_e6 == b->lon_e6 && !strcmp(a->call, b->call);
}

static void pos_put(const struct dprs_pos *p)
{
    if (pos_seq && same_pos(&pos_ring[(pos_seq - 1) % DSTAR_POS_N], p))
        return;                         /* sent again and again while PTT is held */
    pos_ring[pos_seq % DSTAR_POS_N] = *p;
    __asm__ volatile("" ::: "memory");  /* the entry in place before the count */
    pos_seq++;
}

uint32_t dstar_pos_seq(void)
{
    return pos_seq;
}

int dstar_pos_get(uint32_t i, struct dprs_pos *out)
{
    uint32_t seq = pos_seq;

    if (i >= seq || seq - i > DSTAR_POS_N)
        return -1;
    __asm__ volatile("" ::: "memory");
    *out = pos_ring[i % DSTAR_POS_N];
    __asm__ volatile("" ::: "memory");
    /* entry i + DSTAR_POS_N is written while the count is i + DSTAR_POS_N:
     * the copy is good if the count has not got there */
    return pos_seq - i < DSTAR_POS_N ? 0 : -1;
}

void dstar_pos_clear(void)
{
    pos_seq = 0;
}

const dprs_rx *dstar_dprs(void)
{
    return &dprs;
}

int dstar_pos_text(const char *my_call, const char *text)
{
    static dprs_rx d;                   /* its own: a call being received is left alone */
    static char s[4 * DPRS_LINE];
    struct dprs_pos p;
    int len = 0, taken = 0;

    dprs_init(&d);
    for (; *text && len < (int)sizeof s - 1; text++)
        s[len++] = *text == '\n' ? '\r' : *text;
    if (len && s[len - 1] != '\r')
        s[len++] = '\r';
    for (int i = 0; i < len; i += 5) {  /* blocks of 5 characters, the last shorter */
        uint8_t blk[6];
        int n = len - i < 5 ? len - i : 5;

        blk[0] = (uint8_t)(0x30 | n);
        memcpy(&blk[1], &s[i], (unsigned)n);
        if (dprs_block(&d, blk, my_call, &p)) {
            pos_put(&p);
            taken++;
        }
    }
    return taken;
}

/* the header's MY call, cut at its first space ("" if none was read), as
 * the world map names a D-STAR call (world_feed.c) */
static void header_call(char out[DPRS_CALL])
{
    int i = 0;

    if (drx.header_ok)
        for (; i < 8 && i < DPRS_CALL - 1 && drx.header[DSTAR_H_MY1 + i] > ' ' &&
               drx.header[DSTAR_H_MY1 + i] < 0x7F; i++)
            out[i] = (char)drx.header[DSTAR_H_MY1 + i];
    out[i] = 0;
}

/* the digital squelch for a header's UR @ur, flag byte 1 @f1 (@ur NULL:
 * none read yet) */
static int sql_open(const char *ur, int f1)
{
    int dsql;
    char my[16];

    dv_set_read(&dsql, my);
    if (dsql == DV_DSQL_OFF)
        return 1;
    return ur && dv_sql_open(dsql, ur, my, f1);
}

static void call_begin(void)
{
    if (!active) {
        active = 1;
        dstar_stats.calls++;
        memset(sent, 0, sizeof sent);
        open_sql = sql_open(0, 0);      /* CSQL: shut until a header is read */
        if (!open_sql)
            dv_rx_seen.muted_calls++;   /* taken back if it opens */
        flags_seen = 0;
        dv_call_begin(DV_MODE_DSTAR);
        if (dstar_tap)
            dstar_tap(DSTAR_TAP_BEGIN, 0, 0);
    }
    last_frame = now;
}

static void call_end(void)
{
    if (active) {
        active = 0;
        dv_call_end();
        if (dstar_tap)
            dstar_tap(DSTAR_TAP_END, 0, 0);
    }
}

/* a field to the display, when it changed */
static void field(int f, const char *v)
{
    char *was = sent[f - DV_T_SRC];
    int n = (int)strlen(v);

    if (!strcmp(v, was))
        return;
    if (n > DSTAR_MSG_LEN)
        n = DSTAR_MSG_LEN;
    memcpy(was, v, (unsigned)n);
    was[n] = 0;
    dv_call_text(f, v, n);
}

/* the header's callsigns (received, or resent in the slow data), as
 * OpenDMR's dstar_radio.c takes them */
static void take_header(void)
{
    char c[9];
    int f1 = drx.header[DSTAR_H_FLAGS];

    if (!active)
        return;
    dv_rx_seen.headers++;
    dv_rx_seen.flag1 = (uint8_t)f1;
    if (!(flags_seen & DV_FLAG_BK) && (f1 & DV_FLAG_BK))
        dv_rx_seen.bk++;
    if (!(flags_seen & DV_FLAG_EMR) && (f1 & DV_FLAG_EMR))
        dv_rx_seen.emr++;
    flags_seen |= f1 & (DV_FLAG_BK | DV_FLAG_EMR);
    if (!open_sql) {
        dstar_field(&drx.header[DSTAR_H_YOUR], 8, c);
        if (sql_open(c, f1)) {
            open_sql = 1;
            if (dv_rx_seen.muted_calls)
                dv_rx_seen.muted_calls--;       /* not kept quiet after all */
        }
    }
    if (dstar_tap) {
        uint8_t h[1 + DSTAR_HEADER_BYTES];

        h[0] = drx.header_ok;
        memcpy(&h[1], drx.header, DSTAR_HEADER_BYTES);
        dstar_tap(DSTAR_TAP_HEADER, h, sizeof h);
    }
    dstar_field(&drx.header[DSTAR_H_MY1], 8, c);
    field(DV_T_SRC, c);
    dstar_field(&drx.header[DSTAR_H_MY2], 4, c);
    field(DV_T_SFX, c);
    dstar_field(&drx.header[DSTAR_H_YOUR], 8, c);
    field(DV_T_DST, c);
    dstar_field(&drx.header[DSTAR_H_RPT1], 8, c);
    field(DV_T_RPT1, c);
    dstar_field(&drx.header[DSTAR_H_RPT2], 8, c);
    field(DV_T_RPT2, c);
}

static void on_voice(void)
{
    int n = (drx.voice_n + 20) % 21;    /* the frame just in (0: the one with the data sync) */

    if (drx.gaps != gaps_seen) {        /* frames lost: the slow data has a hole */
        gaps_seen = drx.gaps;
        dprs_gap(&dprs);
    }
    if (!active) {
        /* late entry (dstar_radio.c): noise matches a data sync within a
         * bit every ~10 s, so the frames found that way wait for the next
         * sync, unless that sync was exact and the first frame's AMBE
         * needed at most one correction */
        uint8_t d49[49];
        int sure = n == 1 && drx.late_sync_errors == 0 && ambe_dstar_decode_frame(drx.voice, d49) <= 1;

        if (!header_seen && !(n == 0 && drx.sync_ok) && !sure) {
            if (drx.block_new)
                dprs_gap(&dprs);        /* its slow data not taken */
            return;
        }
        call_begin();
        if (drx.header_ok)              /* resent in the slow data before */
            take_header();
    }
    last_frame = now;
    if (dstar_tap) {                    /* the frame as it came: drx.buf is still its 96 bits */
        uint8_t f[1 + DSTAR_FRAME_BITS / 8];

        f[0] = (uint8_t)n;
        memcpy(&f[1], drx.buf, DSTAR_FRAME_BITS / 8);
        dstar_tap(DSTAR_TAP_FRAME, f, sizeof f);
    }
    if (!open_sql)
        dv_rx_seen.muted_frames++;      /* CSQL shut: not played */
    else if (dv_voice)
        dv_voice(2, drx.voice, 9);
    dstar_stats.voice++;
    if (drx.header_resent)
        take_header();
    if (drx.msg_new)
        field(DV_T_MSG, drx.msg);
    if (drx.block_new) {                /* a position in the GPS slow data: to the ring */
        char my[DPRS_CALL];
        struct dprs_pos p;

        header_call(my);
        if (dprs_block(&dprs, drx.block, my, &p))
            pos_put(&p);
    }
}

static void on_bit(void *ctx, int bit)
{
    (void)ctx;
    if (bit == DSTAR_DEMOD_LOST) {
        dstar_rx_reset(&drx);
        header_seen = 0;
        dprs_reset(&dprs);
        return;
    }
    switch (dstar_rx_bit(&drx, bit)) {
    case DSTAR_RX_HEADER:
        dprs_reset(&dprs);              /* a new transmission */
        dstar_stats.headers++;
        if (!drx.header_ok)
            dstar_stats.headers_bad++;
        header_seen = drx.header_ok;
        if (drx.header_ok) {
            call_begin();
            take_header();
        }
        break;
    case DSTAR_RX_VOICE:
        on_voice();
        break;
    case DSTAR_RX_END:
    case DSTAR_RX_LOST:
        header_seen = 0;
        dprs_reset(&dprs);
        call_end();
        break;
    default:
        break;
    }
}

static void dstar_rx_start(void)
{
    dstar_demod_init(demod, on_bit, NULL);
    dstar_rx_init(&drx);
    dprs_init(&dprs);
    gaps_seen = 0;
    call_end();
    header_seen = 0;
    now = last_frame = 0;
}

static void dstar_rx_samples(const int16_t *x, int n)
{
    dstar_demod_samples(demod, x, n);
    now += (uint32_t)n;
    dstar_stats.syncs = demod->syncs;
    dstar_stats.lost = demod->lost;
    dstar_stats.syncs_missed = drx.syncs_missed;
    if (active && now - last_frame >= CALL_TIMEOUT)
        call_end();
    dv_call_tick(now / (RATE / 1000));
}

/* ---- transmitting ---- */

#define TX_LEAD 64              /* bits of bit sync (dstar_radio.c's) */
#define QN 12                   /* AMBE frames queued at most */

static struct txmod mod;
static ambe_encoder *const enc = &dv_area.dstar.enc;
static uint8_t header[DSTAR_HEADER_BYTES];
static uint8_t bits[TX_LEAD + DSTAR_SYNC_BITS + DSTAR_HEADER_BITS];     /* being sent, a bit a byte */
static int bit_n, bit_i;        /* how many, the next */
static uint32_t frames;         /* voice frames begun (the slow data's count) */
static int ending, done;        /* tx_stop() asked; the end pattern sent */
static int end;                 /* bits is the end pattern */
static uint8_t silence[9];      /* D-STAR's silence frame (the encoder's) */
static int16_t pcm[AMBE_N];
static int nin;
static uint8_t queue[QN][9];
static int q_rd, q_n;
static int data_tx;             /* this transmission is data (dstar_tx_data) */

static char tx_msg[DSTAR_TX_MSG_MAX + 1];  /* this transmission's message ("" none: dstar_tx_start) */
static char tx_pos[DPRS_TX_MAX + 1];       /* and its D-PRS line, @tx_pos_n characters (0 none) */
static int tx_pos_n;

void dstar_tx_msg_of(const char saved[DSTAR_TX_MSG_MAX], char out[DSTAR_TX_MSG_MAX + 1])
{
    int n = 0;

    while (n < DSTAR_TX_MSG_MAX && saved[n]) {
        int c = saved[n] & 0xFF;

        out[n++] = (char)(c >= 0x20 && c < 0x7F ? c : ' ');
    }
    while (n > 0 && out[n - 1] == ' ')
        n--;
    out[n] = 0;
}

/* the next voice frame's 96 bits: its AMBE (queued, or silence) and slow data */
static void voice_frame(void)
{
    uint8_t f[12];

    if (data_tx) {
        while (q_n > 1) {               /* those of the header's time: late */
            q_rd = (q_rd + 1) % QN;
            q_n--;
        }
        memcpy(f, q_n ? queue[q_rd] : silence, 9);
        if (q_n) {
            q_rd = (q_rd + 1) % QN;
            q_n--;
        }
        dstar_tx_slow_data(header, "", frames, &f[9]);
        if (!dstar_tx_data(silence, f))
            memcpy(f, silence, 9);      /* no longer one: never the encoder's */
        dstar_bits_of(f, 12, bits);
        bit_n = DSTAR_FRAME_BITS;
        bit_i = 0;
        frames++;
        dstar_stats.tx_frames++;
        return;
    }
    if (q_n) {
        memcpy(f, queue[q_rd], 9);
        q_rd = (q_rd + 1) % QN;
        q_n--;
    } else {
        memcpy(f, silence, 9);
        dstar_stats.underruns++;
    }
    if (!tx_pos_n || !dstar_tx_slow_text(tx_pos, tx_pos_n, frames, &f[9]))
        dstar_tx_slow_data(header, tx_msg, frames, &f[9]); /* SET > DV My Station > TX Message */
    dstar_bits_of(f, 12, bits);
    bit_n = DSTAR_FRAME_BITS;
    bit_i = 0;
    frames++;
    dstar_stats.tx_frames++;
}

/* the next bit as +-1; 0 nothing more (the end pattern sent) */
static float next_bit(void)
{
    if (done)
        return 0.0f;
    if (bit_i == bit_n) {
        if (end) {                      /* the end pattern was the last */
            done = 1;
            return 0.0f;
        }
        if (ending && (!q_n || data_tx)) {      /* nothing queued: the end */
            memcpy(bits, dstar_end_pattern, DSTAR_END_BITS);
            bit_n = DSTAR_END_BITS;
            bit_i = 0;
            end = 1;
        } else {
            voice_frame();
        }
    }
    return bits[bit_i++] ? 1.0f : -1.0f;
}

static void dstar_tx_start(void)
{
    int16_t zero[AMBE_N];
    int n = 0;

    txmod_gmsk(&mod, RATE, 4800, 0.5f, 1200.0f);
    ambe_enc_init_dstar(enc);
    memset(zero, 0, sizeof zero);
    for (int i = 0; i <= AMBE_ENC_DELAY; i++)   /* the silence frame, for underruns */
        ambe_enc_frame(enc, zero, silence);
    ambe_enc_init_dstar(enc);
    nin = 0;
    q_rd = q_n = 0;
    {
        struct settings s;              /* who we are: SET > My Station (MY1, MY2) */
        char ur[9], rpt1[9], rpt2[9];

        settings_get(&s);
        /* the route MENU > DV > CS / DR keep (app/dr.h): a repeater route was
           checked before keying (menu_ui_tx_missing, dr_tx_block); one the
           library will not make goes as simplex CQ, as before */
        dr_fields(s.dv_ur, s.dv_r1, s.dv_r2, ur, rpt1, rpt2);
        if (dstar_tx_ur)
            dstar_tx_ur(ur);            /* a reply (app/dv_send.c): to the caller; RPT1/2 as DR has them */
        if (!sbx_dstar_header(s.my_call, s.my_note, ur, rpt1, rpt2, header))
            dstar_header_make(header, s.my_call, s.my_note, "CQCQCQ", "DIRECT", "DIRECT");
        dstar_tx_msg_of(s.dstar_tx_msg, tx_msg);   /* the TX message, as saved now */
        tx_pos_n = dstar_tx_pos && !dv_feed ? dstar_tx_pos(&s, tx_pos) : 0;     /* our position, if chosen */
        if (dv_feed) {                  /* the hotspot (dv_feed.h): the network's caller, through us */
            dstar_header_make(header, dv_feed->my[0] ? dv_feed->my : s.my_call, dv_feed->my2, "CQCQCQ",
                              dv_feed->rpt1[0] ? dv_feed->rpt1 : "DIRECT", dv_feed->rpt2[0] ? dv_feed->rpt2 : "DIRECT");
            tx_msg[0] = 0;              /* the caller's transmission: not our text */
        }
    }
    for (; n < TX_LEAD; n++)
        bits[n] = (uint8_t)!(n & 1);    /* 1010... */
    memcpy(&bits[n], dstar_frame_sync, DSTAR_SYNC_BITS);
    n += DSTAR_SYNC_BITS;
    dstar_header_encode(header, &bits[n]);
    bit_n = n + DSTAR_HEADER_BITS;
    bit_i = 0;
    frames = 0;
    ending = done = end = 0;
    data_tx = dstar_tx_data && dstar_tx_data(silence, 0);
    dstar_stats.tx_starts++;
}

static void dstar_tx_stop(void)
{
    ending = 1;
}

/* a sample of the audio into the encoder; its frames into the queue */
static void encode(int16_t mic)
{
    if (dv_feed) {                      /* the hotspot's frames, not the encoder's (dv_feed.h) */
        uint8_t f[9];

        if (dv_feed_step(&nin, 2, f) && q_n < QN) {
            memcpy(queue[(q_rd + q_n) % QN], f, 9);
            q_n++;
        }
        return;
    }
    pcm[nin++] = mic;
    if (nin == AMBE_N) {
        uint8_t f[9];

        nin = 0;
        if (ambe_enc_frame(enc, pcm, f) && q_n < QN) {
            memcpy(queue[(q_rd + q_n) % QN], f, 9);
            q_n++;
        }
    }
}

static int dstar_tx_sample(int16_t mic, int16_t out[LINK_TX_PER])
{
    int a = mic < 0 ? -mic : mic;

    if (a > dstar_stats.tx_peak)
        dstar_stats.tx_peak = a;
    if (!ending)                        /* the audio after the end: not sent */
        encode(mic);
    for (int i = 0; i < LINK_TX_PER; i++) {
        float hz = txmod_sample(&mod, next_bit);
        int d = (int)(hz * (32767.0f / LINK_DEV_FULL));

        out[i] = (int16_t)(d > 32767 ? 32767 : d < -32767 ? -32767 : d);
    }
    return !done;
}

const struct dv_mode dv_dstar = {
    "D-STAR", dstar_rx_start, dstar_rx_samples, dstar_tx_start, dstar_tx_sample, dstar_tx_stop, 0, 0     /* tx_per, tx_step: LINK_TX_PER, LINK_STEP */
};
