/* A whole over of DMR through a repeater, on the PC: the radio's receiver and
 * transmitter (modes/dmr.c), the rules (dmr_rpt.c, dmr_rptx.c), the two
 * tasks and their delays in between, and a made-up repeater whose signal is
 * made here. What goes on the air is looked at sample by sample: our
 * timeslot alone, never the other, nothing over another's call, and it is
 * received again. */
#include <math.h>
#include <stdio.h>
#include "host.h"
#include "../modes/dmr.c"
#include "call_rx.h"
#include "../app/dv_set.h"

struct dv_rx_seen dv_rx_seen;
static struct settings saved;
void settings_get(struct settings *s) { *s = saved; }
int dv_sql_open(int dsql, const char *ur, const char *my, int flag1) { return 1; }
void dv_set_read(int *dsql, char my[16]) { *dsql = 0; memset(my, 0, 16); }
int call_rx_post(int type, const uint8_t *p, int n) { return 1; }

#define SEC   24000
#define LEN   (12 * SEC)
#define D_RX  123                       /* the antenna to a word, a word to the antenna */
#define D_TX  122
#define PLACED 480                      /* play_tx.c: 20 ms ahead */
#define SLOT  720

static int16_t bs_sig[LEN + SEC];       /* the repeater's signal, the discriminator's units; 0 none */
static uint8_t bs_on[LEN + SEC];
static int16_t our[LEN + SEC];          /* ours, at the antenna */
static uint8_t our_on[LEN + SEC];
static uint32_t bs_t0;                  /* a burst of timeslot 1's start */

/* ------------------------------------------------------------ the repeater */

static uint32_t tact_make(int at, int tc)
{
    /* the word of the 24 bits' TACT: looked for with the receiver's own reading of it */
    static const uint8_t pos[7] = { 23, 19, 15, 11, 9, 5, 1 };
    uint32_t best = 0;

    for (unsigned w = 0; w < 128; w++) {
        uint32_t c = 0;
        uint8_t a, t, l;
        int all = 1;

        for (int i = 0; i < 7; i++)
            c |= (uint32_t)(w >> (6 - i) & 1) << pos[i];
        if (!dmr_tact(c, &a, &t, &l) || a != at || t != tc || l)
            continue;
        for (int i = 0; i < 7; i++) {   /* the code word itself: any one bit wrong still reads the same */
            uint8_t a2, t2, l2;

            all &= dmr_tact(c ^ 1u << pos[i], &a2, &t2, &l2) && a2 == at && t2 == tc && !l2;
        }
        if (all)
            best = c;
    }
    return best;
}

static uint8_t bs_syms[(LEN / 5) + 8];
static int bs_i;
static float bs_next(void)
{
    static const float level[4] = { 1.0f, 3.0f, -1.0f, -3.0f };

    return level[bs_syms[bs_i++]];
}

/* on the air from @from for @n slots, colour code @cc; the inbound slots'
 * state busy1, busy2 */
static void repeater_on(uint32_t from, int n, int cc, int busy1, int busy2)
{
    static struct txmod m;
    int k = 0;

    for (int s = 0; s < n; s++) {
        uint32_t cach = tact_make(s & 1 ? busy2 : busy1, s & 1);
        uint8_t info[12] = { 0xFF, 0x83, 0xDF, 0x17, 0x32, 0x09, 0x4E, 0xD1, 0xE7, 0xCD, 0x8A, 0x91 }, b[DMR_BURST_BYTES];

        dmr_burst_data(b, info, (uint8_t)cc, DMR_DT_IDLE, DMR_SYNC_BS_DATA);
        for (int i = 0; i < 12; i++)
            bs_syms[k++] = cach >> (22 - 2 * i) & 3;
        for (int i = 0; i < 132; i++)
            bs_syms[k++] = b[i >> 2] >> (6 - 2 * (i & 3)) & 3;
    }
    memset(bs_syms + k, 0, 8);
    bs_i = 0;
    txmod_rrc(&m, 24000, 4800, 0.2f, 648.0f);
    /* a symbol's centre comes 20 samples after it is asked for: the first starts at @from */
    for (int i = 0; i < k * 5 + 18; i++) {
        float hz = txmod_sample(&m, bs_next);

        if (i >= 18) {
            bs_sig[from + (uint32_t)i - 18] = (int16_t)(hz * LINK_DISC_PER_HZ);
            bs_on[from + (uint32_t)i - 18] = 1;
        }
    }
    bs_t0 = from + 60;                  /* after the CACH */
}

/* ------------------------------------------------------------ the radio */

static uint32_t now_t, epoch;
static int keyed, key_wait, unkey_wait, transmitting, tx_hold, tx_stopped, sent_all, ptt;
static uint32_t word_t, placed, kinds[8], off_at;
static int n_keys, rx_gap, clock_jump;
static uint32_t seed = 1;
static int bias;                        /* the clock's error seen by the transmitter, samples */

