/* ardop: ARDOP's session task (app/ardop.c) on the PC, with ardop_tx.c,
 * ardop_id.c, gen_tx.c and tx_guard.c as they are and the library's
 * session stood in for (its own tests are shackbox-modes' crates/ardop):
 * the task made when the page opens and gone when it closes (heap and
 * audio feed as before); set
 * up with our call and never answering calls; the 16 kHz feed at 12 kHz
 * to the demodulator, not while our own frame is on the air; CONNECT's
 * refusals (Transmit OFF, the bench lock, no touch, a bad call or
 * bandwidth, no call of our own, a session running) with nothing asked
 * and tx_guard's session limit left off; a session from CONNECT through
 * DISC to the closing ID, the limit on in it and off after; STOP (no ID);
 * the page closed mid-session (DISC and ID, then the task ends) and a far
 * station that never answers the DISC (aborted at ARDOP_CLOSE_MS); the
 * ID late: the session ended; the hour's frames nearly used: ended in
 * order too; how a session ended (no answer, busy, the bandwidth
 * refused, by the gateway) kept for the page; somebody on the frequency:
 * the call held, given up, or sent by CALL ANYWAY (#308). */
#include "rtos.h"
#include <stdio.h>
#include "lib.h"
#include "radio.h"
#include "kit_radio.h"
#include "settings.h"
#include "tx_guard.h"
#include "modes.h"
#include "shackbox_ardop.h"

struct radio_state radio;
struct radio_tx_state radio_tx;
volatile int radio_want_tx = -1, radio_tx_hold, radio_tx_end, radio_tx_digital;
volatile int radio_hold, radio_held, radio_want_dsp_flash;
int dsp_from_sd;
int remote_local(void) { return 1; }
int same_text(const char *a, const char *b)
{
    for (; *a && *b; a++, b++)
        if ((*a | 0x20) != (*b | 0x20))
            return 0;
    return *a == *b;
}
void say(const char *fmt, ...) { (void)fmt; }

static struct settings set;
void settings_get(struct settings *s) { *s = set; }

/* the kit's receive audio (apps/kit/kit_radio.h) */
static void (*audio_taker)(int16_t s);
int kit_rx_audio(int rx, void (*take)(int16_t s))
{
    CHECK_EQ(rx, KIT_RX_MAIN);
    audio_taker = take;
    return 0;
}

static int asks;
void radio_tx_ask(int seconds, int src)
{
    asks++;
    if (tx_guard_may_key(src, radio.hz, radio.mode, 1) != TXG_OK)
        return;
    radio_want_tx = seconds;
}

static int audio_enabled = 1, audio_src = RADIO_TX_AUDIO_AUTO, ahead_ms;
int radio_tx_audio_source(int src)
{
    if (!audio_enabled)
        return -1;
    audio_src = src;
    return 0;
}
int radio_tx_audio_feed(const int16_t *s, int n)
{
    (void)s;
    if (!audio_enabled || audio_src != RADIO_TX_AUDIO_ARM)
        return -1;
    ahead_ms += n / 48;
    return n;
}
int play_ahead_ms(void) { return ahead_ms; }

/* ---- the library, a stand-in: a little ARQ that the test moves on */
static int lib_inits, lib_listen = 1, lib_state = -1, lib_bw, lib_pushed, lib_aborts;
static int lib_frame_ready, lib_frame_left, lib_frames_heard, lib_pushed_on_air;
static char lib_call[16], lib_target[16];
static int lib_events[16], lib_ev_n;

static void lib_event(int ev)
{
    if (lib_ev_n < 16)
        lib_events[lib_ev_n++] = ev;
}

