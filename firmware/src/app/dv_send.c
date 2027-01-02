/* D-STAR's DV memory and picture sends, and its automatic reply: see dv_send.h */
#define LOG_TAG "dvsend"
#include <stdint.h>
#include "dv_send.h"
#include "call_log.h"
#include "call_rx.h"
#include "dv_set.h"
#include "chan_clear.h"
#include "lib.h"
#include "log.h"
#include "picfile.h"
#include "radio.h"
#include "remote.h"
#include "settings.h"
#include "tx_guard.h"

enum { S_IDLE, S_ASKED, S_ON, S_ENDING };

#define REFUSED_MS 1000                 /* asked, not keyed by then: refused */

static const char *const kind_names[DVS_KINDS] = { "mem", "reply", "pic" };
static const uint8_t bench[DVS_KINDS] = { DV_SEND_BENCH_MEM, DV_SEND_BENCH_REPLY, DV_SEND_BENCH_PIC };
static const uint8_t srcs[DVS_KINDS] = { TXG_SRC_DVMEM, TXG_SRC_DVREPLY, TXG_SRC_DVPIC };

static struct {
    volatile uint8_t unlocked[DVS_KINDS];
    /* the send: the gui task's, but stop (any task) */
    int state;                          /* S_* */
    uint32_t asked_ms, hz;              /* asked: when, and where the radio was */
    volatile int stop;                  /* dv_send_stop: any task */
    char ur[9];                         /* a reply's: the caller */
    /* the memory: the player puts, the voc task takes */
    int16_t ring[DV_SEND_RING];
    volatile uint32_t wr, rd;           /* samples put, taken, ever */
    uint32_t total;                     /* the memory's samples */
    struct pic_tx pic;                  /* the picture: the voc task's once keyed */
    volatile int tail;                  /* voice frames to come after the PTT: the voc task's */
    /* the reply */
    volatile int armed, off_why;
    uint32_t seq_seen;
    int pending;                        /* a call to answer at due_ms */
    uint32_t due_ms;
    char caller[9], last[9];            /* answering; the last answered */
    uint32_t last_ms;
    int have_last;
    struct chan_listen ear;             /* is the frequency clear (chan_clear.h) */
    uint32_t now_ms;                    /* the poll's clock, as last given */
} ds = { .unlocked = { DV_SEND_BENCH_MEM, DV_SEND_BENCH_REPLY, DV_SEND_BENCH_PIC } };     /* from power-on: before dv_send_init */
/* the send being made, DVS_*, -1 none: the gui task's, read by the voc task */
static volatile int send_kind = -1;

static int kind_ok(int kind)
{
    return kind >= 0 && kind < DVS_KINDS;
}

int dv_send_locked(int kind)
{
    return !kind_ok(kind) || !ds.unlocked[kind];
}

const char *dv_send_kind_name(int kind)
{
    return kind_ok(kind) ? kind_names[kind] : "";
}

int dv_send_kind_of(const char *name)
{
    for (int k = 0; name && k < DVS_KINDS; k++) {
        const char *a = name, *b = kind_names[k];

        while (*a && *b && (*a | 0x20) == *b)
            a++, b++;
        if (!*a && !*b)
            return k;
    }
    return -1;
}

static void reply_off(int why)
{
    if (ds.armed && why != TXG_OK)
        LOGI("auto reply OFF: %s", tx_guard_why_text(why));
    ds.armed = 0;
    ds.off_why = why;
    ds.pending = 0;
}

int dv_send_unlock(int kind, int on, int allowed)
{
    if (!kind_ok(kind))
        return -1;
    if (!on) {
        ds.unlocked[kind] = 0;
        if (kind == DVS_REPLY)
            reply_off(TXG_LOCKED);
        if (send_kind == kind)
            dv_send_stop();
        return 0;
    }
    if (!allowed)
        return -1;
    ds.unlocked[kind] = 1;
    LOGW("DV %s unlocked from the console", kind_names[kind]);
    return 0;
}

/* a transmission of ours or anybody's on or asked for */
static int busy(void)
{
    return send_kind >= 0 || radio_tx.on || radio_want_tx > 0 || radio_tx_digital;
}

/* the checks every send and the arming make, in this order */
static int may(int kind, int need_touch)
{
    if (!tx_guard_enabled())
        return TXG_TX_OFF;
    if (dv_send_locked(kind) || radio.mode != RADIO_DV)
        return TXG_LOCKED;
    if (need_touch && !tx_guard_touched_within(DV_SEND_PRESS_MS))
        return TXG_NO_OPERATOR;
    return TXG_OK;
}

