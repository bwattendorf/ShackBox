/* The antenna analyzer's transmit side: see sweep_tx.h */
#include "FreeRTOS.h"
#include "task.h"
#include "cw_key.h"
#include "cp_tune.h"
#include "dsp.h"
#include "gen_tx.h"
#include "lib.h"
#include "log.h"
#include "radio.h"
#include "station.h"
#include "sweep_tx.h"
#include "tx_guard.h"

#undef LOG_TAG
#define LOG_TAG "sweep"

enum phase {
    P_TUNE,                             /* radio_request'ed, waiting for the radio */
    P_ASK,                              /* tuned: settle, then ask */
    P_WAIT_ON,                          /* asked, not keyed yet */
    P_ON,                               /* keyed, reading */
    P_OFF,                              /* let go, waiting for off */
    P_ID_TUNE,                          /* to the lowest SWR's step for the ID */
    P_ID_WAIT_ON,                       /* the ID asked */
    P_ID_ON,                            /* the ID going out */
    P_ENDING                            /* letting go, then the radio back */
};

static struct sweep_point pts[SWEEP_POINTS_MAX];
static volatile int n_pts, n_done;
static volatile uint8_t state = SWEEP_IDLE, ended = SWEEP_END_NONE;
static volatile uint8_t stop_req;
static volatile int guard_why;
static char call[STATION_CALL_MAX + 1];

/* the radio loop's */
static struct {
    uint8_t phase;
    uint8_t keyed;                      /* we asked: a stop is ours to write */
    uint8_t mark;                       /* the step's, so far */
    uint8_t steady, over, lows;
    int16_t last_swr;
    int last_forl;
    int i;                              /* the step */
    uint32_t was_hz;
    int was_mode;
    struct cp_tune_way cp_from;         /* the code plug channel it started from (cp_tune.h) */
    TickType_t t0;
} w;

/* ------------------------------------------------------------ the plan */

int sweep_plan(uint32_t dial_hz, struct sweep_point *out, int *n)
{
    int nb;
    const struct tx_guard_band *b = tx_guard_plan(tx_guard_region(), &nb);     /* the one tx_guard_band_of looks in */
    int k = tx_guard_band_of(dial_hz, dial_hz);
    uint32_t lo, hi;

    *n = 0;
    if (k < 0)
        return TXG_OUT_OF_BAND;
    lo = b[k].lo + SWEEP_EDGE_HZ;
    hi = b[k].hi - SWEEP_EDGE_HZ;
    if (b[k].hi - b[k].lo <= 2u * SWEEP_EDGE_HZ + SWEEP_POINTS)
        return TXG_OUT_OF_BAND;         /* too narrow to sweep */
    for (int i = 0; i < SWEEP_POINTS; i++) {
        uint32_t hz = lo + (uint32_t)((uint64_t)(hi - lo) * (uint32_t)i / (SWEEP_POINTS - 1));

        hz -= hz % 10;                  /* on a 10 Hz step */
        if (tx_guard_freq(hz, RADIO_CW, 0) != TXG_OK || tx_guard_band_of(hz, hz) != k)
            return TXG_OUT_OF_BAND;     /* never a step outside */
        out[i].hz = hz;
        out[i].swr_x10 = 0;
        out[i].mark = SWEEP_MARK_NONE;
    }
    *n = SWEEP_POINTS;
    return TXG_OK;
}

/* ------------------------------------------------------------ the summary */

int sweep_summarize(const struct sweep_point *p, int n, struct sweep_summary *o)
{
    int lo, hi;

    memset(o, 0, sizeof *o);
    o->min_i = -1;
    for (int i = 0; i < n; i++) {
        if (p[i].mark == SWEEP_MARK_OVER5)
            o->over5++;
        else if (p[i].mark == SWEEP_MARK_LOW || p[i].mark == SWEEP_MARK_UNSTEADY)
            o->low++;
        if (p[i].mark == SWEEP_MARK_OK && (o->min_i < 0 || p[i].swr_x10 < o->min_swr_x10)) {
            o->min_i = i;
            o->min_swr_x10 = p[i].swr_x10;
            o->min_hz = p[i].hz;
        }
    }
    if (o->min_i < 0)
        return -1;
    if (o->min_swr_x10 > 20)
        return 0;                       /* no 2:1 bandwidth */
    for (lo = o->min_i; lo > 0 && p[lo - 1].mark == SWEEP_MARK_OK && p[lo - 1].swr_x10 <= 20; lo--)
        ;
    for (hi = o->min_i; hi < n - 1 && p[hi + 1].mark == SWEEP_MARK_OK && p[hi + 1].swr_x10 <= 20; hi++)
        ;
    o->bw2_lo = p[lo].hz;
    o->bw2_hi = p[hi].hz;
    o->bw2_lo_clip = lo == 0;
    o->bw2_hi_clip = hi == n - 1;
    return 0;
}

