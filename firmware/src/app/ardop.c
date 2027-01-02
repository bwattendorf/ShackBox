/* ARDOP on the radio: see ardop.h */
#include "FreeRTOS.h"
#include "task.h"
#include "ardop.h"
#include "ardop_id.h"
#include "ardop_tx.h"
#include "bring.h"
#include "chan_clear.h"
#include "gen_tx.h"
#include "heap_room.h"
#include "kit_radio.h"
#include "lib.h"
#include "log.h"
#include "remote.h"
#include "settings.h"
#include "shackbox_ardop.h"
#include "sstv_pic.h"
#include "tx_guard.h"

#undef LOG_TAG
#define LOG_TAG "ardop"

#define RING_N  8192u                   /* 0.5 s of the 16 kHz feed */
#define KEEP_N  (RING_N / 2)            /* fallen behind: this much kept */
#define BLK     240                     /* 20 ms at 12 kHz to the demodulator at a time */
#define POLL_MS 10
/* words: 12 KB. The library's ARQ and demodulator want about 4.5 KB of
 * stack (shackbox-modes' ARM frame sizes); the rest for libm and us. Not
 * measured on the radio: the status keeps what was never used (console
 * "ardop"). 10500 bytes deep by tools/stack_depth.py (sbx_ardop_init's
 * Arq::new): 12 kB left less than its 2 kB margin. */
#define STACK   3200

/* the receive ring */
static int16_t rx_ring[RING_N];
static volatile uint32_t ring_w;
static int16_t blk[BLK];
static struct sstv_rs rs;
static TaskHandle_t task;

enum { REQ_NONE, REQ_CONNECT, REQ_DISC, REQ_ABORT };

/* the gui task's asks; under a critical section */
static struct {
    int run;                            /* the page open */
    unsigned gen;                       /* moves on with each ask */
    int req;
    char target[ARDOP_TARGET_MAX + 1];
    int bw;
} want;

/* shared: under a critical section */
static struct ardop_status st = { .lib_state = -1, .bandwidth = ARDOP_BW_DEFAULT };

/* the task's own */
static struct {
    uint32_t r;                         /* the receive ring read to here */
    int n;                              /* samples in blk */
    int inited;                         /* sbx_ardop_init done with our call */
    int bw;                             /* asked */
    int closing;                        /* the page closed: ending */
    uint32_t close_at;
    int late_disc;                      /* the ID was late: DISC asked once */
    int connected_seen;
    int end;                            /* ARDOP_END_* */
    int aborted;                        /* STOP asked */
    unsigned ends;                      /* sessions over (their events) */
    char call[ARDOP_ID_CALL_MAX + 1];
    char target[ARDOP_TARGET_MAX + 1];
} t;

static uint32_t now_ms(void)
{
    return (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);
}

void ardop_rx_sample(int16_t s)
{
    rx_ring[ring_w % RING_N] = s;
    __asm__ volatile("" ::: "memory");  /* the sample in place before the count */
    ring_w++;
}

/* ------------------------------------------------------------ checks */

static int up(int c)
{
    return c >= 'a' && c <= 'z' ? c - 'a' + 'A' : c;
}

/* our call (FT8's, as WSPR's: console "ft8 call"), upper case, one an ID
 * can be made of and short enough: 0, else -1 */
static int my_call(char *call, int size)
{
    struct settings s;
    int n;

    settings_get(&s);
    for (n = 0; n < size - 1 && n < (int)sizeof s.ft8_call && s.ft8_call[n]; n++)
        call[n] = (char)up(s.ft8_call[n]);
    call[n] = 0;
    n = ardop_id_samples(call);
    return n > 0 && n <= ARDOP_ID_MAX_MS * (ARDOP_ID_RATE / 1000) ? 0 : -1;
}

/* "CALL" or "CALL-SSID" (SSID 0..15): the station to call, made upper case
 * into @out; 0, else -1 */
static int target_ok(const char *s, char *out)
{
    int n = 0, chars = 0, dash = -1;

    if (!s)
        return -1;
    for (; s[n]; n++) {
        int c = up(s[n]);

        if (n >= ARDOP_TARGET_MAX)
            return -1;
        if (c == '-' && dash < 0 && chars >= 3) {
            dash = n;
        } else if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) {
            if (dash < 0)
                chars++;
            else if (c > '9')
                return -1;              /* the SSID: digits */
        } else {
            return -1;
        }
        out[n] = (char)c;
    }
    out[n] = 0;
    if (chars < 3 || (dash >= 0 && (n - dash < 2 || n - dash > 3)))
        return -1;
    if (dash >= 0 && n - dash == 3 && (out[dash + 1] - '0') * 10 + out[dash + 2] - '0' > 15)
        return -1;
    return 0;
}