int sbx_ardop_init(const char *mycall, int bandwidth_hz, int forced)
{
    (void)forced;
    lib_inits++;
    if (!mycall || !*mycall)
        return -1;
    snprintf(lib_call, sizeof lib_call, "%s", mycall);
    lib_bw = bandwidth_hz;
    lib_state = SBX_ARDOP_ST_DISC;
    lib_listen = 1;                     /* the library's own: listening after init */
    lib_frames_heard = 0;
    return 0;
}
void sbx_ardop_listen(int on) { lib_listen = on; }
void sbx_ardop_timeout(int s) { (void)s; }
void sbx_ardop_leader(int ms) { (void)ms; }
int sbx_ardop_connect(const char *target, uint32_t now_ms)
{
    (void)now_ms;
    snprintf(lib_target, sizeof lib_target, "%s", target);
    lib_state = SBX_ARDOP_ST_CONREQ;
    lib_frame_ready = 1;                /* the ConReq */
    return 0;
}
void sbx_ardop_disconnect(uint32_t now_ms)
{
    (void)now_ms;
    if (lib_state == SBX_ARDOP_ST_CONREQ) {     /* crates/ardop: a call is just dropped */
        lib_state = SBX_ARDOP_ST_DISC;
        lib_frame_ready = 0;
        lib_event(SBX_ARDOP_EV_DISCONNECTED);
        return;
    }
    lib_state = SBX_ARDOP_ST_DISCONNECTING;
    lib_frame_ready = 1;                /* the DISC */
}
void sbx_ardop_abort(void)
{
    lib_aborts++;
    lib_state = SBX_ARDOP_ST_DISC;
    lib_frame_ready = 0;
}
/* the session's data: what the far station sent (lib_in), what we gave
 * the library to send (lib_out) */
static uint8_t lib_in[2048], lib_out[8192];
static int lib_in_n, lib_in_at, lib_out_n, lib_out_cap = 8192, lib_pending, lib_in_big;
int sbx_ardop_send(const uint8_t *d, int n)
{
    if (n > lib_out_cap - lib_out_n)
        n = lib_out_cap - lib_out_n;
    memcpy(lib_out + lib_out_n, d, (size_t)n);
    lib_out_n += n;
    lib_pending += n;
    return n;
}
int sbx_ardop_read(uint8_t *out, int max)
{
    int n = lib_in_n - lib_in_at;

    if (lib_in_big) {                   /* this many bytes of anything */
        n = max < lib_in_big ? max : lib_in_big;
        memset(out, 'x', (size_t)n);
        lib_in_big -= n;
        return n;
    }
    if (n > max)
        n = max;
    memcpy(out, lib_in + lib_in_at, (size_t)n);
    lib_in_at += n;
    return n;
}
int sbx_ardop_tx_pending(void) { return lib_pending; }
int sbx_ardop_state(void)
{
    return lib_state;
}
int sbx_ardop_event(void)
{
    int e;

    if (!lib_ev_n)
        return 0;
    e = lib_events[0];
    memmove(lib_events, lib_events + 1, (size_t)--lib_ev_n * sizeof lib_events[0]);
    return e;
}
int sbx_ardop_remote(char *out, int max)
{
    snprintf(out, (size_t)max, "%s", lib_target);
    return (int)strlen(out);
}
int sbx_ardop_bandwidth(void) { return lib_bw; }
int sbx_ardop_mode(void) { return 0; }
int sbx_ardop_speed(void) { return 200; }
void sbx_ardop_rx_push(const int16_t *x, int n, uint32_t now_ms)
{
    (void)x, (void)now_ms;
    lib_pushed += n;
    if (radio_tx.on)
        lib_pushed_on_air += n;
}
static int lib_last_type;
int sbx_ardop_rx_frames(void) { return lib_frames_heard; }
void sbx_ardop_rx_last(int *t, int *q, int *s, int *o) { *t = lib_last_type; *q = 80; *s = 10; *o = 0; }
int sbx_ardop_tx_poll(uint32_t now_ms)
{
    (void)now_ms;
    if (!lib_frame_ready)
        return 0;
    lib_frame_ready = 0;
    lib_frame_left = 12000;
    return 1;
}
int sbx_ardop_tx_audio(int16_t *out, int n)
{
    int k = 0;

    for (; k < n && lib_frame_left > 0; k++, lib_frame_left--)
        out[k] = (int16_t)(lib_frame_left & 1 ? 9000 : -9000);
    return k;
}
int sbx_ardop_tx_samples(void) { return 12000; }
static int lib_dones;
void sbx_ardop_tx_done(uint32_t now_ms)
{
    (void)now_ms;
    lib_dones++;
    if (lib_state == SBX_ARDOP_ST_DISCONNECTING) {     /* the far station's END: over */
        lib_state = SBX_ARDOP_ST_DISC;
        lib_event(SBX_ARDOP_EV_DISCONNECTED);
    }
}

