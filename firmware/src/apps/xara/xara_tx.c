/* XARA transmit: see xara_tx.h */
#include "chan_clear.h"
#include "gen_tx.h"
#include "lib.h"
#include "log.h"
#include "radio.h"
#include "shackbox_xara.h"
#include "tx_guard.h"
#include "xara_tx.h"

#undef LOG_TAG
#define LOG_TAG "xara"

static int16_t ring[XARA_TX_RING] __attribute__((aligned(4)));

static struct {
    uint8_t sending;                    /* a frame with gen_tx, until it has let go */
    uint8_t ended;                      /* the modem's PTT fell: the ring's rest is the frame's end */
    uint8_t failed;                     /* for xara.c: end the session */
    volatile uint8_t stop_req;          /* xara_tx_stop: for the task's poll */
    int why;
    int frames;
    uint32_t heard;                     /* sbx_xara_rx_frames as last seen */
    volatile uint8_t resync;            /* xara_tx_arm: the poll takes the count afresh */
    volatile uint32_t w, r;             /* the ring: put by the task, taken by the radio task */
    volatile uint8_t done;              /* the frame's last sample taken */
    int underruns;
    /* listening before the calls (xara_tx.h) */
    uint8_t linked;                     /* connected in this session: no more waiting */
    uint8_t held;                       /* a call waits in the ring; the modem stands still */
    uint8_t no_channel;                 /* given up: never clear */
    volatile uint8_t anyway_req;        /* the operator's CALL ANYWAY */
    struct chan_wait wait;
    struct chan_listen ear;
    struct chan_tone tone;
} x;

static void start(void)
{
}

static void stop(void)
{
}

/* the radio task (gen_tx's poll): the frame's samples; fewer than @n at
 * its end. A ring run dry before the frame's end: silence, counted */
static int audio(int16_t *out, int n)
{
    uint32_t r = x.r, w = x.w;
    int k = 0;

    while (k < n && r != w)
        out[k++] = ring[r++ % XARA_TX_RING];
    x.r = r;
    if (k < n && !x.ended) {
        x.underruns += n - k;
        while (k < n)
            out[k++] = 0;
    }
    if (k < n)
        x.done = 1;
    return k;
}

static const struct gen_tx_mode xara_mode = {
    .name    = "XARA",
    .kind    = GEN_TX_XARA,
    .src     = TXG_SRC_XARA,
    .carrier = GEN_TX_AUDIO,
    .modes   = 1u << RADIO_USB | 1u << RADIO_LSB,
    .ask_s   = XARA_TX_ASK_S,
    .lead_ms = XARA_TX_LEAD_MS,
    .tail_ms = XARA_TX_TAIL_MS,
    .start   = start,
    .stop    = stop,
    .audio   = audio,
};

int xara_tx_arm(void)
{
    if (!tx_guard_enabled())
        return x.why = TXG_TX_OFF;      /* Transmit OFF: first */
    x.why = gen_tx_arm(GEN_TX_XARA);    /* the bench lock, the operator's touch */
    if (x.why == TXG_OK) {
        x.frames = 0;
        x.failed = 0;
        x.held = x.no_channel = x.anyway_req = 0;
        x.stop_req = 0;
        x.resync = 1;                   /* the count read by xara_tx_poll (the xara task): the library is
                                           hard-float, the gui task has no VFP */
    }
    return x.why;
}

static void give_up(int why)
{
    gen_tx_disarm(GEN_TX_XARA);
    if (x.sending)
        gen_tx_stop();
    x.sending = 0;
    x.why = why;
    x.failed = 1;
    x.held = 0;
    x.w = x.r;
}

/* 1: this frame may not go out yet, somebody may be on the frequency. Only
 * the calls: once connected each answer is due at its time (ARQ) */
static int hold(uint32_t now_ms)
{
    if (x.anyway_req) {
        x.anyway_req = 0;
        chan_wait_anyway(&x.wait);
    }
    if (sbx_xara_state() == SBX_XARA_ST_CONNECTED)
        x.linked = 1;
    if (x.linked)
        return 0;
    switch (chan_wait_step(&x.wait, &x.ear, now_ms)) {
    case CHAN_W_GO:
        return 0;
    case CHAN_W_GIVE_UP:
        LOGW("the frequency never clear: not called");
        give_up(TXG_OK);
        x.no_channel = 1;
    }
    return 1;
}

/* the frame whose first samples are in the ring, asked for */
static void send(void)
{
    int r;

    x.held = 0;
    x.done = 0;
    x.ended = 0;
    r = gen_tx_start(&xara_mode, radio.hz, radio.mode);
    if (r != TXG_OK) {
        LOGW("frame refused: %s", tx_guard_why_text(r));
        give_up(r);
        return;
    }
    x.sending = 1;
    x.frames++;
}

