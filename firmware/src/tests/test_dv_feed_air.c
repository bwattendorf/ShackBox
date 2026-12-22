/* The hotspot's network -> RF transmission on the air (modes/dv_feed.h):
 * each DV mode, given the feed as the voc task gives it when tx_guard says
 * TXG_SRC_HOTSPOT keyed, sends the network's frames (not its encoder's)
 * and the network caller's IDs; its own receiver hears them back, in
 * order. With no feed (every other transmission) the same modes send the
 * radio's own IDs again. Also the RF tap (modes/dv_call.h) the relay
 * reads: begin, text, end. The modes are linked as on the radio (Makefile,
 * TEST_SRC_dv_feed_air, as test_dv_area). Call signs and IDs are
 * placeholders (N0CALL the network's caller, W1BAW the hotspot). */
#include <math.h>
#include <stdio.h>
#include "host.h"
#include "lib.h"
#include "modes.h"
#include "dv_area.h"
#include "dv_filter.h"
#include "dv_feed.h"
#include "dv_tx.h"
#include "dv_call.h"
#include "settings.h"
#include "call_rx.h"
#include "ambe.h"
#include "imbe.h"
#include "../app/dv_set.h"

#define NF     40                       /* frames fed: 800 ms */
#define MIC_N  (LINK_AUDIO_RATE * 1)
#define TAIL_N (LINK_AUDIO_RATE * 2)
#define AIR_N  ((MIC_N + TAIL_N) * LINK_TX_PER)
#define HEARD_MAX 200

struct dv_rx_seen dv_rx_seen;
static struct settings saved;
static int16_t air[AIR_N];

void settings_get(struct settings *s)
{
    *s = saved;
}

int call_rx_post(int type, const uint8_t *p, int n)
{
    return 0;
}

int dv_sql_open(int dsql, const char *ur, const char *my, int flag1)
{
    return 1;
}

void dv_set_read(int *dsql, char my[16])
{
    *dsql = 0;
    memset(my, 0, 16);
}

/* the network's frames, each unlike the others */
static uint8_t fed[NF][DV_FEED_MAX];
static int fed_n, fed_codec, fed_wrong;

static int take(int codec, uint8_t *f)
{
    if (codec != fed_codec) {
        fed_wrong++;
        return 0;
    }
    if (fed_n >= NF)
        return 0;                       /* none now: the mode's silence */
    memcpy(f, fed[fed_n++], codec == 3 ? 18 : 9);    /* IMBE (P25): 18 bytes */
    return 1;
}

/* what the receiver heard */
static uint8_t heard[HEARD_MAX][DV_FEED_MAX];
static int heard_n;

static void voice(int codec, const uint8_t *b, int n)
{
    if (heard_n < HEARD_MAX && n >= 8) {
        memset(heard[heard_n], 0, DV_FEED_MAX);
        memcpy(heard[heard_n], b, (unsigned)(n > DV_FEED_MAX ? DV_FEED_MAX : n));
        heard_n++;
    }
}

/* the tap's events */
static int tap_begin, tap_end, tap_mode;
static char texts[8][16];
static int text_n;

static void tap(int type, int a, uint32_t src, uint32_t dst, const uint8_t *d, int n)
{
    if (type == DV_TAP_BEGIN) {
        tap_begin++;
        tap_mode = a;
    } else if (type == DV_TAP_END) {
        tap_end++;
    } else if (type == DV_TAP_TEXT && text_n < 8) {
        memset(texts[text_n], 0, sizeof texts[text_n]);
        memcpy(texts[text_n], d, (unsigned)(n < 15 ? n : 15));
        text_n++;
    }
}

static int text_has(const char *s)
{
    for (int i = 0; i < text_n; i++)
        if (!strncmp(texts[i], s, strlen(s)))
            return 1;
    return 0;
}

/* the fed frames heard back, in order: how many (each @bytes compared) */
static int in_order(int bytes)
{
    int got = 0, j = 0;

    for (int i = 0; i < NF; i++)
        for (int k = j; k < heard_n; k++)
            if (!memcmp(heard[k], fed[i], (unsigned)bytes)) {
                got++;
                j = k + 1;
                break;
            }
    return got;
}