#include "tx_at_dial.h"
#include "chan_air.h"
static int air_level = 150;             /* the S-meter's field: noise */
#include "../app/gen_tx.c"
#include "../app/ardop_id.c"
#include "../app/ardop_tx.c"
#include "../app/ardop.c"

#define HZ_20 14105000u

/* 10 ms: the ARDOP task's round, the radio's poll and the transmitter */
static void tick(void)
{
    tx_guard_clock(10);
    chan_air_ms(10, air_level + (int)(host_rtos_ticks / 10 % 5));
    host_tasks_run(1);                  /* the task: its vTaskDelay moves the clock 10 ms */
    gen_tx_poll();
    if (radio_want_tx > 0 && !radio_tx.on) {
        radio_tx.on = 1;
        tx_guard_keyed(1);
    } else if (radio_want_tx == 0 && radio_tx.on) {
        radio_tx.on = 0;
        tx_guard_keyed(0);
    }
    radio_want_tx = -1;
    ahead_ms = ahead_ms > 10 ? ahead_ms - 10 : 0;
}

static void run_ticks(int n)
{
    while (n-- > 0)
        tick();
}

/* the receive audio: @n samples of the 16 kHz feed */
static void feed(int n)
{
    for (int i = 0; i < n; i++)
        ardop_rx_sample((int16_t)(i * 37));
}

static void fresh(const char *call)
{
    memset(&set, 0, sizeof set);
    snprintf(set.ft8_call, sizeof set.ft8_call, "%s", call);
    radio.rx = 1;
    radio.hz = HZ_20;
    radio.mode = RADIO_USB;
    dsp_from_sd = 1;
    radio_tx.on = 0;
    radio_want_tx = -1;
    tx_guard_init();
    tx_guard_set_enabled(1);
    tx_guard_operator();
    gen_tx_unlock(GEN_TX_ARDOP, 0, 1);
    lib_ev_n = 0;
}

static struct ardop_status s_now(void)
{
    struct ardop_status s;

    ardop_status(&s);
    return s;
}

static void open_close(void)
{
    size_t used = host_heap_used;
    int blocks = host_heap_blocks;

    fresh("n0call");
    CHECK_EQ(ardop_open(), 0);
    CHECK(task != 0);
    run_ticks(3);
    CHECK_STR(lib_call, "N0CALL");      /* our call, upper case */
    CHECK_EQ(lib_bw, ARDOP_BW_DEFAULT);
    CHECK_EQ(lib_listen, 0);            /* never answers calls by itself */
    CHECK(audio_taker == ardop_rx_sample);
    CHECK(ardop_busy());
    CHECK_EQ(s_now().state, ARDOP_IDLE);
    CHECK(!s_now().no_call);
    /* 16 kHz in, 12 kHz to the demodulator */
    lib_pushed = 0;
    feed(1600);
    run_ticks(1);
    feed(1600);
    run_ticks(1);
    CHECK(lib_pushed >= 2400 - BLK && lib_pushed <= 2400);
    CHECK_EQ(lib_pushed % BLK, 0);
    /* closed: the task ends, the heap and the feed as before */
    ardop_close();
    run_ticks(3);
    CHECK_EQ(task, 0);
    CHECK_EQ(host_heap_used, used - 0);
    CHECK(!audio_taker);
    CHECK(!ardop_busy());
    CHECK_EQ(s_now().state, ARDOP_OFF);
    /* again: made again */
    CHECK_EQ(ardop_open(), 0);
    run_ticks(2);
    ardop_close();
    run_ticks(3);
    CHECK_EQ(task, 0);
    CHECK_EQ(host_heap_blocks, blocks);
    /* closed and opened before the task saw it: the same task goes on */
    CHECK_EQ(ardop_open(), 0);
    run_ticks(1);
    ardop_close();
    CHECK_EQ(ardop_open(), 0);
    run_ticks(3);
    CHECK(task != 0);
    ardop_close();
    run_ticks(3);
    CHECK_EQ(task, 0);
    /* no room in the heap: refused, said so */
    host_heap_largest = 1000;
    CHECK_EQ(ardop_open(), -1);
    CHECK(s_now().no_mem);
    host_heap_largest = (size_t)-1;
    CHECK_EQ(host_heap_used, used);
}

