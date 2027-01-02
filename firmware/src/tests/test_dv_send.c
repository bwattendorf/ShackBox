/* dv_send.c: D-STAR's DV memory send and automatic reply on the PC, with
 * tx_guard's own decisions and radio.c played by the test (an ask keys
 * through tx_guard_may_key, as radio.c tx_poll does).
 *   - the reply: armed only by a touch, with Transmit ON, unlocked, in DV
 *     and "ON" chosen; OFF at every start whatever is saved; OFF by itself
 *     after the idle time without a touch, Transmit OFF, the lock, the
 *     radio leaving DV; answers only a new D-STAR call to our call heard
 *     direct, after its delay, not while a call is on, not the same caller
 *     twice in its time, its header to the caller and silence in place of
 *     the microphone; tx_guard's own limits hold it. Not over anybody else
 *     either (#308: FM, another mode, what it can not decode was not seen):
 *     it waits, then gives up.
 *   - the memory: refused in the same order; its samples in place of the
 *     microphone, then silence; let go once they are out; its length.
 *   - a PTT's transmission is never touched: the microphone, our own UR. */
#include <stdio.h>
#include "host.h"
#include "FreeRTOS.h"
#include "radio.h"
#include "tx_guard.h"
#include "call_log.h"
#include "settings.h"
#include "picfile.h"

struct radio_state radio;
volatile uint32_t radio_want_hz;
struct radio_tx_state radio_tx;
volatile int radio_want_tx = -1, radio_tx_hold, radio_tx_end, radio_tx_digital;
static int local = 1;
int remote_local(void) { return local; }

static int asks, asked_s, asked_src = -1, last_why = -1;

/* radio.c, as tx_poll takes an ask: keyed if tx_guard says so */
void radio_tx_ask(int seconds, int src)
{
    asks++;
    asked_s = seconds;
    asked_src = src;
    if (seconds > 0 && !radio_tx.on) {
        last_why = tx_guard_may_key(src, radio.hz, radio.mode, 0);
        if (last_why == TXG_OK) {
            tx_guard_keyed(1);
            radio_tx.on = 1;
        }
    } else if (seconds == 0 && radio_tx.on) {
        tx_guard_keyed(0);
        radio_tx.on = 0;
    }
}

/* a PTT (radio.c), not ours */
static void ptt(int on)
{
    if (on) {
        tx_guard_set_ptt_lock(0);       /* on at every start */
        CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, radio.hz, radio.mode, 0), TXG_OK);
        tx_guard_keyed(1);
        radio_tx.on = 1;
    } else {
        tx_guard_keyed(0);
        radio_tx.on = 0;
    }
}

/* the settings */
static struct settings set;
void settings_get(struct settings *s) { *s = set; }

/* the RX HISTORY: the newest first */
static struct call_entry calls[8];
static int n_calls;
static uint32_t seq = 1;
uint32_t call_log_seq(void) { return seq; }
int call_log_count(void) { return n_calls; }
int call_log_get(int i, struct call_entry *out)
{
    if (i < 0 || i >= n_calls)
        return 0;
    *out = calls[i];
    return 1;
}
static int active;
int call_rx_active(void) { return active; }

#include "chan_air.h"
static int air_level = 120;             /* the S-meter's field: an empty channel */

#include "../app/dv_set.c"
#include "../app/dv_send.c"

#define HZ_2M 145500000u

static uint32_t now;
static int held, cuts;                  /* the PTT, during a picture; tx_guard cut one */

/* @ms of time: the radio task's clock (tx_guard) and the gui poll every 100 ms */
static void run(uint32_t ms)
{
    for (uint32_t t = 0; t < ms; t += 100) {
        now += 100;
        for (int i = 0; i < 10; i++)
            chan_air_ms(10, air_level + i % 3);
        tx_guard_clock(100);
        if (radio_tx.on) {
            tx_guard_talk(held);
            if (tx_guard_elapse(100) == TXG_TIME_OUT)
                cuts++;
        }
        dv_send_poll(now);
    }
}

static void touch(void)
{
    tx_guard_operator();
    tx_guard_clock(0);
}