static int bw_ok(int bw)
{
    return bw == 200 || bw == 500 || bw == 1000 || bw == 2000;
}

/* ------------------------------------------------------------ the task */

/* the library set up for our call at @bw, never answering calls */
static int lib_init(int bw)
{
    if (my_call(t.call, sizeof t.call) || sbx_ardop_init(t.call, bw, 0)) {
        t.inited = 0;
        return -1;
    }
    sbx_ardop_listen(0);                /* only the operator's own sessions (ardop.h) */
    t.inited = 1;
    t.bw = bw;
    return 0;
}

static int session_on(int s)
{
    return s >= SBX_ARDOP_ST_CONREQ && s <= SBX_ARDOP_ST_DISCONNECTING;
}

/* the gui task's ask, taken */
static void take(int req, const char *target, int bw, uint32_t now)
{
    switch (req) {
    case REQ_CONNECT:
        /* a session already running: refused by ardop_connect; an
           older ask let go here too */
        if (session_on(sbx_ardop_state()) || lib_init(bw) || ardop_tx_session(t.call, now) ||
            sbx_ardop_connect(target, now)) {
            LOGW("CONNECT %s: not started", target);
            taskENTER_CRITICAL();
            st.why = TXG_LOCKED;
            taskEXIT_CRITICAL();
            gen_tx_disarm(GEN_TX_ARDOP);        /* nothing keyed: disarmed, the session's limit off */
            tx_guard_ardop_session(0);
            return;
        }
        memcpy(t.target, target, sizeof t.target);
        t.late_disc = 0;
        t.connected_seen = 0;
        t.end = ARDOP_END_NONE;
        t.aborted = 0;
        LOGI("calling %s at %d Hz", target, bw);
        break;
    case REQ_DISC:
        if (session_on(sbx_ardop_state()))
            sbx_ardop_disconnect(now);  /* DISC, then the event and the closing ID */
        break;
    case REQ_ABORT:
        t.aborted = 1;
        ardop_tx_stop();                /* no more frames, the library aborted, no ID */
        break;
    }
}

/* the receive audio to 12 kHz, to the demodulator (not our own frames:
 * while one is on the air the feed is dropped) */
static void receive(uint32_t now)
{
    uint32_t w = ring_w, lost = 0;
    int16_t y;

    if (!t.inited || ardop_tx_on_air()) {
        t.r = w;
        t.n = 0;
        sstv_rs_reset(&rs);
        return;
    }
    if (w - t.r > RING_N - BLK * 2) {   /* fallen behind: the oldest gone */
        lost = w - t.r - KEEP_N;
        t.r = w - KEEP_N;
    }
    while (t.r != w) {
        if (!sstv_rs_put(&rs, rx_ring[t.r++ % RING_N], &y))
            continue;
        blk[t.n++] = y;
        if (t.n == BLK) {
            sbx_ardop_rx_push(blk, BLK, now);
            ardop_tx_hear(blk, BLK, t.bw, now);
            t.n = 0;
        }
    }
    if (lost) {
        taskENTER_CRITICAL();
        st.lost += lost;
        taskEXIT_CRITICAL();
    }
}

#define T_CONREJBUSY 0x2D              /* crates/ardop frames.rs CON_REJ_BUSY */

/* how an event ended the session */
static int end_of(int ev)
{
    int type = 0, q, snr, off;

    switch (ev) {
    case SBX_ARDOP_EV_CONNECT_FAILED:
        return ARDOP_END_NO_ANSWER;
    case SBX_ARDOP_EV_REJECTED:         /* by the frame just heard */
        sbx_ardop_rx_last(&type, &q, &snr, &off);
        return type == T_CONREJBUSY ? ARDOP_END_BUSY : ARDOP_END_BANDWIDTH;
    case SBX_ARDOP_EV_TIMED_OUT:
        return ARDOP_END_TIMED_OUT;
    }
    if (ardop_tx_no_channel())
        return ARDOP_END_CHANNEL;
    return ardop_tx_why() != TXG_OK || t.aborted ? ARDOP_END_TX : ARDOP_END_DISC;
}

