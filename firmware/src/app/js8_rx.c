/* JS8 receive: see js8_rx.h */
#include "FreeRTOS.h"
#include "task.h"
#include "js8_dict.h"
#include "js8_rx.h"
#include "lib.h"
#include "log.h"
#include "shackbox_audio.h"
#include "shackbox_js8.h"

#undef LOG_TAG
#define LOG_TAG "js8"

#define FEED_RATE 16000u                /* the ring's samples a second (ft8_rx.c RATE) */
#define FEED_MAX  4000u                 /* samples a step at most: the task stays quick */
#define DAY_MS    86400000
#define BAND_LO   100                   /* the band searched, as wide as fits */
#define BAND_HI   3100
#define NARROW_LO 500                   /* .. when even one pass over all of it does not */
#define NARROW_HI 2500

const struct js8_sub js8_subs[JS8_SUBS] = {
    { SBX_JS8_NORMAL, 15, 500, 1920, "Normal" },
    { SBX_JS8_FAST,   10, 200, 1200, "Fast" },
    { SBX_JS8_TURBO,   6, 100,  600, "Turbo" },
    { SBX_JS8_SLOW,   30, 500, 3840, "Slow" },
};

#define SLIP_N ((int32_t)(FEED_RATE * 60 / 1000))     /* the samples and the clock apart by more: the clock's */

static volatile int want, want_sub;
static volatile uint32_t want_gen;      /* each js8_rx_on with a change */

/* the task's */
static void *mem;                       /* lent (js8_rx_lend), the receiver in it */
static uint32_t mem_len;
static uint32_t run_gen;
static int run_sub, passes, dict_set;     /* dict_set: the receiver has the dictionary */
static enum { IDLE, ARMED, FEEDING } phase;
static uint32_t first;                  /* the slot's first sample in the ring's count */
static int32_t slot_t;                  /* its start, UTC ms of the day */

/* the page's list and status, under the critical section */
static struct js8_line lines[JS8_LINES];
static uint32_t lines_w, seq;
static struct js8_rx_status st = { .last_n = -1 };

void js8_rx_on(int on, int sub_i)
{
    if (sub_i < 0 || sub_i >= JS8_SUBS)
        sub_i = 0;
    taskENTER_CRITICAL();
    if (on && (!want || sub_i != want_sub))
        want_gen++;
    want_sub = sub_i;
    want = !!on;
    taskEXIT_CRITICAL();
}

int js8_rx_line(int i, struct js8_line *out)
{
    int r = -1;

    taskENTER_CRITICAL();
    if (i >= 0 && (uint32_t)i < lines_w && i < JS8_LINES) {
        *out = lines[(lines_w - 1 - (uint32_t)i) % JS8_LINES];
        r = 0;
    }
    taskEXIT_CRITICAL();
    return r;
}

uint32_t js8_rx_seq(void)
{
    return seq;
}

uint32_t js8_rx_total(void)
{
    uint32_t w;

    taskENTER_CRITICAL();
    w = lines_w;
    taskEXIT_CRITICAL();
    return w;
}

void js8_rx_clear(void)
{
    taskENTER_CRITICAL();
    lines_w = 0;
    seq++;
    taskEXIT_CRITICAL();
}

void js8_rx_status(struct js8_rx_status *out)
{
    taskENTER_CRITICAL();
    *out = st;
    taskEXIT_CRITICAL();
}

int js8_rx_wanted(void)
{
    return want;
}

void js8_rx_push(const int16_t *x, int n)
{
    if (mem && phase == FEEDING && n > 0)
        sbx_js8_push(mem, x, (uint32_t)n);
}

static void put(const struct js8_line *l)
{
    taskENTER_CRITICAL();
    lines[lines_w++ % JS8_LINES] = *l;
    seq++;
    taskEXIT_CRITICAL();
}

/* the slot just fed: decoded, its frames to the list */
static void finish_slot(void)
{
    int n = sbx_js8_finish(mem, passes);

    for (int i = 0; i < n; i++) {
        struct sbx_js8_decode d;
        struct js8_line l;

        if (sbx_js8_decode(mem, i, &d))
            continue;
        memset(&l, 0, sizeof l);
        l.slot_s = (uint32_t)slot_t / 1000u;
        l.snr_db = d.snr_db;
        l.dt_cs = d.dt_cs;
        l.hz = (uint16_t)(d.freq_dhz < 0 ? 0 : d.freq_dhz / 10);
        l.kind = d.kind;
        l.message = d.message;
        if (d.complete && d.message == 3 &&
            sbx_js8_message(mem, i, l.text, sizeof l.text) > 0)
            l.complete = 1;             /* text joined from frames: the whole message */
        else {
            memcpy(l.text, d.text, sizeof l.text < sizeof d.text ? sizeof l.text : sizeof d.text);
            l.text[sizeof l.text - 1] = 0;
            l.complete = d.complete;
        }
        put(&l);
    }
    taskENTER_CRITICAL();
    st.slots++;
    st.last_n = n < 0 ? 0 : n;
    taskEXIT_CRITICAL();
}

