/* dv_send.c: D-STAR's DV memory send and automatic reply on the PC, with
 * tx_guard's own decisions and radio.c played by the test (an ask keys
 * through tx_guard_may_key, as radio.c tx_poll does).
 *   - the reply: armed only by a touch, with Transmit ON, unlocked, in DV
 *     and "ON" chosen; OFF at every start whatever is saved; OFF by itself
 *     after the idle time without a touch, Transmit OFF, the lock, the
 *     radio leaving DV; answers only a new D-STAR call to our call heard
 *     direct, after its delay, not while a call is on, not the same caller
 *     twice in its time, its header to the caller and silence in place of
 *     the microphone; tx_guard's own limits hold it.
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

struct radio_state radio;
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

#include "../app/dv_set.c"
#include "../app/dv_send.c"

#define HZ_2M 145500000u

static uint32_t now;

/* @ms of time: the radio task's clock (tx_guard) and the gui poll every 100 ms */
static void run(uint32_t ms)
{
    for (uint32_t t = 0; t < ms; t += 100) {
        now += 100;
        tx_guard_clock(100);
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
    run(DV_REPLY_IDLE_MS - 1000);
    CHECK_EQ(dv_reply_armed(), 1);
    touch();                                            /* a touch keeps it */
    run(DV_REPLY_IDLE_MS - 1000);
    CHECK_EQ(dv_reply_armed(), 1);
    run(2000);
    CHECK_EQ(dv_reply_armed(), 0);                      /* the idle time without a touch */
    CHECK_EQ(dv_reply_off_why(), TXG_NO_OPERATOR);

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
    run(200);
    CHECK_EQ(asks, 1);
    CHECK_EQ(asked_src, TXG_SRC_DVREPLY);
    radio_tx_ask(0, TXG_SRC_ASKED);
    run(100);
}

static void test_reply_limits(void)
{
    int keyed = 0, tries = tx_guard_rules[TXG_SRC_DVREPLY].tries;
    char call[8] = "K1AA0";

    /* tx_guard's limits: 30 s apart, then its tries without a touch (the
       arming's idle time is longer than all of this) */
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
    for (int i = 0; i < tries; i++) {           /* then one each 31 s, no touch */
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
    CHECK_EQ(keyed, tries);                     /* the last refused: its tries used */
    CHECK_EQ(last_why, TXG_NO_REPLY);
    CHECK_EQ(dv_reply_armed(), 1);
    touch();                                    /* a touch: again */
    run(31000);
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
    test_reply_limits();
    test_ptt_untouched();
    test_mem();
    test_names();
    return check_done("test_dv_send");
}