/* the session's events: its orderly ends send the closing ID */
static void events(void)
{
    int ev;

    while ((ev = sbx_ardop_event()) > 0) {
        taskENTER_CRITICAL();
        st.last_event = ev;
        taskEXIT_CRITICAL();
        switch (ev) {
        case SBX_ARDOP_EV_CONNECTED:
            t.connected_seen = 1;
            LOGI("connected");
            break;
        case SBX_ARDOP_EV_CONNECT_FAILED:
        case SBX_ARDOP_EV_REJECTED:
        case SBX_ARDOP_EV_DISCONNECTED:
        case SBX_ARDOP_EV_TIMED_OUT:
            LOGI("session over (event %d)", ev);
            t.ends++;                   /* a data stream on it ends too */
            t.end = end_of(ev);
            ardop_tx_close();           /* the closing ID if we keyed, then disarmed */
            break;
        }
    }
}

/* ------------------------------------------------------------ the data */

/* the byte stream another module takes over the session (ardop_data_*):
 * from the heap while attached */
struct pipe {
    struct bring rx, tx;
    uint8_t rx_buf[ARDOP_DATA_RING], tx_buf[ARDOP_DATA_RING];
    volatile int link;                  /* ARDOP_LINK_* */
    volatile int idle;                  /* nothing of ours waiting or unacknowledged */
    int ends0;                          /* the task's t.ends when it first saw it; -1 not yet */
};
static struct pipe *pipe;               /* under a critical section */
static int pipe_using, pipe_free_later;

int ardop_data_attach(void)
{
    struct pipe *p;
    int busy;

    taskENTER_CRITICAL();
    busy = pipe != 0;
    taskEXIT_CRITICAL();
    if (busy || !heap_room(sizeof *p) || !(p = pvPortMalloc(sizeof *p)))
        return -1;
    bring_init(&p->rx, p->rx_buf, ARDOP_DATA_RING);
    bring_init(&p->tx, p->tx_buf, ARDOP_DATA_RING);
    p->link = ARDOP_LINK_WAIT;
    p->idle = 1;
    p->ends0 = -1;
    taskENTER_CRITICAL();
    pipe = p;
    taskEXIT_CRITICAL();
    return 0;
}

void ardop_data_detach(void)
{
    struct pipe *p = 0;

    taskENTER_CRITICAL();
    if (!pipe_using)
        p = pipe;
    else
        pipe_free_later = 1;
    pipe = pipe_using ? pipe : 0;
    taskEXIT_CRITICAL();
    if (p)
        vPortFree(p);
}

int ardop_data_read(uint8_t *out, int cap)
{
    return pipe ? bring_get(&pipe->rx, out, cap) : 0;
}

int ardop_data_write(const uint8_t *d, int n)
{
    if (!pipe || pipe->link != ARDOP_LINK_UP || (n = bring_put(&pipe->tx, d, n)) <= 0)
        return 0;
    pipe->idle = 0;                     /* at once, not at the task's next round: these must still go out */
    return n;
}

int ardop_data_link(int *idle)
{
    struct pipe *p = pipe;

    if (idle)
        *idle = p ? p->idle : 1;
    if (!task)
        return ARDOP_LINK_ENDED;        /* the page (and its task) gone */
    return p ? p->link : ARDOP_LINK_ENDED;
}

/* the task: the session's data to and from the pipe (or counted and
 * dropped without one) */
static void data_move(int ls)
{
    struct pipe *p, *give = 0;
    uint8_t data[64];
    int k;

    taskENTER_CRITICAL();
    p = pipe;
    pipe_using = p != 0;
    taskEXIT_CRITICAL();
    while (t.inited && (k = p ? (int)bring_room(&p->rx) : (int)sizeof data) > 0) {
        if (k > (int)sizeof data)
            k = sizeof data;
        if ((k = sbx_ardop_read(data, k)) <= 0)
            break;
        if (p)
            bring_put(&p->rx, data, k);
        taskENTER_CRITICAL();
        st.rx_bytes += (uint32_t)k;
        taskEXIT_CRITICAL();
    }
    if (p) {
        int up = t.inited && session_on(ls) && t.connected_seen && ls != SBX_ARDOP_ST_DISCONNECTING;

        if (up && (k = bring_peek(&p->tx, data, sizeof data)) > 0 && (k = sbx_ardop_send(data, k)) > 0)
            bring_drop(&p->tx, k);
        if (p->ends0 < 0)
            p->ends0 = (int)t.ends;     /* sessions over before it was attached: not its */
        if (p->link == ARDOP_LINK_ENDED)
            ;                           /* stays ended */
        else if (up)
            p->link = ARDOP_LINK_UP;
        else if (t.inited && !bring_room(&p->rx) && p->link == ARDOP_LINK_UP)
            ;                           /* over, but the library may have more for the reader: next round */
        else if (p->link == ARDOP_LINK_UP || t.closing || (int)t.ends != p->ends0)
            p->link = ARDOP_LINK_ENDED; /* the session over (or it never came): the stream with it */
        p->idle = !bring_used(&p->tx) && (!t.inited || !ardop_tx_data_pending());
    }
    taskENTER_CRITICAL();
    pipe_using = 0;
    if (pipe_free_later) {
        pipe_free_later = 0;
        give = pipe;
        pipe = 0;
    }
    taskEXIT_CRITICAL();
    if (give)
        vPortFree(give);
}

