/* ARDOP transmit: see ardop_tx.h */
#include "ardop_id.h"
#include "ardop_tx.h"
#include "chan_clear.h"
#include "gen_tx.h"
#include "lib.h"
#include "log.h"
#include "radio.h"
#include "shackbox_ardop.h"
#include "tx_guard.h"

#undef LOG_TAG
#define LOG_TAG "ardop"

#define FILL_CHUNK 480                  /* the library's audio taken 40 ms at a time */

/* the ring ahead of gen_tx */
static int16_t ring[ARDOP_TX_RING];

static struct {
    uint8_t sending;                    /* a frame or the ID with gen_tx, until it has let go */
    uint8_t closing;                    /* that one is the closing ID */
    uint8_t with_id;                    /* that frame carries the ID */
    uint8_t close_req;                  /* ardop_tx_close: the closing ID next */
    volatile uint8_t stop_req;          /* ardop_tx_stop: the session ended at the next poll */
    uint8_t id_late, id_state;
    int frames_heard;                   /* sbx_ardop_rx_frames as last seen */
    int why;                            /* the last refusal */
    int frames;                         /* keyed this session */
    uint32_t key_ms;                    /* the last key-up (or its ask, not keyed yet) */
    uint8_t keyed;                      /* that one's key-up seen */
    int id_ever;                        /* an ID went in this session */
    uint32_t id_ms;                     /* when */
    char call[ARDOP_ID_CALL_MAX + 1];
    struct ardop_id id;
    /* the transmission staged in the ring: the ID's samples, then the
       frame's; put by this task, taken by the radio task */
    uint32_t id_left, total, put;
    volatile uint32_t w, r;             /* the ring's counts */
    volatile uint32_t got;              /* samples gen_tx took of total */
    volatile uint32_t total_v;          /* total, as the radio task reads it */
    int underruns;
    /* listening before the calls (ardop_tx.h) */
    uint8_t linked;                     /* the far station answered in this session: no more waiting */
    uint8_t no_channel;                 /* the calls given up: never clear */
    uint8_t id_held;                    /* the closing ID waits since id_held_at */
    volatile uint8_t anyway_req;        /* the operator's CALL ANYWAY */
    uint32_t id_held_at;
    struct chan_wait wait;
    struct chan_listen ear;
    struct chan_tone tone;
} a;

static void start(void)
{
}

static void stop(void)
{
}

static const struct gen_tx_mode ardop_mode = {
    .name    = "ARDOP",
    .kind    = GEN_TX_ARDOP,
    .src     = TXG_SRC_ARDOP,
    .carrier = GEN_TX_AUDIO,
    .modes   = 1u << RADIO_USB | 1u << RADIO_LSB,
    .ask_s   = ARDOP_TX_ASK_S,
    .lead_ms = ARDOP_TX_LEAD_MS,
    .tail_ms = ARDOP_TX_TAIL_MS,
    .start   = start,
    .stop    = stop,
    .audio   = ardop_tx_audio,
};

int ardop_tx_session(const char *call, uint32_t now_ms)
{
    int n = ardop_id_samples(call);

    if (n < 0 || (uint32_t)n > (uint32_t)ARDOP_ID_MAX_MS * (ARDOP_ID_RATE / 1000))
        return -1;                      /* no ID, or one too long to fit beside a frame */
    memcpy(a.call, call, strlen(call) + 1);
    a.frames = 0;
    a.id_ever = 0;
    a.id_ms = now_ms;                   /* the 10 minutes run from the session's start */
    a.id_late = 0;
    a.id_state = ARDOP_ID_NONE;
    a.close_req = 0;
    a.frames_heard = sbx_ardop_rx_frames();
    a.linked = a.no_channel = a.id_held = a.anyway_req = 0;
    chan_wait_begin(&a.wait);           /* the ear goes on: what it heard before CONNECT counts */
    return 0;
}

int ardop_tx_arm(void)
{
    int why;

    if (!tx_guard_enabled())
        return TXG_TX_OFF;              /* the master switch first */
    why = gen_tx_arm(GEN_TX_ARDOP);
    if (why == TXG_OK) {
        a.why = TXG_OK;
        a.stop_req = 0;
    }
    return why;
}

