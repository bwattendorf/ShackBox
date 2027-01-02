/* YSF's Voice FR mode received: a call made here as Yaesu's document has
 * it (4.4: header, the sub header FT 1 FN 0 with two voice frames, then
 * frames of five), modulated as the radio's transmitter modulates YSF, and
 * given to dv_ysf's receiver. Every voice frame has to come out for the
 * vocoder's IMBE, in order, and the call signs from the header.
 *
 * The bit order inside a voice frame is P25's here and in the receiver:
 * this test can not tell whether a Yaesu radio's is. */
#include <math.h>
#include <stdio.h>
#include "host.h"
#include "../modes/ysf_core.c"
#include "modes.h"
#include "dv_call.h"
#include "dv_filter.h"
#include "imbe.h"
#include "settings.h"
#include "txmod.h"
#include "ysf.h"
#include "../app/dv_set.h"

#define FRAMES 8                        /* after the sub header */
#define VOICES (2 + 5 * FRAMES)

struct dv_rx_seen dv_rx_seen;

void settings_get(struct settings *s)
{
    memset(s, 0, sizeof *s);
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

static uint8_t said[VOICES][18], heard[2 * VOICES][18];
static int heard_n, other;

static void voice(int codec, const uint8_t *b, int n)
{
    if (codec != 3 || n != 18 || heard_n >= 2 * VOICES) {
        other++;
        return;
    }
    memcpy(heard[heard_n++], b, 18);
}

static uint8_t air[200 + (FRAMES + 3) * YSF_FRAME_DIBITS];
static int air_n, air_i;

static float next_symbol(void)
{
    static const float level[4] = { 1.0f, 3.0f, -1.0f, -3.0f };

    return air_i < air_n ? level[air[air_i++] & 3] : 0.0f;
}

/* a Voice FR frame: the FICH, then @v's voice frames from place @from */
static void fr_frame(int ft, int fn, int from, uint8_t v[][18], int dgid)
{
    uint8_t *f = air + air_n;
    ysf_fich_t h;

    memset(&h, 0, sizeof h);
    h.fi = YSF_FI_CC;
    h.cs = 2;
    h.dt = YSF_DT_VFR;
    h.ft = (uint8_t)ft;
    h.fn = (uint8_t)fn;
    h.sc = (uint8_t)dgid;
    memset(f, 0, YSF_FRAME_DIBITS);
    put_sync(f);
    fich_put(&h, f);
    for (int j = from; j < 5; j++)
        p25_imbe_interleave(v[j - from], f + FICH_END + 72 * j);
    air_n += YSF_FRAME_DIBITS;
}

static void call(int header, int dgid)
{
    static int16_t x[256];
    struct txmod m;
    ysf_fich_t h;
    int k = 2;

    memset(&h, 0, sizeof h);
    h.cs = 2;
    h.dt = YSF_DT_VFR;
    h.sc = (uint8_t)dgid;
    ysf_tx_preamble(air, 200);
    air_n = 200;
    air_i = 0;
    if (header) {
        ysf_tx_hc_tc(&h, YSF_FI_HC, "**********", "N0CALL", air + air_n);
        air_n += YSF_FRAME_DIBITS;
        fr_frame(1, 0, 3, said, dgid);
    }
    for (int i = 0; i < FRAMES; i++, k += 5)
        fr_frame(0, 0, 0, said + k, dgid);
    ysf_tx_hc_tc(&h, YSF_FI_TC, "**********", "N0CALL", air + air_n);
    air_n += YSF_FRAME_DIBITS;

    memset(&dv_heard[DVF_YSF], 0, sizeof dv_heard[DVF_YSF]);
    memset(&ysf_stats, 0, sizeof ysf_stats);
    heard_n = other = 0;
    dv_ysf.rx_start();
    CHECK_EQ(txmod_rrc(&m, LINK_RATE, 4800, 0.2f, 900.0f), 0);
    for (int n = 0; n < (air_n + 400) * (LINK_RATE / 4800); n += 256) {
        for (int i = 0; i < 256; i++)
            x[i] = (int16_t)(txmod_sample(&m, next_symbol) * LINK_DISC_PER_HZ);
        dv_ysf.rx_samples(x, 256);
    }
}

static int in_order(int from)
{
    int j = 0, got = 0;

    for (int i = from; i < VOICES; i++)
        for (int k = j; k < heard_n; k++)
            if (!memcmp(heard[k], said[i], 18)) {
                got++;
                j = k + 1;
                break;
            }
    return got;
}

int main(void)
{
    static imbe_encoder e;
    int16_t pcm[IMBE_N];
    int got = 0;

    imbe_enc_init(&e);                  /* real voice frames: a rising tone */
    for (int k = 0; got < VOICES && k < VOICES + 8; k++) {
        for (int i = 0; i < IMBE_N; i++)
            pcm[i] = (int16_t)(6000.0 * sin(2 * 3.14159265 * (300.0 + 20 * k) * (k * IMBE_N + i) / 8000.0));
        got += imbe_enc_frame18(&e, pcm, said[got]) != 0;
    }
    CHECK_EQ(got, VOICES);
    dv_voice = voice;

    call(1, 0);
    CHECK_EQ(in_order(0), VOICES);
    CHECK_EQ(heard_n, VOICES);          /* nothing of the sub header's call signs as voice */
    CHECK_EQ(other, 0);
    CHECK_EQ(ysf_stats.vfr, VOICES);
    CHECK_EQ(ysf_stats.vfr_err, 0);
    CHECK_EQ(ysf_stats.calls, 1);
    CHECK_STR(dv_heard[DVF_YSF].src_call, "N0CALL");

    /* joined late: no header */
    call(0, 0);
    CHECK_EQ(in_order(2), VOICES - 2);
    CHECK_EQ(ysf_stats.calls, 1);

    /* another DG-ID than the one asked for: silent */
    dv_filter.ysf_dgid = 5;
    call(1, 7);
    CHECK_EQ(heard_n, 0);
    call(1, 5);
    CHECK_EQ(heard_n, VOICES);
    return check_done("test_ysf_fr");
}