static void status(void)
{
    struct ardop_status s;
    int type = 0, q = 0, snr = 0, off = 0, ls = t.inited ? sbx_ardop_state() : -1;
    int k;

    data_move(ls);
    taskENTER_CRITICAL();
    s = st;
    taskEXIT_CRITICAL();
    s.lib_state = ls;
    s.no_call = !t.inited;
    if (t.inited) {
        sbx_ardop_rx_last(&type, &q, &snr, &off);
        s.frames_heard = sbx_ardop_rx_frames();
        s.quality = q;
        s.snr_db = snr;
        if (session_on(ls)) {
            s.bandwidth = sbx_ardop_bandwidth();
            k = sbx_ardop_remote(s.remote, sizeof s.remote);
            s.remote[k > 0 && k < (int)sizeof s.remote ? k : 0] = 0;
            s.speed = sbx_ardop_speed();
        } else {
            s.speed = 0;
            s.bandwidth = t.bw;
        }
    }
    memcpy(s.target, t.target, sizeof s.target);
    s.frames_sent = ardop_tx_frames();
    s.on_air = ardop_tx_on_air();
    s.in_session = tx_guard_ardop_in_session();
    s.why = ardop_tx_why() != TXG_OK ? ardop_tx_why() : s.why;
    s.id_state = ardop_tx_id_state();
    s.end = t.end;
    s.wait = !t.inited ? ARDOP_WAIT_NO : ardop_tx_waiting() == CHAN_W_BUSY ? ARDOP_WAIT_BUSY
             : ardop_tx_waiting() == CHAN_W_LISTEN ? ARDOP_WAIT_LISTEN : ARDOP_WAIT_NO;
    s.channel = t.inited ? ardop_tx_channel(now_ms()) : CHAN_L_UNKNOWN;
    s.may_anyway = s.wait != ARDOP_WAIT_NO && ardop_tx_may_anyway();
    s.state = t.closing ? ARDOP_ENDING
              : ls == SBX_ARDOP_ST_CONREQ || ls == SBX_ARDOP_ST_ISS_CONACK ? ARDOP_CALLING
              : ls == SBX_ARDOP_ST_DISCONNECTING ? ARDOP_ENDING
              : session_on(ls) ? ARDOP_CONNECTED
              : gen_tx_armed(GEN_TX_ARDOP) || ardop_tx_on_air() ? ARDOP_ENDING  /* the closing ID */
              : ARDOP_IDLE;
    s.stack_free = (uint32_t)uxTaskGetStackHighWaterMark(0) * sizeof(StackType_t);
    s.task = 1;
    taskENTER_CRITICAL();
    st = s;
    taskEXIT_CRITICAL();
}

/* the page gone: ended in order, or at ARDOP_CLOSE_MS aborted. 1: done */
static int closed(uint32_t now)
{
    int ls = t.inited ? sbx_ardop_state() : -1;

    if (!t.closing) {
        t.closing = 1;
        t.close_at = now;
        if (session_on(ls))
            sbx_ardop_disconnect(now);
        else if (gen_tx_armed(GEN_TX_ARDOP) && !ardop_tx_on_air() && !ardop_tx_closing())
            ardop_tx_stop();            /* armed, nothing to say: let go (a closing ID goes on) */
    }
    if (!session_on(ls) && !ardop_tx_on_air() && !gen_tx_armed(GEN_TX_ARDOP))
        return 1;
    if (now - t.close_at >= ARDOP_CLOSE_MS && !ardop_tx_on_air()) {
        ardop_tx_stop();                /* too long: at once, no ID */
        ardop_tx_poll(now);
        return 1;
    }
    return 0;
}

/* one round of the task, every POLL_MS (the tests call it too). 1: the
 * task ends */
