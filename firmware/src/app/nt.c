/* MENU > DV > DV GW > TERM, Network Terminal mode: see nt.h. Nothing here
 * keys the transmitter: the PTT comes here instead (radio.h radio_net_ptt)
 * and what is said goes to the hotspot's socket. */
#define LOG_TAG "netterm"
#include "FreeRTOS.h"
#include "task.h"
#include "heap_room.h"
#include "lib.h"
#include "log.h"
#include "remote.h"
#include "radio.h"
#include "tx_guard.h"
#include "hs_core.h"
#include "dv_area.h"
#include "nt_mic.h"
#include "nt_enc.h"
#include "nt.h"

#define R8_N    2048                    /* 8 kHz samples waiting for the encoder: 256 ms */
#define FQ_N    32                      /* frames waiting for the socket: 640 ms */

enum { FQ_BEGIN = 1, FQ_FRAME, FQ_END };

struct fq_entry {
    uint8_t kind, len;
    uint8_t b[9];
};

/* the working state, from the heap the first time TERM is turned on */
struct nt_run {
    int16_t r8[R8_N];                   /* radio task -> voc task */
    volatile uint32_t r8_wr, r8_rd;
    struct fq_entry fq[FQ_N];           /* voc task -> hotspot task */
    volatile uint32_t fq_wr, fq_rd;
    struct nt_dec dec;                  /* the radio task's */
    struct nt_enc enc;                  /* the voc task's */
    struct nt_tx tx;                    /* the hotspot task's */
    struct nt_tx_ctx txc;               /* the hotspot task's: published, then taken at a talk's start */
};

static struct nt_run *volatile R;
static struct nt_core core = { .unlocked = NT_TALK_OPEN };     /* the radio task's (on, unlocked: one byte each, any task) */
static struct nt_ctx pub;               /* the hotspot task's copy for the radio task (critical section) */
static volatile uint8_t talk;           /* the radio task: a talk is on */
static volatile uint8_t codec_now;      /* its codec */
static volatile uint32_t gen;           /* talks begun: the voc task sees a new one */
static volatile uint32_t mic_n;         /* probe samples taken (the radio task) */
static volatile uint32_t frames, packets, dropped;

static uint32_t now_ms(void)
{
    return (uint32_t)xTaskGetTickCount() * portTICK_PERIOD_MS;
}

/* ------------------------------------------------------------ the radio task */

static void ctx_now(struct nt_ctx *x)
{
    taskENTER_CRITICAL();
    *x = pub;
    taskEXIT_CRITICAL();
    x->rf_on = radio_tx.on != 0;
}

static int switch_on(void)
{
    return tx_guard_enabled() == TXG_ENABLE_ON;
}

static void talk_start(const struct nt_ctx *x)
{
    nt_dec_init(&R->dec);
    codec_now = (uint8_t)nt_codec_of_net(x->net);
    gen++;
    talk = 1;
    radio_src_stream(1);                /* the DSP's probe: the microphone at 48 kHz; nothing keyed */
    LOGI("talk to %s (no RF)", hs_net_name(x->net));
}

static void talk_stop(void)
{
    talk = 0;
    radio_src_stream(0);
    LOGI("talk ended%s%s", core.why ? ": " : "", core.why ? nt_why_text(core.why) : "");
}

static void ptt_edge(int edge)
{
    struct nt_ctx x;
    int a;

    ctx_now(&x);
    a = nt_core_ptt(&core, edge, now_ms(), switch_on(), &x);
    if (a == NTA_START)
        talk_start(&x);
    else if (a == NTA_STOP)
        talk_stop();
    else if (edge == 1 && core.why)
        LOGW("PTT: %s", nt_why_text(core.why));
}

static void nt_poll(void)
{
    static uint32_t mic_seen;
    struct nt_ctx x;
    uint32_t now = now_ms();

    if (!core.talking)
        return;
    if (mic_n != mic_seen) {
        mic_seen = mic_n;
        nt_core_mic(&core, now);
    }
    ctx_now(&x);
    if (nt_core_tick(&core, now, switch_on(), &x) == NTA_STOP)
        talk_stop();
}