void xara_tx_session(void)
{
    x.linked = 0;
    chan_wait_begin(&x.wait);           /* the ear goes on: what it heard before CONNECT counts */
}

void xara_tx_hear(const int16_t *s, int n, int bw, uint32_t now_ms)
{
    chan_clear_sound(&x.ear, &x.tone, now_ms, s, n, bw);
}

void xara_tx_audio(const int16_t *s, int n, int ptt, uint32_t now_ms)
{
    if (!ptt) {
        if (x.sending)
            x.ended = 1;                /* the rest in the ring, then gen_tx lets go */
        else
            x.w = x.r;                  /* a frame never asked for: gone */
        return;
    }
    if (x.failed || !gen_tx_armed(GEN_TX_XARA))
        return;                         /* nothing to key: the modem talks to nobody */
    if (!x.sending && x.ended)          /* the last frame let go: a new one */
        x.ended = 0;
    for (int i = 0; i < n && x.w - x.r < XARA_TX_RING; i++) {
        ring[x.w % XARA_TX_RING] = s[i];
        __asm__ volatile("" ::: "memory");
        x.w++;
    }
    if (!x.sending && x.w - x.r >= XARA_TX_PREFILL) {
        x.held = 1;                     /* xara_tx_poll, this round or a later one */
        if (!hold(now_ms))
            send();
    }
}

void xara_tx_poll(uint32_t now_ms)
{
    uint32_t h = sbx_xara_rx_frames();

    chan_clear_step(&x.ear, now_ms, 0); /* all the time: CONNECT on a frequency long quiet goes at once */
    if (x.resync) {
        x.resync = 0;
        x.heard = h;                    /* armed just now: counted from here */
    }
    if (h != x.heard) {                 /* the far station heard: its tries start again */
        x.heard = h;
        tx_guard_auto_reply(TXG_SRC_XARA);
    }
    if (x.stop_req) {
        x.stop_req = 0;
        give_up(TXG_OK);
        return;
    }
    if (x.held && !hold(now_ms))
        send();
    if (x.sending && gen_tx_state() == GEN_TX_IDLE) {
        int res = gen_tx_result();

        x.sending = 0;
        x.ended = 0;
        x.w = x.r;
        if (res != GEN_TX_DONE) {
            LOGW("frame %s", res == GEN_TX_REFUSED ? "refused" : res == GEN_TX_CUT ? "cut" : "stopped");
            give_up(res == GEN_TX_REFUSED ? TXG_LOCKED : TXG_TIME_OUT);
        } else {
            chan_wait_sent(&x.wait, now_ms);
        }
    }
}

void xara_tx_end(void)
{
    gen_tx_disarm(GEN_TX_XARA);
    if (x.sending)
        gen_tx_stop();
    if (x.held) {
        x.held = 0;
        x.w = x.r;                      /* the call that waited: gone */
    }
    tx_guard_xara_session(0);
}

void xara_tx_stop(void)
{
    x.stop_req = 1;
    gen_tx_disarm(GEN_TX_XARA);         /* a frame on the air ends at gen_tx's next poll */
    tx_guard_xara_session(0);
}

int xara_tx_held(void)
{
    return x.held;
}

int xara_tx_waiting(void)
{
    return x.held ? x.wait.now : CHAN_W_GO;
}

int xara_tx_may_anyway(void)
{
    return x.held && !x.anyway_req && chan_wait_offer(&x.wait);
}

int xara_tx_anyway(void)
{
    int why;

    if (!gen_tx_armed(GEN_TX_XARA))
        return TXG_LOCKED;              /* stopped meanwhile: this arms nothing anew */
    if (!tx_guard_enabled())
        return TXG_TX_OFF;
    why = gen_tx_arm(GEN_TX_XARA);      /* Transmit ON, the lock, a touch just now */
    if (why == TXG_OK)
        x.anyway_req = 1;
    return why;
}

int xara_tx_no_channel(void)
{
    return x.no_channel;
}

int xara_tx_on_air(void)
{
    return x.sending;
}

int xara_tx_failed(void)
{
    int f = x.failed;

    x.failed = 0;
    return f;
}

int xara_tx_why(void)
{
    return x.why;
}

int xara_tx_locked(void)
{
    return gen_tx_locked(GEN_TX_XARA);
}

int xara_tx_sound_built(void)
{
    return TX_AUDIO_ARM_ENABLED;
}

int xara_tx_frames(void)
{
    return x.frames;
}

int xara_tx_underruns(void)
{
    return x.underruns;
}