/* ------------------------------------------------------------ the ring */

/* a new transmission staged: @id_n samples of ID first (0 none), then
 * @frame_n of the library's frame */
static void stage(uint32_t id_n, uint32_t frame_n)
{
    a.id_left = id_n;
    a.total = id_n + frame_n;
    a.put = 0;
    a.w = a.r = 0;
    a.got = 0;
    a.total_v = a.total;
}

/* this task: the ring topped up, the ID first, then the library's audio */
static void fill(void)
{
    while (a.put < a.total) {
        uint32_t room = ARDOP_TX_RING - (a.w - a.r), at = a.w % ARDOP_TX_RING, n;
        int got;

        if (!room)
            break;
        n = room < FILL_CHUNK ? room : FILL_CHUNK;
        if (n > ARDOP_TX_RING - at)
            n = ARDOP_TX_RING - at;     /* to the ring's end, the rest next round */
        if (n > a.total - a.put)
            n = a.total - a.put;
        if (a.id_left) {
            if (n > a.id_left)
                n = a.id_left;
            got = ardop_id_read(&a.id, ring + at, (int)n);
            a.id_left -= (uint32_t)got;
            if ((uint32_t)got < n)
                a.id_left = 0;          /* cannot happen: its length was counted */
        } else {
            got = sbx_ardop_tx_audio(ring + at, (int)n);
        }
        if (got < 0)
            got = 0;
        a.put += (uint32_t)got;
        __asm__ volatile("" ::: "memory");      /* the samples in place before the count */
        a.w += (uint32_t)got;
        if ((uint32_t)got < n && !a.id_left) {  /* the library's frame ended early: that is all */
            a.total = a.put;
            a.total_v = a.total;
            break;
        }
    }
}

int ardop_tx_audio(int16_t *out, int n)
{
    uint32_t left = a.total_v - a.got, have = a.w - a.r;
    int k = 0;

    if (n <= 0 || !left)
        return 0;                       /* all out: gen_tx's tail, then let go */
    while (k < n && have && left) {
        out[k++] = ring[a.r % ARDOP_TX_RING];
        __asm__ volatile("" ::: "memory");
        a.r++;
        a.got++;
        have--;
        left--;
    }
    if (k < n && left) {                /* the task behind: silence, the frame kept going */
        a.underruns += n - k;
        while (k < n)
            out[k++] = 0;
    }
    return k;
}

/* ------------------------------------------------------------ the ID */

/* this key-up must carry the ID (ardop_tx.h (a)-(c)) */
static int id_wanted(uint32_t now_ms)
{
    int hour;

    if (!a.id_ever || now_ms - a.id_ms >= ARDOP_ID_EVERY_MS)
        return 1;
    tx_guard_auto_used(TXG_SRC_ARDOP, 0, &hour);
    return hour + 1 >= tx_guard_per_hour(TXG_SRC_ARDOP);
}

/* ------------------------------------------------------------ listening first */

void ardop_tx_hear(const int16_t *s, int n, int bw, uint32_t now_ms)
{
    chan_clear_sound(&a.ear, &a.tone, now_ms, s, n, bw);
}

/* 1: nothing of ours may go out yet, somebody may be on the frequency.
 * Only until the far station has answered: in a session each answer is due
 * within a second or two (ARQ), and the two of them have the frequency. The
 * library is not asked while it holds, so none of its calls is used up */
static int hold(uint32_t now_ms)
{
    int s = sbx_ardop_state();

    if (a.anyway_req) {
        a.anyway_req = 0;
        chan_wait_anyway(&a.wait);
    }
    if (s > SBX_ARDOP_ST_CONREQ)
        a.linked = 1;
    if (a.linked)
        return 0;
    if (s == SBX_ARDOP_ST_CONREQ) {
        if (a.no_channel)
            return 1;                   /* ardop.c ends it */
        switch (chan_wait_step(&a.wait, &a.ear, now_ms)) {
        case CHAN_W_GO:
            return 0;
        case CHAN_W_GIVE_UP:
            a.no_channel = 1;
            LOGW("the frequency never clear: not called");
        }
        return 1;
    }
    /* the calls over without an answer: the closing ID */
    if (!a.close_req || a.wait.anyway || chan_listen_state(&a.ear, now_ms, CHAN_AGAIN_MS) == CHAN_L_FREE)
        return 0;
    if (!a.id_held) {
        a.id_held = 1;
        a.id_held_at = now_ms;
    }
    if (now_ms - a.id_held_at >= ARDOP_TX_ID_WAIT_MS) {
        LOGW("the closing ID not sent: the frequency in use");
        a.close_req = 0;
        a.id_state = ARDOP_ID_NOT_SENT;
        gen_tx_disarm(GEN_TX_ARDOP);
        tx_guard_ardop_session(0);
    }
    return 1;
}