void nt_mic_sample(int16_t s)
{
    struct nt_run *r = R;
    int16_t o;

    if (!talk || !r)
        return;
    mic_n++;
    if (!nt_dec_put(&r->dec, s, &o))
        return;
    if (r->r8_wr - r->r8_rd >= R8_N) {
        dropped++;
        return;
    }
    r->r8[r->r8_wr & (R8_N - 1)] = o;
    __asm__ volatile("" ::: "memory");  /* the sample before the index */
    r->r8_wr++;
}

/* ------------------------------------------------------------ the voc task */

static int fq_put(struct nt_run *r, int kind, const uint8_t *b, int n)
{
    struct fq_entry *e;

    if (r->fq_wr - r->fq_rd >= FQ_N) {
        dropped++;
        return 0;
    }
    e = &r->fq[r->fq_wr & (FQ_N - 1)];
    e->kind = (uint8_t)kind;
    e->len = (uint8_t)n;
    if (n)
        memcpy(e->b, b, (unsigned)n);
    __asm__ volatile("" ::: "memory");
    r->fq_wr++;
    return 1;
}

int nt_voc_run(void)
{
    static int on, end_due;
    static uint32_t on_gen;
    struct nt_run *r = R;
    uint8_t f[9];
    int n;

    if (!r)
        return 0;
    if (end_due) {                      /* the end waits for room: nothing else meanwhile */
        end_due = !fq_put(r, FQ_END, 0, 0);
        return 1;
    }
    if (!on && talk) {
        nt_enc_start(&r->enc, codec_now, &dv_area.dmr.enc, &dv_area.m17.enc);
        on_gen = gen;
        on = 1;
        fq_put(r, FQ_BEGIN, 0, 0);
    }
    if (!on)
        return 0;
    while (r->r8_rd != r->r8_wr) {
        int16_t s = r->r8[r->r8_rd & (R8_N - 1)];

        __asm__ volatile("" ::: "memory");
        r->r8_rd++;
        if ((n = nt_enc_put(&r->enc, s, f)) != 0 && fq_put(r, FQ_FRAME, f, n))
            frames++;
    }
    if (!talk || gen != on_gen) {       /* over (or over and another begun): the rest out, the end */
        while ((n = nt_enc_flush(&r->enc, f)) != 0)
            if (fq_put(r, FQ_FRAME, f, n))
                frames++;
        on = 0;
        end_due = !fq_put(r, FQ_END, 0, 0);
    }
    return 1;
}

/* ------------------------------------------------------------ the hotspot task */

void nt_publish(const struct nt_ctx *x, const struct nt_tx_ctx *t)
{
    struct nt_run *r = R;

    taskENTER_CRITICAL();
    pub = *x;
    taskEXIT_CRITICAL();
    if (r)
        r->txc = *t;
}

static struct {
    nt_send_fn fn;
    void *arg;
} out_to;                               /* nt_net_run's caller's */

static void count_send(void *arg, const uint8_t *p, int n)
{
    (void)arg;
    out_to.fn(out_to.arg, p, n);
    packets++;
}

void nt_net_run(nt_send_fn send, void *arg)
{
    static int open;
    struct nt_run *r = R;

    if (!r)
        return;
    out_to.fn = send;
    out_to.arg = arg;
    while (r->fq_rd != r->fq_wr) {
        struct fq_entry *e = &r->fq[r->fq_rd & (FQ_N - 1)];

        __asm__ volatile("" ::: "memory");
        switch (e->kind) {
        case FQ_BEGIN:
            nt_tx_begin(&r->tx, &r->txc, (uint32_t)xTaskGetTickCount() * 2654435761u ^ gen);
            open = 1;
            break;
        case FQ_FRAME:
            if (open)
                nt_tx_frame(&r->tx, e->b, count_send, 0);
            break;
        case FQ_END:
            if (open)
                nt_tx_end(&r->tx, count_send, 0);
            open = 0;
            break;
        }
        __asm__ volatile("" ::: "memory");
        r->fq_rd++;
    }
}