static void text(char *to, const char *s)
{
    int i = 0;

    for (; s[i] && i < CALL_TEXT_MAX; i++)
        to[i] = s[i];
    to[i] = 0;
}

/* a D-STAR call from @src to @ur via @rpt1, ended just now */
static void heard(const char *src, const char *ur, const char *rpt1)
{
    struct call_entry e;

    lib_memset(&e, 0, sizeof e);
    e.mode = CALL_DSTAR;
    e.start = set.starts;
    e.at_s = now / 1000;
    e.hz = HZ_2M;
    text(e.text[CALL_T_SRC], src);
    text(e.text[CALL_T_DST], ur);
    text(e.text[CALL_T_RPT1], rpt1);
    for (int i = 7; i > 0; i--)
        calls[i] = calls[i - 1];
    calls[0] = e;
    if (n_calls < 8)
        n_calls++;
    seq++;
}

static void fresh(void)
{
    tx_guard_init();
    dv_send_init();
    lib_memset(&set, 0, sizeof set);
    text(set.my_call, "N0CALL");
    set.dv_reply = DV_REPLY_ON;
    set.starts = 3;
    radio.hz = HZ_2M;
    radio.mode = RADIO_DV;
    radio.rx = 1;
    chan_listen_init(&ds.ear);          /* (the clock is set back here, which the radio's never is) */
    radio_tx.on = 0;
    radio_want_tx = -1;
    radio_tx_digital = 0;
    n_calls = 0;
    active = 0;
    asks = 0;
    asked_src = -1;
    now = 1000000;
}

/* the reply armed: Transmit ON, unlocked, a touch */
static void armed(void)
{
    fresh();
    tx_guard_set_enabled(1);
    CHECK_EQ(dv_send_unlock(DVS_REPLY, 1, 1), 0);
    touch();
    CHECK_EQ(dv_reply_arm(1), TXG_OK);
    CHECK_EQ(dv_reply_armed(), 1);
}

static void test_arm(void)
{
    fresh();
    CHECK_EQ(dv_reply_armed(), 0);                      /* OFF at the start, ON saved */
    touch();
    CHECK_EQ(dv_reply_arm(1), TXG_TX_OFF);              /* Transmit OFF first */
    tx_guard_set_enabled(1);
    CHECK_EQ(dv_reply_arm(1), TXG_LOCKED);              /* the bench lock */
    CHECK_EQ(dv_send_unlock(DVS_REPLY, 1, 0), -1);      /* not from Wi-Fi */
    CHECK_EQ(dv_send_locked(DVS_REPLY), 1);
    CHECK_EQ(dv_send_unlock(DVS_REPLY, 1, 1), 0);
    CHECK_EQ(dv_send_locked(DVS_MEM), 1);               /* each its own */
    radio.mode = RADIO_FM;
    CHECK_EQ(dv_reply_arm(1), TXG_LOCKED);              /* D-STAR only */
    radio.mode = RADIO_DV;
    run(DV_SEND_PRESS_MS + 200);
    CHECK_EQ(dv_reply_arm(1), TXG_NO_OPERATOR);         /* no hand on the panel just now */
    touch();
    set.dv_reply = DV_REPLY_VOICE;
    CHECK_EQ(dv_reply_arm(1), TXG_LOCKED);              /* VOICE is not built */
    set.dv_reply = DV_REPLY_ON;
    set.my_call[0] = 0;
    CHECK_EQ(dv_reply_arm(1), TXG_LOCKED);              /* who we are, not set */
    text(set.my_call, "N0CALL");
    CHECK_EQ(dv_reply_armed(), 0);
    CHECK_EQ(asks, 0);                                  /* none of that asked anything */
    CHECK_EQ(dv_reply_arm(1), TXG_OK);
    CHECK_EQ(dv_reply_armed(), 1);
    CHECK_EQ(dv_reply_arm(0), TXG_OK);
    CHECK_EQ(dv_reply_armed(), 0);
    /* a start: OFF and locked, whatever was armed */
    touch();
    CHECK_EQ(dv_reply_arm(1), TXG_OK);
    dv_send_init();
    CHECK_EQ(dv_reply_armed(), 0);
    CHECK_EQ(dv_send_locked(DVS_REPLY), 1);
}