int ardop_tx_channel(uint32_t now_ms)
{
    return chan_listen_state(&a.ear, now_ms, CHAN_FIRST_MS);
}

int ardop_tx_waiting(void)
{
    if (a.linked || a.sending || sbx_ardop_state() != SBX_ARDOP_ST_CONREQ || !a.wait.held)
        return CHAN_W_GO;
    return a.wait.now;
}

int ardop_tx_may_anyway(void)
{
    return ardop_tx_waiting() != CHAN_W_GO && !a.no_channel && !a.anyway_req && chan_wait_offer(&a.wait);
}

int ardop_tx_anyway(void)
{
    int why;

    if (!gen_tx_armed(GEN_TX_ARDOP))
        return TXG_LOCKED;              /* stopped meanwhile: this arms nothing anew */
    if (!tx_guard_enabled())
        return TXG_TX_OFF;
    why = gen_tx_arm(GEN_TX_ARDOP);     /* Transmit ON, the lock, a touch just now */
    if (why == TXG_OK)
        a.anyway_req = 1;
    return why;
}

int ardop_tx_closing(void)
{
    return a.close_req;
}

int ardop_tx_no_channel(void)
{
    return a.no_channel;
}

/* the session over for transmit: no more frames, the limit back to 60 */
static void disarm(void)
{
    gen_tx_disarm(GEN_TX_ARDOP);
    tx_guard_ardop_session(0);
}

/* the session's transmit over: its frame dropped, no more keyed, no ID */
static void give_up(uint32_t now_ms, int why)
{
    a.why = why;
    sbx_ardop_tx_done(now_ms);
    sbx_ardop_abort();
    a.close_req = 0;
    if (a.frames)
        a.id_state = ARDOP_ID_NOT_SENT;
    gen_tx_disarm(GEN_TX_ARDOP);
    tx_guard_ardop_session(0);
}

void ardop_tx_close(void)
{
    if (a.frames && gen_tx_armed(GEN_TX_ARDOP)) {
        a.close_req = 1;
    } else {
        if (a.frames)
            a.id_state = ARDOP_ID_NOT_SENT;
        disarm();
    }
}

/* the ID alone, at the session's end, staged: 1, else 0 (none to send) */
static int closing_id(void)
{
    int n;

    a.close_req = 0;
    n = ardop_id_begin(&a.id, a.call);
    if (n <= 0) {
        a.id_state = ARDOP_ID_NOT_SENT;
        disarm();
        return 0;
    }
    stage((uint32_t)n, 0);
    fill();
    a.closing = 1;
    return 1;
}

/* the next frame (the ID in front when wanted and it fits), staged: 1,
 * else 0 (none ready) */
static int next_frame(uint32_t now_ms)
{
    uint32_t frame_n, id_n = 0;

    if (sbx_ardop_tx_poll(now_ms) != 1)
        return 0;
    frame_n = (uint32_t)(sbx_ardop_tx_samples() > 0 ? sbx_ardop_tx_samples() : 0);
    a.with_id = 0;
    if (id_wanted(now_ms)) {
        int k = ardop_id_begin(&a.id, a.call);

        if (k > 0 && (uint32_t)k + frame_n <= (uint32_t)ARDOP_TX_FIT_MS * (ARDOP_ID_RATE / 1000)) {
            id_n = (uint32_t)k;
            a.with_id = 1;
        } else if (now_ms - a.id_ms >= ARDOP_ID_LATE_MS) {
            a.id_late = 1;              /* ardop.c ends the session: its closing ID */
        }
    }
    stage(id_n, frame_n);
    fill();
    return 1;
}

/* ------------------------------------------------------------ the poll */