/* ------------------------------------------------------------ the page, the console */

void nt_set_on(int on)
{
    if (on && !core.on && radio_net_ptt) {     /* AllStar or EchoLink has the PTT (net_audio.h) */
        core.why = NTW_PTT_TAKEN;
        LOGW("%s", nt_why_text(NTW_PTT_TAKEN));
        return;
    }
    if (on && !R) {
        struct nt_run *r = 0;

        if (heap_room(sizeof *r))
            r = pvPortMalloc(sizeof *r);
        if (!r) {
            core.why = NTW_NO_ROOM;
            LOGW("no room for Terminal (%u bytes)", (unsigned)sizeof *r);
            return;
        }
        memset(r, 0, sizeof *r);
        R = r;
    }
    if (on) {
        core.why = NTW_OK;
        core.on = 1;
        radio_net_poll = nt_poll;       /* the radio task: the talk's limits, from now on */
        radio_net_ptt = ptt_edge;       /* the PTT is Terminal's: never a key-up */
        LOGI("TERM on: the PTT talks to the network, never on the air");
    } else if (core.on) {
        radio_net_ptt = 0;              /* the PTT back to the transmitter; poll() ends a talk (NTW_OFF) */
        core.on = 0;
        LOGI("TERM off");
    }
}

int nt_is_on(void)
{
    return core.on;
}

int nt_talking(void)
{
    return talk;
}

int nt_unlock(int on, int local)
{
    if (!on) {
        core.unlocked = 0;
        return 0;
    }
    if (!tx_guard_console_ok("unlock", local))
        return -1;
    core.unlocked = 1;
    LOGW("Terminal TX unlocked from the console (not saved)");
    return 0;
}

void nt_status(struct nt_status *s)
{
    struct nt_ctx x;

    ctx_now(&x);
    memset(s, 0, sizeof *s);
    s->on = core.on;
    s->unlocked = core.unlocked;
    s->talking = talk;
    s->why = core.why;
    s->net = x.net;
    s->linked = x.linked;
    s->talk_s = talk ? (now_ms() - core.start_ms) / 1000 : 0;
    s->talks = core.talks;
    s->refused = core.refused;
    s->timeouts = core.timeouts;
    s->frames = frames;
    s->packets = packets;
    s->dropped = dropped;
}

int cmd_netterm(int argc, char **argv)
{
    struct nt_status s;

    if (argc == 1 && (same_text(argv[0], "on") || same_text(argv[0], "off"))) {
        nt_set_on(same_text(argv[0], "on"));
    } else if (argc == 1 && (same_text(argv[0], "unlock") || same_text(argv[0], "lock"))) {
        if (nt_unlock(same_text(argv[0], "unlock"), remote_local()))
            say("netterm unlock: refused; the USB console only (not Wi-Fi or Bluetooth)\n");
    } else if (argc) {
        return CMD_USAGE;
    }
    nt_status(&s);
    say("netterm: TERM %s, TX %s, %s %s; %s\n", s.on ? "on" : "off", s.unlocked ? "UNLOCKED" : "locked",
        hs_net_name(s.net), s.linked ? "linked" : "not linked", s.talking ? "TALKING" : "idle");
    if (s.why)
        say("last: %s\n", nt_why_text(s.why));
    say("talks %lu (now %lu s), refused %lu, time-outs %lu; frames %lu, packets %lu, lost %lu\n",
        (unsigned long)s.talks, (unsigned long)s.talk_s, (unsigned long)s.refused, (unsigned long)s.timeouts,
        (unsigned long)s.frames, (unsigned long)s.packets, (unsigned long)s.dropped);
    say("nothing is transmitted on the air in Terminal mode\n");
    return CMD_OK;
}