static void refusals(void)
{
    char t[16];

    /* no call of our own: receive only, CONNECT refused */
    fresh("");
    CHECK_EQ(ardop_open(), 0);
    run_ticks(3);
    CHECK(s_now().no_call);
    gen_tx_unlock(GEN_TX_ARDOP, 1, 1);
    tx_guard_operator();
    CHECK_EQ(ardop_connect("K1ABC", 500), TXG_LOCKED);
    ardop_close();
    run_ticks(3);

    fresh("N0CALL");
    CHECK_EQ(ardop_open(), 0);
    run_ticks(3);
    asks = 0;
    /* the bench lock */
    tx_guard_operator();
    CHECK_EQ(ardop_connect("K1ABC", 500), TXG_LOCKED);
    gen_tx_unlock(GEN_TX_ARDOP, 1, 1);
    /* Transmit OFF */
    tx_guard_set_enabled(0);
    CHECK_EQ(ardop_connect("K1ABC", 500), TXG_TX_OFF);
    tx_guard_set_enabled(1);
    /* no touch just now (the console's input is none) */
    tx_guard_clock(GEN_TX_PRESS_MS + 100);
    CHECK_EQ(ardop_connect("K1ABC", 500), TXG_NO_OPERATOR);
    tx_guard_operator();
    /* bad calls and bandwidths */
    CHECK_EQ(ardop_connect("K1", 500), TXG_LOCKED);
    CHECK_EQ(ardop_connect("K1 ABC", 500), TXG_LOCKED);
    CHECK_EQ(ardop_connect("K1ABC-16", 500), TXG_LOCKED);
    CHECK_EQ(ardop_connect("K1ABC-", 500), TXG_LOCKED);
    CHECK_EQ(ardop_connect("K1ABC-X", 500), TXG_LOCKED);
    CHECK_EQ(ardop_connect("K1ABCDEFGHI", 500), TXG_LOCKED);
    CHECK_EQ(ardop_connect(0, 500), TXG_LOCKED);
    CHECK_EQ(ardop_connect("K1ABC", 300), TXG_LOCKED);
    CHECK_EQ(target_ok("k1abc-15", t), 0);
    CHECK_STR(t, "K1ABC-15");
    CHECK_EQ(target_ok("K1ABC-7", t), 0);
    run_ticks(50);
    CHECK_EQ(asks, 0);
    CHECK(!tx_guard_ardop_in_session());        /* refused: no 240-an-hour limit */
    CHECK(!gen_tx_armed(GEN_TX_ARDOP));
    CHECK_STR(lib_target, "");
    ardop_close();
    run_ticks(3);
}

/* the far station answers the ConReq: connected */
static void far_answers(void)
{
    lib_state = SBX_ARDOP_ST_ISS;
    lib_frames_heard++;
    lib_event(SBX_ARDOP_EV_CONNECTED);
}

/* until no frame of ours is on the air, 9 s at most (the ID and a frame) */
static void until_quiet(void)
{
    for (int i = 0; i < 900 && (ardop_tx_on_air() || radio_tx.on); i++)
        tick();
}

/* the call asked for once it has listened (ardop_tx.h), and out */
static void called(void)
{
    int asks0 = asks;

    for (int i = 0; i < 400 && asks == asks0; i++)
        tick();
    CHECK_EQ(asks, asks0 + 1);
    until_quiet();
}