static int16_t noise(void)
{
    seed = seed * 1103515245u + 12345u;
    return (int16_t)((int)(seed >> 16 & 0x7FFF) - 16384);
}

/* 10 ms: the receiver's words, the radio task's poll, the voc task */
static void step(void)
{
    int16_t x[240], out[LINK_TX_PER];
    int a;

    now_t += 240;
    /* the receiver: hears nothing while keyed */
    for (int i = 0; i < 240; i++) {
        int32_t t = (int32_t)(now_t - 240) + i - D_RX;

        x[i] = t < 0 || keyed ? 0 : bs_on[t] ? bs_sig[t] : noise();
    }
    if (!keyed) {
        dmr_rx_clock(now_t - 1);
        dv_dmr.rx_samples(x, 240);
    }
    /* the radio task */
    a = dmr_rptx_poll(now_t, epoch, 0, keyed, tx_hold);
    if (a == DMR_RPTX_KEY && !key_wait) {
        kinds[n_keys++ & 7] = (uint32_t)dmr_rptx_kind();
        key_wait = 15;                  /* the LO, the relays: 150 ms (keyed from the start of it) */
        keyed = 1;
        transmitting = 0;
        tx_hold = 0;
    }
    if ((a == DMR_RPTX_UNKEY || !ptt) && keyed && !tx_stopped && tx_hold && !sent_all)
        tx_stopped = 1, dv_dmr.tx_stop();
    if (keyed && ((!tx_hold && transmitting) || (a == DMR_RPTX_UNKEY && !tx_hold))) {
        if (++unkey_wait >= 2) {        /* off */
            keyed = transmitting = unkey_wait = sent_all = tx_stopped = 0;
            dv_dmr.rx_start();
        }
        return;
    }
    if (key_wait) {
        key_wait--;
        return;
    }
    if (!keyed)
        return;
    /* the voc task */
    if (!transmitting) {
        transmitting = tx_hold = 1;
        sent_all = tx_stopped = 0;
        dv_dmr.tx_start();
        word_t = now_t + PLACED;
        placed = 1;
    }
    for (int i = 0; i < 80; i++) {
        if (!dv_dmr.tx_sample((int16_t)(6000.0f * sinf(0.3f * (float)i)), out) && !sent_all) {
            sent_all = 1;
            off_at = word_t;
        }
        for (int k = 0; k < LINK_TX_PER; k++, word_t++) {
            CHECK(word_t + D_TX < LEN + SEC);
            our[word_t + D_TX] = out[k];
            our_on[word_t + D_TX] = dmr_tx_on[k];
        }
    }
    if (clock_jump && word_t > (uint32_t)clock_jump) {
        word_t += 480;                  /* the ring's writer placed again */
        clock_jump = 0;
    }
    dmr_tx_clock(word_t + (uint32_t)bias);
    if (sent_all && (int32_t)(now_t - off_at) >= 0)
        tx_hold = 0;
}

static void fresh(void)
{
    memset(bs_sig, 0, sizeof bs_sig);
    memset(bs_on, 0, sizeof bs_on);
    memset(our, 0, sizeof our);
    memset(our_on, 0, sizeof our_on);
    now_t = 0;
    epoch++;
    keyed = key_wait = unkey_wait = transmitting = tx_hold = tx_stopped = sent_all = n_keys = 0;
    clock_jump = bias = 0;
    ptt = 1;
    dv_dmr.rx_start();
    for (int i = 0; i < 5; i++)
        step();
}

static void press(int cc, int ts) { ptt = 1; dmr_rptx_press((uint8_t)cc, (uint8_t)ts, now_t); }
static void release(void) { ptt = 0; dmr_rptx_release(); }
static void run_to(uint32_t t) { while (now_t < t) step(); }

/* the first sample of ours at @from or later; -1 */
static int first_on(uint32_t from)
{
    for (uint32_t i = from; i < LEN; i++)
        if (our_on[i])
            return (int)i;
    return -1;
}

/* every sample of ours from @from on: in inbound slots of @ts alone, its
 * burst within the standard's 1 ms; returns the bursts */
static int slots_right(uint32_t from, int ts)
{
    int n = 0;

    for (uint32_t i = from; i < LEN; i++) {
        uint32_t end;
        int32_t off;

        if (!our_on[i])
            continue;
        for (end = i; our_on[end]; end++)
            ;
        /* 27.5 ms and a ramp of 1 ms at the start; the DSP's lag of the gate */
        CHECK_EQ(end - i, 660u + 24u);
        off = (int32_t)(i + 24 - GATE_AT - (bs_t0 + SLOT + (ts ? SLOT : 0))) % (2 * SLOT);
        if (off > SLOT)
            off -= 2 * SLOT;
        CHECK(off >= -2 && off <= 2);   /* 0.08 ms */
        i = end;
        n++;
    }
    return n;
}

