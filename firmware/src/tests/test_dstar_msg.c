/* D-STAR's TX message (issue #123): SET > DV My Station > TX Message,
 * saved in settings bytes 952..971, sent in the slow data of every
 * transmission and read back by our own D-STAR receiver: the mode dv_dstar
 * transmits (tx_start/tx_sample as the voc task runs it), its receiver
 * takes the air samples, and the message field it posts (call_rx_post,
 * CI_TEXT, DV_T_MSG) is the one saved. None saved (every older file): no
 * message field, as before. A hotspot key-up (dv_feed): not ours, none
 * sent. Also the cleaning (dstar_tx_msg_of). The modes are linked as on
 * the radio (Makefile, TEST_SRC_dstar_msg, as test_dv_tx_air). */
#include <stdio.h>
#include "host.h"
#include "lib.h"
#include "modes.h"
#include "dstar.h"
#include "dv_call.h"
#include "dv_feed.h"
#include "settings.h"
#include "call_rx.h"
#include "../app/dv_set.h"

#define MIC_N  (LINK_AUDIO_RATE * 2)
#define TAIL_N (LINK_AUDIO_RATE * 2)
#define AIR_N  ((MIC_N + TAIL_N) * LINK_TX_PER)
#define CI_TEXT 4                       /* drivers/callinfo.h's, as dv_call.c posts it */

struct dv_rx_seen dv_rx_seen;
static struct settings saved;
static int16_t air[AIR_N];
static char heard[64];                  /* the last DV_T_MSG posted */
static int heard_n;                     /* how many were posted */

void settings_get(struct settings *s)
{
    *s = saved;
}

int call_rx_post(int type, const uint8_t *p, int n)
{
    if (type == CI_TEXT && n >= 2 && p[1] == DV_T_MSG && n - 2 < (int)sizeof heard) {
        memcpy(heard, &p[2], (unsigned)(n - 2));
        heard[n - 2] = 0;
        heard_n++;
    }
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

/* the message saved (@m: up to 20 bytes, copied as they are) */
static void save(const char *m, int n)
{
    memset(&saved, 0, sizeof saved);
    memcpy(saved.my_call, "N0CALL", 7);
    memcpy(saved.dstar_tx_msg, m, (unsigned)n);
}

/* dv_dstar transmits: its samples to air[], as the receiver takes them; how many */
static int send(void)
{
    int n = 0, i;

    dv_dstar.tx_start();
    for (i = 0; i < MIC_N + TAIL_N; i++) {
        if (i == MIC_N)
            dv_dstar.tx_stop();
        if (!dv_dstar.tx_sample(0, &air[n]))
            break;
        n += LINK_TX_PER;
    }
    CHECK(i < MIC_N + TAIL_N);
    for (i = 0; i < n; i++)
        air[i] = (int16_t)((float)air[i] * (LINK_DEV_FULL / 32767.0f * LINK_DISC_PER_HZ));
    return n;
}

/* the receiver hears air[]'s @n samples; the message heard, spaces at the end dropped */
static const char *hear(int n)
{
    heard[0] = 0;
    heard_n = 0;
    for (int i = 0; i < n; i += 256)
        dv_dstar.rx_samples(&air[i], n - i < 256 ? n - i : 256);
    for (n = (int)strlen(heard); n > 0 && heard[n - 1] == ' '; n--)
        heard[n - 1] = 0;
    return heard;
}

/* dv_dstar transmits and receives itself, the receiver just started */
static const char *run(void)
{
    int n;

    dv_dstar.rx_start();
    n = send();
    dv_dstar.rx_start();
    return hear(n);
}

static void cleaning(void)
{
    char out[DSTAR_TX_MSG_MAX + 1];
    char in[DSTAR_TX_MSG_MAX];

    memset(in, 0, sizeof in);
    memcpy(in, "CQ ON 2M", 8);
    dstar_tx_msg_of(in, out);
    CHECK_STR(out, "CQ ON 2M");
    memcpy(in, "ABCDEFGHIJKLMNOPQRST", 20);         /* all 20, no NUL */
    dstar_tx_msg_of(in, out);
    CHECK_STR(out, "ABCDEFGHIJKLMNOPQRST");
    memset(in, ' ', sizeof in);                     /* spaces only: none */
    dstar_tx_msg_of(in, out);
    CHECK_STR(out, "");
    memset(in, 0, sizeof in);                       /* an older file: none */
    dstar_tx_msg_of(in, out);
    CHECK_STR(out, "");
    memset(in, 0, sizeof in);
    memcpy(in, "HI\x01\x7F\xFF" "73   ", 10);       /* not printable: spaces; the end's spaces dropped */
    dstar_tx_msg_of(in, out);
    CHECK_STR(out, "HI   73");
    memset(in, 0, sizeof in);
    memcpy(in, "AB\0CD", 5);                        /* a NUL ends it */
    dstar_tx_msg_of(in, out);
    CHECK_STR(out, "AB");
    for (int b = 0; b < 256; b++) {                 /* every byte: printable out, or a space */
        memset(in, b, sizeof in);
        dstar_tx_msg_of(in, out);
        CHECK(strlen(out) <= DSTAR_TX_MSG_MAX);
        for (int k = 0; out[k]; k++)
            CHECK(out[k] >= 0x20 && out[k] < 0x7F);
    }
}

static void on_air(void)
{
    save("SHACKBOX TEST 73", 16);
    CHECK_STR(run(), "SHACKBOX TEST 73");
    CHECK(heard_n >= 1);
    save("ABCDEFGHIJKLMNOPQRST", 20);               /* the whole 20 */
    CHECK_STR(run(), "ABCDEFGHIJKLMNOPQRST");
    save("", 0);                                    /* none saved: no message, as before */
    run();
    CHECK_EQ(heard_n, 0);
    save("SECOND", 6);                              /* each transmission takes it at its start */
    CHECK_STR(run(), "SECOND");
}

/* the receiver left running: a station sends the same message in every
 * transmission, and each is a call of its own with the message; one
 * without a message shows none, not the last one's */
static void again(void)
{
    int n;

    save("SAME EVERY TIME", 15);
    n = send();
    dv_dstar.rx_start();
    for (int k = 0; k < 3; k++) {
        CHECK_STR(hear(n), "SAME EVERY TIME");
        CHECK_EQ(heard_n, 1);           /* once a call, however often it is sent in it */
    }
    save("", 0);
    n = send();
    hear(n);
    CHECK_EQ(heard_n, 0);
    save("SAME EVERY TIME", 15);
    n = send();
    CHECK_STR(hear(n), "SAME EVERY TIME");
}

static int silence(int codec, uint8_t *f)
{
    (void)codec;
    (void)f;
    return 0;                           /* none: the mode sends its silence frame */
}

static void hotspot(void)
{
    static const struct dv_feed feed = { silence, "K1ABC", "", "", "", "", 0, 0, 0, 0 };

    save("OUR OWN TEXT", 12);
    dv_feed = &feed;
    run();
    dv_feed = 0;
    CHECK_EQ(heard_n, 0);               /* the network caller's transmission: not our text */
    CHECK_STR(run(), "OUR OWN TEXT");   /* ours again after */
}

int main(void)
{
    cleaning();
    on_air();
    again();
    hotspot();
    return check_done("test_dstar_msg");
}