static void session(void)
{
    int asks0, dones0;

    fresh("N0CALL");
    memset(lib_target, 0, sizeof lib_target);
    CHECK_EQ(ardop_open(), 0);
    run_ticks(3);
    gen_tx_unlock(GEN_TX_ARDOP, 1, 1);
    tx_guard_operator();
    asks = 0;
    lib_dones = 0;
    lib_aborts = 0;
    CHECK_EQ(ardop_connect("k1abc", 1000), TXG_OK);
    CHECK(tx_guard_ardop_in_session());
    CHECK_EQ(tx_guard_per_hour(TXG_SRC_ARDOP), 240);
    run_ticks(2);
    CHECK_STR(lib_target, "K1ABC");
    CHECK_EQ(lib_bw, 1000);
    CHECK_EQ(lib_listen, 0);
    CHECK_EQ(s_now().state, ARDOP_CALLING);
    CHECK_EQ(asks, 0);                  /* listening first: the page just opened */
    CHECK_EQ(s_now().wait, ARDOP_WAIT_LISTEN);
    for (int i = 0; i < 400 && !asks; i++)
        tick();
    CHECK_EQ(asks, 1);                  /* the ConReq, keyed */
    CHECK_EQ(s_now().wait, ARDOP_WAIT_NO);
    /* a second CONNECT while calling: refused */
    tx_guard_operator();
    CHECK_EQ(ardop_connect("W1AW", 500), TXG_LOCKED);
    /* while our frame is on the air nothing goes to the demodulator */
    lib_pushed_on_air = 0;
    for (int i = 0; i < 20; i++) {
        feed(160);
        tick();
    }
    CHECK(radio_tx.on);
    CHECK_EQ(lib_pushed_on_air, 0);
    until_quiet();
    CHECK_EQ(lib_dones, 1);
    far_answers();
    run_ticks(2);
    CHECK_EQ(s_now().state, ARDOP_CONNECTED);
    CHECK_STR(s_now().remote, "K1ABC");
    CHECK_EQ(s_now().bandwidth, 1000);
    CHECK(s_now().in_session);
    /* a few frames */
    for (int k = 0; k < 5; k++) {
        lib_frames_heard++;
        lib_frame_ready = 1;
        run_ticks(2);
        until_quiet();
    }
    CHECK_EQ(asks, 6);
    CHECK_EQ(s_now().frames_sent, 6);
    /* DISCONNECT: the DISC frame, the event, the closing ID, then idle */
    asks0 = asks;
    dones0 = lib_dones;
    ardop_disconnect();
    run_ticks(2);
    until_quiet();
    CHECK_EQ(lib_dones, dones0 + 1);
    for (int i = 0; i < 800 && s_now().state != ARDOP_IDLE; i++)
        tick();
    CHECK_EQ(asks, asks0 + 2);          /* the DISC and the ID alone */
    CHECK_EQ(s_now().id_state, ARDOP_ID_SENT);
    CHECK_EQ(s_now().state, ARDOP_IDLE);
    CHECK(!tx_guard_ardop_in_session());
    CHECK(!gen_tx_armed(GEN_TX_ARDOP));
    CHECK(!radio_tx.on);
    /* STOP in a session: no ID */
    tx_guard_operator();
    CHECK_EQ(ardop_connect("K1ABC", 500), TXG_OK);
    called();
    far_answers();
    run_ticks(2);
    asks0 = asks;
    ardop_abort();
    run_ticks(20);
    CHECK_EQ(asks, asks0);
    CHECK_EQ(lib_state, SBX_ARDOP_ST_DISC);
    CHECK_EQ(s_now().id_state, ARDOP_ID_NOT_SENT);
    CHECK_EQ(s_now().state, ARDOP_IDLE);
    CHECK(!tx_guard_ardop_in_session());
    ardop_close();
    run_ticks(3);
    CHECK_EQ(task, 0);
}

/* a CONNECT, its ConReq out */
static void call_out(void)
{
    tx_guard_operator();
    CHECK_EQ(ardop_connect("K1ABC", 500), TXG_OK);
    called();
    CHECK_EQ(s_now().state, ARDOP_CALLING);
    CHECK_EQ(s_now().end, ARDOP_END_NONE);
}

static void until_idle(void)
{
    for (int i = 0; i < 1500 && s_now().state != ARDOP_IDLE; i++)
        tick();
    CHECK_EQ(s_now().state, ARDOP_IDLE);
    CHECK_EQ(s_now().id_state, ARDOP_ID_SENT);
    CHECK(!tx_guard_ardop_in_session());
}