/* what we sent, received by another: with the repeater's view of the slot */
static void received(uint32_t from, uint32_t to)
{
    static int16_t y[LEN];
    int n = 0;

    memset(&dv_heard[DVF_DMR], 0, sizeof dv_heard[DVF_DMR]);
    dv_heard[DVF_DMR].code = -1;
    for (uint32_t i = from; i < to; i++)
        y[n++] = (int16_t)((float)our[i] * (LINK_DEV_FULL / 32767.0f * LINK_DISC_PER_HZ));
    dv_dmr.rx_start();
    for (int i = 0; i + 240 <= n; i += 240)
        dv_dmr.rx_samples(y + i, 240);
}

/* ------------------------------------------------------------ */

static void waking(int ts)
{
    int w;
    uint32_t v0;

    fresh();
    press(1, ts);
    run_to(SEC / 2);
    CHECK_EQ(n_keys, 1);
    CHECK_EQ(kinds[0], (uint32_t)DMR_RPTX_WAKE);
    w = first_on(0);
    CHECK(w > 0);
    CHECK_EQ(slots_right(LEN, ts), 0);
    for (int i = 0; i < 684; i++)       /* one burst, and nothing after it */
        CHECK(our_on[w + i]);
    CHECK_EQ(first_on((uint32_t)w + 684), -1);
    {
        struct dv_heard h0 = dv_heard[DVF_DMR];
        uint32_t b = dmr_stats.bursts;

        received((uint32_t)w - 200, (uint32_t)w + 2400);
        CHECK(dmr_stats.bursts > 0);
        (void)h0, (void)b;
    }
    /* it answers: again from the start, for the receiver was borrowed above */
    fresh();
    press(1, ts);
    while (n_keys < 1 || keyed)
        step();
    repeater_on(now_t + 1000 + (ts ? 333 : 0), 200, 1, 0, 0);
    v0 = now_t;
    run_to(v0 + 3 * SEC);
    CHECK_EQ(n_keys, 2);
    CHECK_EQ(kinds[1], (uint32_t)DMR_RPTX_VOICE);
    CHECK(keyed);
    release();
    run_to(v0 + 5 * SEC);
    CHECK(!keyed && !dmr_rptx_active());
    CHECK(dmr_rptx_why() == 0);
    CHECK(slots_right(v0, ts) > 20);
    received(v0, v0 + 5 * SEC);
    CHECK_EQ(dv_heard[DVF_DMR].code, 1);
    CHECK_EQ(dv_heard[DVF_DMR].src, 1234567u);
    CHECK_EQ(dv_heard[DVF_DMR].dst, (uint32_t)DV_TX_DMR_TG_FIXED);
}

/* a repeater already on the air: no wake-up */
static void awake(int ts, int busy1, int busy2, int cc, const char *why)
{
    fresh();
    repeater_on(777, 300, cc, busy1, busy2);
    run_to(SEC);
    press(1, ts);
    run_to(4 * SEC);
    if (why) {
        CHECK_EQ(n_keys, 0);
        CHECK_EQ(first_on(0), -1);      /* not one sample */
        CHECK(dmr_rptx_why() && !strcmp(dmr_rptx_why(), why));
        CHECK(!dmr_rptx_active());
        return;
    }
    CHECK_EQ(n_keys, 1);
    CHECK_EQ(kinds[0], (uint32_t)DMR_RPTX_VOICE);
    release();
    run_to(6 * SEC);
    CHECK(slots_right(0, ts) > 20);
}

static void nobody(void)
{
    int n = 0;

    fresh();
    press(1, 0);
    run_to(4 * SEC);
    CHECK_EQ(n_keys, 2);                /* two wake-ups, then no more */
    CHECK(dmr_rptx_why() && !strcmp(dmr_rptx_why(), "DMR repeater: no answer"));
    for (uint32_t i = 1; i < LEN; i++)
        n += our_on[i] && !our_on[i - 1];
    CHECK_EQ(n, 2);
}

/* let go, at every moment: it ends, and what was sent is in its slot */
static void let_go(void)
{
    for (int at = 0; at < 90; at += 3) {
        fresh();
        repeater_on(500, 380, 1, 0, 0);
        run_to(SEC);
        press(1, 1);
        run_to(SEC + (uint32_t)at * 240);
        release();
        run_to(now_t + 2 * SEC);
        CHECK(!keyed && !dmr_rptx_active());
        slots_right(0, 1);
    }
}

