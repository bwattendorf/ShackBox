/* A picture's data sent by the mode dv_dstar as on the air (modes/dstar.c
 * dstar_tx_data, app/picfile.c pic_tx_frame) and heard by our own D-STAR
 * receiver: the header, then every byte, nothing of the microphone, the
 * end of the call. A voice transmission after it is voice again. The modes
 * are linked as on the radio (Makefile, as test_dstar_msg). */
#include <stdio.h>
#include "host.h"
#include "lib.h"
#include "modes.h"
#include "dstar.h"
#include "settings.h"
#include "call_rx.h"
#include "../app/dv_set.h"
#include "../app/picfile.h"

#define BYTES 3000
#define AIR_S 12
#define AIR_N ((AIR_S + 1) * LINK_AUDIO_RATE * LINK_TX_PER)

struct dv_rx_seen dv_rx_seen;
static int16_t air[AIR_N];
static uint8_t data[BYTES], got[BYTES + 100];
static struct pic_tx tx;
static struct pic_data pd;
static int got_n, headers, ends, ours, asked, fast, frames;
static int talk_from, talk_to = -1, sent_n, simple, voices, resent;     /* the PTT held in these frames */
static uint8_t voice[AIR_S * 50 + 50][9], heard[AIR_S * 50 + 50][9];

void settings_get(struct settings *s)
{
    memset(s, 0, sizeof *s);
    memcpy(s->my_call, "N0CALL", 7);
    memcpy(s->dstar_tx_msg, "NOT IN A PICTURE", 16);
}

int call_rx_post(int type, const uint8_t *p, int n) { return 0; }
int dv_sql_open(int dsql, const char *ur, const char *my, int flag1) { return 1; }
void dv_set_read(int *dsql, char my[16])
{
    *dsql = 0;
    memset(my, 0, 16);
}

static int source(const uint8_t silence[9], uint8_t *f)
{
    asked++;
    if (ours && f) {
        uint8_t slow[3] = { f[9], f[10], f[11] };

        tx.talk = sent_n >= talk_from && sent_n < talk_to;
        if (sent_n < AIR_S * 50)
            memcpy(voice[sent_n], tx.talk ? f : silence, 9);
        sent_n++;
        pic_tx_frame(&tx, tx.talk ? f : silence, f);
        if (tx.over)
            memcpy(f + 9, slow, 3);
    }
    return ours;
}

static void tap(int what, const uint8_t *p, int n)
{
    if (what == DSTAR_TAP_BEGIN)
        pic_data_reset(&pd);
    headers += what == DSTAR_TAP_HEADER && p[0] && !memcmp(p + 1 + 27, "N0CALL  ", 8) && !memcmp(p + 1 + 19, "CQCQCQ  ", 8);
    ends += what == DSTAR_TAP_END;
    if (what != DSTAR_TAP_FRAME)
        return;
    if (frames < AIR_S * 50)
        memcpy(heard[frames], p + 1, 9);
    frames++;
    switch (pic_data_frame(&pd, p[0], p + 1)) {
    case PIC_D_FAST:
    case PIC_D_SIMPLE:
        if (pd.out_n <= 5 && pd.slow[0] >> 4 == 3)
            simple++;
        else
            fast++;
        for (int i = 0; i < pd.out_n && got_n < (int)sizeof got; i++)
            got[got_n++] = pd.out[i];
        break;
    case PIC_D_OTHER:
        resent += pd.slow[0] >> 4 == 5;
    }
}

/* sent and heard; @most: samples of the microphone before it is let go */
static void run(int most)
{
    int n = 0, i;

    got_n = headers = ends = fast = frames = sent_n = simple = voices = resent = 0;
    dv_dstar.tx_start();
    for (i = 0; i < AIR_S * LINK_AUDIO_RATE; i++) {
        if (i == most || (ours && tx.done && sent_n >= talk_to))
            dv_dstar.tx_stop();
        if (!dv_dstar.tx_sample((int16_t)(i * 977), &air[n]))
            break;
        n += LINK_TX_PER;
    }
    CHECK(i < AIR_S * LINK_AUDIO_RATE);
    for (i = 0; i < n; i++)
        air[i] = (int16_t)((float)air[i] * (LINK_DEV_FULL / 32767.0f * LINK_DISC_PER_HZ));
    memset(&air[n], 0, LINK_AUDIO_RATE * LINK_TX_PER * sizeof air[0]);  /* a second after it: its end noticed */
    n += LINK_AUDIO_RATE * LINK_TX_PER;
    dv_dstar.rx_start();
    for (i = 0; i < n; i += 256)
        dv_dstar.rx_samples(&air[i], n - i < 256 ? n - i : 256);
}

int main(void)
{
    for (int i = 0; i < BYTES; i++)
        data[i] = (uint8_t)(i * 31 + i / 256);
    dstar_tap = tap;
    dstar_tx_data = source;
    ours = 1;
    pic_tx_begin(&tx, data, BYTES);
    run(-1);
    CHECK_EQ(got_n, BYTES);
    CHECK_EQ(memcmp(got, data, BYTES), 0);
    CHECK_EQ(pd.simple_bytes, 0);
    CHECK_EQ(simple, 0);
    CHECK_EQ(pd.bad_blocks, 0);
    CHECK_EQ(headers, 1);
    CHECK_EQ(ends, 1);
    CHECK(frames >= (int)pic_tx_frames(BYTES) - 1 && frames <= (int)pic_tx_frames(BYTES) + 2);
    /* the PTT held for a while: the encoder's voice in those frames, the
       picture beside it, whole; then held past its end */
    for (int k = 0; k < 2; k++) {
        talk_from = 60;
        talk_to = k ? 560 : 201;
        pic_tx_begin(&tx, data, k ? 1100 : BYTES);
        run(-1);
        CHECK_EQ(got_n, k ? 1100 : BYTES);
        CHECK_EQ(memcmp(got, data, (size_t)got_n), 0);
        CHECK_EQ(pd.bad_blocks, 0);
        CHECK(k ? headers >= 1 : headers == 1);
        CHECK_EQ(ends, 1);
        CHECK(simple > 50);
        CHECK(fast > 20);
        for (int i = talk_from + 2; i < talk_to - 2 && i < frames; i++)
            voices += !memcmp(voice[i], heard[i], 9);
        CHECK_EQ(voices, talk_to - talk_from - 4);
        CHECK(k ? resent > 9 : !resent);        /* our header again once it is over */
    }
    talk_to = -1;
    /* stopped half way: the call ends all the same */
    pic_tx_begin(&tx, data, BYTES);
    run(LINK_AUDIO_RATE);
    CHECK(got_n > 300 && got_n < 1000);
    CHECK_EQ(memcmp(got, data, (size_t)got_n), 0);
    CHECK_EQ(ends, 1);
    /* not ours: voice, asked at the start only */
    ours = 0;
    asked = 0;
    run(LINK_AUDIO_RATE * 2);
    CHECK_EQ(asked, 1);
    CHECK_EQ(fast, 0);
    CHECK(frames > 95);
    CHECK(headers >= 1);                /* again in its slow data */
    dstar_tx_data = 0;
    run(LINK_AUDIO_RATE);
    CHECK(frames > 45 && !fast);
    return check_done("test_dstar_pic");
}