/* how it ended, and the closing ID each time */
static void ends(void)
{
    static const struct { int ev, type, end; } w[] = {
        { SBX_ARDOP_EV_CONNECT_FAILED, 0, ARDOP_END_NO_ANSWER },
        { SBX_ARDOP_EV_REJECTED, 0x2D, ARDOP_END_BUSY },
        { SBX_ARDOP_EV_REJECTED, 0x2E, ARDOP_END_BANDWIDTH },
        { SBX_ARDOP_EV_DISCONNECTED, 0, ARDOP_END_DISC },
        { SBX_ARDOP_EV_TIMED_OUT, 0, ARDOP_END_TIMED_OUT },
    };
    int k;

    fresh("N0CALL");
    CHECK_EQ(ardop_open(), 0);
    run_ticks(3);
    gen_tx_unlock(GEN_TX_ARDOP, 1, 1);
    for (unsigned i = 0; i < sizeof w / sizeof w[0]; i++) {
        call_out();
        lib_last_type = w[i].type;
        lib_state = SBX_ARDOP_ST_DISC;
        lib_event(w[i].ev);
        until_idle();
        CHECK_EQ(s_now().end, w[i].end);
    }
    lib_last_type = 0;
    /* DISCONNECT while calling: dropped, the closing ID, idle */
    call_out();
    ardop_disconnect();
    until_idle();
    CHECK_EQ(s_now().end, ARDOP_END_DISC);

    /* the hour's frames nearly used: DISC and ID inside the limit, said */
    call_out();
    far_answers();
    run_ticks(2);
    for (k = 0; k < 300 && s_now().state == ARDOP_CONNECTED; k++) {
        lib_frames_heard++;
        lib_frame_ready = 1;
        run_ticks(2);
        until_quiet();
    }
    CHECK(k > 100 && k < 240);
    until_idle();
    CHECK_EQ(s_now().end, ARDOP_END_DISC);
    CHECK_EQ(s_now().why, TXG_BUDGET);
    /* and no new call that could not be ended in order */
    tx_guard_operator();
    CHECK_EQ(ardop_connect("K1ABC", 500), TXG_BUDGET);
    CHECK(!gen_tx_armed(GEN_TX_ARDOP));
    CHECK(!tx_guard_ardop_in_session());
    ardop_close();
    run_ticks(5);
    CHECK_EQ(task, 0);
}

static void page_closed(void)
{
    int asks0;

    /* in a session: DISC, the closing ID, then the task ends */
    fresh("N0CALL");
    CHECK_EQ(ardop_open(), 0);
    run_ticks(3);
    gen_tx_unlock(GEN_TX_ARDOP, 1, 1);
    tx_guard_operator();
    CHECK_EQ(ardop_connect("K1ABC", 500), TXG_OK);
    called();
    far_answers();
    run_ticks(2);
    asks0 = asks;
    ardop_close();
    CHECK(ardop_busy());                /* an app going back waits: the DISC and the ID first */
    for (int i = 0; i < 1500 && ardop_busy(); i++)
        tick();
    CHECK_EQ(task, 0);
    CHECK_EQ(asks, asks0 + 2);          /* the DISC and the ID */
    CHECK_EQ(ardop_tx_id_state(), ARDOP_ID_SENT);
    CHECK(!tx_guard_ardop_in_session());
    CHECK(!radio_tx.on);
    CHECK(!audio_taker);
    CHECK(!ardop_busy());

    /* the far station never ends it: aborted at ARDOP_CLOSE_MS, no ID */
    fresh("N0CALL");
    CHECK_EQ(ardop_open(), 0);
    run_ticks(3);
    gen_tx_unlock(GEN_TX_ARDOP, 1, 1);
    tx_guard_operator();
    CHECK_EQ(ardop_connect("K1ABC", 500), TXG_OK);
    called();
    far_answers();
    run_ticks(2);
    lib_dones = -1000000;               /* tx_done no longer ends the DISC: see below */
    lib_state = SBX_ARDOP_ST_ISS;
    ardop_close();
    run_ticks(2);
    lib_state = SBX_ARDOP_ST_DISCONNECTING;
    lib_frame_ready = 0;                /* no END ever comes */
    until_quiet();
    lib_state = SBX_ARDOP_ST_DISCONNECTING;
    for (int i = 0; i < ARDOP_CLOSE_MS / 10 + 300 && task; i++) {
        tick();
        if (lib_state == SBX_ARDOP_ST_DISC && lib_aborts)
            continue;
        if (!lib_aborts)
            lib_state = SBX_ARDOP_ST_DISCONNECTING;
    }
    CHECK_EQ(task, 0);
    CHECK(lib_aborts > 0);
    CHECK(!tx_guard_ardop_in_session());
    CHECK(!radio_tx.on);
    lib_dones = 0;
}