/* ------------------------------------------------------------ the gui task */

static int ready(void)
{
    return radio.rx && dsp_from_sd && !radio_hold && !radio_held && !radio_want_dsp_flash;
}

static int busy(void)
{
    return radio_tx.on || radio_want_tx > 0 || gen_tx_now() != 0;
}

int sweep_running(void)
{
    return state >= SWEEP_STARTING && state <= SWEEP_ENDING;
}

int sweep_start(const char *c)
{
    char tmp[STATION_CALL_MAX + 1];
    struct sweep_point p[SWEEP_POINTS_MAX];
    int n, why;

    if (!tx_guard_enabled())
        return TXG_TX_OFF;              /* the master switch first */
    if (sweep_running() || !ready() || busy())
        return TXG_LOCKED;
    why = gen_tx_arm(GEN_TX_SWEEP);     /* locked? a hand on the panel just now? */
    if (why != TXG_OK)
        return why;
    if (!c || station_call(c, tmp, sizeof tmp)) {
        gen_tx_disarm(GEN_TX_SWEEP);
        return SWEEP_NO_CALL;           /* the ID needs it: no call, no sweep */
    }
    why = sweep_plan(radio.hz, p, &n);
    if (why != TXG_OK) {
        gen_tx_disarm(GEN_TX_SWEEP);
        return why;
    }
    memcpy(call, tmp, sizeof call);
    n_done = 0;
    memcpy(pts, p, sizeof pts);
    __asm__ volatile("" ::: "memory");  /* the steps there before the count */
    n_pts = n;
    ended = SWEEP_END_NONE;
    guard_why = TXG_OK;
    stop_req = 0;
    __asm__ volatile("" ::: "memory");
    state = SWEEP_STARTING;             /* the radio loop takes it */
    return TXG_OK;
}

void sweep_stop(void)
{
    if (sweep_running())
        stop_req = 1;
}

int sweep_state(void)
{
    return state;
}

int sweep_end(void)
{
    return ended;
}

int sweep_guard_why(void)
{
    return guard_why;
}

int sweep_count(void)
{
    return n_pts;
}

int sweep_done(void)
{
    return n_done;
}

const struct sweep_point *sweep_point(int i)
{
    return i >= 0 && i < n_pts ? &pts[i] : 0;
}

/* ------------------------------------------------------------ the radio loop */

/* ticks in this phase; compared with pdMS_TO_TICKS(ms) */
static TickType_t since(void)
{
    return xTaskGetTickCount() - w.t0;
}

static int iabs(int v)
{
    return v < 0 ? -v : v;
}

static void phase(int p)
{
    w.phase = (uint8_t)p;
    w.t0 = xTaskGetTickCount();
}

/* let go of what we asked for: a bare write, to stop only */
static void let_go(void)
{
    if (w.keyed)
        radio_want_tx = 0;
    w.keyed = 0;
}

static const char *const end_text[] = {
    "", "done", "stopped", "Transmit OFF", "locked", "refused", "cut", "watchdog",
    "no SWR calibration", "too little power", "did not tune", "another transmission", "ID",
    "no step under 5:1, no ID",
};

/* end it: nothing more keyed; the radio put back once it is off */
static void finish(int why)
{
    let_go();
    ended = (uint8_t)why;
    state = SWEEP_ENDING;
    phase(P_ENDING);
    LOGI("%s after %d of %d steps", end_text[why], n_done, n_pts);
}

static void mark(int m, int swr)
{
    pts[w.i].swr_x10 = (int16_t)(m == SWEEP_MARK_OK || m == SWEEP_MARK_UNSTEADY ? swr : 0);
    pts[w.i].mark = (uint8_t)m;
    w.mark = (uint8_t)m;
}

static void tune(int i)
{
    w.i = i;
    w.mark = SWEEP_MARK_NONE;
    w.steady = w.over = 0;
    w.last_swr = -1;
    w.last_forl = 0;
    radio_request(pts[i].hz, RADIO_CW);
    phase(P_TUNE);
}