static void test_off_by_itself(void)
{
    armed();
    run(20 * 60000);                                    /* no touch asked for */
    CHECK_EQ(dv_reply_armed(), 1);

    armed();
    tx_guard_set_enabled(0);
    run(100);
    CHECK_EQ(dv_reply_armed(), 0);
    CHECK_EQ(dv_reply_off_why(), TXG_TX_OFF);

    armed();
    radio.mode = RADIO_FM;
    run(100);
    CHECK_EQ(dv_reply_armed(), 0);
    CHECK_EQ(dv_reply_off_why(), TXG_NO_MODE);

    armed();
    CHECK_EQ(dv_send_unlock(DVS_REPLY, 0, 0), 0);       /* locked from anywhere */
    CHECK_EQ(dv_reply_armed(), 0);
    CHECK_EQ(dv_reply_off_why(), TXG_LOCKED);

    armed();
    set.dv_reply = DV_REPLY_OFF;                        /* the page's choice changed */
    run(100);
    CHECK_EQ(dv_reply_armed(), 0);
    CHECK_EQ(dv_reply_off_why(), TXG_OK);               /* the operator's own OFF: not "locked" (#309) */
    CHECK_EQ(asks, 0);
}

static void test_reply(void)
{
    char ur[9];

    armed();
    heard("K1ABC", "N0CALL", "");
    run(DV_REPLY_DELAY_MS - 200);
    CHECK_EQ(asks, 0);                                  /* its delay first */
    run(300);
    CHECK_EQ(asks, 1);
    CHECK_EQ(asked_src, TXG_SRC_DVREPLY);
    CHECK_EQ(asked_s, DV_REPLY_ASK_S);
    CHECK_EQ(radio_tx.on, 1);
    CHECK_EQ(tx_guard_keyed_src(), TXG_SRC_DVREPLY);
    CHECK_EQ(dv_send_busy(), DVS_REPLY);
    CHECK_EQ(dv_send_ur(ur), 1);                        /* the header: to the caller */
    CHECK_STR(ur, "K1ABC   ");
    CHECK_EQ(dv_send_mic(12345), 0);                    /* silence, not the room */
    CHECK_EQ(dv_send_mic(-7), 0);
    run(100);
    CHECK_EQ(dv_send_busy(), DVS_REPLY);                /* on the air */
    radio_tx_ask(0, TXG_SRC_ASKED);                     /* radio.c: its seconds over */
    run(100);
    CHECK_EQ(dv_send_busy(), -1);
    CHECK_EQ(dv_send_mic(12345), 12345);
    /* the same caller again: not answered in its time */
    run(31000);
    heard("K1ABC", "N0CALL", "");
    run(3000);
    CHECK_EQ(asks, 2);                                  /* the one radio_tx_ask(0) above */
    /* another caller: after tx_guard's gap, answered */
    heard("K1XYZ", "N0CALL", "DIRECT");
    run(3000);
    CHECK_EQ(asks, 3);
    CHECK_EQ(asked_src, TXG_SRC_DVREPLY);
    CHECK_EQ(dv_send_ur(ur), 1);
    CHECK_STR(ur, "K1XYZ   ");
    radio_tx_ask(0, TXG_SRC_ASKED);
    run(100);
    asks = 0;
    /* not answered: to someone else, through a repeater, ourselves, not
       D-STAR, heard before arming, too old */
    run(31000);
    heard("K1ABD", "CQCQCQ", "");
    run(3000);
    heard("K1ABE", "N0CALL", "W1AW   B");
    run(3000);
    heard("N0CALL", "N0CALL", "");
    run(3000);
    heard("K1ABF", "N0CALL", "");
    calls[0].mode = CALL_DMR;
    run(3000);
    CHECK_EQ(asks, 0);
    dv_reply_arm(0);
    heard("K1ABG", "N0CALL", "");
    touch();
    CHECK_EQ(dv_reply_arm(1), TXG_OK);
    run(3000);
    CHECK_EQ(asks, 0);                                  /* heard while OFF */
    heard("K1ABH", "N0CALL", "");
    calls[0].at_s -= (DV_REPLY_HEARD_MS / 1000) + 2;    /* came to the list late */
    run(3000);
    CHECK_EQ(asks, 0);
    heard("K1ABI", "N0CALL", "");
    calls[0].start = set.starts - 1;                    /* before this start */
    run(3000);
    CHECK_EQ(asks, 0);
    /* someone on the frequency: waits until the call is over */
    heard("K1ABJ", "N0CALL", "");
    active = 1;
    run(5000);
    CHECK_EQ(asks, 0);
    active = 0;
    run(300);
    CHECK_EQ(asks, 0);                                  /* and has been for DV_REPLY_CLEAR_MS */
    run(400);
    CHECK_EQ(asks, 1);
    CHECK_EQ(asked_src, TXG_SRC_DVREPLY);
    radio_tx_ask(0, TXG_SRC_ASKED);
    run(100);
}

