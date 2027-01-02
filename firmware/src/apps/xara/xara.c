/* XARA's session task: see xara.h */
#include "FreeRTOS.h"
#include "task.h"
#include "app_kit.h"
#include "chan_clear.h"
#include "kit_radio.h"
#include "kit_time.h"
#include "lib.h"
#include "log.h"
#include "settings.h"
#include "shackbox_xara.h"
#include "sstv_pic.h"
#include "tx_guard.h"
#include "xara.h"
#include "xara_tx.h"

#undef LOG_TAG
#define LOG_TAG "xara"

#define RING_N   8192u                  /* 0.5 s of the 16 kHz feed */
#define KEEP_N   (RING_N / 2)           /* fallen behind: this much kept */
#define POLL_MS  10
#define Q_N      8192u                  /* each way: the bytes waiting between the task and the rest */
/* words: 32 KB. The library's frames are not measured on the radio; the
 * status keeps what was never used (console "xara"). */
/* words: 160 KB. What we send is compressed on it: the library's deflate
 * has one frame of 64 KB, 100 KB with what is over and under it
 * (tools/stack_depth.py at the link; it was 32 KB until 2026-12-25) */
#define STACK    40960
#define SPANS    4

static int16_t rx_ring[RING_N] __attribute__((aligned(4)));
static volatile uint32_t ring_w;
static struct sstv_rs rs;
static TaskHandle_t task;

/* bytes to send (any task puts, the task takes) and received (the task
 * puts, any task takes): under a critical section */
static uint8_t out_q[Q_N], in_q[Q_N];
static uint32_t out_w, out_r, in_w, in_r;

enum { REQ_NONE, REQ_CONNECT, REQ_DISC, REQ_ABORT, REQ_MODE, REQ_BENCH };

/* the other tasks' asks; under a critical section */
static struct {
    unsigned gen;
    int req;
    char target[XARA_CALL_MAX + 1];
    int mode;
    int seconds;
} want;

/* shared: under a critical section */
static struct xara_status st = { .lib_state = -1, .mode = XARA_MODE_DEFAULT };
static struct xara_bench_result bench_res;

/* the task's own */
static struct {
    uint32_t r;                         /* the receive ring read to here */
    int n;                              /* samples in blk */
    int heap_ok;                        /* the library's heap lent and enough for 2300 */
    uint32_t heap_total;
    int inited;                         /* sbx_xara_init done */
    int mode;
    int session;                        /* the operator's CONNECT, until its end */
    uint32_t air_ms;                    /* on the air: the modem's clock from here */
    uint32_t cpu_ticks, audio_n;        /* the receiver's time, its samples, this second */
    char call[XARA_CALL_MAX + 1];
    int16_t blk[XARA_BLK], tx[XARA_BLK];
} t;

static uint32_t now_ms(void)
{
    return (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);
}

void xara_rx_sample(int16_t s)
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