/* a step's readings while keyed: 1 when it has its answer */
static int read_step(void)
{
    int forl = radio_tx.now[0], g = radio_tx_gamma(radio.band, forl, radio_tx.now[1]), swr;

    if (g < 0)
        return -1;                      /* no calibration: no reading means anything */
    if (since() < pdMS_TO_TICKS(SWEEP_SETTLE_MS))
        return 0;
    if (forl <= TX_GUARD_FORL_MIN) {    /* too little to tell, yet */
        w.steady = w.over = 0;
        w.last_swr = -1;
        return 0;
    }
    if (g > tx_guard_gamma_of(SWEEP_SWR_TRIP10)) {
        if (++w.over >= SWEEP_OVER_N) {
            mark(SWEEP_MARK_OVER5, 0);
            return 1;
        }
        return 0;
    }
    w.over = 0;
    swr = radio_tx_swr_x10(g);
    if (w.last_swr >= 0 && iabs(swr - w.last_swr) <= 1 &&
        iabs(forl - w.last_forl) <= (forl / 32 > 2 ? forl / 32 : 2))
        w.steady++;
    else
        w.steady = 0;
    w.last_swr = (int16_t)swr;
    w.last_forl = forl;
    if (w.steady + 1 >= SWEEP_STEADY_N) {
        mark(SWEEP_MARK_OK, swr);
        return 1;
    }
    return 0;
}

static void begin(void)
{
    int why = tx_guard_sweep_begin();   /* sweeps an hour, the rest between, the operator */

    memset(&w, 0, sizeof w);
    if (why != TXG_OK) {
        guard_why = why;
        ended = SWEEP_END_REFUSED;
        gen_tx_disarm(GEN_TX_SWEEP);
        state = SWEEP_ENDED;
        LOGI("refused: %s", tx_guard_why_text(why));
        return;
    }
    w.was_hz = radio.hz;
    w.was_mode = radio.mode;
    cp_tune_from(&w.cp_from);
    state = SWEEP_RUNNING;
    LOGI("%d steps, %lu..%lu Hz", n_pts, (unsigned long)pts[0].hz, (unsigned long)pts[n_pts - 1].hz);
    tune(0);
}

/* the step done (or over 5:1): the next, or the ID */
static void next(void)
{
    n_done = w.i + 1;
    if (w.mark == SWEEP_MARK_LOW) {
        if (++w.lows >= SWEEP_LOW_RUN) {
            finish(SWEEP_END_LOW);
            return;
        }
    } else if (w.mark != SWEEP_MARK_NONE) {     /* (one skipped says nothing) */
        w.lows = 0;
    }
    if (w.i + 1 < n_pts) {
        tune(w.i + 1);
        return;
    }
    /* the ID, at the sweep's power, where the antenna takes it best: the
       step with the lowest SWR (on one over 5:1 it would only trip) */
    {
        struct sweep_summary s;

        if (sweep_summarize(pts, n_pts, &s) < 0) {
            finish(SWEEP_END_NO_ID);
            return;
        }
        w.i = s.min_i;
        radio_request(pts[w.i].hz, RADIO_CW);
    }
    state = SWEEP_ID;
    phase(P_ID_TUNE);
}