static void make_frames(int codec)
{
    for (int i = 0; i < NF; i++)
        for (int j = 0; j < 9; j++)
            fed[i][j] = (uint8_t)(i * 37 + j * 11 + 1 + codec);
    if (codec == 4)
        for (int i = 0; i < NF; i++)
            fed[i][8] = 1;              /* Codec 2: 8 bytes and 1 to play them */
    if (codec == 1)                     /* AMBE+2: whole codewords (YSF V/D 2 sends the 49 bits) */
        for (int i = 0; i < NF; i++) {
            uint8_t d49[49];

            for (int k = 0; k < 49; k++)
                d49[k] = (uint8_t)(((i * 37 + k * 11 + 1) >> (k % 5)) & 1);
            ambe_encode_frame(d49, fed[i]);
        }
    if (codec == 3) {                   /* IMBE: real frames, from its encoder (a rising tone) */
        static imbe_encoder e;
        int16_t pcm[IMBE_N];
        uint8_t first[18];
        int got = 0, skip = 1;          /* its first frame is near silence: the radio's own could match it */

        imbe_enc_init(&e);
        for (int k = 0; got < NF && k < NF + 6; k++) {
            for (int i = 0; i < IMBE_N; i++)
                pcm[i] = (int16_t)(6000.0 * sin(2 * 3.14159265 * (300.0 + 20 * k) * (k * IMBE_N + i) / 8000.0));
            if (imbe_enc_frame18(&e, pcm, skip ? first : fed[got])) {
                if (skip)
                    skip = 0;
                else
                    got++;
            }
        }
    }
    fed_n = fed_wrong = 0;
    fed_codec = codec;
}

/* mode @m transmits (fed, or not), and receives itself */
static const struct dv_heard *run(const struct dv_mode *m, int h, const struct dv_feed *feed)
{
    int n = 0, i;

    memset(&dv_heard[h], 0, sizeof dv_heard[h]);
    dv_heard[h].code = -1;
    heard_n = text_n = tap_begin = tap_end = 0;
    tap_mode = -1;
    m->rx_start();
    dv_feed = feed;                     /* as app/voc_cmd.c: before tx_start */
    m->tx_start();
    for (i = 0; i < MIC_N + TAIL_N; i++) {
        if (i == MIC_N)
            m->tx_stop();
        if (!m->tx_sample(0, &air[n]))
            break;
        n += LINK_TX_PER;
    }
    dv_feed = 0;                        /* as voc_cmd.c at the end */
    CHECK(i < MIC_N + TAIL_N);
    m->rx_start();
    for (i = 0; i < n; i++)
        air[i] = (int16_t)((float)air[i] * (LINK_DEV_FULL / 32767.0f * LINK_DISC_PER_HZ));
    for (i = 0; i < n; i += 256)
        m->rx_samples(&air[i], n - i < 256 ? n - i : 256);
    for (i = 0; i < 4 * LINK_AUDIO_RATE / 256; i++) {   /* quiet after: the call ends */
        static int16_t q[256];

        m->rx_samples(q, 256);
    }
    return &dv_heard[h];
}