/* a new receiver for the submode asked, in the area: the most that fits */
static void configure(void)
{
    const struct js8_sub *s = &js8_subs[want_sub];
    uint32_t room = mem_len;
    int lo = BAND_LO, hi = BAND_HI, keep = 1, bad;

    run_sub = want_sub;
    if (sbx_js8_size(s->lib, lo, hi, 1) > room)
        keep = 0;
    if (!keep && sbx_js8_size(s->lib, lo, hi, 0) > room) {
        lo = NARROW_LO;
        hi = NARROW_HI;
    }
    passes = keep ? 3 : 1;
    dict_set = 0;
    bad = sbx_js8_init(mem, room, s->lib, lo, hi, keep) != 0;
    if (bad)
        LOGW("the receiver refused %s in %u bytes", s->name, (unsigned)room);
    phase = IDLE;
    taskENTER_CRITICAL();
    st.bad = bad;
    st.on = 1;
    st.keep = keep;
    st.lo_hz = lo;
    st.hi_hz = hi;
    st.listening = 0;
    taskEXIT_CRITICAL();
}

void js8_rx_step(const int16_t *ring, uint32_t ring_n, uint32_t w, uint32_t *r, int32_t utc_ms)
{
    const struct js8_sub *s;
    uint32_t slot_n, end;
    int32_t slot_ms;

    if (!mem) {                         /* no memory lent: nothing to run */
        taskENTER_CRITICAL();
        st.bad = 1;
        st.on = 1;
        taskEXIT_CRITICAL();
        *r = w;
        return;
    }
    if (run_gen != want_gen) {
        run_gen = want_gen;
        configure();
        *r = w;
    }
    taskENTER_CRITICAL();
    st.no_time = utc_ms < 0;
    st.listening = phase == FEEDING;
    taskEXIT_CRITICAL();
    if (!dict_set && !st.bad && js8_dict_ready()) {     /* from RAM: no card, no wait */
        dict_set = 1;
        if (sbx_js8_set_dict(mem, js8_dict_read, 0))
            LOGW("the receiver refused the JSC dictionary");
    }
    if (st.bad || utc_ms < 0) {
        phase = IDLE;
        *r = w;
        return;
    }
    if (w - *r > ring_n - FEED_RATE) {  /* fallen behind (a long decode): this slot is lost, as FT8 */
        taskENTER_CRITICAL();
        st.lost += w - *r;
        taskEXIT_CRITICAL();
        phase = IDLE;
        *r = w;
    }
    s = &js8_subs[run_sub];
    slot_ms = (int32_t)s->slot_s * 1000;
    slot_n = (uint32_t)s->slot_s * FEED_RATE;
    if (phase == IDLE) {                /* the next slot's start, in the ring's count */
        int32_t into = utc_ms % slot_ms;

        first = w + (uint32_t)(slot_ms - into) * (FEED_RATE / 1000u);
        slot_t = (utc_ms - into + slot_ms) % DAY_MS;
        phase = ARMED;
    }
    if (phase == ARMED) {
        if ((int32_t)(w - first) < 0) {
            *r = w;                     /* before it: nothing to feed */
            return;
        }
        *r = first;
        if (sbx_js8_start(mem, (uint32_t)slot_t / 1000u)) {
            phase = IDLE;
            return;
        }
        phase = FEEDING;
    }
    end = first + slot_n;
    for (uint32_t k = 0; *r != w && *r != end && k < FEED_MAX; k++)
        sbx_audio_feed(ring[(*r)++ % ring_n]);
    if (*r == end) {
        int32_t off, next = (slot_t + slot_ms) % DAY_MS;

        off = (utc_ms - next + DAY_MS + DAY_MS / 2) % DAY_MS - DAY_MS / 2;    /* ms into it, now */
        finish_slot();                  /* (its lines have slot_t, this slot's) */
        slot_t = next;
        if (off > 5000 || off < -5000) {    /* the clock was set: from the next start */
            phase = IDLE;
            return;
        }
        off = (int32_t)(w - end) - off * (int32_t)(FEED_RATE / 1000);    /* where the clock has it, samples from @end */
        /* The next slot follows at once; by the clock again when audio was
           lost (0.1 to 0.2 s around each of our transmissions, ft8_slot.h) */
        first = off < -SLIP_N || off > SLIP_N ? end + (uint32_t)off : end;
        if ((int32_t)(w - first) < 0) {     /* the clock put back a little: wait for it */
            phase = ARMED;
            *r = w;
            return;
        }
        *r = first;
        if (sbx_js8_start(mem, (uint32_t)slot_t / 1000u))
            phase = IDLE;
    }
}

void js8_rx_lend(void *at, uint32_t len)
{
    mem = at;
    mem_len = at ? len : 0;
    run_gen = want_gen - 1;             /* configured at the next step */
}

void js8_rx_let_go(void)
{
    if (mem)
        sbx_js8_done(mem);
    run_gen = want_gen - 1;             /* configured again when asked */
    phase = IDLE;
    taskENTER_CRITICAL();
    st.on = 0;
    st.listening = 0;
    taskEXIT_CRITICAL();
}