void sweep_poll(void)
{
    int r;

    if (state == SWEEP_STARTING) {
        if (stop_req) {                 /* stopped before it began: nothing to undo */
            ended = SWEEP_END_STOPPED;
            gen_tx_disarm(GEN_TX_SWEEP);
            state = SWEEP_ENDED;
            return;
        }
        begin();
        if (state != SWEEP_RUNNING)
            return;
    }
    if (state < SWEEP_RUNNING || state > SWEEP_ENDING)
        return;

    if (w.phase != P_ENDING) {          /* every stop, every poll */
        if (stop_req)
            finish(SWEEP_END_STOPPED);
        else if (!tx_guard_enabled())
            finish(SWEEP_END_TX_OFF);
        else if (tx_guard_latched() == TXG_FAULT)
            finish(SWEEP_END_FAULT);
        else if (!gen_tx_armed(GEN_TX_SWEEP))
            finish(SWEEP_END_LOCKED);
        else if (gen_tx_now() != 0 ||
                 ((w.phase == P_TUNE || w.phase == P_ASK) && (radio_tx.on || radio_want_tx > 0)))
            finish(SWEEP_END_BUSY);     /* someone else's, between our steps */
    }

    switch (w.phase) {
    case P_TUNE:
        if (radio.hz == pts[w.i].hz && radio.mode == RADIO_CW)
            phase(P_ASK);
        else if (since() > pdMS_TO_TICKS(SWEEP_TUNE_MS))
            finish(SWEEP_END_TUNE);
        break;
    case P_ASK:
        if (since() < pdMS_TO_TICKS(SWEEP_TUNE_SETTLE_MS))
            break;
        if (radio.hz != pts[w.i].hz || radio.mode != RADIO_CW) {
            finish(SWEEP_END_TUNE);     /* moved meanwhile */
            break;
        }
        if (tx_guard_cp_why(radio.hz, radio.mode, 0) != TXG_OK) {
            mark(SWEEP_MARK_NONE, 0);   /* on a code plug channel's frequency still: never keyed there */
            next();
            break;
        }
        r = tx_guard_freq(radio.hz, radio.mode, 0);
        if (r != TXG_OK) {              /* the belt: never a step outside */
            guard_why = r;
            finish(SWEEP_END_REFUSED);
            break;
        }
        w.keyed = 1;
        radio_tx_ask(SWEEP_ASK_S, TXG_SRC_SWEEP);
        phase(P_WAIT_ON);
        break;
    case P_WAIT_ON:
        if (radio_tx.on) {
            phase(P_ON);
        } else if (since() > pdMS_TO_TICKS(SWEEP_REFUSED_MS)) {
            guard_why = tx_guard_latched() != TXG_OK ? tx_guard_latched() : TXG_LOCKED;
            finish(SWEEP_END_REFUSED);  /* tx_guard's note says why */
        }
        break;
    case P_ON:
        if (!radio_tx.on) {             /* radio.c ended it */
            w.keyed = 0;
            if (tx_guard_latched() == TXG_HIGH_SWR) {
                mark(SWEEP_MARK_OVER5, 0);      /* tx_guard's trip: over 5:1 */
                phase(P_OFF);
            } else {
                finish(SWEEP_END_CUT);
            }
            break;
        }
        r = read_step();
        if (r < 0) {
            finish(SWEEP_END_NO_CAL);
            break;
        }
        if (!r && since() >= pdMS_TO_TICKS(SWEEP_STEP_MAX_MS)) {
            if (w.last_swr >= 0)
                mark(SWEEP_MARK_UNSTEADY, w.last_swr);
            else
                mark(SWEEP_MARK_LOW, 0);
            r = 1;
        }
        if (r) {
            let_go();                   /* unkeyed at once */
            phase(P_OFF);
        }
        break;
    case P_OFF:
        if (!radio_tx.on && radio_want_tx < 0) {
            if (tx_guard_latched() == TXG_HIGH_SWR) {
                if (w.mark != SWEEP_MARK_OVER5 || tx_guard_sweep_clear_swr()) {
                    guard_why = TXG_HIGH_SWR;
                    finish(SWEEP_END_REFUSED);
                    break;
                }
            } else if (tx_guard_latched() != TXG_OK) {
                guard_why = tx_guard_latched();
                finish(SWEEP_END_CUT);
                break;
            }
            next();
        } else if (since() > pdMS_TO_TICKS(SWEEP_OFF_MS)) {
            finish(SWEEP_END_CUT);
        }
        break;
    case P_ID_TUNE:
        if (radio.hz != pts[w.i].hz || radio.mode != RADIO_CW) {
            if (since() > pdMS_TO_TICKS(SWEEP_TUNE_MS))
                finish(SWEEP_END_TUNE);
            break;
        }
        if (since() < pdMS_TO_TICKS(SWEEP_TUNE_SETTLE_MS))
            break;
        r = tx_guard_freq(radio.hz, radio.mode, 0);
        if (r != TXG_OK) {
            guard_why = r;
            finish(SWEEP_END_REFUSED);
            break;
        }
        r = cw_key_send_id(call, SWEEP_ID_WPM, radio.mode);
        if (r != TXG_OK) {
            guard_why = r;
            finish(SWEEP_END_ID);
            break;
        }
        w.keyed = 1;
        phase(P_ID_WAIT_ON);
        break;
    case P_ID_WAIT_ON:
        if (radio_tx.on) {
            phase(P_ID_ON);
        } else if (since() > pdMS_TO_TICKS(SWEEP_REFUSED_MS)) {
            guard_why = tx_guard_latched() != TXG_OK ? tx_guard_latched() : TXG_LOCKED;
            finish(SWEEP_END_ID);
        }
        break;
    case P_ID_ON:
        if (!radio_tx.on) {
            w.keyed = 0;
            finish(tx_guard_latched() == TXG_OK ? SWEEP_END_DONE : SWEEP_END_ID);
        } else if (since() > pdMS_TO_TICKS(SWEEP_ID_MS)) {
            finish(SWEEP_END_ID);
        }
        break;
    case P_ENDING:
        /* off, and our stop taken (nothing left that could key it); or
           long past anything it could still be doing */
        if ((!radio_tx.on && radio_want_tx < 0) || since() > pdMS_TO_TICKS(SWEEP_OFF_MS + SWEEP_ID_MS)) {
            if (tx_guard_latched() == TXG_HIGH_SWR)
                tx_guard_sweep_clear_swr();     /* its own trip only (the ID's, a last step's) */
            if (w.was_hz && !cp_tune_home(&w.cp_from, w.was_hz, w.was_mode))
                radio_request(w.was_hz, w.was_mode);    /* the radio as it was */
            tx_guard_sweep_end();
            gen_tx_disarm(GEN_TX_SWEEP);
            stop_req = 0;
            state = SWEEP_ENDED;
        }
        break;
    }
}