/* the session's data as a byte stream (ardop_data_*): nothing goes to
 * the library before the session is connected, nothing keys of its own
 * (CONNECT is still the operator's, through the same locks), bytes both
 * ways, the stream over with the session, the rings back to the heap */
static void data(void)
{
    size_t used = host_heap_used;
    uint8_t b[64];
    int idle = 0, asks0;
    size_t used_open;

    fresh("N0CALL");
    lib_in_n = lib_in_at = lib_out_n = lib_pending = 0;
    CHECK_EQ(ardop_open(), 0);
    run_ticks(3);
    used_open = host_heap_used;
    CHECK_EQ(ardop_data_attach(), 0);
    CHECK_EQ(ardop_data_attach(), -1);  /* one user */
    CHECK_EQ(ardop_data_link(&idle), ARDOP_LINK_WAIT);
    CHECK_EQ(idle, 1);
    asks0 = asks;
    CHECK_EQ(ardop_data_write((const uint8_t *)"[SID]\r", 6), 0);  /* not connected: refused */
    run_ticks(20);
    CHECK_EQ(asks, asks0);              /* attaching keys nothing */
    CHECK_EQ(lib_out_n, 0);
    CHECK_EQ(ardop_data_link(0), ARDOP_LINK_WAIT);

    /* CONNECT still locked (GEN_TX_BENCH_ARDOP): refused, the stream with it */
    gen_tx_unlock(GEN_TX_ARDOP, 0, 1);
    tx_guard_operator();
    CHECK(ardop_connect("K1ABC", 500) != TXG_OK);
    run_ticks(5);
    CHECK_EQ(asks, asks0);
    CHECK_EQ(lib_out_n, 0);

    /* the operator's CONNECT, unlocked as on the bench */
    gen_tx_unlock(GEN_TX_ARDOP, 1, 1);
    tx_guard_operator();
    CHECK_EQ(ardop_connect("K1ABC", 500), TXG_OK);
    run_ticks(3);
    CHECK_EQ(ardop_data_link(0), ARDOP_LINK_WAIT);      /* calling */
    called();
    far_answers();
    run_ticks(2);
    CHECK_EQ(ardop_data_link(&idle), ARDOP_LINK_UP);
    CHECK_EQ(ardop_data_write((const uint8_t *)"[SID]\r", 6), 6);
    CHECK_EQ(ardop_data_link(&idle), ARDOP_LINK_UP);
    CHECK_EQ(idle, 0);                  /* at once: a reader must not hang up on them */
    run_ticks(2);
    CHECK_EQ(lib_out_n, 6);
    CHECK(!memcmp(lib_out, "[SID]\r", 6));
    CHECK_EQ(ardop_data_link(&idle), ARDOP_LINK_UP);
    CHECK_EQ(idle, 0);                  /* the library still has it */
    lib_pending = 0;
    run_ticks(1);
    ardop_data_link(&idle);
    CHECK_EQ(idle, 1);
    /* the far station's bytes */
    memcpy(lib_in, ";PQ: 12345678\r>\r", 16);
    lib_in_n = 16;
    run_ticks(2);
    CHECK_EQ(ardop_data_read(b, sizeof b), 16);
    CHECK(!memcmp(b, ";PQ: 12345678\r", 14));
    CHECK_EQ(s_now().rx_bytes >= 16, 1);
    /* a lot at once: the library takes what it can, the rest waits */
    lib_out_cap = lib_out_n + 100;
    {
        static uint8_t big[ARDOP_DATA_RING];

        CHECK_EQ(ardop_data_write(big, 3000), 3000);
        run_ticks(80);
        CHECK_EQ(lib_out_n, 6 + 100);
        lib_out_cap = sizeof lib_out;
        run_ticks(80);
        CHECK_EQ(lib_out_n, 6 + 3000);
    }
    CHECK_EQ(s_now().speed, 200);
    /* the far station ends it with more for us than the ring holds: all
       of it first, then the end */
    while (ardop_data_read(b, sizeof b) > 0)
        ;
    lib_in_big = ARDOP_DATA_RING + 500;
    lib_state = SBX_ARDOP_ST_DISC;
    run_ticks(1);
    CHECK_EQ(ardop_data_link(0), ARDOP_LINK_UP);
    {
        int got = 0, n;

        for (int i = 0; i < 20; i++) {
            int l = ardop_data_link(0);

            while ((n = ardop_data_read(b, sizeof b)) > 0)
                got += n;
            if (l == ARDOP_LINK_ENDED)
                break;
            run_ticks(1);
        }
        CHECK_EQ(got, ARDOP_DATA_RING + 500);
    }
    /* the far station ends it: the stream over for good */
    lib_state = SBX_ARDOP_ST_DISC;
    lib_event(SBX_ARDOP_EV_DISCONNECTED);
    run_ticks(2);
    CHECK_EQ(ardop_data_link(0), ARDOP_LINK_ENDED);
    CHECK_EQ(ardop_data_write((const uint8_t *)"x", 1), 0);
    for (int i = 0; i < 800 && s_now().state != ARDOP_IDLE; i++)
        tick();
    CHECK(!radio_tx.on);
    ardop_data_detach();
    run_ticks(2);
    CHECK_EQ(host_heap_used, used_open);  /* the rings back; the task still there */

    /* attached, the page closed: ended */
    CHECK_EQ(ardop_data_attach(), 0);
    run_ticks(2);
    ardop_close();
    for (int i = 0; i < 1500 && task; i++)
        tick();
    CHECK_EQ(task, 0);
    CHECK_EQ(ardop_data_link(0), ARDOP_LINK_ENDED);
    ardop_data_detach();
    CHECK_EQ(host_heap_used, used);
    /* no heap: refused */
    host_heap_largest = 100;
    CHECK_EQ(ardop_data_attach(), -1);
    host_heap_largest = (size_t)-1;
    CHECK_EQ(host_heap_full, 0);
}