/* where the dial is: radio.hz itself waits for the end of a transmission */
static uint32_t dial_hz(void)
{
    return radio_want_hz ? radio_want_hz : radio.hz;
}

/* @kind asked for @seconds, as its tx_guard source; radio.c decides */
static void ask(int kind, int seconds)
{
    ds.stop = 0;
    ds.state = S_ASKED;
    ds.asked_ms = ds.now_ms;
    ds.hz = dial_hz();
    send_kind = kind;                     /* before the ask: the voc task's choice */
    radio_tx_ask(seconds, srcs[kind]);
}

int dv_reply_arm(int on)
{
    struct settings s;
    int why;

    if (!on) {
        reply_off(TXG_OK);
        return TXG_OK;
    }
    why = may(DVS_REPLY, 1);
    if (why != TXG_OK)
        return why;
    settings_get(&s);
    if (s.dv_reply != DV_REPLY_ON || !s.my_call[0])
        return TXG_LOCKED;              /* only "ON" (our call) is built; and who we are */
    ds.seq_seen = call_log_seq();       /* calls heard before: never answered */
    ds.pending = 0;
    ds.off_why = TXG_OK;
    ds.armed = 1;
    LOGW("auto reply ON (the operator's key)");
    return TXG_OK;
}

int dv_reply_armed(void)
{
    return ds.armed;
}

int dv_reply_off_why(void)
{
    return ds.off_why;
}

static int same_call(const char *a, const char *b)
{
    int i = 0;

    for (; a[i] && b[i] && i < 8; i++)
        if ((a[i] | 0x20) != (b[i] | 0x20))
            return 0;
    while (i < 8 && a[i] == ' ')
        i++;
    while (i < 8 && b[i] == ' ')
        i++;
    return (i == 8 || !a[i]) && (i == 8 || !b[i]);
}

int dv_reply_wanted(const struct call_entry *e, const char *my, uint32_t age_ms)
{
    const char *r1, *src;

    if (!e || !my || !my[0] || e->mode != CALL_DSTAR || !dv_reply_due(e, my) || age_ms > DV_REPLY_HEARD_MS)
        return 0;
    src = e->text[CALL_T_SRC];
    if (!src[0] || src[0] == ' ' || dv_to_me(src, my))
        return 0;                       /* no caller, or ourselves */
    r1 = e->text[CALL_T_RPT1];
    return !r1[0] || r1[0] == ' ' || same_call(r1, "DIRECT");  /* heard direct: not through a repeater */
}

int dv_send_mem_start(uint32_t samples)
{
    int why = may(DVS_MEM, 1);

    if (why != TXG_OK)
        return why;
    if (!samples || samples > (uint32_t)DV_SEND_MEM_MAX_S * DV_SEND_RATE)
        return TXG_NO_MODE;
    if (busy())
        return TXG_LOCKED;
    ds.total = samples;
    ds.wr = ds.rd = 0;
    ask(DVS_MEM, (int)((samples + DV_SEND_RATE - 1) / DV_SEND_RATE) + 1);
    LOGI("DV memory: %lu ms asked", (unsigned long)(samples / (DV_SEND_RATE / 1000)));
    return TXG_OK;
}

int dv_send_mem_put(const int16_t *pcm, int n)
{
    int k = 0;

    if (send_kind != DVS_MEM)
        return 0;
    for (; k < n && ds.wr - ds.rd < DV_SEND_RING && ds.wr < ds.total; k++) {
        ds.ring[ds.wr & (DV_SEND_RING - 1)] = pcm[k];
        __asm__ volatile("" ::: "memory");      /* the sample before the index */
        ds.wr++;
    }
    return k;
}

int dv_send_pic_s(uint32_t n)
{
    return (int)((pic_tx_frames(n) + 49) / 50) + 1;     /* 50 frames a second, the header and the end */
}

int dv_send_pic_start(const uint8_t *p, uint32_t n)
{
    int why = may(DVS_PIC, 1);

    if (why != TXG_OK)
        return why;
    if (!p || !n || dv_send_pic_s(n) > DV_SEND_PIC_MAX_S)
        return TXG_NO_MODE;
    if (busy())
        return TXG_LOCKED;
    pic_tx_begin(&ds.pic, p, n);
    ds.tail = 0;
    ask(DVS_PIC, dv_send_pic_s(n) + 2);
    LOGI("picture: %lu bytes, %d s asked", (unsigned long)n, dv_send_pic_s(n) + 2);
    return TXG_OK;
}