static int ardop_step(void)
{
    uint32_t now = now_ms();
    unsigned g;
    int req = REQ_NONE, bw = 0, run;
    char target[ARDOP_TARGET_MAX + 1];
    static unsigned gen_seen;

    taskENTER_CRITICAL();
    g = want.gen;
    run = want.run;
    if (g != gen_seen) {
        gen_seen = g;
        req = want.req;
        want.req = REQ_NONE;
        bw = want.bw;
        memcpy(target, want.target, sizeof target);
    }
    taskEXIT_CRITICAL();
    if (run && t.closing)
        t.closing = 0;                  /* opened again while ending: the end goes on as a DISC */
    if (run && req != REQ_NONE)
        take(req, target, bw, now);
    receive(now);
    if (t.inited)
        events();
    if (t.inited && ardop_tx_id_late() && !t.late_disc && session_on(sbx_ardop_state())) {
        t.late_disc = 1;                /* 97.119: no room for the ID: ended, the ID at its end */
        LOGW("no frame left room for the ID: disconnecting");
        sbx_ardop_disconnect(now);
    }
    if (t.inited && !t.late_disc && session_on(sbx_ardop_state()) && ardop_tx_hour_late()) {
        t.late_disc = 1;                /* ended in order while the DISC and the ID still fit */
        LOGW("the hour's frames nearly used: disconnecting");
        taskENTER_CRITICAL();
        st.why = TXG_BUDGET;
        taskEXIT_CRITICAL();
        sbx_ardop_disconnect(now);
    }
    if (t.inited || ardop_tx_on_air())
        ardop_tx_poll(now);
    if (t.inited && ardop_tx_no_channel() && sbx_ardop_state() == SBX_ARDOP_ST_CONREQ)
        sbx_ardop_disconnect(now);      /* never clear: the call dropped, its event says so */
    status();
    return !run && closed(now);
}

/* the page closed meanwhile: the task ends (its handle let go in the
 * same critical section that reads the ask, so a new open makes a new
 * one); else it goes on */
static int leave(void)
{
    int bye;

    taskENTER_CRITICAL();
    bye = !want.run;
    if (bye)
        task = 0;
    taskEXIT_CRITICAL();
    return bye;
}

static void ardop_task(void *arg)
{
    (void)arg;
    portTASK_USES_FLOATING_POINT();     /* the library is built hard-float */
    memset(&t, 0, sizeof t);
    t.bw = ARDOP_BW_DEFAULT;
    if (lib_init(ARDOP_BW_DEFAULT))
        LOGW("no call of our own (console: ft8 call): receive only, CONNECT refused");
    sstv_rs_reset(&rs);
    t.r = ring_w;                       /* from now: nothing heard before */
    kit_rx_audio(KIT_RX_MAIN, ardop_rx_sample);
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(POLL_MS));
        if (ardop_step() && leave())
            break;
    }
    kit_rx_audio(KIT_RX_MAIN, 0);
    gen_tx_disarm(GEN_TX_ARDOP);        /* (already: closed() saw to it) */
    tx_guard_ardop_session(0);
    taskENTER_CRITICAL();
    st.task = 0;
    st.state = ARDOP_OFF;
    taskEXIT_CRITICAL();
    LOGI("stopped, %lu bytes of stack never used", (unsigned long)st.stack_free);
    vTaskDelete(0);                     /* the stack back to the heap (the idle task frees it) */
}

/* ------------------------------------------------------------ the gui task */

int ardop_open(void)
{
    int make;

    /* a task still ending (closed just now) goes on: it looks at want.run
       and lets its handle go in one critical section (leave()) */
    taskENTER_CRITICAL();
    want.run = 1;
    want.req = REQ_NONE;
    want.gen++;
    make = !task;
    taskEXIT_CRITICAL();
    if (!make)
        return 0;
    if (!heap_room(HEAP_TASK(STACK)) ||
        xTaskCreate(ardop_task, "ardop", STACK, 0, tskIDLE_PRIORITY + 1, &task) != pdPASS) {
        task = 0;
        taskENTER_CRITICAL();
        want.run = 0;
        st.no_mem = 1;
        taskEXIT_CRITICAL();
        LOGE("no room for the ARDOP task (%u bytes free)", (unsigned)xPortGetFreeHeapSize());
        return -1;
    }
    taskENTER_CRITICAL();
    st.task = 1;
    st.no_mem = 0;
    st.why = TXG_OK;
    taskEXIT_CRITICAL();
    return 0;
}