int xara_call_ok(const char *s, char *out)
{
    int n = 0, chars = 0, dash = -1;

    if (!s)
        return -1;
    for (; s[n]; n++) {
        int c = up(s[n]);

        if (n >= XARA_CALL_MAX)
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

int xara_mode_ok(int mode)
{
    return mode == 500 || mode == 2300 || mode == 2750;
}

/* our call (FT8's, as ARDOP's: console "ft8 call"): 0, else -1 */
static int my_call(char *call, int size)
{
    struct settings s;
    char raw[XARA_CALL_MAX + 1];
    int n;

    settings_get(&s);
    for (n = 0; n < size - 1 && n < XARA_CALL_MAX && n < (int)sizeof s.ft8_call && s.ft8_call[n]; n++)
        raw[n] = s.ft8_call[n];
    raw[n] = 0;
    return xara_call_ok(raw, call);
}

/* ------------------------------------------------------------ the heap */

/* the app's RAM to the library: the biggest span first (sbx_xara_heap),
 * the others added; enough for HF 2300 or not */
static int lend(void)
{
    struct app_kit_span sp[SPANS];
    int n = app_kit_spans(sp, SPANS), first = -1;

    for (int i = 0; i < n; i++)
        if (first < 0 || sp[i].len > sp[first].len)
            first = i;
    if (first < 0 || sbx_xara_heap(sp[first].at, sp[first].len)) {
        LOGE("no heap lent to the library");
        return 0;
    }
    t.heap_total = sp[first].len;
    LOGI("heap: %lu bytes at %08lx (%s)", (unsigned long)sp[first].len, (unsigned long)(uintptr_t)sp[first].at,
         sp[first].what);
    for (int i = 0; i < n; i++) {
        if (i == first)
            continue;
        if (sbx_xara_heap_add(sp[i].at, sp[i].len)) {
            LOGW("heap: %lu bytes at %08lx (%s) not taken", (unsigned long)sp[i].len,
                 (unsigned long)(uintptr_t)sp[i].at, sp[i].what);
            continue;
        }
        t.heap_total += sp[i].len;
        LOGI("heap: and %lu bytes at %08lx (%s)", (unsigned long)sp[i].len, (unsigned long)(uintptr_t)sp[i].at,
             sp[i].what);
    }
    LOGI("heap: %lu bytes in all; HF 2300/2750 need %lu, HF 500 %lu", (unsigned long)t.heap_total,
         (unsigned long)sbx_xara_heap_need(2300), (unsigned long)sbx_xara_heap_need(500));
    return t.heap_total >= sbx_xara_heap_need(XARA_MODE_DEFAULT);
}

/* ---------------------------------------------------------- the session */

/* the station for our call at @mode, never answering calls: 0, else -1 */
static int lib_init(int mode)
{
    if (t.inited)
        sbx_xara_stop();
    t.inited = 0;
    if (!t.heap_ok || my_call(t.call, sizeof t.call) || t.heap_total < sbx_xara_heap_need(mode))
        return -1;
    if (sbx_xara_init(t.call, mode)) {
        LOGW("the library refused %s at %d Hz", t.call, mode);
        return -1;
    }
    sbx_xara_listen(0);                 /* never answers by itself: the operator's sessions only */
    t.inited = 1;
    t.mode = mode;
    sstv_rs_reset(&rs);
    t.n = 0;
    t.r = ring_w;
    return 0;
}

static void session_end(const char *why)
{
    if (t.session)
        LOGI("session over: %s", why);
    t.session = 0;
    xara_tx_end();                      /* nothing more keyed, tx_guard's session limit off */
}

static void bench(int mode, int seconds);

/* the asks of the other tasks, taken once each */
static void requests(void)
{
    static unsigned seen;
    int req, mode, seconds;
    char target[XARA_CALL_MAX + 1];

    taskENTER_CRITICAL();
    req = want.gen != seen ? want.req : REQ_NONE;
    seen = want.gen;
    memcpy(target, want.target, sizeof target);
    mode = want.mode;
    seconds = want.seconds;
    taskEXIT_CRITICAL();
    switch (req) {
    case REQ_MODE:
        if (!t.session && (mode != t.mode || !t.inited) && !lib_init(mode))
            LOGI("%d Hz", mode);
        break;
    case REQ_CONNECT:                   /* armed and the session's limit on: xara_connect */
        if (t.session || ((mode != t.mode || !t.inited) && lib_init(mode)) || sbx_xara_connect(target)) {
            LOGW("CONNECT to %s not started", target);
            xara_tx_end();
            break;
        }
        t.session = 1;
        xara_tx_session();
        LOGI("calling %s at %d Hz", target, t.mode);
        taskENTER_CRITICAL();
        memcpy(st.target, target, sizeof st.target);
        st.remote[0] = 0;
        st.rx_bytes = st.tx_bytes = 0;
        taskEXIT_CRITICAL();
        break;
    case REQ_DISC:
        if (t.inited && t.session && xara_tx_held()) {  /* not called yet: nobody to tell */
            sbx_xara_abort();
            session_end("not called");
        } else if (t.inited && t.session) {
            sbx_xara_disconnect();
        }
        break;
    case REQ_ABORT:
        if (t.inited)
            sbx_xara_abort();
        session_end("STOP");
        break;
    case REQ_BENCH:
        bench(mode, seconds);
        break;
    }
}

/* the session's events */
static void events(void)
{
    int ev;

    while ((ev = sbx_xara_event()) > 0) {
        taskENTER_CRITICAL();
        st.last_event = ev;
        taskEXIT_CRITICAL();
        if (ev == SBX_XARA_EV_CONNECTED)
            LOGI("connected");
        else if (ev == SBX_XARA_EV_DISCONNECTED)
            session_end("disconnected");
        else if (ev == SBX_XARA_EV_CONNECT_FAILED)
            session_end("no answer");
        else if (ev == SBX_XARA_EV_TIMED_OUT)
            session_end("timed out");
    }
}

/* the data between the queues and the library */
static void data(void)
{
    uint8_t b[256];
    int n, k;

    for (;;) {                          /* to send */
        taskENTER_CRITICAL();
        for (k = 0; k < (int)sizeof b && out_r + (uint32_t)k != out_w; k++)
            b[k] = out_q[(out_r + (uint32_t)k) % Q_N];
        taskEXIT_CRITICAL();
        if (!k || (n = sbx_xara_send(b, k)) <= 0)
            break;
        taskENTER_CRITICAL();
        out_r += (uint32_t)n;
        taskEXIT_CRITICAL();
        if (n < k)
            break;
    }
    for (;;) {                          /* received */
        uint32_t room;

        taskENTER_CRITICAL();
        room = Q_N - (in_w - in_r);
        taskEXIT_CRITICAL();
        if (room < sizeof b || (n = sbx_xara_read(b, sizeof b)) <= 0)
            break;
        taskENTER_CRITICAL();
        for (int i = 0; i < n; i++)
            in_q[(in_w + (uint32_t)i) % Q_N] = b[i];
        in_w += (uint32_t)n;
        st.rx_bytes += (uint32_t)n;
        taskEXIT_CRITICAL();
    }
}

/* one block through the modem, its time counted; its transmit audio on */
static void block(const int16_t *in)
{
    uint32_t t0 = ticks();

    sbx_xara_hf_process(in, t.tx, XARA_BLK);
    t.cpu_ticks += ticks() - t0;
    t.audio_n += XARA_BLK;
    xara_tx_audio(t.tx, XARA_BLK, sbx_xara_ptt(), now_ms());
}

/* a call held for a clear frequency (xara_tx.h): the sound goes to the
 * listening alone, the modem stands still */
static void listen_only(uint32_t now)
{
    uint32_t w = ring_w;
    int16_t y;

    t.air_ms = 0;
    if (w - t.r > RING_N - XARA_BLK * 2)
        t.r = w - KEEP_N;
    while (t.r != w) {
        if (!sstv_rs_put(&rs, rx_ring[t.r++ % RING_N], &y))
            continue;
        t.blk[t.n++] = y;
        if (t.n == XARA_BLK) {
            xara_tx_hear(t.blk, XARA_BLK, t.mode, now);
            t.n = 0;
        }
    }
}

/* the receive audio to 12 kHz, through the modem in blocks. While a frame
 * of ours is wanted or on the air the receive feed is not the modem's
 * clock (the radio may not send it while keyed): it hears silence, a
 * block every 10 ms, until the frame is over */
static void receive(void)
{
    uint32_t w = ring_w, lost = 0, now = now_ms();
    int16_t y;

    if (xara_tx_held()) {
        listen_only(now);
        return;
    }
    if (sbx_xara_ptt() || xara_tx_on_air()) {
        if (!t.air_ms)
            t.air_ms = now - POLL_MS;
        memset(t.blk, 0, sizeof t.blk);
        while ((int32_t)(now - t.air_ms) >= POLL_MS) {
            t.air_ms += POLL_MS;
            block(t.blk);
            if (xara_tx_held())
                break;                  /* its call has to wait: not one sample further */
        }
        t.r = w;                        /* our own signal: not heard */
        t.n = 0;
        return;
    }
    t.air_ms = 0;
    if (w - t.r > RING_N - XARA_BLK * 2) {     /* fallen behind: the oldest gone */
        lost = w - t.r - KEEP_N;
        t.r = w - KEEP_N;
    }
    while (t.r != w) {
        if (!sstv_rs_put(&rs, rx_ring[t.r++ % RING_N], &y))
            continue;
        t.blk[t.n++] = y;
        if (t.n == XARA_BLK) {
            xara_tx_hear(t.blk, XARA_BLK, t.mode, now);
            block(t.blk);
            t.n = 0;
            if (xara_tx_held())
                break;
        }
    }
    if (lost) {
        taskENTER_CRITICAL();
        st.lost += lost;
        taskEXIT_CRITICAL();
    }
}

static void status(void)
{
    struct xara_status s;
    uint32_t used, peak = 0;
    char r[XARA_CALL_MAX + 1];

    used = sbx_xara_heap_used(&peak);
    taskENTER_CRITICAL();
    s = st;
    taskEXIT_CRITICAL();
    s.task = 1;
    s.mode = t.mode;
    s.no_call = t.heap_ok && !t.inited;
    memcpy(s.call, t.call, sizeof s.call);
    s.lib_state = t.inited ? sbx_xara_state() : -1;
    s.state = !t.heap_ok ? XARA_NO_HEAP : !t.inited ? XARA_OFF : !t.session ? XARA_IDLE :
              s.lib_state == SBX_XARA_ST_CONNECTED ? XARA_CONNECTED :
              s.lib_state == SBX_XARA_ST_CLOSING ? XARA_ENDING : XARA_CALLING;
    if (t.inited) {
        int n = sbx_xara_remote(r, sizeof r - 1);

        s.level = sbx_xara_level();
        s.snr_db10 = sbx_xara_snr_db10();
        s.rx_frames = sbx_xara_rx_frames();
        s.tx_pending = sbx_xara_tx_pending();
        s.ptt = sbx_xara_ptt();
        if (n > 0 && s.lib_state == SBX_XARA_ST_CONNECTED) {
            r[n] = 0;
            memcpy(s.remote, r, sizeof s.remote);
        }
    }
    s.on_air = xara_tx_on_air();
    s.why = xara_tx_why();
    s.wait = xara_tx_waiting() == CHAN_W_BUSY ? XARA_WAIT_BUSY : xara_tx_waiting() == CHAN_W_LISTEN ? XARA_WAIT_LISTEN
             : XARA_WAIT_NO;
    s.may_anyway = xara_tx_may_anyway();
    s.no_channel = xara_tx_no_channel();
    s.locked = xara_tx_locked();
    s.heap_size = t.heap_total;
    s.heap_used = used;
    s.heap_peak = peak;
    s.stack_free = (uint32_t)uxTaskGetStackHighWaterMark(0) * sizeof(StackType_t);
    if (t.audio_n >= XARA_RATE) {       /* a second of audio: its time */
        s.ms_per_s = (uint32_t)((uint64_t)t.cpu_ticks * XARA_RATE / TICKS_PER_MS / t.audio_n);
        t.cpu_ticks = t.audio_n = 0;
    }
    taskENTER_CRITICAL();
    st = s;
    taskEXIT_CRITICAL();
}

/* ------------------------------------------------------------ the bench */

/* the bench's audio: noise (xorshift32 from XARA_BENCH_SEED, the same as
 * tools/xara_bench_pc.c, so the two compare) */
static uint32_t noise_x = XARA_BENCH_SEED;

void xara_bench_noise(uint32_t *x, int16_t *out, int n)
{
    uint32_t v = *x;

    for (int i = 0; i < n; i++) {
        v ^= v << 13;
        v ^= v >> 17;
        v ^= v << 5;
        out[i] = (int16_t)((int32_t)(v & 0x0FFF) - 0x800);
    }
    *x = v;
}

static int bench_run(int mode, int seconds, struct xara_bench_result *b)
{
    int16_t in[XARA_BLK], out[XARA_BLK];
    uint64_t cpu = 0, n = 0, total = (uint64_t)seconds * XARA_RATE;
    char call[XARA_CALL_MAX + 1];

    if (t.session || !t.heap_ok || t.heap_total < sbx_xara_heap_need(mode))
        return -1;
    if (t.inited)
        sbx_xara_stop();
    t.inited = 0;
    if (my_call(call, sizeof call))
        memcpy(call, "N0CALL", 7);
    if (sbx_xara_init(call, mode))
        return -1;
    sbx_xara_listen(0);                 /* receiving only: it never answers */
    noise_x = XARA_BENCH_SEED;
    while (n < total) {
        uint32_t t0;

        xara_bench_noise(&noise_x, in, XARA_BLK);
        t0 = ticks();
        sbx_xara_hf_process(in, out, XARA_BLK);
        cpu += ticks() - t0;
        n += XARA_BLK;
        if (n % (XARA_RATE / 2) == 0)
            vTaskDelay(1);              /* the others a turn: the screen, the console */
    }
    sbx_xara_heap_used(&b->heap_peak);
    sbx_xara_stop();
    b->audio_ms = (uint32_t)(n * 1000u / XARA_RATE);
    b->cpu_ms = (uint32_t)(cpu / TICKS_PER_MS);
    b->ms_per_s = (uint32_t)(cpu * XARA_RATE / TICKS_PER_MS / n);
    return 0;
}

static void bench(int mode, int seconds)
{
    struct xara_bench_result b = { .mode = mode, .seconds = seconds };
    int was = t.mode;

    LOGI("bench: %d s of noise through a %d Hz receiver", seconds, mode);
    b.ok = !bench_run(mode, seconds, &b);
    if (b.ok)
        LOGI("bench at %d Hz: %lu ms of audio in %lu ms: %lu ms a second", mode, (unsigned long)b.audio_ms,
             (unsigned long)b.cpu_ms, (unsigned long)b.ms_per_s);
    else
        LOGW("bench at %d Hz refused (a session, or not heap enough)", mode);
    b.done = 1;
    taskENTER_CRITICAL();
    bench_res = b;
    taskEXIT_CRITICAL();
    if (!t.inited && t.heap_ok)
        lib_init(was);                  /* our station again */
}

/* ------------------------------------------------------------- the task */

static void xara_task(void *arg)
{
    TickType_t last;

    (void)arg;
    portTASK_USES_FLOATING_POINT();     /* the library is hard-float */
    t.mode = XARA_MODE_DEFAULT;
    t.heap_ok = lend();
    while (!app_kit_radio_up())         /* the radio first: the settings read, the feed */
        vTaskDelay(pdMS_TO_TICKS(100));
    if (t.heap_ok && lib_init(t.mode))
        LOGW("no call of our own (console: ft8 call CALL): XARA idle");
    kit_rx_audio(KIT_RX_MAIN, xara_rx_sample);
    last = xTaskGetTickCount();
    for (;;) {
        vTaskDelayUntil(&last, pdMS_TO_TICKS(POLL_MS));
        requests();
        if (t.inited) {
            receive();
            events();
            data();
        }
        xara_tx_poll(now_ms());
        if (xara_tx_failed() && t.session) {    /* a frame refused, cut or stopped */
            sbx_xara_abort();
            session_end(xara_tx_no_channel() ? "the frequency never clear" : "a frame refused or cut");
        }
        status();
    }
}

void xara_start(void)
{
    if (!task)
        xTaskCreate(xara_task, "xara", STACK, 0, 1, &task);
}

/* --------------------------------------------------------- the others' */

static void ask(int req, const char *target, int mode, int seconds)
{
    taskENTER_CRITICAL();
    want.req = req;
    if (target)
        memcpy(want.target, target, sizeof want.target);
    if (mode)
        want.mode = mode;
    want.seconds = seconds;
    want.gen++;
    taskEXIT_CRITICAL();
}

int xara_connect(const char *target, int mode)
{
    char to[XARA_CALL_MAX + 1];
    struct xara_status s;
    int r;

    if (!tx_guard_enabled())
        return TXG_TX_OFF;              /* Transmit OFF: first */
    xara_get(&s);
    if (!xara_mode_ok(mode) || xara_call_ok(target, to) || s.state != XARA_IDLE)
        return TXG_LOCKED;
    if ((r = xara_tx_arm()) != TXG_OK)  /* the bench lock, the operator's touch */
        return r;
    if ((r = tx_guard_xara_session(1)) != TXG_OK) {    /* 240 an hour, in this session only */
        xara_tx_end();
        return r;
    }
    ask(REQ_CONNECT, to, mode, 0);
    return TXG_OK;
}

int xara_call_anyway(void)
{
    struct xara_status s;

    xara_get(&s);
    return s.may_anyway ? xara_tx_anyway() : TXG_LOCKED;
}

void xara_disconnect(void)
{
    ask(REQ_DISC, 0, 0, 0);
}

void xara_stop(void)
{
    xara_tx_stop();
    ask(REQ_ABORT, 0, 0, 0);
}

int xara_set_mode(int mode)
{
    if (!xara_mode_ok(mode))
        return -1;
    ask(REQ_MODE, 0, mode, 0);
    return 0;
}

int xara_bench(int mode, int seconds)
{
    struct xara_status s;

    xara_get(&s);
    if (!xara_mode_ok(mode) || seconds < 1 || seconds > XARA_BENCH_MAX_S || s.state == XARA_CALLING ||
        s.state == XARA_CONNECTED || s.state == XARA_ENDING || s.state == XARA_NO_HEAP || !s.task)
        return -1;
    taskENTER_CRITICAL();
    bench_res.done = 0;
    bench_res.asked = 1;
    taskEXIT_CRITICAL();
    ask(REQ_BENCH, 0, mode, seconds);
    return 0;
}

void xara_bench_get(struct xara_bench_result *b)
{
    taskENTER_CRITICAL();
    *b = bench_res;
    taskEXIT_CRITICAL();
}

void xara_get(struct xara_status *s)
{
    taskENTER_CRITICAL();
    *s = st;
    taskEXIT_CRITICAL();
}

void xara_leaving(void)
{
    xara_tx_stop();                     /* nothing more on the air */
    if (task)
        vTaskSuspend(task);             /* the library left as it is: its heap goes with the app */
    kit_rx_audio(KIT_RX_MAIN, 0);
}

int xara_send(const uint8_t *p, int n)
{
    int k = 0;

    taskENTER_CRITICAL();
    while (k < n && out_w - out_r < Q_N) {
        out_q[out_w % Q_N] = p[k++];
        out_w++;
    }
    st.tx_bytes += (uint32_t)k;
    taskEXIT_CRITICAL();
    return k;
}

int xara_read(uint8_t *p, int max)
{
    int k = 0;

    taskENTER_CRITICAL();
    while (k < max && in_r != in_w)
        p[k++] = in_q[in_r++ % Q_N];
    taskEXIT_CRITICAL();
    return k;
}
