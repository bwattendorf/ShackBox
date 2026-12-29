/* app/net_audio.c: the microphone, PTT and loudspeaker lent to one voice
 * network at a time. Above all: while EchoLink has them AllStar cannot, and
 * the other way round, and neither's sound reaches the other. */
#include "rtos.h"
#include "lib.h"
#include "../app/net_audio.c"

struct radio_tx_state radio_tx;
void (*volatile radio_net_poll)(void);
void (*volatile radio_net_ptt)(int edge);
static int src_on, before;
void radio_src_stream(int on) { src_on = on; }
static void nt_poll_stand_in(void) { before++; }
static void nt_edge(int e) { (void)e; }

static void fill(enum na_owner who, int from, int n)
{
    static int16_t t[4096];

    for (int i = 0; i < n; i++)
        t[i] = (int16_t)(from + i);
    na_play(who, t, n);
}

int main(void)
{
    int16_t f[NA_FRAME];

    host_rtos_ticks = 1000;
    radio_net_poll = nt_poll_stand_in;
    /* nobody's: nothing is played, nothing taken */
    na_mic_sample(1);
    na_talk(1);
    CHECK(!na_talking() && !na_mic(f) && !na_voc_pull(f, 0));
    CHECK(!na_take(NA_NONE, 0));

    /* Network Terminal has the PTT: neither gets it */
    radio_net_ptt = nt_edge;
    CHECK(na_other_has(NA_ECHOLINK) && !na_take(NA_ECHOLINK, 0) && !na_take(NA_ALLSTAR, 0));
    CHECK(radio_net_ptt == nt_edge && !A);
    radio_net_ptt = 0;

    /* no memory: refused, the PTT stays the transmitter's */
    host_heap_largest = 100;
    CHECK(!na_take(NA_ECHOLINK, 0) && !radio_net_ptt && !na_owner());
    host_heap_largest = (size_t)-1;

    /* one at a time, both ways round */
    for (int turn = 0; turn < 2; turn++) {
        enum na_owner a = turn ? NA_ALLSTAR : NA_ECHOLINK, b = turn ? NA_ECHOLINK : NA_ALLSTAR;

        CHECK(na_take(a, 1920) && na_take(a, 1920) && na_owner() == a);
        CHECK(na_other_has(b) && !na_other_has(a) && !na_take(b, 0));
        CHECK(na_owner() == a);
        fill(b, 100, 2000);                     /* the other's sound: dropped */
        CHECK(!na_voc_pull(f, 0) && A->pcm_wr == A->pcm_rd);
        na_give(b);                             /* and it cannot give them away */
        CHECK(na_owner() == a && radio_net_ptt);
        fill(a, 0, 1919);                       /* gathered first */
        CHECK(!na_voc_pull(f, 0));
        fill(a, 1919, 1);
        for (int i = 0; i < 12; i++) {
            CHECK(na_voc_pull(f, 0));
            CHECK_EQ(f[0], i * NA_FRAME);
            CHECK_EQ(f[NA_FRAME - 1], i * NA_FRAME + NA_FRAME - 1);
            CHECK(i == 11 || !na_voc_pull(f, 100));     /* the speaker has enough */
        }
        CHECK(!na_voc_pull(f, 0));
        fill(a, 7, 200);                        /* what waits as it is given back is nobody's: never heard */
        na_give(a);
        CHECK(!na_owner() && !radio_net_ptt);
        host_rtos_ticks += 1000;
        CHECK(!na_voc_pull(f, 0));
        CHECK(na_take(b, 0));
        CHECK(!na_voc_pull(f, 0));
        na_give(b);
    }

    /* the PTT and the microphone */
    CHECK(na_take(NA_ECHOLINK, 1920));
    CHECK(radio_net_poll == na_radio_poll);
    na_talk(1);
    CHECK(!na_talking());                       /* never without the PTT */
    radio_net_ptt(1);
    CHECK(na_ptt());
    na_talk(1);
    radio_net_poll();
    CHECK(na_talking() && src_on && before);
    for (int i = 0; i < 6 * NA_FRAME; i++)
        na_mic_sample(1000);
    CHECK(na_mic(f) && !na_mic(f));
    fill(NA_ECHOLINK, 0, 3000);                 /* half duplex: not heard while talking */
    CHECK(!na_voc_pull(f, 0) && A->pcm_wr == A->pcm_rd);
    for (int i = 0; i < 6 * MIC_N + 600; i++)   /* nobody takes it: bounded, counted */
        na_mic_sample(1);
    CHECK(A->mic_wr - A->mic_rd <= MIC_N && na_lost() > 0);
    na_mic_flush();
    CHECK(!na_mic(f));
    radio_net_ptt(0);                           /* let go: at once */
    CHECK(!na_talking());
    na_mic_sample(5);
    CHECK(!na_mic(f));
    radio_net_poll();
    CHECK(!src_on);
    /* given back with the PTT down: the microphone off, no talk left over */
    radio_net_ptt(1);
    na_talk(1);
    radio_net_poll();
    na_give(NA_ECHOLINK);
    radio_net_poll();
    CHECK(!src_on && !na_talking() && !na_ptt() && !radio_net_ptt);

    /* over a transmission nothing is played */
    CHECK(na_take(NA_ALLSTAR, 0));
    fill(NA_ALLSTAR, 0, 480);
    radio_tx.on = 1;
    CHECK(!na_voc_pull(f, 0));
    radio_tx.on = 0;
    CHECK(!na_voc_pull(f, 0));
    for (int i = 0; i < 40; i++)
        fill(NA_ALLSTAR, 0, 640);
    CHECK(A->pcm_wr - A->pcm_rd <= PCM_N);
    CHECK_EQ(host_heap_blocks, 1);
    return check_done("test_net_audio");
}