void ardop_tx_poll(uint32_t now_ms)
{
    int n = sbx_ardop_rx_frames(), why;

    chan_clear_step(&a.ear, now_ms, 0); /* all the time: CONNECT on a frequency long quiet goes at once */
    if (n != a.frames_heard) {          /* the far station heard: its tries start again */
        a.frames_heard = n;
        tx_guard_auto_reply(TXG_SRC_ARDOP);
    }
    if (a.sending) {
        fill();
        if (radio_tx.on && !a.keyed) {
            a.keyed = 1;
            a.key_ms = now_ms;          /* tx_guard's second runs from about here */
        }
        if (gen_tx_now() == &ardop_mode)
            return;                     /* on the air (ardop_tx_stop disarmed it: gen_tx ends it) */
        a.sending = 0;
        if (a.closing) {                /* the closing ID out, or not */
            a.closing = 0;
            a.id_state = gen_tx_result() == GEN_TX_DONE ? ARDOP_ID_SENT : ARDOP_ID_NOT_SENT;
            a.stop_req = 0;
            disarm();
            return;
        }
        if (gen_tx_result() == GEN_TX_DONE && gen_tx_armed(GEN_TX_ARDOP)) {
            sbx_ardop_tx_done(now_ms);  /* out and unkeyed: listening again */
            chan_wait_sent(&a.wait, now_ms);
            if (a.with_id) {
                a.id_ever = 1;
                a.id_ms = now_ms;
                a.id_late = 0;
            }
        } else {                        /* refused, cut, or stopped (the operator's: no refusal) */
            give_up(now_ms, a.stop_req ? TXG_OK : TXG_LOCKED);
            a.stop_req = 0;
        }
        return;
    }
    if (a.stop_req) {                   /* the operator's stop: the session over, said once */
        a.stop_req = 0;
        give_up(now_ms, TXG_OK);
        return;
    }
    if (!gen_tx_armed(GEN_TX_ARDOP) || gen_tx_now() || radio_tx.on)
        return;                         /* not armed, or the transmitter someone else's */
    if (a.frames && now_ms - a.key_ms < ARDOP_TX_GAP_MS)
        return;                         /* a quick far station: the frame waits, it is not refused */
    if (hold(now_ms))
        return;                         /* before anything is taken from the library or asked for */
    /* the session over: the library's last frame (END) first, then the ID */
    if (!next_frame(now_ms) && !(a.close_req && closing_id()))
        return;
    why = gen_tx_start(&ardop_mode, radio.hz, radio.mode);
    if (why != TXG_OK && a.closing) {
        a.closing = 0;
        a.why = why;
        a.id_state = ARDOP_ID_NOT_SENT;
        LOGW("closing ID refused: %s", gen_tx_why_text(why));
        disarm();
        return;
    }
    if (why != TXG_OK) {
        give_up(now_ms, why);
        return;
    }
    if (a.closing)
        a.id_state = ARDOP_ID_SENDING;
    else
        a.frames++;                     /* asked: it may key, so the session needs its ID */
    a.key_ms = now_ms;
    a.keyed = 0;
    a.sending = 1;
}

void ardop_tx_stop(void)
{
    gen_tx_disarm(GEN_TX_ARDOP);
    a.close_req = 0;
    a.stop_req = 1;
}

int ardop_tx_on_air(void)
{
    return a.sending;
}

int ardop_tx_why(void)
{
    return a.why;
}

int ardop_tx_locked(void)
{
    return gen_tx_locked(GEN_TX_ARDOP);
}

int ardop_tx_id_late(void)
{
    return a.id_late;
}

int ardop_tx_hour_late(void)
{
    int hour;

    tx_guard_auto_used(TXG_SRC_ARDOP, 0, &hour);
    return hour + ARDOP_TX_HOUR_KEEP >= tx_guard_per_hour(TXG_SRC_ARDOP);
}

int ardop_tx_id_state(void)
{
    return a.id_state;
}

int ardop_tx_frames(void)
{
    return a.frames;
}

int ardop_tx_data_pending(void)
{
    return sbx_ardop_tx_pending();      /* the session's data not yet acknowledged (asks nothing) */
}

int ardop_tx_underruns(void)
{
    return a.underruns;
}