/* somebody on the frequency that D-STAR's receiver does not decode (#308) */
static void test_reply_busy(void)
{
    /* he goes on: no reply, not late either */
    armed();
    run(3000);
    air_level = 300;
    run(500);
    heard("K1ABC", "N0CALL", "");
    run(30000);
    CHECK_EQ(asks, 0);
    air_level = 120;
    run(20000);
    CHECK_EQ(asks, 0);
    CHECK_EQ(dv_reply_armed(), 1);                      /* the next call is answered */
    /* he stops in time: answered then */
    air_level = 300;
    run(500);
    heard("K1ABD", "N0CALL", "");
    run(5000);
    CHECK_EQ(asks, 0);
    air_level = 120;
    run(400);
    CHECK_EQ(asks, 0);
    run(400);
    CHECK_EQ(asks, 1);
    radio_tx_ask(0, TXG_SRC_ASKED);
    run(40000);
    /* no reading of the receiver: not known to be clear, so nothing */
    asks = 0;
    chan_air_dead = 1;
    heard("K1ABE", "N0CALL", "");
    run(20000);
    CHECK_EQ(asks, 0);
    chan_air_dead = 0;
}

static void test_reply_limits(void)
{
    int keyed = 0, hour = tx_guard_rules[TXG_SRC_DVREPLY].per_hour;
    char call[8] = "K1AA0";

    /* tx_guard's limits: 30 s apart, then its hour (10), no touch */
    armed();
    for (int i = 0; i < 6; i++) {               /* six callers 3 s apart */
        call[4] = (char)('0' + i);
        heard(call, "N0CALL", "");
        run(3000);
        if (radio_tx.on) {
            keyed++;
            radio_tx_ask(0, TXG_SRC_ASKED);
        }
        run(100);
    }
    CHECK_EQ(keyed, 1);                         /* the others inside the 30 s: refused */
    for (int i = 0; i < hour; i++) {            /* then one each 31 s, no touch */
        call[3] = 'B';
        call[4] = (char)('0' + i);
        run(31000);
        heard(call, "N0CALL", "");
        run(3000);
        if (radio_tx.on) {
            keyed++;
            radio_tx_ask(0, TXG_SRC_ASKED);
        }
        run(100);
    }
    CHECK_EQ(keyed, hour);                      /* the last refused: its hour used */
    CHECK_EQ(last_why, TXG_BUDGET);
    CHECK_EQ(dv_reply_armed(), 1);
    run(3600000);                               /* the next hour: again, by itself */
    heard("K1ACC", "N0CALL", "");
    run(3000);
    CHECK_EQ(radio_tx.on, 1);
    radio_tx_ask(0, TXG_SRC_ASKED);
    run(100);
}

static void test_ptt_untouched(void)
{
    char ur[9];

    armed();
    ptt(1);                                             /* the operator talks */
    CHECK_EQ(dv_send_mic(4321), 4321);
    CHECK_EQ(dv_send_ur(ur), 0);
    heard("K1ABC", "N0CALL", "");                       /* a call ended meanwhile */
    run(3000);
    CHECK_EQ(asks, 0);                                  /* not over the operator */
    CHECK_EQ(dv_send_mic(4321), 4321);
    ptt(0);
}