void ardop_close(void)
{
    taskENTER_CRITICAL();
    want.run = 0;
    want.req = REQ_NONE;
    want.gen++;
    taskEXIT_CRITICAL();
}

int ardop_busy(void)
{
    return task != 0;
}

static void ask(int req, const char *target, int bw)
{
    taskENTER_CRITICAL();
    want.req = req;
    if (target)
        memcpy(want.target, target, sizeof want.target);
    want.bw = bw;
    want.gen++;
    taskEXIT_CRITICAL();
}

/* CONNECT refused after the touch was taken: nothing stays armed */
static int not_called(int why)
{
    gen_tx_disarm(GEN_TX_ARDOP);
    tx_guard_ardop_session(0);
    return why;
}

int ardop_connect(const char *target, int bw_hz)
{
    char to[ARDOP_TARGET_MAX + 1], me[ARDOP_ID_CALL_MAX + 1];
    struct ardop_status s;
    int why;

    if (!tx_guard_enabled())
        return TXG_TX_OFF;              /* the master switch first */
    ardop_status(&s);
    if (!s.task || s.state != ARDOP_IDLE || target_ok(target, to) || !bw_ok(bw_hz) || my_call(me, sizeof me))
        return TXG_LOCKED;
    why = ardop_tx_arm();               /* the bench lock, a touch just now */
    if (why != TXG_OK)
        return why;
    why = tx_guard_ardop_session(1);    /* the 240-an-hour limit: the operator's session */
    if (why == TXG_OK && ardop_tx_hour_late())
        why = TXG_BUDGET;               /* no room in the hour for a call and its end */
    if (why != TXG_OK)
        return not_called(why);
    taskENTER_CRITICAL();
    st.why = TXG_OK;
    taskEXIT_CRITICAL();
    ask(REQ_CONNECT, to, bw_hz);
    return TXG_OK;
}

void ardop_disconnect(void)
{
    ask(REQ_DISC, 0, 0);
}

int ardop_call_anyway(void)
{
    struct ardop_status s;

    ardop_status(&s);
    return s.may_anyway ? ardop_tx_anyway() : TXG_LOCKED;
}

void ardop_abort(void)
{
    ardop_tx_stop();                    /* at once, from here too: disarmed */
    ask(REQ_ABORT, 0, 0);
}

void ardop_status(struct ardop_status *out)
{
    taskENTER_CRITICAL();
    *out = st;
    taskEXIT_CRITICAL();
}

/* ------------------------------------------------------------ the console */

static const char *state_name(int s)
{
    static const char *const n[] = { "off", "idle", "calling", "connected", "ending" };

    return s >= 0 && s <= ARDOP_ENDING ? n[s] : "?";
}

int ardop_cmd(int argc, char **argv)
{
    struct ardop_status s;

    (void)argv;
    if (argc)
        return CMD_USAGE;
    ardop_status(&s);
    say("ARDOP: %s%s%s; library state %d, %d Hz; %s %s%s%s\n", state_name(s.state), s.task ? "" : " (page closed)",
        s.no_call ? ", no call of our own (ft8 call)" : "", s.lib_state, s.bandwidth,
        s.target[0] ? "called" : "", s.target, s.remote[0] ? ", answered by " : "", s.remote);
    say("  heard %d frames (last quality %d, SNR %d dB); sent %d; %s; 240/h session limit %s; last refusal: %s\n",
        s.frames_heard, s.quality, s.snr_db, s.frames_sent, s.on_air ? "ON THE AIR" : "receiving",
        s.in_session ? "on" : "off", s.why == TXG_OK ? "none" : gen_tx_why_text(s.why));
    say("  the frequency: %s%s\n", s.channel == CHAN_L_FREE ? "clear" : s.channel == CHAN_L_BUSY ? "in use" : "not known yet",
        s.wait != ARDOP_WAIT_NO ? "; the call waits" : "");
    say("  closing ID %s; data in %lu bytes; %lu samples lost; %lu bytes of stack never used; %s\n",
        s.id_state == ARDOP_ID_SENT ? "sent" : s.id_state == ARDOP_ID_NOT_SENT ? "NOT sent: identify by hand"
        : s.id_state == ARDOP_ID_SENDING ? "sending" : "-",
        (unsigned long)s.rx_bytes, (unsigned long)s.lost, (unsigned long)s.stack_free,
        ardop_tx_locked() ? "TX locked (bench check first)" : "TX unlocked from the console (NOT bench-checked)");
    return CMD_OK;
}

int ardop_locked(void)
{
    return ardop_tx_locked();
}