int main(void)
{
    struct dv_feed f;
    const struct dv_heard *h;

    memset(&saved, 0, sizeof saved);
    memcpy(saved.my_call, "W1BAW", 6);
    saved.dmr_id = 3176424;             /* the radio's own (W1BAW's) */
    dv_voice = voice;
    dv_call_tap = tap;

    /* D-STAR: the network's AMBE frames; MY the caller, RPT1 / RPT2 ours */
    memset(&f, 0, sizeof f);
    f.take = take;
    format(f.my, sizeof f.my, "N0CALL");
    format(f.my2, sizeof f.my2, "ID51");
    format(f.rpt1, sizeof f.rpt1, "W1BAW  B");
    format(f.rpt2, sizeof f.rpt2, "W1BAW  G");
    f.cc = 0xFF;
    make_frames(2);
    run(&dv_dstar, DVF_DMR, &f);
    CHECK_EQ(fed_wrong, 0);
    CHECK_EQ(fed_n, NF);
    CHECK(in_order(9) >= NF - 1);
    CHECK(text_has("N0CALL"));
    CHECK(text_has("W1BAW  B"));
    CHECK(text_has("W1BAW  G"));
    CHECK(!text_has("DIRECT"));
    CHECK_EQ(tap_begin, 1);             /* the relay's tap saw the call */
    CHECK_EQ(tap_mode, DV_MODE_DSTAR);
    CHECK_EQ(tap_end, 1);
    /* no feed (the operator's own PTT): the radio's call, its encoder */
    make_frames(2);
    run(&dv_dstar, DVF_DMR, 0);
    CHECK_EQ(fed_n, 0);
    CHECK_EQ(in_order(9), 0);
    CHECK(text_has("W1BAW"));
    CHECK(!text_has("N0CALL"));

    /* DMR: the caller's ID, the talk group, SETUP's colour code */
    memset(&f, 0, sizeof f);
    f.take = take;
    f.src_id = 3100001;
    f.dst_id = 3100;
    f.cc = 5;
    make_frames(1);
    h = run(&dv_dmr, DVF_DMR, &f);
    CHECK_EQ(fed_wrong, 0);
    CHECK(fed_n >= NF - 3);
    CHECK(in_order(9) >= NF - 3);
    CHECK_EQ(h->code, 5);
    CHECK_EQ(h->ids, 1);
    CHECK_EQ(h->group, 1);
    CHECK_EQ(h->src, 3100001u);
    CHECK_EQ(h->dst, 3100u);
    /* a private call */
    f.priv = 1;
    f.dst_id = 3100002;
    make_frames(1);
    h = run(&dv_dmr, DVF_DMR, &f);
    CHECK_EQ(h->group, 0);
    CHECK_EQ(h->dst, 3100002u);
    /* no feed: the radio's own ID, nothing taken */
    make_frames(1);
    h = run(&dv_dmr, DVF_DMR, 0);
    CHECK_EQ(fed_n, 0);
    CHECK_EQ(h->src, 3176424u);
    CHECK_EQ(in_order(9), 0);

    /* YSF: the caller as the source */
    memset(&f, 0, sizeof f);
    f.take = take;
    format(f.my, sizeof f.my, "N0CALL");
    f.cc = 0xFF;
    make_frames(1);
    h = run(&dv_ysf, DVF_YSF, &f);
    CHECK_EQ(fed_wrong, 0);
    CHECK(fed_n >= NF - 5);
    CHECK_STR(h->src_call, "N0CALL");
    CHECK(in_order(9) >= NF - 5);
    h = run(&dv_ysf, DVF_YSF, 0);
    CHECK_STR(h->src_call, "W1BAW");

    /* M17: the caller as the source, Codec 2 frames */
    memset(&f, 0, sizeof f);
    f.take = take;
    format(f.my, sizeof f.my, "N0CALL");
    f.cc = 0xFF;
    make_frames(4);
    h = run(&dv_m17, DVF_M17, &f);
    CHECK_EQ(fed_wrong, 0);
    CHECK(fed_n >= NF - 3);
    CHECK_STR(h->src_call, "N0CALL");
    CHECK_STR(h->dst_call, "ALL");
    CHECK(in_order(8) >= NF - 3);
    CHECK_EQ(tap_begin, 1);
    h = run(&dv_m17, DVF_M17, 0);
    CHECK_STR(h->src_call, "W1BAW");

    /* P25 (the hotspot's transcoded calls, XCODE on): IMBE frames of 18
       bytes, the caller's unit ID and the talk group */
    memset(&f, 0, sizeof f);
    f.take = take;
    f.src_id = 3100001;
    f.dst_id = 3100;
    f.cc = 0xFF;
    make_frames(3);
    h = run(&dv_p25, DVF_P25, &f);
    CHECK_EQ(fed_wrong, 0);
    CHECK(fed_n >= NF - 9);             /* the last LDU may be cut */
    CHECK(in_order(18) >= NF - 9);
    CHECK_EQ(h->src, 3100001u);
    CHECK_EQ(h->dst, 3100u);
    /* a talk group too wide for P25's 16 bits, or a private call: SET's
       talk group (the fixed one while SET is locked; the saved one when
       unlocked) */
    f.dst_id = 70000;
    make_frames(3);
    h = run(&dv_p25, DVF_P25, &f);
    CHECK_EQ(h->dst, (uint32_t)DV_TX_P25_TG_FIXED);
    CHECK_EQ(h->src, 3100001u);
    saved.dvtx_p25_tg = 4242;
    CHECK_EQ(dv_tx_unlock(DVTX_P25, 1, 1), 0);
    make_frames(3);
    h = run(&dv_p25, DVF_P25, &f);
    CHECK_EQ(h->dst, 4242u);
    CHECK_EQ(h->src, 3100001u);
    /* a private call to an ID that fits in 16 bits: not a talk group, SET's */
    f.dst_id = 3100;
    f.priv = 1;
    make_frames(3);
    h = run(&dv_p25, DVF_P25, &f);
    CHECK_EQ(h->dst, 4242u);
    CHECK_EQ(h->src, 3100001u);
    f.priv = 0;                         /* and the same ID as a talk group: its own */
    make_frames(3);
    h = run(&dv_p25, DVF_P25, &f);
    CHECK_EQ(h->dst, 3100u);
    dv_tx_unlock(DVTX_P25, 0, 0);
    saved.dvtx_p25_tg = 0;
    /* no feed: the radio's own, nothing taken */
    make_frames(3);
    h = run(&dv_p25, DVF_P25, 0);
    CHECK_EQ(fed_n, 0);
    CHECK_EQ(in_order(18), 0);
    CHECK(h->src != 3100001u);
    return check_done("test_dv_feed_air");
}