static void test_mem(void)
{
    int16_t pcm[100];
    int got = 0, ok = 1;

    fresh();
    touch();
    CHECK_EQ(dv_send_mem_start(8000), TXG_TX_OFF);
    tx_guard_set_enabled(1);
    CHECK_EQ(dv_send_mem_start(8000), TXG_LOCKED);
    CHECK_EQ(dv_send_unlock(DVS_MEM, 1, 1), 0);
    radio.mode = RADIO_FM;
    CHECK_EQ(dv_send_mem_start(8000), TXG_LOCKED);
    radio.mode = RADIO_DV;
    run(DV_SEND_PRESS_MS + 200);
    CHECK_EQ(dv_send_mem_start(8000), TXG_NO_OPERATOR);
    touch();
    CHECK_EQ(dv_send_mem_start(0), TXG_NO_MODE);
    CHECK_EQ(dv_send_mem_start(DV_SEND_MEM_MAX_S * 8000u + 1), TXG_NO_MODE);
    ptt(1);
    CHECK_EQ(dv_send_mem_start(8000), TXG_LOCKED);      /* not over another */
    ptt(0);
    CHECK_EQ(asks, 0);
    CHECK_EQ(dv_send_mem_start(800), TXG_OK);           /* 100 ms */
    CHECK_EQ(asks, 1);
    CHECK_EQ(asked_src, TXG_SRC_DVMEM);
    CHECK_EQ(asked_s, 2);
    CHECK(asked_s <= tx_guard_rules[TXG_SRC_DVMEM].key_s);
    CHECK_EQ(tx_guard_keyed_src(), TXG_SRC_DVMEM);
    run(100);
    for (int i = 0; i < 100; i++)
        pcm[i] = (int16_t)(i * 3 + 1);
    for (int k = 0; k < 8; k++)
        CHECK_EQ(dv_send_mem_put(pcm, 100), 100);
    CHECK_EQ(dv_send_mem_put(pcm, 100), 0);             /* all of it was put */
    for (int i = 0; i < 800; i++, got++)
        ok &= dv_send_mic(9999) == pcm[i % 100];        /* the memory, not the microphone */
    CHECK_EQ(ok, 1);
    CHECK_EQ(got, 800);
    CHECK_EQ(dv_send_mic(9999), 0);                     /* out: silence */
    CHECK_EQ(radio_tx.on, 1);
    run(100);                                           /* all out: let go */
    CHECK_EQ(asked_s, 0);
    CHECK_EQ(radio_tx.on, 0);
    run(100);
    CHECK_EQ(dv_send_busy(), -1);
    /* the longest, 20 s: asked 21, inside its own key-down limit */
    run(6000);
    touch();
    CHECK_EQ(dv_send_mem_start(DV_SEND_MEM_MAX_S * 8000u), TXG_OK);
    CHECK_EQ(asked_s, DV_SEND_MEM_MAX_S + 1);
    CHECK(asked_s < tx_guard_rules[TXG_SRC_DVMEM].key_s);
    /* stopped by the operator */
    dv_send_stop();
    run(100);
    CHECK_EQ(radio_tx.on, 0);
    run(100);
    CHECK_EQ(dv_send_busy(), -1);
    /* Transmit OFF while sending: let go */
    run(6000);
    touch();
    CHECK_EQ(dv_send_mem_start(8000), TXG_OK);
    tx_guard_set_enabled(0);
    run(100);
    CHECK_EQ(asked_s, 0);
    CHECK_EQ(radio_tx.on, 0);
    tx_guard_set_enabled(1);
    run(100);
    /* refused by radio.c (out of the band plan): not keyed, over after a while */
    run(6000);
    radio.hz = 151000000u;
    touch();
    CHECK_EQ(dv_send_mem_start(8000), TXG_OK);
    CHECK_EQ(radio_tx.on, 0);
    CHECK_EQ(last_why, TXG_OUT_OF_BAND);
    CHECK_EQ(dv_send_mic(77), 77);                      /* nothing of ours keyed */
    run(1200);
    CHECK_EQ(dv_send_busy(), -1);
}