uint32_t dv_send_pic_at(int *all)
{
    if (all)
        *all = ds.pic.done;
    return ds.pic.at;
}

int dv_send_talking(int *left_s)
{
    uint32_t left = tx_guard_left_ms();

    if (left_s)
        *left_s = left > DV_SEND_PIC_END_MS ? (int)((left - DV_SEND_PIC_END_MS) / 1000) : 0;
    return send_kind == DVS_PIC && tx_guard_talking();
}

void dv_send_stop(void)
{
    ds.stop = 1;
}

int dv_send_busy(void)
{
    return send_kind;
}

static void end(const char *how)
{
    if (send_kind >= 0)
        LOGI("DV %s: %s", kind_names[send_kind], how);
    send_kind = -1;
    ds.state = S_IDLE;
    ds.stop = 0;
}

/* the picture under way is to end: all of it out and nobody talking, the
 * dial turned, or its time nearly up */
static int pic_ends(void)
{
    if (dial_hz() != ds.hz)
        return 1;
    if (tx_guard_left_ms() <= DV_SEND_PIC_END_MS) {
        LOGW("DV pic: the time is up%s", tx_guard_talking() ? " (the PTT held)" : "");
        return 1;
    }
    return ds.pic.done && !tx_guard_talking() && !ds.tail;
}

/* the send under way: keyed, refused, ended */
static void send_poll(void)
{
    int src, mine;

    if (send_kind < 0)
        return;
    src = srcs[send_kind];
    mine = tx_guard_keyed_src() == src;
    if (ds.state == S_ASKED) {
        if (mine) {
            ds.state = S_ON;
        } else if (ds.now_ms - ds.asked_ms > REFUSED_MS || ds.stop) {
            if (radio_want_tx > 0)
                radio_tx_ask(0, src);   /* an ask never taken can not key later */
            end(ds.stop ? "stopped" : "refused (tx_guard's note says why)");
            return;
        }
    }
    if (ds.state == S_ON || ds.state == S_ENDING) {
        if (!mine) {
            end(send_kind == DVS_PIC && !ds.pic.done ? "stopped" : "sent");
            return;
        }
        if (ds.state == S_ON && (ds.stop || !tx_guard_enabled() || radio.mode != RADIO_DV ||
                                 (send_kind == DVS_MEM && ds.rd >= ds.total) ||
                                 (send_kind == DVS_PIC && pic_ends()))) {
            radio_tx_ask(0, src);       /* let go: radio.c ends it, the voc task its terminator */
            ds.state = S_ENDING;
        }
    }
}

/* the reply: turned OFF by itself, its calls, its key-up */
static void reply_poll(void)
{
    static struct call_entry e;         /* off the stack */
    struct settings s;
    uint32_t seq;

    if (!ds.armed) {
        ds.seq_seen = call_log_seq();
        return;
    }
    if (!tx_guard_enabled()) {
        reply_off(TXG_TX_OFF);
        return;
    }
    if (dv_send_locked(DVS_REPLY)) {
        reply_off(TXG_LOCKED);
        return;
    }
    if (radio.mode != RADIO_DV) {
        reply_off(TXG_NO_MODE);
        return;
    }
    settings_get(&s);
    if (s.dv_reply != DV_REPLY_ON || !s.my_call[0]) {
        reply_off(TXG_OK);              /* the operator's own doing: nothing to explain (#309) */
        return;
    }
    seq = call_log_seq();
    if (seq != ds.seq_seen) {
        ds.seq_seen = seq;
        if (call_log_count() > 0 && call_log_get(0, &e)) {
            uint32_t now_s = ds.now_ms / 1000;
            uint32_t age = e.start == s.starts && now_s >= e.at_s ? (now_s - e.at_s) * 1000u : 0xFFFFFFFFu;

            if (dv_reply_wanted(&e, s.my_call, age) &&
                !(ds.have_last && same_call(e.text[CALL_T_SRC], ds.last) && ds.now_ms - ds.last_ms < DV_REPLY_SAME_MS)) {
                int i = 0;

                for (; i < 8 && e.text[CALL_T_SRC][i]; i++)
                    ds.caller[i] = e.text[CALL_T_SRC][i];
                for (; i < 9; i++)
                    ds.caller[i] = i < 8 ? ' ' : 0;
                ds.pending = 1;
                ds.due_ms = ds.now_ms + DV_REPLY_DELAY_MS;
            }
        }
    }
    if (!ds.pending || (int32_t)(ds.now_ms - ds.due_ms) < 0)
        return;
    if (ds.now_ms - ds.due_ms >= DV_REPLY_WAIT_MS) {    /* too late to be an answer */
        ds.pending = 0;
        LOGI("no auto reply to %s: the frequency stayed in use", ds.caller);
        return;
    }
    /* someone on the frequency: wait. A call decoded, or anything else
       there: FM, another mode, a signal too weak to decode (#308) */
    if (call_rx_active() || chan_listen_state(&ds.ear, ds.now_ms, DV_REPLY_CLEAR_MS) != CHAN_L_FREE)
        return;
    ds.pending = 0;
    if (busy() || may(DVS_REPLY, 0) != TXG_OK)
        return;                         /* not now: no retry (the caller calls again) */
    for (int i = 0; i < 9; i++) {
        ds.ur[i] = ds.caller[i];
        ds.last[i] = ds.caller[i];
    }
    ds.have_last = 1;
    ds.last_ms = ds.now_ms;
    LOGW("auto reply to %s", ds.caller);
    ask(DVS_REPLY, DV_REPLY_ASK_S);
}