/* somebody on the frequency (#308): the call held, said on the page, given
 * up in words; STOP, DISC and the page closed while it waits */
static void in_use(void)
{
    int asks0, t;

    fresh("N0CALL");
    CHECK_EQ(ardop_open(), 0);
    run_ticks(200);
    gen_tx_unlock(GEN_TX_ARDOP, 1, 1);
    for (int k = 0; k < 5; k++) {
        air_level = 400;
        run_ticks(50);
        asks0 = asks;
        tx_guard_operator();
        CHECK_EQ(ardop_connect("K1ABC", 500), TXG_OK);
        run_ticks(300);
        CHECK_EQ(s_now().state, ARDOP_CALLING);
        CHECK_EQ(s_now().wait, ARDOP_WAIT_BUSY);
        CHECK(s_now().may_anyway);
        switch (k) {
        case 0:
            for (t = 300; t < 6000 && s_now().state != ARDOP_IDLE; t++)
                tick();
            CHECK(t * 10 >= 29000 && t * 10 <= 31000);
            CHECK_EQ(s_now().end, ARDOP_END_CHANNEL);
            CHECK_EQ(s_now().why, TXG_OK);
            break;
        case 1:
            ardop_abort();
            run_ticks(5);
            CHECK_EQ(ardop_call_anyway(), TXG_LOCKED);
            break;
        case 2:
            ardop_disconnect();
            run_ticks(5);
            CHECK_EQ(s_now().end, ARDOP_END_DISC);
            break;
        case 3:
            tx_guard_operator();
            CHECK_EQ(ardop_call_anyway(), TXG_OK);
            run_ticks(3);
            CHECK_EQ(asks, asks0 + 1);
            CHECK_EQ(s_now().wait, ARDOP_WAIT_NO);
            until_quiet();
            ardop_abort();
            run_ticks(5);
            asks0 = asks;
            break;
        case 4:
            ardop_close();
            run_ticks(5);
            CHECK_EQ(task, 0);
            break;
        }
        CHECK(!gen_tx_armed(GEN_TX_ARDOP));
        CHECK(!tx_guard_ardop_in_session());
        if (k < 4) {
            CHECK_EQ(s_now().state, ARDOP_IDLE);
            CHECK_EQ(s_now().id_state, k == 3 ? ARDOP_ID_NOT_SENT : ARDOP_ID_NONE);
        }
        air_level = 150;
        run_ticks(600);
        CHECK_EQ(asks, asks0);          /* not when he has gone either */
    }
}

int main(void)
{
    open_close();
    refusals();
    session();
    ends();
    page_closed();
    in_use();
    data();
    return check_done("test_ardop");
}