/* a picture's data sent whole and no more, never the microphone */
static void test_picture(void)
{
    static uint8_t data[60000];
    static const uint8_t quiet[9] = { 0 };
    static struct pic_data pd;
    uint8_t f[12];
    uint32_t n = 0, most = 0;
    int all, ok = 1, frames = 0;

    for (unsigned i = 0; i < sizeof data; i++)
        data[i] = (uint8_t)(i * 7 + i / 251);
    fresh();
    radio.hz = 145500000u;
    touch();
    CHECK_EQ(dv_send_pic_start(data, 1000), TXG_TX_OFF);
    tx_guard_set_enabled(1);
    CHECK_EQ(dv_send_locked(DVS_PIC), 1);               /* its bench check to come */
    CHECK_EQ(dv_send_pic_start(data, 1000), TXG_LOCKED);
    CHECK_EQ(dv_send_unlock(DVS_PIC, 1, 0), -1);
    CHECK_EQ(dv_send_unlock(DVS_PIC, 1, 1), 0);
    CHECK_EQ(dv_send_locked(DVS_MEM), 1);
    radio.mode = RADIO_FM;
    CHECK_EQ(dv_send_pic_start(data, 1000), TXG_LOCKED);
    radio.mode = RADIO_DV;
    run(DV_SEND_PRESS_MS + 200);
    CHECK_EQ(dv_send_pic_start(data, 1000), TXG_NO_OPERATOR);
    touch();
    while (dv_send_pic_s(most + 1) <= DV_SEND_PIC_MAX_S)
        most++;
    CHECK(most > 40000 && most < sizeof data);
    CHECK_EQ(dv_send_pic_start(data, most + 1), TXG_NO_MODE);
    CHECK_EQ(dv_send_pic_start(data, 0), TXG_NO_MODE);
    CHECK_EQ(dv_send_pic_start(0, 10), TXG_NO_MODE);
    ptt(1);
    CHECK_EQ(dv_send_pic_start(data, 1000), TXG_LOCKED);
    CHECK_EQ(dv_send_frame(quiet, f), 0);               /* a PTT's: voice */
    ptt(0);
    CHECK_EQ(asks, 0);
    CHECK_EQ(dv_send_pic_start(data, most), TXG_OK);
    CHECK_EQ(asked_src, TXG_SRC_DVPIC);
    CHECK(asked_s <= tx_guard_rules[TXG_SRC_DVPIC].key_s);
    CHECK_EQ(dv_send_pic_start(data, 10), TXG_LOCKED);  /* one at a time */
    run(100);
    CHECK_EQ(dv_send_busy(), DVS_PIC);
    CHECK_EQ(dv_send_mic(12345), 0);
    CHECK_EQ(dv_send_frame(quiet, 0), 1);               /* asked only: nothing taken */
    CHECK_EQ(dv_send_pic_at(&all), 0);
    CHECK_EQ(all, 0);
    pic_data_reset(&pd);
    while (radio_tx.on && frames < 10000) {
        CHECK_EQ(dv_send_frame(quiet, f), 1);
        if (pic_data_frame(&pd, frames % 21, f) == PIC_D_FAST)
            for (int i = 0; i < pd.out_n; i++, n++)
                ok &= n < most && pd.out[i] == data[n];
        if (!(++frames % 5))
            run(100);
    }
    CHECK_EQ(ok, 1);
    CHECK_EQ(n, most);
    CHECK_EQ(dv_send_pic_at(&all), most);
    CHECK_EQ(all, 1);
    CHECK_EQ(asked_s, 0);
    CHECK(frames < DV_SEND_PIC_MAX_S * 50 + 10);
    CHECK_EQ(dv_send_frame(quiet, f), 0);
    CHECK_EQ(dv_send_mic(12345), 12345);
    run(100);
    CHECK_EQ(dv_send_busy(), -1);
    /* the next one at once, by another touch */
    touch();
    CHECK_EQ(dv_send_pic_start(data, 1000), TXG_OK);
    CHECK_EQ(last_why, TXG_OK);
    CHECK_EQ(radio_tx.on, 1);
    dv_send_stop();
    run(1200);
    CHECK_EQ(radio_tx.on, 0);
    CHECK_EQ(dv_send_busy(), -1);
    /* STOP, Transmit OFF, the lock and another mode end it */
    for (int k = 0; k < 4; k++) {
        run(tx_guard_rules[TXG_SRC_DVPIC].gap_s * 1000 + 1000);
        touch();
        CHECK_EQ(dv_send_pic_start(data, 1000), TXG_OK);
        CHECK_EQ(radio_tx.on, 1);
        run(100);
        if (k == 0)
            dv_send_stop();
        else if (k == 1)
            tx_guard_set_enabled(0);
        else if (k == 2)
            dv_send_unlock(DVS_PIC, 0, 0);
        else
            radio.mode = RADIO_FM;
        run(200);
        CHECK_EQ(radio_tx.on, 0);
        CHECK_EQ(dv_send_busy(), -1);
        dv_send_pic_at(&all);
        CHECK_EQ(all, 0);
        tx_guard_set_enabled(1);
        dv_send_unlock(DVS_PIC, 1, 1);
        radio.mode = RADIO_DV;
    }
}