/* the ring's writer placed anew in the middle: not one burst more */
static void jumped(void)
{
    uint32_t j;

    fresh();
    repeater_on(500, 380, 1, 0, 0);
    run_to(SEC);
    press(1, 0);
    clock_jump = 3 * SEC;
    run_to(5 * SEC);
    CHECK_EQ(clock_jump, 0);
    CHECK(!keyed && !dmr_rptx_active());
    CHECK(dmr_rptx_why() && strstr(dmr_rptx_why(), "timing lost"));
    j = 3 * SEC + 1000;
    CHECK_EQ(first_on(j + 480), -1);
}

/* the receive words' clock began again while sending */
static void restarted(void)
{
    fresh();
    repeater_on(500, 380, 1, 0, 0);
    run_to(SEC);
    press(1, 0);
    run_to(3 * SEC);
    CHECK(keyed);
    CHECK_EQ(dmr_rptx_poll(now_t, epoch + 1, 0, 1, 1), DMR_RPTX_UNKEY);
    CHECK(!dmr_rptx_active());
    epoch++;
}

static void three_minutes(void)
{
    uint32_t t = 1000, slot;
    int k = 0;

    epoch++;
    dmr_rptx_poll(t, epoch, 0, 0, 0);
    dmr_rptx_press(1, 0, t);
    for (int i = 0; i < 20 && !k; i++, t += SLOT) {
        dmr_rptx_burst(t, 1, 0, (uint8_t)(i & 1), 1);
        k = dmr_rptx_poll(t, epoch, 1, 0, 0);
    }
    CHECK_EQ(k, DMR_RPTX_KEY);
    CHECK_EQ(dmr_rptx_poll(t, epoch, 0, 1, 1), DMR_RPTX_NOTHING);
    CHECK(dmr_rptx_slot(t, &slot));
    CHECK_EQ(dmr_rptx_poll(t + DMR_RPTX_OVER - SLOT - 1, epoch, 0, 1, 1), DMR_RPTX_NOTHING);
    CHECK_EQ(dmr_rptx_poll(t + DMR_RPTX_OVER - SLOT, epoch, 0, 1, 1), DMR_RPTX_UNKEY);
    CHECK(dmr_rptx_slot(t + DMR_RPTX_OVER, &slot));     /* to its terminator */
    dmr_rptx_poll(t + DMR_RPTX_OVER, epoch, 0, 0, 0);
    CHECK(!dmr_rptx_active() && !dmr_rptx_slot(t, &slot));
    /* the key-up refused by tx_guard: over, and it does not ask again */
    dmr_rptx_press(1, 0, t);
    for (int i = 0; i < 20; i++, t += SLOT) {
        dmr_rptx_burst(t, 1, 0, (uint8_t)(i & 1), 1);
        if (dmr_rptx_poll(t, epoch, 1, 0, 0) == DMR_RPTX_KEY)
            break;
    }
    CHECK_EQ(dmr_rptx_poll(t, epoch, 1, 0, 0), DMR_RPTX_NOTHING);
    CHECK(!dmr_rptx_active());
}

/* simplex is as it was: the carrier on throughout, no clock asked */
static void direct(void)
{
    int16_t out[LINK_TX_PER];

    dmr_rptx_release();
    dv_dmr.tx_start();
    CHECK_EQ(rk, DMR_RPTX_DIRECT);
    for (int i = 0; i < 8000; i++)
        CHECK(dv_dmr.tx_sample(0, out));
    dv_dmr.tx_stop();
}

int main(void)
{
    saved.dmr_id = 1234567;
    memcpy(saved.my_call, "N0CALL", 7);
    CHECK(dmr_rptx_locked());           /* as built */
    CHECK_EQ(dmr_rptx_unlock(1, 0), -1);
    CHECK(dmr_rptx_locked());
    CHECK_EQ(dmr_rptx_unlock(1, 1), 0);
    CHECK(!dmr_rptx_locked());
    CHECK_EQ(dmr_rptx_unlock(0, 0), 0);
    CHECK(dmr_rptx_locked());
    CHECK_EQ(dmr_rptx_set_delay(-1), -1);
    CHECK_EQ(dmr_rptx_set_delay(DMR_RPTX_DELAY_MAX + 1), -1);
    CHECK_EQ(dmr_rptx_set_delay(D_RX + D_TX), 0);
    direct();
    waking(0);
    waking(1);
    awake(0, 0, 0, 1, 0);
    awake(1, 0, 0, 1, 0);
    awake(0, 0, 1, 1, 0);               /* the other slot's call harms nobody */
    awake(0, 1, 0, 1, "DMR repeater: timeslot in use");
    awake(1, 0, 1, 1, "DMR repeater: timeslot in use");
    awake(0, 0, 0, 2, "DMR repeater: another color code");
    nobody();
    let_go();
    jumped();
    restarted();
    three_minutes();
    return check_done("test_dmr_rptx");
}