void dv_send_poll(uint32_t now_ms)
{
    ds.now_ms = now_ms;
    chan_clear_step(&ds.ear, now_ms, call_rx_active());
    send_poll();
    reply_poll();
}

int16_t dv_send_mic(int16_t mic)
{
    int src = tx_guard_keyed_src();
    int16_t x = 0;

    if (src != TXG_SRC_DVMEM && src != TXG_SRC_DVREPLY && src != TXG_SRC_DVPIC)
        return mic;                     /* a PTT's, or anything not ours: the microphone */
    /* ours: never the microphone, whatever the state, but with a picture
       while the operator holds the PTT */
    if (src == TXG_SRC_DVPIC)
        return send_kind == DVS_PIC && tx_guard_talking() ? mic : 0;
    if (src == TXG_SRC_DVMEM && send_kind == DVS_MEM && ds.rd != ds.wr) {
        x = ds.ring[ds.rd & (DV_SEND_RING - 1)];
        __asm__ volatile("" ::: "memory");
        ds.rd++;
    }
    return x;
}

int dv_send_frame(const uint8_t silence[9], uint8_t *f)
{
    if (tx_guard_keyed_src() != TXG_SRC_DVPIC || send_kind != DVS_PIC)
        return 0;
    if (f) {
        uint8_t slow[3] = { f[9], f[10], f[11] };

        if (tx_guard_talking())
            ds.tail = DV_SEND_TAIL;
        else if (ds.tail)
            ds.tail--;
        ds.pic.talk = ds.tail > 0;
        pic_tx_frame(&ds.pic, ds.pic.talk ? f : silence, f);
        if (ds.pic.over)                /* only voice now: our header again beside it, as every call has it */
            for (int i = 0; i < 3; i++)
                f[9 + i] = slow[i];
    }
    return 1;
}

int dv_send_ur(char ur[9])
{
    if (tx_guard_keyed_src() != TXG_SRC_DVREPLY || send_kind != DVS_REPLY)
        return 0;
    for (int i = 0; i < 9; i++)
        ur[i] = ds.ur[i];
    ur[8] = 0;
    return 1;
}

void dv_send_say(void)
{
    for (int k = 0; k < DVS_KINDS; k++)
        say("%5s %s%s\n", kind_names[k], ds.unlocked[k] ? "open" : "locked",
            send_kind == k ? ", sending" : k == DVS_REPLY && ds.armed ? ", ARMED" : "");
}

void dv_send_init(void)
{
    for (int k = 0; k < DVS_KINDS; k++)
        ds.unlocked[k] = bench[k];      /* the switch at power-on (dv_send.h) */
    send_kind = -1;
    ds.state = S_IDLE;
    ds.stop = 0;
    ds.wr = ds.rd = ds.total = 0;
    ds.armed = 0;
    ds.off_why = TXG_OK;
    ds.pending = 0;
    ds.have_last = 0;
    ds.seq_seen = 0;
    ds.now_ms = 0;
}