/* @s seconds of it: the frames 50 a second, the polls; the data into @got,
 * its frames with voice counted, each of them the encoder's */
static uint8_t got[60000];
static uint32_t got_n;
static int voiced, wrong, frame_n;

static void air(int s, int ptt_held)
{
    static struct pic_data pd;
    static const uint8_t quiet[9] = { 1 };

    held = ptt_held;
    tx_guard_ptt(held);
    tx_guard_talk(held);
    for (int i = 0; i < s * 10 && radio_tx.on; i++) {
        for (int k = 0; k < 5; k++) {
            uint8_t f[12], v[9];
            int r;

            for (int j = 0; j < 12; j++)
                f[j] = (uint8_t)(j < 9 ? 0xA0 + frame_n + j : 0xEE);
            lib_memcpy(v, f, 9);
            if (!frame_n)
                pic_data_reset(&pd);
            CHECK_EQ(dv_send_frame(quiet, f), 1);
            if (!lib_memcmp(f, v, 9))
                voiced++;
            r = pic_data_frame(&pd, frame_n++ % 21, f);
            for (int j = 0; (r == PIC_D_FAST || r == PIC_D_SIMPLE) && j < pd.out_n; j++)
                got[got_n++] = pd.out[j];
            wrong += dv_send_mic(777) != (held ? 777 : 0);
        }
        run(100);
    }
}

static void talk_begin(const uint8_t *p, uint32_t n)
{
    fresh();
    tx_guard_set_enabled(1);
    tx_guard_ptt(0);
    dv_send_unlock(DVS_PIC, 1, 1);
    touch();
    got_n = 0;
    voiced = wrong = frame_n = cuts = held = 0;
    CHECK_EQ(dv_send_pic_start(p, n), TXG_OK);
    CHECK_EQ(radio_tx.on, 1);
}

/* the PTT held while a picture goes out: the microphone with it, the
 * picture whole all the same */
static void test_picture_talk(void)
{
    static uint8_t data[50000];
    uint32_t most = 0, a;
    int all, left, v;

    for (unsigned i = 0; i < sizeof data; i++)
        data[i] = (uint8_t)(i * 7 + i / 251);
    while (dv_send_pic_s(most + 1) <= DV_SEND_PIC_MAX_S)
        most++;
    /* a few seconds of voice, the rest fast again */
    talk_begin(data, 6000);
    CHECK_EQ(dv_send_talking(&left), 0);
    CHECK_EQ(left, 118);
    air(3, 0);
    CHECK_EQ(voiced, 0);
    a = got_n;
    air(5, 1);
    CHECK_EQ(dv_send_talking(&left), 1);
    CHECK(left >= 169 && left <= 170);
    CHECK(voiced > 240);
    CHECK(got_n - a > 400 && got_n - a < 700);          /* 5 bytes a block, not 20 */
    v = voiced;
    air(60, 0);
    CHECK(voiced - v < 10);
    CHECK_EQ(radio_tx.on, 0);
    CHECK_EQ(wrong, 0);
    CHECK_EQ(got_n, 6000);
    CHECK_EQ(lib_memcmp(got, data, 6000), 0);
    dv_send_pic_at(&all);
    CHECK_EQ(all, 1);
    /* over while he talks: on until he lets go, then at once */
    talk_begin(data, 200);
    air(20, 1);
    CHECK_EQ(radio_tx.on, 1);
    CHECK_EQ(got_n, 200);
    dv_send_pic_at(&all);
    CHECK_EQ(all, 1);
    CHECK_EQ(dv_send_busy(), DVS_PIC);
    air(1, 0);
    CHECK_EQ(radio_tx.on, 0);
    /* held and never let go: three minutes, before tx_guard's own cut */
    talk_begin(data, most);
    a = now;
    air(400, 1);
    CHECK_EQ(radio_tx.on, 0);
    CHECK(now - a > 175000 && now - a <= 180000);
    CHECK_EQ(cuts, 0);
    CHECK(got_n < most);
    CHECK_EQ(lib_memcmp(got, data, got_n), 0);
    /* let go after the two minutes: over at once, no cut */
    talk_begin(data, most);
    air(140, 1);
    CHECK_EQ(radio_tx.on, 1);
    air(3, 0);
    CHECK_EQ(radio_tx.on, 0);
    CHECK_EQ(cuts, 0);
    /* let go before: over at the two minutes, no cut */
    talk_begin(data, most);
    a = now;
    air(40, 1);
    air(200, 0);
    CHECK_EQ(radio_tx.on, 0);
    CHECK(now - a > 115000 && now - a <= 120000);
    CHECK_EQ(cuts, 0);
    /* STOP and the dial, with the PTT held too */
    talk_begin(data, most);
    air(2, 1);
    dv_send_stop();
    air(1, 1);
    CHECK_EQ(radio_tx.on, 0);
    talk_begin(data, most);
    air(2, 1);
    radio_want_hz = radio.hz + 12500;
    air(1, 1);
    CHECK_EQ(radio_tx.on, 0);
    radio_want_hz = 0;
    held = 0;
    tx_guard_ptt(0);
    run(1200);
}

/* a picture goes on with its page closed: tuned away, it ends at once */
static void test_picture_tuned(void)
{
    static uint8_t data[2000];

    fresh();
    tx_guard_set_enabled(1);
    dv_send_unlock(DVS_PIC, 1, 1);
    touch();
    CHECK_EQ(dv_send_pic_start(data, sizeof data), TXG_OK);
    run(1000);
    CHECK_EQ(radio_tx.on, 1);
    radio_want_hz = radio.hz;           /* the same place named: not another */
    run(500);
    CHECK_EQ(radio_tx.on, 1);
    radio_want_hz = radio.hz + 12500;   /* the dial: radio.c moves only once it is over */
    run(200);
    CHECK_EQ(radio_tx.on, 0);
    CHECK_EQ(dv_send_busy(), -1);
    radio_want_hz = 0;
}

static void test_names(void)
{
    CHECK_EQ(dv_send_kind_of("reply"), DVS_REPLY);
    CHECK_EQ(dv_send_kind_of("MEM"), DVS_MEM);
    CHECK_EQ(dv_send_kind_of("me"), -1);
    CHECK_EQ(dv_send_kind_of(0), -1);
    CHECK_STR(dv_send_kind_name(DVS_MEM), "mem");
    CHECK_STR(dv_send_kind_name(5), "");
    CHECK_EQ(dv_send_unlock(7, 1, 1), -1);
    CHECK_EQ(dv_send_locked(-1), 1);
}

int main(void)
{
    test_arm();
    test_off_by_itself();
    test_reply();
    test_reply_busy();
    test_reply_limits();
    test_ptt_untouched();
    test_mem();
    test_names();
    test_picture();
    test_picture_tuned();
    test_picture_talk();
    return check_done("test_dv_send");
}
